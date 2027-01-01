#include "access.h"
#include "../../extras/base/edit_box_builtin.h"
#include "../../extras/shared/abi_size.h"
#include "../../extras/shared/widget_access.h"
#include "core/engine.h"
#include "core/widget.h"
#include "core/widget_class.h"
#include "core/window.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>

using namespace algui::abi;

namespace {
/// 自定义控件类：把 C 的 proc 桥接到 core 的 C++ 回调签名。
/// C 函数指针没法携带闭包，所以桥对象单独分配，并挂在类定义上保证生命周期。
struct ProcBridge {
    AlguiScrollFactory scrollbar = nullptr;
    alg_widget_proc fn = nullptr;
    void*           user = nullptr;
};

int custom_proc_thunk(alg::Widget& self, const alg::WidgetEventInfo& info, void* user) {
    auto* bridge = static_cast<ProcBridge*>(user);
    if (bridge == nullptr || bridge->fn == nullptr) return 0;

    alg_widget_event_info api{};
    // Canvas 不继承 alg_canvas，直接以不透明指针透传（仅绘制期内有效）
    api.canvas = reinterpret_cast<alg_canvas*>(info.canvas);
    api.x = info.x;
    api.y = info.y;
    api.buttons = info.button;
    api.key = static_cast<int32_t>(info.key);
    api.shift = info.shift ? 1 : 0;
    api.ctrl = info.ctrl ? 1 : 0;
    api.alt = info.alt ? 1 : 0;
    // 字母、数字和功能键通过原生键码传递，Win32 使用 VK_*，X11 使用 keysym。
    api.key_code = info.key_code;
    api.delta = info.delta;
    // 仅 TextInput 有效，文本由窗口或后端持有，回调返回后失效。
    api.text_utf8 = info.text_utf8;
    // 仅 CaretQuery 有效：把内核栈上那块矩形的地址交出去（控件写进去 = 有意见）。
    // info.rect 是 `RectF*`，ABI 的 alg_rect 与 RectF 布局一致（x/y/w/h 四个 float）。
    api.rect = reinterpret_cast<alg_rect*>(info.rect);
    // 仅 ImeComposition 有效
    api.caret = info.caret;
    api.ime_flags = info.ime_flags;
    api.device = info.device;
    api.pointer_id = info.pointer_id;
    api.pressure = info.pressure;
    api.timestamp_ms = info.timestamp_ms;
    api.dx = info.dx;
    api.dy = info.dy;
    api.scale = info.scale;
    api.remaining_dx = info.remaining_dx;
    api.remaining_dy = info.remaining_dy;

    auto call = [&] { return bridge->fn(widget_handle(&self), static_cast<int32_t>(info.kind),
                                       &api, bridge->user); };
    // The creator must roll back an interrupted Init before returning a handle.
    if (info.kind == alg::WidgetEventKind::Init) return call();
    return alg::invoke_callback("alg_widget_class.proc", call);
}
} // namespace

int32_t algui_register_scroll_host(alg_engine engine, const alg_widget_class* cls,
                                  AlguiScrollFactory factory) {
    alg::Engine* e = as_engine(engine);
    if (!e) return 0;
    alg_widget_class fields{};
    if (cls && !algui::abi::read_prefix(cls, fields, {offsetof(alg_widget_class, user)},
                                       algui::abi::ZeroSize::CurrentLayout)) {
        set_global_error("alg_widget_class_register: struct_size 过小");
        return 0;
    }
    cls = &fields;
    if (cls->proc == nullptr || cls->class_name_utf8 == nullptr) {
        set_global_error("alg_widget_class_register: 参数不完整");
        return 0;
    }

    alg::WidgetClassDef def;
    def.name = cls->class_name_utf8;
    def.user_data_size = cls->user_data_size;
    def.interactive = (cls->flags & ALG_WCF_INTERACTIVE) != 0;
    def.focusable = (cls->flags & ALG_WCF_FOCUSABLE) != 0;
    def.cursor = alg::cursor_or_arrow(cls->cursor);
    def.explicit_cursor = (cls->flags & ALG_WCF_EXPLICIT_CURSOR) != 0;
    def.press_preview = (cls->flags & ALG_WCF_PRESS_PREVIEW) != 0;
    def.proc = &custom_proc_thunk;

    auto bridge = std::make_shared<ProcBridge>();
    bridge->scrollbar = factory;
    bridge->fn = cls->proc;
    bridge->user = cls->user;
    def.user = bridge.get();
    def.keepalive = bridge;          // 桥对象活得比类定义久

    std::string err;
    if (!e->register_widget_class(std::move(def), err)) {
        set_global_error(err);
        return 0;
    }
    return 1;
}

alg_widget algui_create_host_bar(alg_widget host, bool vertical) {
    auto* w = dynamic_cast<alg::CustomWidget*>(as_widget(host));
    auto* bridge = w ? static_cast<ProcBridge*>(w->procedure_context(&custom_proc_thunk)) : nullptr;
    return bridge && bridge->scrollbar ? bridge->scrollbar(host, vertical) : 0;
}

bool algui_widget_class_registered(alg_engine engine, const char* name) {
    auto* e = as_engine(engine);
    return e && name && e->find_widget_class(name);
}

void* algui_instance_data_of_class(alg_widget widget, const char* name) {
    auto* custom = dynamic_cast<alg::CustomWidget*>(as_widget(widget));
    return custom && name && custom->class_name() == name ? custom->user_data() : nullptr;
}

extern "C" {

int32_t ALG_CALL alg_widget_class_register(alg_engine engine, const alg_widget_class* cls) {
    return algui_register_scroll_host(engine, cls, nullptr);
}

alg_widget ALG_CALL alg_widget_create_ex(alg_widget parent, const char* class_name_utf8,
                                         const alg_rect* rect) {
    alg::Widget* p = as_widget(parent);
    if (p == nullptr || class_name_utf8 == nullptr) {
        set_global_error("alg_widget_create_ex: 父控件或类名无效");
        return 0;
    }
    const alg::RectF box = rect != nullptr ? to_rect(*rect) : alg::RectF{0, 0, 0, 0};
    alg::Widget* created = p->engine().create_widget_of_class(class_name_utf8, p, box);
    // 编辑框使用注册类的实现，对外报告 ALG_WIDGET_EDIT_BOX。
    // 在 ABI 层按公共类名指定类型，内核无需依赖公共头。
    if (created != nullptr && std::strcmp(class_name_utf8, algui_edit_box_class_name()) == 0) {
        created->set_kind(alg::WidgetKind::EditBox);
    }
    return widget_handle(created);
}

int32_t ALG_CALL alg_widget_get_state(alg_widget widget) {
    const auto* w = reinterpret_cast<const alg::Widget*>(
        alg::widget_handles().get(static_cast<alg::Handle>(widget), alg::HandleTag::Widget));
    if (w == nullptr) return ALG_STATE_NORMAL;
    return static_cast<int32_t>(w->visual_state());
}

void* ALG_CALL alg_widget_user_data(alg_widget widget) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr) return nullptr;
    // 通过虚函数查询实例数据。注册控件返回实例状态块，不提供状态的控件返回 nullptr。
    return w->native_user_data();
}

int32_t ALG_CALL alg_widget_child_count(alg_widget widget) {
    alg::Widget* w = as_widget(widget);
    return w == nullptr ? 0 : static_cast<int32_t>(w->children().size());
}

alg_widget ALG_CALL alg_widget_child_at(alg_widget widget, int32_t index) {
    alg::Widget* w = as_widget(widget);
    if (w == 0 || index < 0) return 0;
    const auto& children = w->children();
    if (static_cast<size_t>(index) >= children.size()) return 0;
    return widget_handle(children[static_cast<size_t>(index)].get());
}

alg_widget ALG_CALL alg_widget_parent(alg_widget widget) {
    alg::Widget* w = as_widget(widget);
    return w == nullptr || (w->window() && &w->window()->root() == w)
        ? 0 : widget_handle(w->parent());
}

void ALG_CALL alg_widget_set_clip_children(alg_widget widget, int clip) {
    if (alg::Widget* w = as_widget(widget)) {
        if (w->clip_children() == (clip != 0)) return;
        w->set_clip_children(clip != 0);
        w->invalidate();
    }
}

void ALG_CALL alg_widget_on_measure(alg_widget widget, alg_measure_fn fn, void* user) {
    auto* w = as_widget(widget);
    if (!w) return;
    if (fn) {
        w->on_measure([=](float width) {
            const auto hint = alg::invoke_callback("measure", [&] { return fn(widget, width, user); });
            return alg::SizeF{hint.w, hint.h};
        });
    } else {
        w->on_measure(nullptr);
    }
    w->invalidate();
}

alg_size ALG_CALL alg_widget_measure(alg_widget widget, float max_width) {
    auto* w = as_widget(widget);
    if (!w || !std::isfinite(max_width)) return {};
    alg::SizeF size{w->bounds().w, w->bounds().h};
    if (w->measure_hook()) {
        size = w->measure_hook()(max_width);
    } else if (w->window() && (w->kind() == alg::WidgetKind::Label ||
                               w->kind() == alg::WidgetKind::Button || !w->text().empty())) {
        const float pad_x = w->kind() == alg::WidgetKind::Button
            ? alg_widget_style_number(widget, ALG_STYLE_PADDING_X, 10.0f, ALG_STYLE_ANY_STATE) : 0;
        const float available = max_width > 0 ? std::max(1.0f, max_width - 2 * pad_x) : 0;
        size = w->window()->measure_text(*w, w->text().utf8(), available);
        size.w += 2 * pad_x;
        if (w->kind() == alg::WidgetKind::Button)
            size.h += 2 * alg_widget_style_number(widget, ALG_STYLE_PADDING_Y, 4.0f, ALG_STYLE_ANY_STATE);
    }
    if (!std::isfinite(size.w) || !std::isfinite(size.h)) return {};
    if (max_width > 0) size.w = std::min(size.w, max_width);
    return {std::max(0.0f, size.w), std::max(0.0f, size.h)};
}

alg_rect ALG_CALL alg_widget_get_bounds(alg_widget widget) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr) return alg_rect{0, 0, 0, 0};
    const alg::RectF& b = w->bounds();
    return alg_rect{b.x, b.y, b.w, b.h};
}

const char* ALG_CALL alg_widget_get_text(alg_widget widget) {
    alg::Widget* w = as_widget(widget);
    return w == nullptr ? "" : w->text().utf8().c_str();
}

uint64_t ALG_CALL alg_widget_text_revision(alg_widget widget) {
    alg::Widget* w = as_widget(widget);
    return w == nullptr ? 0u : w->text().revision();
}

void ALG_CALL alg_widget_request_frame(alg_widget widget, float delay_ms) {
    if (alg::Widget* w = as_widget(widget)) w->request_frame(delay_ms);
}

void ALG_CALL alg_widget_invalidate(alg_widget widget) {
    if (alg::Widget* w = as_widget(widget)) w->invalidate();
}

void ALG_CALL alg_widget_invalidate_rect(alg_widget widget, const alg_rect* rect) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr || rect == nullptr) return;
    w->invalidate_local_rect(alg::RectF{rect->x, rect->y, rect->w, rect->h});
}

} // extern "C"
