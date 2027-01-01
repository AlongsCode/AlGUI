// 停靠面板的拖拽引导、吸附预览、浮动子窗体与跨窗体停靠逻辑。
#include "dock_internal.h"
#include "../shared/container_content.h"
#include "../shared/window_services.h"

namespace algui::dock_detail {

alg_rect guide_rect(const alg_rect& box, int side, bool outer) {
    const float cx = box.x + box.w * 0.5f, cy = box.y + box.h * 0.5f;
    const float size = std::min({26.0f, box.w / 5, box.h / 5});
    const float gap = size * 1.14f;
    const float dx = outer ? std::max(0.0f, box.w * 0.5f - size) : gap;
    const float dy = outer ? std::max(0.0f, box.h * 0.5f - size) : gap;
    float x = cx, y = cy;
    if (side == ALGUI_DOCK_LEFT) x -= dx;
    if (side == ALGUI_DOCK_RIGHT) x += dx;
    if (side == ALGUI_DOCK_TOP) y -= dy;
    if (side == ALGUI_DOCK_BOTTOM) y += dy;
    return {std::round(x - size / 2), std::round(y - size / 2), size, size};
}

bool guide(Dock& d, int side, bool outer, alg_rect& rect) {
    if (!d.drag.overlay || !valid_side(side)) return false;
    if (toolbar_height(d.drag.body) > 0) return false;
    Node* n = outer ? &d.tree : group(d.tree, d.drag.local_target);
    if (!n && d.drag.foreign_host && d.tree.tabs.empty() && d.tree.children.empty()) n = &d.tree;
    if (!n || (outer && side == ALGUI_DOCK_CENTER)) return false;
    if (!outer && (grip_only(*n) || strip_height(*n) > 0)) return false;
    if (n->children.empty() && n->tabs.size() == 1 && n->selected == d.drag.body) return false;
    if (side == ALGUI_DOCK_CENTER && group(*n, d.drag.body)) return false;
    rect = guide_rect(n->rect, side, outer);
    return rect.w > 0 && rect.h > 0;
}

void update_toolbar_shifts(alg_widget host, Dock& d) {
    if (!d.drag.overlay || toolbar_height(d.drag.body) <= 0.f) {
        if (!d.toolbar_shifts.empty()) {
            d.toolbar_shifts.clear();
            arrange(host, d);
        }
        return;
    }
    std::vector<const Node*> cur_bars;
    collect_toolbar_leaves(d.tree, cur_bars);
    bool changed = false;
    for (const Node* cn : cur_bars) {
        alg_widget b = cn->selected;
        if (!b || b == d.drag.body) continue;
        float want_dx = 0.f;
        if (d.drag.proposal && !d.drag.toolbar_new_row) {
            if (Node* pn = group(*d.drag.proposal, b); pn && std::fabs(pn->rect.y - cn->rect.y) < 4.f) {
                const float raw_delta = pn->rect.x - cn->rect.x;
                if (std::fabs(raw_delta) > 1.f) {
                    want_dx = std::clamp(raw_delta * 0.32f, -22.f, 22.f);
                }
            }
        }
        ToolbarShiftAnim* entry = nullptr;
        for (auto& s : d.toolbar_shifts) {
            if (s.body == b) { entry = &s; break; }
        }
        if (!entry && std::fabs(want_dx) > 0.25f) {
            ToolbarShiftAnim fresh{};
            fresh.body = b;
            alg_spring_init(&fresh.dx, 0.f, 0.14f, 0.88f);
            d.toolbar_shifts.push_back(fresh);
            entry = &d.toolbar_shifts.back();
        }
        if (entry && std::fabs(entry->dx.target - want_dx) > 0.1f) {
            alg_spring_set_target(&entry->dx, want_dx);
            changed = true;
        }
    }
    if (changed) request_dock_anim(host, d);
}

// 候选树已摘除源节点并折叠空组，因此预览能够准确反映腾出的空间。
void sync_liquid_preview(alg_widget host, Dock& d) {
    auto& liq = d.liquid;
    const bool is_tb_drag = toolbar_height(d.drag.body) > 0.f;
    if (is_tb_drag) update_toolbar_shifts(host, d);
    if (!d.drag.proposal) {
        if (liq.has_preview && liq.attract.target != 0.0f) {
            alg_spring_set_target(&liq.attract, 0.0f);
            request_dock_anim(host, d);
        }
        return;
    }
    const float card_r = dock_card_radius(host);
    layout(*d.drag.proposal, d.tree.rect, false, false, false, 0.f, false, card_r,
           nullptr, false, nullptr, toolbar_wrap_enabled(host));
    Node* n = group(*d.drag.proposal, d.drag.body);
    if (!n) {
        if (liq.has_preview && liq.attract.target != 0.0f) {
            alg_spring_set_target(&liq.attract, 0.0f);
            request_dock_anim(host, d);
        }
        return;
    }
    const bool toolbar = grip_only(*n) || is_tb_drag;
    const alg_rect tr = toolbar ? toolbar_panel(*n, false) : n->rect;
    liq.preview_is_toolbar = toolbar;
    liq.preview_new_row = toolbar && d.drag.toolbar_new_row;
    if (toolbar) {
        if (d.drag.toolbar_new_row) {
            liq.rail_x = d.drag.rail_w > 0.f ? d.drag.rail_x : tr.x;
            liq.rail_y = d.drag.rail_y;
            liq.rail_w = d.drag.rail_w > 0.f ? d.drag.rail_w : tr.w;
        } else {
            liq.seam_x = d.drag.seam_x;
            liq.seam_y = tr.y;
            liq.seam_h = tr.h;
        }
    }
    if (!liq.has_preview) {
        if (toolbar) {
            const float sw = std::max(8.0f, tr.w * 0.94f);
            const float sh = std::max(8.0f, tr.h * 0.94f);
            alg_spring_init(&liq.px, tr.x + (tr.w - sw) * 0.5f, 0.14f, 0.86f);
            alg_spring_init(&liq.py, tr.y + (tr.h - sh) * 0.5f, 0.14f, 0.86f);
            alg_spring_init(&liq.pw, sw, 0.14f, 0.86f);
            alg_spring_init(&liq.ph, sh, 0.14f, 0.86f);
            alg_spring_init(&liq.attract, 0.45f, 0.14f, 0.86f);
        } else {
            const float sx = liq.has_cursor ? dock_lerp(liq.cursor_x - tr.w * 0.14f, tr.x, 0.78f) : tr.x;
            const float sy = liq.has_cursor ? dock_lerp(liq.cursor_y - tr.h * 0.14f, tr.y, 0.78f) : tr.y;
            alg_spring_init(&liq.px, sx, 0.20f, 0.78f);
            alg_spring_init(&liq.py, sy, 0.20f, 0.78f);
            alg_spring_init(&liq.pw, std::max(8.0f, tr.w * 0.88f), 0.20f, 0.78f);
            alg_spring_init(&liq.ph, std::max(8.0f, tr.h * 0.88f), 0.20f, 0.78f);
            alg_spring_init(&liq.attract, 0.55f, 0.20f, 0.74f);
        }
        liq.has_preview = true;
    }
    alg_spring_set_target(&liq.px, tr.x);
    alg_spring_set_target(&liq.py, tr.y);
    alg_spring_set_target(&liq.pw, tr.w);
    alg_spring_set_target(&liq.ph, tr.h);
    alg_spring_set_target(&liq.attract, 1.0f);
    request_dock_anim(host, d);
}

void propose(alg_widget host, Dock& d, int side, bool outer) {
    auto& drag = d.drag;
    drag.side = side;
    drag.outer = outer;
    drag.proposal.reset();
    if (side < 0) {
        sync_liquid_preview(host, d);
        return;
    }
    Node candidate = d.tree;
    Tab moved;
    if (drag.foreign_host) {
        Dock* source = dock_of(drag.foreign_host);
        Node* source_group = source ? group(source->tree, drag.body) : nullptr;
        if (!source_group) {
            sync_liquid_preview(host, d);
            return;
        }
        for (const auto& tab : source_group->tabs)
            if (tab.body == drag.body) { moved = tab; break; }
        if (!moved.body) {
            sync_liquid_preview(host, d);
            return;
        }
    } else if (!extract(candidate, drag.body, moved)) {
        sync_liquid_preview(host, d);
        return;
    }
    Node* dest = outer ? &candidate : group(candidate, drag.local_target);
    if (toolbar_height(drag.body) > 0 && drag.local_target && side == ALGUI_DOCK_TOP) {
        // 插入到锚点所在工具条行的上方或正下方。
        Node* section = &candidate;
        while (section->children.size() == 2 && !section->horizontal &&
               strip_height(section->children.front()) > 0) {
            if (group(section->children.front(), drag.local_target)) {
                if (outer) section = &section->children.back();
                break;
            }
            section = &section->children.back();
        }
        dest = section;
    }
    if (candidate.tabs.empty() && candidate.children.empty()) dest = &candidate;
    if (!dest) {
        sync_liquid_preview(host, d);
        return;
    }
    insert(*dest, moved, side);
    const float card_r = dock_card_radius(host);
    layout(candidate, d.tree.rect, false, false, false, 0.f, false, card_r,
           nullptr, false, nullptr, toolbar_wrap_enabled(host));
    drag.proposal = std::move(candidate);
    sync_liquid_preview(host, d);
}

void track(alg_widget host, Dock& d, float x, float y) {
    auto& drag = d.drag;
    d.liquid.cursor_x = x;
    d.liquid.cursor_y = y;
    d.liquid.has_cursor = true;
    if (const float height = toolbar_height(drag.body); height > 0) {
        alg_rect target = d.tree.rect;
        const float h_gap = toolbar_h_gap(dock_card_radius(host));
        const Node* section = &d.tree;
        drag.local_target = 0;
        drag.toolbar_new_row = false;
        int row_idx = 0;
        while (section->children.size() == 2 && !section->horizontal &&
               strip_height(section->children.front()) > 0) {
            const auto& row = section->children.front();
            const auto& rest = section->children.back();
            const bool has_next_row =
                (rest.children.size() == 2 && !rest.horizontal && strip_height(rest.children.front()) > 0) ||
                strip_height(rest) > 0;
            const float top_pad = (row_idx == 0) ? 4.f : 0.f;
            const float bot_pad = has_next_row ? 2.f : 4.f;
            if (x >= target.x && x < target.x + target.w &&
                y >= row.rect.y - top_pad && y < row.rect.y + row.rect.h + bot_pad) {
                const float edge = std::min(6.f, row.rect.h * 0.24f);
                const bool above = y < row.rect.y + edge;
                const bool below = y >= row.rect.y + row.rect.h - edge;
                const bool inside = !above && !below;
                const Node* slot = &row;
                while (!slot->children.empty())
                    slot = &slot->children[x < slot->children.back().rect.x ? 0 : 1];
                if (slot->selected == drag.body) {
                    if (!inside && !row.children.empty()) {
                        if (alg_widget other = first_other_toolbar_in_row(row, drag.body)) {
                            drag.local_target = other;
                            drag.toolbar_new_row = true;
                            drag.rail_x = target.x + 2.f;
                            drag.rail_w = std::max(0.f, target.w - 4.f);
                            drag.rail_y = below ? (row.rect.y + row.rect.h + 1.f) : std::max(target.y + 2.f, row.rect.y);
                            propose(host, d, ALGUI_DOCK_TOP, below);
                            return;
                        }
                    }
                    propose(host, d, -1, false);
                    return;
                }
                drag.local_target = slot->selected;
                if (inside) {
                    const alg_rect sp = toolbar_panel(*slot, false);
                    const bool left_side = x < slot->rect.x + toolbar_width(*slot, h_gap) * 0.5f;
                    drag.toolbar_new_row = false;
                    drag.seam_x = left_side ? std::max(target.x + 2.f, sp.x - h_gap * 0.5f)
                                            : std::min(target.x + target.w - 2.f, sp.x + sp.w + h_gap * 0.5f);
                    drag.seam_y = sp.y;
                    drag.seam_h = sp.h;
                    propose(host, d, left_side ? ALGUI_DOCK_LEFT : ALGUI_DOCK_RIGHT, false);
                } else {
                    drag.toolbar_new_row = true;
                    drag.rail_x = target.x + 2.f;
                    drag.rail_w = std::max(0.f, target.w - 4.f);
                    drag.rail_y = below ? (row.rect.y + row.rect.h + 1.f) : std::max(target.y + 2.f, row.rect.y);
                    propose(host, d, ALGUI_DOCK_TOP, below);
                }
                return;
            }
            section = &section->children.back();
            ++row_idx;
        }
        target.h = std::min(target.h, height + 6.f);
        drag.toolbar_new_row = true;
        drag.rail_x = target.x + 2.f;
        drag.rail_w = std::max(0.f, target.w - 4.f);
        drag.rail_y = target.y + 2.f;
        propose(host, d, contains(target, x, y) ? ALGUI_DOCK_TOP : -1, true);
        return;
    }
    alg_widget previous = drag.local_target;
    drag.local_target = 0;
    if (Node* hovered = at(d.tree, x, y)) {
        for (const auto& tab : hovered->tabs) {
            if (tab.body != drag.body) { drag.local_target = tab.body; break; }
        }
    }
    // 优先检测外缘停靠目标，避免被小面板局部目标遮蔽。
    for (bool outer : {true, false}) {
        for (int side = ALGUI_DOCK_CENTER; side <= ALGUI_DOCK_BOTTOM; ++side) {
            alg_rect r{};
            if (!guide(d, side, outer, r) || !contains(r, x, y)) continue;
            if (side != drag.side || outer != drag.outer || (!outer && previous != drag.local_target))
                propose(host, d, side, outer);
            return;
        }
    }
    propose(host, d, -1, false);
}

void track_caption(alg_widget host, Dock& d, float x, float y) {
    const bool over_flyout = d.flyout && contains(d.flyout_rect, x, y);
    Node* node = over_flyout ? nullptr : at(d.tree, x, y);
    alg_widget body = 0;
    alg_widget tab_hot = 0;
    bool pin = false;
    if (d.home) {
        if (contains(floating_close_rect(host, d), x, y)) body = d.tree.selected;
    } else if (over_flyout || (node && has_tools(*node))) {
        const auto r = over_flyout ? d.flyout_rect : node->rect;
        pin = contains(caption_button(r, true), x, y);
        if (pin || contains(caption_button(r, false), x, y)) body = over_flyout ? d.flyout : node->selected;
    }
    if (!over_flyout && node && use_bottom_tabs(host, *node, d.home != 0)) {
        const auto rects = bottom_tab_rects(host, *node, d.home != 0);
        for (size_t i = 0; i < rects.size() && i < node->tabs.size(); ++i) {
            if (contains(rects[i], x, y)) { tab_hot = node->tabs[i].body; break; }
        }
    }
    Node* hot_sp = (!over_flyout && node && !node->children.empty() && !fixed_divider(*node)) ? node : nullptr;
    if (body != d.hot_caption || pin != d.hot_pin || tab_hot != d.hot_tab || hot_sp != d.hot_splitter) {
        d.hot_caption = body;
        d.hot_pin = pin;
        d.hot_tab = tab_hot;
        d.hot_splitter = hot_sp;
        sync_pin_hover(host, d, body, pin);
        alg_widget_invalidate(host);
    }
}

void clear_foreign_drag(alg_widget home, Dock& target) {
    if (!target.drag.foreign_host) return;
    if (Dock* src = dock_of(target.drag.foreign_host); src && src->snap_locked) {
        src->snap_locked = false;
        alg_widget_invalidate(target.drag.foreign_host);
    }
    alg_widget_destroy(target.drag.overlay);
    target.drag = {};
    const bool had_shifts = !target.toolbar_shifts.empty();
    clear_toolbar_shifts(target);
    target.liquid.has_preview = false;
    target.liquid.preview_is_toolbar = false;
    target.liquid.preview_new_row = false;
    target.liquid.has_cursor = false;
    alg_spring_snap(&target.liquid.attract, 0.0f);
    if (had_shifts) arrange(home, target);
    alg_widget_invalidate(home);
}

void leave_satellite(alg_window window, void* user, bool hide) {
    auto satellite = alg_widget_from_user(user);
    Dock* source = dock_of(satellite);
    Dock* target = source ? dock_of(source->home) : nullptr;
    if (!target || !source->tree.selected) return;
    remember_focus(source->tree, alg_window_focused_widget(window));
    const Tab pane = source->tree.tabs.front();
    if (target->drag.foreign_host == satellite) clear_foreign_drag(source->home, *target);
    if (hide) target->parked.reserve(target->parked.size() + 1);
    if (algui_reparent_content(pane.body, source->home)) {
        if (target->captured_float == satellite) target->captured_float = 0;
        source->tree = {};
        algui_dock_activate_window(alg_widget_window(source->home));
        if (hide) {
            target->parked.push_back({pane, std::move(source->return_slot)});
            alg_widget_set_visible(pane.body, 0);
            alg_widget next = first_selected(target->tree);
            if (next) select_tab(source->home, *target, next);
            else alg_widget_set_focus(source->home);
            alg_widget_invalidate(source->home);
        } else {
            restore_slot(target->tree, pane, source->return_slot);
            select_tab(source->home, *target, pane.body);
            trigger_liquid_settle(source->home, *target, pane.body);
        }
        std::erase(target->floats, window);
        target->float_hosts.erase(window);
    }
}

void hide_on_close(alg_window window, void* satellite) {
    leave_satellite(window, satellite, true);
}

bool sync_satellite_style(alg_widget host, alg_widget satellite, alg_widget body) {
    bool changed = false;
    alg_window host_win = alg_widget_window(host);
    alg_window sat_win = alg_widget_window(satellite);
    if (host_win && sat_win) {
        const alg_color before = algui_dock_window_background(sat_win);
        const alg_color target = algui_dock_window_background(host_win);
        if (!color_eq(before, target)) {
            algui_dock_inherit_window_background(sat_win, host_win);
            changed = true;
        }
    }
    const bool is_toolbar = body && toolbar_height(body) > 0;
    const alg_color sentinel{1, 2, 3, 0};
    constexpr const char* kKeys[] = {
        ALGUI_STYLE_DOCK_TAB_BG,
        ALGUI_STYLE_DOCK_TAB_SELECTED,
        ALGUI_STYLE_DOCK_TAB_HOVER,
        ALGUI_STYLE_DOCK_TAB_TEXT,
        ALGUI_STYLE_DOCK_TAB_ACTIVE_TEXT,
        ALGUI_STYLE_DOCK_TAB_ACCENT,
        ALGUI_STYLE_DOCK_BORDER,
        ALGUI_STYLE_DOCK_ACTIVE_BORDER,
        ALGUI_STYLE_DOCK_CLOSE_HOVER,
        ALGUI_STYLE_DOCK_GUIDE_COLOR,
        ALGUI_STYLE_DOCK_GUIDE_BG,
        ALGUI_STYLE_DOCK_PREVIEW_COLOR,
        ALGUI_STYLE_SPLITTER_HANDLE_COLOR,
    };
    for (const char* key : kKeys) {
        alg_color src = alg_widget_style_color(host, key, sentinel, ALG_STYLE_ANY_STATE);
        if (is_toolbar) {
            const alg_color ov = alg_widget_style_color(body, key, sentinel, ALG_STYLE_ANY_STATE);
            if (!color_eq(ov, sentinel)) src = ov;
        }
        if (color_eq(src, sentinel)) continue;
        const alg_color cur = alg_widget_style_color(satellite, key, sentinel, ALG_STYLE_ANY_STATE);
        if (!color_eq(cur, src)) {
            alg_widget_set_style_color_all(satellite, key, src);
            changed = true;
        }
    }
    const float bot_src = alg_widget_style_number(host, ALGUI_STYLE_DOCK_TABS_BOTTOM, 0.f, ALG_STYLE_ANY_STATE);
    const float bot_cur = alg_widget_style_number(satellite, ALGUI_STYLE_DOCK_TABS_BOTTOM, 0.f, ALG_STYLE_ANY_STATE);
    if (bot_src != bot_cur) {
        alg_widget_set_style_number(satellite, ALGUI_STYLE_DOCK_TABS_BOTTOM, bot_src, ALG_STYLE_ANY_STATE);
        changed = true;
    }
    const float cfl_src = compact_toolbar_float(host) ? 1.f : 0.f;
    const float cfl_cur = alg_widget_style_number(satellite, "dock-toolbar-compact-float", 0.f, ALG_STYLE_ANY_STATE);
    if (cfl_src != cfl_cur) {
        alg_widget_set_style_number(satellite, "dock-toolbar-compact-float", cfl_src, ALG_STYLE_ANY_STATE);
        changed = true;
    }
    return changed;
}

alg_widget float_pane(alg_widget host, Dock& source, alg_widget body, alg_point screen) {
    Node* parent = nullptr;
    Node* n = group(source.tree, body, &parent);
    if (!n) return 0;
    Node remaining = source.tree;
    Tab pane;
    if (!extract(remaining, body, pane)) return 0;
    const std::string title = alg_widget_get_text(body);
    alg_window_desc desc{};
    desc.struct_size = sizeof(desc);
    desc.title_utf8 = title.c_str();
    desc.width = static_cast<int>(std::clamp(n->rect.w, 250.0f, 800.0f));
    desc.height = static_cast<int>(std::clamp(n->rect.h, 160.0f, 650.0f));
    const float tool_height = toolbar_height(body);
    const bool compact_fl = tool_height > 0.f && compact_toolbar_float(host);
    if (tool_height > 0) {
        const float width = alg_widget_style_number(body, ALGUI_STYLE_DOCK_TOOLBAR_WIDTH, n->rect.w, ALG_STYLE_ANY_STATE);
        if (compact_fl) {
            desc.width = static_cast<int>(std::clamp(
                std::ceil(width + kCompactFloatCloseW + kCompactFloatPadX * 2.f), 48.f, 4096.f));
            desc.height = static_cast<int>(std::clamp(
                std::ceil(tool_height + kCompactFloatPadY * 2.f), 26.f, 4096.f));
        } else {
            desc.width = static_cast<int>(std::clamp(width + 2, 32.f, 4096.f));
            desc.height = static_cast<int>(std::clamp(tool_height + kToolbarCaption + 1, 24.f, 4096.f));
        }
    }
    // 浮动窗口的页签栏直接充当标题栏，复用与主宿主一致的指针捕获与停靠路径。
    desc.flags = compact_fl ? ALG_WINDOW_FRAMELESS : (ALG_WINDOW_RESIZABLE | ALG_WINDOW_FRAMELESS);
    alg_window floating = alg_window_create(alg_widget_engine(host), &desc);
    if (!floating) return 0;
    algui_dock_inherit_window_background(floating, alg_widget_window(host));
    const alg_rect bounds{0, 0, static_cast<float>(desc.width), static_cast<float>(desc.height)};
    auto satellite = algui_dock_create(alg_window_root(floating), &bounds);
    auto* dock = dock_of(satellite);
    if (!dock || !algui_reparent_content(body, satellite)) {
        algui_defer_window_close(floating);
        return 0;
    }
    sync_satellite_style(host, satellite, body);
    dock->return_slot = placement_of(source.tree, *n, parent, body);
    dock->home = host;
    dock->layout_before_detach = std::move(source.tree);
    dock->focus_before_detach = source.drag.focus;
    source.floats.push_back(floating);
    source.float_hosts[floating] = satellite;
    source.tree = std::move(remaining);
    alg_widget_set_style_number(satellite, ALGUI_STYLE_FILL_PARENT, 1, ALG_STYLE_ANY_STATE);
    insert(dock->tree, pane, ALGUI_DOCK_CENTER);
    algui_dock_set_close_hook(floating, hide_on_close, alg_widget_to_user(satellite));
    alg_window_set_resize_border(floating, compact_fl ? 0 : 5);
    float anchor_x = 32.f;
    float anchor_y = kStrip * 0.5f;
    if (compact_fl) {
        anchor_x = std::clamp(source.drag.grab_offset_x + kCompactFloatPadX,
                              kCompactFloatPadX + 4.f,
                              std::max(kCompactFloatPadX + 4.f, static_cast<float>(desc.width) - kCompactFloatCloseW - 8.f));
        anchor_y = std::clamp(source.drag.grab_offset_y + kCompactFloatPadY,
                              kCompactFloatPadY + 4.f,
                              std::max(kCompactFloatPadY + 4.f, static_cast<float>(desc.height) - kCompactFloatPadY - 4.f));
    } else if (tool_height > 0.f) {
        anchor_x = std::clamp(source.drag.grab_offset_x, 8.f, 32.f);
        anchor_y = kToolbarCaption * 0.5f;
    }
    dock->drag.start_x = anchor_x;
    dock->drag.start_y = anchor_y;
    algui_dock_move_window(floating, {screen.x - anchor_x, screen.y - anchor_y});
    algui_dock_show_drag_window(floating);
    clear_toolbar_shifts(source);
    arrange(satellite, *dock);
    arrange(host, source);
    alg_widget_invalidate(host);
    return satellite;
}

bool track_foreign(alg_widget satellite, Dock& source, alg_point screen) {
    Dock* target = dock_of(source.home);
    if (!target) return false;
    const alg_point p = algui_dock_screen_to_client(alg_widget_window(source.home), screen);
    if (!contains(target->tree.rect, p.x, p.y)) {
        if (target->drag.foreign_host == satellite) clear_foreign_drag(source.home, *target);
        return false;
    }
    const bool is_tb = source.drag.body && toolbar_height(source.drag.body) > 0.f;
    if (!target->drag.overlay) {
        if (target->drag.body || target->drag.splitter) return true;
        target->drag.overlay = alg_widget_create_ex(source.home, kGuidesClass, &target->tree.rect);
        if (!target->drag.overlay) return true;
        target->drag.body = source.drag.body;
        target->drag.foreign_host = satellite;
        if (!is_tb) {
            alg_spring_init(&target->liquid.compass, 0.65f, 0.18f, 0.82f);
            alg_spring_set_target(&target->liquid.compass, 1.0f);
            request_dock_anim(source.home, *target);
            algui_dock_raise_window(alg_widget_window(source.home));
        }
    }
    if (target->drag.foreign_host != satellite) return true;
    track(source.home, *target, p.x, p.y);
    alg_widget_invalidate(source.home);
    return true;
}

bool finish_foreign(alg_widget satellite, Dock& source, bool accept) {
    if (source.snap_locked) {
        source.snap_locked = false;
        alg_widget_invalidate(satellite);
    }
    Dock* target = dock_of(source.home);
    if (!target || target->drag.foreign_host != satellite) return false;
    auto body = target->drag.body;
    auto proposal = std::move(target->drag.proposal);
    clear_foreign_drag(source.home, *target);
    if (!accept || !proposal || !algui_reparent_content(body, source.home)) return false;
    alg_window floating = alg_widget_window(satellite);
    source.tree = {};
    target->tree = std::move(*proposal);
    std::erase(target->floats, floating);
    target->float_hosts.erase(floating);
    algui_dock_activate_window(alg_widget_window(source.home));
    select_tab(source.home, *target, body);
    trigger_liquid_settle(source.home, *target, body);
    algui_defer_window_close(floating);
    return true;
}

void move_satellite(alg_widget satellite, Dock& source, alg_point screen) {
    const bool is_tb = source.drag.body && toolbar_height(source.drag.body) > 0.f;
    if (track_foreign(satellite, source, screen)) {
        Dock* target = dock_of(source.home);
        const bool has_prop = target && target->drag.proposal.has_value();
        if (is_tb) {
            if (source.snap_locked != has_prop) {
                source.snap_locked = has_prop;
                alg_widget_invalidate(satellite);
            }
        } else if (has_prop) {
            algui_dock_raise_window(alg_widget_window(source.home));
            return;
        }
    } else if (is_tb && source.snap_locked) {
        source.snap_locked = false;
        alg_widget_invalidate(satellite);
    }
    auto window = alg_widget_window(satellite);
    algui_dock_move_window(window, {screen.x - source.drag.start_x, screen.y - source.drag.start_y});
    algui_dock_raise_window(window);
}

void finish(alg_widget host, Dock& d, bool accept) {
    if (d.drag.foreign_host) {
        clear_foreign_drag(host, d);
        return;
    }
    if (!d.drag.body && !d.drag.splitter) return;
    Drag ended = std::move(d.drag);
    d.drag = {};
    clear_toolbar_shifts(d);
    d.liquid.has_preview = false;
    d.liquid.preview_is_toolbar = false;
    d.liquid.preview_new_row = false;
    d.liquid.has_cursor = false;
    alg_spring_snap(&d.liquid.attract, 0.0f);
    if (ended.overlay) alg_widget_destroy(ended.overlay);
    if (!accept && ended.splitter) ended.splitter->fraction = ended.initial_fraction;
    const bool moved = accept && ended.proposal.has_value();
    if (moved) d.tree = std::move(*ended.proposal);
    if (accept && ended.body && (moved || !ended.overlay)) {
        select_tab(host, d, ended.body);
        if (moved) trigger_liquid_settle(host, d, ended.body);
    } else {
        arrange(host, d);
        if (ended.focus && alg_widget_kind_of(ended.focus) >= 0) alg_widget_set_focus(ended.focus);
        alg_widget_invalidate(host);
    }
}

} // namespace algui::dock_detail
