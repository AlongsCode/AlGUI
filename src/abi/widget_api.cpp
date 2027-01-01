#include "access.h"
#include <algui/algui_navigation.h>
#include "../../extras/shared/abi_size.h"
#include "core/engine.h"
#include "core/style_names.h"
#include "core/widget.h"
#include "core/widget_class.h"
#include "core/window.h"
#include "widgets/widgets.h"
#include <memory>

using namespace algui::abi;

namespace {
alg_widget create_widget(alg_widget parent, const alg_rect* rect, int kind, const char* text) {
    alg::Widget* p = as_widget(parent);
    if (p == 0) return 0;

    alg::Engine& engine = p->engine();
    std::unique_ptr<alg::Widget> widget;
    switch (kind) {
        case ALG_WIDGET_CONTAINER: widget = std::make_unique<alg::Container>(engine); break;
        case ALG_WIDGET_LABEL:     widget = std::make_unique<alg::Label>(engine); break;
        case ALG_WIDGET_BUTTON:    widget = std::make_unique<alg::Button>(engine); break;
        default: set_global_error("未知控件类型"); return 0;
    }
    if (rect != nullptr) widget->set_bounds(to_rect(*rect));
    if (text != nullptr) widget->set_text(text);

    alg::Widget* added = p->add_child(std::move(widget));
    return widget_handle(added);
}

struct ClickBridge {
    alg_click_fn fn = nullptr;
    void*        user = nullptr;
};

/// 按键钩子的桥（与 ClickBridge 同理：C 函数指针带不了闭包）
struct KeyBridge {
    alg_key_fn fn = nullptr;
    void*      user = nullptr;
};

/// 焦点回调适配
struct FocusBridge {
    alg_focus_fn fn = nullptr;
    void*        user = nullptr;
};
} // namespace

extern "C" {

// 控件
alg_widget ALG_CALL alg_container_create(alg_widget parent, const alg_rect* rect) {
    return create_widget(parent, rect, ALG_WIDGET_CONTAINER, nullptr);
}

alg_widget ALG_CALL alg_label_create(alg_widget parent, const alg_rect* rect, const char* text_utf8) {
    return create_widget(parent, rect, ALG_WIDGET_LABEL, text_utf8);
}

alg_widget ALG_CALL alg_button_create(alg_widget parent, const alg_rect* rect, const char* text_utf8) {
    return create_widget(parent, rect, ALG_WIDGET_BUTTON, text_utf8);
}

void ALG_CALL alg_widget_destroy(alg_widget widget) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr) return;
    alg::Window* win = w->window();
    if (win != nullptr && win->is_builtin_part(w)) {
        set_global_error("alg_widget_destroy: 窗口根容器或内建标题栏部件不能直接销毁");
        return;
    }
    // 事件投递期间（控件在自己的回调里销毁自己）不能立刻析构：
    // 那一刻上层正在遍历 children_，删掉就把迭代器弄坏了 —— 交给窗口在安全点收尾。
    if (win != nullptr && w->parent() != nullptr && win->in_delivery()) {
        w->request_destroy();
        return;
    }
    // 销毁前清除窗口持有的焦点、悬停与按下状态，避免后续事件访问已销毁的控件。
    if (auto owned = w->detach_from_parent()) {
        // Match deferred teardown: detach before focus callbacks, so the
        // disappearing subtree can no longer acquire focus.
        if (win != nullptr) win->forget_subtree(owned.get());
        owned.reset();          // 析构 → 从引擎注册表注销
    } else {
        set_global_error("alg_widget_destroy: 该控件没有父节点（根容器不能这样销毁）");
    }
}

void ALG_CALL alg_widget_set_text(alg_widget widget, const char* text_utf8) {
    try {
        if (alg::Widget* w = as_widget(widget)) {
            w->set_text(text_utf8 != nullptr ? text_utf8 : "");
            w->invalidate();
        }
    } catch (...) {
        set_global_error("alg_widget_set_text 异常");
    }
}

void ALG_CALL alg_widget_set_bounds(alg_widget widget, const alg_rect* rect) {
    if (alg::Widget* w = as_widget(widget); w != nullptr && rect != nullptr) w->set_bounds(to_rect(*rect));
}

void ALG_CALL alg_widget_notify_resize(alg_widget widget) {
    if (alg::Widget* w = as_widget(widget)) {
        w->notify_resize_tree();
        if (alg::Window* win = w->window()) win->sync_native_hosts();
    }
}

void ALG_CALL alg_widget_set_visible(alg_widget widget, int visible) {
    if (alg::Widget* w = as_widget(widget)) w->set_visible(visible != 0);
}

int32_t ALG_CALL alg_widget_is_visible(alg_widget widget) {
    const auto* w = reinterpret_cast<const alg::Widget*>(
        alg::widget_handles().get(static_cast<alg::Handle>(widget), alg::HandleTag::Widget));
    return (w != nullptr && w->visible()) ? 1 : 0;
}

void ALG_CALL alg_widget_set_enabled(alg_widget widget, int enabled) {
    if (alg::Widget* w = as_widget(widget)) w->set_enabled(enabled != 0);
}

void ALG_CALL alg_widget_set_bg_color(alg_widget widget, alg_color color) {
    if (alg::Widget* w = as_widget(widget)) w->set_bg(to_color(color));
}

void ALG_CALL alg_widget_set_text_color(alg_widget widget, alg_color color) {
    if (alg::Widget* w = as_widget(widget)) w->set_fg(to_color(color));
}

void ALG_CALL alg_widget_set_font_size(alg_widget widget, float size) {
    // 排版四个属性都走命名样式属性：这样"代码里设的"和"样式表里写的"是同一件事，
    // 不会出现"CSS 改了字号，但某个 setter 记的旧值又把它盖回去"。
    if (alg::Widget* w = as_widget(widget); w != nullptr && size > 0.0f) {
        w->style_values().set_number(alg::style_names::kFontSize, size);
        w->sync_typography();
        w->invalidate();
    }
}

void ALG_CALL alg_widget_set_font_family(alg_widget widget, const char* family_utf8) {
    if (alg::Widget* w = as_widget(widget); w != nullptr && family_utf8 != nullptr) {
        w->style_values().set_string(alg::style_names::kFontFamily, family_utf8);
        w->sync_typography();
        w->invalidate();
    }
}

void ALG_CALL alg_widget_set_font_weight(alg_widget widget, int32_t weight) {
    if (alg::Widget* w = as_widget(widget)) {
        w->style_values().set_number(alg::style_names::kFontWeight, static_cast<float>(weight));
        w->sync_typography();
        w->invalidate();
    }
}

void ALG_CALL alg_widget_set_font_italic(alg_widget widget, int italic) {
    if (alg::Widget* w = as_widget(widget)) {
        w->style_values().set_number(alg::style_names::kFontItalic, italic ? 1.0f : 0.0f);
        w->sync_typography();
        w->invalidate();
    }
}

void ALG_CALL alg_widget_set_text_ellipsis(alg_widget widget, int ellipsis) {
    if (alg::Widget* w = as_widget(widget)) {
        w->style_values().set_number(alg::style_names::kTextEllipsis, ellipsis ? 1.0f : 0.0f);
        w->sync_typography();
        w->invalidate();
    }
}

void ALG_CALL alg_widget_set_text_wrap(alg_widget widget, int wrap) {
    if (alg::Widget* w = as_widget(widget)) w->style().wrap = (wrap != 0);
}

void ALG_CALL alg_widget_set_text_align(alg_widget widget, alg_halign h, alg_valign v) {
    if (alg::Widget* w = as_widget(widget)) w->set_text_align(to_halign(h), to_valign(v));
}

int ALG_CALL alg_widget_kind_of(alg_widget widget) {
    const auto* w = as_widget(widget);
    if (w == nullptr) return -1;
    return static_cast<int>(w->kind());
}

void ALG_CALL alg_widget_on_click(alg_widget widget, alg_click_fn fn, void* user) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr) return;
    if (fn == nullptr) {
        w->on_click(nullptr);
        return;
    }
    auto bridge = std::make_shared<ClickBridge>(ClickBridge{fn, user});
    w->on_click([bridge](alg::Widget& self) {
        alg::invoke_callback("click", [&] { return bridge->fn(widget_handle(&self), bridge->user); });
    });
}

void ALG_CALL alg_widget_on_key(alg_widget widget, alg_key_fn fn, void* user) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr) return;
    if (fn == nullptr) {
        w->on_key(nullptr);
        return;
    }
    auto bridge = std::make_shared<KeyBridge>(KeyBridge{fn, user});
    w->on_key([bridge](alg::Widget& self, alg::Key key, bool shift, bool ctrl, bool alt) -> bool {
        return alg::invoke_callback("key", [&] { return bridge->fn(widget_handle(&self), static_cast<int32_t>(key), shift ? 1 : 0,
                          ctrl ? 1 : 0, alt ? 1 : 0, bridge->user); }) != 0;
    });
}

void ALG_CALL alg_widget_on_focus(alg_widget widget, alg_focus_fn fn, void* user) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr) return;
    if (fn == nullptr) {
        w->on_focus(nullptr);
        return;
    }
    auto bridge = std::make_shared<FocusBridge>(FocusBridge{fn, user});
    w->on_focus([bridge](alg::Widget& self, bool focused) {
        alg::invoke_callback("focus", [&] { return bridge->fn(widget_handle(&self), focused ? 1 : 0, bridge->user); });
    });
}

} // extern "C"

// 按钮主题
namespace {

alg::Color from_api(alg_color c) noexcept { return alg::Color{c.r, c.g, c.b, c.a}; }
alg_color to_api(alg::Color c) noexcept { return alg_color{c.r, c.g, c.b, c.a}; }

} // namespace

extern "C" {

void ALG_CALL alg_button_get_default_theme(alg_button_theme* out_theme) {
    if (out_theme == nullptr) return;
    if (!algui::abi::output_fits(out_theme)) {
        set_global_error("alg_button_get_default_theme: struct_size 过小");
        return;
    }
    const alg::ButtonTheme defaults = alg::default_button_theme();

    *out_theme = alg_button_theme{};
    out_theme->struct_size = sizeof(alg_button_theme);
    for (int i = 0; i < ALG_STATE_COUNT; ++i) {
        out_theme->bg[i] = to_api(defaults.bg[i]);
        out_theme->border[i] = to_api(defaults.border[i]);
        out_theme->text[i] = to_api(defaults.text[i]);
    }
    out_theme->radius = defaults.radius;
    out_theme->border_width = defaults.border_width;
    out_theme->bg_gradient_begin = to_api(defaults.gradient_begin);
    out_theme->bg_gradient_end = to_api(defaults.gradient_end);
    out_theme->gradient_axis = defaults.gradient_horizontal ? 1u : 0u;
    out_theme->press_offset_x = defaults.press_offset_x;
    out_theme->press_offset_y = defaults.press_offset_y;
    out_theme->text_padding_x = defaults.text_padding_x;
}

int ALG_CALL alg_button_set_theme(alg_widget widget, const alg_button_theme* theme) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr || theme == nullptr) return 0;
    if (algui::abi::declared_size(theme) < sizeof(*theme)) {
        set_global_error("alg_button_set_theme: struct_size 过小");
        return 0;
    }
    if (w->kind() != alg::WidgetKind::Button) {
        set_global_error("alg_button_set_theme: 该控件不是按钮");
        return 0;
    }

    // 仅设置 struct_size 的主题会使所有状态的背景、边框和文字全透明。
    // 除 struct_size 外至少应有一个非零字段，包括几何参数。
    bool all_zero = true;
    for (int i = 0; i < ALG_STATE_COUNT && all_zero; ++i) {
        if (theme->bg[i].a != 0 || theme->border[i].a != 0 || theme->text[i].a != 0) all_zero = false;
    }
    if (all_zero && theme->radius == 0.0f && theme->border_width == 0.0f &&
        theme->bg_gradient_begin.a == 0 && theme->bg_gradient_end.a == 0 &&
        theme->press_offset_x == 0.0f && theme->press_offset_y == 0.0f &&
        theme->text_padding_x == 0.0f) {
        set_global_error("alg_button_set_theme: 主题全零（忘了先调 alg_button_get_default_theme？）"
                         "—— 已拒绝写入，控件外观保持不变");
        return 0;
    }

    alg::ButtonTheme t{};
    for (int i = 0; i < ALG_STATE_COUNT; ++i) {
        t.bg[i] = from_api(theme->bg[i]);
        t.border[i] = from_api(theme->border[i]);
        t.text[i] = from_api(theme->text[i]);
    }
    t.radius = theme->radius >= 0.0f ? theme->radius : 0.0f;
    t.border_width = theme->border_width >= 0.0f ? theme->border_width : 0.0f;
    t.gradient_begin = from_api(theme->bg_gradient_begin);
    t.gradient_end = from_api(theme->bg_gradient_end);
    t.gradient_horizontal = theme->gradient_axis == 1u;
    t.press_offset_x = theme->press_offset_x;
    t.press_offset_y = theme->press_offset_y;
    t.text_padding_x = theme->text_padding_x >= 0.0f ? theme->text_padding_x : 0.0f;

    static_cast<alg::Button*>(w)->set_theme(t);
    return 1;
}

// 选中态
void ALG_CALL alg_button_set_checkable(alg_widget widget, int checkable) {
    if (alg::Widget* w = as_widget(widget)) w->set_checkable(checkable != 0);
}

void ALG_CALL alg_button_set_checked(alg_widget widget, int checked) {
    if (alg::Widget* w = as_widget(widget)) w->set_checked(checked != 0);
}

int ALG_CALL alg_button_is_checked(alg_widget widget) {
    const alg::Widget* w = as_widget(widget);
    return w != nullptr && w->checked() ? 1 : 0;
}

// 焦点与光标
void ALG_CALL algui_toolbar_keep_editor_focus(alg_widget toolbar, int32_t keep) {
    auto* w = dynamic_cast<alg::CustomWidget*>(as_widget(toolbar));
    if (w && w->class_name() == ALGUI_CLASS_TOOLBAR)
        w->keep_child_pointer_focus(keep != 0);
}

void ALG_CALL alg_widget_set_focusable(alg_widget widget, int focusable) {
    if (alg::Widget* w = as_widget(widget)) w->set_focusable(focusable != 0);
}

void ALG_CALL alg_widget_set_focus(alg_widget widget) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr || w->window() == nullptr) return;
    w->window()->set_focus(w);
    w->set_focus_visible(true);          // 程序化聚焦按键盘聚焦处理，画焦点环
    w->window()->invalidate();
}

static_assert(static_cast<int>(alg::Cursor::Cross) == ALG_CURSOR_CROSS);
static_assert(static_cast<int>(alg::Cursor::Count) == ALG_CURSOR_CROSS + 1);

void ALG_CALL alg_widget_set_cursor(alg_widget widget, alg_cursor cursor) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr) return;
    w->set_cursor(alg::cursor_or_arrow(static_cast<int>(cursor)));
}

alg_window ALG_CALL alg_widget_window(alg_widget widget) {
    alg::Widget* w = as_widget(widget);
    return w == 0 ? 0 : window_handle(w->window());
}

alg_engine ALG_CALL alg_widget_engine(alg_widget widget) {
    alg::Widget* w = as_widget(widget);
    return w == 0 ? 0 : engine_handle(&w->engine());
}

void* ALG_CALL alg_widget_to_user(alg_widget widget) {
    const auto token = alg::widget_handles().widget_token(widget);
    return token ? reinterpret_cast<void*>(token) : nullptr;
}

alg_widget ALG_CALL alg_widget_from_user(void* user_token) {
    return alg::widget_handles().widget_from_token(reinterpret_cast<uintptr_t>(user_token));
}

} // extern "C"
