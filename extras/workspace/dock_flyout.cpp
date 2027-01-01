// 停靠面板的焦点记忆、位置停放/恢复及自动隐藏抽屉逻辑。
#include "dock_internal.h"
#include "../shared/container_content.h"
#include "../shared/surface_color.h"
#include "../shared/window_services.h"

namespace algui::dock_detail {

// 焦点可能位于任意后代控件（如原位属性编辑器）上。
void remember_focus(Node& tree, alg_widget focused) {
    for (auto ancestor = focused; ancestor; ancestor = alg_widget_parent(ancestor)) {
        if (Node* n = group(tree, ancestor)) {
            for (Tab& tab : n->tabs)
                if (tab.body == ancestor) tab.focus = focused;
            return;
        }
    }
}

void select_tab(alg_widget host, Dock& d, alg_widget body) {
    Node* n = group(d.tree, body);
    if (!n) return;
    n->selected = body;
    arrange(host, d);
    for (Tab& tab : n->tabs) {
        if (tab.body != body) continue;
        alg_widget target = algui_restore_content_focus(body, tab.focus);
        alg_widget_set_focus(target ? target : host);
        break;
    }
    alg_widget_invalidate(host);
}

alg_widget first_selected(Node& node) {
    Node* leaf = &node;
    while (!leaf->children.empty()) leaf = &leaf->children.front();
    return leaf->selected;
}

void collect_panes(const Node& node, std::vector<alg_widget>& panes) {
    for (const auto& tab : node.tabs) panes.push_back(tab.body);
    for (const auto& child : node.children) collect_panes(child, panes);
}

// 面板可能紧邻整棵分割子树，恢复时必须匹配共同祖先，避免全高面板退化为半高面板。
Node* surviving_sibling(Node& tree, const std::vector<alg_widget>& panes) {
    for (const auto& tab : tree.tabs)
        if (std::find(panes.begin(), panes.end(), tab.body) != panes.end()) return &tree;
    if (tree.children.empty()) return nullptr;
    auto* first = surviving_sibling(tree.children[0], panes);
    auto* second = surviving_sibling(tree.children[1], panes);
    return first && second ? &tree : (first ? first : second);
}

Node* first_non_toolbar_leaf(Node& node) {
    if (node.children.empty()) {
        return strip_height(node) > 0.f ? nullptr : &node;
    }
    if (Node* a = first_non_toolbar_leaf(node.children[0])) return a;
    return first_non_toolbar_leaf(node.children[1]);
}

Node* workspace_root_below_toolbars(Node& root) {
    Node* cur = &root;
    while (!cur->children.empty() && !cur->horizontal && strip_height(cur->children.front()) > 0.f) {
        cur = &cur->children.back();
    }
    return cur;
}

Placement placement_of(Node& tree, Node& node, Node* parent, alg_widget body) {
    Placement result;
    for (size_t i = 0; i < node.tabs.size(); ++i) {
        if (node.tabs[i].body == body) result.index = i;
        else {
            result.siblings.push_back(node.tabs[i].body);
            if (!result.anchor) result.anchor = node.tabs[i].body;
        }
    }
    if (parent) {
        const bool first = &node == &parent->children.front();
        auto& sibling = parent->children[first ? 1 : 0];
        const int split_side = parent->horizontal ? (first ? ALGUI_DOCK_LEFT : ALGUI_DOCK_RIGHT)
                                                  : (first ? ALGUI_DOCK_TOP : ALGUI_DOCK_BOTTOM);
        const bool split_outer = (parent == &tree);
        const float split_fraction = parent->fraction;
        std::vector<alg_widget> split_siblings;
        collect_panes(sibling, split_siblings);

        result.fallback_side = split_side;
        result.fallback_outer = split_outer;
        result.fallback_fraction = split_fraction;
        result.fallback_siblings = split_siblings;

        if (!result.anchor) {
            result.anchor = first_selected(sibling);
            result.siblings = std::move(split_siblings);
            result.outer = split_outer;
            result.fraction = split_fraction;
            result.side = split_side;
        }
    }
    return result;
}

void restore_slot(Node& tree, Tab pane, const Placement& placement, int edge_side_hint) {
    Node* slot = nullptr;
    int side = placement.side;
    bool outer = placement.outer;
    float fraction = placement.fraction;
    const std::vector<alg_widget>* sibs = &placement.siblings;
    const bool is_toolbar_pane = toolbar_height(pane.body) > 0.f;

    if (side == ALGUI_DOCK_CENTER) {
        for (auto peer : placement.siblings)
            if ((slot = group(tree, peer))) break;
        if (!slot) {
            if (placement.fallback_side != ALGUI_DOCK_CENTER) {
                side = placement.fallback_side;
                outer = placement.fallback_outer;
                fraction = placement.fallback_fraction;
                sibs = &placement.fallback_siblings;
            } else if (edge_side_hint != ALGUI_DOCK_CENTER) {
                side = edge_side_hint;
                outer = false;
                fraction = (edge_side_hint == ALGUI_DOCK_LEFT || edge_side_hint == ALGUI_DOCK_TOP) ? 0.25f : 0.75f;
                sibs = nullptr;
            }
        }
    }
    if (side != ALGUI_DOCK_CENTER && !outer && sibs && !sibs->empty()) {
        slot = surviving_sibling(tree, *sibs);
    }
    if (!slot || outer) {
        slot = (!is_toolbar_pane && side != ALGUI_DOCK_CENTER)
            ? workspace_root_below_toolbars(tree)
            : &tree;
    }
    if (slot->children.empty() && slot->tabs.empty()) side = ALGUI_DOCK_CENTER;
    if (side == ALGUI_DOCK_CENTER) {
        if (!is_toolbar_pane) {
            if (Node* safe = first_non_toolbar_leaf(*slot)) slot = safe;
            else while (!slot->children.empty()) slot = &slot->children.front();
        } else {
            while (!slot->children.empty()) slot = &slot->children.front();
        }
        slot->tabs.insert(slot->tabs.begin() + std::min(placement.index, slot->tabs.size()), pane);
        slot->selected = pane.body;
    } else {
        insert(*slot, pane, side);
        slot->fraction = std::clamp(fraction, 0.02f, 0.98f);
    }
}

bool park_docked(alg_widget host, Dock& d, alg_widget body) {
    Node* parent = nullptr;
    Node* node = group(d.tree, body, &parent);
    if (!node) return false;
    auto focused = alg_window_focused_widget(alg_widget_window(host));
    bool needs_focus = false;
    for (auto w = focused; w; w = alg_widget_parent(w))
        if (w == body) { needs_focus = true; break; }
    remember_focus(d.tree, focused);
    ParkedPane pane{};
    pane.placement = placement_of(d.tree, *node, parent, body);
    // 若这是停靠组的最后一个页签，同步更新之前从同组先离开的已停放页签，使反序还原也能重新合并回同一组。
    if (node->tabs.size() == 1u) {
        std::vector<alg_widget> former_peers;
        size_t max_peer_index = 0;
        for (auto& existing : d.parked) {
            if (existing.placement.side != ALGUI_DOCK_CENTER) continue;
            const auto& esibs = existing.placement.siblings;
            if (std::find(esibs.begin(), esibs.end(), body) == esibs.end()) continue;
            existing.placement.fallback_side = pane.placement.fallback_side;
            existing.placement.fallback_outer = pane.placement.fallback_outer;
            existing.placement.fallback_fraction = pane.placement.fallback_fraction;
            existing.placement.fallback_siblings = pane.placement.fallback_siblings;
            former_peers.push_back(existing.tab.body);
            max_peer_index = std::max(max_peer_index, existing.placement.index);
        }
        if (!former_peers.empty()) {
            pane.placement.side = ALGUI_DOCK_CENTER;
            pane.placement.siblings = std::move(former_peers);
            pane.placement.anchor = pane.placement.siblings.front();
            pane.placement.index = max_peer_index + 1u;
        }
    }
    auto anchor = pane.placement.anchor;
    d.parked.reserve(d.parked.size() + 1);
    extract(d.tree, body, pane.tab);
    d.parked.push_back(std::move(pane));
    alg_widget_set_visible(body, 0);
    arrange(host, d);
    if (needs_focus) {
        Node* successor = group(d.tree, anchor);
        if (successor) select_tab(host, d, successor->selected);
        else alg_widget_set_focus(host);
    }
    alg_widget_invalidate(host);
    return true;
}

bool restore_parked(alg_widget host, Dock& d, alg_widget body, int edge_side_hint) {
    const auto it = std::find_if(d.parked.begin(), d.parked.end(),
        [body](const ParkedPane& entry) { return entry.tab.body == body; });
    if (it == d.parked.end()) return false;
    remember_focus(d.tree, alg_window_focused_widget(alg_widget_window(host)));
    restore_slot(d.tree, it->tab, it->placement, edge_side_hint);
    d.parked.erase(it);
    select_tab(host, d, body);
    return true;
}

bool inside_pane(alg_widget pane, alg_widget w) {
    for (; w; w = alg_widget_parent(w)) if (w == pane) return true;
    return false;
}

void collapse_flyout(alg_widget host, Dock& d) {
    if (!d.flyout) return;
    auto focused = alg_window_focused_widget(alg_widget_window(host));
    const bool owned_focus = inside_pane(d.flyout, focused);
    if (owned_focus) {
        for (auto& p : d.parked)
            if (p.tab.body == d.flyout) p.tab.focus = focused;
    }
    alg_widget_set_visible(d.flyout, 0);
    alg_widget_set_visible(d.flyout_surface, 0);
    if (d.pressed_caption == d.flyout) d.pressed_caption = 0;
    d.flyout = 0;
    d.pending_hide = false;
    d.flyout_pill_hot = false;
    alg_spring_snap(&d.flyout_slide, 0.0f);
    alg_spring_snap(&d.flyout_pill_hover, 0.0f);
    if (owned_focus) {
        auto target = algui_restore_content_focus(host, d.focus_before_peek);
        alg_widget_set_focus(target ? target : host);
    }
    d.focus_before_peek = 0;
    alg_widget_invalidate(host);
}

int handle_auto_visibility(alg_widget host, Dock& d, alg_widget body, bool visible, bool pin_group) {
    const auto it = std::find_if(d.edge_tabs.begin(), d.edge_tabs.end(),
        [body](const EdgeTab& tab) { return tab.body == body; });
    if (it == d.edge_tabs.end()) return -1;
    const uint32_t gid = it->group_id;

    struct RestoreItem {
        alg_widget body = 0;
        int side = ALGUI_DOCK_CENTER;
        size_t order = 0;
    };
    std::vector<RestoreItem> targets;
    if (visible && pin_group && gid != 0u) {
        for (const auto& tab : d.edge_tabs) {
            if (tab.group_id != gid) continue;
            size_t idx = targets.size();
            for (const auto& p : d.parked) {
                if (p.tab.body == tab.body) { idx = p.placement.index; break; }
            }
            targets.push_back({tab.body, tab.side, idx});
        }
    } else {
        targets.push_back({it->body, it->side, 0});
    }

    auto in_targets = [&](alg_widget w) {
        return std::any_of(targets.begin(), targets.end(),
                           [w](const RestoreItem& r) { return r.body == w; });
    };
    if (d.flyout && in_targets(d.flyout)) collapse_flyout(host, d);
    if (d.hover_badge && in_targets(d.hover_badge)) d.hover_badge = 0;
    std::erase_if(d.edge_tabs, [&](const EdgeTab& tab) { return in_targets(tab.body); });

    if (visible) {
        std::stable_sort(targets.begin(), targets.end(),
                         [](const RestoreItem& a, const RestoreItem& b) { return a.order < b.order; });
        bool restored_any = false;
        for (const auto& r : targets) {
            if (restore_parked(host, d, r.body, r.side)) restored_any = true;
        }
        if (restored_any) {
            if (group(d.tree, body)) select_tab(host, d, body);
            trigger_pin_anim(host, d, body, /*to_pinned=*/true);
        }
        return restored_any ? 1 : 0;
    }
    arrange(host, d);
    alg_widget_invalidate(host);
    return 1;
}

bool unpin(alg_widget host, Dock& d, Node& node) {
    if (node.tabs.empty()) return false;
    Node* parent = nullptr;
    group(d.tree, node.selected, &parent);
    int side = ALGUI_DOCK_LEFT;
    if (parent) {
        const bool first = &parent->children.front() == &node;
        side = parent->horizontal ? (first ? ALGUI_DOCK_LEFT : ALGUI_DOCK_RIGHT)
                                  : (first ? ALGUI_DOCK_TOP : ALGUI_DOCK_BOTTOM);
    }
    const float extent = side == ALGUI_DOCK_LEFT || side == ALGUI_DOCK_RIGHT ? node.rect.w : node.rect.h;
    const alg_widget active_body = node.selected;
    const alg_widget fallback_anchor =
        parent ? first_selected(parent->children[&parent->children.front() == &node ? 1 : 0]) : 0;
    collapse_flyout(host, d);

    // 整组自动隐藏：一次收起该停靠组下的全部页签，并在摘除前快照同组兄弟与外层分割方位。
    std::vector<alg_widget> bodies;
    bodies.reserve(node.tabs.size());
    std::vector<Placement> placements;
    placements.reserve(node.tabs.size());
    for (const auto& t : node.tabs) {
        bodies.push_back(t.body);
        placements.push_back(placement_of(d.tree, node, parent, t.body));
    }

    auto focused = alg_window_focused_widget(alg_widget_window(host));
    bool needs_focus = false;
    for (alg_widget b : bodies) {
        if (inside_pane(b, focused)) { needs_focus = true; break; }
    }
    remember_focus(d.tree, focused);

    const uint32_t gid = (bodies.size() > 1u) ? d.next_edge_group_id++ : 0u;
    if (d.next_edge_group_id == 0u) d.next_edge_group_id = 1u;

    d.parked.reserve(d.parked.size() + bodies.size());
    d.edge_tabs.reserve(d.edge_tabs.size() + bodies.size());
    bool parked_any = false;
    for (size_t i = 0; i < bodies.size(); ++i) {
        ParkedPane pane{};
        pane.placement = std::move(placements[i]);
        if (!extract(d.tree, bodies[i], pane.tab)) continue;
        d.parked.push_back(std::move(pane));
        d.edge_tabs.push_back({bodies[i], side, extent, gid, {}});
        alg_widget_set_visible(bodies[i], 0);
        parked_any = true;
    }
    if (!parked_any) return false;

    if (needs_focus) {
        Node* successor = fallback_anchor ? group(d.tree, fallback_anchor) : nullptr;
        if (successor) select_tab(host, d, successor->selected);
        else alg_widget_set_focus(host);
    }
    if (active_body) trigger_pin_anim(host, d, active_body, /*to_pinned=*/false);
    arrange(host, d);
    alg_widget_invalidate(host);
    return true;
}

void open_flyout(alg_widget host, Dock& d, alg_widget body, bool focus) {
    if (d.flyout != body) {
        collapse_flyout(host, d);
        if (!d.flyout_surface) {
            alg_rect empty{};
            d.flyout_surface = alg_widget_create_ex(host, kFlyoutClass, &empty);
            if (!d.flyout_surface) return;
        }
        d.focus_before_peek = alg_window_focused_widget(alg_widget_window(host));
        d.flyout = body;
        // 展开进度从 0.14 起步，避免首帧空白。
        alg_spring_init(&d.flyout_slide, 0.14f, 0.14f, 0.94f);
        alg_spring_set_target(&d.flyout_slide, 1.0f);
        alg_spring_init(&d.flyout_pill_hover, 0.0f, 0.16f, 0.85f);
        d.flyout_pill_hot = false;
        trigger_pin_anim(host, d, body, /*to_pinned=*/false);
        arrange(host, d);
        alg_widget_set_visible(d.flyout_surface, 1);
        alg_widget_set_visible(body, 1);
        algui_mdi_raise_child(d.flyout_surface);
        algui_mdi_raise_child(body);
        request_dock_anim(host, d);
        alg_widget_invalidate(host);
    } else if (d.flyout_slide.target != 1.0f) {
        alg_spring_set_target(&d.flyout_slide, 1.0f);
        request_dock_anim(host, d);
    }
    if (focus) {
        for (auto& p : d.parked) {
            if (p.tab.body != body) continue;
            if (auto w = algui_restore_content_focus(body, p.tab.focus)) alg_widget_set_focus(w);
            break;
        }
    }
}

alg_widget badge_at(Dock& d, float x, float y) {
    for (const auto& t : d.edge_tabs)
        if (contains(t.badge, x, y)) return t.body;
    return 0;
}

void update_hover(alg_widget host, Dock& d, float x, float y) {
    auto badge = badge_at(d, x, y);
    if (d.hover_badge != badge) {
        d.hover_badge = badge;
        d.hover_ms = 0;
        alg_widget_invalidate(host);
    }
    const bool editing = d.flyout && inside_pane(d.flyout, alg_window_focused_widget(alg_widget_window(host)));
    const bool open = badge && badge != d.flyout && !editing && !d.pressed_caption;
    if (open != d.pending_open) {
        d.pending_open = open;
        d.hover_ms = 0;
        if (open) request_dock_anim(host, d);
    }
    const alg_rect pill_r = d.flyout ? flyout_pull_pill_rect(d.flyout_rect, d.flyout_side, 1.0f) : alg_rect{};
    const bool on_flyout = contains(d.flyout_rect, x, y) || (d.flyout && contains(pill_r, x, y));
    const bool away = d.flyout && !d.pressed_caption && badge != d.flyout &&
        !on_flyout && !editing;
    if (away != d.pending_hide) {
        d.pending_hide = away;
        d.away_ms = 0;
        if (away) {
            request_dock_anim(host, d);
        } else if (d.flyout && d.flyout_slide.target != 1.0f) {
            // 鼠标在滑回途中重新回到抽屉或边栏，立即拉回展开状态。
            alg_spring_set_target(&d.flyout_slide, 1.0f);
            request_dock_anim(host, d);
        }
    }
}

int32_t ALG_CALL flyout_proc(alg_widget self, int32_t event, const alg_widget_event_info* info, void*) {
    auto host = alg_widget_parent(self);
    Dock* d = dock_of(host);
    if (!d || !d->flyout) return 0;
    const auto box = d->flyout_visual_rect.w > 0.f && d->flyout_visual_rect.h > 0.f
        ? d->flyout_visual_rect : d->flyout_rect;

    if (event == ALG_WE_POINTER_MOVE || event == ALG_WE_POINTER_LEAVE) {
        float px = -1.f, py = -1.f;
        if (event != ALG_WE_POINTER_LEAVE) alg_window_pointer_pos(alg_widget_window(host), &px, &py);
        const bool pin_hot = event != ALG_WE_POINTER_LEAVE && contains(caption_button(box, true), px, py);
        const bool close_hot = event != ALG_WE_POINTER_LEAVE && contains(caption_button(box, false), px, py);
        const alg_widget cap_hot = (pin_hot || close_hot) ? d->flyout : 0;
        if (cap_hot != d->hot_caption || pin_hot != d->hot_pin) {
            d->hot_caption = cap_hot;
            d->hot_pin = pin_hot;
            sync_pin_hover(host, *d, cap_hot, pin_hot);
            alg_widget_invalidate(self);
        }
        const alg_rect pill_hit = flyout_pull_pill_rect(box, d->flyout_side, 1.0f);
        const alg_rect pill_zone{pill_hit.x - 4.f, pill_hit.y - 4.f, pill_hit.w + 8.f, pill_hit.h + 8.f};
        const bool pill_hot = event != ALG_WE_POINTER_LEAVE && contains(pill_zone, px, py);
        if (pill_hot != d->flyout_pill_hot) {
            d->flyout_pill_hot = pill_hot;
            alg_spring_set_target(&d->flyout_pill_hover, pill_hot ? 1.0f : 0.0f);
            request_dock_anim(host, *d);
        }
        return 0;
    }

    if (event == ALG_WE_PAINT) {
        alg_canvas* c = info->canvas;
        const float slide = dock_clamp(d->flyout_slide.value, 0.0f, 1.0f);
        const float pill_h = dock_clamp(d->flyout_pill_hover.value, 0.0f, 1.0f);
        const int side = d->flyout_side;
        const bool win_active = alg_window_is_active(alg_widget_window(host)) != 0;
        const alg_color sep_c = alg_widget_style_color(host, ALGUI_STYLE_DOCK_BORDER, {0, 0, 0, 0}, ALG_STYLE_ANY_STATE);
        const alg_color accent_c = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_ACCENT, {124, 110, 230, 255}, ALG_STYLE_ANY_STATE);
        const alg_color border_c = dock_border_color(host, win_active);
        const alg_color cap_bg = caption_background(host, false);
        alg_color surf_bg = alg_widget_style_color(host, "dock-card-bg", {0, 0, 0, 0}, ALG_STYLE_ANY_STATE);
        if (!surf_bg.a) surf_bg = algui_dock_window_background(alg_widget_window(host));
        const bool dark_theme = algui::extras::is_dark_surface(surf_bg);

        // 裁剪在顶部工具栏下方且边栏内侧的主工作区，保证投影与拉条不越界到边栏或顶部工具栏。
        const alg_rect clip_r = (d->flyout_work_rect.w > 0.f && d->flyout_work_rect.h > 0.f)
            ? d->flyout_work_rect : d->tree.rect;
        alg_canvas_push_clip_rect(c, &clip_r);

        const float rad = 6.0f;
        const bool rtl = (side == ALGUI_DOCK_RIGHT || side == ALGUI_DOCK_BOTTOM);
        const bool rtr = (side == ALGUI_DOCK_LEFT || side == ALGUI_DOCK_BOTTOM);
        const bool rbl = (side == ALGUI_DOCK_RIGHT || side == ALGUI_DOCK_TOP);
        const bool rbr = (side == ALGUI_DOCK_LEFT || side == ALGUI_DOCK_TOP);

        // 投影强度随主题亮度变化。
        if (slide > 0.04f) {
            const float sdx = (side == ALGUI_DOCK_LEFT) ? 8.0f : (side == ALGUI_DOCK_RIGHT) ? -8.0f : 0.0f;
            const float sdy = (side == ALGUI_DOCK_TOP) ? 8.0f : (side == ALGUI_DOCK_BOTTOM) ? -8.0f : 2.0f;
            const float far_a = dark_theme ? 175.0f : 72.0f;
            const float near_a = dark_theme ? 115.0f : 44.0f;
            alg_canvas_draw_round_rect_shadow(
                c, &box, rad, sdx, sdy, 16.0f, 1.0f,
                alg_color{0, 0, 0, static_cast<uint8_t>(far_a * slide + 0.5f)});
            alg_canvas_draw_round_rect_shadow(
                c, &box, rad, sdx * 0.35f, sdy * 0.35f, 5.0f, 0.0f,
                alg_color{0, 0, 0, static_cast<uint8_t>(near_a * slide + 0.5f)});
        }

        // 抽屉朝向工作区的一侧使用 6px 圆角。
        draw_corner_card(c, box, rad, rtl, rtr, rbl, rbr, surf_bg, {0, 0, 0, 0}, 0.f);

        // 绘制标题、固定和关闭按钮。
        auto caption = box;
        caption.h = std::min(kStrip, box.h);
        draw_corner_card(c, caption, rad, rtl, rtr, false, false, cap_bg, {0, 0, 0, 0}, 0.f);
        auto title_rc = caption;
        title_rc.w = std::max(0.f, title_rc.w - 2 * caption_button(box, false).w - 8.f);
        title_rc.x += 8.f;
        alg_canvas_push_clip_rect(c, &title_rc);
        alg_canvas_draw_text(c, host, alg_widget_get_text(d->flyout), &title_rc,
                             caption_ink(host, true), ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
        alg_canvas_pop_clip(c);
        paint_caption_buttons(host, c, box, false, d->flyout, cap_bg, /*fill_bg=*/false);

        const alg_color bar_c = win_active ? accent_c : sep_c;
        if (accent_c.a && bar_c.a && caption.h >= 4.f) {
            const alg_rect bar{box.x + (rtl ? rad : 0.f), box.y,
                               std::max(0.f, box.w - (rtl ? rad : 0.f) - (rtr ? rad : 0.f)), 2.f};
            alg_canvas_fill_rect(c, &bar, bar_c);
        }
        if (sep_c.a && caption.h >= 2.f) {
            const alg_rect sep{box.x + 1.f, box.y + caption.h - 1.f, std::max(0.f, box.w - 2.f), 1.f};
            alg_canvas_fill_rect(c, &sep, sep_c);
        }
        if (border_c.a && box.w > 1.f && box.h > 1.f) {
            draw_corner_card(c, box, rad, rtl, rtr, rbl, rbr, {0, 0, 0, 0}, border_c, 1.f);
        }

        // 拉条位于抽屉外侧，避免被内容遮挡。
        if (slide > 0.12f) {
            const alg_rect pill = flyout_pull_pill_rect(box, side, pill_h);
            const bool vertical_pill = (side == ALGUI_DOCK_LEFT || side == ALGUI_DOCK_RIGHT);
            const float pr = std::min(pill.w, pill.h) * 0.5f;
            const alg_color pill_a = accent_c.a ? accent_c : alg_color{99, 102, 241, 255};
            const alg_color pill_b = dock_blend(pill_a, {168, 85, 247, 255}, 0.48f + 0.24f * pill_h);
            alg_canvas_draw_round_rect_shadow(
                c, &pill, pr, 0.0f, 1.5f, 6.5f, 0.5f,
                dock_with_alpha(pill_a, (0.55f + 0.22f * pill_h) * slide));
            alg_canvas_fill_round_rect_gradient(
                c, &pill, pr,
                dock_with_alpha(pill_a, (0.92f + 0.08f * pill_h) * slide),
                dock_with_alpha(pill_b, (0.92f + 0.08f * pill_h) * slide),
                vertical_pill ? 0 : 1);
            const alg_rect pill_rim{pill.x + 0.5f, pill.y + 0.5f,
                                    std::max(0.f, pill.w - 1.f), std::max(0.f, pill.h - 1.f)};
            alg_canvas_stroke_round_rect(
                c, &pill_rim, std::max(0.f, pr - 0.5f),
                alg_color{255, 255, 255, static_cast<uint8_t>((72.0f + 40.0f * pill_h) * slide + 0.5f)},
                1.0f);
            // 绘制拉条中心线。
            const alg_color grip_hi{255, 255, 255, static_cast<uint8_t>((195.0f + 45.0f * pill_h) * slide + 0.5f)};
            const alg_rect grip_line = vertical_pill
                ? alg_rect{pill.x + pill.w * 0.5f - 0.75f, pill.y + pill.h * 0.27f, 1.5f, pill.h * 0.46f}
                : alg_rect{pill.x + pill.w * 0.27f, pill.y + pill.h * 0.5f - 0.75f, pill.w * 0.46f, 1.5f};
            alg_canvas_fill_round_rect(c, &grip_line, 0.75f, grip_hi);
        }

        alg_canvas_pop_clip(c);
        return 1;
    }
    if (event == ALG_WE_POINTER_DOWN) {
        const alg_rect surf = alg_widget_get_bounds(self);
        const float wx = surf.x + info->x;
        const float wy = surf.y + info->y;
        for (bool pin : {true, false}) {
            if (contains(caption_button(box, pin), wx, wy)) {
                d->pressed_caption = d->flyout;
                d->pressed_pin = pin;
                return 1;
            }
        }
        const alg_rect pill_hit = flyout_pull_pill_rect(box, d->flyout_side, 1.0f);
        if (!contains(box, wx, wy) && !contains(pill_hit, wx, wy)) {
            collapse_flyout(host, *d);
            return 0;
        }
    }
    if (event == ALG_WE_POINTER_UP && d->pressed_caption == d->flyout) {
        const alg_rect surf = alg_widget_get_bounds(self);
        const float wx = surf.x + info->x;
        const float wy = surf.y + info->y;
        d->pressed_caption = 0;
        if (contains(caption_button(box, d->pressed_pin), wx, wy))
            return handle_auto_visibility(host, *d, d->flyout, d->pressed_pin, /*pin_group=*/d->pressed_pin);
        return 1;
    }
    return 0;
}

} // namespace algui::dock_detail
