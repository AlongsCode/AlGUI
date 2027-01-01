#include "access.h"
#include "../../extras/shared/reflect.h"
#include <algui/algui_reflect.h>
#include "core/engine.h"
#include "core/widget.h"
#include "core/widget_class.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

using namespace algui::abi;

namespace {

struct StoredProp {
    std::string   key;
    std::string   label;
    std::string   explain;
    std::string   def_val;
    std::string   choices;
    alg_prop_meta view{};
};

struct EventSignature {
    std::vector<std::string> names;
    std::vector<alg_event_arg_meta> args;
    int32_t result_kind = ALG_EVENT_VOID;
};

struct StoredEvent {
    std::string    key;
    std::string    label;
    std::string    explain;
    alg_event_meta view{};
    std::shared_ptr<const EventSignature> signature;
};

struct StoredClass {
    std::string               class_name;
    std::string               short_name;
    std::string               display_name;
    std::string               category;
    std::string               explain;
    std::vector<StoredProp>   props;
    std::vector<alg_prop_meta> prop_views;
    std::vector<StoredEvent>  events;
    std::vector<alg_event_meta> event_views;
    alg_widget_class_meta     view{};

    void rebuild_views() {
        prop_views.clear();
        prop_views.reserve(props.size());
        for (auto& p : props) {
            p.view.struct_size = sizeof(alg_prop_meta);
            p.view.key_utf8 = p.key.c_str();
            p.view.label_utf8 = p.label.c_str();
            p.view.explain_utf8 = p.explain.c_str();
            p.view.default_utf8 = p.def_val.empty() ? nullptr : p.def_val.c_str();
            p.view.choices_utf8 = p.choices.empty() ? nullptr : p.choices.c_str();
            prop_views.push_back(p.view);
        }
        event_views.clear();
        event_views.reserve(events.size());
        for (auto& ev : events) {
            ev.view.struct_size = sizeof(alg_event_meta);
            ev.view.key_utf8 = ev.key.c_str();
            ev.view.label_utf8 = ev.label.c_str();
            ev.view.explain_utf8 = ev.explain.c_str();
            event_views.push_back(ev.view);
        }
        view.struct_size = sizeof(alg_widget_class_meta);
        view.class_name_utf8 = class_name.c_str();
        view.short_name_utf8 = short_name.c_str();
        view.display_name_utf8 = display_name.c_str();
        view.category_utf8 = category.c_str();
        view.explain_utf8 = explain.c_str();
        view.props = prop_views.empty() ? nullptr : prop_views.data();
        view.prop_count = static_cast<int32_t>(prop_views.size());
        view.events = event_views.empty() ? nullptr : event_views.data();
        view.event_count = static_cast<int32_t>(event_views.size());
    }
};

struct EventSlot {
    std::string          event_key;
    alg_reflect_event_fn cb = nullptr;
    alg_reflect_event_ex_fn cb_ex = nullptr;
    void*                cb_user = nullptr;
    std::shared_ptr<const EventSignature> signature;
    bool binding = false;
};

// Only the widget owns its list. Individual slots stay at fixed addresses
// while an adapter is bound; dispatch also pins the list across a callback.
using WidgetEvents = std::vector<std::unique_ptr<EventSlot>>;

struct ReflectStore {
    std::vector<std::unique_ptr<StoredClass>> classes;
};

ReflectStore& ensure_store(alg::Engine& e) {
    if (!e.reflect_store()) {
        e.reflect_store() = std::make_shared<ReflectStore>();
    }
    return *static_cast<ReflectStore*>(e.reflect_store().get());
}

const ReflectStore* get_store(const alg::Engine& e) {
    return static_cast<const ReflectStore*>(e.reflect_store().get());
}

int32_t write_cstr(std::string_view s, char* out_buf, int32_t out_cap) {
    const int32_t len = static_cast<int32_t>(s.size());
    if (out_buf != nullptr && out_cap > 0) {
        const int32_t copy_n = std::min(len, out_cap - 1);
        if (copy_n > 0) std::memcpy(out_buf, s.data(), static_cast<size_t>(copy_n));
        out_buf[copy_n] = '\0';
    }
    return len;
}

std::string_view strip_algui_prefix(std::string_view s) {
    if (s.starts_with("algui.")) s.remove_prefix(6);
    return s;
}

bool layout_alias(std::string_view name) {
    const auto key = strip_algui_prefix(name);
    return key == "column" || key == "row" || key == "grid" ||
           key == "anchor" || key == "box" || key == "div";
}

bool matches_class(const StoredClass& cls, std::string_view name) {
    return cls.class_name == name || cls.short_name == name || cls.display_name == name ||
           cls.short_name == strip_algui_prefix(name);
}

template<class Store>
auto find_class_in(Store* store, std::string_view name)
    -> std::conditional_t<std::is_const_v<Store>, const StoredClass*, StoredClass*> {
    if (!store || name.empty()) return nullptr;
    for (const auto& up : store->classes) {
        if (matches_class(*up, name)) return up.get();
    }
    // 布局容器变体统一回落到 container 元数据
    if (layout_alias(name)) {
        for (const auto& up : store->classes) {
            if (up->short_name == "container" || up->class_name == "container") return up.get();
        }
    }
    return nullptr;
}

std::string resolve_choice(std::string_view choices, std::string_view input, bool to_value) {
    if (choices.empty() || input.empty()) return std::string(input);
    size_t pos = 0;
    while (pos <= choices.size()) {
        size_t bar = choices.find('|', pos);
        if (bar == std::string_view::npos) bar = choices.size();
        const std::string_view item = choices.substr(pos, bar - pos);
        if (!item.empty()) {
            const size_t eq = item.find('=');
            const std::string_view label = (eq == std::string_view::npos) ? item : item.substr(0, eq);
            const std::string_view val   = (eq == std::string_view::npos) ? item : item.substr(eq + 1);
            if (input == label || input == val) {
                return std::string(to_value ? val : label);
            }
        }
        if (bar == choices.size()) break;
        pos = bar + 1;
    }
    return std::string(input);
}

bool parse_bool_text(std::string_view s, bool fallback = false) {
    if (s.empty()) return fallback;
    if (s == "1" || s == "true" || s == "TRUE" || s == "True" || s == "真" || s == "yes" || s == "on")
        return true;
    if (s == "0" || s == "false" || s == "FALSE" || s == "False" || s == "假" || s == "no" || s == "off")
        return false;
    char* end = nullptr;
    std::string tmp(s);
    const double d = std::strtod(tmp.c_str(), &end);
    if (end != tmp.c_str() && *end == '\0') return d != 0.0;
    return fallback;
}

bool parse_double_text(std::string_view s, double& out) {
    if (s.empty()) return false;
    std::string tmp(s);
    char* end = nullptr;
    out = std::strtod(tmp.c_str(), &end);
    return end != tmp.c_str() && *end == '\0' && std::isfinite(out);
}

int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool parse_color_text(std::string_view raw, alg_color& out, bool& is_reset) {
    is_reset = false;
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.front()))) raw.remove_prefix(1);
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.back()))) raw.remove_suffix(1);
    if (raw.empty() || raw == "default" || raw == "默认" || raw == "(默认 / 继承CSS)") {
        is_reset = true;
        return true;
    }
    if (raw.front() == '#') {
        const std::string_view h = raw.substr(1);
        if (h.size() == 3) {
            const int r = hex_nibble(h[0]), g = hex_nibble(h[1]), b = hex_nibble(h[2]);
            if (r < 0 || g < 0 || b < 0) return false;
            out = {static_cast<uint8_t>(r * 17), static_cast<uint8_t>(g * 17),
                   static_cast<uint8_t>(b * 17), 255};
            return true;
        }
        if (h.size() == 6 || h.size() == 8) {
            uint8_t bytes[4] = {255, 0, 0, 0};
            const size_t n = h.size() / 2;
            for (size_t i = 0; i < n; ++i) {
                const int hi = hex_nibble(h[i * 2]), lo = hex_nibble(h[i * 2 + 1]);
                if (hi < 0 || lo < 0) return false;
                bytes[i] = static_cast<uint8_t>((hi << 4) | lo);
            }
            if (n == 3) {
                out = {bytes[0], bytes[1], bytes[2], 255};
            } else {
                // #AARRGGBB（与 AlGUI algui_color_parse 保持一致）
                out = {bytes[1], bytes[2], bytes[3], bytes[0]};
            }
            return true;
        }
        return false;
    }
    if (raw.starts_with("rgb(") || raw.starts_with("rgba(")) {
        int r = 0, g = 0, b = 0;
        double a = 1.0;
        std::string tmp(raw);
        if (std::sscanf(tmp.c_str(), "rgba(%d,%d,%d,%lf)", &r, &g, &b, &a) == 4 ||
            std::sscanf(tmp.c_str(), "rgba( %d , %d , %d , %lf )", &r, &g, &b, &a) == 4) {
            const uint8_t alpha = a <= 1.0 ? static_cast<uint8_t>(std::clamp(std::lround(a * 255.0), 0l, 255l))
                                           : static_cast<uint8_t>(std::clamp(std::lround(a), 0l, 255l));
            out = {static_cast<uint8_t>(std::clamp(r, 0, 255)),
                   static_cast<uint8_t>(std::clamp(g, 0, 255)),
                   static_cast<uint8_t>(std::clamp(b, 0, 255)), alpha};
            return true;
        }
        if (std::sscanf(tmp.c_str(), "rgb(%d,%d,%d)", &r, &g, &b) == 3 ||
            std::sscanf(tmp.c_str(), "rgb( %d , %d , %d )", &r, &g, &b) == 3) {
            out = {static_cast<uint8_t>(std::clamp(r, 0, 255)),
                   static_cast<uint8_t>(std::clamp(g, 0, 255)),
                   static_cast<uint8_t>(std::clamp(b, 0, 255)), 255};
            return true;
        }
        return false;
    }
    // 兼容 Windows COLORREF 整数颜色（0x00BBGGRR，0xFF000000 表示默认色）
    char* end = nullptr;
    std::string tmp(raw);
    const long long iv = std::strtoll(tmp.c_str(), &end, 10);
    if (end != tmp.c_str() && *end == '\0') {
        const uint32_t u = static_cast<uint32_t>(iv);
        if ((u & 0xFF000000u) == 0xFF000000u) {
            is_reset = true;
            return true;
        }
        out = {static_cast<uint8_t>(u & 0xFFu), static_cast<uint8_t>((u >> 8) & 0xFFu),
               static_cast<uint8_t>((u >> 16) & 0xFFu), 255};
        return true;
    }
    return false;
}

bool is_color_css_key(std::string_view k) {
    return k == "background-color" || k == "color" || k == "border-color" ||
           k.ends_with("-color") || k.ends_with("-bg") || k.ends_with("-fg") ||
           k.ends_with("-track") || k.ends_with("-fill") || k.ends_with("-pill") ||
           k.ends_with("-border") || k.ends_with("-hover") || k.ends_with("-selected") ||
           k.ends_with("-ring") || k.ends_with("-stripe") || k.ends_with("-dot") ||
           k.ends_with("-grid") || k.ends_with("-mark") || k.ends_with("-mask") ||
           k.ends_with("-text") || k.ends_with("-active") || k.ends_with("-background") ||
           k == "cal-dim" || k == "cal-weekend" || k == "cal-today" || k == "date-arrow";
}

bool is_layout_css_key(std::string_view k) {
    return k == "padding" || k == "margin" || k == "gap" || k == "row-gap" || k == "column-gap" ||
           k == "justify-content" || k == "align-items" || k == "align-self" ||
           k == "flex-wrap" || k == "flex-grow" || k == "flex-shrink" || k == "flex-direction" ||
           k == "grid-columns" || k == "grid-column-span" || k == "grid-row-span" ||
           k == "display" || k == "width" || k == "height";
}

std::string format_color_hex(alg_color c) {
    char buf[16];
    if (c.a == 255) {
        std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", unsigned(c.r), unsigned(c.g), unsigned(c.b));
    } else {
        std::snprintf(buf, sizeof(buf), "#%02X%02X%02X%02X",
                      unsigned(c.a), unsigned(c.r), unsigned(c.g), unsigned(c.b));
    }
    return buf;
}

std::string format_number(double d) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.10g", d);
    return buf;
}

void ALG_CALL generic_click_thunk(alg_widget w, void* slot) {
    alg_widget_reflect_fire_event(w, slot);
}

const StoredProp* find_prop(const StoredClass* cls, std::string_view key) {
    if (!cls || key.empty()) return nullptr;
    for (const auto& p : cls->props) {
        if (p.key == key || p.label == key) return &p;
    }
    return nullptr;
}

template<class Class>
auto find_event(Class* cls, std::string_view ev)
    -> std::conditional_t<std::is_const_v<Class>, const StoredEvent*, StoredEvent*> {
    if (!cls || ev.empty()) return nullptr;
    for (auto& e : cls->events) {
        if (e.key == ev || e.label == ev) return &e;
    }
    return nullptr;
}

} // namespace

extern "C" {

const char* ALG_CALL alg_widget_class_name_of(alg_widget widget) {
    alg::Widget* w = as_widget(widget);
    if (!w) return nullptr;
    if (auto* custom = dynamic_cast<alg::CustomWidget*>(w)) {
        return custom->class_name().c_str();
    }
    switch (w->kind()) {
    case alg::WidgetKind::Container:  return "container";
    case alg::WidgetKind::Label:      return "label";
    case alg::WidgetKind::Button:     return "button";
    case alg::WidgetKind::NativeHost: return "algui.native_host";
    case alg::WidgetKind::EditBox:    return "algui.edit_box";
    default:                          return nullptr;
    }
}

int32_t ALG_CALL alg_widget_meta_register(alg_engine engine, const alg_widget_class_meta* meta) {
    alg::Engine* e = as_engine(engine);
    if (!e || !meta || !meta->class_name_utf8 || !*meta->class_name_utf8) return 0;
    if (meta->struct_size != 0 && meta->struct_size < sizeof(alg_widget_class_meta)) return 0;
    if (meta->prop_count < 0 || (meta->prop_count && !meta->props) ||
        meta->event_count < 0 || (meta->event_count && !meta->events)) return 0;

    ReflectStore& store = ensure_store(*e);
    const std::string cls_name(meta->class_name_utf8);
    // The caller may be updating a view borrowed from this same store.
    auto target = std::make_unique<StoredClass>();

    target->class_name = cls_name;
    target->short_name = (meta->short_name_utf8 && *meta->short_name_utf8)
        ? std::string(meta->short_name_utf8)
        : std::string(strip_algui_prefix(cls_name));
    target->display_name = (meta->display_name_utf8 && *meta->display_name_utf8)
        ? std::string(meta->display_name_utf8)
        : target->short_name;
    // Reject ambiguous names before publishing the new record. Lookup must
    // not depend on support-library load order.
    if (layout_alias(cls_name) || layout_alias(target->short_name) || layout_alias(target->display_name))
        return 0;
    for (const auto& other : store.classes) {
        if (other->class_name == cls_name) continue;
        if (matches_class(*other, cls_name) || matches_class(*other, target->short_name) ||
            matches_class(*other, target->display_name) || matches_class(*target, other->class_name) ||
            matches_class(*target, other->short_name) || matches_class(*target, other->display_name))
            return 0;
    }
    target->category = meta->category_utf8 ? std::string(meta->category_utf8) : std::string("基础");
    target->explain = meta->explain_utf8 ? std::string(meta->explain_utf8) : std::string{};
    target->view.default_width = meta->default_width > 0.f ? meta->default_width : 120.f;
    target->view.default_height = meta->default_height > 0.f ? meta->default_height : 32.f;
    target->view.flags = meta->flags;
    target->view.set_prop = meta->set_prop;
    target->view.get_prop = meta->get_prop;
    target->view.bind_event = meta->bind_event;
    target->view.user = meta->user;

    target->props.clear();
    if (meta->props && meta->prop_count > 0) {
        target->props.reserve(static_cast<size_t>(meta->prop_count));
        for (int32_t i = 0; i < meta->prop_count; ++i) {
            const auto& src = meta->props[i];
            if (!src.key_utf8 || !*src.key_utf8) continue;
            StoredProp sp;
            sp.key = src.key_utf8;
            sp.label = (src.label_utf8 && *src.label_utf8) ? src.label_utf8 : src.key_utf8;
            if (find_prop(target.get(), sp.key) || find_prop(target.get(), sp.label)) return 0;
            sp.explain = src.explain_utf8 ? src.explain_utf8 : "";
            sp.def_val = src.default_utf8 ? src.default_utf8 : "";
            sp.choices = src.choices_utf8 ? src.choices_utf8 : "";
            sp.view.kind = src.kind;
            sp.view.flags = src.flags;
            target->props.push_back(std::move(sp));
        }
    }

    target->events.clear();
    if (meta->events && meta->event_count > 0) {
        target->events.reserve(static_cast<size_t>(meta->event_count));
        for (int32_t i = 0; i < meta->event_count; ++i) {
            const auto& src = meta->events[i];
            if (!src.key_utf8 || !*src.key_utf8) continue;
            StoredEvent se;
            se.key = src.key_utf8;
            se.label = (src.label_utf8 && *src.label_utf8) ? src.label_utf8 : src.key_utf8;
            if (find_event(target.get(), se.key) || find_event(target.get(), se.label)) return 0;
            se.explain = src.explain_utf8 ? src.explain_utf8 : "";
            target->events.push_back(std::move(se));
        }
    }

    target->rebuild_views();
    for (auto& up : store.classes) {
        if (up->class_name == cls_name) {
            up = std::move(target);
            return 1;
        }
    }
    store.classes.push_back(std::move(target));
    return 1;
}

int32_t ALG_CALL alg_widget_meta_count(alg_engine engine) {
    const alg::Engine* e = as_engine(engine);
    if (!e) return 0;
    const ReflectStore* store = get_store(*e);
    return store ? static_cast<int32_t>(store->classes.size()) : 0;
}

int32_t ALG_CALL alg_widget_meta_at(alg_engine engine, int32_t index, alg_widget_class_meta* out_meta) {
    const alg::Engine* e = as_engine(engine);
    if (!e || !out_meta || index < 0) return 0;
    const ReflectStore* store = get_store(*e);
    if (!store || static_cast<size_t>(index) >= store->classes.size()) return 0;
    *out_meta = store->classes[static_cast<size_t>(index)]->view;
    return 1;
}

int32_t ALG_CALL alg_widget_meta_find(alg_engine engine, const char* name_utf8,
                                      alg_widget_class_meta* out_meta) {
    const alg::Engine* e = as_engine(engine);
    if (!e || !name_utf8 || !*name_utf8 || !out_meta) return 0;
    const StoredClass* cls = find_class_in(get_store(*e), name_utf8);
    if (!cls) return 0;
    *out_meta = cls->view;
    return 1;
}

int32_t ALG_CALL alg_widget_meta_prop_count(alg_engine engine, const char* name_utf8) {
    const alg::Engine* e = as_engine(engine);
    if (!e || !name_utf8) return 0;
    const StoredClass* cls = find_class_in(get_store(*e), name_utf8);
    return cls ? static_cast<int32_t>(cls->prop_views.size()) : 0;
}

int32_t ALG_CALL alg_widget_meta_prop_at(alg_engine engine, const char* name_utf8,
                                         int32_t index, alg_prop_meta* out_prop) {
    const alg::Engine* e = as_engine(engine);
    if (!e || !name_utf8 || !out_prop || index < 0) return 0;
    const StoredClass* cls = find_class_in(get_store(*e), name_utf8);
    if (!cls || static_cast<size_t>(index) >= cls->prop_views.size()) return 0;
    *out_prop = cls->prop_views[static_cast<size_t>(index)];
    return 1;
}

int32_t ALG_CALL alg_widget_meta_event_count(alg_engine engine, const char* name_utf8) {
    const alg::Engine* e = as_engine(engine);
    if (!e || !name_utf8) return 0;
    const StoredClass* cls = find_class_in(get_store(*e), name_utf8);
    return cls ? static_cast<int32_t>(cls->event_views.size()) : 0;
}

int32_t ALG_CALL alg_widget_meta_event_at(alg_engine engine, const char* name_utf8,
                                          int32_t index, alg_event_meta* out_event) {
    const alg::Engine* e = as_engine(engine);
    if (!e || !name_utf8 || !out_event || index < 0) return 0;
    const StoredClass* cls = find_class_in(get_store(*e), name_utf8);
    if (!cls || static_cast<size_t>(index) >= cls->event_views.size()) return 0;
    *out_event = cls->event_views[static_cast<size_t>(index)];
    return 1;
}

int32_t ALG_CALL alg_widget_meta_event_signature(alg_engine engine, const char* name_utf8,
                                                 const char* event_utf8, alg_event_signature* out) {
    if (!name_utf8 || !event_utf8 || !out) return 0;
    if (!engine) return algui_builtin_event_signature(name_utf8, event_utf8, *out);
    const auto* e = as_engine(engine);
    if (!e) return 0;
    const auto* event = find_event(find_class_in(get_store(*e), name_utf8), event_utf8);
    if (!event) return 0;
    const auto* sig = event->signature.get();
    *out = {sizeof(*out), sig && !sig->args.empty() ? sig->args.data() : nullptr,
            sig ? static_cast<int32_t>(sig->args.size()) : 0, sig ? sig->result_kind : ALG_EVENT_VOID};
    return 1;
}

int32_t ALG_CALL alg_widget_meta_register_event_signature(alg_engine engine, const char* name_utf8,
                                                          const char* event_utf8, const alg_event_signature* sig) {
    auto* e = as_engine(engine);
    if (!e || !name_utf8 || !event_utf8 || !sig || sig->struct_size < sizeof(*sig) ||
        sig->arg_count < 0 || sig->arg_count > ALG_EVENT_MAX_ARGS || (sig->arg_count && !sig->args) ||
        sig->result_kind < ALG_EVENT_VOID || sig->result_kind > ALG_EVENT_DOUBLE) return 0;
    auto* event = find_event(find_class_in(&ensure_store(*e), name_utf8), event_utf8);
    if (!event) return 0;
    auto data = std::make_shared<EventSignature>();
    data->result_kind = sig->result_kind;
    data->args.reserve(sig->arg_count);
    data->names.reserve(sig->arg_count);
    for (int32_t i = 0; i < sig->arg_count; ++i) {
        const auto& arg = sig->args[i];
        if (!arg.name_utf8 || !*arg.name_utf8 || arg.kind <= ALG_EVENT_VOID || arg.kind > ALG_EVENT_TEXT ||
            std::find(data->names.begin(), data->names.end(), arg.name_utf8) != data->names.end()) return 0;
        data->names.emplace_back(arg.name_utf8);
        data->args.push_back({data->names.back().c_str(), arg.kind});
    }
    event->signature = std::move(data);
    return 1;
}

int32_t ALG_CALL alg_prop_choice_to_value(const char* choices_utf8, const char* input_utf8,
                                          char* out_buf, int32_t out_cap) {
    const std::string res = resolve_choice(choices_utf8 ? choices_utf8 : "",
                                           input_utf8 ? input_utf8 : "", true);
    return write_cstr(res, out_buf, out_cap);
}

int32_t ALG_CALL alg_prop_choice_to_label(const char* choices_utf8, const char* input_utf8,
                                          char* out_buf, int32_t out_cap) {
    const std::string res = resolve_choice(choices_utf8 ? choices_utf8 : "",
                                           input_utf8 ? input_utf8 : "", false);
    return write_cstr(res, out_buf, out_cap);
}

int32_t ALG_CALL alg_widget_set_prop(alg_widget widget, const char* key_utf8,
                                     const char* value_utf8) {
    alg::Widget* w = as_widget(widget);
    if (!w || !key_utf8 || !*key_utf8) return 0;
    const char* cls_name = alg_widget_class_name_of(widget);
    const StoredClass* cls = cls_name ? find_class_in(get_store(w->engine()), cls_name) : nullptr;
    const StoredProp* pm = find_prop(cls, key_utf8);

    const std::string key = pm ? pm->key : std::string(key_utf8);
    std::string val = value_utf8 ? std::string(value_utf8) : std::string{};
    if (pm && pm->view.kind == ALG_PROP_CHOICE && !pm->choices.empty()) {
        val = resolve_choice(pm->choices, val, true);
    }

    // 1. 控件类专属反射回调优先
    if (cls && cls->view.set_prop) {
        if (cls->view.set_prop(widget, key.c_str(), val.c_str(), cls->view.user)) {
            alg_widget_invalidate(widget);
            return 1;
        }
    }

    // 2. 统一 style.<css_key> 样式属性处理
    if (key.starts_with("style.")) {
        const std::string css_key = key.substr(6);
        if (css_key.empty()) return 0;
        const bool is_color = (pm && pm->view.kind == ALG_PROP_COLOR) || is_color_css_key(css_key);
        if (val.empty()) {
            alg_widget_reset_style(widget, css_key.c_str());
        } else if (is_color) {
            alg_color c{};
            bool is_reset = false;
            if (!parse_color_text(val, c, is_reset)) return 0;
            if (is_reset) alg_widget_reset_style(widget, css_key.c_str());
            else alg_widget_set_style_color_all(widget, css_key.c_str(), c);
        } else if (pm && pm->view.kind == ALG_PROP_BOOL) {
            alg_widget_set_style_number(widget, css_key.c_str(),
                                        parse_bool_text(val) ? 1.0f : 0.0f, ALG_STYLE_ANY_STATE);
        } else if (pm && (pm->view.kind == ALG_PROP_INT || pm->view.kind == ALG_PROP_DOUBLE)) {
            double num = 0.0;
            if (!parse_double_text(val, num)) return 0;
            alg_widget_set_style_number(widget, css_key.c_str(),
                                        static_cast<float>(num), ALG_STYLE_ANY_STATE);
        } else {
            double num = 0.0;
            if (parse_double_text(val, num) && css_key != "placeholder" && css_key != "combo-placeholder" &&
                css_key != "padding" && css_key != "margin") {
                alg_widget_set_style_number(widget, css_key.c_str(),
                                            static_cast<float>(num), ALG_STYLE_ANY_STATE);
            } else {
                alg_widget_set_style_string(widget, css_key.c_str(), val.c_str(), ALG_STYLE_ANY_STATE);
            }
        }
        if (is_layout_css_key(css_key)) {
            if (alg_widget p = alg_widget_parent(widget)) alg_widget_notify_resize(p);
            alg_widget_notify_resize(widget);
        }
        alg_widget_invalidate(widget);
        return 1;
    }

    // 3. 通用基础属性（适用于全部控件）
    if (key == "text" || key == "标题" || key == "内容") {
        alg_widget_set_text(widget, val.c_str());
        alg_widget_invalidate(widget);
        return 1;
    }
    if (key == "visible" || key == "可视") {
        alg_widget_set_visible(widget, parse_bool_text(val, true) ? 1 : 0);
        alg_widget_invalidate(widget);
        return 1;
    }
    if (key == "enabled" || key == "可用") {
        alg_widget_set_enabled(widget, parse_bool_text(val, true) ? 1 : 0);
        alg_widget_invalidate(widget);
        return 1;
    }
    if (key == "left" || key == "top" || key == "width" || key == "height" ||
        key == "左边" || key == "顶边" || key == "宽度" || key == "高度") {
        double num = 0.0;
        if (!parse_double_text(val, num)) return 0;
        alg_rect r = alg_widget_get_bounds(widget);
        if (key == "left" || key == "左边") r.x = static_cast<float>(num);
        else if (key == "top" || key == "顶边") r.y = static_cast<float>(num);
        else if (key == "width" || key == "宽度") r.w = std::max(1.0f, static_cast<float>(num));
        else r.h = std::max(1.0f, static_cast<float>(num));
        alg_widget_set_bounds(widget, &r);
        alg_widget_notify_resize(widget);
        alg_widget_invalidate(widget);
        return 1;
    }
    if (key == "font-size" || key == "字号") {
        double num = 0.0;
        if (!parse_double_text(val, num)) return 0;
        alg_widget_set_font_size(widget, static_cast<float>(num));
        return 1;
    }
    if (key == "align" || key == "水平对齐") {
        alg_halign ha = ALG_ALIGN_LEFT;
        if (val == "center" || val == "居中" || val == "1") ha = ALG_ALIGN_CENTER;
        else if (val == "right" || val == "右对齐" || val == "2") ha = ALG_ALIGN_RIGHT;
        alg_widget_set_text_align(widget, ha, static_cast<alg_valign>(w->valign()));
        return 1;
    }
    if (key == "valign" || key == "垂直对齐") {
        alg_valign va = ALG_VALIGN_MIDDLE;
        if (val == "top" || val == "顶对齐" || val == "0") va = ALG_VALIGN_TOP;
        else if (val == "bottom" || val == "底对齐" || val == "2") va = ALG_VALIGN_BOTTOM;
        alg_widget_set_text_align(widget, static_cast<alg_halign>(w->halign()), va);
        return 1;
    }
    if (key == "wrap" || key == "自动换行") {
        alg_widget_set_text_wrap(widget, parse_bool_text(val) ? 1 : 0);
        return 1;
    }
    if (key == "checked" || key == "选中") {
        if (w->kind() == alg::WidgetKind::Button) {
            alg_button_set_checkable(widget, 1);
            alg_button_set_checked(widget, parse_bool_text(val) ? 1 : 0);
            return 1;
        }
    }

    // 4. 回退写入命名样式属性（支持后续扩展控件的自定义属性）
    if (val.empty()) {
        alg_widget_reset_style(widget, key.c_str());
    } else {
        double num = 0.0;
        if (parse_double_text(val, num)) {
            alg_widget_set_style_number(widget, key.c_str(), static_cast<float>(num), ALG_STYLE_ANY_STATE);
        } else {
            alg_widget_set_style_string(widget, key.c_str(), val.c_str(), ALG_STYLE_ANY_STATE);
        }
    }
    alg_widget_invalidate(widget);
    return 1;
}

int32_t ALG_CALL alg_widget_get_prop(alg_widget widget, const char* key_utf8,
                                     char* out_buf, int32_t out_cap) {
    alg::Widget* w = as_widget(widget);
    if (!w || !key_utf8 || !*key_utf8) return -1;
    const char* cls_name = alg_widget_class_name_of(widget);
    const StoredClass* cls = cls_name ? find_class_in(get_store(w->engine()), cls_name) : nullptr;
    const StoredProp* pm = find_prop(cls, key_utf8);
    const std::string key = pm ? pm->key : std::string(key_utf8);

    auto finalize = [&](std::string result) -> int32_t {
        if (pm && pm->view.kind == ALG_PROP_CHOICE && !pm->choices.empty() && !result.empty()) {
            result = resolve_choice(pm->choices, result, false);
        }
        return write_cstr(result, out_buf, out_cap);
    };

    // 1. 控件类专属反射回调优先
    if (cls && cls->view.get_prop) {
        char stack_buf[512];
        const int32_t need = cls->view.get_prop(widget, key.c_str(), stack_buf,
                                                static_cast<int32_t>(sizeof(stack_buf)), cls->view.user);
        if (need >= 0) {
            if (need < static_cast<int32_t>(sizeof(stack_buf))) {
                return finalize(std::string(stack_buf, static_cast<size_t>(need)));
            }
            std::string big(static_cast<size_t>(need) + 1, '\0');
            cls->view.get_prop(widget, key.c_str(), big.data(), need + 1, cls->view.user);
            big.resize(static_cast<size_t>(need));
            return finalize(std::move(big));
        }
    }

    // 2. 统一 style.<css_key>
    if (key.starts_with("style.")) {
        const std::string css_key = key.substr(6);
        const bool is_color = (pm && pm->view.kind == ALG_PROP_COLOR) || is_color_css_key(css_key);
        if (is_color) {
            if (!alg_widget_style_has(widget, css_key.c_str(), ALG_STYLE_ANY_STATE) &&
                !alg_widget_style_has(widget, css_key.c_str(), ALG_STATE_NORMAL)) {
                return finalize({});
            }
            const alg_color c = alg_widget_style_color(widget, css_key.c_str(), {0, 0, 0, 0}, ALG_STATE_NORMAL);
            return finalize(format_color_hex(c));
        }
        if (pm && (pm->view.kind == ALG_PROP_BOOL || pm->view.kind == ALG_PROP_INT || pm->view.kind == ALG_PROP_DOUBLE)) {
            const float v = alg_widget_style_number(widget, css_key.c_str(), 0.0f, ALG_STATE_NORMAL);
            if (pm->view.kind == ALG_PROP_BOOL) return finalize(v != 0.0f ? "1" : "0");
            return finalize(format_number(static_cast<double>(v)));
        }
        const char* s = alg_widget_style_string(widget, css_key.c_str(), nullptr, ALG_STATE_NORMAL);
        if (s) return finalize(s);
        if (alg_widget_style_has(widget, css_key.c_str(), ALG_STYLE_ANY_STATE) ||
            alg_widget_style_has(widget, css_key.c_str(), ALG_STATE_NORMAL)) {
            const float v = alg_widget_style_number(widget, css_key.c_str(), 0.0f, ALG_STATE_NORMAL);
            return finalize(format_number(static_cast<double>(v)));
        }
        return finalize({});
    }

    // 3. 通用基础属性
    if (key == "text" || key == "标题" || key == "内容") {
        const char* t = alg_widget_get_text(widget);
        return finalize(t ? t : "");
    }
    if (key == "visible" || key == "可视") return finalize(w->visible() ? "1" : "0");
    if (key == "enabled" || key == "可用") return finalize(w->enabled() ? "1" : "0");
    if (key == "left" || key == "左边") return finalize(format_number(w->bounds().x));
    if (key == "top" || key == "顶边") return finalize(format_number(w->bounds().y));
    if (key == "width" || key == "宽度") return finalize(format_number(w->bounds().w));
    if (key == "height" || key == "高度") return finalize(format_number(w->bounds().h));
    if (key == "font-size" || key == "字号") return finalize(format_number(w->style().size));
    if (key == "align" || key == "水平对齐") {
        if (w->halign() == alg::HAlign::Center) return finalize("center");
        if (w->halign() == alg::HAlign::Right) return finalize("right");
        return finalize("left");
    }
    if (key == "valign" || key == "垂直对齐") {
        if (w->valign() == alg::VAlign::Top) return finalize("top");
        if (w->valign() == alg::VAlign::Bottom) return finalize("bottom");
        return finalize("middle");
    }
    if (key == "wrap" || key == "自动换行") return finalize(w->style().wrap ? "1" : "0");
    if (key == "checked" || key == "选中") return finalize(w->checked() ? "1" : "0");

    // 4. 回退从样式表读取自定义键
    if (const char* s = alg_widget_style_string(widget, key.c_str(), nullptr, ALG_STATE_NORMAL)) {
        return finalize(s);
    }
    if (alg_widget_style_has(widget, key.c_str(), ALG_STYLE_ANY_STATE) ||
        alg_widget_style_has(widget, key.c_str(), ALG_STATE_NORMAL)) {
        return finalize(format_number(alg_widget_style_number(widget, key.c_str(), 0.0f, ALG_STATE_NORMAL)));
    }
    return -1;
}

static bool accepts_events(const alg::Widget* w) {
    if (!w) return false;
    for (auto* node = w; node; node = node->parent()) {
        if (node->destroy_pending()) return false;
    }
    return true;
}

static int32_t bind_event_impl(alg_widget widget, const char* event_utf8, alg_reflect_event_fn cb,
                               alg_reflect_event_ex_fn cb_ex, void* cb_user) {
    alg::Widget* w = as_widget(widget);
    if (!accepts_events(w) || !event_utf8 || !*event_utf8 || (!cb && !cb_ex)) return 0;
    const char* cls_name = alg_widget_class_name_of(widget);
    const StoredClass* cls = cls_name ? find_class_in(get_store(w->engine()), cls_name) : nullptr;
    const StoredEvent* ev = find_event(cls, event_utf8);

    std::string canonical = ev ? ev->key : std::string(event_utf8);
    if (!ev && !cb_ex) {
        if (canonical == "被单击" || canonical == "onClick") canonical = "click";
        else if (canonical == "内容被改变" || canonical == "被选择" || canonical == "状态被改变" ||
                 canonical == "位置被改变" || canonical == "列表项被选择" || canonical == "页被切换" ||
                 canonical == "日期被改变" || canonical == "颜色被改变" || canonical == "分组被切换" ||
                 canonical == "onChange") canonical = "change";
        else if (canonical == "链接被点击" || canonical == "被双击" || canonical == "项目被激活" ||
                 canonical == "日期被选中" || canonical == "onActivate") canonical = "activate";
        else if (canonical == "项目被选择") canonical = "select";
        else if (canonical == "颜色被确定") canonical = "commit";
        else if (canonical == "下拉被单击") canonical = "dropdown";
        ev = find_event(cls, canonical);
    }

    if (!ev && cb_ex && canonical != "click") return 0;
    if ((!cls || !cls->view.bind_event) && canonical != "click") return 0;
    const auto signature = ev ? ev->signature : nullptr;
    auto events = std::static_pointer_cast<WidgetEvents>(w->reflect_events());
    if (!events) {
        events = std::make_shared<WidgetEvents>();
        w->reflect_events() = events;
    }
    EventSlot* slot = nullptr;
    for (const auto& existing : *events) {
        if (existing->event_key == canonical) {
            slot = existing.get();
            break;
        }
    }
    const bool fresh = !slot;
    if (fresh) {
        events->push_back(std::make_unique<EventSlot>());
        slot = events->back().get();
        slot->event_key = canonical;
    }
    if (slot->binding) return 0;
    slot->binding = true;
    bool bound = cls && cls->view.bind_event &&
                 cls->view.bind_event(widget, canonical.c_str(), slot, cls->view.user);
    slot->binding = false;
    // A third-party adapter can reenter, including destroying the widget.
    if (!accepts_events(as_widget(widget))) return 0;
    if (!bound && canonical == "click" && (!cb_ex || !signature)) {
        alg_widget_on_click(widget, &generic_click_thunk, slot);
        bound = true;
    }
    if (!bound) {
        if (fresh) {
            std::erase_if(*events, [slot](const auto& item) { return item.get() == slot; });
            if (events->empty()) w->reflect_events().reset();
        }
        return 0;
    }
    slot->cb = cb;
    slot->cb_ex = cb_ex;
    slot->cb_user = cb_user;
    slot->signature = signature;
    return 1;
}

int32_t ALG_CALL alg_widget_bind_event(alg_widget widget, const char* event_utf8,
                                       alg_reflect_event_fn cb, void* cb_user) {
    return bind_event_impl(widget, event_utf8, cb, nullptr, cb_user);
}

int32_t ALG_CALL alg_widget_bind_event_ex(alg_widget widget, const char* event_utf8,
                                          alg_reflect_event_ex_fn cb, void* cb_user) {
    return bind_event_impl(widget, event_utf8, nullptr, cb, cb_user);
}

void ALG_CALL alg_widget_reflect_fire_event(alg_widget widget, void* event_slot) {
    alg_widget_reflect_fire_event_ex(widget, event_slot, nullptr, 0, nullptr);
}

int32_t ALG_CALL alg_widget_reflect_fire_event_ex(alg_widget widget, void* event_slot,
                                                 const alg_event_value* args, int32_t count,
                                                 alg_event_value* result) {
    auto* w = as_widget(widget);
    if (!event_slot || !accepts_events(w) || count < 0 || count > ALG_EVENT_MAX_ARGS || (count && !args)) return 0;
    const auto events = std::static_pointer_cast<WidgetEvents>(w->reflect_events());
    if (!events) return 0;
    // Validate the opaque pointer against the owner before dereferencing it.
    auto found = std::find_if(events->begin(), events->end(),
                             [event_slot](const auto& item) { return item.get() == event_slot; });
    if (found == events->end()) return 0;
    auto& slot = **found;
    if (slot.binding) return 0;
    const auto signature = slot.signature;
    const int32_t kind = signature ? signature->result_kind : ALG_EVENT_VOID;
    if (slot.cb) {
        slot.cb(widget, slot.event_key.c_str(), slot.cb_user);
        return kind == ALG_EVENT_VOID;
    }
    if (!slot.cb_ex || count != (signature ? static_cast<int32_t>(signature->args.size()) : 0)) return 0;
    for (int32_t i = 0; i < count; ++i) {
        if (args[i].kind != signature->args[i].kind ||
            (args[i].kind == ALG_EVENT_TEXT && !args[i].text_utf8)) return 0;
    }
    alg_event_value value{};
    value.kind = kind;
    if (!slot.cb_ex(widget, slot.event_key.c_str(), args, count, kind == ALG_EVENT_VOID ? nullptr : &value,
                    slot.cb_user) || value.kind != kind) return 0;
    if (result && kind != ALG_EVENT_VOID) *result = value;
    return 1;
}

} // extern "C"
