#include "access.h"
#include "../../extras/base/edit_box_builtin.h"
#include "../../extras/rich_text/rich_text_ctl.h"
#include "../../extras/shared/container_content.h"
#include "../../extras/shared/widget_access.h"
#include "../../extras/shared/window_services.h"
#include "core/engine.h"
#include "core/style_names.h"
#include "core/widget.h"
#include "core/window.h"
#include <cstring>
#include <string>

using namespace algui::abi;

bool algui_edit_line_positions(alg_widget owner, std::string_view utf8, const size_t* offsets,
                               size_t count, float* positions) {
    alg::Widget* widget = as_widget(owner);
    if (widget == nullptr) return false;
    widget->sync_typography();
    alg::TextStyle style = widget->style();
    style.wrap = false;
    style.ellipsis = false;
    const alg::TextStore text(utf8);
    return widget->engine().render().edit_line_positions({&text, &style}, offsets, count, positions);
}

void algui_draw_edit_line(alg_canvas* canvas, alg_widget owner, std::string_view utf8,
                          const alg_rect& rect, const alg_color& color) {
    alg::Canvas* surface = as_canvas(canvas);
    alg::Widget* widget = as_widget(owner);
    if (surface == nullptr || widget == nullptr) return;
    widget->sync_typography();
    alg::TextStyle style = widget->style();
    style.wrap = false;
    style.ellipsis = false;
    const alg::TextStore text(utf8);
    surface->draw_edit_line({&text, &style}, to_rect(rect), to_color(color));
}

void algui_rich_text_set_run_font(alg_widget widget, float size, int32_t weight,
                                  bool italic, const char* family) {
    auto* w = as_widget(widget);
    if (!w) return;
    auto& style = w->style_values();
    if (size > 0.0f) style.set_number(alg::style_names::kFontSize, size);
    style.set_number(alg::style_names::kFontWeight, static_cast<float>(weight));
    style.set_number(alg::style_names::kFontItalic, italic ? 1.0f : 0.0f);
    style.set_string(alg::style_names::kFontFamily,
                     family[0] ? family : w->engine().config().default_font_utf8.c_str());
    w->sync_typography();
}

void algui_list_keep_editor_focus(alg_widget list, bool keep) {
    if (auto* w = as_widget(list)) w->keep_child_pointer_focus(keep);
}

void algui_scrollbar_invalidate_owner(alg_widget widget) {
    if (auto* w = as_widget(widget)) w->redirect_invalidation_to_parent();
}

void algui_observe_descendants(alg_widget frame, AlgDescendantHandler handler) {
    if (auto* w = as_widget(frame)) w->observe_descendants(handler);
}

void algui_observe_back(alg_widget host, void (*handler)(alg_widget)) {
    if (auto* w = as_widget(host)) w->on_back(handler);
}

namespace {
// Transform the whole page in one paint pass. Its layout, scroll offsets
// and cached text geometry remain in their final coordinates.
class ContentLayer final : public alg::Widget {
public:
    explicit ContentLayer(alg::Engine& engine) : Widget(engine, alg::WidgetKind::Container) {
        set_visible(false);
        set_clip_children(true);
        set_bg(alg::rgba(0, 0, 0, 0));
    }
    float dx = 0, opacity = 1;
    void paint_tree(alg::Canvas& canvas, const alg::RectF* clip) override {
        if (!visible() || destroy_pending() || opacity <= 0) return;
        const bool move = dx != 0, fade = opacity < 1;
        if (move) canvas.push_translation(dx, 0);
        if (fade) canvas.push_opacity(opacity, &bounds());
        Widget::paint_tree(canvas, move ? nullptr : clip);
        if (fade) canvas.pop_layer();
        if (move) canvas.pop_translation();
    }
};
} // namespace

alg_widget algui_add_layer(alg_widget host) {
    auto* w = as_widget(host);
    if (!w) return 0;
    auto layer = std::make_unique<ContentLayer>(w->engine());
    // A freshly loaded page uses the same origin as a standalone window.
    layer->set_bounds({0, 0, w->bounds().w, w->bounds().h});
    return widget_handle(w->add_child(std::move(layer)));
}

void algui_present_layer(alg_widget layer, float dx, float opacity) {
    if (auto* w = dynamic_cast<ContentLayer*>(as_widget(layer))) {
        w->dx = dx;
        w->opacity = opacity;
    }
}

static alg::Widget* first_focusable_child(alg::Widget& widget) {
    if (!widget.visible() || !widget.enabled() || widget.destroy_pending()) return nullptr;
    if (widget.focusable()) return &widget;
    for (const auto& child : widget.children())
        if (auto* target = first_focusable_child(*child)) return target;
    return nullptr;
}

// Generational lookup also handles editors deleted while their document is inactive.
alg_widget algui_restore_content_focus(alg_widget content, alg_widget preferred) {
    auto* root = as_widget(content);
    if (!root) return 0;
    auto* target = static_cast<alg::Widget*>(
        alg::widget_handles().get(static_cast<alg::Handle>(preferred), alg::HandleTag::Widget));
    if (target && target->focusable()) {
        for (auto* p = target; p && p->visible() && p->enabled() && !p->destroy_pending(); p = p->parent())
            if (p == root) return preferred;
    }
    return widget_handle(first_focusable_child(*root));
}

void algui_mdi_raise_child(alg_widget widget) {
    if (auto* w = as_widget(widget)) w->raise_to_front();
}

bool algui_reparent_content(alg_widget widget, alg_widget new_parent) {
    auto* content = as_widget(widget);
    auto* parent = as_widget(new_parent);
    if (!content || !parent || !content->window()) return false;
    try {
        return content->window()->transfer_content(*content, *parent);
    } catch (...) {
        set_global_error("Could not transfer widget content");
        return false;
    }
}

void algui_defer_window_close(alg_window window) {
    if (auto* target = as_window(window)) {
        target->set_close_hook({});
        target->engine().on_window_close(target);
    }
}

void algui_popup_close_os_window(alg_window window) {
    if (auto* target = as_window(window)) {
        target->set_close_hook({});
        if (!target->in_delivery()) {
            target->engine().destroy_window(target);
        } else {
            target->engine().on_window_close(target);
        }
    }
}

void algui_dock_set_close_hook(alg_window window, void (*hook)(alg_window, void*), void* user) {
    if (auto* target = as_window(window)) {
        if (hook) target->set_close_hook([=] { hook(window, user); });
        else target->set_close_hook({});
    }
}

alg_point algui_dock_client_to_screen(alg_window window, alg_point client) {
    if (auto* w = as_window(window)) {
        const auto origin = w->client_origin_on_screen();
        return {client.x + origin.x, client.y + origin.y};
    }
    return client;
}

extern "C" ALG_API alg_point ALG_CALL alg_window_client_to_screen(alg_window window, alg_point client) {
    return algui_dock_client_to_screen(window, client);
}

extern "C" ALG_API void ALG_CALL alg_window_show_no_activate(alg_window window) {
    if (auto* w = as_window(window)) w->show(false);
}

alg_point algui_dock_screen_to_client(alg_window window, alg_point screen) {
    if (auto* w = as_window(window)) {
        const auto origin = w->client_origin_on_screen();
        return {screen.x - origin.x, screen.y - origin.y};
    }
    return screen;
}

bool algui_dock_move_window(alg_window window, alg_point screen_client_origin) {
    auto* w = as_window(window);
    return w && w->move_client_origin({screen_client_origin.x, screen_client_origin.y});
}

void algui_dock_activate_window(alg_window window) {
    if (auto* w = as_window(window))
        w->engine().platform().activate_window(w->native_handle());
}

void algui_dock_show_drag_window(alg_window window) {
    if (auto* w = as_window(window)) w->show(false);
}

alg_color algui_dock_window_background(alg_window window) {
    if (auto* owner = as_window(window)) {
        const auto c = owner->background();
        return {c.r, c.g, c.b, c.a};
    }
    return {};
}

void algui_dock_inherit_window_background(alg_window destination, alg_window source) {
    auto* target = as_window(destination);
    auto* owner = as_window(source);
    if (target && owner) target->set_background(owner->background());
}

void algui_dock_raise_window(alg_window window) {
    if (auto* w = as_window(window))
        w->engine().platform().raise_window(w->native_handle());
}

bool algui_dock_window_active(alg_window window) {
    auto* w = as_window(window);
    return !w || w->is_active();
}

bool algrich::clipboard_get_rtf(alg_window window, std::string& rtf) {
    auto* w = as_window(window);
    return w && w->engine().platform().clipboard_get_data(ALG_MIME_RTF, rtf);
}

extern "C" {

// 系统剪贴板（P2）
int32_t ALG_CALL alg_clipboard_get_text(alg_window window, char* buf, int32_t cap) {
    alg::Window* w = as_window(window);
    if (w == nullptr) return 0;
    std::string text;
    if (!w->clipboard_get_text(text) || text.empty()) return 0;
    const int32_t n = static_cast<int32_t>(text.size());
    if (buf == nullptr) return n;                       // 只问长度
    if (cap <= 0 || cap < n) return 0;                  // 装不下：一个字都不写（避免半截文本）
    std::memcpy(buf, text.data(), static_cast<size_t>(n));
    if (cap > n) buf[n] = '\0';                         // 装得下就补结尾 0
    return n;
}

int32_t ALG_CALL alg_clipboard_set_text(alg_window window, const char* text_utf8) {
    alg::Window* w = as_window(window);
    if (w == nullptr || text_utf8 == nullptr) return 0;
    return w->clipboard_set_text(text_utf8) ? 1 : 0;
}

} // extern "C"

void* algui_attached_instance_data(alg_widget widget) {
    auto* w = as_widget(widget);
    if (!w || !w->window() || !w->parent()) return nullptr;
    for (auto* node = w; node; node = node->parent())
        if (node->destroy_pending()) return nullptr;
    return w->native_user_data();
}
