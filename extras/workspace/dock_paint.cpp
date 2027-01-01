// 停靠面板的页签、工具条、边栏徽标与拖拽引导层绘制。
#include "dock_internal.h"
#include "../shared/extras_draw.h"
#include "../shared/surface_color.h"
#include "../shared/utf8.h"

namespace algui::dock_detail {
namespace {

alg_layer_filter_desc make_dock_gooey_filter(float blur_sigma, float opacity) {
    alg_layer_filter_desc f{};
    f.struct_size = sizeof(f);
    f.flags = ALG_FILTER_BLUR | ALG_FILTER_COLOR_MATRIX | ALG_FILTER_OPACITY;
    f.opacity = dock_clamp(opacity, 0.0f, 1.0f);
    f.blur_sigma_x = blur_sigma;
    f.blur_sigma_y = blur_sigma;
    f.color_matrix[0] = 1.0f;
    f.color_matrix[6] = 1.0f;
    f.color_matrix[12] = 1.0f;
    f.color_matrix[18] = 22.0f;
    f.color_matrix[19] = -9.0f;
    return f;
}

alg_layer_filter_desc make_dock_blur_filter(float blur_sigma, float opacity) {
    alg_layer_filter_desc f{};
    f.struct_size = sizeof(f);
    f.flags = ALG_FILTER_BLUR | ALG_FILTER_OPACITY;
    f.opacity = dock_clamp(opacity, 0.0f, 1.0f);
    f.blur_sigma_x = blur_sigma;
    f.blur_sigma_y = blur_sigma;
    return f;
}

alg_layer_filter_desc make_dock_backdrop_filter(float blur_sigma) {
    alg_layer_filter_desc f{};
    f.struct_size = sizeof(f);
    f.flags = ALG_FILTER_BACKDROP | ALG_FILTER_BLUR;
    f.blur_sigma_x = blur_sigma;
    f.blur_sigma_y = blur_sigma;
    return f;
}

bool widget_is_descendant(alg_widget w, alg_widget ancestor) {
    while (w != 0) {
        if (w == ancestor) return true;
        w = alg_widget_parent(w);
    }
    return false;
}

/// 停靠面板子树焦点判定：
/// 若窗口已把焦点落在某个具体子控件上，只点亮该控件所属的停靠面板；
/// 若窗口激活时尚无具体子控件持焦，卡片模式严格不亮，旧模式沿用窗口激活语义。
bool dock_node_active(alg_widget host, const Node& n, bool strict_subtree = false) {
    alg_window win = alg_widget_window(host);
    if (win == 0 || !alg_window_is_active(win)) return false;
    alg_widget focused = alg_window_focused_widget(win);
    if (focused == 0 || focused == alg_window_root(win) || focused == host) return !strict_subtree;
    if (n.selected != 0 && widget_is_descendant(focused, n.selected)) return true;
    for (const auto& tab : n.tabs) {
        if (tab.body != 0 && widget_is_descendant(focused, tab.body)) return true;
    }
    return false;
}

/// 绘制图钉的旋转、位移和悬停效果。
void draw_animated_pin(alg_widget host, alg_canvas* c, float cx, float cy, bool pinned,
                       alg_widget body, bool hot, alg_color base_ink) {
    Dock* d = dock_of(host);
    const PinAnim* pa = (d && body) ? find_pin_anim(*d, body) : nullptr;
    const float raw_drop = pa ? pa->drop.value : (pinned ? 1.0f : 0.0f);
    const float p = dock_clamp(raw_drop, -0.15f, 1.18f);
    const float pc = dock_clamp(p, 0.0f, 1.0f);
    const float hov = pa ? dock_clamp(pa->hover.value, 0.0f, 1.0f) : (hot ? 1.0f : 0.0f);

    alg_color accent = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_ACCENT,
                                              {124, 110, 230, 255}, ALG_STYLE_ANY_STATE);
    if (accent.a == 0) accent = {124, 110, 230, 255};

    // 绘制图钉触底时的涟漪。
    if (pa && pa->ripple_active && pa->ripple > 0.005f && pa->ripple < 0.995f) {
        const float u = dock_clamp(pa->ripple, 0.0f, 1.0f);
        const float eased = 1.0f - (1.0f - u) * (1.0f - u);
        const float rx = dock_lerp(2.5f, 9.2f, eased);
        const float ry = dock_lerp(1.5f, 4.6f, eased);
        const alg_rect rip{cx - rx, cy + 3.8f - ry, rx * 2.0f, ry * 2.0f};
        alg_canvas_stroke_round_rect(c, &rip, ry, dock_with_alpha(accent, (1.0f - u) * 0.85f), 1.35f);
    }

    // 钉入态针尖落点微影。
    if (pc > 0.35f) {
        const float sh_a = (pc - 0.35f) / 0.65f * (1.0f - hov * 0.45f);
        const float sw = dock_lerp(5.2f, 3.6f, pc);
        const alg_rect pad{cx - sw * 0.5f, cy + 4.3f, sw, 1.8f};
        alg_canvas_fill_ellipse(c, &pad, alg_color{0, 0, 0, static_cast<uint8_t>(42.0f * sh_a + 0.5f)});
    }

    // 旋转 + 垂直落下/抬起位移（静止时精确还原 draw_fluent_pin 的 0° / -90° 朝向）。
    const float angle_deg = (1.0f - p) * (-90.0f) + hov * (pinned ? -11.0f : 10.0f);
    const float overshoot_press = p > 1.0f ? (p - 1.0f) * 3.8f : 0.0f;
    const float drop_lift = (1.0f - pc) * (pinned ? -2.8f : 0.0f) - hov * 1.15f + overshoot_press;
    const float impact_tint = (pa && pa->ripple_active) ? (1.0f - pa->ripple) * 0.65f : 0.0f;
    const alg_color ink = dock_blend(base_ink, accent, std::max(hov * 0.52f, impact_tint));

    alg_canvas_push_translation(c, 0.0f, drop_lift);
    alg_canvas_push_rotation(c, angle_deg, cx, cy);
    draw_fluent_pin(c, cx, cy, /*pinned=*/true, ink);
    alg_canvas_pop_rotation(c);
    alg_canvas_pop_translation(c);
}

} // namespace

alg_color dock_border_color(alg_widget host, bool active) {
    const alg_color base = alg_widget_style_color(host, ALGUI_STYLE_DOCK_BORDER, {0, 0, 0, 0}, ALG_STYLE_ANY_STATE);
    if (!active) return base;
    const alg_color act = alg_widget_style_color(host, ALGUI_STYLE_DOCK_ACTIVE_BORDER, {0, 0, 0, 0}, ALG_STYLE_ANY_STATE);
    return act.a ? act : base;
}

bool dock_has_frame_border(alg_widget host) {
    return dock_border_color(host, true).a != 0 || dock_border_color(host, false).a != 0;
}

alg_color caption_background(alg_widget host, bool hot) {
    return alg_widget_style_color(host, hot ? ALGUI_STYLE_DOCK_TAB_HOVER : ALGUI_STYLE_DOCK_TAB_SELECTED,
        hot ? alg_color{196, 216, 239, 255} : alg_color{224, 234, 246, 255}, ALG_STYLE_ANY_STATE);
}

alg_color caption_ink(alg_widget host, bool active) {
    const alg_color base = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_TEXT, {42, 52, 65, 255}, ALG_STYLE_ANY_STATE);
    if (!active) return base;
    return alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_ACTIVE_TEXT, base, ALG_STYLE_ANY_STATE);
}

alg_color close_button_bg(alg_widget host, bool hot) {
    if (hot) {
        const alg_color close_hot = alg_widget_style_color(host, ALGUI_STYLE_DOCK_CLOSE_HOVER, {0, 0, 0, 0}, ALG_STYLE_ANY_STATE);
        if (close_hot.a) return close_hot;
    }
    return caption_background(host, hot);
}

alg_color close_button_ink(alg_widget host, bool hot) {
    if (hot) {
        const alg_color close_hot = alg_widget_style_color(host, ALGUI_STYLE_DOCK_CLOSE_HOVER, {0, 0, 0, 0}, ALG_STYLE_ANY_STATE);
        if (close_hot.a) return {255, 255, 255, 255};
    }
    return caption_ink(host, false);
}

void draw_corner_card(alg_canvas* c, const alg_rect& box, float rad,
                      bool rtl, bool rtr, bool rbl, bool rbr,
                      alg_color fill, alg_color stroke, float sw) {
    if (box.w <= 1.f || box.h <= 1.f) return;
    const float r = std::min(rad, std::min(box.w * 0.45f, box.h * 0.45f));
    const float mx = std::floor(box.x + box.w * 0.5f);
    const float my = std::floor(box.y + box.h * 0.5f);
    const float half = sw * 0.5f;
    const alg_rect sr{box.x + half, box.y + half,
                      std::max(0.f, box.w - sw), std::max(0.f, box.h - sw)};
    struct Quad { alg_rect clip; bool rounded; };
    const Quad quads[4] = {
        {{box.x, box.y, mx - box.x, my - box.y}, rtl},
        {{mx, box.y, box.x + box.w - mx, my - box.y}, rtr},
        {{box.x, my, mx - box.x, box.y + box.h - my}, rbl},
        {{mx, my, box.x + box.w - mx, box.y + box.h - my}, rbr},
    };
    for (const auto& q : quads) {
        if (q.clip.w <= 0.f || q.clip.h <= 0.f) continue;
        alg_canvas_push_clip_rect(c, &q.clip);
        if (fill.a) {
            if (q.rounded && r > 0.5f) alg_canvas_fill_round_rect(c, &box, r, fill);
            else                       alg_canvas_fill_rect(c, &box, fill);
        }
        if (stroke.a && sw > 0.f) {
            if (q.rounded && r > 0.5f) alg_canvas_stroke_round_rect(c, &sr, r, stroke, sw);
            else                       alg_canvas_stroke_rect(c, &sr, stroke, sw);
        }
        alg_canvas_pop_clip(c);
    }
}

void paint_caption_buttons(alg_widget host, alg_canvas* c, alg_rect rect, bool pinned,
                           alg_widget body, alg_color rest_bg, bool fill_bg) {
    float px = -1, py = -1;
    alg_window_pointer_pos(alg_widget_window(host), &px, &py);
    const alg_color base_bg = rest_bg.a ? rest_bg : caption_background(host, false);
    for (bool pin : {true, false}) {
        const auto r = caption_button(rect, pin);
        const bool hot = contains(r, px, py);
        // 先填充标题栏背景，悬停时再绘制内缩的圆角矩形。
        if (fill_bg) alg_canvas_fill_rect(c, &r, base_bg);
        if (hot && r.w > 6.f && r.h > 8.f) {
            const float right_pad = (!fill_bg && !pin) ? 3.f : 2.f;
            const alg_rect pill{r.x + 2.f, r.y + 4.f, std::max(0.f, r.w - 2.f - right_pad), r.h - 8.f};
            alg_canvas_fill_round_rect(c, &pill, 4.f,
                                       pin ? caption_background(host, true) : close_button_bg(host, true));
        }
        if (!pin) {
            draw_fluent_cross(c, r.x + r.w * 0.5f, r.y + r.h * 0.5f, 3.8f, 1.15f,
                              close_button_ink(host, hot));
            continue;
        }
        const alg_color ink = caption_ink(host, hot);
        const float cx = std::floor(r.x + r.w / 2.f) + 0.5f, cy = std::floor(r.y + r.h / 2.f) + 0.5f;
        alg_canvas_push_clip_rect(c, &r);
        draw_animated_pin(host, c, cx, cy, pinned, body, hot, ink);
        alg_canvas_pop_clip(c);
    }
}

void paint_tabs(alg_widget host, alg_canvas* c, const Node& n, bool satellite) {
    if (!n.children.empty()) {
        const Dock* d = dock_of(host);
        const bool dragging_sp = d && d->drag.splitter == &n;
        const bool hot_sp = !dragging_sp && d && d->hot_splitter == &n;
        alg_color separator = alg_widget_style_color(host, ALGUI_STYLE_SPLITTER_HANDLE_COLOR, {199, 207, 217, 255}, ALG_STYLE_ANY_STATE);
        if (fixed_divider(n)) {
            const auto& strip = strip_height(n.children.front()) > 0 ? n.children.front() : n.children.back();
            const Node* first = &strip;
            while (!first->children.empty()) first = &first->children.front();
            separator = alg_widget_style_color(first->selected, "dock-strip-background", separator, ALG_STYLE_ANY_STATE);
        } else if (dragging_sp) {
            const alg_color acc = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_ACCENT, {126, 102, 208, 255}, ALG_STYLE_ANY_STATE);
            if (acc.a) separator = acc;
        } else if (hot_sp) {
            const alg_color hov = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_HOVER, separator, ALG_STYLE_ANY_STATE);
            if (hov.a) separator = hov;
        }
        auto line = n.divider;
        if (!fixed_divider(n)) {
            float& start = n.horizontal ? line.x : line.y;
            float& extent = n.horizontal ? line.w : line.h;
            float width = std::clamp(alg_widget_style_number(host, "dock-divider-line-width",
                extent, ALG_STYLE_ANY_STATE), 0.f, extent);
            if ((dragging_sp || hot_sp) && width < 2.f && extent >= 2.f) width = 2.f;
            start += std::floor((extent - width) / 2);
            extent = width;
        }
        alg_canvas_fill_rect(c, &line, separator);
        for (const Node& child : n.children) paint_tabs(host, c, child, satellite);
        return;
    }
    if (satellite ? strip_height(n) > 0 : grip_only(n)) {
        const Dock* d_cur = dock_of(host);
        const bool compact_fl = satellite && compact_toolbar_float(host);
        const auto bg = alg_widget_style_color(n.selected, ALGUI_STYLE_BAR_BG, {246, 247, 249, 255}, ALG_STYLE_ANY_STATE);
        const auto strip_bg = alg_widget_style_color(n.selected, "dock-strip-background", bg, ALG_STYLE_ANY_STATE);
        const auto border = alg_widget_style_color(n.selected, "dock-strip-border", {0, 0, 0, 0}, ALG_STYLE_ANY_STATE);
        const alg_color accent_c = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_ACCENT,
                                                          {124, 110, 230, 255}, ALG_STYLE_ANY_STATE);
        const alg_color base_acc = accent_c.a ? accent_c : alg_color{124, 110, 230, 255};

        if (compact_fl) {
            // 精巧单行浮动工具条胶囊（约 32px 高）。
            alg_canvas_fill_rect(c, &n.rect, strip_bg);
            const alg_rect card{n.rect.x + 0.5f, n.rect.y + 0.5f,
                                std::max(0.f, n.rect.w - 1.f), std::max(0.f, n.rect.h - 1.f)};
            alg_canvas_fill_round_rect(c, &card, 5.5f, bg);
            const bool dark_bar = algui::extras::is_dark_surface(bg);
            if (card.w > 14.f && card.h > 4.f) {
                const alg_rect top_hi{card.x + 5.f, card.y + 0.5f, card.w - 10.f, 1.f};
                alg_canvas_fill_rect(c, &top_hi,
                                     alg_color{255, 255, 255, static_cast<uint8_t>(dark_bar ? 20u : 150u)});
            }
            const auto grip = toolbar_grip(n, true, true);
            if (grip.w >= 6.f && grip.h >= 12.f) {
                float px = -1.f, py = -1.f;
                alg_window_pointer_pos(alg_widget_window(host), &px, &py);
                const bool hot = contains(grip, px, py) || (d_cur && d_cur->drag.body == n.selected);
                const auto ink = alg_widget_style_color(n.selected, "dock-grip-color",
                    hot ? base_acc : alg_color{96, 102, 114, 255},
                    hot ? ALG_STATE_HOVER : ALG_STATE_NORMAL);
                // 2×3 垂直点阵拖动手柄。
                const float gx0 = std::floor(grip.x + grip.w * 0.5f) - 3.f;
                const float gy0 = std::floor(grip.y + (grip.h - 10.f) * 0.5f);
                for (int r = 0; r < 3; ++r) {
                    for (int col = 0; col < 2; ++col) {
                        const alg_rect dot{gx0 + static_cast<float>(col) * 4.f,
                                           gy0 + static_cast<float>(r) * 4.f, 2.f, 2.f};
                        alg_canvas_fill_round_rect(c, &dot, 1.f, ink);
                    }
                }
            }
            return;
        }

        const float dx = (!satellite && d_cur) ? toolbar_shift_dx(d_cur, n.selected) : 0.f;
        const bool ghost_source = (!satellite && d_cur && d_cur->drag.overlay &&
                                   !d_cur->drag.foreign_host && d_cur->drag.body == n.selected);
        alg_canvas_fill_rect(c, &n.rect, strip_bg);
        auto panel = toolbar_panel(n, satellite);
        auto grip = toolbar_grip(n, satellite, false);
        panel.x += dx;
        grip.x += dx;

        if (ghost_source) {
            // 带内水平重排期间，原槽位淡化为半透明凹槽，避免工作区跳动。
            const alg_color ghost_bg = dock_blend(strip_bg, bg, 0.35f);
            alg_canvas_fill_round_rect(c, &panel, 5.f, ghost_bg);
            if (panel.w > 2.f && panel.h > 2.f) {
                const alg_rect sr{panel.x + 0.5f, panel.y + 0.5f, panel.w - 1.f, panel.h - 1.f};
                alg_canvas_stroke_round_rect(c, &sr, 4.5f, dock_with_alpha(base_acc, 0.38f), 1.f);
            }
            return;
        }

        alg_canvas_fill_round_rect(c, &panel, 5.f, bg);
        if (border.a && panel.w > 1.f && panel.h > 1.f) {
            const alg_rect sr{panel.x + 0.5f, panel.y + 0.5f, panel.w - 1.f, panel.h - 1.f};
            alg_canvas_stroke_round_rect(c, &sr, 4.5f, border, 1.f);
        }
        if (grip.w >= 4.f && grip.h >= 12.f) {
            float x = -1.f, y = -1.f;
            alg_window_pointer_pos(alg_widget_window(host), &x, &y);
            const bool hot = contains(grip, x, y);
            const auto ink = alg_widget_style_color(n.selected, "dock-grip-color",
                hot ? alg_color{133, 171, 218, 255} : alg_color{87, 98, 113, 255},
                hot ? ALG_STATE_HOVER : ALG_STATE_NORMAL);
            // 四点拖动手柄。
            const float gx = std::floor(grip.x + grip.w * 0.5f) - 1.f;
            const float gy0 = std::floor(grip.y + (grip.h - 14.f) * 0.5f);
            for (int k = 0; k < 4; ++k) {
                const alg_rect dot{gx, gy0 + static_cast<float>(k) * 4.f, 2.f, 2.f};
                alg_canvas_fill_round_rect(c, &dot, 1.f, ink);
            }
        }
        if (!satellite) {
            // 工具条吸附后高亮边缘约 220ms。
            if (d_cur && d_cur->liquid.settle_body == n.selected && d_cur->liquid.settle_t > 0.01f &&
                panel.w > 2.f && panel.h > 2.f) {
                const float st = dock_clamp(d_cur->liquid.settle_t, 0.0f, 1.0f);
                const float pulse = st * st;
                alg_canvas_fill_round_rect(c, &panel, 5.f, dock_with_alpha(base_acc, 0.16f * pulse));
                const alg_rect sr{panel.x + 0.75f, panel.y + 0.75f,
                                  std::max(0.f, panel.w - 1.5f), std::max(0.f, panel.h - 1.5f)};
                alg_canvas_stroke_round_rect(c, &sr, 4.25f, dock_with_alpha(base_acc, 0.88f * pulse), 1.5f);
            }
            return;
        }
    } else if (toolbar_height(n.selected) > 0) {
        const auto panel = alg_widget_get_bounds(n.selected);
        alg_canvas_fill_round_rect(c, &panel, 5,
            alg_widget_style_color(n.selected, ALGUI_STYLE_BAR_BG, {246, 247, 249, 255}, ALG_STYLE_ANY_STATE));
    }
    if (no_header(n, satellite)) return;
    const float card_r = satellite ? 0.f : dock_card_radius(host);
    const bool pane_active = dock_node_active(host, n, card_r > 0.f);
    const alg_color accent_c = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_ACCENT, {0, 0, 0, 0}, ALG_STYLE_ANY_STATE);
    const alg_color border_c = alg_widget_style_color(host, ALGUI_STYLE_DOCK_BORDER, {0, 0, 0, 0}, ALG_STYLE_ANY_STATE);
    const alg_color active_border_c = dock_border_color(host, true);
    const alg_color bar_c = pane_active ? accent_c : border_c;
    const alg_color cap_bg = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_SELECTED,
        {224, 234, 246, 255}, ALG_STYLE_ANY_STATE);
    const bool bottom = use_bottom_tabs(host, n, satellite);

    if (card_r > 0.f && !satellite) {
        // 底部页签与文档页签使用相同轮廓。
        const alg_color track_bg = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_BG,
            {238, 240, 243, 255}, ALG_STYLE_ANY_STATE);
        const alg_color hover_bg = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_HOVER,
            {226, 232, 240, 255}, ALG_STYLE_ANY_STATE);
        alg_color card_bg = alg_widget_style_color(host, "dock-card-bg", cap_bg, ALG_STYLE_ANY_STATE);
        if (n.selected) {
            const alg_color pane_bg = alg_widget_style_color(n.selected, "dock-card-bg", {0, 0, 0, 0}, ALG_STYLE_ANY_STATE);
            if (pane_bg.a) card_bg = pane_bg;
        }
        const alg_color frame_c = (pane_active && active_border_c.a) ? active_border_c : border_c;

        alg_canvas_fill_rect(c, &n.rect, track_bg);

        const float nx = std::round(n.rect.x);
        const float ny = std::round(n.rect.y);
        const float nx2 = std::round(n.rect.x + n.rect.w);
        const float ny2 = std::round(n.rect.y + n.rect.h);
        const alg_rect strip = bottom ? bottom_strip_rect(host, n, false) : alg_rect{nx, ny2, nx2 - nx, 0.f};
        const float seam_y = bottom ? std::round(strip.y) : ny2;
        const alg_rect card_box{nx, ny, std::max(0.f, nx2 - nx), std::max(0.f, seam_y - ny)};
        const float eff_r = std::min(card_r, std::min(card_box.w * 0.45f, card_box.h * 0.45f));
        const float fillet = std::min(eff_r, 3.0f);

        std::vector<alg_rect> b_rects;
        int sel_idx = -1;
        bool do_l = false, do_r = false;
        bool round_bl = true, round_br = true;
        if (bottom && strip.w > 0.f && strip.h > 0.f) {
            b_rects = bottom_tab_rects(host, n, false);
            for (size_t i = 0; i < n.tabs.size() && i < b_rects.size(); ++i) {
                if (n.tabs[i].body == n.selected) { sel_idx = static_cast<int>(i); break; }
            }
            if (sel_idx >= 0) {
                const alg_rect& sr = b_rects[static_cast<size_t>(sel_idx)];
                const float rx = std::round(sr.x);
                const float rx2 = std::round(sr.x + sr.w);
                do_l = (rx - card_box.x) > fillet + 0.5f;
                do_r = (card_box.x + card_box.w - rx2) > fillet + 0.5f;
                round_bl = (rx - card_box.x) >= eff_r + fillet + 1.0f;
                round_br = (card_box.x + card_box.w - rx2) >= eff_r + fillet + 1.0f;
            }
        }

        // 工具卡片主体底色，避免子控件超出底圆角。
        draw_corner_card(c, card_box, eff_r, true, true, round_bl, round_br, card_bg, {0, 0, 0, 0}, 0.f);

        // 顶部圆角标题栏、标题文字、图钉/关闭按钮及底分隔线。
        const float ch = std::min(caption_height(n, false), card_box.h);
        if (ch > 0.f && card_box.w > 0.f) {
            const alg_rect cap_clip{card_box.x, card_box.y, card_box.w, ch};
            alg_canvas_push_clip_rect(c, &cap_clip);
            const alg_rect cap_rr{card_box.x, card_box.y, card_box.w, ch + eff_r + 2.f};
            alg_canvas_fill_round_rect(c, &cap_rr, eff_r, cap_bg);
            if (bottom || n.tabs.size() == 1) {
                if (n.selected) {
                    alg_rect cap = caption_rect(n, false);
                    cap.x += 8.f;
                    cap.w = std::max(0.f, cap.w - 14.f);
                    alg_canvas_push_clip_rect(c, &cap);
                    alg_canvas_draw_text(c, host, alg_widget_get_text(n.selected), &cap,
                                         caption_ink(host, pane_active), ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
                    alg_canvas_pop_clip(c);
                }
            } else {
                for (size_t i = 0; i < n.tabs.size(); ++i) {
                    const auto& tab = n.tabs[i];
                    alg_rect r = tab_rect(host, n, i, false);
                    const bool selected = tab.body == n.selected;
                    if (!selected) alg_canvas_fill_rect(c, &r, track_bg);
                    alg_canvas_push_clip_rect(c, &r);
                    r.x += 8.f;
                    r.w = std::max(0.f, r.w - 16.f);
                    alg_canvas_draw_text(c, host, alg_widget_get_text(tab.body), &r,
                                         caption_ink(host, selected && pane_active), ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
                    alg_canvas_pop_clip(c);
                }
            }
            if (has_tools(n)) paint_caption_buttons(host, c, n.rect, true, n.selected, cap_bg, /*fill_bg=*/false);
            if (border_c.a && ch >= 2.f && card_box.w > 2.f) {
                const alg_rect sep{card_box.x + 1.f, card_box.y + ch - 1.f, card_box.w - 2.f, 1.f};
                alg_canvas_fill_rect(c, &sep, border_c);
            }
            alg_canvas_pop_clip(c);
        }

        // 卡片 1px 连续圆角外框。
        if (frame_c.a) {
            draw_corner_card(c, card_box, eff_r, true, true, round_bl, round_br, {0, 0, 0, 0}, frame_c, 1.f);
        }
        // 拖拽吸附落位后的边线微光脉冲。
        if (const Dock* d_settle = dock_of(host);
            d_settle && d_settle->liquid.settle_body && d_settle->liquid.settle_t > 0.01f &&
            n.selected == d_settle->liquid.settle_body) {
            const float st = dock_clamp(d_settle->liquid.settle_t, 0.0f, 1.0f);
            const float pulse = st * st;
            const alg_color base_acc = accent_c.a ? accent_c : alg_color{124, 110, 230, 255};
            const alg_color bright = dock_blend(base_acc, {255, 255, 255, 255}, 0.32f);
            draw_corner_card(c, card_box, eff_r, true, true, round_bl, round_br,
                             {0, 0, 0, 0}, dock_with_alpha(base_acc, 0.42f * pulse), 2.8f);
            draw_corner_card(c, card_box, eff_r, true, true, round_bl, round_br,
                             {0, 0, 0, 0}, dock_with_alpha(bright, 0.90f * pulse), 1.4f);
        }

        // 最后绘制选中的页签以覆盖接缝。
        if (bottom && strip.w > 0.f && strip.h > 0.f && !b_rects.empty()) {
            const Dock* d = dock_of(host);
            alg_widget hot_t = d ? d->hot_tab : 0;
            for (size_t i = 0; i < n.tabs.size() && i < b_rects.size(); ++i) {
                if (static_cast<int>(i) == sel_idx) continue;
                const auto& tab = n.tabs[i];
                alg_rect r = b_rects[i];
                if (tab.body == hot_t && r.w > 4.f && r.h > 4.f) {
                    const alg_rect hr{r.x + 2.f, r.y + 3.f, r.w - 4.f, r.h - 5.f};
                    alg_canvas_fill_round_rect(c, &hr, 4.f, hover_bg);
                }
                alg_canvas_push_clip_rect(c, &r);
                r.x += 9.f;
                r.w = std::max(0.f, r.w - 18.f);
                alg_canvas_draw_text(c, host, alg_widget_get_text(tab.body), &r,
                                     caption_ink(host, false), ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
                alg_canvas_pop_clip(c);
            }
            if (sel_idx >= 0) {
                const auto& tab = n.tabs[static_cast<size_t>(sel_idx)];
                alg_rect r = b_rects[static_cast<size_t>(sel_idx)];
                const float rx = std::round(r.x);
                const float rx2 = std::round(r.x + r.w);
                const float ry = seam_y;
                const float ry2 = std::round(r.y + r.h);
                const float tw = std::max(0.f, rx2 - rx);
                const float th = std::max(0.f, ry2 - ry);
                if (tw > 2.f && th > 2.f) {
                    const float fw = 1.0f;
                    const float half = 0.5f;
                    const float tab_rad = std::min(eff_r, std::min(tw * 0.45f, th * 0.45f));
                    const float extend = tab_rad + fw + 4.0f;
                    const alg_rect clip{rx - 1.0f, seam_y - fw, tw + 2.0f, th + fw + 1.0f};
                    const alg_rect ext{rx + half, ry - extend, std::max(0.f, tw - fw), th + extend - half};
                    const alg_rect bridge{rx + fw, seam_y - fw - 1.0f,
                                          std::max(0.f, tw - fw * 2.0f), fw + 2.0f};

                    alg_canvas_push_clip_rect(c, &clip);
                    if (card_bg.a) alg_canvas_fill_round_rect(c, &ext, tab_rad, card_bg);
                    if (frame_c.a) alg_canvas_stroke_round_rect(c, &ext, tab_rad, frame_c, fw);
                    alg_canvas_pop_clip(c);

                    if (card_bg.a && bridge.w > 0.f && bridge.h > 0.f) {
                        alg_canvas_fill_rect(c, &bridge, card_bg);
                    }
                    const float f_r = std::min(tab_rad, 3.0f);
                    if (f_r >= 1.5f && frame_c.a && card_bg.a && track_bg.a) {
                        auto draw_concave = [&](const alg_rect& quad, float cx, float cy) {
                            if (quad.w <= 0.f || quad.h <= 0.f) return;
                            const alg_rect circle{cx - f_r, cy - f_r, f_r * 2.f, f_r * 2.f};
                            alg_canvas_push_clip_rect(c, &quad);
                            alg_canvas_fill_rect(c, &quad, card_bg);
                            alg_canvas_fill_round_rect(c, &circle, f_r, track_bg);
                            alg_canvas_stroke_round_rect(c, &circle, f_r, frame_c, fw);
                            alg_canvas_pop_clip(c);
                        };
                        if (do_l) {
                            const float cx = (rx + half) - f_r;
                            const float cy = (seam_y - half) + f_r;
                            draw_concave(alg_rect{cx, seam_y - fw, f_r + half, f_r + half}, cx, cy);
                        }
                        if (do_r) {
                            const float cx = (rx2 - half) + f_r;
                            const float cy = (seam_y - half) + f_r;
                            draw_concave(alg_rect{rx2 - fw, seam_y - fw, f_r + half, f_r + half}, cx, cy);
                        }
                    }
                }
                alg_canvas_push_clip_rect(c, &r);
                r.x += 9.f;
                r.w = std::max(0.f, r.w - 18.f);
                alg_canvas_draw_text(c, host, alg_widget_get_text(tab.body), &r,
                                     caption_ink(host, true), ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
                alg_canvas_pop_clip(c);
            }
        }
        return;
    }
    if (bottom) {
        // 工具窗顶部显示标题和操作按钮，底部左对齐排列页签。
        alg_rect cap = caption_rect(n, satellite);
        alg_canvas_fill_rect(c, &cap, cap_bg);
        if (n.selected) {
            alg_canvas_push_clip_rect(c, &cap);
            cap.x += 8;
            cap.w = std::max(0.0f, cap.w - 16);
            alg_canvas_draw_text(c, host, alg_widget_get_text(n.selected), &cap,
                                 caption_ink(host, pane_active), ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
            alg_canvas_pop_clip(c);
        }
        const alg_rect strip = bottom_strip_rect(host, n, satellite);
        if (strip.w > 0.f && strip.h > 0.f) {
            const alg_color track_bg = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_BG,
                {238, 240, 243, 255}, ALG_STYLE_ANY_STATE);
            const alg_color hover_bg = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_HOVER,
                {226, 232, 240, 255}, ALG_STYLE_ANY_STATE);
            alg_canvas_fill_rect(c, &strip, track_bg);
            if (border_c.a) {
                const alg_rect top_ln{strip.x, strip.y, strip.w, 1.f};
                alg_canvas_fill_rect(c, &top_ln, border_c);
            }
            const Dock* d = dock_of(host);
            alg_widget hot_t = d ? d->hot_tab : 0;
            const auto rects = bottom_tab_rects(host, n, satellite);
            for (size_t i = 0; i < n.tabs.size() && i < rects.size(); ++i) {
                const auto& tab = n.tabs[i];
                alg_rect r = rects[i];
                const bool selected = tab.body == n.selected;
                if (selected) {
                    const alg_rect pill{r.x + 1.f, r.y + 1.f, std::max(0.f, r.w - 2.f),
                                        std::max(0.f, r.h - 2.f)};
                    alg_canvas_fill_round_rect(c, &pill, 3.f, cap_bg);
                    if (!satellite && accent_c.a && bar_c.a && r.h >= 4.f) {
                        const alg_rect ubar{r.x + 2.f, r.y + r.h - 2.f, std::max(0.f, r.w - 4.f), 2.f};
                        alg_canvas_fill_rect(c, &ubar, bar_c);
                    }
                } else if (tab.body == hot_t && r.w > 4.f && r.h > 4.f) {
                    const alg_rect hr{r.x + 2.f, r.y + 3.f, r.w - 4.f, r.h - 5.f};
                    alg_canvas_fill_round_rect(c, &hr, 4.f, hover_bg);
                }
                alg_canvas_push_clip_rect(c, &r);
                r.x += 8;
                r.w = std::max(0.0f, r.w - 16);
                alg_canvas_draw_text(c, host, alg_widget_get_text(tab.body), &r,
                                     caption_ink(host, selected), ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
                alg_canvas_pop_clip(c);
            }
        }
    } else {
        for (size_t i = 0; i < n.tabs.size(); ++i) {
            const auto& tab = n.tabs[i];
            alg_rect r = tab_rect(host, n, i, satellite);
            const bool selected = tab.body == n.selected;
            const alg_color bg = alg_widget_style_color(host, selected ? ALGUI_STYLE_DOCK_TAB_SELECTED : ALGUI_STYLE_DOCK_TAB_BG,
                selected ? alg_color{224, 234, 246, 255} : alg_color{238, 240, 243, 255}, ALG_STYLE_ANY_STATE);
            alg_canvas_fill_rect(c, &r, bg);
            if (!satellite && selected && n.tabs.size() > 1 && accent_c.a && bar_c.a && r.h >= 4.f) {
                const alg_rect bar{r.x, r.y, r.w, 2.f};
                alg_canvas_fill_rect(c, &bar, bar_c);
            }
            alg_canvas_push_clip_rect(c, &r);
            r.x += 8;
            r.w = std::max(0.0f, r.w - 16);
            alg_canvas_draw_text(c, host, alg_widget_get_text(tab.body), &r, caption_ink(host, selected && pane_active), ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
            alg_canvas_pop_clip(c);
        }
    }
    if (!satellite && has_tools(n)) paint_caption_buttons(host, c, n.rect, true, n.selected, cap_bg);
    if (!satellite && (n.tabs.size() == 1 || bottom) && accent_c.a && bar_c.a && n.rect.h >= 4.f) {
        const alg_rect bar{n.rect.x, n.rect.y, n.rect.w, pane_active ? 2.f : 1.f};
        alg_canvas_fill_rect(c, &bar, bar_c);
    }
    if (border_c.a && n.rect.w > 0.f && n.rect.h > 0.f) {
        const float ch = std::min(caption_height(n, satellite), n.rect.h);
        if (ch >= 2.f) {
            const alg_rect sep{n.rect.x, n.rect.y + ch - 1.f, n.rect.w, 1.f};
            alg_canvas_fill_rect(c, &sep, border_c);
        }
    }
    if (!satellite) {
        if (const Dock* d_settle = dock_of(host);
            d_settle && d_settle->liquid.settle_body && d_settle->liquid.settle_t > 0.01f &&
            n.selected == d_settle->liquid.settle_body && n.rect.w > 2.f && n.rect.h > 2.f) {
            const float st = dock_clamp(d_settle->liquid.settle_t, 0.0f, 1.0f);
            const float pulse = st * st;
            const alg_color base_acc = accent_c.a ? accent_c : alg_color{124, 110, 230, 255};
            const alg_rect fr{n.rect.x + 1.f, n.rect.y + 1.f, n.rect.w - 2.f, n.rect.h - 2.f};
            alg_canvas_stroke_round_rect(c, &fr, 4.f, dock_with_alpha(base_acc, 0.85f * pulse), 2.0f);
        }
    }
}

void paint_edge_tabs(alg_widget host, alg_canvas* c, Dock& d) {
    const alg_color accent_c = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_ACCENT,
                                                      {124, 110, 230, 255}, ALG_STYLE_ANY_STATE);
    for (const auto& t : d.edge_tabs) {
        const auto& r = t.badge;
        const bool active = (d.flyout == t.body || d.hover_badge == t.body);
        const auto bg = active ? caption_background(host, true) :
            alg_widget_style_color(host, "dock-tab-background", {233, 237, 242, 255}, ALG_STYLE_ANY_STATE);
        alg_canvas_fill_rect(c, &r, bg);
        if (active && accent_c.a && r.w > 2.f && r.h > 2.f) {
            const alg_rect bar = (t.side == ALGUI_DOCK_LEFT)   ? alg_rect{r.x, r.y, 2.f, r.h}
                               : (t.side == ALGUI_DOCK_RIGHT)  ? alg_rect{r.x + r.w - 2.f, r.y, 2.f, r.h}
                               : (t.side == ALGUI_DOCK_TOP)    ? alg_rect{r.x, r.y, r.w, 2.f}
                                                               : alg_rect{r.x, r.y + r.h - 2.f, r.w, 2.f};
            alg_canvas_fill_rect(c, &bar, accent_c);
        }
        alg_canvas_push_clip_rect(c, &r);
        const alg_color ink = caption_ink(host, active);
        std::string_view title = alg_widget_get_text(t.body);
        if (t.side == ALGUI_DOCK_LEFT || t.side == ALGUI_DOCK_RIGHT) {
            size_t clusters = 0;
            for (size_t pos = 0; pos < title.size(); pos = cluster_next(title, pos)) ++clusters;
            const float start_y = r.y + std::max(5.f, std::floor((r.h - static_cast<float>(clusters) * 18.f) * 0.5f));
            alg_rect glyph{r.x, start_y, r.w, 18};
            for (size_t pos = 0; pos < title.size() && glyph.y < r.y + r.h; ) {
                const size_t next = cluster_next(title, pos);
                const std::string cluster(title.substr(pos, next - pos));
                alg_canvas_draw_text(c, host, cluster.c_str(), &glyph, ink, ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE);
                glyph.y += glyph.h;
                pos = next;
            }
        } else {
            alg_canvas_draw_text(c, host, title.data(), &r, ink, ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE);
        }
        alg_canvas_pop_clip(c);
    }
}

int32_t ALG_CALL paint_guides(alg_widget self, int32_t event, const alg_widget_event_info* info, void*) {
    if (event == ALG_WE_INIT) {
        // 引导层只绘制预览轮廓和指示标，不裁剪底层原生窗口。
        alg_widget_set_style_number(self, "native-occlude-transparent", 1.0f, ALG_STYLE_ANY_STATE);
        return 1;
    }
    if (event != ALG_WE_PAINT) return 0;
    alg_widget host = alg_widget_parent(self);
    Dock* d = dock_of(host);
    if (!d || !d->drag.overlay) return 0;
    alg_canvas* c = info->canvas;
    const alg_color accent = alg_widget_style_color(host, ALGUI_STYLE_DOCK_GUIDE_COLOR, {47, 103, 174, 255}, ALG_STYLE_ANY_STATE);
    const alg_color guide_bg = alg_widget_style_color(host, ALGUI_STYLE_DOCK_GUIDE_BG, {246, 250, 255, 240}, ALG_STYLE_ANY_STATE);
    const alg_color preview_base = alg_widget_style_color(host, ALGUI_STYLE_DOCK_PREVIEW_COLOR, {51, 126, 210, 62}, ALG_STYLE_ANY_STATE);
    const alg_color cyan_orb{56, 189, 248, 255};
    const alg_color violet_orb = accent.a ? accent : alg_color{139, 92, 246, 255};
    const alg_color bridge_orb = dock_blend(cyan_orb, violet_orb, 0.50f);
    const bool is_toolbar_drag = toolbar_height(d->drag.body) > 0.f;

    // 带内重排时为原停靠槽铺设半透明遮罩。
    if (is_toolbar_drag && !d->drag.foreign_host) {
        if (const Node* orig = group(d->tree, d->drag.body); orig && grip_only(*orig)) {
            const alg_rect op = toolbar_panel(*orig, false);
            if (op.w > 2.f && op.h > 2.f) {
                const alg_color bg = alg_widget_style_color(d->drag.body, ALGUI_STYLE_BAR_BG, {37, 37, 39, 255}, ALG_STYLE_ANY_STATE);
                const alg_color strip_bg = alg_widget_style_color(d->drag.body, "dock-strip-background", bg, ALG_STYLE_ANY_STATE);
                alg_canvas_fill_round_rect(c, &op, 5.f, dock_with_alpha(strip_bg, 0.65f));
                const alg_rect osr{op.x + 0.5f, op.y + 0.5f, op.w - 1.f, op.h - 1.f};
                alg_canvas_stroke_round_rect(c, &osr, 4.5f, dock_with_alpha(violet_orb, 0.36f), 1.f);
            }
        }
    }

    // 分别绘制工具条和面板的停靠预览。
    bool has_vis_preview = false;
    bool is_toolbar_preview = is_toolbar_drag || d->liquid.preview_is_toolbar;
    alg_rect vis_preview{};
    float att = dock_clamp(d->liquid.attract.value, 0.0f, 1.0f);
    if (d->drag.proposal) {
        layout(*d->drag.proposal, d->tree.rect, false, false, false, 0.f, false, dock_card_radius(host),
               nullptr, false, nullptr, toolbar_wrap_enabled(host));
        if (Node* n = group(*d->drag.proposal, d->drag.body)) {
            is_toolbar_preview = grip_only(*n) || is_toolbar_drag;
            const alg_rect target_r = is_toolbar_preview ? toolbar_panel(*n, false) : n->rect;
            if (d->liquid.has_preview) {
                vis_preview = {
                    d->liquid.px.value, d->liquid.py.value,
                    std::max(4.0f, d->liquid.pw.value), std::max(4.0f, d->liquid.ph.value)
                };
            } else {
                vis_preview = target_r;
                att = 1.0f;
            }
            has_vis_preview = true;
        }
    } else if (d->liquid.has_preview && att > 0.03f) {
        is_toolbar_preview = d->liquid.preview_is_toolbar || is_toolbar_drag;
        vis_preview = {
            d->liquid.px.value, d->liquid.py.value,
            std::max(4.0f, d->liquid.pw.value), std::max(4.0f, d->liquid.ph.value)
        };
        has_vis_preview = true;
    }

    if (has_vis_preview && att > 0.02f && vis_preview.w > 2.0f && vis_preview.h > 2.0f) {
        if (is_toolbar_preview) {
            if (d->liquid.preview_new_row) {
                // 新行插入：3px 发光强调色横向磁吸轨道与半透明槽带预览。
                const float rx = d->liquid.rail_w > 4.f ? d->liquid.rail_x : vis_preview.x;
                const float rw = d->liquid.rail_w > 4.f ? d->liquid.rail_w : vis_preview.w;
                const float ry = d->liquid.rail_y;
                const alg_rect ribbon{vis_preview.x, vis_preview.y, vis_preview.w, std::min(vis_preview.h, 24.f)};
                alg_canvas_fill_round_rect(c, &ribbon, 5.f, dock_with_alpha(violet_orb, 0.12f * att));
                const alg_rect rail{rx, ry - 1.5f, rw, 3.0f};
                alg_canvas_draw_round_rect_shadow(
                    c, &rail, 1.5f, 0.0f, 0.0f, 7.0f, 0.5f,
                    dock_with_alpha(violet_orb, 0.42f * att));
                alg_canvas_fill_round_rect(c, &rail, 1.5f, dock_with_alpha(violet_orb, 0.94f * att));
                const alg_rect cap_l{rx - 1.0f, ry - 3.0f, 6.0f, 6.0f};
                const alg_rect cap_r{rx + rw - 5.0f, ry - 3.0f, 6.0f, 6.0f};
                alg_canvas_fill_round_rect(c, &cap_l, 3.0f, dock_with_alpha(violet_orb, 0.96f * att));
                alg_canvas_fill_round_rect(c, &cap_r, 3.0f, dock_with_alpha(violet_orb, 0.96f * att));
            } else {
                // 同行重排插入：半透明胶囊槽与接缝处竖向插入标。
                const float r = 5.0f;
                alg_canvas_draw_round_rect_shadow(
                    c, &vis_preview, r, 0.0f, 0.0f, 6.0f, 0.5f,
                    dock_with_alpha(violet_orb, 0.24f * att));
                alg_canvas_fill_round_rect(c, &vis_preview, r, dock_with_alpha(violet_orb, 0.16f * att));
                const alg_rect sr{vis_preview.x + 0.75f, vis_preview.y + 0.75f,
                                  std::max(0.0f, vis_preview.w - 1.5f),
                                  std::max(0.0f, vis_preview.h - 1.5f)};
                alg_canvas_stroke_round_rect(c, &sr, 4.25f,
                                             dock_with_alpha(violet_orb, 0.88f * att), 1.5f);
                if (d->liquid.seam_h > 8.f) {
                    const float sx = d->liquid.seam_x;
                    const float sy = d->liquid.seam_y + 2.f;
                    const float sh = std::max(4.f, d->liquid.seam_h - 4.f);
                    const alg_rect bar{sx - 1.25f, sy, 2.5f, sh};
                    alg_canvas_draw_round_rect_shadow(
                        c, &bar, 1.25f, 0.0f, 0.0f, 5.0f, 0.5f,
                        dock_with_alpha(violet_orb, 0.45f * att));
                    alg_canvas_fill_round_rect(c, &bar, 1.25f, dock_with_alpha(violet_orb, 0.96f * att));
                    const alg_rect top_cap{sx - 3.0f, sy - 1.0f, 6.0f, 2.5f};
                    const alg_rect bot_cap{sx - 3.0f, sy + sh - 1.5f, 6.0f, 2.5f};
                    alg_canvas_fill_round_rect(c, &top_cap, 1.25f, dock_with_alpha(violet_orb, 0.96f * att));
                    alg_canvas_fill_round_rect(c, &bot_cap, 1.25f, dock_with_alpha(violet_orb, 0.96f * att));
                }
            }
        } else {
            const float r = 7.0f;
            alg_canvas_draw_round_rect_shadow(
                c, &vis_preview, r, 0.0f, 0.0f, 10.0f, 1.0f,
                dock_with_alpha(violet_orb, 0.34f * att));
            const alg_color top_fill = dock_with_alpha(
                dock_blend(preview_base, cyan_orb, 0.16f), 0.92f * att);
            const alg_color bot_fill = dock_with_alpha(
                dock_blend(preview_base, violet_orb, 0.14f), 0.72f * att);
            alg_canvas_fill_round_rect_gradient(c, &vis_preview, r, top_fill, bot_fill, 0);
            const alg_rect sr{vis_preview.x + 1.0f, vis_preview.y + 1.0f,
                              std::max(0.0f, vis_preview.w - 2.0f),
                              std::max(0.0f, vis_preview.h - 2.0f)};
            alg_canvas_stroke_round_rect(c, &sr, std::max(0.0f, r - 1.0f),
                                         dock_with_alpha(violet_orb, 0.94f * att), 2.0f);
            if (sr.w > 4.0f && sr.h > 4.0f) {
                const alg_rect hi{sr.x + 1.0f, sr.y + 1.0f, sr.w - 2.0f, sr.h - 2.0f};
                alg_canvas_stroke_round_rect(c, &hi, std::max(0.0f, r - 2.0f),
                                             alg_color{255, 255, 255, static_cast<uint8_t>(68.0f * att + 0.5f)},
                                             1.0f);
            }
        }
    }

    // 工具条带内重排时的跟随半透明悬浮胶囊（离带超过阈值前不拆窗）。
    if (is_toolbar_drag && !d->drag.foreign_host && d->liquid.has_cursor) {
        const float th = std::max(24.f, toolbar_height(d->drag.body));
        const float raw_w = alg_widget_style_number(d->drag.body, ALGUI_STYLE_DOCK_TOOLBAR_WIDTH, 160.f, ALG_STYLE_ANY_STATE);
        const float gw = std::clamp(raw_w * 0.42f, 112.f, 210.f);
        const float gx = std::clamp(d->liquid.cursor_x - std::min(d->drag.grab_offset_x, gw * 0.35f),
                                    d->tree.rect.x + 2.f,
                                    std::max(d->tree.rect.x + 2.f, d->tree.rect.x + d->tree.rect.w - gw - 2.f));
        const float gy = std::clamp(d->liquid.cursor_y - th * 0.5f,
                                    d->tree.rect.y + 1.f,
                                    std::max(d->tree.rect.y + 1.f, d->tree.rect.y + d->tree.rect.h - th - 2.f));
        const alg_rect ghost{gx, gy, gw, th};
        const alg_color bar_bg = alg_widget_style_color(d->drag.body, ALGUI_STYLE_BAR_BG, {37, 37, 39, 255}, ALG_STYLE_ANY_STATE);
        const bool dark_bar = algui::extras::is_dark_surface(bar_bg);
        alg_canvas_draw_round_rect_shadow(
            c, &ghost, 6.0f, 0.0f, 4.0f, 10.0f, 0.5f,
            alg_color{0, 0, 0, static_cast<uint8_t>(dark_bar ? 120u : 58u)});
        alg_canvas_fill_round_rect(c, &ghost, 6.0f, dock_with_alpha(bar_bg, 0.90f));
        const alg_rect gsr{ghost.x + 0.5f, ghost.y + 0.5f, ghost.w - 1.0f, ghost.h - 1.0f};
        alg_canvas_stroke_round_rect(c, &gsr, 5.5f, dock_with_alpha(violet_orb, 0.85f), 1.25f);
        // 悬浮胶囊左侧点阵手柄 + 工具条名称。
        const float dot_x = std::floor(ghost.x + 8.f);
        const float dot_y0 = std::floor(ghost.y + (ghost.h - 10.f) * 0.5f);
        for (int k = 0; k < 3; ++k) {
            const alg_rect d1{dot_x, dot_y0 + static_cast<float>(k) * 4.f, 2.f, 2.f};
            const alg_rect d2{dot_x + 4.f, dot_y0 + static_cast<float>(k) * 4.f, 2.f, 2.f};
            alg_canvas_fill_round_rect(c, &d1, 1.f, dock_with_alpha(violet_orb, 0.92f));
            alg_canvas_fill_round_rect(c, &d2, 1.f, dock_with_alpha(violet_orb, 0.92f));
        }
        if (const char* title = alg_widget_get_text(d->drag.body); title && title[0]) {
            alg_rect tr{ghost.x + 20.f, ghost.y, std::max(0.f, ghost.w - 28.f), ghost.h};
            alg_canvas_push_clip_rect(c, &tr);
            alg_canvas_draw_text(c, host, title, &tr, caption_ink(host, true), ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
            alg_canvas_pop_clip(c);
        }
    }

    // 绘制停靠方向选择器背景。
    const float comp = dock_clamp(d->liquid.compass.value, 0.55f, 1.0f);
    if (!is_toolbar_drag) {
        alg_rect inner_union{};
        bool has_inner = false;
        for (int side = ALGUI_DOCK_CENTER; side <= ALGUI_DOCK_BOTTOM; ++side) {
            alg_rect r{};
            if (!guide(*d, side, false, r)) continue;
            if (!has_inner) {
                inner_union = r;
                has_inner = true;
            } else {
                const float x0 = std::min(inner_union.x, r.x);
                const float y0 = std::min(inner_union.y, r.y);
                const float x1 = std::max(inner_union.x + inner_union.w, r.x + r.w);
                const float y1 = std::max(inner_union.y + inner_union.h, r.y + r.h);
                inner_union = {x0, y0, x1 - x0, y1 - y0};
            }
        }
        if (has_inner && inner_union.w > 10.0f && inner_union.h > 10.0f) {
            const float pad = 7.0f;
            const alg_rect plate{inner_union.x - pad, inner_union.y - pad,
                                 inner_union.w + pad * 2.0f, inner_union.h + pad * 2.0f};
            const float pr = 12.0f;
            alg_canvas_draw_round_rect_shadow(
                c, &plate, pr, 0.0f, 4.0f, 12.0f, 0.0f,
                alg_color{0, 0, 0, static_cast<uint8_t>(68.0f * comp + 0.5f)});
            alg_canvas_push_clip_round_rect(c, &plate, pr);
            const alg_layer_filter_desc frost = make_dock_backdrop_filter(8.0f);
            alg_canvas_push_filter_layer(c, &plate, &frost);
            alg_canvas_pop_layer(c);
            alg_canvas_fill_round_rect(c, &plate, pr, dock_with_alpha(guide_bg, 0.68f * comp));
            alg_canvas_pop_clip(c);
            const alg_rect pr_s{plate.x + 0.5f, plate.y + 0.5f,
                                std::max(0.0f, plate.w - 1.0f), std::max(0.0f, plate.h - 1.0f)};
            alg_canvas_stroke_round_rect(c, &pr_s, pr, dock_with_alpha(violet_orb, 0.36f * comp), 1.0f);
        }
    }

    // 仅面板拖动时显示吸附动画，工具条使用较窄的边框。
    if (!is_toolbar_preview && has_vis_preview && att > 0.05f && d->liquid.has_cursor) {
        const float ax = d->liquid.cursor_x;
        const float ay = d->liquid.cursor_y;
        const float pcx = vis_preview.x + vis_preview.w * 0.5f;
        const float pcy = vis_preview.y + vis_preview.h * 0.5f;
        const float vx = pcx - ax;
        const float vy = pcy - ay;
        const float dist = std::hypot(vx, vy);

        float x1 = ax, y1 = ay, x2 = ax, y2 = ay;
        if (dist > 4.0f) {
            const float ux = vx / dist;
            const float uy = vy / dist;
            const float sep = std::clamp(dist * 0.42f, 24.0f, 44.0f) * (1.0f - 0.14f * att);
            x1 = ax;
            y1 = ay;
            x2 = ax + ux * sep;
            y2 = ay + uy * sep;

            if (dist > sep + 18.0f) {
                const float end_d = std::min(dist * 0.72f, sep + 56.0f);
                const alg_path_cmd tether[2] = {
                    {ALG_PATH_MOVE_TO, x2, y2, 0.0f, 0.0f, 0.0f, 0.0f},
                    {ALG_PATH_LINE_TO, ax + ux * end_d, ay + uy * end_d, 0.0f, 0.0f, 0.0f, 0.0f},
                };
                alg_path_stroke_desc sd{};
                sd.struct_size = sizeof(sd);
                sd.width = 2.0f;
                sd.cap = ALG_CAP_ROUND;
                sd.glow_sigma = 3.2f;
                alg_canvas_stroke_path(c, tether, 2, dock_with_alpha(bridge_orb, 0.48f * att), &sd);
            }
        } else {
            x1 = ax - 15.0f * att;
            y1 = ay;
            x2 = ax + 15.0f * att;
            y2 = ay;
        }

        const float pad = 34.0f;
        const float lx0 = std::max(d->tree.rect.x, std::min(x1, x2) - pad);
        const float ly0 = std::max(d->tree.rect.y, std::min(y1, y2) - pad);
        const float lx1 = std::min(d->tree.rect.x + d->tree.rect.w, std::max(x1, x2) + pad);
        const float ly1 = std::min(d->tree.rect.y + d->tree.rect.h, std::max(y1, y2) + pad);
        if (lx1 > lx0 + 4.0f && ly1 > ly0 + 4.0f) {
            const alg_rect lb{lx0, ly0, lx1 - lx0, ly1 - ly0};

            // 绘制吸附标记的外层光晕。
            const alg_layer_filter_desc bloom = make_dock_blur_filter(9.0f, 0.56f * att);
            alg_canvas_push_filter_layer(c, &lb, &bloom);
            const float gr1 = 19.0f * att;
            const float gr2 = 21.0f * att;
            const alg_rect g1{x1 - gr1, y1 - gr1, gr1 * 2.0f, gr1 * 2.0f};
            const alg_rect g2{x2 - gr2, y2 - gr2, gr2 * 2.0f, gr2 * 2.0f};
            alg_canvas_fill_ellipse(c, &g1, cyan_orb);
            alg_canvas_fill_ellipse(c, &g2, violet_orb);
            alg_canvas_pop_layer(c);

            // 先模糊，再按透明度阈值合并相邻标记。
            const alg_layer_filter_desc gooey = make_dock_gooey_filter(6.2f, 0.88f * att);
            alg_canvas_push_filter_layer(c, &lb, &gooey);
            const float r1 = 13.5f * att;
            const float r2 = 15.5f * att;
            const float rm = 10.5f * att;
            const alg_rect o1{x1 - r1, y1 - r1, r1 * 2.0f, r1 * 2.0f};
            const alg_rect o2{x2 - r2, y2 - r2, r2 * 2.0f, r2 * 2.0f};
            const float mx = (x1 + x2) * 0.5f;
            const float my = (y1 + y2) * 0.5f;
            const alg_rect om{mx - rm, my - rm, rm * 2.0f, rm * 2.0f};
            alg_canvas_fill_ellipse(c, &o1, cyan_orb);
            alg_canvas_fill_ellipse(c, &o2, violet_orb);
            alg_canvas_fill_ellipse(c, &om, bridge_orb);
            const float pair_dist = std::hypot(x2 - x1, y2 - y1);
            if (pair_dist > 28.0f) {
                const float rs = 8.8f * att;
                const alg_rect q1{dock_lerp(x1, x2, 0.28f) - rs, dock_lerp(y1, y2, 0.28f) - rs, rs * 2.0f, rs * 2.0f};
                const alg_rect q2{dock_lerp(x1, x2, 0.72f) - rs, dock_lerp(y1, y2, 0.72f) - rs, rs * 2.0f, rs * 2.0f};
                alg_canvas_fill_ellipse(c, &q1, dock_blend(cyan_orb, bridge_orb, 0.5f));
                alg_canvas_fill_ellipse(c, &q2, dock_blend(bridge_orb, violet_orb, 0.5f));
            }
            alg_canvas_pop_layer(c);

            // 绘制边缘高光。
            const alg_color glint{255, 255, 255, static_cast<uint8_t>(135.0f * att + 0.5f)};
            const alg_rect gl1{x1 - r1 * 0.42f, y1 - r1 * 0.46f, 5.2f * att, 3.2f * att};
            const alg_rect gl2{x2 - r2 * 0.42f, y2 - r2 * 0.46f, 5.8f * att, 3.5f * att};
            alg_canvas_fill_ellipse(c, &gl1, glint);
            alg_canvas_fill_ellipse(c, &gl2, glint);
        }
    }

    // 内/外停靠方向指示靶。
    for (bool outer : {false, true}) {
        for (int side = ALGUI_DOCK_CENTER; side <= ALGUI_DOCK_BOTTOM; ++side) {
            alg_rect r{};
            if (!guide(*d, side, outer, r)) continue;
            const bool hot = d->drag.side == side && d->drag.outer == outer;
            const alg_color hot_ink{255, 255, 255, 255};
            if (outer || hot) {
                alg_canvas_draw_round_rect_shadow(
                    c, &r, 6.0f, 0.0f, 2.0f, hot ? 8.0f : 5.0f, 0.0f,
                    hot ? dock_with_alpha(violet_orb, 0.52f) : alg_color{0, 0, 0, 56});
            }
            alg_canvas_fill_round_rect(c, &r, 6.0f, hot ? violet_orb : guide_bg);
            alg_canvas_stroke_round_rect(c, &r, 6.0f, violet_orb, hot ? 1.6f : 1.0f);
            const alg_color ink = hot ? hot_ink : violet_orb;
            const float x = r.x + r.w * 0.5f, y = r.y + r.h * 0.5f, a = r.w * 0.23f;
            if (side == ALGUI_DOCK_CENTER) {
                alg_rect tab{x - a, y - a, 2.0f * a, 2.0f * a};
                alg_canvas_stroke_rect(c, &tab, ink, 1.5f);
            } else {
                const float dx = side == ALGUI_DOCK_LEFT ? -1.f : side == ALGUI_DOCK_RIGHT ? 1.f : 0.f;
                const float dy = side == ALGUI_DOCK_TOP ? -1.f : side == ALGUI_DOCK_BOTTOM ? 1.f : 0.f;
                const alg_point arrow[] = {{x + a * dx, y + a * dy},
                                           {x - a * dx + a * dy, y - a * dy - a * dx},
                                           {x - a * dx - a * dy, y - a * dy + a * dx}};
                alg_canvas_fill_polygon(c, arrow, 3, ink);
            }
        }
    }
    return 1;
}

} // namespace algui::dock_detail
