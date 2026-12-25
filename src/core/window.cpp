#include "core/window.h"

#include "core/engine.h"
#include "core/error.h"
#include "core/native_host.h"
#include "core/widget.h"
#include "core/widget_class.h"
#include "widgets/widgets.h"

#include <chrono>
#include <cmath>
#include <cstdio>

namespace alg {
namespace {
constexpr Color kTitleBackground = rgba(239, 242, 247);
constexpr float kTitleContentHeight = 22.0f;

// Widget bounds use window coordinates. Moving a slot also moves its existing contents.
void place_title_slot(Widget& slot, const RectF& bounds) {
    const float dx = bounds.x - slot.bounds().x;
    const float dy = bounds.y - slot.bounds().y;
    slot.set_bounds(bounds);
    if (dx == 0.0f && dy == 0.0f) return;
    for (const auto& child : slot.children()) {
        RectF next = child->bounds();
        next.x += dx;
        next.y += dy;
        place_title_slot(*child, next);
    }
}

class CaptionLabel final : public Label {
public:
    using Label::Label;
    void paint(Canvas& c) override {
        const auto& s = style_values();
        if (!s.has(style_names::kBackground)) { Label::paint(c); return; }
        const auto b = bounds();
        const float px = std::max(0.f, s.number(style_names::kPaddingX, 8));
        const float py = std::max(0.f, s.number(style_names::kPaddingY, 4));
        const TextRun run{&text(), &style()};
        const float width = std::min(b.w, std::ceil(c.measure_text(run, 32768).w) + 2*px);
        if (width < 2*px+8 || b.h <= 2*py) return;
        const float x = std::clamp(std::floor((parent()->bounds().w-width)/2), b.x, b.x+b.w-width);
        const RectF badge{x,b.y+py,width,b.h-2*py};
        const float radius = s.number(style_names::kBorderRadius, 0);
        c.fill_round_rect(badge, radius, s.color(style_names::kBackground, {}));
        if (s.has(style_names::kBorderColor))
            c.stroke_round_rect(badge, radius, s.color(style_names::kBorderColor, {}), 1);
        c.draw_text(run, {x+px,badge.y,width-2*px,badge.h},
                    s.color(style_names::kTextColor, fg_), HAlign::Center, VAlign::Middle);
    }
};

class CaptionButton final : public Widget {
public:
    CaptionButton(Engine& engine, int command, const bool& maximized)
        : Widget(engine, WidgetKind::Button), command_(command), maximized_(maximized) {}

    bool interactive() const noexcept override { return true; }

    bool on_widget_event(const WidgetEventInfo& event) override {
        if (event.kind == WidgetEventKind::PointerMove && hovered() && !pressed())
            window()->caption_tooltip(*this, command_, false);
        else if (event.kind == WidgetEventKind::PointerDown)
            window()->caption_tooltip(*this, command_, true);
        else if (event.kind == WidgetEventKind::PointerLeave)
            window()->caption_tooltip(*this, -1, true);
        return false;
    }

    void paint(Canvas& c) override {
        const RectF b = bounds();
        if (b.w < 12.0f) return;
        const bool close = command_ == 2;
        const bool hot = visual_state() == WidgetState::Hover;
        const bool down = visual_state() == WidgetState::Pressed;
        const auto state = state_index(visual_state());
        const Color ink = style_values().color(style_names::kTextColor,
            close && (hot || down) ? rgba(255,255,255) : rgba(34,38,43), state);
        const Color bg = close
            ? (down ? rgba(164, 33, 43) : rgba(196, 43, 55))
            : (down ? rgba(202, 211, 225) : rgba(219, 225, 235));
        if (hot || down) c.fill_rect(b, style_values().color(style_names::kBackground, bg, state));
        const float x = std::floor(b.x + b.w * 0.5f);
        const float y = std::floor(b.y + b.h * 0.5f);
        if (command_ == 0) {
            const float offset = style_values().number("caption-minimize-offset", 0);
            c.fill_rect({x - 5, y + offset, 10, 1}, ink);
        } else if (close) {
            const PointF downstroke[] = {{x-5,y-4},{x-4,y-5},{x+5,y+4},{x+4,y+5}};
            const PointF upstroke[] = {{x-5,y+4},{x-4,y+5},{x+5,y-4},{x+4,y-5}};
            c.fill_polygon(downstroke, 4, ink);
            c.fill_polygon(upstroke, 4, ink);
        } else if (maximized_) {
            c.fill_rect({x-2, y-5, 8, 1}, ink);
            c.fill_rect({x-2, y-4, 1, 2}, ink);
            c.fill_rect({x+5, y-4, 1, 7}, ink);
            c.fill_rect({x+3, y+2, 2, 1}, ink);
            c.stroke_rect({x-4.5f, y-1.5f, 7, 7}, ink, 1);
        } else {
            c.stroke_rect({x-4.5f, y-4.5f, 9, 9}, ink, 1);
        }
    }

private:
    int command_;
    const bool& maximized_;
};
}

double Window::now_ms() {
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double, std::milli>(clock::now().time_since_epoch()).count();
}

Window::Window(Engine& engine) : engine_(engine) {
    handle_ = window_handles().alloc(HandleTag::Window, this);
}

Window::~Window() {
    destroy();
    window_handles().free(handle_);
    handle_ = kInvalidHandle;
}

bool Window::create(const WindowDesc& desc, std::string& err) {
    WindowStyle style{};
    style.resizable = desc.resizable && !desc.popup;
    style.frameless = true;
    style.popup = desc.popup;
    style.touch_input = desc.touch_input;
    style.modal = desc.modal && !desc.popup;
    style.owner_native = (desc.owner != nullptr && !desc.popup) ? desc.owner->native_handle() : nullptr;
    title_height_ = (desc.frameless || desc.popup) ? 0.0f : 34.0f;
    const int native_height = desc.height + static_cast<int>(title_height_);
    native_ = engine_.platform().create_window(desc.title_utf8, desc.width, native_height,
                                              style, *this, err);
    if (native_ == nullptr) return false;

    const float queried_scale = engine_.platform().window_dpi_scale(native_);
    dpi_scale_ = (queried_scale > 0.0f && std::isfinite(queried_scale))
                     ? std::clamp(queried_scale, 0.5f, 4.0f)
                     : 1.0f;
    client_ = engine_.platform().client_size(native_);

    root_ = std::make_unique<Container>(engine_);
    root_->set_window(this);
    body_ = root_.get();
    if (title_height_ > 0.0f) {
        body_ = root_->add_child(std::make_unique<Container>(engine_));
        title_bar_ = root_->add_child(std::make_unique<Container>(engine_));
        title_icon_ = title_bar_->add_child(std::make_unique<Container>(engine_));
        title_custom_ = title_bar_->add_child(std::make_unique<Container>(engine_));
        title_controls_ = root_->add_child(std::make_unique<Container>(engine_));
        title_label_ = title_bar_->add_child(std::make_unique<CaptionLabel>(engine_));
        title_label_->set_text(desc.title_utf8);
        title_label_->set_text_align(HAlign::Left, VAlign::Middle);
        title_label_->style_values().set_number(style_names::kTextEllipsis, 1.0f);
        for (int i = 0; i < 3; ++i)
            title_buttons_[i] = title_controls_->add_child(
                std::make_unique<CaptionButton>(engine_, i, caption_maximized_));

        title_buttons_[0]->on_click([this](Widget&) { minimize(); });
        title_buttons_[1]->on_click([this](Widget&) { toggle_maximize(); });
        title_buttons_[2]->on_click([this](Widget&) {
            if (accept_close_request()) request_close();
        });
        if (!style.resizable) title_buttons_[1]->set_visible(false);
        if (style.modal) title_buttons_[0]->set_visible(false);
        default_drag_band_ = true;
        set_resize_border(style.resizable ? 6 : 0);
    }
    layout_window();
    return true;
}

Widget* Window::configure_title_bar(bool centered, float custom_width, unsigned buttons) {
    if (!title_bar_) return nullptr;
    title_centered_ = centered;
    for (int i = 0; i < 3; ++i) title_buttons_[i]->set_visible((buttons & (1u << i)) != 0);
    return title_custom_slot(custom_width);
}

Widget* Window::title_custom_slot(float width) {
    if (!title_custom_) return nullptr;
    title_custom_width_ = std::max(0.0f, width);
    layout_window();
    invalidate();
    return title_custom_;
}

Widget* Window::title_part(int part) const {
    if (part == 0) return title_bar_;
    if (part == 1) return title_icon_;
    if (part == 2) return title_label_;
    return part >= 3 && part <= 5 ? title_buttons_[part-3] : nullptr;
}

bool Window::is_builtin_part(const Widget* w) const noexcept {
    if (w == nullptr) return false;
    return w == root_.get() || w == body_ || w == title_bar_ || w == title_icon_ ||
           w == title_custom_ || w == title_controls_ || w == title_label_ ||
           w == title_buttons_[0] || w == title_buttons_[1] || w == title_buttons_[2];
}

void Window::title_style_changed(Widget* part, std::string_view key) {
    if (part != title_bar_ && part != title_label_) return;
    if (part == title_bar_ && (key == style_names::kBorderColor || key == style_names::kBorderWidth)) {
        const auto& s = part->style_values();
        const auto color = s.color(style_names::kBorderColor, {});
        engine_.platform().set_frame_border_color(native_, s.number(style_names::kBorderWidth,0)>0 ? &color : nullptr);
    }
    layout_window();
    invalidate();
}

void Window::caption_tooltip(Widget& button, int command, bool dismiss) {
    if (!caption_tooltip_) return;
    if (command < 0) {
        caption_tooltip_(button, nullptr, false);
        return;
    }
    const char* english[] = {"Minimize", caption_maximized_ ? "Restore" : "Maximize", "Close"};
    const char* chinese[] = {"最小化", caption_maximized_ ? "还原" : "最大化", "关闭"};
    caption_tooltip_(button, (engine_.platform().chinese_ui() ? chinese : english)[command], dismiss);
}

void Window::sync_caption_state() {
    if (!title_bar_) return;
    const bool maximized = is_maximized();
    if (caption_maximized_ == maximized) return;
    caption_maximized_ = maximized;
    if (hover_ == title_buttons_[1]) caption_tooltip(*title_buttons_[1], 1, false);
    title_buttons_[1]->invalidate();
}

void Window::layout_window() {
    if (title_bar_) title_height_ = std::clamp(title_bar_->style_values().number("title-height", 34), 1.f, 256.f);
    root_->set_bounds({0.0f, -title_height_, client_.w, client_.h});
    if (title_bar_ == nullptr) return;
    const SizeF body_size = client_size();
    body_->set_bounds({0.0f, 0.0f, body_size.w, body_size.h});
    title_bar_->set_bounds({0.0f, -title_height_, client_.w, title_height_});
    const auto& s = title_bar_->style_values();
    const float button_width = std::clamp(s.number("title-button-width",46), 0.f, client_.w/3);
    const float inset = std::clamp(s.number("title-button-inset",0), 0.f, title_height_);
    float buttons_x = client_.w;
    for (int i = 2; i >= 0; --i) {
        const float width = title_buttons_[i]->visible() ? button_width : 0.0f;
        buttons_x -= width;
        title_buttons_[i]->set_bounds({buttons_x, inset - title_height_, width, title_height_ - inset});
    }
    title_controls_->set_bounds({buttons_x, -title_height_, client_.w - buttons_x, title_height_});
    const float icon_width = title_icon_->children().empty() ? 0.0f : 24.0f;
    const float height = std::clamp(s.number("title-content-height", kTitleContentHeight), 0.f, title_height_);
    const float content_y = -(title_height_ + height) * 0.5f;
    const float margin = s.number("title-icon-margin",12);
    place_title_slot(*title_icon_, {margin, content_y, icon_width, height});
    const float custom_x = s.number("title-content-x",margin+icon_width);
    const float custom_width = std::clamp(buttons_x - custom_x - 8.0f, 0.0f, title_custom_width_);
    const bool shrink = s.number("title-content-shrink",0) != 0;
    title_custom_->set_visible(shrink ? custom_width > 0 : custom_width >= title_custom_width_);
    title_custom_->set_clip_children(shrink);
    place_title_slot(*title_custom_, {custom_x, content_y, custom_width, height});
    const float title_left = custom_x + (title_custom_->visible() ? custom_width : 0.0f);
    const float right_reserve = std::max(0.0f, s.number("title-right-reserve", 0.0f));
    const float title_right = std::max(title_left, buttons_x - 12.0f - right_reserve);
    const float center = client_.w * 0.5f;
    const float half_width = std::min(center - title_left, title_right - center);
    const bool centered = title_centered_ && half_width > 0.0f;
    const float left = centered ? center - half_width : title_left;
    const float width = centered ? 2.0f * half_width : std::max(0.0f, title_right - title_left);
    title_label_->set_visible(width >= 24.0f);
    title_label_->set_text_align(title_centered_ ? HAlign::Center : HAlign::Left, VAlign::Middle);
    title_label_->set_bounds({left, -title_height_, width, title_height_});
    if (title_label_->style_values().has(style_names::kBackground))
        title_label_->set_bounds({title_left+8,-title_height_,std::max(0.f,title_right-title_left-16),title_height_});
    if (default_drag_band_)
        engine_.platform().set_drag_band(native_, {0.0f, 0.0f, client_.w, title_height_});
}

bool Window::caption_drag_at(float x, float y) {
    return !root_ || title_bar_ == nullptr || root_->hit_test(x, y - title_height_) == nullptr;
}

void Window::show(bool activate) {
    if (native_ != nullptr) engine_.platform().show_window(native_, activate);
}

PointF Window::client_origin_on_screen() {
    if (native_ == nullptr) return PointF{};
    PointF point = engine_.platform().client_origin_on_screen(native_);
    point.y += title_height_;
    return point;
}

bool Window::move_client_origin(PointF screen) {
    screen.y -= title_height_;
    return native_ && engine_.platform().move_client_origin(native_, screen);
}

void Window::destroy() {
    if (destroyed_) return;
    destroyed_ = true;
    focus_ = hover_ = pressed_ = last_click_widget_ = nullptr;

    cancel_frame();
    root_.reset();                 // 先拆控件树（控件析构要访问 engine 注册表）
    if (measure_surface_ != nullptr) {
        engine_.render().destroy_surface(measure_surface_);
        measure_surface_ = nullptr;
    }
    if (surface_) {
        engine_.render().destroy_surface(surface_.release());
        surface_.reset();
    }
    if (native_ != nullptr) {
        engine_.platform().destroy_window(native_);
        native_ = nullptr;
    }
}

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

// 无边框窗口动作
void Window::set_drag_band(const RectF& band) {
    default_drag_band_ = false;
    if (native_ == nullptr) return;
    engine_.platform().set_drag_band(native_, band);
}

void Window::set_resize_border(int pixels) {
    if (native_ == nullptr) return;
    engine_.platform().set_resize_border(native_, pixels);
}

void Window::minimize() {
    if (native_ != nullptr) engine_.platform().window_action(native_, WindowAction::Minimize);
}

void Window::toggle_maximize() {
    if (native_ == nullptr) return;
    engine_.platform().window_action(native_, WindowAction::ToggleMaximize);
    // 最大化/还原会改变客户区尺寸：系统随后会发 Resize，但无头环境（Xvfb 没有 WM）不会。
    // 这里主动对齐一次，让"点最大化后立刻取尺寸"也拿到正确值。
    const SizeF size = engine_.platform().client_size(native_);
    if (size.w > 0.0f && size.h > 0.0f && (size.w != client_.w || size.h != client_.h)) {
        handle_resize(static_cast<int>(size.w), static_cast<int>(size.h));
    }
}

bool Window::is_maximized() const {
    if (native_ == nullptr) return false;
    return engine_.platform().is_maximized(native_);
}

bool Window::accept_close_request() {
    if (destroyed_ || checking_close_) return false;
    auto hook = close_request_hook_;  // 回调可以撤销自己，模态确认也可能重入消息循环
    if (!hook) return true;
    begin_delivery();
    checking_close_ = true;
    const bool accepted = hook();
    checking_close_ = false;
    end_delivery();
    return accepted;
}

void Window::request_close() {
    if (native_ != nullptr) engine_.platform().window_action(native_, WindowAction::RequestClose);
}

void Window::set_topmost(bool topmost) {
    if (native_ == nullptr) return;
    if (engine_.platform().is_topmost(native_) != topmost) {
        engine_.platform().window_action(native_, WindowAction::ToggleTopmost);
    }
}

bool Window::toggle_topmost() {
    if (native_ == nullptr) return false;
    return engine_.platform().window_action(native_, WindowAction::ToggleTopmost) != 0;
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

// 焦点
/// 焦点变化必须让控件自己知道（不只是画个焦点环）：
/// 文本类控件要用它启停光标闪烁，而且这条路径要覆盖鼠标点击 / Tab / 程序化聚焦三种来源。
/// 顺序刻意是"先改 focused() 状态，再投事件"—— 控件在事件里查询 focused() 得到的
/// 一定是新状态（否则 FocusOut 里还会看到自己"仍然被聚焦"）。
void Window::set_focus(Widget* widget) {
    if (destroyed_ || focus_ == widget) return;
    // Closing a popup during its owner's destruction can try to focus that
    // owner again. Its public handle is still valid until the destructor ends.
    if (widget) {
        auto* node = widget;
        while (node) {
            if (node->destroy_pending()) return;
            if (!node->parent()) break;
            node = node->parent();
        }
        if (node != root_.get()) return;
    }
    ime_composing_ = false;
    suppress_accel_text_ = {};
    Widget* const previous = focus_;
    focus_ = widget;
    if (previous != nullptr) {
        previous->set_focused(false);
        previous->set_focus_visible(false);
        WidgetEventInfo info;
        info.kind = WidgetEventKind::FocusOut;
        previous->on_widget_event(info);
        // 先向注册类的 proc 派发焦点事件，再调用实例钩子。
        if (!previous->destroy_pending() && previous->focus_hook())
            previous->focus_hook()(*previous, false);
    }
    // FocusOut 回调可能重入修改了 focus_，仅在焦点仍指向 widget 时继续派发 FocusIn
    if (focus_ == widget && widget != nullptr) {
        widget->set_focused(true);
        widget->notify_ancestors(true);
        WidgetEventInfo info;
        info.kind = WidgetEventKind::FocusIn;
        widget->on_widget_event(info);
        if (focus_ == widget && !widget->destroy_pending() && widget->focus_hook())
            widget->focus_hook()(*widget, true);
    }
    invalidate();
    // 焦点换了 ⇒ "插入符在哪"的答案也换了（组字窗/候选窗要跟着新焦点控件）。
    // 顺序有意如此：在 FocusOut/FocusIn 都投完、focus_ 已经改好之后再问 ——
    // 反过来的话问到的还是旧控件的插入符（而那正是"切焦点后组字窗留在旧位置"的症状）。
    ime_update_spot();
}

void Window::focus_step(bool backward) {
    if (root_ == nullptr) return;
    std::vector<Widget*> order;
    root_->collect_focusable(order);
    if (order.empty()) {
        set_focus(nullptr);
        return;
    }

    size_t index = 0;
    bool found = false;
    if (focus_ != nullptr) {
        for (size_t i = 0; i < order.size(); ++i) {
            if (order[i] == focus_) { index = i; found = true; break; }
        }
    }
    if (!found) index = 0;

    const size_t count = order.size();
    const size_t next = backward ? (index + count - 1) % count : (index + 1) % count;
    set_focus(order[next]);
    order[next]->set_focus_visible(true);   // 键盘导航来的焦点才画焦点环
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

// 系统剪贴板（P2）：一行转发 —— 机制差异全在平台层（Win32 剪贴板 / X11 selection）
bool Window::clipboard_get_text(std::string& out_utf8) {
    return engine_.platform().clipboard_get_text(out_utf8);
}

bool Window::clipboard_set_text(std::string_view utf8) {
    return engine_.platform().clipboard_set_text(native_handle(), std::string(utf8));
}

// 悬停、光标与按下事件优先命中交互控件，避免装饰层遮挡输入。
// 没有交互目标时，仍向标签和面板等非交互控件派发移动和离开事件。
Widget* Window::pointer_target(float x, float y) {
    if (!root_) return nullptr;
    if (Widget* hit = root_->hit_test(x, y)) return hit;
    return root_->hit_test_any(x, y);
}

/// 从与悬停一致的 pointer_target 开始，在各控件的局部坐标中查询光标。
/// 负值表示继续查询父级，使滚动条和分割条等区域可以单独指定光标。
int Window::cursor_at(float x, float y) {
    if (!root_) return static_cast<int>(Cursor::Arrow);
    Widget* hit = pointer_target(x, y);
    for (Widget* w = hit; w != nullptr; w = w->parent()) {
        const int answer = w->query_cursor(x - w->bounds().x, y - w->bounds().y);
        if (answer >= 0) return answer;
    }
    return hit != nullptr ? static_cast<int>(hit->cursor()) : static_cast<int>(Cursor::Arrow);
}

void Window::apply_cursor_for(Widget* hovered, float x, float y) {
    if (native_ == nullptr) return;
    const int cursor = hovered != nullptr ? cursor_at(x, y) : static_cast<int>(Cursor::Arrow);
    if (cursor == applied_cursor_) return;      // 同一个光标：不重复推给平台
    applied_cursor_ = cursor;
    engine_.platform().set_cursor(native_, cursor);
}

/// 指针移动和离开事件沿父链广播，子控件覆盖滚动条或分割条时，
/// 父容器仍能更新对应区域的悬停状态。
void Window::deliver_pointer_chain(Widget* w, float x, float y, bool leave) {
    for (Widget* it = w; it != nullptr; it = it->parent()) {
        // The capture target already received this move before hover delivery.
        if (!leave && it == pressed_) continue;
        WidgetEventInfo info;
        info.kind = leave ? WidgetEventKind::PointerLeave : WidgetEventKind::PointerMove;
        stamp_mods(info);
        info.x = x - it->bounds().x;
        info.y = y - it->bounds().y;
        it->on_widget_event(info);
    }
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

bool Window::resize_host(SizeF logical, float scale) {
    if (!native_ || !engine_.platform().resize_host(native_, logical, scale)) return false;
    // Apply scale and size together. A rotation must not create an intermediate
    // surface at the old dimensions with the new density.
    begin_delivery();
    dpi_scale_ = scale;
    handle_resize(logical.w, logical.h);
    end_delivery();
    return true;
}

void Window::handle_resize(float w, float h) {
    client_ = SizeF{w, h};
    if (root_) layout_window();
    sync_caption_state();
    ensure_surface(w, h);
    if (body_) body_->notify_resize_tree();
    sync_native_hosts();
    if (resize_hook_) {
        const SizeF cs = client_size();
        resize_hook_(cs.w, cs.h);
    }
    invalidate();
    // 调整窗口大小后，重新查询插入符位置并同步输入法窗口。
    ime_update_spot();
}

void Window::inject_resize(int w, int h) {
    if (w <= 0 || h <= 0) return;
    begin_delivery();
    handle_resize(w, h + static_cast<int>(title_height_));
    end_delivery();
}

void Window::inject_activate(bool active) {
    Event ev{};
    ev.kind = active ? EventKind::FocusGained : EventKind::FocusLost;
    on_event(ev);
}

void Window::handle_dpi_changed(float scale) {
    const float clamped =
        (scale > 0.0f && std::isfinite(scale)) ? std::clamp(scale, 0.5f, 4.0f) : 1.0f;
    if (clamped == dpi_scale_) return;
    dpi_scale_ = clamped;
    if (root_) layout_window();
    ensure_surface(client_.w, client_.h);
    sync_native_hosts();
    ime_update_spot();
    invalidate();
}

void Window::inject_dpi_scale(float scale) {
    begin_delivery();
    handle_dpi_changed(scale);
    end_delivery();
}

// 拖动期间将移动事件送给按下的控件，悬停仍按实际命中目标更新。
// 移动与离开事件沿父链派发。控件内不同位置可使用不同光标，因此每次移动都重新查询。
void Window::handle_pointer_move(float x, float y, bool leaving) {
    pointer_x_ = x;
    pointer_y_ = y;
    if (!root_) return;
    Widget* target = leaving ? nullptr : pointer_target(x, y);

    if (pressed_ != nullptr && !leaving) {
        WidgetEventInfo info;
        info.kind = WidgetEventKind::PointerMove;
        stamp_mods(info);
        info.x = x - pressed_->bounds().x;
        info.y = y - pressed_->bounds().y;
        pressed_->on_widget_event(info);
    }

    if (hover_ == target) {
        // 指针下的控件没变：也要通知一次（位置变了），但不必走"离开/进入"那一段
        if (target != nullptr && target != pressed_) deliver_pointer_chain(target, x, y, false);
        apply_cursor_for(target, x, y);
        return;
    }

    if (hover_ != nullptr) {
        Widget* const leaving_widget = hover_;
        deliver_pointer_chain(leaving_widget, x, y, /*leave=*/true);
        leaving_widget->set_hovered(false);
    }
    hover_ = target;
    if (hover_ != nullptr) {
        Widget* const entering_widget = hover_;
        entering_widget->set_hovered(true);
        deliver_pointer_chain(entering_widget, x, y, false);
    }
    apply_cursor_for(hover_, x, y);
    invalidate();
}

void Window::handle_pointer_down(float x, float y) {
    if (!root_) return;
    Widget* target = root_->hit_test(x, y);

    // 单击可聚焦控件时转移焦点，单击空白处清除焦点。
    if (target && (target == focus_ || !target->pointer_focusable())) target->notify_ancestors(false);
    if (target != nullptr && target->pointer_focusable()) {
        set_focus(target);
        target->set_focus_visible(false);      // 鼠标来的焦点不画环（focus-visible 语义）
    } else if (target == nullptr) {
        set_focus(nullptr);
    }

    pressed_ = target;
    pressed_button_ = MouseButtonLeft;
    if (pressed_ != nullptr) {
        pressed_->set_pressed(true);
        // 局部坐标：涟漪这类"从点击点长出来"的效果需要它
        WidgetEventInfo info;
        info.kind = WidgetEventKind::PointerDown;
        info.button = MouseButtonLeft;
        stamp_mods(info);
        info.x = x - pressed_->bounds().x;
        info.y = y - pressed_->bounds().y;
        pressed_->on_widget_event(info);
        invalidate();
    }
}

/// 右键按下独立于 PointerDown，不触发 Activate。
void Window::handle_pointer_down_right(float x, float y) {
    if (!root_) return;
    Widget* target = root_->hit_test(x, y);
    if (target && (target == focus_ || !target->focusable())) target->notify_ancestors(false);
    if (target != nullptr && target->focusable()) {
        set_focus(target);
        target->set_focus_visible(false);
    }
    pressed_ = target;
    pressed_button_ = MouseButtonRight;
    if (pressed_ == nullptr) return;
    WidgetEventInfo info;
    info.kind = WidgetEventKind::PointerDownRight;
    info.button = MouseButtonRight;
    stamp_mods(info);
    info.x = x - target->bounds().x;
    info.y = y - target->bounds().y;
    target->on_widget_event(info);
    invalidate();
}

/// 双击只投给命中控件，不沿父链上浮，也不触发额外激活。
void Window::handle_pointer_double_click(float x, float y) {
    if (!root_) return;
    Widget* target = root_->hit_test(x, y);
    if (target == nullptr) return;
    WidgetEventInfo info;
    info.kind = WidgetEventKind::PointerDoubleClick;
    info.button = MouseButtonLeft;
    stamp_mods(info);
    info.x = x - target->bounds().x;
    info.y = y - target->bounds().y;
    target->on_widget_event(info);
    invalidate();
}

void Window::handle_pointer_up(float x, float y) {
    if (pressed_ == nullptr) return;
    Widget* const target = pressed_;
    const uint32_t button = pressed_button_;
    pressed_ = nullptr;
    pressed_button_ = 0;
    target->set_pressed(false);

    WidgetEventInfo info;
    info.kind = WidgetEventKind::PointerUp;
    info.button = button;
    stamp_mods(info);
    info.x = x - target->bounds().x;
    info.y = y - target->bounds().y;
    target->on_widget_event(info);

    // 激活时先切换选中态再通知回调。右键释放不激活控件。
    const bool left_button = button != MouseButtonRight;
    if (left_button && !target->destroy_pending() && root_ != nullptr &&
        root_->hit_test(x, y) == target) {
        target->activate();
    }
    invalidate();
}

void Window::handle_capture_lost() {
    if (pressed_ == nullptr) return;
    Widget* const target = pressed_;
    const uint32_t button = pressed_button_;
    pressed_ = nullptr;
    pressed_button_ = 0;
    target->set_pressed(false);

    WidgetEventInfo info;
    info.kind = WidgetEventKind::PointerUp;
    info.button = button;
    stamp_mods(info);
    info.x = pointer_x_ - target->bounds().x;
    info.y = pointer_y_ - target->bounds().y;
    target->on_widget_event(info);
    invalidate();
}

// 快捷键
namespace {
int32_t unambiguous_key_to_vk(Key key) noexcept {
    switch (key) {
        case Key::Backspace: return 0x08;
        case Key::Tab:       return 0x09;
        case Key::Enter:     return 0x0D;
        case Key::Escape:    return 0x1B;
        case Key::Space:     return 0x20;
        default:             return 0;
    }
}
} // namespace

int32_t Window::normalize_raw_key_code(int32_t raw_key_code) noexcept {
    int32_t kc = raw_key_code;
#ifndef _WIN32
    // X11 KeySym: 仅在非 Win32 上把小写字母 'a'..'z' (0x61..0x7A) 折为 'A'..'Z'；
    // Win32 上 0x70..0x7B 是 VK_F1..VK_F12（与 'p'..'z' 重叠），绝不可折叠。
    if (kc >= 'a' && kc <= 'z') return kc - 'a' + 'A';
#endif
    if (kc >= 0xFFBE && kc <= 0xFFC9) return 0x70 + (kc - 0xFFBE); // X11 XK_F1..XK_F12 -> 0x70..0x7B
    if (kc >= 0xFFCA && kc <= 0xFFD5) return 0x7C + (kc - 0xFFCA); // X11 XK_F13..XK_F24 -> 0x7C..0x87
    if (kc == 0xFF63 || kc == 0xFF9E) return 0x2D;                 // X11 XK_Insert/XK_KP_Insert -> 0x2D
    if (kc == 0xBF || kc == 0x1F) return '/';                      // VK_OEM_2 / Ctrl+/ -> '/'
    return kc;
}

int32_t Window::normalize_entry_key_code(int32_t key_code) noexcept {
    // 快捷键表项的 key_code 已经是跨平台规范码（'A'..'Z'、'0'..'9'、0x70..0x87 F1..F24 等）。
    // 严禁对表项做 'a'..'z' 折叠（否则 Linux 下 0x70..0x7A 的 F1..F11 会被误转成 'P'..'Z'），
    // 只做无歧义的 X11 功能键 / Insert / 斜杠规范化。
    if (key_code >= 0xFFBE && key_code <= 0xFFC9) return 0x70 + (key_code - 0xFFBE);
    if (key_code >= 0xFFCA && key_code <= 0xFFD5) return 0x7C + (key_code - 0xFFCA);
    if (key_code == 0xFF63 || key_code == 0xFF9E) return 0x2D;
    if (key_code == 0xBF || key_code == 0x1F) return '/';
    return key_code;
}

std::string Window::format_accel_hint(const AccelEntry& entry) {
    const char* key_name = nullptr;
    char dyn_buf[24] = {};

    switch (entry.key) {
        case Key::Tab:       key_name = "Tab"; break;
        case Key::Space:     key_name = "Space"; break;
        case Key::Enter:     key_name = "Enter"; break;
        case Key::Escape:    key_name = "Esc"; break;
        case Key::Left:      key_name = "Left"; break;
        case Key::Right:     key_name = "Right"; break;
        case Key::Up:        key_name = "Up"; break;
        case Key::Down:      key_name = "Down"; break;
        case Key::Backspace: key_name = "Backspace"; break;
        case Key::Delete:    key_name = "Delete"; break;
        case Key::Home:      key_name = "Home"; break;
        case Key::End:       key_name = "End"; break;
        case Key::PageUp:    key_name = "PageUp"; break;
        case Key::PageDown:  key_name = "PageDown"; break;
        case Key::Shift:     key_name = "Shift"; break;
        case Key::Control:   key_name = "Ctrl"; break;
        case Key::Menu:      key_name = "Alt"; break;
        case Key::Unknown:
        default:
            break;
    }

    if (key_name == nullptr && entry.key_code != 0) {
        const int32_t kc = normalize_entry_key_code(entry.key_code);
        if ((kc >= 'A' && kc <= 'Z') || (kc >= '0' && kc <= '9')) {
            dyn_buf[0] = static_cast<char>(kc);
            dyn_buf[1] = '\0';
            key_name = dyn_buf;
        } else if (kc >= 0x70 && kc <= 0x87) {
            std::snprintf(dyn_buf, sizeof(dyn_buf), "F%d", kc - 0x70 + 1);
            key_name = dyn_buf;
        } else if (kc >= 0x60 && kc <= 0x69) {
            std::snprintf(dyn_buf, sizeof(dyn_buf), "NumPad%d", kc - 0x60);
            key_name = dyn_buf;
        } else {
            switch (kc) {
                case 0x08: key_name = "Backspace"; break;
                case 0x09: key_name = "Tab"; break;
                case 0x0D: key_name = "Enter"; break;
                case 0x10: key_name = "Shift"; break;
                case 0x11: key_name = "Ctrl"; break;
                case 0x12: key_name = "Alt"; break;
                case 0x13: key_name = "Pause"; break;
                case 0x14: key_name = "CapsLock"; break;
                case 0x1B: key_name = "Esc"; break;
                case 0x20: key_name = "Space"; break;
                case 0x21: key_name = "PageUp"; break;
                case 0x22: key_name = "PageDown"; break;
                case 0x23: key_name = "End"; break;
                case 0x24: key_name = "Home"; break;
                case 0x25: key_name = "Left"; break;
                case 0x26: key_name = "Up"; break;
                case 0x27: key_name = "Right"; break;
                case 0x28: key_name = "Down"; break;
                case 0x2C: key_name = "PrintScreen"; break;
                case 0x2D: key_name = "Insert"; break;
                case 0x2E: key_name = "Delete"; break;
                case '/':  key_name = "/"; break;
                case 0x6A: key_name = "NumPad*"; break;
                case 0x6B: key_name = "NumPad+"; break;
                case 0x6D: key_name = "NumPad-"; break;
                case 0x6E: key_name = "NumPad."; break;
                case 0x6F: key_name = "NumPad/"; break;
                case 0xBA: case ';': key_name = ";"; break;
                case 0xBB: case '=': key_name = "="; break;
                case 0xBC:           key_name = ","; break;
                case 0xBD:           key_name = "-"; break;
                case 0xBE:           key_name = "."; break;
                case 0xC0:           key_name = "`"; break;
                case 0xDB:           key_name = "["; break;
                case 0xDC:           key_name = "\\"; break;
                case 0xDD:           key_name = "]"; break;
                case 0xDE:           key_name = "'"; break;
                default:
                    if (kc >= 0x21 && kc <= 0x7E) {
                        dyn_buf[0] = static_cast<char>(kc);
                        dyn_buf[1] = '\0';
                        key_name = dyn_buf;
                    } else {
                        std::snprintf(dyn_buf, sizeof(dyn_buf), "0x%02X",
                                      static_cast<unsigned>(kc));
                        key_name = dyn_buf;
                    }
                    break;
            }
        }
    }

    if (key_name == nullptr || key_name[0] == '\0') return {};

    std::string out;
    if ((entry.flags & kAccelCtrl) != 0)  out += "Ctrl+";
    if ((entry.flags & kAccelShift) != 0) out += "Shift+";
    if ((entry.flags & kAccelAlt) != 0)   out += "Alt+";
    out += key_name;
    return out;
}

void Window::set_accelerators(const AccelEntry* entries, size_t count) {
    accelerators_.clear();
    if (entries == nullptr || count == 0) return;
    accelerators_.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        AccelEntry e = entries[i];
        e.key_code = normalize_entry_key_code(e.key_code);
        if (e.key == Key::Unknown && e.key_code == 0) continue;
        accelerators_.push_back(e);
    }
}

void Window::clear_accelerators() {
    accelerators_.clear();
}

bool Window::try_dispatch_accelerators(Key key, int32_t norm_key_code, bool shift, bool ctrl,
                                       bool alt, bool fallback_pass) {
    if (destroyed_ || !command_hook_ || accelerators_.empty()) return false;

    const int32_t fallback_vk = (norm_key_code == 0) ? unambiguous_key_to_vk(key) : 0;

    uint32_t stack_cmds[8];
    size_t stack_count = 0;
    std::vector<uint32_t> overflow_cmds;

    for (const AccelEntry& e : accelerators_) {
        const bool is_fallback = (e.flags & kAccelFallback) != 0;
        if (is_fallback != fallback_pass) continue;

        const bool want_shift = (e.flags & kAccelShift) != 0;
        const bool want_ctrl  = (e.flags & kAccelCtrl) != 0;
        const bool want_alt   = (e.flags & kAccelAlt) != 0;
        if (shift != want_shift || ctrl != want_ctrl || alt != want_alt) continue;

        bool matched = false;
        if (e.key != Key::Unknown) {
            matched = (key == e.key);
            if (!matched && norm_key_code != 0) {
                if (e.key_code != 0) {
                    matched = (norm_key_code == e.key_code);
                } else {
                    const int32_t evk = unambiguous_key_to_vk(e.key);
                    if (evk != 0) matched = (norm_key_code == evk);
                }
            }
        } else if (e.key_code != 0) {
            if (norm_key_code != 0) {
                matched = (norm_key_code == e.key_code);
            } else if (fallback_vk != 0) {
                matched = (fallback_vk == e.key_code);
            }
        }
        if (!matched) continue;

        if (stack_count < 8 && overflow_cmds.empty()) {
            stack_cmds[stack_count++] = e.command_id;
        } else {
            if (overflow_cmds.empty()) {
                overflow_cmds.assign(stack_cmds, stack_cmds + stack_count);
            }
            overflow_cmds.push_back(e.command_id);
        }
    }

    const uint32_t* cmds = overflow_cmds.empty() ? stack_cmds : overflow_cmds.data();
    const size_t n = overflow_cmds.empty() ? stack_count : overflow_cmds.size();
    for (size_t i = 0; i < n; ++i) {
        if (destroyed_ || !command_hook_) return false;
        const auto hook = command_hook_;
        if (hook(cmds[i])) return true;
    }
    return false;
}

void Window::arm_accel_text_suppress(Key key, int32_t norm_key_code, bool shift, bool ctrl,
                                     bool alt) noexcept {
    suppress_accel_text_ = {};
    const bool is_space = (key == Key::Space || norm_key_code == 0x20);
    const bool is_letter = (norm_key_code >= 'A' && norm_key_code <= 'Z');
    const bool is_digit = (norm_key_code >= '0' && norm_key_code <= '9');
    const bool is_slash = (norm_key_code == '/');
    const bool is_oem =
        (norm_key_code >= 0xBA && norm_key_code <= 0xC0) ||
        (norm_key_code >= 0xDB && norm_key_code <= 0xDE);
    const bool is_f_or_nav =
        (key != Key::Unknown && key != Key::Space) ||
        (norm_key_code >= 0x70 && norm_key_code <= 0x87) ||
        (norm_key_code == 0x2D && !ctrl && !alt);
    const bool is_ascii_punct =
        !is_f_or_nav && !is_letter && !is_digit && !is_space && !is_slash &&
        norm_key_code >= 0x21 && norm_key_code <= 0x7E;

    if (!is_space && !is_letter && !is_digit && !is_slash && !is_oem && !is_ascii_punct) {
        return;
    }
    suppress_accel_text_.active = true;
    suppress_accel_text_.key = key;
    suppress_accel_text_.norm_key_code = norm_key_code;
    suppress_accel_text_.shift = shift;
    suppress_accel_text_.ctrl = ctrl;
    suppress_accel_text_.alt = alt;
}

bool Window::matches_suppressed_accel_text(const AccelTextSuppress& sup,
                                           const char* text_utf8) noexcept {
    if (!sup.active || text_utf8 == nullptr || text_utf8[0] == '\0' || text_utf8[1] != '\0') {
        return false;
    }
    const unsigned char ch = static_cast<unsigned char>(text_utf8[0]);
    if (sup.key == Key::Space || sup.norm_key_code == 0x20) {
        return ch == ' ';
    }
    const int32_t kc = sup.norm_key_code;
    if (kc >= 'A' && kc <= 'Z') {
        if (ch == static_cast<unsigned char>(kc)) return true;
        if (ch == static_cast<unsigned char>(kc - 'A' + 'a')) return true;
        if (sup.ctrl && ch == static_cast<unsigned char>(kc - 'A' + 1)) return true;
        return false;
    }
    if (kc >= '0' && kc <= '9') {
        if (ch == static_cast<unsigned char>(kc)) return true;
        if (sup.shift) {
            static constexpr char kShiftedDigits[10] = {
                ')', '!', '@', '#', '$', '%', '^', '&', '*', '('
            };
            if (ch == static_cast<unsigned char>(kShiftedDigits[kc - '0'])) return true;
        }
        if (sup.ctrl && ch >= 0x01u && ch <= 0x1Fu) return true;
        return false;
    }
    if (kc == '/') {
        return ch == '/' || ch == '?' || (sup.ctrl && ch == 0x1Fu);
    }
    switch (kc) {
        case 0xBA: return ch == ';' || ch == ':';
        case 0xBB: return ch == '=' || ch == '+';
        case 0xBC: return ch == ',' || ch == '<';
        case 0xBD: return ch == '-' || ch == '_' || (sup.ctrl && ch == 0x1Fu);
        case 0xBE: return ch == '.' || ch == '>';
        case 0xC0: return ch == '`' || ch == '~';
        case 0xDB: return ch == '[' || ch == '{' || (sup.ctrl && ch == 0x1Bu);
        case 0xDC: return ch == '\\' || ch == '|' || (sup.ctrl && ch == 0x1Cu);
        case 0xDD: return ch == ']' || ch == '}' || (sup.ctrl && ch == 0x1Du);
        case 0xDE: return ch == '\'' || ch == '"';
        default: break;
    }
    if (kc >= 0x21 && kc <= 0x7E) {
        if (ch == static_cast<unsigned char>(kc)) return true;
        if (sup.ctrl && kc == '-' && (ch == '_' || ch == 0x1Fu)) return true;
        if (sup.ctrl && ch >= 0x01u && ch <= 0x1Fu) return true;
    }
    return false;
}

bool Window::handle_back(Widget* target) {
    // The deepest host under the pointer or keyboard focus owns this request.
    // Without a target follow the unique visible branch. At a fork let the
    // common host decide, never pick one sibling by paint order.
    Widget* found = nullptr;
    for (auto* w = target; w; w = w->parent()) {
        if (!w->visible() || !w->enabled() || w->destroy_pending()) {
            found = nullptr;
            break;
        }
        if (!found && w->back_handler()) found = w;
    }
    const auto unique = [](auto&& visit, Widget* w, Widget*& candidate) -> bool {
        if (!w || !w->visible() || !w->enabled() || w->destroy_pending()) return true;
        Widget* child = nullptr;
        for (const auto& c : w->children()) {
            if (!visit(visit, c.get(), child)) {
                if (!w->back_handler()) return false;
                child = nullptr;
                break;
            }
        }
        if (child || w->back_handler()) {
            if (candidate) return false;
            candidate = child ? child : w;
        }
        return true;
    };
    if (!found && (!unique(unique, body_, found) || !found)) return false;
    invoke_callback("navigate_back", [found] { found->back_handler()(found->handle()); });
    return true;
}

void Window::handle_key_down(Key key, bool shift, bool ctrl, int32_t key_code) {
    const bool alt = mod_alt_;
    // 1) 清除上一击残留的快捷键 follow-up TextInput 抑制态
    suppress_accel_text_ = {};

    const int32_t norm_kc = normalize_raw_key_code(key_code);

    // 组字期间跳过快捷键，其他时候优先于焦点控件的 KeyDown 处理。
    if (!ime_composing_ &&
        try_dispatch_accelerators(key, norm_kc, shift, ctrl, alt, /*fallback_pass=*/false)) {
        if (!destroyed_) {
            arm_accel_text_suppress(key, norm_kc, shift, ctrl, alt);
        }
        return;
    }
    if (destroyed_) return;

    // 3) 应用级按键钩子（沿焦点控件父链）+ 焦点控件自身 KeyDown
    Widget* active_focus = (focus_ != nullptr && focus_->visible() && focus_->enabled() &&
                            !focus_->destroy_pending())
                               ? focus_
                               : nullptr;
    for (Widget* w = (active_focus != nullptr ? active_focus : body_); w != nullptr; w = w->parent()) {
        const Widget::KeyHandler& hook = w->key_hook();
        if (!hook) continue;
        if (hook(*w, key, shift, ctrl, alt)) return;
        if (destroyed_) return;
    }
    active_focus = (focus_ != nullptr && focus_->visible() && focus_->enabled() &&
                    !focus_->destroy_pending())
                       ? focus_
                       : nullptr;
    // Editors consume bare arrow keys. Give the host the chord after application hooks.
    if (!ime_composing_ && alt && !ctrl && !shift && key == Key::Left && handle_back(active_focus)) return;
    if (active_focus != nullptr) {
        WidgetEventInfo info;
        info.kind = WidgetEventKind::KeyDown;
        info.key = key;
        info.key_code = key_code;
        info.shift = shift;
        info.ctrl = ctrl;
        info.alt = alt;
        if (active_focus->on_widget_event(info)) return;
    }
    if (destroyed_) return;

    // 4) ALG_ACCEL_FALLBACK 后置快捷键派发（焦点控件未消费时才触发，让弹层/IntelliSense/EditBox 优先）
    if (!ime_composing_ &&
        try_dispatch_accelerators(key, norm_kc, shift, ctrl, alt, /*fallback_pass=*/true)) {
        if (!destroyed_) {
            arm_accel_text_suppress(key, norm_kc, shift, ctrl, alt);
        }
        return;
    }
    if (destroyed_) return;

    // 5) 窗口默认键盘行为（Tab / Space / Enter / Escape）
    switch (key) {
        case Key::Tab:
            focus_step(shift);
            break;
        case Key::Space:
        case Key::Enter:
            if (focus_ != nullptr && focus_->visible() && focus_->enabled() &&
                !focus_->destroy_pending()) {
                Widget* const target = focus_;
                target->set_pressed(true);        // 视觉上模拟一次按下
                target->activate();
                target->set_pressed(false);
                invalidate();
            }
            break;
        case Key::Escape:
            set_focus(nullptr);
            break;
        default:
            break;
    }
}

/// 滚轮：交给指针下那个控件，没人认领就沿父链上浮（嵌套滚动区靠这条），
/// 并统一写入当前 Shift/Ctrl/Alt 修饰键（支持 Shift 横滚、Alt 5× 快滚与 Ctrl 缩放）。
/// 没有控件认领也不算错误 —— 只是"这一滚没人要"。
void Window::handle_wheel(float x, float y, float notches) {
    if (!root_ || !root_->visible() || !root_->enabled() || notches == 0.0f) return;
    Widget* target = root_->hit_test(x, y);
    for (Widget* w = target; w != nullptr; w = w->parent()) {
        WidgetEventInfo info;
        info.kind = WidgetEventKind::Wheel;
        info.x = x - w->bounds().x;          // 局部坐标：每个控件的 proc 只认自己的坐标系
        info.y = y - w->bounds().y;
        info.delta = notches;
        stamp_mods(info);
        if (w->on_widget_event(info)) return;
    }
}

// 字符输入只发给当前焦点控件，不触发窗口快捷键
///
/// 与 handle_key_down 的分工是刻意的（两个库都没分清楚这条线）：
///   * KeyDown  → 窗口快捷键 + 归一化按键：导航（方向/Home/End/Tab）与删除（退格/Delete）
///   * TextInput→ 字符本身：插入（若本击键已被窗口快捷键消费，则吞掉匹配的 follow-up 字符）
///
/// 没有焦点控件时字符被丢弃：不是错误，只是"没人接收"。
void Window::handle_text_input(const char* text_utf8) {
    if (text_utf8 == nullptr || text_utf8[0] == '\0') {
        return;
    }
    if (suppress_accel_text_.active) {
        const bool suppress = matches_suppressed_accel_text(suppress_accel_text_, text_utf8);
        suppress_accel_text_ = {};
        if (suppress) return;
    }
    // 收到未被抑制的正式字符（含 IME 定稿提交），退出组字态
    ime_composing_ = false;
    if (focus_ == nullptr || !focus_->visible() || !focus_->enabled() ||
        focus_->destroy_pending()) {
        return;
    }
    WidgetEventInfo info;
    info.kind = WidgetEventKind::TextInput;
    info.text_utf8 = text_utf8;
    stamp_mods(info);
    focus_->on_widget_event(info);
}

// 沿父链查询插入符，将局部矩形换算为客户区坐标后交给平台。
// 组字串只发给焦点控件，已提交的字符统一走 handle_text_input。
bool Window::caret_rect_xywh(RectF& out, Widget** who) {
    for (Widget* w = focus_; w != nullptr; w = w->parent()) {
        RectF local{};
        if (!w->query_caret_rect(local)) continue;
        // bounds 已经是窗口客户区坐标，只有插入符矩形是控件局部坐标。
        const RectF bounds = w->bounds();
        out = RectF{bounds.x + local.x, bounds.y + local.y, local.w, local.h};
        if (who != nullptr) *who = w;      // 回答者（字体要跟着它）
        return true;
    }
    return false;
}

void Window::ime_update_spot() {
    if (native_ == nullptr) return;
    RectF caret{};
    Widget* who = nullptr;
    if (!caret_rect_xywh(caret, &who)) return;   // 没人认领：不要去动输入法的窗
    // 组字窗/候选窗的字体跟着"回答插入符位置的那个控件"（不是焦点控件：
    // 插入符可能是祖先控件答的）。没有字体信息时传空/0，平台自己退回缺省。
    const char* family = "";
    float size = 0.0f;
    if (who != nullptr) {
        who->sync_typography();                  // 把样式属性里的排版落进 style_
        family = who->style().font_family_utf8.c_str();
        size = who->style().size;
    }
    engine_.platform().ime_set_spot(native_, caret.x, caret.y + title_height_, caret.h, family, size);
}

void Window::ime_notify(bool commit) {
    if (native_ == nullptr) return;
    engine_.platform().ime_notify(native_, commit);
}

void Window::handle_ime_start(int32_t flags) {
    (void)flags;
    ime_composing_ = true;
    ime_update_spot();
    if (focus_ == nullptr || !focus_->visible() || !focus_->enabled() || focus_->destroy_pending()) return;
    WidgetEventInfo info;
    info.kind = WidgetEventKind::ImeStart;
    focus_->on_widget_event(info);
}

void Window::handle_ime_composition(const char* text_utf8, int32_t caret, int32_t flags) {
    ime_composing_ = (text_utf8 != nullptr && text_utf8[0] != '\0');
    if (focus_ == nullptr || !focus_->visible() || !focus_->enabled() || focus_->destroy_pending()) return;
    ime_update_spot();
    WidgetEventInfo info;
    info.kind = WidgetEventKind::ImeComposition;
    info.text_utf8 = text_utf8 != nullptr ? text_utf8 : "";
    info.caret = caret;
    info.ime_flags = flags;
    focus_->on_widget_event(info);
}

void Window::handle_ime_cancel() {
    ime_composing_ = false;
    if (focus_ == nullptr || focus_->destroy_pending()) return;
    WidgetEventInfo info;
    info.kind = WidgetEventKind::ImeCancel;
    focus_->on_widget_event(info);
}
/// 记录嵌套派发深度，处理回调中再次注入事件或触发重绘的情况。
void Window::begin_delivery() { ++delivery_depth_; }

void Window::end_delivery() {
    if (delivery_depth_ > 0) --delivery_depth_;
    if (delivery_depth_ == 0) sweep_destroyed();
}

/// 清除窗口对已销毁控件的悬停、按下和焦点引用。
void Window::forget_widget(Widget* w) {
    pointers_.forget(w->handle());
    w->preview_touch(false);
    if (focus_ == w) set_focus(nullptr);
    if (hover_ == w) {
        w->set_hovered(false);
        hover_ = nullptr;
    }
    if (pressed_ == w) {
        w->set_pressed(false);
        pressed_ = nullptr;
        pressed_button_ = 0;
    }
    if (last_click_widget_ == w) last_click_widget_ = nullptr;
}

/// 销毁前清除指向整棵子树的窗口状态，避免悬停和焦点仍引用已析构的后代。
void Window::forget_subtree(Widget* w) {
    if (w == nullptr) return;
    forget_widget(w);
    for (const auto& child : w->children()) forget_subtree(child.get());
}

bool Window::transfer_content(Widget& content, Widget& parent) {
    auto* destination = parent.window();
    if (content.window() != this || !content.parent() || !destination ||
        &destination->engine() != &engine_ || destroyed_ || destination->destroyed_) return false;
    const auto live_ancestry = [&content](Widget* node, bool reject_content) {
        for (; node; node = node->parent())
            if (node->destroy_pending() || (reject_content && node == &content)) return false;
        return true;
    };
    if (!live_ancestry(&content, false) || !live_ancestry(&parent, true)) return false;
    if (content.parent() == &parent) return true;

    // Focus-out may call application code. Keep both trees alive during the transfer.
    begin_delivery();
    if (destination != this) destination->begin_delivery();
    bool moved = false;
    try {
        forget_subtree(&content);
        if (live_ancestry(&content, false) && live_ancestry(&parent, true)) {
            moved = content.reparent_to(parent);
            if (moved) {
                invalidate();
                destination->invalidate();
            }
        }
    } catch (...) {
        if (destination != this) destination->end_delivery();
        end_delivery();
        throw;
    }
    if (destination != this) destination->end_delivery();
    end_delivery();
    return moved;
}

/// 在事件派发结束后再析构控件，避免回调中的销毁操作使 children_ 迭代器失效。
void Window::sweep_destroyed() {
    if (root_ == nullptr) return;
    std::vector<std::unique_ptr<Widget>> doomed;
    root_->take_destroy_pending(doomed);
    if (doomed.empty()) return;
    for (const auto& w : doomed) forget_subtree(w.get());   // 先摘裸指针（整棵子树），再析构
    doomed.clear();                                        // 析构 → 从引擎注册表注销
    sync_native_hosts();
    invalidate();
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

// 事件入口
void Window::on_event(const Event& ev) {
    // 原生窗口销毁时可能同步派发关闭事件，此时窗口已从待关闭队列移除。
    // 忽略析构期间的回调，避免重新入队或递归修改窗口列表。
    if (destroyed_) return;

    //  安全点：上一次关掉的窗口要在这里才真正析构 —— 绝不能在它自己的事件派发里析构它
    //    （`Engine::windows_` 是 `unique_ptr` 容器，erase = delete this，之后还在用成员 ⇒ UAF）。
    engine_.sweep_closed_windows(this);
    begin_delivery();
    // 保存/恢复修饰键，防止重入平台事件（如回调中触发 WM_CAPTURECHANGED）冲掉外层修饰键状态
    const bool saved_shift = mod_shift_;
    const bool saved_ctrl = mod_ctrl_;
    const bool saved_alt = mod_alt_;
    mod_shift_ = ev.shift;
    mod_ctrl_ = ev.ctrl;
    mod_alt_ = ev.alt;
    const float y = ev.y - title_height_;
    switch (ev.kind) {
        case EventKind::Paint:        handle_paint(ev); break;
        case EventKind::Resize:       handle_resize(ev.width, ev.height); break;
        case EventKind::DpiChanged:   handle_dpi_changed(ev.delta); break;
        case EventKind::WindowStateChanged: sync_caption_state(); break;
        case EventKind::PointerMove:  handle_pointer_move(ev.x, y, false); break;
        case EventKind::PointerLeave: handle_pointer_move(-1.0f, -1.0f, true); break;
        case EventKind::PointerDown:  handle_pointer_down(ev.x, y); break;
        case EventKind::NavigateBack: handle_back(body_ ? body_->hit_test(ev.x, y) : nullptr); break;
        case EventKind::PointerDownRight: handle_pointer_down_right(ev.x, y); break;
        case EventKind::PointerDoubleClick: handle_pointer_double_click(ev.x, y); break;
        case EventKind::PointerUp:    handle_pointer_up(ev.x, y); break;
        case EventKind::CaptureLost:  pointers_.cancel(*this); handle_capture_lost(); break;
        case EventKind::KeyDown:      handle_key_down(ev.key, ev.shift, ev.ctrl, ev.key_code); break;
        case EventKind::TextInput:    handle_text_input(ev.text_utf8); break;
        case EventKind::ImeStart:     handle_ime_start(ev.ime_flags); break;
        case EventKind::ImeComposition:
            handle_ime_composition(ev.text_utf8, ev.caret, ev.ime_flags);
            break;
        case EventKind::ImeCancel:    handle_ime_cancel(); break;
        case EventKind::Wheel:        handle_wheel(ev.x, y, ev.delta); break;
        case EventKind::Timer:        advance_animation(ev.delta > 0.0f ? ev.delta : 16.0f); break;
        case EventKind::FocusGained:
            if (!active_) {
                active_ = true;
                if (activate_hook_) activate_hook_(true);
                invalidate();
            }
            break;
        case EventKind::FocusLost:
            pointers_.cancel(*this);
            ime_composing_ = false;
            suppress_accel_text_ = {};
            if (active_) {
                active_ = false;
                if (activate_hook_) activate_hook_(false);
                invalidate();
            }
            break;
        case EventKind::Close:
            pointers_.cancel(*this);
            close_request_hook_ = nullptr;
            // 顶层窗即将销毁前提前归还带 RestoreOnDetach 的外部挂接窗口，防止连带销毁外部进程窗口
            if (!native_hosts_.empty()) {
                const auto snapshot = native_hosts_;
                for (NativeHost* h : snapshot) {
                    if (h != nullptr) h->detach_for_window_close();
                }
            }
            if (auto hook = std::move(close_hook_)) hook();
            // 由引擎登记关闭请求，在事件派发结束后处理窗口析构和消息循环退出。
            engine_.on_window_close(this);
            break;
        default:                      break;      // 此处不处理焦点和 DPI 事件。
    }
    mod_shift_ = saved_shift;
    mod_ctrl_ = saved_ctrl;
    mod_alt_ = saved_alt;
    end_delivery();
}

// 测试钩子
void Window::inject_mouse(int evt, float x, float y) {
    dispatch_mouse(evt, x, y);
}

/// 普通注入入口重置修饰键。dispatch_mouse 也用于带修饰键的注入，不能在其中重置。
void Window::dispatch_mouse(int evt, float x, float y, bool keep_mods) {
    if (!keep_mods) {
        mod_shift_ = false;
        mod_ctrl_ = false;
        mod_alt_ = false;
    }
    begin_delivery();
    switch (evt) {
        case 0: handle_pointer_move(x, y, false); break;
        case 1: handle_pointer_down(x, y); break;
        case 2: handle_pointer_up(x, y); break;
        case 3: handle_pointer_down_right(x, y); break;    // 自检用：右键按下
        default: break;
    }
    end_delivery();
}

/// 显式注入一次双击：先落记账（这样紧跟其后的"两次真实点击"也算同一串手势），
/// 再走与系统原生双击同一条投递路径。
void Window::inject_double_click(float x, float y) {
    begin_delivery();
    last_click_widget_ = root_ != nullptr ? root_->hit_test(x, y) : nullptr;
    last_click_x_ = x;
    last_click_y_ = y;
    last_click_ms_ = now_ms();
    handle_pointer_double_click(x, y);
    end_delivery();
}

void Window::inject_mouse_ex(int evt, float x, float y, bool shift, bool ctrl, bool alt) {
    mod_shift_ = shift;
    mod_ctrl_ = ctrl;
    mod_alt_ = alt;
    dispatch_mouse(evt, x, y, /*keep_mods=*/true);   // 修饰键已就位，别再被清掉
}

void Window::inject_key(Key key, bool shift, int32_t key_code) {
    const bool saved_shift = mod_shift_;
    const bool saved_ctrl = mod_ctrl_;
    const bool saved_alt = mod_alt_;
    mod_shift_ = shift;
    mod_ctrl_ = false;
    mod_alt_ = false;
    begin_delivery();
    handle_key_down(key, shift, false, key_code);
    end_delivery();
    mod_shift_ = saved_shift;
    mod_ctrl_ = saved_ctrl;
    mod_alt_ = saved_alt;
}

void Window::inject_key_ex(Key key, bool shift, bool ctrl, bool alt, int32_t key_code) {
    // 与 on_event 保持完全一致：临时写入窗口修饰键状态并在投递后还原
    const bool saved_shift = mod_shift_;
    const bool saved_ctrl = mod_ctrl_;
    const bool saved_alt = mod_alt_;
    mod_shift_ = shift;
    mod_ctrl_ = ctrl;
    mod_alt_ = alt;
    begin_delivery();
    handle_key_down(key, shift, ctrl, key_code);
    end_delivery();
    mod_shift_ = saved_shift;
    mod_ctrl_ = saved_ctrl;
    mod_alt_ = saved_alt;
}

void Window::inject_text(const char* text_utf8) {
    const bool saved_shift = mod_shift_;
    const bool saved_ctrl = mod_ctrl_;
    const bool saved_alt = mod_alt_;
    mod_shift_ = false;
    mod_ctrl_ = false;
    mod_alt_ = false;
    begin_delivery();
    handle_text_input(text_utf8);
    end_delivery();
    mod_shift_ = saved_shift;
    mod_ctrl_ = saved_ctrl;
    mod_alt_ = saved_alt;
}

void Window::inject_text_ex(const char* text_utf8, bool shift, bool ctrl, bool alt) {
    // `handle_text_input` 用 `stamp_mods` 读窗口状态（与平台事件同一条通路 —— Win32 的
    // WM_CHAR 也是去查 GetKeyState），所以这里整份写、投完还原。
    // "还原"是为了不让这次调用的修饰键粘到下一次注入上（无修饰键的注入必须自己写全零，
    // 见 inject_mouse 顶部那段说明）。
    const bool saved_shift = mod_shift_;
    const bool saved_ctrl = mod_ctrl_;
    const bool saved_alt = mod_alt_;
    mod_shift_ = shift;
    mod_ctrl_ = ctrl;
    mod_alt_ = alt;
    begin_delivery();
    handle_text_input(text_utf8);
    end_delivery();
    mod_shift_ = saved_shift;
    mod_ctrl_ = saved_ctrl;
    mod_alt_ = saved_alt;
}

void Window::inject_tick(float dt_ms) {
    // 注入事件绕过 on_event 直接调用处理器，也需要在派发结束后清理已关闭的窗口。
    engine_.sweep_closed_windows(this);
    advance_animation(dt_ms, true);
}

void Window::inject_wheel(float x, float y, float notches) {
    begin_delivery();
    handle_wheel(x, y, notches);
    end_delivery();
}

// 输入法组字的注入（测试/自检；与 inject_double_click 同一个理由）
// 组字的真源头在平台输入法，无头环境里既装不了也不该依赖它 —— 所以"平台 → 焦点控件"
// 这一段留成可注入的。注意这三条不经过平台：后端那一半（组字窗定位）由
// 各自的"真后端断言"覆盖（Win32 用 `ImmGetCompositionWindow` 读回来比对；
// X11 没有输入法时就只能验证"退回 XLookupString"那条路，见 §七 的缺口清单）。
void Window::inject_ime_start(int32_t flags) {
    begin_delivery();
    handle_ime_start(flags);
    end_delivery();
}

void Window::inject_ime_composition(const char* text_utf8, int32_t caret, int32_t flags) {
    begin_delivery();
    handle_ime_composition(text_utf8, caret, flags);
    end_delivery();
}

void Window::inject_ime_cancel() {
    begin_delivery();
    handle_ime_cancel();
    end_delivery();
}

NativeHandle Window::native_handle_info() const {
    if (native_ == nullptr) return NativeHandle{};
    return engine_.platform().window_native_handle(native_);
}

void Window::register_native_host(NativeHost* host) {
    if (host == nullptr) return;
    if (std::find(native_hosts_.begin(), native_hosts_.end(), host) == native_hosts_.end()) {
        native_hosts_.push_back(host);
    }
}

void Window::unregister_native_host(NativeHost* host) {
    native_hosts_.erase(std::remove(native_hosts_.begin(), native_hosts_.end(), host),
                        native_hosts_.end());
}

void Window::sync_native_hosts() {
    if (destroyed_ || syncing_native_hosts_ || native_hosts_.empty() || body_ == nullptr) return;
    syncing_native_hosts_ = true;

    struct VisibleHostEntry {
        NativeHost* host = nullptr;
        int32_t     order = 0;
        RectF       logical_rect{};
        RectF       logical_clip{};
    };
    struct OpaqueEntry {
        const Widget* widget = nullptr;
        int32_t       order = 0;
        RectF         clipped_rect{};
    };

    auto is_ancestor = [](const Widget* maybe_anc, const Widget* node) {
        for (const Widget* cur = node; cur != nullptr; cur = cur->parent()) {
            if (cur == maybe_anc) return true;
        }
        return false;
    };
    auto is_transparent_layout = [](std::string_view name) {
        return name == "algui.row" || name == "algui.column" || name == "algui.grid" ||
               name == "algui.anchor" || name == "algui.scroll_view" || name == "algui.splitter" ||
               name == "algui.dock" || name == "algui.dock_guides" || name == "algui.mdi_workspace";
    };
    auto is_opaque_occluder = [&](const Widget* w) {
        const Color sbg = w->style_values().color(style_names::kBackground, Color{0, 0, 0, 0});
        switch (w->kind()) {
            case WidgetKind::NativeHost:
            case WidgetKind::Button:
            case WidgetKind::EditBox:
                return true;
            case WidgetKind::Label:
                return !w->text().empty() || w->bg().a > 0 || sbg.a > 0;
            case WidgetKind::Container:
                return w->bg().a > 0 || sbg.a > 0;
            case WidgetKind::Custom: {
                const auto* cw = static_cast<const CustomWidget*>(w);
                if (w->style_values().number("native-occlude-transparent", 0.0f) != 0.0f) return false;
                if (is_transparent_layout(cw->class_name()) && sbg.a == 0) return false;
                return true;
            }
        }
        return false;
    };
    auto to_pixel_rect = [this](const RectF& r) {
        const float s = dpi_scale_;
        const float x0 = std::floor(r.x * s + 0.5f);
        const float y0 = std::floor((r.y + title_height_) * s + 0.5f);
        const float x1 = std::floor((r.x + r.w) * s + 0.5f);
        const float y1 = std::floor((r.y + r.h + title_height_) * s + 0.5f);
        return RectF{x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0)};
    };

    std::vector<VisibleHostEntry> visible_hosts;
    std::vector<OpaqueEntry> opaques;
    int32_t order_counter = 0;
    const RectF body_clip{0.0f, 0.0f, client_.w, std::max(0.0f, client_.h - title_height_)};

    std::function<void(Widget*, const RectF&)> walk = [&](Widget* w, const RectF& parent_clip) {
        if (w == nullptr || !w->visible() || w->destroy_pending()) return;
        const int32_t my_order = ++order_counter;
        const RectF clipped_self = clip_to(w->bounds(), parent_clip);

        if (w->kind() == WidgetKind::NativeHost) {
            visible_hosts.push_back(VisibleHostEntry{
                static_cast<NativeHost*>(w), my_order, w->bounds(), clipped_self});
        }
        if (!empty(clipped_self) && is_opaque_occluder(w)) {
            opaques.push_back(OpaqueEntry{w, my_order, clipped_self});
        }

        const RectF child_clip = w->clip_children() ? clipped_self : parent_clip;
        if (empty(child_clip)) return;
        const auto& kids = w->children();
        for (size_t i = 0; i < kids.size(); ++i) {
            walk(kids[i].get(), child_clip);
        }
    };
    walk(body_, body_clip);

    // 1) 未进入可见遍历（自身隐藏/祖先隐藏/父视口为空/待销毁）的宿主全部同步为隐藏态
    const auto all_hosts = native_hosts_;
    for (NativeHost* h : all_hosts) {
        if (h == nullptr) continue;
        const bool is_vis = std::any_of(visible_hosts.begin(), visible_hosts.end(),
                                        [h](const VisibleHostEntry& e) { return e.host == h; });
        if (!is_vis) {
            NativeHostSnapshot snap{};
            snap.logical_rect = h->bounds();
            snap.pixel_rect = to_pixel_rect(h->bounds());
            snap.dpi_scale = dpi_scale_;
            snap.visible = false;
            const Color bg = h->style_values().color(style_names::kBackground, h->bg());
            h->apply_sync(snap, bg, nullptr);
        }
    }

    // 2) 可见宿主按"从顶到底"顺序同步：既对齐 OS 兄弟 Z-order，也扣减全部更高层自绘遮挡区
    void* higher_platform_host = nullptr;
    for (int32_t idx = static_cast<int32_t>(visible_hosts.size()) - 1; idx >= 0; --idx) {
        const VisibleHostEntry& entry = visible_hosts[static_cast<size_t>(idx)];
        NativeHostSnapshot snap{};
        snap.logical_rect = entry.logical_rect;
        snap.clip_rect = entry.logical_clip;
        snap.pixel_rect = to_pixel_rect(entry.logical_rect);
        snap.pixel_clip = to_pixel_rect(entry.logical_clip);
        snap.dpi_scale = dpi_scale_;
        snap.z_order = idx;
        snap.visible = !empty(snap.pixel_clip);

        if (snap.visible) {
            for (const OpaqueEntry& op : opaques) {
                if (op.order <= entry.order) continue;
                if (op.widget == entry.host) continue;
                if (is_ancestor(op.widget, entry.host) || is_ancestor(entry.host, op.widget)) {
                    continue;
                }
                const RectF hit = clip_to(op.clipped_rect, entry.logical_clip);
                if (empty(hit)) continue;
                const RectF px_hit = to_pixel_rect(hit);
                const RectF rel{px_hit.x - snap.pixel_clip.x, px_hit.y - snap.pixel_clip.y,
                                px_hit.w, px_hit.h};
                if (empty(rel)) continue;
                // 去重：若该矩形已被先前记录的更高层外框完全覆盖（如 mdi_child 及其内部子控件），跳过
                const bool covered = std::any_of(
                    snap.occluders.begin(), snap.occluders.end(), [&rel](const RectF& prev) {
                        return rel.x >= prev.x && rel.y >= prev.y &&
                               rel.x + rel.w <= prev.x + prev.w &&
                               rel.y + rel.h <= prev.y + prev.h;
                    });
                if (!covered) snap.occluders.push_back(rel);
            }
        }

        const Color bg =
            entry.host->style_values().color(style_names::kBackground, entry.host->bg());
        entry.host->apply_sync(snap, bg, higher_platform_host);
        if (entry.host->platform_host() != nullptr && snap.visible) {
            higher_platform_host = entry.host->platform_host();
        }
    }

    syncing_native_hosts_ = false;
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
