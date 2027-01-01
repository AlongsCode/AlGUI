// 停靠面板主事件过程、公有 C 接口与类注册。
#include "dock_internal.h"
#include "../shared/container_content.h"
#include "../shared/extras_draw.h"
#include "../shared/window_services.h"

#include <new>

using namespace algui::dock_detail;

namespace {

int32_t ALG_CALL dock_proc(alg_widget self, int32_t event, const alg_widget_event_info* info, void*) {
    auto* state = static_cast<Dock*>(alg_widget_user_data(self));
    if (!state) return 0;
    if (event == ALG_WE_INIT) {
        new (state) Dock{};
        alg_spring_init(&state->flyout_slide, 0.0f, 0.14f, 0.94f);
        alg_spring_init(&state->flyout_pill_hover, 0.0f, 0.16f, 0.85f);
        alg_spring_init(&state->liquid.compass, 1.0f, 0.18f, 0.82f);
        alg_spring_init(&state->liquid.attract, 0.0f, 0.20f, 0.74f);
        alg_widget_set_clip_children(self, 1);
        return 1;
    }
    if (event == ALG_WE_DESTROY) {
        if (Dock* target = dock_of(state->home)) {
            if (target->drag.foreign_host == self) clear_foreign_drag(state->home, *target);
            std::erase(target->floats, alg_widget_window(self));
            target->float_hosts.erase(alg_widget_window(self));
        }
        for (auto floating : state->floats) algui_defer_window_close(floating);
        state->~Dock();
        return 1;
    }
    Dock& d = *state;
    Drag& drag = d.drag;
    if (event == ALG_WE_KEY_DOWN && info->key == ALG_KEY_ESCAPE && d.pressed_caption) {
        d.pressed_caption = 0;
        alg_widget_invalidate(self);
        return 1;
    }
    if (d.home && event == ALG_WE_DOUBLE_CLICK) {
        const auto dbounds = alg_widget_get_bounds(self);
        const float dx = dbounds.x + info->x;
        const float dy = dbounds.y + info->y;
        const bool compact_fl = compact_toolbar_float(self) && strip_height(d.tree) > 0;
        const bool hit_redock = compact_fl
            ? contains(toolbar_grip(d.tree, true, true), dx, dy)
            : (dy >= 0 && dy < caption_height(d.tree, true, false) && dx >= 0 &&
               dx < d.tree.rect.w - floating_close_rect(self, d).w);
        if (hit_redock) {
            auto window = alg_widget_window(self);
            leave_satellite(window, alg_widget_to_user(self), false);
            algui_defer_window_close(window);
            return 1;
        }
    }
    if (d.captured_float && (event == ALG_WE_POINTER_MOVE || event == ALG_WE_POINTER_UP ||
                            (event == ALG_WE_KEY_DOWN && info->key == ALG_KEY_ESCAPE))) {
        auto satellite = d.captured_float;
        auto* floated = dock_of(satellite);
        if (!floated) {
            d.captured_float = 0;
            return 0;
        }
        if (event == ALG_WE_KEY_DOWN) {
            d.captured_float = 0;
            auto window = alg_widget_window(satellite);
            clear_foreign_drag(self, d);
            if (floated->layout_before_detach &&
                algui_reparent_content(floated->drag.body, self)) {
                d.tree = std::move(*floated->layout_before_detach);
                floated->tree = {};
                std::erase(d.floats, window);
                d.float_hosts.erase(window);
                arrange(self, d);
                alg_widget_set_focus(floated->focus_before_detach);
                alg_widget_invalidate(self);
            } else {
                leave_satellite(window, alg_widget_to_user(satellite), false);
            }
            algui_defer_window_close(window);
            return 1;
        }
        const auto bounds = alg_widget_get_bounds(self);
        const auto screen = algui_dock_client_to_screen(alg_widget_window(self),
                                                       {bounds.x + info->x, bounds.y + info->y});
        move_satellite(satellite, *floated, screen);
        if (event == ALG_WE_POINTER_UP) {
            d.captured_float = 0;
            floated->layout_before_detach.reset();
            if (!finish_foreign(satellite, *floated, true)) {
                auto window = alg_widget_window(satellite);
                algui_dock_activate_window(window);
                select_tab(satellite, *floated, floated->drag.body);
            }
            floated->drag = {};
        }
        return 1;
    }
    if ((event == ALG_WE_POINTER_MOVE || event == ALG_WE_POINTER_LEAVE) && !drag.body && !drag.splitter) {
        float x = -1, y = -1;
        if (event != ALG_WE_POINTER_LEAVE) alg_window_pointer_pos(alg_widget_window(self), &x, &y);
        track_caption(self, d, x, y);
    }
    if (!d.edge_tabs.empty() && !drag.body && !drag.splitter && !d.captured_float &&
        (event == ALG_WE_TICK || event == ALG_WE_PAINT || event == ALG_WE_POINTER_MOVE || event == ALG_WE_POINTER_LEAVE)) {
        float px = -1, py = -1;
        alg_window_pointer_pos(alg_widget_window(self), &px, &py);
        update_hover(self, d, px, py);
    }
    if (event == ALG_WE_TICK) {
        const float dt_ms = (info != nullptr && info->delta > 0.0f) ? info->delta : 16.0f;
        const float dt_sec = dt_ms * 0.001f;
        bool redraw = false;

        // 边栏自动隐藏悬停延时展开与离场收回。
        if (!d.edge_tabs.empty() && !drag.body && !drag.splitter && !d.captured_float) {
            if (d.pending_open) {
                d.hover_ms += dt_ms;
                if (d.hover_ms >= 250.0f) {
                    d.pending_open = false;
                    open_flyout(self, d, d.hover_badge, false);
                    redraw = true;
                }
            }
            if (d.pending_hide) {
                d.away_ms += dt_ms;
                if (d.away_ms >= 300.0f && d.flyout && d.flyout_slide.target != 0.0f) {
                    alg_spring_set_target(&d.flyout_slide, 0.0f);
                }
                if (d.away_ms >= 400.0f) {
                    collapse_flyout(self, d);
                    redraw = true;
                }
            }
        }

        // 更新图钉和涟漪动画。
        bool pin_busy = false;
        for (auto& pa : d.pin_anims) {
            const float prev_drop = pa.drop.value;
            const float prev_hov = pa.hover.value;
            const int32_t dm = alg_spring_step(&pa.drop, dt_ms);
            const int32_t hm = alg_spring_step(&pa.hover, dt_ms);
            bool rip = false;
            if (pa.ripple_active) {
                pa.ripple += dt_sec / 0.34f;
                if (pa.ripple >= 1.0f) {
                    pa.ripple = 0.0f;
                    pa.ripple_active = false;
                } else {
                    rip = true;
                }
                redraw = true;
            }
            if (dm != 0 || hm != 0 || pa.drop.value != prev_drop || pa.hover.value != prev_hov) redraw = true;
            if (dm != 0 || hm != 0 || rip) pin_busy = true;
        }

        // 更新抽屉和拉条的动画。
        bool flyout_busy = false;
        if (d.flyout) {
            const float prev_slide = d.flyout_slide.value;
            const float prev_pill = d.flyout_pill_hover.value;
            const int32_t sm = alg_spring_step(&d.flyout_slide, dt_ms);
            const int32_t pm = alg_spring_step(&d.flyout_pill_hover, dt_ms);
            if (sm != 0 || d.flyout_slide.value != prev_slide) {
                arrange(self, d);
                redraw = true;
            }
            if (pm != 0 || d.flyout_pill_hover.value != prev_pill) redraw = true;
            if (sm != 0 || pm != 0) flyout_busy = true;
        }

        // 更新吸附预览和停靠提示。
        bool liquid_busy = false;
        if (d.drag.overlay) {
            const int32_t cm = alg_spring_step(&d.liquid.compass, dt_ms);
            int32_t pm_any = 0;
            if (d.liquid.has_preview) {
                pm_any |= alg_spring_step(&d.liquid.px, dt_ms);
                pm_any |= alg_spring_step(&d.liquid.py, dt_ms);
                pm_any |= alg_spring_step(&d.liquid.pw, dt_ms);
                pm_any |= alg_spring_step(&d.liquid.ph, dt_ms);
                pm_any |= alg_spring_step(&d.liquid.attract, dt_ms);
                if (!d.drag.proposal && d.liquid.attract.value <= 0.02f &&
                    alg_spring_is_active(&d.liquid.attract) == 0) {
                    d.liquid.has_preview = false;
                }
            }
            if (cm != 0 || pm_any != 0) {
                liquid_busy = true;
                redraw = true;
                alg_widget_invalidate(d.drag.overlay);
            }
        }
        // 邻近工具条平滑侧移让位弹簧。
        bool shift_busy = false;
        if (!d.toolbar_shifts.empty()) {
            bool shift_moved = false;
            for (auto it = d.toolbar_shifts.begin(); it != d.toolbar_shifts.end(); ) {
                const float prev = it->dx.value;
                const int32_t m = alg_spring_step(&it->dx, dt_ms);
                if (m != 0 || it->dx.value != prev) shift_moved = true;
                if (m != 0) {
                    shift_busy = true;
                    ++it;
                } else if (std::fabs(it->dx.value) < 0.05f && std::fabs(it->dx.target) < 0.05f) {
                    it = d.toolbar_shifts.erase(it);
                    shift_moved = true;
                } else {
                    ++it;
                }
            }
            if (shift_moved) {
                arrange(self, d);
                redraw = true;
            }
        }
        if (d.liquid.settle_t > 0.0f) {
            const float dur = d.liquid.settle_is_toolbar ? 0.22f : 0.26f;
            d.liquid.settle_t = std::max(0.0f, d.liquid.settle_t - dt_sec / dur);
            if (d.liquid.settle_t <= 0.0f) {
                d.liquid.settle_body = 0;
                d.liquid.settle_is_toolbar = false;
            } else {
                liquid_busy = true;
            }
            redraw = true;
        }

        if (redraw) {
            alg_widget_invalidate(self);
            if (d.flyout && d.flyout_surface) alg_widget_invalidate(d.flyout_surface);
        }
        const bool need_more = d.pending_open || d.pending_hide || pin_busy || flyout_busy || liquid_busy || shift_busy;
        d.anim_ticking = need_more;
        return need_more ? 1 : 0;
    }
    if (event == ALG_WE_RESIZE) {
        arrange(self, d);
        return 1;
    }
    if (event == ALG_WE_PAINT) {
        arrange(self, d);
        if (!d.home && !d.floats.empty()) {
            for (alg_window floating : d.floats) {
                if (!floating) continue;
                alg_widget sat = alg_widget_child_at(alg_window_root(floating), 0);
                if (Dock* sd = dock_of(sat); sd && sync_satellite_style(self, sat, sd->tree.selected)) {
                    alg_widget_invalidate(sat);
                }
            }
        }
        paint_tabs(self, info->canvas, d.tree, d.home != 0);
        paint_edge_tabs(self, info->canvas, d);
        if (d.home) {
            const bool compact_fl = compact_toolbar_float(self) && strip_height(d.tree) > 0;
            const auto close = floating_close_rect(self, d);
            const bool close_hot = d.hot_caption != 0;
            if (compact_fl) {
                if (close_hot && close.w >= 14.f && close.h >= 14.f) {
                    const float sz = std::min(20.f, std::min(close.w - 2.f, close.h - 2.f));
                    const alg_rect cpill{
                        std::floor(close.x + (close.w - sz) * 0.5f),
                        std::floor(close.y + (close.h - sz) * 0.5f),
                        sz, sz};
                    alg_canvas_fill_round_rect(info->canvas, &cpill, 4.f, close_button_bg(self, true));
                }
                draw_fluent_cross(info->canvas, close.x + close.w * 0.5f, close.y + close.h * 0.5f,
                                  3.5f, 1.15f, close_button_ink(self, close_hot));
                const bool active = algui_dock_window_active(alg_widget_window(self));
                const alg_color acc = alg_widget_style_color(self, ALGUI_STYLE_DOCK_TAB_ACCENT,
                                                             {124, 110, 230, 255}, ALG_STYLE_ANY_STATE);
                const alg_color border_c = d.snap_locked ? (acc.a ? acc : alg_color{124, 110, 230, 255})
                                                         : dock_border_color(self, active);
                if (border_c.a && d.tree.rect.w > 2.f && d.tree.rect.h > 2.f) {
                    const float sw = d.snap_locked ? 1.5f : 1.0f;
                    const float half = sw * 0.5f;
                    const alg_rect fr{d.tree.rect.x + half, d.tree.rect.y + half,
                                      d.tree.rect.w - sw, d.tree.rect.h - sw};
                    alg_canvas_stroke_round_rect(info->canvas, &fr, 5.5f, border_c, sw);
                }
            } else {
                alg_canvas_fill_rect(info->canvas, &close, caption_background(self, false));
                if (close_hot && close.w > 6.f && close.h > 6.f) {
                    const alg_rect cpill{close.x + 3.f, close.y + 3.f, close.w - 6.f, close.h - 6.f};
                    alg_canvas_fill_round_rect(info->canvas, &cpill, 4.f, close_button_bg(self, true));
                }
                draw_fluent_cross(info->canvas, close.x + close.w * 0.5f, close.y + close.h * 0.5f,
                                  3.8f, 1.15f, close_button_ink(self, close_hot));
                const bool active = algui_dock_window_active(alg_widget_window(self));
                const alg_color border_c = dock_border_color(self, active);
                if (border_c.a && d.tree.rect.w > 1.f && d.tree.rect.h > 1.f) {
                    const alg_rect fr{d.tree.rect.x + 0.5f, d.tree.rect.y + 0.5f,
                                      d.tree.rect.w - 1.f, d.tree.rect.h - 1.f};
                    alg_canvas_stroke_rect(info->canvas, &fr, border_c, 1.f);
                }
            }
        }
        return 1;
    }
    if (event == ALG_WE_KEY_DOWN && info->key == ALG_KEY_ESCAPE && (drag.body || drag.splitter)) {
        if (d.home) {
            finish_foreign(self, d, false);
            if (drag.started) algui_dock_move_window(alg_widget_window(self), drag.window_origin);
        }
        finish(self, d, false);
        return 1;
    }
    if (event != ALG_WE_POINTER_MOVE && event != ALG_WE_POINTER_DOWN &&
        event != ALG_WE_POINTER_UP && event != ALG_WE_CURSOR_QUERY) return 0;
    if (event == ALG_WE_POINTER_MOVE && !drag.body && !drag.splitter) {
        const auto bounds = alg_widget_get_bounds(self);
        if (auto* n = at(d.tree, bounds.x + info->x, bounds.y + info->y);
            d.pressed_caption || (n && (grip_only(*n) || (d.home && strip_height(*n) > 0)))) alg_widget_invalidate(self);
        return 0;
    }
    const auto bounds = alg_widget_get_bounds(self);
    const float x = bounds.x + info->x, y = bounds.y + info->y;
    if (event == ALG_WE_POINTER_UP && d.pressed_caption) {
        auto body = d.pressed_caption;
        d.pressed_caption = 0;
        Node* node = group(d.tree, body);
        if (!node || node->selected != body) return 1;
        const auto button = d.home ? floating_close_rect(self, d) : caption_button(node->rect, d.pressed_pin);
        if (!contains(button, x, y)) return 1;
        if (d.home) alg_window_request_close(alg_widget_window(self));
        else if (d.pressed_pin) unpin(self, d, *node);
        else algui_dock_set_pane_visible(self, body, 0);
        return 1;
    }
    if (event == ALG_WE_CURSOR_QUERY) {
        Node* n = drag.splitter ? drag.splitter : at(d.tree, x, y);
        const bool compact_fl = d.home != 0 && compact_toolbar_float(self);
        if ((drag.body && toolbar_height(drag.body) > 0) ||
            (n && (grip_only(*n) || (d.home && strip_height(*n) > 0)) &&
             contains(toolbar_grip(*n, d.home != 0, compact_fl), x, y))) return ALG_CURSOR_SIZE_ALL;
        if (n && !n->children.empty() && !fixed_divider(*n)) return n->horizontal ? ALG_CURSOR_SIZE_WE : ALG_CURSOR_SIZE_NS;
        return -1;
    }
    if (event == ALG_WE_POINTER_DOWN) {
        d.pressed_caption = 0;
        if (d.home) finish_foreign(self, d, false);
        finish(self, d, false); // 从平台打断的指针序列中恢复
        arrange(self, d);
        if (d.home && contains(floating_close_rect(self, d), x, y)) {
            d.pressed_caption = d.tree.selected;
            d.pressed_pin = false;
            return 1;
        }
        if (auto badge = badge_at(d, x, y)) {
            open_flyout(self, d, badge, true);
            return 1;
        }
        collapse_flyout(self, d);
        Node* n = at(d.tree, x, y);
        if (!n) return 0;
        if (!d.home && has_tools(*n)) {
            for (bool pin : {true, false}) {
                if (contains(caption_button(n->rect, pin), x, y)) {
                    d.pressed_caption = n->selected;
                    d.pressed_pin = pin;
                    return 1;
                }
            }
        }
        if (!n->children.empty()) {
            if (fixed_divider(*n)) return 0;
            drag.splitter = n;
            drag.initial_fraction = n->fraction;
            const auto& first = n->children.front().rect;
            drag.first_size = n->horizontal ? first.w : first.h;
        } else {
            const bool compact_fl = d.home != 0 && compact_toolbar_float(self);
            if (d.home && strip_height(*n) > 0 && contains(toolbar_grip(*n, true, compact_fl), x, y))
                drag.body = n->selected;
            for (size_t i = 0; i < n->tabs.size(); ++i)
                if (contains(tab_rect(self, *n, i, d.home != 0), x, y)) { drag.body = n->tabs[i].body; break; }
            if (!drag.body && use_bottom_tabs(self, *n, d.home != 0) &&
                contains(caption_rect(*n, d.home != 0), x, y)) {
                drag.body = n->selected;
            }
            if (!drag.body) return 0;
            if (toolbar_height(drag.body) > 0.f) {
                const alg_rect p = toolbar_panel(*n, d.home != 0);
                drag.grab_offset_x = std::clamp(x - p.x, 6.f, 24.f);
                drag.grab_offset_y = std::clamp(y - p.y, 4.f, std::max(4.f, p.h - 4.f));
            }
        }
        drag.start_x = x;
        drag.start_y = y;
        if (d.home) drag.window_origin = algui_dock_client_to_screen(alg_widget_window(self), {});
        drag.focus = alg_window_focused_widget(alg_widget_window(self));
        remember_focus(d.tree, drag.focus);
        alg_widget_set_focus(self); // 在整个指针序列期间接收 Esc
        return 1;
    }
    if (!drag.body && !drag.splitter) return 0;
    if (drag.splitter) {
        Node& n = *drag.splitter;
        const float space = (n.horizontal ? n.rect.w : n.rect.h) - kDivider;
        if (space > 0) {
            const float delta = n.horizontal ? x - drag.start_x : y - drag.start_y;
            const float min = std::min(0.5f, kMinPane / space);
            n.fraction = std::clamp((drag.first_size + delta) / space, min, 1.f - min);
            arrange(self, d);
        }
    } else if (d.home) {
        drag.started = drag.started || std::abs(x - drag.start_x) > 4 ||
                       std::abs(y - drag.start_y) > 4;
        const auto screen = algui_dock_client_to_screen(alg_widget_window(self), {x, y});
        if (drag.started) move_satellite(self, d, screen);
        if (event == ALG_WE_POINTER_UP && finish_foreign(self, d, drag.started)) {
            d.drag = {};
            return 1;
        }
    } else {
        const bool is_tb = toolbar_height(drag.body) > 0.f;
        if (!drag.overlay && (std::abs(x - drag.start_x) > 4 || std::abs(y - drag.start_y) > 4)) {
            drag.overlay = alg_widget_create_ex(self, kGuidesClass, &bounds);
            if (drag.overlay && !is_tb) {
                alg_spring_init(&d.liquid.compass, 0.65f, 0.18f, 0.82f);
                alg_spring_set_target(&d.liquid.compass, 1.0f);
                request_dock_anim(self, d);
            }
        }
        if (drag.overlay) {
            auto* original = group(d.tree, drag.body);
            bool should_detach = false;
            if (original) {
                if (is_tb) {
                    float bt = original->rect.y, bb = original->rect.y + original->rect.h;
                    toolbar_band_y_range(d.tree, bt, bb);
                    should_detach = y < bt - kToolbarDetachHysteresis ||
                                    y > bb + kToolbarDetachHysteresis ||
                                    x < d.tree.rect.x - kToolbarDetachHysteresis ||
                                    x > d.tree.rect.x + d.tree.rect.w + kToolbarDetachHysteresis;
                } else {
                    should_detach = !contains(original->rect, x, y);
                }
            }
            if (should_detach) {
                const auto screen = algui_dock_client_to_screen(alg_widget_window(self), {x, y});
                if (auto satellite = float_pane(self, d, drag.body, screen)) {
                    auto* floated = dock_of(satellite);
                    floated->drag.body = drag.body;
                    floated->drag.started = true;
                    finish(self, d, false);
                    if (event == ALG_WE_POINTER_UP) {
                        floated->layout_before_detach.reset();
                        algui_dock_activate_window(alg_widget_window(satellite));
                        select_tab(satellite, *floated, floated->drag.body);
                        floated->drag = {};
                    } else {
                        d.captured_float = satellite;
                        alg_widget_set_focus(self);
                        move_satellite(satellite, *floated, screen);
                    }
                    return 1;
                }
            }
            track(self, d, x, y);
        }
    }
    if (event == ALG_WE_POINTER_UP) finish(self, d, true);
    alg_widget_invalidate(self);
    return 1;
}

} // namespace

alg_widget ALG_CALL algui_dock_create(alg_widget parent, const alg_rect* rect) {
    return alg_widget_create_ex(parent, ALGUI_CLASS_DOCK_PANE, rect);
}

alg_widget ALG_CALL algui_dock_add(alg_widget host, const char* title, alg_widget relative, int32_t side) {
    Dock* d = dock_of(host);
    if (!d || !valid_side(side)) return 0;
    finish(host, *d, false);
    Node* dest = relative ? group(d->tree, relative) : &d->tree;
    if (!dest || (side == ALGUI_DOCK_CENTER && !dest->children.empty())) return 0;
    if (d->tree.tabs.empty() && d->tree.children.empty()) side = ALGUI_DOCK_CENTER;
    alg_rect empty{};
    alg_widget body = alg_container_create(host, &empty);
    if (!body) return 0;
    d->pane_order.push_back(body);
    alg_widget_set_text(body, title ? title : "");
    alg_widget_set_clip_children(body, 1);
    // 向活跃停靠组追加页签时保持原有页签可见与焦点，调用方可按需切换。
    auto previous = side == ALGUI_DOCK_CENTER ? dest->selected : 0;
    insert(*dest, {body, 0}, side);
    if (side != ALGUI_DOCK_CENTER && !dest->children.empty()) {
        const bool first = side == ALGUI_DOCK_LEFT || side == ALGUI_DOCK_TOP;
        const float share = std::clamp(alg_widget_style_number(host, "dock-new-pane-share",
            0.28f, ALG_STYLE_ANY_STATE), 0.f, 1.f);
        dest->fraction = first ? share : 1.f - share;
    }
    if (previous) dest->selected = previous;
    arrange(host, *d);
    alg_widget_invalidate(host);
    return body;
}

int32_t ALG_CALL algui_dock_select(alg_widget host, alg_widget body) {
    Dock* d = dock_of(host);
    if (!d || !group(d->tree, body)) return 0;
    finish(host, *d, false);
    remember_focus(d->tree, alg_window_focused_widget(alg_widget_window(host)));
    select_tab(host, *d, body);
    return 1;
}

alg_widget ALG_CALL algui_dock_selected(alg_widget host, alg_widget body) {
    Dock* d = dock_of(host);
    Node* n = d ? group(d->tree, body) : nullptr;
    return n ? n->selected : 0;
}

int32_t ALG_CALL algui_dock_set_pane_visible(alg_widget host, alg_widget body, int32_t visible) {
    Dock* d = dock_of(host);
    if (!d || !body || d->captured_float || d->drag.body || d->drag.splitter) return 0;
    if (const int handled = handle_auto_visibility(host, *d, body, visible != 0); handled >= 0)
        return handled;
    auto owner = alg_widget_parent(body);
    auto* source = dock_of(owner);
    if (source && source->home && (source->home == host || owner == host) && group(source->tree, body)) {
        auto window = alg_widget_window(owner);
        if (visible) {
            algui_dock_activate_window(window);
            select_tab(owner, *source, body);
        } else {
            leave_satellite(window, alg_widget_to_user(owner), true);
            if (source->tree.selected) return 0;
            algui_defer_window_close(window);
        }
        return 1;
    }
    if (owner != host) return 0;
    if (group(d->tree, body))
        return visible ? algui_dock_select(host, body) : park_docked(host, *d, body);
    if (visible) return restore_parked(host, *d, body);
    return std::any_of(d->parked.begin(), d->parked.end(),
        [body](const ParkedPane& entry) { return entry.tab.body == body; });
}

int32_t ALG_CALL algui_dock_pane_rect(alg_widget host, alg_widget body, alg_rect* out) {
    Dock* d = dock_of(host);
    if (d && body && body == d->flyout && out) {
        arrange(host, *d);
        *out = d->flyout_rect;
        return 1;
    }
    Node* n = d ? group(d->tree, body) : nullptr;
    if (!n || !out) return 0;
    arrange(host, *d);
    *out = n->rect;
    return 1;
}

int32_t ALG_CALL algui_dock_tab_rect(alg_widget host, alg_widget body, alg_rect* out) {
    Dock* d = dock_of(host);
    Node* n = d ? group(d->tree, body) : nullptr;
    if (!n || !out) return 0;
    arrange(host, *d);
    for (size_t i = 0; i < n->tabs.size(); ++i)
        if (n->tabs[i].body == body) { *out = tab_rect(host, *n, i, d->home != 0); return 1; }
    return 0;
}

int32_t ALG_CALL algui_dock_splitter_rect(alg_widget host, alg_widget body, alg_rect* out) {
    Dock* d = dock_of(host);
    if (!d || !out) return 0;
    Node* parent = nullptr;
    group(d->tree, body, &parent);
    if (!parent) return 0;
    arrange(host, *d);
    *out = parent->divider;
    return 1;
}

int32_t ALG_CALL algui_dock_indicator_rect(alg_widget host, int32_t side, int32_t outer, alg_rect* out) {
    Dock* d = dock_of(host);
    return d && out && guide(*d, side, outer != 0, *out);
}

int32_t ALG_CALL algui_dock_preview_rect(alg_widget host, alg_rect* out) {
    Dock* d = dock_of(host);
    if (!d || !out || !d->drag.proposal) return 0;
    layout(*d->drag.proposal, d->tree.rect, false, false, false, 0.f, false, dock_card_radius(host),
           nullptr, false, nullptr, toolbar_wrap_enabled(host));
    Node* n = group(*d->drag.proposal, d->drag.body);
    if (!n) return 0;
    *out = grip_only(*n) ? toolbar_panel(*n, false) : n->rect;
    return 1;
}

int32_t algui_dock_settle_self(alg_widget widget) {
    Dock* d = dock_of(widget);
    if (d == nullptr) return 0;
    arrange(widget, *d);
    return 1;
}

void ALG_CALL algui_dock_set_arrange_listener(alg_widget host, algui_dock_arrange_fn cb, void* user) {
    if (!host) return;
    if (auto* d = dock_of(host)) {
        d->arrange_cb = cb;
        d->arrange_user = user;
    }
}

int32_t ALG_CALL algui_dock_set_pane_key(alg_widget host, alg_widget body, const char* key_utf8) {
    Dock* d = dock_of(host);
    if (!d || !body || !key_utf8 || !*key_utf8) return 0;
    d->pane_keys[body] = key_utf8;
    return 1;
}

int32_t algui_dock_ctl_register_self(alg_engine engine) {
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = kGuidesClass;
    cls.proc = paint_guides;
    if (!alg_widget_class_register(engine, &cls)) return 0;
    cls.class_name_utf8 = kFlyoutClass;
    cls.flags = ALG_WCF_INTERACTIVE;
    cls.proc = flyout_proc;
    if (!alg_widget_class_register(engine, &cls)) return 0;
    cls.class_name_utf8 = ALGUI_CLASS_DOCK_PANE;
    cls.proc = dock_proc;
    cls.user_data_size = sizeof(Dock);
    return alg_widget_class_register(engine, &cls) ? 3 : 0;
}
