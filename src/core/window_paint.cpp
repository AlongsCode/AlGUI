#include "core/window.h"

#include "core/engine.h"
#include "core/widget.h"

#include <algorithm>
#include <cmath>
#include <memory>

namespace alg {
namespace {
constexpr Color kTitleBackground = rgba(239, 242, 247);
} // namespace

void Window::invalidate() {
    if (in_tick_phase_) {
        tick_invalidated_ = RectF{0.0f, 0.0f, client_.w, client_.h};
        return;
    }
    if (native_ != nullptr) engine_.platform().invalidate(native_);
}

void Window::invalidate_rect(const RectF& region) {
    if (native_ == nullptr) return;
    RectF native_region = region;
    native_region.y += title_height_;
    const RectF area = clip_to(align_out(native_region), RectF{0.0f, 0.0f, client_.w, client_.h});
    if (empty(area)) return;
    if (in_tick_phase_) {
        // ALG_WE_TICK 期间所有控件（spinner / toast / message_dialog / dock / edit_box /
        // list_view / tree / console / scroll_area 等）的 invalidate 统一合并进本帧
        // advance_animation 的同步重绘脏区，绝不再向平台挂一次冗余 InvalidateRect/XClearArea，
        // 避免每帧做两遍绘制 + 两次 GPU VSync SwapBuffers（腰斩成 30 FPS）。
        tick_invalidated_ = unite(tick_invalidated_, area);
        return;
    }
    // 交给系统合并重叠脏区（Windows: InvalidateRect；X11: XClearArea）
    engine_.platform().invalidate_rect(native_, area);
}

void Window::request_frame(float delay_ms) {
    if (native_ == nullptr) return;
    const float clamped = delay_ms > 0.0f ? delay_ms : 1.0f;
    animating_ = true;
    if (in_advance_animation_) {
        // 帧内（tick_tree / repaint_region）不提前武装定时器：
        // GPU VSync 下 SwapBuffers 会阻塞 ~16.7ms，提前武装的 8ms 定时器会在 SwapBuffers
        // 期间就投出陈旧 kFrameMessage，回来后又重武装 ⇒ dt≈0.05ms 死循环。
        if (deferred_frame_delay_ <= 0.0f || clamped < deferred_frame_delay_) {
            deferred_frame_delay_ = clamped;
        }
        return;
    }
    engine_.platform().request_frame(native_, clamped);
}

void Window::cancel_frame() {
    animating_ = false;
    if (native_ != nullptr) engine_.platform().cancel_frame(native_);
}

void Window::ensure_surface(float w, float h) {
    if (w <= 0 || h <= 0) return;
    // 原生句柄还没拿到时绝不能建表面：`create_window` 期间平台可能同步回调 resize
    // （Windows 后端给无边框窗口补 SWP_FRAMECHANGED 就会），而那时 `native_` 还没赋值 ——
    // 传 nullptr 进去会建出一个离屏表面，之后只会被 resize、永远不会 present，
    // 窗口于是白得像什么都没画（这个 bug 就是这样现形的：无边框窗口一片空白）。
    // 尺寸已经记在 client_ 里，第一次 WM_PAINT 会用正确的尺寸建窗口表面。
    if (native_ == nullptr) return;
    const int phys_w =
        std::max(1, static_cast<int>(std::lround(w * dpi_scale_)));
    const int phys_h =
        std::max(1, static_cast<int>(std::lround(h * dpi_scale_)));
    if (!surface_) {
        surface_.reset(engine_.render().create_window_surface(native_, phys_w, phys_h));
    } else {
        surface_->resize(phys_w, phys_h);
    }
    if (surface_) surface_->set_scale(dpi_scale_);
}

// 测量
/// 量文本用的画布：有窗口表面就借它（一定已经初始化过），否则懒建一张 1x1 离屏画布。
/// begin() 只调一次：测量不画东西，但后端的排版状态是在 begin 之后才准备好的
/// （cairo 侧 pango 布局挂在上下文上、D2D 侧要 render target 就绪）。
Canvas* Window::measure_canvas() {
    if (surface_) return &surface_->canvas();
    if (measure_surface_ == nullptr) {
        measure_surface_ = engine_.render().create_offscreen_surface(1, 1);
        if (measure_surface_ != nullptr) measure_surface_->begin();
    }
    return measure_surface_ != nullptr ? &measure_surface_->canvas() : nullptr;
}

SizeF Window::measure_text(Widget& owner, std::string_view utf8, float max_width) {
    if (utf8.empty()) return SizeF{0.0f, 0.0f};
    Canvas* c = measure_canvas();
    if (c == nullptr) return SizeF{0.0f, 0.0f};
    owner.sync_typography();              // 样式属性 → TextStyle（与绘制前同一处）
    const std::string text(utf8);
    const TextStore store(text);
    const TextRun run{&store, &owner.style()};
    return c->measure_text(run, max_width);
}

/// 与 measure_text 和实际绘制共用画布、TextStyle 和文本段，确保换行位置一致。
TextLineMetrics Window::measure_text_lines(Widget& owner, std::string_view utf8,
                                           float max_width) {
    if (utf8.empty()) return TextLineMetrics{1, 0.0f};
    Canvas* c = measure_canvas();
    if (c == nullptr) return TextLineMetrics{0, 0.0f};
    owner.sync_typography();
    const std::string text(utf8);
    const TextStore store(text);
    const TextRun run{&store, &owner.style()};
    return c->measure_text_lines(run, max_width);
}

// 绘制
/// 只重绘指定区域：清脏区 → 裁剪 → 遍历控件树（不相交的子树会跳过）→ 只传送脏区。
/// 对比整窗重绘：绘制面积从 900x470 降到按钮那一小块，传送量从 1.7MB 降到约 32KB。
void Window::repaint_region(const RectF& region) {
    if (root_ == nullptr) return;

    const RectF full{0.0f, 0.0f, client_.w, client_.h};
    const RectF area = clip_to(align_out(region), full);
    if (empty(area)) return;

    const bool partial = !(area.x <= 0.0f && area.y <= 0.0f &&
                           area.w >= full.w && area.h >= full.h);

    ensure_surface(client_.w, client_.h);
    if (!surface_) return;

    surface_->begin();
    Canvas& c = surface_->canvas();
    // 分数 DPI 下，抗锯齿填充可能覆盖硬裁剪外半个像素。清底和内容共用裁剪，避免逐帧积色。
    c.push_clip_rect(area);
    c.fill_rect(area, background_);
    if (title_bar_ != nullptr) {
        const auto& styles = title_bar_->style_values();
        c.fill_rect({0.0f, 0.0f, client_.w, title_height_},
                    styles.color(style_names::kBackground, kTitleBackground));
        const float border = std::clamp(styles.number(style_names::kBorderWidth, 0), 0.f, title_height_);
        if (border > 0) c.fill_rect({0,0,client_.w,border}, styles.color(style_names::kBorderColor, {}));
    }
    RectF logical_area = area;
    logical_area.y -= title_height_;
    if (title_bar_ != nullptr) c.push_translation(0.0f, title_height_);
    root_->paint_tree(c, partial ? &logical_area : nullptr);
    if (title_bar_ != nullptr) c.pop_translation();
    c.pop_clip();
    surface_->end();

    sync_native_hosts();

    if (partial) surface_->present_region(area);
    else         surface_->present();
}

void Window::handle_paint(const Event& ev) {
    // 系统给的更新区就是脏区（Windows: rcPaint；X11: 合并后的 Expose 矩形）
    if (ev.width > 0 && ev.height > 0) {
        repaint_region(RectF{ev.x, ev.y, static_cast<float>(ev.width),
                             static_cast<float>(ev.height)});
    } else {
        repaint();
    }
}

// 动画
void Window::advance_animation(float dt_ms, bool injected) {
    if (root_ == nullptr) return;
    begin_delivery();
    in_advance_animation_ = true;
    in_tick_phase_ = true;
    tick_invalidated_ = {};
    deferred_frame_delay_ = 0.0f;
    RectF dirty{};
    pointers_.tick(*this, injected ? dt_ms : -1.f);
    const bool more = root_->tick_tree(dt_ms, &dirty);
    in_tick_phase_ = false;
    if (!empty(dirty)) {
        dirty.y += title_height_;
    }
    dirty = unite(dirty, tick_invalidated_);
    tick_invalidated_ = {};
    if (!empty(dirty)) {
#if defined(ALGUI_HOSTED)
        // The host paints immediately after this tick. Merge pending input and
        // animation damage, and arm the next tick before that paint starts.
        if (!injected && native_)
            engine_.platform().invalidate_rect(native_, clip_to(align_out(dirty), {0, 0, client_.w, client_.h}));
        else
#endif
            repaint_region(dirty);
    }
    in_advance_animation_ = false;
    if (more || deferred_frame_delay_ > 0.0f) {
        // 续帧请求 8ms（由平台层扣除本帧渲染+VSync 耗时后再定剩余等待，既贴满 VSync
        // 又不掉帧）；若当前无 tick 续帧而控件在 PAINT 内新起动画，按其请求的延迟调度。
        const float next_delay =
            more ? ((deferred_frame_delay_ > 0.0f && deferred_frame_delay_ < 8.0f)
                        ? deferred_frame_delay_
                        : 8.0f)
                 : deferred_frame_delay_;
        deferred_frame_delay_ = 0.0f;
        request_frame(next_delay);
    } else {
        cancel_frame();
    }
    end_delivery();                             // 帧内申请销毁的控件（比如提示到点自毁）在这里落地
}

void Window::inject_tick(float dt_ms) {
    // 注入事件绕过 on_event 直接调用处理器，也需要在派发结束后清理已关闭的窗口。
    engine_.sweep_closed_windows(this);
    advance_animation(dt_ms, true);
}

// 离屏
bool Window::render_offscreen_png(const std::string& path_utf8, int w, int h) {
    if (root_ == nullptr) return false;
    const int width  = w > 0 ? w : static_cast<int>(client_.w);
    const int height = h > 0 ? h : static_cast<int>(client_size().h);
    if (width <= 0 || height <= 0) return false;

    const int phys_w =
        std::max(1, static_cast<int>(std::lround(static_cast<float>(width) * dpi_scale_)));
    const int phys_h =
        std::max(1, static_cast<int>(std::lround(static_cast<float>(height) * dpi_scale_)));

    RenderBackend& backend = engine_.render();
    auto release = [&backend](Surface* surface) { backend.destroy_surface(surface); };
    std::unique_ptr<Surface, decltype(release)> off(backend.create_offscreen_surface(phys_w, phys_h), release);
    if (off == nullptr) return false;
    off->set_scale(dpi_scale_);

    bool ok = false;
    for (int attempt = 0; attempt < 2; ++attempt) {
        const uint64_t generation = backend.device_generation();
        off->begin();
        Canvas& c = off->canvas();
        c.clear(background_);
        body_->paint_tree(c);
        off->end();
        ok = off->save_png(path_utf8);
        if (ok || generation == backend.device_generation()) break;
    }
    return ok;
}

} // namespace alg
