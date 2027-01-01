// 停靠面板的树结构操作、工具栏换行几何与布局计算。
#include "dock_internal.h"
#include "../shared/container_content.h"
#include "../shared/utf8.h"

namespace algui::dock_detail {

void request_dock_anim(alg_widget host, Dock& d) {
    if (!host) return;
    d.anim_ticking = true;
    alg_widget_request_frame(host, 8.0f);
}

PinAnim* find_pin_anim(Dock& d, alg_widget body) {
    for (auto& pa : d.pin_anims) {
        if (pa.body == body) return &pa;
    }
    return nullptr;
}

PinAnim& ensure_pin_anim(Dock& d, alg_widget body, bool pinned_now) {
    if (auto* found = find_pin_anim(d, body)) return *found;
    PinAnim pa{};
    pa.body = body;
    pa.pinned_target = pinned_now;
    alg_spring_init(&pa.drop, pinned_now ? 1.0f : 0.0f, 0.28f, 0.58f);
    alg_spring_init(&pa.hover, 0.0f, 0.16f, 0.82f);
    d.pin_anims.push_back(pa);
    return d.pin_anims.back();
}

void trigger_pin_anim(alg_widget host, Dock& d, alg_widget body, bool to_pinned) {
    if (!body) return;
    PinAnim& pa = ensure_pin_anim(d, body, !to_pinned);
    pa.pinned_target = to_pinned;
    if (to_pinned) {
        // 固定时旋转图钉，并在触底时绘制涟漪。
        alg_spring_init(&pa.drop, 0.0f, 0.28f, 0.56f);
        alg_spring_set_target(&pa.drop, 1.0f);
        alg_spring_impulse(&pa.drop, 2.2f);
        pa.ripple = 0.01f;
        pa.ripple_active = true;
    } else {
        // 取消固定后旋转到横向。
        alg_spring_init(&pa.drop, 1.0f, 0.26f, 0.68f);
        alg_spring_set_target(&pa.drop, 0.0f);
        pa.ripple = 0.0f;
        pa.ripple_active = false;
    }
    request_dock_anim(host, d);
}

void sync_pin_hover(alg_widget host, Dock& d, alg_widget hot_body, bool is_pin) {
    bool changed = false;
    if (is_pin && hot_body) {
        const bool pinned_now = (hot_body != d.flyout);
        PinAnim& pa = ensure_pin_anim(d, hot_body, pinned_now);
        if (pa.hover.target != 1.0f) {
            alg_spring_set_target(&pa.hover, 1.0f);
            changed = true;
        }
    }
    for (auto& pa : d.pin_anims) {
        const float want = (is_pin && pa.body == hot_body) ? 1.0f : 0.0f;
        if (pa.hover.target != want) {
            alg_spring_set_target(&pa.hover, want);
            changed = true;
        }
    }
    if (changed) request_dock_anim(host, d);
}

void trigger_liquid_settle(alg_widget host, Dock& d, alg_widget body) {
    if (!body) return;
    d.liquid.settle_body = body;
    d.liquid.settle_is_toolbar = (toolbar_height(body) > 0.f);
    d.liquid.settle_t = 1.0f;
    request_dock_anim(host, d);
}

alg_rect flyout_pull_pill_rect(const alg_rect& vis, int side, float hover_t) {
    const float h = dock_clamp(hover_t, 0.0f, 1.0f);
    const float thick = dock_lerp(7.0f, 9.0f, h);
    const float len = dock_lerp(42.0f, 52.0f, h);
    if (side == ALGUI_DOCK_LEFT) {
        return {vis.x + vis.w - 1.0f, vis.y + (vis.h - len) * 0.5f, thick, len};
    }
    if (side == ALGUI_DOCK_RIGHT) {
        return {vis.x - thick + 1.0f, vis.y + (vis.h - len) * 0.5f, thick, len};
    }
    if (side == ALGUI_DOCK_TOP) {
        return {vis.x + (vis.w - len) * 0.5f, vis.y + vis.h - 1.0f, len, thick};
    }
    return {vis.x + (vis.w - len) * 0.5f, vis.y - thick + 1.0f, len, thick};
}

Node* group(Node& n, alg_widget body, Node** parent) {
    for (const auto& tab : n.tabs)
        if (tab.body == body) return &n;
    for (auto& child : n.children) {
        if (Node* found = group(child, body, parent)) {
            if (parent && found == &child) *parent = &n;
            return found;
        }
    }
    return nullptr;
}

Node* at(Node& n, float x, float y) {
    if (!contains(n.rect, x, y)) return nullptr;
    for (auto& child : n.children)
        if (Node* found = at(child, x, y)) return found;
    return &n; // 叶子或两个分支之间的分隔条
}

float toolbar_height(alg_widget body) {
    return body ? std::max(0.f, alg_widget_style_number(body, ALGUI_STYLE_DOCK_TOOLBAR_HEIGHT, 0, ALG_STYLE_ANY_STATE)) : 0.f;
}

bool compact_toolbar_float(alg_widget host) {
    if (!host) return false;
    return dock_card_radius(host) > 0.f ||
           alg_widget_style_number(host, "dock-toolbar-compact-float", 0.f, ALG_STYLE_ANY_STATE) != 0.f;
}

bool toolbar_wrap_enabled(alg_widget host) {
    return host != 0 &&
           alg_widget_style_number(host, "dock-toolbar-wrap", 0.f, ALG_STYLE_ANY_STATE) != 0.f;
}

float toolbar_h_gap(float card_radius) {
    return card_radius > 0.f ? 4.f : 1.f;
}

float strip_height(const Node& n) {
    if (n.horizontal && n.children.size() == 2) {
        const float left = strip_height(n.children.front()), right = strip_height(n.children.back());
        return left > 0 && right > 0 ? std::max(left, right) : 0.f;
    }
    return n.tabs.size() == 1 ? toolbar_height(n.selected) : 0.f;
}

float toolbar_width(const Node& n, float h_gap) {
    if (!n.children.empty())
        return toolbar_width(n.children.front(), h_gap) + h_gap + toolbar_width(n.children.back(), h_gap);
    return std::max(kGrip, alg_widget_style_number(n.selected, ALGUI_STYLE_DOCK_TOOLBAR_WIDTH,
        0, ALG_STYLE_ANY_STATE)) + std::max(0.f, alg_widget_style_number(n.selected,
        "dock-toolbar-inset", 0, ALG_STYLE_ANY_STATE));
}

bool grip_only(const Node& n) {
    return n.children.empty() && strip_height(n) > 0 && n.rect.h <= strip_height(n);
}

bool no_header(const Node& n, bool satellite) {
    return !satellite && n.children.empty() && n.tabs.size() == 1 && n.selected &&
           !grip_only(n) &&
           alg_widget_style_number(n.selected, ALGUI_STYLE_DOCK_PANE_NO_HEADER, 0, ALG_STYLE_ANY_STATE) != 0;
}

float caption_height(const Node& n, bool satellite, bool compact_float) {
    if (no_header(n, satellite)) return 0.f;
    if (satellite && strip_height(n) > 0) return compact_float ? 0.f : kToolbarCaption;
    return kStrip;
}

bool fixed_divider(const Node& n) {
    if (n.children.empty()) return false;
    if (n.horizontal) return strip_height(n) > 0;
    return strip_height(n.children.front()) > 0 || strip_height(n.children.back()) > 0;
}

bool has_tools(const Node& n) {
    return n.selected && !grip_only(n) && !no_header(n, false) &&
           alg_widget_style_number(n.selected, ALGUI_STYLE_DOCK_PANE_TOOLS, 1, ALG_STYLE_ANY_STATE) != 0;
}

alg_rect caption_button(alg_rect r, bool pin) {
    const float width = std::min(kCaptionButton, r.w / 3);
    return {r.x + r.w - (pin ? 2 : 1) * width, r.y, width, std::min(kStrip, r.h)};
}

alg_rect toolbar_grip(const Node& n, bool satellite, bool compact_float) {
    if (satellite && compact_float && strip_height(n) > 0) {
        const float y = std::min(n.rect.h, kCompactFloatPadY);
        const float h = std::max(0.f, std::min(strip_height(n), n.rect.h - 2.f * kCompactFloatPadY));
        return {n.rect.x + kCompactFloatPadX, n.rect.y + y,
                std::min(kCompactFloatGripW, std::max(0.f, n.rect.w - 2.f * kCompactFloatPadX)), h};
    }
    const float margin = satellite ? 1.f : std::max(0.f, alg_widget_style_number(
        n.selected, "dock-toolbar-inset", 0, ALG_STYLE_ANY_STATE));
    const float x = std::min(n.rect.w, margin);
    const float y = satellite ? std::min(n.rect.h, kToolbarCaption) : 0.f;
    return {n.rect.x + x, n.rect.y + y, std::min(kGrip, n.rect.w - x),
            std::min(strip_height(n), n.rect.h - y)};
}

alg_rect toolbar_panel(const Node& n, bool satellite) {
    auto panel = toolbar_grip(n, satellite);
    const float available = std::max(0.f, n.rect.x + n.rect.w - panel.x);
    panel.w = std::clamp(alg_widget_style_number(n.selected, ALGUI_STYLE_DOCK_TOOLBAR_WIDTH,
        available, ALG_STYLE_ANY_STATE), 0.f, available);
    return panel;
}

alg_rect floating_close_rect(alg_widget host, const Dock& d) {
    const alg_rect r = d.tree.rect;
    if (compact_toolbar_float(host) && strip_height(d.tree) > 0) {
        const float w = std::min(kCompactFloatCloseW, std::max(0.f, r.w - 2.f * kCompactFloatPadX));
        const float h = std::max(0.f, r.h - 2.f * kCompactFloatPadY);
        return {r.x + r.w - kCompactFloatPadX - w, r.y + kCompactFloatPadY, w, h};
    }
    const float width = std::min(strip_height(d.tree) > 0 ? 17.f : 28.f, r.w);
    return {r.x + r.w - width, r.y, width, std::min(caption_height(d.tree, true), r.h)};
}

float toolbar_shift_dx(const Dock* d, alg_widget body) {
    if (!d || !body) return 0.f;
    for (const auto& s : d->toolbar_shifts) {
        if (s.body == body) return s.dx.value;
    }
    return 0.f;
}

void clear_toolbar_shifts(Dock& d) {
    d.toolbar_shifts.clear();
}

void collect_toolbar_leaves(const Node& n, std::vector<const Node*>& out) {
    if (n.children.empty()) {
        if (strip_height(n) > 0 && n.selected) out.push_back(&n);
        return;
    }
    collect_toolbar_leaves(n.children.front(), out);
    collect_toolbar_leaves(n.children.back(), out);
}

void collect_toolbar_leaves_mut(Node& n, std::vector<Node*>& out) {
    if (n.children.empty()) {
        if (strip_height(n) > 0 && n.selected) out.push_back(&n);
        return;
    }
    collect_toolbar_leaves_mut(n.children.front(), out);
    collect_toolbar_leaves_mut(n.children.back(), out);
}

float toolbar_row_gap(const Node& row) {
    const Node* first = &row;
    while (!first->children.empty()) first = &first->children.front();
    return std::max(1.f, alg_widget_style_number(first->selected, "dock-toolbar-row-gap",
                                                 1.f, ALG_STYLE_ANY_STATE));
}

float wrapped_toolbar_row_height(const Node& row, float avail_w, float h_gap, bool wrap) {
    const float base_h = strip_height(row);
    if (!wrap || !row.horizontal || row.children.empty() || base_h <= 0.f || avail_w <= 0.f) {
        return base_h;
    }
    if (toolbar_width(row, h_gap) <= avail_w) return base_h;
    std::vector<const Node*> leaves;
    collect_toolbar_leaves(row, leaves);
    if (leaves.size() <= 1) return base_h;
    const float r_gap = toolbar_row_gap(row);
    float total_h = 0.f;
    float cur_x = 0.f;
    float cur_h = 0.f;
    int visual_rows = 0;
    for (const Node* lf : leaves) {
        const float w = toolbar_width(*lf, h_gap);
        const float h = strip_height(*lf);
        if (cur_h > 0.f && cur_x + h_gap + w > avail_w) {
            total_h += (visual_rows > 0 ? r_gap : 0.f) + cur_h;
            ++visual_rows;
            cur_x = w;
            cur_h = h;
        } else {
            cur_x = (cur_h > 0.f) ? (cur_x + h_gap + w) : w;
            cur_h = std::max(cur_h, h);
        }
    }
    if (cur_h > 0.f) total_h += (visual_rows > 0 ? r_gap : 0.f) + cur_h;
    return total_h > 0.f ? total_h : base_h;
}

alg_rect update_wrapped_subtree_bounds(Node& n) {
    if (n.children.empty()) return n.rect;
    const alg_rect a = update_wrapped_subtree_bounds(n.children.front());
    const alg_rect b = update_wrapped_subtree_bounds(n.children.back());
    const float x0 = std::min(a.x, b.x);
    const float y0 = std::min(a.y, b.y);
    const float x1 = std::max(a.x + a.w, b.x + b.w);
    const float y1 = std::max(a.y + a.h, b.y + b.h);
    n.rect = {x0, y0, std::max(0.f, x1 - x0), std::max(0.f, y1 - y0)};
    n.divider = {0.f, 0.f, 0.f, 0.f};
    return n.rect;
}

alg_widget first_other_toolbar_in_row(const Node& row, alg_widget exclude) {
    if (row.children.empty()) return (row.selected && row.selected != exclude) ? row.selected : 0;
    if (alg_widget a = first_other_toolbar_in_row(row.children.front(), exclude)) return a;
    return first_other_toolbar_in_row(row.children.back(), exclude);
}

bool toolbar_band_y_range(const Node& tree, float& out_top, float& out_bottom) {
    bool found = false;
    const Node* cur = &tree;
    while (cur->children.size() == 2 && !cur->horizontal && strip_height(cur->children.front()) > 0.f) {
        const alg_rect& r = cur->children.front().rect;
        if (!found) { out_top = r.y; out_bottom = r.y + r.h; found = true; }
        else { out_top = std::min(out_top, r.y); out_bottom = std::max(out_bottom, r.y + r.h); }
        cur = &cur->children.back();
    }
    if (!found && strip_height(*cur) > 0.f) {
        out_top = cur->rect.y;
        out_bottom = cur->rect.y + cur->rect.h;
        found = true;
    }
    return found;
}

bool dock_tabs_bottom(alg_widget host) {
    return host && alg_widget_style_number(host, ALGUI_STYLE_DOCK_TABS_BOTTOM, 0, ALG_STYLE_ANY_STATE) != 0;
}

float dock_card_radius(alg_widget host) {
    return host ? std::max(0.f, alg_widget_style_number(host, "dock-card-radius", 0.f, ALG_STYLE_ANY_STATE)) : 0.f;
}

bool use_bottom_tabs(alg_widget host, const Node& n, bool satellite) {
    return dock_tabs_bottom(host) && n.children.empty() && n.tabs.size() > 1 &&
           !grip_only(n) && !no_header(n, satellite);
}

alg_rect caption_rect(const Node& n, bool satellite) {
    const float width = satellite
        ? std::max(0.f, n.rect.w - (strip_height(n) > 0 ? 17.f : 28.f))
        : n.rect.w - (has_tools(n) ? 2 * caption_button(n.rect, false).w : 0);
    return {n.rect.x, n.rect.y, std::max(0.f, width), std::min(caption_height(n, satellite), n.rect.h)};
}

alg_rect bottom_strip_rect(alg_widget host, const Node& n, bool satellite) {
    const float ins = (satellite && dock_has_frame_border(host)) ? 1.f : 0.f;
    const float cap_h = std::min(caption_height(n, satellite), n.rect.h);
    const float h = std::min(kBottomTabs, std::max(0.f, n.rect.h - cap_h - ins));
    return {n.rect.x + ins, n.rect.y + n.rect.h - ins - h,
            std::max(0.f, n.rect.w - 2.f * ins), h};
}

std::vector<alg_rect> bottom_tab_rects(alg_widget host, const Node& n, bool satellite) {
    std::vector<alg_rect> out;
    out.reserve(n.tabs.size());
    const alg_rect strip = bottom_strip_rect(host, n, satellite);
    if (n.tabs.empty() || strip.w <= 0.f || strip.h <= 0.f) {
        out.resize(n.tabs.size(), {strip.x, strip.y, 0.f, strip.h});
        return out;
    }
    alg_window win = alg_widget_window(host);
    std::vector<float> widths;
    widths.reserve(n.tabs.size());
    float total = 0.f;
    for (const auto& tab : n.tabs) {
        const char* raw = alg_widget_get_text(tab.body);
        float w = 52.f;
        if (win && raw && raw[0] != '\0') {
            w = std::max(36.f, std::ceil(alg_window_measure_text(win, host, raw, 0.f).w) + 18.f);
        }
        widths.push_back(w);
        total += w;
    }
    const bool scaled = total > strip.w && total > 0.f;
    const float scale = scaled ? (strip.w / total) : 1.f;
    float x = strip.x;
    for (size_t i = 0; i < n.tabs.size(); ++i) {
        float w = (scaled && i + 1 == n.tabs.size())
            ? std::max(0.f, strip.x + strip.w - x)
            : std::floor(widths[i] * scale);
        out.push_back({x, strip.y, w, strip.h});
        x += w;
    }
    return out;
}

alg_rect tab_rect(alg_widget host, const Node& n, size_t i, bool satellite) {
    if (no_header(n, satellite))
        return {n.rect.x, n.rect.y, 0.f, 0.f};
    if (!satellite && grip_only(n))
        return toolbar_grip(n, false);
    const bool compact_fl = satellite && compact_toolbar_float(host) && strip_height(n) > 0;
    if (compact_fl)
        return toolbar_grip(n, true, true);
    if (use_bottom_tabs(host, n, satellite)) {
        const auto rects = bottom_tab_rects(host, n, satellite);
        return i < rects.size() ? rects[i] : alg_rect{n.rect.x, n.rect.y, 0.f, 0.f};
    }
    const float width = satellite ? std::max(0.f, n.rect.w - (strip_height(n) > 0 ? 17.f : 28.f)) :
        n.rect.w - (has_tools(n) ? 2 * caption_button(n.rect, false).w : 0);
    const float start = std::floor(width * i / n.tabs.size());
    const float end = std::floor(width * (i + 1) / n.tabs.size());
    return {n.rect.x + start, n.rect.y, end - start, std::min(caption_height(n, satellite, compact_fl), n.rect.h)};
}

void size_content(alg_widget slot, alg_rect body) {
    const auto old = alg_widget_get_bounds(slot);
    const bool changed = std::fabs(body.x - old.x) > 0.01f || std::fabs(body.y - old.y) > 0.01f ||
                         std::fabs(body.w - old.w) > 0.01f || std::fabs(body.h - old.h) > 0.01f;
    algui_translate_children(slot, body.x - old.x, body.y - old.y);
    alg_widget_set_bounds(slot, &body);
    if (alg_widget child = alg_widget_child_at(slot, 0)) {
        const auto original = alg_widget_get_bounds(child);
        algui_translate_children(child, body.x - original.x, body.y - original.y);
        alg_widget_set_bounds(child, &body);
    }
    if (changed) alg_widget_notify_resize(slot);
}

float top_toolbar_band_height(const Node& tree, float avail_w, float avail_h, bool satellite,
                              float card_radius, bool wrap_toolbars) {
    if (satellite || avail_h <= 0.f) return 0.f;
    float y = 0.f;
    float rem = avail_h;
    bool after_toolbar = false;
    const float h_gap = toolbar_h_gap(card_radius);
    const Node* cur = &tree;
    while (!cur->children.empty() && !cur->horizontal && strip_height(cur->children.front()) > 0.f) {
        float divider_width = 1.f;
        if (after_toolbar) {
            divider_width = toolbar_row_gap(cur->children.front());
        }
        const float handle = std::min(divider_width, rem);
        const float space = std::max(0.f, rem - handle);
        const float top = wrapped_toolbar_row_height(cur->children.front(), avail_w, h_gap, wrap_toolbars);
        const float first = std::min(top, space);
        y += first + handle;
        rem = std::max(0.f, space - first);
        after_toolbar = true;
        cur = &cur->children.back();
    }
    if (!after_toolbar) return 0.f;
    if (card_radius > 0.f && strip_height(*cur) == 0.f) {
        y += std::min(3.f, rem);
    }
    return y;
}

void layout(Node& n, alg_rect rect, bool apply, bool satellite, bool after_toolbar,
            float frame_inset, bool bottom_tabs, float card_radius,
            const alg_rect* work_override, bool compact_float,
            const Dock* shift_dock, bool wrap_toolbars) {
    const bool toolbar_above = !n.children.empty() && !n.horizontal && strip_height(n.children.front()) > 0;
    const bool entering_work = !satellite && after_toolbar && !toolbar_above && strip_height(n) == 0.f;
    if (entering_work && work_override != nullptr) {
        rect = *work_override;
        work_override = nullptr;
    } else if (entering_work && card_radius > 0.f) {
        const float gap = std::min(3.f, rect.h);
        rect.y += gap;
        rect.h = std::max(0.f, rect.h - gap);
    }
    n.rect = rect;
    if (n.children.empty()) {
        if (!apply) return;
        const bool compact = satellite ? strip_height(n) > 0 : grip_only(n);
        const bool slim_float = satellite && compact && compact_float;
        const bool card_pane = !satellite && !compact && !no_header(n, satellite) && card_radius > 0.f;
        const auto handle = compact ? toolbar_grip(n, satellite, slim_float) : alg_rect{};
        const float grip = compact ? handle.w : 0;
        const float left = compact ? handle.x + grip - rect.x : 0;
        const float right_res = slim_float ? (kCompactFloatPadX + kCompactFloatCloseW) : 0.f;
        const float top_pad = slim_float ? kCompactFloatPadY : 0.f;
        const float strip = compact && (!satellite || slim_float)
            ? top_pad : std::min(caption_height(n, satellite, slim_float), rect.h);
        const float ins = card_pane ? 1.f : ((satellite && !compact) ? frame_inset : 0.f);
        const bool has_bot = (!compact && bottom_tabs && n.tabs.size() > 1 && !no_header(n, satellite));
        const float bot = has_bot
            ? std::min(kBottomTabs, std::max(0.f, rect.h - strip - (satellite ? ins : 0.f))) : 0.f;
        const float ins_bot = slim_float ? kCompactFloatPadY
            : (card_pane ? std::min(std::max(1.f, std::ceil(card_radius) - 1.f), std::max(0.f, rect.h - strip - bot))
                         : ins);
        alg_rect body{rect.x + left + ins, rect.y + strip,
                      std::max(0.f, rect.w - left - right_res - 2.f * ins),
                      std::max(0.f, rect.h - strip - bot - ins_bot)};
        const float shift_x = (!satellite && compact && shift_dock) ? toolbar_shift_dx(shift_dock, n.selected) : 0.f;

        for (const auto& tab : n.tabs) {
            alg_widget_set_visible(tab.body, tab.body == n.selected);
            auto area = body;
            if (const float height = toolbar_height(tab.body); height > 0) {
                area.h = std::min(area.h, height);
                const float width = alg_widget_style_number(tab.body, ALGUI_STYLE_DOCK_TOOLBAR_WIDTH, 0, ALG_STYLE_ANY_STATE);
                if (width > 0) area.w = std::min(area.w, std::max(0.f, width - grip));
                area.x += shift_x;
            }
            size_content(tab.body, area);
        }
        return;
    }
    const float length = n.horizontal ? rect.w : rect.h;
    const float h_gap = toolbar_h_gap(card_radius);
    if (!satellite && wrap_toolbars && fixed_divider(n) && n.horizontal &&
        toolbar_width(n, h_gap) > rect.w) {
        std::vector<Node*> leaves;
        collect_toolbar_leaves_mut(n, leaves);
        if (leaves.size() > 1) {
            const float r_gap = toolbar_row_gap(n);
            std::vector<std::vector<Node*>> vrows;
            float cur_x = 0.f;
            for (Node* lf : leaves) {
                const float w = toolbar_width(*lf, h_gap);
                if (!vrows.empty() && cur_x + h_gap + w > rect.w) {
                    vrows.push_back({lf});
                    cur_x = w;
                } else if (vrows.empty()) {
                    vrows.push_back({lf});
                    cur_x = w;
                } else {
                    vrows.back().push_back(lf);
                    cur_x += h_gap + w;
                }
            }
            float y = 0.f;
            for (size_t ri = 0; ri < vrows.size(); ++ri) {
                if (ri > 0) y += r_gap;
                float row_h = 0.f;
                for (Node* lf : vrows[ri]) row_h = std::max(row_h, strip_height(*lf));
                row_h = std::min(row_h, std::max(0.f, rect.h - y));
                float x = 0.f;
                for (size_t ci = 0; ci < vrows[ri].size(); ++ci) {
                    if (ci > 0) x += h_gap;
                    Node* lf = vrows[ri][ci];
                    const float rem_w = std::max(0.f, rect.w - x);
                    const float want_w = toolbar_width(*lf, h_gap);
                    const float lf_w = (ci + 1 == vrows[ri].size()) ? rem_w : std::min(want_w, rem_w);
                    const alg_rect lf_r{rect.x + x, rect.y + y, lf_w, std::min(row_h, strip_height(*lf))};
                    layout(*lf, lf_r, apply, false, false, frame_inset, bottom_tabs, card_radius,
                           nullptr, false, shift_dock, false);
                    x += lf_w;
                }
                y += row_h;
            }
            update_wrapped_subtree_bounds(n);
            n.rect = rect;
            n.divider = rect;
            return;
        }
    }
    float divider_width = fixed_divider(n) ? (n.horizontal ? h_gap : 1.f) : kDivider;
    if (after_toolbar && toolbar_above) {
        divider_width = toolbar_row_gap(n.children.front());
    }
    const float handle = std::min(divider_width, length);
    const float space = length - handle;
    const float minimum = std::min(kMinPane, space * 0.5f);
    float first = std::clamp(std::round(space * n.fraction), minimum, space - minimum);
    if (fixed_divider(n)) {
        if (n.horizontal) {
            const float left = toolbar_width(n.children.front(), h_gap), right = toolbar_width(n.children.back(), h_gap);
            first = std::min(left, std::floor(space * left / (left + right)));
            if (space >= left + right) first = left;
        } else {
            const float top = wrapped_toolbar_row_height(n.children.front(), rect.w, h_gap, !satellite && wrap_toolbars);
            const float bot = wrapped_toolbar_row_height(n.children.back(), rect.w, h_gap, !satellite && wrap_toolbars);
            first = top > 0 ? std::min(top, space) : std::max(0.f, space - bot);
        }
    }
    auto before = rect, after = rect;
    n.divider = rect;
    if (n.horizontal) {
        before.w = first;
        after.x += first + handle;
        after.w = space - first;
        n.divider.x += first;
        n.divider.w = handle;
        if (fixed_divider(n)) {
            before.h = std::min(before.h, strip_height(n.children.front()));
            after.h = std::min(after.h, strip_height(n.children.back()));
        }
    } else {
        before.h = first;
        after.y += first + handle;
        after.h = space - first;
        if (strip_height(n.children.front()) > 0) before.y += handle;
        else n.divider.y += first;
        n.divider.h = handle;
    }
    layout(n.children[0], before, apply, false, false, frame_inset, bottom_tabs, card_radius, nullptr, false, shift_dock, wrap_toolbars);
    layout(n.children[1], after, apply, false, toolbar_above, frame_inset, bottom_tabs, card_radius,
           toolbar_above ? work_override : nullptr, false, shift_dock, wrap_toolbars);
}

void arrange(alg_widget host, Dock& d) {
    alg_rect r = alg_widget_get_bounds(host);
    if (alg_widget_style_number(host, ALGUI_STYLE_FILL_PARENT, 0, ALG_STYLE_ANY_STATE)) {
        r = alg_widget_get_bounds(alg_widget_parent(host));
        const float pad = std::max(0.0f, alg_widget_style_number(host, ALGUI_STYLE_FILL_MARGIN, 0, ALG_STYLE_ANY_STATE));
        const float top = std::max(0.0f, alg_widget_style_number(host, "dock-top-margin", pad, ALG_STYLE_ANY_STATE));
        r = {r.x + pad, r.y + top, std::max(0.0f, r.w - 2 * pad), std::max(0.0f, r.h - top - pad)};
        alg_widget_set_bounds(host, &r);
    }
    r.w = std::max(0.0f, r.w);
    r.h = std::max(0.0f, r.h);
    const float card_r = d.home ? 0.f : dock_card_radius(host);
    const float opad = d.home ? 0.f : std::max(0.f, alg_widget_style_number(host, "dock-outer-pad", 0.f, ALG_STYLE_ANY_STATE));
    const bool wrap_tb = !d.home && toolbar_wrap_enabled(host);
    const float top_tb_h = (!d.home && !d.edge_tabs.empty())
        ? top_toolbar_band_height(d.tree, std::max(0.f, r.w - 2.f * opad), std::max(0.f, r.h - opad),
                                  false, card_r, wrap_tb)
        : 0.f;

    // 顶部存在停靠工具条时，自动隐藏边栏与抽屉仅占用工具条下方工作区，不覆盖也不挤移顶部工具条。
    alg_rect work_r = top_tb_h > 0.f
        ? alg_rect{r.x, r.y + top_tb_h, r.w, std::max(0.f, r.h - top_tb_h)}
        : r;
    for (int side = ALGUI_DOCK_LEFT; side <= ALGUI_DOCK_BOTTOM; ++side) {
        const bool vertical = side == ALGUI_DOCK_LEFT || side == ALGUI_DOCK_RIGHT;
        std::vector<EdgeTab*> side_tabs;
        for (auto& t : d.edge_tabs) {
            if (t.side == side) side_tabs.push_back(&t);
        }
        if (side_tabs.empty()) continue;
        const float thick = std::min(kStrip, vertical ? work_r.w : work_r.h);
        const float avail = vertical ? work_r.h : work_r.w;
        alg_window win = alg_widget_window(host);
        std::vector<float> lengths;
        lengths.reserve(side_tabs.size());
        float total = 0.f;
        for (const EdgeTab* t : side_tabs) {
            const char* raw = alg_widget_get_text(t->body);
            std::string_view title = raw ? raw : "";
            float natural = 84.f;
            if (vertical) {
                size_t clusters = 0;
                for (size_t pos = 0; pos < title.size(); pos = cluster_next(title, pos)) ++clusters;
                natural = std::max(56.f, 10.f + static_cast<float>(clusters) * 18.f);
            } else if (win != 0 && !title.empty()) {
                natural = std::max(56.f, std::ceil(alg_window_measure_text(win, host, raw, 0.f).w) + 18.f);
            }
            lengths.push_back(natural);
            total += natural;
        }
        const float scale = (total > avail && total > 0.f) ? (avail / total) : 1.f;
        float offset = 0;
        for (size_t i = 0; i < side_tabs.size(); ++i) {
            const float length = std::floor(lengths[i] * scale);
            side_tabs[i]->badge = vertical
                ? alg_rect{side == ALGUI_DOCK_LEFT ? work_r.x : work_r.x + work_r.w - thick, work_r.y + offset, thick, length}
                : alg_rect{work_r.x + offset, side == ALGUI_DOCK_TOP ? work_r.y : work_r.y + work_r.h - thick, length, thick};
            offset += length;
        }
        if (vertical) work_r.w -= thick; else work_r.h -= thick;
        if (side == ALGUI_DOCK_LEFT) work_r.x += thick;
        if (side == ALGUI_DOCK_TOP) work_r.y += thick;
    }
    if (opad > 0.f) {
        work_r.x += opad;
        work_r.w = std::max(0.f, work_r.w - 2.f * opad);
        work_r.h = std::max(0.f, work_r.h - opad);
    }
    const alg_rect tree_r = top_tb_h > 0.f
        ? alg_rect{r.x + opad, r.y, std::max(0.f, r.w - 2.f * opad), std::max(0.f, r.h - opad)}
        : work_r;
    const float frame_ins = dock_has_frame_border(host) ? 1.f : 0.f;
    const bool compact_fl = d.home != 0 && compact_toolbar_float(host);
    layout(d.tree, tree_r, true, d.home != 0, false, frame_ins, dock_tabs_bottom(host),
           card_r, top_tb_h > 0.f ? &work_r : nullptr, compact_fl, d.home ? nullptr : &d, wrap_tb);
    d.flyout_work_rect = work_r;
    if (d.flyout) {
        for (const auto& tab : d.edge_tabs) {
            if (tab.body != d.flyout) continue;
            auto box = work_r;
            if (tab.side == ALGUI_DOCK_LEFT || tab.side == ALGUI_DOCK_RIGHT) {
                box.w = std::min(work_r.w, tab.extent);
                if (tab.side == ALGUI_DOCK_RIGHT) box.x += work_r.w - box.w;
            } else {
                box.h = std::min(work_r.h, tab.extent);
                if (tab.side == ALGUI_DOCK_BOTTOM) box.y += work_r.h - box.h;
            }
            d.flyout_side = tab.side;
            d.flyout_rect = box;
            // flyout_rect 始终保留完整布局，滑动动画只影响绘制范围。
            const float slide = dock_clamp(d.flyout_slide.value, 0.0f, 1.0f);
            alg_rect vis = box;
            if (tab.side == ALGUI_DOCK_LEFT) {
                vis.w = std::max(1.0f, box.w * slide);
            } else if (tab.side == ALGUI_DOCK_RIGHT) {
                vis.w = std::max(1.0f, box.w * slide);
                vis.x = box.x + box.w - vis.w;
            } else if (tab.side == ALGUI_DOCK_TOP) {
                vis.h = std::max(1.0f, box.h * slide);
            } else {
                vis.h = std::max(1.0f, box.h * slide);
                vis.y = box.y + box.h - vis.h;
            }
            d.flyout_visual_rect = vis;
            // 向工作区扩展 28px，覆盖投影和拉条的绘制范围。
            constexpr float kFlyoutShadowPad = 28.0f;
            alg_rect surf = vis;
            if (tab.side == ALGUI_DOCK_LEFT) {
                surf.w = std::min(work_r.x + work_r.w - surf.x, surf.w + kFlyoutShadowPad);
            } else if (tab.side == ALGUI_DOCK_RIGHT) {
                const float nx = std::max(work_r.x, surf.x - kFlyoutShadowPad);
                surf.w += (surf.x - nx);
                surf.x = nx;
            } else if (tab.side == ALGUI_DOCK_TOP) {
                surf.h = std::min(work_r.y + work_r.h - surf.y, surf.h + kFlyoutShadowPad);
            } else {
                const float ny = std::max(work_r.y, surf.y - kFlyoutShadowPad);
                surf.h += (surf.y - ny);
                surf.y = ny;
            }
            alg_widget_set_bounds(d.flyout_surface, &surf);
            const float strip = std::min(kStrip, vis.h);
            const float ins_l = (tab.side == ALGUI_DOCK_RIGHT)  ? std::max(frame_ins, 2.f) : frame_ins;
            const float ins_r = (tab.side == ALGUI_DOCK_LEFT)   ? std::max(frame_ins, 2.f) : frame_ins;
            const float ins_t = (tab.side == ALGUI_DOCK_BOTTOM) ? std::max(frame_ins, 2.f) : 0.f;
            const float ins_b = (tab.side == ALGUI_DOCK_TOP)    ? std::max(frame_ins, 2.f) : frame_ins;
            size_content(d.flyout, {vis.x + ins_l, vis.y + strip + ins_t,
                                    std::max(0.f, vis.w - ins_l - ins_r),
                                    std::max(0.f, vis.h - strip - ins_t - ins_b)});
            break;
        }
    }
    if (d.drag.overlay) alg_widget_set_bounds(d.drag.overlay, &tree_r);

    if (d.arrange_cb) d.arrange_cb(d.arrange_user);
}

void insert(Node& n, Tab tab, int side) {
    if (side == ALGUI_DOCK_CENTER || (n.tabs.empty() && n.children.empty())) {
        n.tabs.push_back(tab);
        n.selected = tab.body;
        return;
    }
    Node old = std::move(n), added;
    added.tabs.push_back(tab);
    added.selected = tab.body;
    n = {};
    n.horizontal = side == ALGUI_DOCK_LEFT || side == ALGUI_DOCK_RIGHT;
    const bool before = side == ALGUI_DOCK_LEFT || side == ALGUI_DOCK_TOP;
    n.fraction = before ? 0.28f : 0.72f;
    n.children.reserve(2);
    n.children.push_back(before ? std::move(added) : std::move(old));
    n.children.push_back(before ? std::move(old) : std::move(added));
}

bool extract(Node& n, alg_widget body, Tab& extracted) {
    for (auto it = n.tabs.begin(); it != n.tabs.end(); ++it) {
        if (it->body != body) continue;
        extracted = *it;
        auto next = n.tabs.erase(it);
        if (n.selected == body)
            n.selected = n.tabs.empty() ? 0 : (next == n.tabs.end() ? n.tabs.back().body : next->body);
        return true;
    }
    for (size_t i = 0; i < n.children.size(); ++i) {
        if (!extract(n.children[i], body, extracted)) continue;
        if (n.children[i].tabs.empty() && n.children[i].children.empty()) {
            Node remaining = std::move(n.children[1 - i]);
            n = std::move(remaining);
        }
        return true;
    }
    return false;
}

} // namespace algui::dock_detail
