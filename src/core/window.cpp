#include "core/window.h"

#include "core/engine.h"
#include "core/native_host.h"
#include "core/widget.h"
#include "core/widget_class.h"
#include "widgets/widgets.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace alg {
namespace {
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
} // namespace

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

// 系统剪贴板（P2）：一行转发 —— 机制差异全在平台层（Win32 剪贴板 / X11 selection）
bool Window::clipboard_get_text(std::string& out_utf8) {
    return engine_.platform().clipboard_get_text(out_utf8);
}

bool Window::clipboard_set_text(std::string_view utf8) {
    return engine_.platform().clipboard_set_text(native_handle(), std::string(utf8));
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

} // namespace alg
