#include "core/window.h"

#include "core/engine.h"
#include "core/widget.h"

#include <chrono>
#include <vector>

namespace alg {

double Window::now_ms() {
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double, std::milli>(clock::now().time_since_epoch()).count();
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

} // namespace alg
