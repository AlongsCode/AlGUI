#include "micro_common.hpp"

namespace micro {
namespace {

inline float fmin2(float a, float b) { return a < b ? a : b; }
inline float fmax2(float a, float b) { return a > b ? a : b; }

inline alg_color track_col(const Theme& th) {
    return th.dark ? rgba(255, 255, 255, 22) : rgba(15, 23, 42, 18);
}

inline alg_color panel_col(const Theme& th) {
    return th.dark ? rgba(28, 34, 48, 240) : rgba(255, 255, 255, 248);
}

inline alg_color border_col(const Theme& th) {
    return th.dark ? rgba(255, 255, 255, 36) : rgba(15, 23, 42, 32);
}

inline void draw_line(alg_canvas* cv, float x0, float y0, float x1, float y1,
                      alg_color col, float w, float glow = 0.0f) {
    algui::PathBuilder p;
    p.move_to(x0, y0).line_to(x1, y1);
    stroke_path_ex(cv, p, col, w, -1.0f, 1.0f, glow);
}

inline void draw_circle(alg_canvas* cv, float cx, float cy, float r, alg_color col) {
    if (r <= 0.2f) return;
    const alg_rect rc{cx - r, cy - r, r * 2.0f, r * 2.0f};
    alg_canvas_fill_ellipse(cv, &rc, col);
}

inline void draw_check(alg_canvas* cv, float cx, float cy, float sz,
                       alg_color col, float w, float trim_e = 1.0f) {
    algui::PathBuilder p;
    p.move_to(cx - sz * 0.48f, cy + sz * 0.02f)
     .line_to(cx - sz * 0.12f, cy + sz * 0.38f)
     .line_to(cx + sz * 0.52f, cy - sz * 0.36f);
    stroke_path_ex(cv, p, col, w, 0.0f, clampf(trim_e, 0.0f, 1.0f));
}

inline void draw_chevron(alg_canvas* cv, float cx, float cy, float sz,
                         float angle_deg, alg_color col, float w) {
    alg_canvas_push_rotation(cv, angle_deg, cx, cy);
    algui::PathBuilder p;
    p.move_to(cx - sz * 0.32f, cy - sz * 0.55f)
     .line_to(cx + sz * 0.34f, cy)
     .line_to(cx - sz * 0.32f, cy + sz * 0.55f);
    stroke_path_ex(cv, p, col, w);
    alg_canvas_pop_rotation(cv);
}

inline void push_card(std::vector<Card>& out, int32_t id,
                      const char* zh, const char* en, const char* hint,
                      void (*on_init)(Card&),
                      void (*on_click)(Card&, float, float),
                      void (*on_hover)(Card&, bool, float, float),
                      void (*on_tick)(Card&, float, float),
                      void (*on_paint)(alg_canvas*, alg_widget, const Card&,
                                       const alg_rect&, const Theme&, float)) {
    Card c{};
    c.id = id;
    c.set_id = 2;
    c.zh = zh;
    c.en = en;
    c.hint = hint;
    c.on_init = on_init;
    c.on_click = on_click;
    c.on_hover = on_hover;
    c.on_tick = on_tick;
    c.on_paint = on_paint;
    out.push_back(c);
}

// ============================================================================
// 30. 蠕虫分段 Worm Segmented
// ============================================================================
void c30_init(Card& c) {
    c.input_width = [](float w) { return fmax2(1.f, fmin2(w - 20.f, 150.f)); };
    c.seg = 0;
    alg_spring_init(&c.s1, 0.0f, 0.18f, 0.72f);
    alg_spring_init(&c.s2, 0.0f, 0.36f, 0.78f);
}
void click_three_tabs(Card& c, float nx, float /*ny*/) {
    c.seg = segment_at(nx, 3);
    alg_spring_set_target(&c.s1, static_cast<float>(c.seg));
    alg_spring_set_target(&c.s2, static_cast<float>(c.seg));
}
void c30_paint(alg_canvas* cv, alg_widget owner, const Card& c,
               const alg_rect& s, const Theme& th, float /*time_s*/) {
    const float pad = 3.0f;
    const float w = c.input_width(s.w) + pad * 2.0f;
    const float h = 34.0f;
    const float x = s.x + (s.w - w) * 0.5f;
    const float y = s.y + (s.h - h) * 0.5f;
    const alg_rect track{x, y, w, h};
    alg_canvas_fill_round_rect(cv, &track, h * 0.5f, track_col(th));
    alg_canvas_stroke_round_rect(cv, &track, h * 0.5f, border_col(th), 1.0f);

    const float seg_w = (w - pad * 2.0f) / 3.0f;
    const float lo = clampf(fmin2(c.s1.value, c.s2.value), -0.15f, 2.15f);
    const float hi = clampf(fmax2(c.s1.value, c.s2.value), -0.15f, 2.15f);
    const float stretch = clampf(hi - lo, 0.0f, 2.0f);
    const float py = pad + stretch * 1.8f;
    const alg_rect pill{x + pad + lo * seg_w, y + py, (hi - lo + 1.0f) * seg_w, h - py * 2.0f};
    alg_canvas_draw_round_rect_shadow(cv, &pill, pill.h * 0.5f, 0.0f, 3.0f, 6.0f, 0.0f,
                                      rgba(56, 189, 248, 95));
    alg_canvas_fill_round_rect_gradient(cv, &pill, pill.h * 0.5f,
                                        rgba(56, 189, 248, 255), rgba(99, 102, 241, 255), 1);

    static const char* const kLabels[3] = {"日", "周", "月"};
    const float mid_pos = (lo + hi) * 0.5f;
    for (int32_t i = 0; i < 3; ++i) {
        const float active = clampf(1.0f - std::fabs(mid_pos - static_cast<float>(i)) * 1.4f, 0.0f, 1.0f);
        const alg_rect tr{x + pad + static_cast<float>(i) * seg_w, y, seg_w, h};
        alg_canvas_draw_text_sized(cv, owner, kLabels[i], &tr,
                                   lerp_color(th.subtext, rgba(255, 255, 255, 255), active),
                                   ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 11.5f);
    }
}

// ============================================================================
// 31. 液态导航 Gooey Tab
// ============================================================================
void c31_init(Card& c) {
    c.input_width = [](float w) { return fmax2(1.f, fmin2(w - 14.f, 156.f)); };
    c.seg = 1;
    alg_spring_init(&c.s1, 1.0f, 0.34f, 0.64f);
    alg_spring_init(&c.s2, 1.0f, 0.50f, 0.74f);
}
void c31_paint(alg_canvas* cv, alg_widget owner, const Card& c,
               const alg_rect& s, const Theme& th, float /*time_s*/) {
    const float w = c.input_width(s.w);
    const float h = 42.0f;
    const float x = s.x + (s.w - w) * 0.5f;
    const float y = s.y + (s.h - h) * 0.5f + 4.0f;
    const alg_rect bar{x, y, w, h};
    alg_canvas_fill_round_rect(cv, &bar, 16.0f, panel_col(th));
    alg_canvas_stroke_round_rect(cv, &bar, 16.0f, border_col(th), 1.0f);

    const float step = w / 3.0f;
    const float cy = y + h * 0.5f;
    const alg_rect gb{x - 10.0f, y - 16.0f, w + 20.0f, h + 28.0f};
    const alg_layer_filter_desc gf = make_gooey_filter(4.6f);
    alg_canvas_push_filter_layer(cv, &gb, &gf);
    const alg_color blob_c = rgba(124, 92, 255, 255);
    for (int32_t i = 0; i < 3; ++i) {
        draw_circle(cv, x + step * (static_cast<float>(i) + 0.5f), cy + 15.5f, 3.8f, blob_c);
    }
    const float mx1 = x + step * (clampf(c.s1.value, -0.2f, 2.2f) + 0.5f);
    const float mx2 = x + step * (clampf(c.s2.value, -0.2f, 2.2f) + 0.5f);
    const alg_rect active_blob{mx1 - 20.0f, cy - 15.0f, 40.0f, 28.0f};
    alg_canvas_fill_round_rect(cv, &active_blob, 14.0f, blob_c);
    draw_circle(cv, mx2, cy - 1.0f, 12.0f, blob_c);
    alg_canvas_pop_layer(cv);

    static const char* const kTabs[3] = {"主页", "发现", "我的"};
    for (int32_t i = 0; i < 3; ++i) {
        const float tx = x + step * (static_cast<float>(i) + 0.5f);
        const float act = clampf(1.0f - std::fabs(c.s1.value - static_cast<float>(i)) * 1.3f, 0.0f, 1.0f);
        const alg_rect tr{tx - step * 0.5f, y - act * 1.5f, step, h};
        alg_canvas_draw_text_sized(cv, owner, kTabs[i], &tr,
                                   lerp_color(th.subtext, rgba(255, 255, 255, 255), act),
                                   ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 10.5f);
    }
}

// ============================================================================
// 32. 磁吸 Dock Mac Dock
// ============================================================================
void c32_init(Card& c) {
    c.input_width = [](float w) { return fmax2(1.f, fmin2(w - 36.f, 138.f)); };
    c.seg = 2;
    alg_spring_init(&c.s1, 0.5f, 0.16f, 0.85f);
    alg_spring_init(&c.s2, 0.0f, 0.24f, 0.78f);
    alg_spring_init(&c.s3, 0.0f, 0.26f, 0.45f);
}
void c32_hover(Card& c, bool enter, float nx, float /*ny*/) {
    alg_spring_set_target(&c.s2, enter ? 1.0f : 0.0f);
    if (enter) alg_spring_set_target(&c.s1, nx);
}
void c32_click(Card& c, float nx, float /*ny*/) {
    c.seg = static_cast<int32_t>(std::round(nx * 4.0f));
    alg_spring_set_target(&c.s1, static_cast<float>(c.seg) / 4.0f);
    alg_spring_impulse(&c.s3, 12.0f);
}
void c32_paint(alg_canvas* cv, alg_widget /*owner*/, const Card& c,
               const alg_rect& s, const Theme& th, float time_s) {
    const float dock_w = c.input_width(s.w) + 22.0f;
    const float dock_h = 34.0f;
    const float dx = s.x + (s.w - dock_w) * 0.5f;
    const float dy = s.y + s.h * 0.5f + 10.0f;
    const alg_rect shelf{dx, dy, dock_w, dock_h};
    alg_canvas_draw_round_rect_shadow(cv, &shelf, 12.0f, 0.0f, 4.0f, 10.0f, 0.0f,
                                      rgba(0, 0, 0, th.dark ? 90 : 32));
    alg_canvas_fill_round_rect(cv, &shelf, 12.0f,
                               th.dark ? rgba(255, 255, 255, 22) : rgba(255, 255, 255, 210));
    alg_canvas_stroke_round_rect(cv, &shelf, 12.0f, border_col(th), 1.0f);

    static const alg_color kIcons[5] = {
        rgba(56, 189, 248, 255), rgba(139, 92, 246, 255),
        rgba(251, 113, 133, 255), rgba(52, 211, 153, 255),
        rgba(251, 191, 36, 255)
    };
    const float hov = clampf(c.s2.value, 0.0f, 1.0f);
    const float focus_i = c.s1.value * 4.0f;
    const float base_sz = 20.0f;
    const float spacing = (dock_w - 22.0f) / 4.0f;
    for (int32_t i = 0; i < 5; ++i) {
        const float dist = static_cast<float>(i) - focus_i;
        const float wave = std::exp(-dist * dist * 0.85f);
        const float idle_w = 0.08f * (0.5f + 0.5f * std::sin(time_s * 2.2f + static_cast<float>(i) * 0.9f));
        const float scale = 1.0f + hov * 0.52f * wave + idle_w;
        const float sz = base_sz * scale;
        const float hop = (i == c.seg) ? fmax2(0.0f, c.s3.value * 10.0f) : 0.0f;
        const float ix = dx + 11.0f + static_cast<float>(i) * spacing + dist * hov * 2.2f;
        const float iy = dy + dock_h * 0.5f - (sz - base_sz) * 0.65f - hop - 2.0f;
        const alg_rect ir{ix - sz * 0.5f, iy - sz * 0.5f, sz, sz};
        alg_canvas_fill_round_rect_gradient(cv, &ir, sz * 0.28f, kIcons[i],
                                            lerp_color(kIcons[i], rgba(15, 23, 42, 255), 0.22f), 0);
        draw_circle(cv, ix, iy, sz * 0.2f, rgba(255, 255, 255, 210));
        if (i == c.seg) {
            draw_circle(cv, ix, dy + dock_h - 4.0f, 2.0f, th.accent);
        }
    }
}

// ============================================================================
// 33. 汉堡变叉 Hamburger X
// ============================================================================
void c33_init(Card& c) {
    alg_spring_init(&c.s1, 0.0f, 0.28f, 0.60f);
    alg_spring_init(&c.s2, 0.0f, 0.24f, 0.55f);
}
void c33_click(Card& c, float /*nx*/, float /*ny*/) {
    c.toggled = !c.toggled;
    alg_spring_set_target(&c.s1, c.toggled ? 1.0f : 0.0f);
    alg_spring_impulse(&c.s2, 8.0f);
}
void c33_paint(alg_canvas* cv, alg_widget owner, const Card& c,
               const alg_rect& s, const Theme& th, float /*time_s*/) {
    const float t = clampf(c.s1.value, -0.2f, 1.2f);
    const float tc = clampf(t, 0.0f, 1.0f);
    const float cx = s.x + s.w * 0.5f;
    const float cy = s.y + s.h * 0.5f - 6.0f;
    const float sc = fmax2(0.5f, 1.0f - clampf(c.s2.value, -0.2f, 0.2f) * 0.14f);
    alg_canvas_push_scale(cv, sc, sc, cx, cy);
    const alg_rect btn{cx - 26.0f, cy - 26.0f, 52.0f, 52.0f};
    const alg_color accent = lerp_color(rgba(56, 189, 248, 255), rgba(244, 63, 94, 255), tc);
    alg_canvas_draw_round_rect_shadow(cv, &btn, 14.0f, 0.0f, 4.0f, 8.0f, 0.0f, with_alpha(accent, 0.25f));
    alg_canvas_fill_round_rect(cv, &btn, 14.0f, panel_col(th));
    alg_canvas_stroke_round_rect(cv, &btn, 14.0f, lerp_color(border_col(th), accent, 0.4f + 0.5f * tc), 1.4f);

    const float half = 11.5f;
    const float dy = lerpf(7.5f, 0.0f, t);
    const alg_color line_c = lerp_color(th.text, accent, tc);
    alg_canvas_push_rotation(cv, 45.0f * t, cx, cy - dy);
    draw_line(cv, cx - half, cy - dy, cx + half, cy - dy, line_c, 3.0f);
    alg_canvas_pop_rotation(cv);

    const float mid_a = clampf(1.0f - tc * 1.9f, 0.0f, 1.0f);
    if (mid_a > 0.02f) {
        const float mh = half * mid_a;
        draw_line(cv, cx - mh + tc * 6.0f, cy, cx + mh + tc * 6.0f, cy, with_alpha(line_c, mid_a), 3.0f);
    }

    alg_canvas_push_rotation(cv, -45.0f * t, cx, cy + dy);
    draw_line(cv, cx - half, cy + dy, cx + half, cy + dy, line_c, 3.0f);
    alg_canvas_pop_rotation(cv);
    alg_canvas_pop_scale(cv);

    const alg_rect cap{s.x, cy + 31.0f, s.w, 16.0f};
    alg_canvas_draw_text_sized(cv, owner, c.toggled ? "CLOSE" : "MENU", &cap,
                               lerp_color(th.muted, accent, tc),
                               ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 9.5f);
}

// ============================================================================
// 34. 汉堡变箭头 Hamburger Arrow
// ============================================================================
void c34_init(Card& c) { alg_spring_init(&c.s1, 0.0f, 0.30f, 0.66f); }
void c34_click(Card& c, float /*nx*/, float /*ny*/) {
    c.toggled = !c.toggled;
    alg_spring_set_target(&c.s1, c.toggled ? 1.0f : 0.0f);
}
void c34_paint(alg_canvas* cv, alg_widget owner, const Card& c,
               const alg_rect& s, const Theme& th, float /*time_s*/) {
    const float t = clampf(c.s1.value, -0.15f, 1.15f);
    const float tc = clampf(t, 0.0f, 1.0f);
    const float cx = s.x + s.w * 0.5f;
    const float cy = s.y + s.h * 0.5f - 6.0f;
    const alg_rect btn{cx - 28.0f, cy - 23.0f, 56.0f, 46.0f};
    const alg_color ac = lerp_color(th.text, rgba(56, 189, 248, 255), tc);
    alg_canvas_fill_round_rect(cv, &btn, 14.0f, panel_col(th));
    alg_canvas_stroke_round_rect(cv, &btn, 14.0f,
                                 lerp_color(border_col(th), rgba(56, 189, 248, 220), tc), 1.4f);

    alg_canvas_push_rotation(cv, 180.0f * t, cx, cy);
    // Middle shaft
    draw_line(cv, cx - 11.0f, cy, cx + lerpf(11.0f, 10.0f, tc), cy, ac, 2.8f);
    // Top bar -> upper arrow wing (points right before 180deg flip -> left after flip)
    draw_line(cv, cx + lerpf(-11.0f, 2.0f, t), cy - lerpf(7.5f, 8.0f, t),
              cx + 11.0f, cy - lerpf(7.5f, 0.0f, t), ac, 2.8f);
    // Bottom bar -> lower arrow wing
    draw_line(cv, cx + lerpf(-11.0f, 2.0f, t), cy + lerpf(7.5f, 8.0f, t),
              cx + 11.0f, cy + lerpf(7.5f, 0.0f, t), ac, 2.8f);
    alg_canvas_pop_rotation(cv);

    const alg_rect cap{s.x, cy + 28.0f, s.w, 16.0f};
    alg_canvas_draw_text_sized(cv, owner, c.toggled ? "BACK" : "MENU", &cap,
                               lerp_color(th.muted, rgba(56, 189, 248, 255), tc),
                               ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 9.5f);
}

// ============================================================================
// 35. 扇形悬浮菜单 FAB Fan
// ============================================================================
void c35_init(Card& c) {
    alg_spring_init(&c.s1, 0.0f, 0.30f, 0.58f);
    alg_spring_init(&c.s2, 0.0f, 0.38f, 0.56f);
}
void c35_click(Card& c, float /*nx*/, float /*ny*/) {
    c.toggled = !c.toggled;
    alg_spring_set_target(&c.s1, c.toggled ? 1.0f : 0.0f);
    alg_spring_set_target(&c.s2, c.toggled ? 1.0f : 0.0f);
}
void c35_paint(alg_canvas* cv, alg_widget /*owner*/, const Card& c,
               const alg_rect& s, const Theme& th, float /*time_s*/) {
    const float t1 = clampf(c.s1.value, 0.0f, 1.25f);
    const float t2 = clampf(c.s2.value, 0.0f, 1.25f);
    const float bx = s.x + s.w * 0.5f - 28.0f;
    const float by = s.y + s.h * 0.5f + 22.0f;
    const float rad = 52.0f;

    // Guide arc (visible softly even at idle)
    const alg_rect arc_r{bx - rad, by - rad, rad * 2.0f, rad * 2.0f};
    algui::PathBuilder arc_p;
    arc_p.arc_to(arc_r, -100.0f, 100.0f);
    const float dash[2] = {3.0f, 4.0f};
    stroke_path_ex(cv, arc_p, with_alpha(th.muted, 0.25f + 0.35f * clampf(t1, 0.0f, 1.0f)),
                   1.2f, -1.0f, 1.0f, 0.0f, dash, 2, 0.0f);

    static const alg_color kSat[4] = {
        rgba(56, 189, 248, 255), rgba(168, 85, 247, 255),
        rgba(244, 63, 94, 255), rgba(16, 185, 129, 255)
    };
    for (int32_t i = 0; i < 4; ++i) {
        const float deg = -96.0f + static_cast<float>(i) * 31.0f;
        const float ang = deg * (kPi / 180.0f);
        const float st = (i < 2) ? t1 : t2;
        const float dist = rad * st;
        const float sx = bx + std::cos(ang) * dist;
        const float sy = by + std::sin(ang) * dist;
        const float r = lerpf(4.0f, 10.5f, clampf(st, 0.0f, 1.0f));
        if (st > 0.04f) {
            draw_circle(cv, sx, sy, r, with_alpha(kSat[i], clampf(st * 1.4f, 0.0f, 1.0f)));
            draw_circle(cv, sx, sy, r * 0.34f, rgba(255, 255, 255, 220));
        } else {
            draw_circle(cv, bx + std::cos(ang) * rad, by + std::sin(ang) * rad, 3.0f,
                        with_alpha(kSat[i], 0.45f));
        }
    }

    const alg_rect fab{bx - 16.0f, by - 16.0f, 32.0f, 32.0f};
    alg_canvas_draw_round_rect_shadow(cv, &fab, 16.0f, 0.0f, 4.0f, 8.0f, 0.0f, rgba(99, 102, 241, 110));
    alg_canvas_fill_round_rect_gradient(cv, &fab, 16.0f,
                                        rgba(99, 102, 241, 255), rgba(168, 85, 247, 255), 1);
    alg_canvas_push_rotation(cv, 45.0f * clampf(c.s1.value, 0.0f, 1.2f), bx, by);
    draw_line(cv, bx - 6.5f, by, bx + 6.5f, by, rgba(255, 255, 255, 255), 2.4f);
    draw_line(cv, bx, by - 6.5f, bx, by + 6.5f, rgba(255, 255, 255, 255), 2.4f);
    alg_canvas_pop_rotation(cv);
}

// ============================================================================
// 36. 径向轮盘 Radial Pie
// ============================================================================
void c36_init(Card& c) {
    c.input_width = c.input_height = [](float) { return 96.f; };
    c.seg = 0;
    alg_spring_init(&c.s1, 1.0f, 0.30f, 0.62f);
    alg_spring_init(&c.s2, 1.0f, 0.24f, 0.56f);
}
int32_t sector_at(float nx, float ny) {
    const float dx = nx - 0.5f;
    const float dy = ny - 0.5f;
    constexpr float hub = 15.f / 96.f;
    if (dx * dx + dy * dy <= hub * hub) return -1;
    return dy >= 0.f ? (dx >= 0.f ? 0 : 1) : (dx < 0.f ? 2 : 3);
}
void c36_hover(Card& c, bool enter, float nx, float ny) {
    if (!enter) return;
    const int32_t hit = sector_at(nx, ny);
    if (hit >= 0 && hit != c.seg) {
        c.seg = hit;
        alg_spring_snap(&c.s2, 0.0f);
        alg_spring_set_target(&c.s2, 1.0f);
    }
}
void c36_click(Card& c, float nx, float ny) {
    const int32_t hit = sector_at(nx, ny);
    c.seg = hit >= 0 ? hit : (c.seg + 1) % 4;
    alg_spring_impulse(&c.s1, 3.2f);
    alg_spring_snap(&c.s2, 0.0f);
    alg_spring_set_target(&c.s2, 1.0f);
}
void c36_paint(alg_canvas* cv, alg_widget owner, const Card& c,
               const alg_rect& s, const Theme& th, float /*time_s*/) {
    const float cx = s.x + s.w * 0.5f;
    const float cy = s.y + s.h * 0.5f;
    const float pulse = clampf(c.s1.value, 0.7f, 1.2f);
    const float pop_k = clampf(c.s2.value, 0.0f, 1.3f);
    const float r_out = 36.0f * pulse;
    const float r_in = 15.0f;

    static const alg_color kCols[4] = {
        rgba(56, 189, 248, 255), rgba(139, 92, 246, 255),
        rgba(52, 211, 153, 255), rgba(251, 113, 133, 255)
    };
    for (int32_t i = 0; i < 4; ++i) {
        const bool active = (i == c.seg);
        const float start = static_cast<float>(i) * 90.0f + 4.0f;
        const float sweep = 82.0f;
        const float mid_rad = (start + sweep * 0.5f) * (kPi / 180.0f);
        const float pop = active ? (5.5f * pop_k) : 0.0f;
        const float ox = cx + std::cos(mid_rad) * pop;
        const float oy = cy + std::sin(mid_rad) * pop;
        const float ro = r_out + (active ? (2.5f * pop_k) : 0.0f);
        const alg_rect rc{ox - ro, oy - ro, ro * 2.0f, ro * 2.0f};
        alg_canvas_fill_ring_sector(cv, &rc, r_in, start, sweep,
                                    with_alpha(kCols[i], active ? 0.96f : 0.42f));
    }

    draw_circle(cv, cx, cy, r_in - 1.5f, panel_col(th));
    const alg_rect hub{cx - r_in, cy - r_in, r_in * 2.0f, r_in * 2.0f};
    alg_canvas_stroke_round_rect(cv, &hub, r_in, with_alpha(kCols[c.seg], 0.8f), 1.5f);
    char buf[8];
    std::snprintf(buf, sizeof(buf), "0%d", c.seg + 1);
    alg_canvas_draw_text_sized(cv, owner, buf, &hub, th.text,
                               ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 10.0f);
}

// ============================================================================
// 37. 下划线滑轨 Slide Underline
// ============================================================================
void c37_init(Card& c) {
    c.input_width = [](float w) { return fmax2(1.f, fmin2(w - 12.f, 162.f)); };
    c.seg = 0;
    alg_spring_init(&c.s1, 0.0f, 0.17f, 0.72f);
    alg_spring_init(&c.s2, 0.0f, 0.34f, 0.76f);
}
void c37_click(Card& c, float nx, float /*ny*/) {
    c.seg = segment_at(nx, 4);
    alg_spring_set_target(&c.s1, static_cast<float>(c.seg));
    alg_spring_set_target(&c.s2, static_cast<float>(c.seg));
}
void c37_paint(alg_canvas* cv, alg_widget owner, const Card& c,
               const alg_rect& s, const Theme& th, float /*time_s*/) {
    const float w = c.input_width(s.w);
    const float x = s.x + (s.w - w) * 0.5f;
    const float y = s.y + s.h * 0.5f - 14.0f;
    const float tab_w = w * 0.25f;

    draw_line(cv, x, y + 28.0f, x + w, y + 28.0f, border_col(th), 1.2f);
    const float lo = clampf(fmin2(c.s1.value, c.s2.value), -0.1f, 3.1f);
    const float hi = clampf(fmax2(c.s1.value, c.s2.value), -0.1f, 3.1f);
    const float bar_x = x + lo * tab_w + 5.0f;
    const float bar_w = (hi - lo + 1.0f) * tab_w - 10.0f;
    const alg_rect line_r{bar_x, y + 26.0f, fmax2(12.0f, bar_w), 3.6f};
    alg_canvas_draw_round_rect_shadow(cv, &line_r, 2.0f, 0.0f, 2.0f, 6.0f, 0.0f,
                                      rgba(56, 189, 248, 120));
    alg_canvas_fill_round_rect_gradient(cv, &line_r, 1.8f,
                                        rgba(56, 189, 248, 255), rgba(168, 85, 247, 255), 1);

    static const char* const kTabs[4] = {"概览", "代码", "日志", "设置"};
    for (int32_t i = 0; i < 4; ++i) {
        const float act = clampf(1.0f - std::fabs(c.s1.value - static_cast<float>(i)) * 1.4f, 0.0f, 1.0f);
        const alg_rect tr{x + static_cast<float>(i) * tab_w, y - act * 2.0f, tab_w, 24.0f};
        alg_canvas_draw_text_sized(cv, owner, kTabs[i], &tr,
                                   lerp_color(th.muted, th.text, act),
                                   ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 10.5f);
    }
}

// ============================================================================
// 38. 面包屑胶囊 Pill Breadcrumb
// ============================================================================
void c38_init(Card& c) { alg_spring_init(&c.s1, 0.0f, 0.30f, 0.68f); }
void c38_click(Card& c, float /*nx*/, float /*ny*/) {
    c.toggled = !c.toggled;
    alg_spring_set_target(&c.s1, c.toggled ? 1.0f : 0.0f);
}
void c38_paint(alg_canvas* cv, alg_widget owner, const Card& c,
               const alg_rect& s, const Theme& th, float /*time_s*/) {
    const float t = clampf(c.s1.value, 0.0f, 1.0f);
    const float h = 24.0f;
    const float cy = s.y + s.h * 0.5f;
    const float w0 = 38.0f;
    const float w1 = lerpf(24.0f, 44.0f, t);
    const float w2 = 42.0f;
    const float gap = 14.0f;
    const float total = w0 + w1 + w2 + gap * 2.0f;
    float px = s.x + (s.w - total) * 0.5f;

    const alg_rect r0{px, cy - h * 0.5f, w0, h};
    alg_canvas_fill_round_rect(cv, &r0, h * 0.5f, track_col(th));
    alg_canvas_draw_text_sized(cv, owner, "Home", &r0, th.subtext,
                               ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 9.5f);
    px += w0;
    draw_chevron(cv, px + gap * 0.5f, cy, 5.5f, 0.0f, th.muted, 1.4f);
    px += gap;

    const alg_rect r1{px, cy - h * 0.5f, w1, h};
    alg_canvas_fill_round_rect(cv, &r1, h * 0.5f,
                               lerp_color(track_col(th), rgba(99, 102, 241, 55), t));
    alg_canvas_stroke_round_rect(cv, &r1, h * 0.5f,
                                 lerp_color(border_col(th), rgba(129, 140, 248, 160), t), 1.0f);
    alg_canvas_draw_text_sized(cv, owner, t > 0.45f ? "Nav" : "...", &r1,
                               lerp_color(th.muted, th.text, t),
                               ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 9.5f);
    px += w1;
    draw_chevron(cv, px + gap * 0.5f, cy, 5.5f, 0.0f, th.muted, 1.4f);
    px += gap;

    const alg_rect r2{px, cy - h * 0.5f, w2, h};
    alg_canvas_fill_round_rect_gradient(cv, &r2, h * 0.5f,
                                        rgba(56, 189, 248, 255), rgba(99, 102, 241, 255), 1);
    alg_canvas_draw_text_sized(cv, owner, "Pill", &r2, rgba(255, 255, 255, 255),
                               ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 9.5f);
}

// ============================================================================
// 39. 弹性分页点 Dot Pagination
// ============================================================================
constexpr float page_tray_width = 112.f;
constexpr float page_gap = 6.f;

// The active dot expands, shifting all five hit targets along the tray.
std::array<alg_rect, 5> page_dots(float position, float cx, float cy) {
    std::array<alg_rect, 5> dots{};
    float width = 4.f * page_gap;
    for (int i = 0; i < 5; ++i) {
        const float d = position - static_cast<float>(i);
        dots[i].w = 7.f + 20.f * std::exp(-d * d * 2.8f);
        width += dots[i].w;
    }
    float x = cx - width * .5f;
    for (auto& dot : dots) {
        dot = {x, cy - 3.8f, dot.w, 7.6f};
        x += dot.w + page_gap;
    }
    return dots;
}

void c39_init(Card& c) {
    c.input_width = [](float) { return page_tray_width; };
    c.seg = 1;
    alg_spring_init(&c.s1, 1.0f, 0.28f, 0.62f);
}
void c39_click(Card& c, float nx, float /*ny*/) {
    const auto dots = page_dots(c.s1.value, 0.f, 0.f);
    const float x = (nx - .5f) * page_tray_width;
    c.seg = 0;
    while (c.seg < 4 && x >= dots[c.seg + 1].x - page_gap * .5f) ++c.seg;
    alg_spring_set_target(&c.s1, static_cast<float>(c.seg));
}
void c39_paint(alg_canvas* cv, alg_widget /*owner*/, const Card& c,
               const alg_rect& s, const Theme& th, float /*time_s*/) {
    const float cx = s.x + s.w * 0.5f;
    const float cy = s.y + s.h * 0.5f + 8.0f;

    // Mini page strip above
    const alg_rect mini{cx - 46.0f, cy - 36.0f, 92.0f, 20.0f};
    alg_canvas_fill_round_rect(cv, &mini, 6.0f, track_col(th));
    const float prog = clampf(c.s1.value / 4.0f, 0.0f, 1.0f);
    const alg_rect bar{mini.x + 6.0f + prog * 54.0f, mini.y + 6.0f, 26.0f, 8.0f};
    alg_canvas_fill_round_rect(cv, &bar, 4.0f, with_alpha(th.accent, 0.75f));

    // Pill backdrop
    const alg_rect tray{cx - page_tray_width * .5f, cy - 12.f, page_tray_width, 24.f};
    alg_canvas_fill_round_rect(cv, &tray, 12.0f, panel_col(th));
    alg_canvas_stroke_round_rect(cv, &tray, 12.0f, border_col(th), 1.0f);

    const auto dots = page_dots(c.s1.value, cx, cy);
    for (int32_t i = 0; i < 5; ++i) {
        const float d = std::fabs(c.s1.value - static_cast<float>(i));
        const float act = clampf(1.0f - d * 1.1f, 0.0f, 1.0f);
        const alg_rect& dr = dots[i];
        if (act > 0.35f) {
            alg_canvas_fill_round_rect_gradient(cv, &dr, 3.8f,
                                                rgba(56, 189, 248, 255), rgba(99, 102, 241, 255), 1);
        } else {
            alg_canvas_fill_round_rect(cv, &dr, 3.8f,
                                       lerp_color(with_alpha(th.muted, 0.45f), th.accent, act));
        }
    }
}

// ============================================================================
// 40. 步骤进度条 Stepper Track
// ============================================================================
void c40_init(Card& c) {
    c.input_width = [](float w) { return fmax2(1.f, fmin2(w - 30.f, 138.f)); };
    c.seg = 2;
    alg_spring_init(&c.s1, 2.0f, 0.34f, 0.70f);
}
void c40_click(Card& c, float nx, float /*ny*/) {
    c.seg = static_cast<int32_t>(std::lround(nx * 3.f));
    alg_spring_set_target(&c.s1, static_cast<float>(c.seg));
}
void c40_paint(alg_canvas* cv, alg_widget owner, const Card& c,
               const alg_rect& s, const Theme& th, float time_s) {
    const float w = c.input_width(s.w);
    const float x0 = s.x + (s.w - w) * 0.5f;
    const float cy = s.y + s.h * 0.5f;
    const float step = w / 3.0f;
    const float cur = clampf(c.s1.value, 0.0f, 3.0f);

    const alg_rect rail{x0, cy - 2.0f, w, 4.0f};
    alg_canvas_fill_round_rect(cv, &rail, 2.0f, track_col(th));
    if (cur > 0.01f) {
        const alg_rect fill{x0, cy - 2.0f, w * (cur / 3.0f), 4.0f};
        alg_canvas_fill_round_rect_gradient(cv, &fill, 2.0f,
                                            rgba(16, 185, 129, 255), rgba(56, 189, 248, 255), 1);
    }

    for (int32_t i = 0; i < 4; ++i) {
        const float nx = x0 + static_cast<float>(i) * step;
        const bool done = (static_cast<float>(i) < cur - 0.15f);
        const bool active = (i == c.seg);
        if (active) {
            const float pulse = 13.5f + 2.2f * std::sin(time_s * 3.8f);
            draw_circle(cv, nx, cy, pulse, rgba(56, 189, 248, 52));
        }
        const float r = active ? 10.5f : 9.0f;
        const alg_color bg = done ? rgba(16, 185, 129, 255)
                           : (active ? rgba(56, 189, 248, 255) : panel_col(th));
        draw_circle(cv, nx, cy, r, bg);
        if (!done && !active) {
            const alg_rect br{nx - r, cy - r, r * 2.0f, r * 2.0f};
            alg_canvas_stroke_round_rect(cv, &br, r, border_col(th), 1.4f);
        }
        if (done) {
            draw_check(cv, nx, cy, 9.0f, rgba(255, 255, 255, 255), 2.0f);
        } else {
            char num[4];
            std::snprintf(num, sizeof(num), "%d", i + 1);
            const alg_rect nr{nx - 9.0f, cy - 9.0f, 18.0f, 18.0f};
            alg_canvas_draw_text_sized(cv, owner, num, &nr,
                                       active ? rgba(255, 255, 255, 255) : th.muted,
                                       ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 9.5f);
        }
    }
}

// ============================================================================
// 41. 抽屉边缘拉出 Drawer Pull
// ============================================================================
void c41_init(Card& c) {
    c.toggled = true;
    alg_spring_init(&c.s1, 1.0f, 0.32f, 0.72f);
}
void c41_click(Card& c, float /*nx*/, float /*ny*/) {
    c.toggled = !c.toggled;
    alg_spring_set_target(&c.s1, c.toggled ? 1.0f : 0.0f);
}
void c41_paint(alg_canvas* cv, alg_widget /*owner*/, const Card& c,
               const alg_rect& s, const Theme& th, float /*time_s*/) {
    const float t = clampf(c.s1.value, 0.0f, 1.05f);
    const float tc = clampf(t, 0.0f, 1.0f);
    const float fw = fmin2(s.w - 18.0f, 148.0f);
    const float fh = 84.0f;
    const alg_rect frame{s.x + (s.w - fw) * 0.5f, s.y + (s.h - fh) * 0.5f, fw, fh};

    alg_canvas_fill_round_rect(cv, &frame, 10.0f, track_col(th));
    alg_canvas_push_clip_round_rect(cv, &frame, 10.0f);

    // Main content skeleton
    const float shift = tc * 16.0f;
    const alg_rect card1{frame.x + 14.0f + shift, frame.y + 12.0f, fw - 28.0f, 22.0f};
    const alg_rect card2{frame.x + 14.0f + shift, frame.y + 42.0f, fw - 44.0f, 30.0f};
    alg_canvas_fill_round_rect(cv, &card1, 5.0f, with_alpha(th.muted, 0.22f));
    alg_canvas_fill_round_rect(cv, &card2, 5.0f, with_alpha(th.muted, 0.16f));
    if (tc > 0.01f) {
        alg_canvas_fill_rect(cv, &frame, rgba(0, 0, 0, static_cast<uint8_t>(tc * 75.0f)));
    }

    // Sliding drawer
    const float dw = fw * 0.52f;
    const float dx = frame.x - dw + dw * t;
    const alg_rect drawer{dx, frame.y, dw, fh};
    alg_canvas_draw_round_rect_shadow(cv, &drawer, 4.0f, 4.0f, 0.0f, 10.0f, 0.0f, rgba(0, 0, 0, 95));
    alg_canvas_fill_rect(cv, &drawer, panel_col(th));
    static const alg_color kRows[3] = {
        rgba(56, 189, 248, 220), rgba(139, 92, 246, 160), rgba(52, 211, 153, 160)
    };
    for (int32_t i = 0; i < 3; ++i) {
        const float rx = dx + 10.0f - (1.0f - tc) * static_cast<float>(i + 1) * 8.0f;
        const float ry = frame.y + 15.0f + static_cast<float>(i) * 20.0f;
        draw_circle(cv, rx + 4.0f, ry + 5.0f, 3.5f, kRows[i]);
        const alg_rect lb{rx + 12.0f, ry + 2.0f, dw - 28.0f - static_cast<float>(i) * 5.0f, 6.0f};
        alg_canvas_fill_round_rect(cv, &lb, 3.0f, i == 0 ? with_alpha(th.text, 0.72f) : with_alpha(th.muted, 0.4f));
    }

    // Edge pull tab
    const alg_rect tab{dx + dw - 2.0f, frame.y + fh * 0.5f - 14.0f, 8.0f, 28.0f};
    alg_canvas_fill_round_rect(cv, &tab, 4.0f, lerp_color(th.accent, rgba(168, 85, 247, 255), tc));
    alg_canvas_pop_clip(cv);
    alg_canvas_stroke_round_rect(cv, &frame, 10.0f, border_col(th), 1.1f);
}

// ============================================================================
// 42. 底部面板拉条 Sheet Handle
// ============================================================================
void c42_init(Card& c) {
    alg_spring_init(&c.s1, 0.52f, 0.30f, 0.64f);
    alg_spring_init(&c.s2, 0.0f, 0.24f, 0.70f);
}
void c42_hover(Card& c, bool enter, float /*nx*/, float /*ny*/) {
    alg_spring_set_target(&c.s2, enter ? 1.0f : 0.0f);
}
void c42_click(Card& c, float /*nx*/, float /*ny*/) {
    c.toggled = !c.toggled;
    alg_spring_set_target(&c.s1, c.toggled ? 0.88f : 0.34f);
}
void c42_paint(alg_canvas* cv, alg_widget /*owner*/, const Card& c,
               const alg_rect& s, const Theme& th, float /*time_s*/) {
    const float t = clampf(c.s1.value, 0.15f, 1.0f);
    const float hov = clampf(c.s2.value, 0.0f, 1.0f);
    const float fw = fmin2(s.w - 26.0f, 132.0f);
    const float fh = 86.0f;
    const alg_rect frame{s.x + (s.w - fw) * 0.5f, s.y + (s.h - fh) * 0.5f, fw, fh};

    alg_canvas_fill_round_rect(cv, &frame, 11.0f, track_col(th));
    alg_canvas_push_clip_round_rect(cv, &frame, 11.0f);
    const alg_rect top_bar{frame.x + 14.0f, frame.y + 10.0f, fw - 28.0f, 10.0f};
    alg_canvas_fill_round_rect(cv, &top_bar, 5.0f, with_alpha(th.muted, 0.28f));

    const float sh = fh * (0.28f + 0.54f * t);
    const float sy = frame.y + fh - sh;
    const alg_rect sheet{frame.x, sy, fw, sh + 10.0f};
    alg_canvas_draw_round_rect_shadow(cv, &sheet, 12.0f, 0.0f, -3.0f, 8.0f, 0.0f, rgba(0, 0, 0, 80));
    alg_canvas_fill_round_rect(cv, &sheet, 12.0f, panel_col(th));
    alg_canvas_stroke_round_rect(cv, &sheet, 12.0f, border_col(th), 1.0f);

    // Morphing grab bar -> chevron
    const float bend = (t > 0.65f ? 3.5f : -2.2f * hov);
    const float gx = frame.x + fw * 0.5f;
    const float gy = sy + 9.0f;
    algui::PathBuilder gp;
    gp.move_to(gx - 15.0f, gy).line_to(gx, gy + bend).line_to(gx + 15.0f, gy);
    stroke_path_ex(cv, gp, lerp_color(th.muted, th.accent, fmax2(hov, t * 0.6f)), 3.0f);

    // Action rows inside sheet
    const alg_rect row1{frame.x + 12.0f, sy + 22.0f, fw - 24.0f, 14.0f};
    const alg_rect row2{frame.x + 12.0f, sy + 42.0f, fw - 40.0f, 12.0f};
    alg_canvas_fill_round_rect(cv, &row1, 5.0f, with_alpha(th.accent, 0.25f));
    alg_canvas_fill_round_rect(cv, &row2, 5.0f, track_col(th));

    alg_canvas_pop_clip(cv);
    alg_canvas_stroke_round_rect(cv, &frame, 11.0f, border_col(th), 1.1f);
}

// ============================================================================
// 43. 命令面板呼出 Command Trigger
// ============================================================================
void c43_init(Card& c) {
    c.toggled = true;
    alg_spring_init(&c.s1, 1.0f, 0.28f, 0.66f);
}
void c43_click(Card& c, float /*nx*/, float /*ny*/) {
    c.toggled = !c.toggled;
    alg_spring_set_target(&c.s1, c.toggled ? 1.0f : 0.0f);
}
void c43_paint(alg_canvas* cv, alg_widget owner, const Card& c,
               const alg_rect& s, const Theme& th, float time_s) {
    const float t = clampf(c.s1.value, 0.0f, 1.05f);
    const float tc = clampf(t, 0.0f, 1.0f);
    const float w = lerpf(116.0f, fmin2(s.w - 14.0f, 156.0f), t);
    const float h = lerpf(32.0f, 84.0f, t);
    const alg_rect box{s.x + (s.w - w) * 0.5f, s.y + (s.h - h) * 0.5f, w, h};

    alg_canvas_draw_round_rect_shadow(cv, &box, 10.0f, 0.0f, 5.0f, 12.0f, 0.0f,
                                      rgba(0, 0, 0, th.dark ? 110 : 38));
    alg_canvas_fill_round_rect(cv, &box, 10.0f, panel_col(th));
    alg_canvas_stroke_round_rect(cv, &box, 10.0f,
                                 lerp_color(border_col(th), rgba(99, 102, 241, 210), tc), 1.3f);

    alg_canvas_push_clip_round_rect(cv, &box, 10.0f);
    const alg_rect top_txt{box.x + 10.0f, box.y + 4.0f, box.w - 44.0f, 24.0f};
    alg_canvas_draw_text_sized(cv, owner, tc > 0.5f ? "> Run task" : "Search...", &top_txt,
                               lerp_color(th.muted, th.text, tc),
                               ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 10.0f);
    // Caret blink when open
    if (tc > 0.7f && std::sin(time_s * 6.0f) > 0.0f) {
        draw_line(cv, box.x + 68.0f, box.y + 10.0f, box.x + 68.0f, box.y + 22.0f,
                  rgba(99, 102, 241, 255), 1.6f);
    }
    // Keycap badge
    const alg_rect kbd{box.x + box.w - 34.0f, box.y + 7.0f, 26.0f, 18.0f};
    alg_canvas_fill_round_rect(cv, &kbd, 5.0f, track_col(th));
    alg_canvas_stroke_round_rect(cv, &kbd, 5.0f, border_col(th), 0.9f);
    alg_canvas_draw_text_sized(cv, owner, "⌘K", &kbd, th.subtext,
                               ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 8.5f);

    if (tc > 0.15f) {
        const float op = clampf((tc - 0.15f) / 0.85f, 0.0f, 1.0f);
        draw_line(cv, box.x + 6.0f, box.y + 31.0f, box.x + box.w - 6.0f, box.y + 31.0f,
                  with_alpha(border_col(th), op), 1.0f);
        const alg_rect r1{box.x + 7.0f, box.y + 36.0f, box.w - 14.0f, 19.0f};
        alg_canvas_fill_round_rect(cv, &r1, 5.0f, with_alpha(rgba(99, 102, 241, 255), 0.24f * op));
        alg_canvas_draw_text_sized(cv, owner, "  Theme Switch", &r1, with_alpha(th.text, op),
                                   ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 9.5f);
        const alg_rect r2{box.x + 7.0f, box.y + 59.0f, box.w - 14.0f, 18.0f};
        alg_canvas_draw_text_sized(cv, owner, "  Open Settings", &r2, with_alpha(th.subtext, op),
                                   ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 9.5f);
    }
    alg_canvas_pop_clip(cv);
}

// ============================================================================
// 44. 弹性侧栏项 Elastic Sidebar
// ============================================================================
void c44_init(Card& c) {
    c.input_height = [](float) { return 72.f; };
    c.seg = 1;
    alg_spring_init(&c.s1, 1.0f, 0.18f, 0.72f);
    alg_spring_init(&c.s2, 1.0f, 0.36f, 0.78f);
}
void c44_click(Card& c, float /*nx*/, float ny) {
    c.seg = segment_at(ny, 3);
    alg_spring_set_target(&c.s1, static_cast<float>(c.seg));
    alg_spring_set_target(&c.s2, static_cast<float>(c.seg));
}
void c44_paint(alg_canvas* cv, alg_widget owner, const Card& c,
               const alg_rect& s, const Theme& th, float /*time_s*/) {
    const float w = fmin2(s.w - 28.0f, 126.0f);
    const float h = c.input_height(s.h) + 12.0f;
    const float x = s.x + (s.w - w) * 0.5f;
    const float y = s.y + (s.h - h) * 0.5f;
    const alg_rect panel{x, y, w, h};
    alg_canvas_fill_round_rect(cv, &panel, 10.0f, panel_col(th));
    alg_canvas_stroke_round_rect(cv, &panel, 10.0f, border_col(th), 1.0f);

    const float row_h = (h - 12.0f) / 3.0f;
    const float lo = clampf(fmin2(c.s1.value, c.s2.value), -0.1f, 2.1f);
    const float hi = clampf(fmax2(c.s1.value, c.s2.value), -0.1f, 2.1f);

    const alg_rect hl{x + 8.0f, y + 6.0f + c.s1.value * row_h, w - 16.0f, row_h - 2.0f};
    alg_canvas_fill_round_rect(cv, &hl, 6.0f, rgba(99, 102, 241, th.dark ? 54 : 34));

    const alg_rect ribbon{x + 4.0f, y + 10.0f + lo * row_h, 3.6f, (hi - lo) * row_h + row_h - 10.0f};
    alg_canvas_fill_round_rect_gradient(cv, &ribbon, 1.8f,
                                        rgba(56, 189, 248, 255), rgba(139, 92, 246, 255), 0);

    static const char* const kItems[3] = {"仪表盘", "组件库", "主题色"};
    for (int32_t i = 0; i < 3; ++i) {
        const float act = clampf(1.0f - std::fabs(c.s1.value - static_cast<float>(i)) * 1.4f, 0.0f, 1.0f);
        const float ry = y + 6.0f + static_cast<float>(i) * row_h;
        draw_circle(cv, x + 19.0f + act * 3.0f, ry + (row_h - 2.0f) * 0.5f, 3.2f,
                    lerp_color(th.muted, rgba(99, 102, 241, 255), act));
        const alg_rect tr{x + 28.0f + act * 3.0f, ry, w - 36.0f, row_h - 2.0f};
        alg_canvas_draw_text_sized(cv, owner, kItems[i], &tr,
                                   lerp_color(th.subtext, th.text, act),
                                   ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 10.0f);
    }
}

// ============================================================================
// 45. 分割条手柄 Split Handle
// ============================================================================
void c45_init(Card& c) {
    c.input_width = [](float w) { return fmax2(1.f, fmin2(w - 16.f, 150.f)); };
    c.on_drag = [](Card& card, float nx) { alg_spring_snap(&card.s1, clampf(nx, .22f, .78f)); };
    c.seg = 0;
    alg_spring_init(&c.s1, 0.50f, 0.30f, 0.64f);
    alg_spring_init(&c.s2, 0.0f, 0.22f, 0.72f);
}
void c45_hover(Card& c, bool enter, float /*nx*/, float /*ny*/) {
    alg_spring_set_target(&c.s2, enter ? 1.0f : 0.0f);
}
void c45_click(Card& c, float nx, float /*ny*/) {
    alg_spring_set_target(&c.s1, clampf(nx, .22f, .78f));
}
void c45_paint(alg_canvas* cv, alg_widget /*owner*/, const Card& c,
               const alg_rect& s, const Theme& th, float /*time_s*/) {
    const float fw = c.input_width(s.w);
    const float fh = 82.0f;
    const alg_rect frame{s.x + (s.w - fw) * 0.5f, s.y + (s.h - fh) * 0.5f, fw, fh};
    const float ratio = clampf(c.s1.value, 0.22f, 0.78f);
    const float hov = clampf(c.s2.value, 0.0f, 1.0f);
    const float split_x = frame.x + fw * ratio;

    alg_canvas_fill_round_rect(cv, &frame, 10.0f, panel_col(th));
    const alg_rect left_p{frame.x + 6.0f, frame.y + 6.0f, fmax2(12.0f, split_x - frame.x - 12.0f), fh - 12.0f};
    const alg_rect right_p{split_x + 6.0f, frame.y + 6.0f, fmax2(12.0f, frame.x + fw - split_x - 12.0f), fh - 12.0f};
    alg_canvas_fill_round_rect(cv, &left_p, 6.0f, track_col(th));
    alg_canvas_fill_round_rect(cv, &right_p, 6.0f, rgba(56, 189, 248, th.dark ? 28 : 22));

    // Content lines inside panes
    const alg_rect l1{left_p.x + 6.0f, left_p.y + 10.0f, left_p.w * 0.65f, 5.0f};
    const alg_rect l2{left_p.x + 6.0f, left_p.y + 22.0f, left_p.w * 0.48f, 5.0f};
    alg_canvas_fill_round_rect(cv, &l1, 2.5f, with_alpha(th.muted, 0.4f));
    alg_canvas_fill_round_rect(cv, &l2, 2.5f, with_alpha(th.muted, 0.28f));

    // Divider line & expanding grip pill
    const alg_color grip_c = lerp_color(th.muted, rgba(56, 189, 248, 255), 0.4f + 0.6f * hov);
    draw_line(cv, split_x, frame.y + 6.0f, split_x, frame.y + fh - 6.0f, with_alpha(grip_c, 0.45f), 1.4f);
    const float gw = lerpf(5.0f, 9.0f, hov);
    const float gh = lerpf(24.0f, 34.0f, hov);
    const alg_rect pill{split_x - gw * 0.5f, frame.y + (fh - gh) * 0.5f, gw, gh};
    alg_canvas_fill_round_rect(cv, &pill, gw * 0.5f, grip_c);
    for (int32_t i = -1; i <= 1; ++i) {
        draw_circle(cv, split_x, frame.y + fh * 0.5f + static_cast<float>(i) * 5.0f, 1.3f,
                    rgba(255, 255, 255, 230));
    }
    if (hov > 0.1f) {
        draw_chevron(cv, split_x - 10.0f, frame.y + fh * 0.5f, 4.5f, 180.0f, with_alpha(grip_c, hov), 1.5f);
        draw_chevron(cv, split_x + 10.0f, frame.y + fh * 0.5f, 4.5f, 0.0f, with_alpha(grip_c, hov), 1.5f);
    }
    alg_canvas_stroke_round_rect(cv, &frame, 10.0f, border_col(th), 1.1f);
}

// ============================================================================
// 46. 滚动进度环 Scroll Ring
// ============================================================================
void c46_init(Card& c) {
    c.seg = 1;
    alg_spring_init(&c.s1, 0.68f, 0.36f, 0.72f);
}
void c46_click(Card& c, float /*nx*/, float /*ny*/) {
    static const float kVals[4] = {0.32f, 0.68f, 1.0f, 0.15f};
    c.seg = (c.seg + 1) % 4;
    alg_spring_set_target(&c.s1, kVals[c.seg]);
}
void c46_paint(alg_canvas* cv, alg_widget owner, const Card& c,
               const alg_rect& s, const Theme& th, float /*time_s*/) {
    const float p = clampf(c.s1.value, 0.0f, 1.0f);
    const float cx = s.x + s.w * 0.5f;
    const float cy = s.y + s.h * 0.5f;

    // Mini scrolled document preview on left
    const alg_rect doc{cx - 64.0f, cy - 34.0f, 54.0f, 68.0f};
    alg_canvas_fill_round_rect(cv, &doc, 8.0f, panel_col(th));
    alg_canvas_push_clip_round_rect(cv, &doc, 8.0f);
    const float scroll_y = p * 34.0f;
    for (int32_t i = 0; i < 8; ++i) {
        const float lw = (i % 3 == 2) ? 24.0f : 36.0f;
        const alg_rect ln{doc.x + 8.0f, doc.y + 10.0f + static_cast<float>(i) * 11.0f - scroll_y, lw, 4.5f};
        alg_canvas_fill_round_rect(cv, &ln, 2.2f, with_alpha(th.muted, i == 0 ? 0.55f : 0.3f));
    }
    alg_canvas_pop_clip(cv);
    alg_canvas_stroke_round_rect(cv, &doc, 8.0f, border_col(th), 1.0f);

    // Progress ring on right
    const float rx = cx + 32.0f;
    const float ro = 27.0f;
    const float ri = 21.0f;
    const alg_rect ring{rx - ro, cy - ro, ro * 2.0f, ro * 2.0f};
    draw_circle(cv, rx, cy, ro, panel_col(th));
    alg_canvas_fill_ring_sector(cv, &ring, ri, 0.0f, 360.0f, track_col(th));
    const alg_color arc_c = lerp_color(rgba(56, 189, 248, 255), rgba(16, 185, 129, 255), p);
    if (p > 0.01f) {
        alg_canvas_fill_ring_sector(cv, &ring, ri, -90.0f, 360.0f * p, arc_c);
    }
    if (p >= 0.97f) {
        draw_check(cv, rx, cy, 14.0f, rgba(16, 185, 129, 255), 2.4f);
    } else {
        char buf[8];
        std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int32_t>(p * 100.0f + 0.5f));
        alg_canvas_draw_text_sized(cv, owner, buf, &ring, th.text,
                                   ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 10.5f);
    }
}

// ============================================================================
// 47. 返回顶部火箭 Top Rocket
// ============================================================================
void c47_init(Card& c) {
    alg_spring_init(&c.s1, 0.0f, 0.36f, 0.72f);
    alg_spring_init(&c.s2, 0.0f, 0.22f, 0.70f);
}
void c47_hover(Card& c, bool enter, float /*nx*/, float /*ny*/) {
    alg_spring_set_target(&c.s2, enter ? 1.0f : 0.0f);
}
void c47_click(Card& c, float /*nx*/, float /*ny*/) {
    c.f1 = 1.0f;
    alg_spring_snap(&c.s1, 0.0f);
    alg_spring_set_target(&c.s1, 1.0f);
}
void c47_tick(Card& c, float dt_ms, float /*time_s*/) {
    if (c.f1 > 0.0f) {
        c.f1 -= dt_ms * 0.0014f;
        if (c.f1 <= 0.0f) {
            c.f1 = 0.0f;
            alg_spring_snap(&c.s1, -0.85f);
            alg_spring_set_target(&c.s1, 0.0f);
        }
    }
}
void c47_paint(alg_canvas* cv, alg_widget /*owner*/, const Card& c,
               const alg_rect& s, const Theme& th, float time_s) {
    const float cx = s.x + s.w * 0.5f;
    const float cy = s.y + s.h * 0.5f;
    const float r = 30.0f;
    const alg_rect btn{cx - r, cy - r, r * 2.0f, r * 2.0f};
    const float hov = clampf(c.s2.value, 0.0f, 1.0f);
    const float launch = c.s1.value;

    alg_canvas_draw_round_rect_shadow(cv, &btn, r, 0.0f, 5.0f, 10.0f, 0.0f,
                                      rgba(99, 102, 241, th.dark ? 110 : 55));
    alg_canvas_fill_round_rect_gradient(cv, &btn, r,
                                        rgba(30, 41, 72, 255), rgba(67, 56, 202, 255), 0);
    alg_canvas_stroke_round_rect(cv, &btn, r, rgba(129, 140, 248, 175), 1.4f);

    alg_canvas_push_clip_round_rect(cv, &btn, r);
    const float shake = (hov > 0.1f || c.f1 > 0.0f) ? std::sin(time_s * 42.0f) * (1.2f * hov + 1.4f * c.f1) : 0.0f;
    const float ry = cy - launch * 64.0f - hov * 3.0f;
    const float rx = cx + shake;

    // Flame
    const float fl = 7.0f + 4.5f * std::sin(time_s * 24.0f) + 12.0f * clampf(c.f1 + hov * 0.4f, 0.0f, 1.0f);
    const alg_point flame[3] = {{rx - 4.5f, ry + 11.0f}, {rx + 4.5f, ry + 11.0f}, {rx, ry + 11.0f + fl}};
    alg_canvas_fill_polygon(cv, flame, 3, rgba(251, 146, 60, 240));
    const alg_point core[3] = {{rx - 2.3f, ry + 11.0f}, {rx + 2.3f, ry + 11.0f}, {rx, ry + 11.0f + fl * 0.58f}};
    alg_canvas_fill_polygon(cv, core, 3, rgba(254, 240, 138, 255));

    // Fins
    const alg_point lfin[3] = {{rx - 6.0f, ry + 3.0f}, {rx - 12.0f, ry + 12.0f}, {rx - 5.0f, ry + 11.0f}};
    const alg_point rfin[3] = {{rx + 6.0f, ry + 3.0f}, {rx + 12.0f, ry + 12.0f}, {rx + 5.0f, ry + 11.0f}};
    alg_canvas_fill_polygon(cv, lfin, 3, rgba(244, 63, 94, 255));
    alg_canvas_fill_polygon(cv, rfin, 3, rgba(244, 63, 94, 255));

    // Rocket fuselage
    algui::PathBuilder body;
    body.move_to(rx, ry - 15.0f)
        .quad_to(rx + 8.5f, ry - 4.0f, rx + 6.5f, ry + 11.0f)
        .line_to(rx - 6.5f, ry + 11.0f)
        .quad_to(rx - 8.5f, ry - 4.0f, rx, ry - 15.0f)
        .close();
    body.fill(cv, rgba(248, 250, 252, 255));
    draw_circle(cv, rx, ry - 2.0f, 3.3f, rgba(56, 189, 248, 255));
    alg_canvas_pop_clip(cv);
}

// ============================================================================
// 48. 标签关闭顺移 Tab Shift
// ============================================================================
void c48_init(Card& c) {
    c.counter = 0;
    alg_spring_init(&c.s1, 0.0f, 0.30f, 0.68f);
}
void c48_click(Card& c, float /*nx*/, float /*ny*/) {
    c.counter = (c.counter + 1) % 5;
    alg_spring_snap(&c.s1, 1.0f);
    alg_spring_set_target(&c.s1, 0.0f);
}
void c48_paint(alg_canvas* cv, alg_widget owner, const Card& c,
               const alg_rect& s, const Theme& th, float /*time_s*/) {
    const float w = fmin2(s.w - 14.0f, 158.0f);
    const float h = 44.0f;
    const float x = s.x + (s.w - w) * 0.5f;
    const float y = s.y + (s.h - h) * 0.5f;
    const alg_rect strip{x, y, w, h};
    alg_canvas_fill_round_rect(cv, &strip, 10.0f, track_col(th));
    alg_canvas_push_clip_round_rect(cv, &strip, 10.0f);

    static const char* const kNames[5] = {"App", "UI.h", "Net", "Core", "Test"};
    static const alg_color kDots[5] = {
        rgba(56, 189, 248, 255), rgba(168, 85, 247, 255),
        rgba(52, 211, 153, 255), rgba(251, 191, 36, 255),
        rgba(244, 63, 94, 255)
    };
    const float t = clampf(c.s1.value, 0.0f, 1.0f);
    const float tw = (w - 12.0f) / 3.0f;

    // Closing ghost tab shrinking out on left
    if (t > 0.04f) {
        const int32_t prev_idx = (c.counter + 4) % 5;
        const float cw = (tw - 4.0f) * t;
        const alg_rect cr{x + 6.0f, y + 7.0f + (1.0f - t) * 4.0f, cw, 30.0f * t};
        alg_canvas_fill_round_rect(cv, &cr, 7.0f, with_alpha(panel_col(th), t * 0.7f));
        draw_circle(cv, cr.x + 8.0f * t, cr.y + cr.h * 0.5f, 2.6f * t, with_alpha(kDots[prev_idx], t));
    }

    // Active 3 tabs sliding smoothly left into slots
    for (int32_t i = 0; i < 3; ++i) {
        const int32_t idx = (c.counter + i) % 5;
        const float tx = x + 6.0f + (static_cast<float>(i) + t) * tw;
        const alg_rect tr{tx, y + 7.0f, tw - 4.0f, 30.0f};
        const bool active = (i == 0);
        alg_canvas_fill_round_rect(cv, &tr, 7.0f, active ? panel_col(th) : with_alpha(panel_col(th), 0.45f));
        if (active) {
            alg_canvas_stroke_round_rect(cv, &tr, 7.0f, with_alpha(kDots[idx], 0.7f), 1.1f);
        }
        draw_circle(cv, tr.x + 7.5f, tr.y + tr.h * 0.5f, 2.8f, kDots[idx]);
        const alg_rect lr{tr.x + 12.0f, tr.y, tr.w - (active ? 22.0f : 14.0f), tr.h};
        alg_canvas_draw_text_sized(cv, owner, kNames[idx], &lr,
                                   active ? th.text : th.subtext,
                                   ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 8.8f);
        if (active) {
            const float xx = tr.x + tr.w - 7.0f;
            const float xy = tr.y + tr.h * 0.5f;
            draw_line(cv, xx - 2.4f, xy - 2.4f, xx + 2.4f, xy + 2.4f, th.muted, 1.3f);
            draw_line(cv, xx + 2.4f, xy - 2.4f, xx - 2.4f, xy + 2.4f, th.muted, 1.3f);
        }
    }
    alg_canvas_pop_clip(cv);
    alg_canvas_stroke_round_rect(cv, &strip, 10.0f, border_col(th), 1.0f);
}

// ============================================================================
// 49. 气泡菜单弹出 Popover Pop
// ============================================================================
void c49_init(Card& c) {
    c.toggled = true;
    alg_spring_init(&c.s1, 1.0f, 0.26f, 0.56f);
}
void c49_click(Card& c, float /*nx*/, float /*ny*/) {
    c.toggled = !c.toggled;
    alg_spring_set_target(&c.s1, c.toggled ? 1.0f : 0.0f);
}
void c49_paint(alg_canvas* cv, alg_widget owner, const Card& c,
               const alg_rect& s, const Theme& th, float /*time_s*/) {
    const float cx = s.x + s.w * 0.5f;
    const float by = s.y + s.h * 0.5f + 26.0f;
    const alg_rect btn{cx - 38.0f, by - 12.0f, 76.0f, 24.0f};
    alg_canvas_fill_round_rect(cv, &btn, 12.0f,
                               lerp_color(track_col(th), rgba(99, 102, 241, 220), clampf(c.s1.value, 0.0f, 1.0f)));
    alg_canvas_stroke_round_rect(cv, &btn, 12.0f, border_col(th), 1.0f);
    alg_canvas_draw_text_sized(cv, owner, "选项 ▾", &btn,
                               lerp_color(th.text, rgba(255, 255, 255, 255), clampf(c.s1.value, 0.0f, 1.0f)),
                               ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 9.5f);

    const float sc = clampf(c.s1.value, 0.0f, 1.18f);
    const float op = clampf(c.s1.value, 0.0f, 1.0f);
    if (op > 0.04f) {
        const float pivot_y = by - 16.0f;
        alg_canvas_push_opacity(cv, op, nullptr);
        alg_canvas_push_scale(cv, fmax2(0.15f, sc), fmax2(0.15f, sc), cx, pivot_y);
        const alg_rect pop{cx - 56.0f, pivot_y - 54.0f, 112.0f, 48.0f};
        alg_canvas_draw_round_rect_shadow(cv, &pop, 9.0f, 0.0f, 5.0f, 10.0f, 0.0f, rgba(0, 0, 0, 90));
        alg_canvas_fill_round_rect(cv, &pop, 9.0f, panel_col(th));
        alg_canvas_stroke_round_rect(cv, &pop, 9.0f, border_col(th), 1.1f);
        const alg_point beak[3] = {{cx - 6.0f, pop.y + pop.h - 1.0f}, {cx + 6.0f, pop.y + pop.h - 1.0f}, {cx, pivot_y}};
        alg_canvas_fill_polygon(cv, beak, 3, panel_col(th));

        static const alg_color kD[2] = {rgba(56, 189, 248, 255), rgba(244, 63, 94, 255)};
        static const char* const kL[2] = {"复制链接", "移至归档"};
        for (int32_t i = 0; i < 2; ++i) {
            const alg_rect row{pop.x + 6.0f, pop.y + 5.0f + static_cast<float>(i) * 20.0f, pop.w - 12.0f, 18.0f};
            if (i == 0) alg_canvas_fill_round_rect(cv, &row, 5.0f, rgba(56, 189, 248, 34));
            draw_circle(cv, row.x + 8.0f, row.y + 9.0f, 3.0f, kD[i]);
            const alg_rect tr{row.x + 16.0f, row.y, row.w - 18.0f, row.h};
            alg_canvas_draw_text_sized(cv, owner, kL[i], &tr, i == 0 ? th.text : th.subtext,
                                       ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 9.0f);
        }
        alg_canvas_pop_scale(cv);
        alg_canvas_pop_layer(cv);
    }
}

// ============================================================================
// 50. 轮播卡片窥视 Carousel Peek
// ============================================================================
constexpr float carousel_step = 56.f;
constexpr float carousel_dot_step = 10.f;
constexpr float carousel_dot_y = 30.f;

void c50_init(Card& c) {
    c.input_width = [](float) { return 2.f * carousel_step; };
    c.input_height = [](float) { return 96.f; };
    c.counter = 0;
    alg_spring_init(&c.s1, 0.0f, 0.34f, 0.72f);
}
void c50_click(Card& c, float nx, float ny) {
    const float dx = (nx - .5f) * 2.f * carousel_step;
    const float dy = (ny - .5f) * 96.f;
    if (std::fabs(dy - carousel_dot_y) < 8.f && std::fabs(dx) <= 1.5f * carousel_dot_step) {
        const int32_t page = segment_at(.5f + dx / (3.f * carousel_dot_step), 3);
        const int32_t active = ((c.counter % 3) + 3) % 3;
        c.counter += (page - active + 4) % 3 - 1;
    } else {
        c.counter += dx < -36.f ? -1 : 1;
    }
    alg_spring_set_target(&c.s1, static_cast<float>(c.counter));
}
void c50_paint(alg_canvas* cv, alg_widget owner, const Card& c,
               const alg_rect& s, const Theme& th, float /*time_s*/) {
    const float cx = s.x + s.w * 0.5f;
    const float cy = s.y + s.h * 0.5f - 6.0f;
    static const alg_color kC0[3] = {
        rgba(56, 189, 248, 255), rgba(139, 92, 246, 255), rgba(244, 63, 94, 255)
    };
    static const alg_color kC1[3] = {
        rgba(37, 99, 235, 255), rgba(217, 70, 239, 255), rgba(251, 146, 60, 255)
    };

    const alg_rect clip_r{s.x + 6.0f, s.y + 4.0f, s.w - 12.0f, s.h - 8.0f};
    alg_canvas_push_clip_rect(cv, &clip_r);

    // Draw side cards first, center card last
    int32_t order[3] = {0, 1, 2};
    float diffs[3];
    for (int32_t i = 0; i < 3; ++i) {
        float d = std::fmod(static_cast<float>(i) - c.s1.value, 3.0f);
        while (d > 1.5f) d -= 3.0f;
        while (d < -1.5f) d += 3.0f;
        diffs[i] = d;
    }
    if (std::fabs(diffs[order[0]]) < std::fabs(diffs[order[1]])) std::swap(order[0], order[1]);
    if (std::fabs(diffs[order[1]]) < std::fabs(diffs[order[2]])) std::swap(order[1], order[2]);
    if (std::fabs(diffs[order[0]]) < std::fabs(diffs[order[1]])) std::swap(order[0], order[1]);

    for (int32_t k = 0; k < 3; ++k) {
        const int32_t i = order[k];
        const float d = diffs[i];
        const float ad = std::fabs(d);
        const float sc = fmax2(0.65f, 1.0f - ad * 0.22f);
        const float op = clampf(1.0f - ad * 0.38f, 0.25f, 1.0f);
        const float card_x = cx + d * carousel_step;
        const float cw = 72.0f * sc;
        const float ch = 52.0f * sc;

        alg_canvas_push_opacity(cv, op, nullptr);
        alg_transform_3d tf{};
        tf.struct_size = sizeof(tf);
        tf.cx = card_x;
        tf.cy = cy;
        tf.perspective = 360.0f;
        tf.rotate_y_deg = d * 24.0f;
        alg_canvas_push_perspective_3d(cv, &tf);

        const alg_rect cr{card_x - cw * 0.5f, cy - ch * 0.5f, cw, ch};
        alg_canvas_fill_round_rect_gradient(cv, &cr, 9.0f, kC0[i], kC1[i], 1);
        char lbl[8];
        std::snprintf(lbl, sizeof(lbl), "0%d", i + 1);
        alg_canvas_draw_text_sized(cv, owner, lbl, &cr, rgba(255, 255, 255, 240),
                                   ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 13.0f * sc);
        alg_canvas_pop_transform(cv);
        alg_canvas_pop_layer(cv);
    }
    alg_canvas_pop_clip(cv);

    const int32_t active = ((c.counter % 3) + 3) % 3;
    for (int32_t i = 0; i < 3; ++i) {
        draw_circle(cv, cx + static_cast<float>(i - 1) * carousel_dot_step, s.y + s.h * .5f + carousel_dot_y,
                    i == active ? 3.2f : 2.2f,
                    i == active ? kC0[i] : with_alpha(th.muted, 0.45f));
    }
}

// ============================================================================
// 51. 弧形快捷拨号 Speed Dial
// ============================================================================
void c51_init(Card& c) {
    c.toggled = true;
    alg_spring_init(&c.s1, 1.0f, 0.30f, 0.58f);
    alg_spring_init(&c.s2, 1.0f, 0.40f, 0.60f);
}
void c51_click(Card& c, float /*nx*/, float /*ny*/) {
    c.toggled = !c.toggled;
    alg_spring_set_target(&c.s1, c.toggled ? 1.0f : 0.0f);
    alg_spring_set_target(&c.s2, c.toggled ? 1.0f : 0.0f);
}
void c51_paint(alg_canvas* cv, alg_widget /*owner*/, const Card& c,
               const alg_rect& s, const Theme& th, float time_s) {
    const float bx = s.x + s.w * 0.5f + 34.0f;
    const float by = s.y + s.h * 0.5f + 22.0f;
    const float t1 = clampf(c.s1.value, 0.0f, 1.2f);
    const float t2 = clampf(c.s2.value, 0.0f, 1.2f);

    static const alg_color kN[4] = {
        rgba(56, 189, 248, 255), rgba(52, 211, 153, 255),
        rgba(251, 191, 36, 255), rgba(244, 63, 94, 255)
    };
    const float r_arc = 54.0f;
    for (int32_t i = 0; i < 4; ++i) {
        const float deg = 180.0f + static_cast<float>(i) * 30.0f;
        const float rad = deg * (kPi / 180.0f);
        const float st = (i % 2 == 0) ? t1 : t2;
        const float nx = bx + std::cos(rad) * r_arc * st;
        const float ny = by + std::sin(rad) * r_arc * st;
        if (st > 0.05f) {
            draw_line(cv, bx, by, nx, ny, with_alpha(th.muted, 0.35f * clampf(st, 0.0f, 1.0f)), 1.2f);
            const float nr = 10.5f * clampf(st, 0.0f, 1.0f);
            draw_circle(cv, nx, ny, nr, kN[i]);
            draw_circle(cv, nx, ny, nr * 0.35f, rgba(255, 255, 255, 225));
        }
    }

    // Subtle idle halo
    const float pulse = 15.0f + 4.0f * (0.5f + 0.5f * std::sin(time_s * 3.0f));
    draw_circle(cv, bx, by, pulse, rgba(99, 102, 241, 40));
    const alg_rect hub{bx - 14.0f, by - 14.0f, 28.0f, 28.0f};
    alg_canvas_fill_round_rect_gradient(cv, &hub, 14.0f,
                                        rgba(99, 102, 241, 255), rgba(56, 189, 248, 255), 1);
    for (int32_t i = -1; i <= 1; ++i) {
        draw_circle(cv, bx + static_cast<float>(i) * 5.0f, by, 1.8f, rgba(255, 255, 255, 240));
    }
}

// ============================================================================
// 52. 角落丝带标 Corner Ribbon
// ============================================================================
void c52_init(Card& c) {
    c.seg = 0;
    alg_spring_init(&c.s1, 0.0f, 0.25f, 0.52f);
    alg_spring_init(&c.s2, 0.0f, 0.24f, 0.72f);
}
void c52_hover(Card& c, bool enter, float /*nx*/, float /*ny*/) {
    alg_spring_set_target(&c.s2, enter ? 1.0f : 0.0f);
}
void c52_click(Card& c, float /*nx*/, float /*ny*/) {
    c.seg = (c.seg + 1) % 3;
    alg_spring_impulse(&c.s1, 9.0f);
}
void c52_paint(alg_canvas* cv, alg_widget owner, const Card& c,
               const alg_rect& s, const Theme& th, float time_s) {
    const float cw = fmin2(s.w - 24.0f, 134.0f);
    const float ch = 80.0f;
    const float cx = s.x + s.w * 0.5f;
    const float cy = s.y + s.h * 0.5f;
    const float sc = fmax2(0.8f, 1.0f + clampf(c.s1.value, -0.2f, 0.25f) * 0.16f + clampf(c.s2.value, 0.0f, 1.0f) * 0.04f);

    alg_canvas_push_scale(cv, sc, sc, cx, cy);
    const alg_rect card{cx - cw * 0.5f, cy - ch * 0.5f, cw, ch};
    alg_canvas_draw_round_rect_shadow(cv, &card, 11.0f, 0.0f, 4.0f, 10.0f, 0.0f,
                                      rgba(0, 0, 0, th.dark ? 95 : 32));
    alg_canvas_fill_round_rect(cv, &card, 11.0f, panel_col(th));

    alg_canvas_push_clip_round_rect(cv, &card, 11.0f);
    // Card skeleton lines
    const alg_rect l1{card.x + 12.0f, card.y + 18.0f, 52.0f, 8.0f};
    const alg_rect l2{card.x + 12.0f, card.y + 34.0f, 76.0f, 6.0f};
    const alg_rect l3{card.x + 12.0f, card.y + 48.0f, 60.0f, 6.0f};
    alg_canvas_fill_round_rect(cv, &l1, 4.0f, with_alpha(th.text, 0.30f));
    alg_canvas_fill_round_rect(cv, &l2, 3.0f, with_alpha(th.muted, 0.28f));
    alg_canvas_fill_round_rect(cv, &l3, 3.0f, with_alpha(th.muted, 0.20f));

    static const alg_color kR0[3] = {rgba(139, 92, 246, 255), rgba(16, 185, 129, 255), rgba(244, 63, 94, 255)};
    static const alg_color kR1[3] = {rgba(59, 130, 246, 255), rgba(20, 184, 166, 255), rgba(251, 146, 60, 255)};
    static const char* const kTag[3] = {"PRO", "NEW", "HOT"};

    const float rx = card.x + card.w - 18.0f;
    const float ry = card.y + 18.0f;
    alg_canvas_push_rotation(cv, 45.0f, rx, ry);
    const alg_rect rib{rx - 44.0f, ry - 9.0f, 88.0f, 18.0f};
    alg_canvas_fill_round_rect_gradient(cv, &rib, 0.0f, kR0[c.seg], kR1[c.seg], 1);
    const float shine_x = rib.x + std::fmod(time_s * 34.0f, 96.0f) - 16.0f;
    const alg_rect shine{shine_x, rib.y, 16.0f, rib.h};
    alg_canvas_fill_rect(cv, &shine, rgba(255, 255, 255, 58));
    alg_canvas_draw_text_sized(cv, owner, kTag[c.seg], &rib, rgba(255, 255, 255, 255),
                               ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 9.0f);
    alg_canvas_pop_rotation(cv);
    alg_canvas_pop_clip(cv);
    alg_canvas_stroke_round_rect(cv, &card, 11.0f, border_col(th), 1.1f);
    alg_canvas_pop_scale(cv);
}

// ============================================================================
// 53. 状态胶囊变形 Status Morph
// ============================================================================
void c53_init(Card& c) {
    c.seg = 0;
    alg_spring_init(&c.s1, 90.0f, 0.28f, 0.60f);
    alg_spring_init(&c.s2, 0.0f, 0.30f, 0.72f);
    alg_spring_init(&c.s3, 0.0f, 0.24f, 0.50f);
}
void c53_click(Card& c, float /*nx*/, float /*ny*/) {
    static const float kW[3] = {90.0f, 128.0f, 108.0f};
    c.seg = (c.seg + 1) % 3;
    alg_spring_set_target(&c.s1, kW[c.seg]);
    alg_spring_set_target(&c.s2, static_cast<float>(c.seg));
    alg_spring_impulse(&c.s3, 7.5f);
}
void c53_paint(alg_canvas* cv, alg_widget owner, const Card& c,
               const alg_rect& s, const Theme& /*th*/, float time_s) {
    static const alg_color kBg[3] = {
        rgba(16, 185, 129, 255), rgba(99, 102, 241, 255), rgba(14, 165, 233, 255)
    };
    static const char* const kLbl[3] = {"在线", "同步中...", "已完成"};
    const float w = clampf(c.s1.value, 74.0f, s.w - 14.0f);
    const float h = 34.0f;
    const float cx = s.x + s.w * 0.5f;
    const float cy = s.y + s.h * 0.5f;
    const float sq = clampf(c.s3.value, -0.25f, 0.25f);

    alg_canvas_push_scale(cv, fmax2(0.75f, 1.0f + sq * 0.14f), fmax2(0.75f, 1.0f - sq * 0.14f), cx, cy);
    const alg_rect pill{cx - w * 0.5f, cy - h * 0.5f, w, h};
    const float st_v = clampf(c.s2.value, 0.0f, 2.0f);
    const alg_color col = st_v <= 1.0f ? lerp_color(kBg[0], kBg[1], st_v)
                                       : lerp_color(kBg[1], kBg[2], st_v - 1.0f);
    alg_canvas_draw_round_rect_shadow(cv, &pill, h * 0.5f, 0.0f, 4.0f, 10.0f, 0.0f, with_alpha(col, 0.45f));
    alg_canvas_fill_round_rect(cv, &pill, h * 0.5f, col);

    const float ix = pill.x + 17.0f;
    if (c.seg == 0) {
        const float r = 5.5f + 3.0f * (0.5f + 0.5f * std::sin(time_s * 4.0f));
        draw_circle(cv, ix, cy, r, rgba(255, 255, 255, 85));
        draw_circle(cv, ix, cy, 4.0f, rgba(255, 255, 255, 255));
    } else if (c.seg == 1) {
        const alg_rect sp{ix - 6.5f, cy - 6.5f, 13.0f, 13.0f};
        alg_canvas_fill_ring_sector(cv, &sp, 4.2f, std::fmod(time_s * 280.0f, 360.0f), 220.0f,
                                    rgba(255, 255, 255, 245));
    } else {
        draw_check(cv, ix, cy, 10.5f, rgba(255, 255, 255, 255), 2.2f);
    }

    const alg_rect tr{pill.x + 28.0f, pill.y, pill.w - 36.0f, pill.h};
    alg_canvas_draw_text_sized(cv, owner, kLbl[c.seg], &tr, rgba(255, 255, 255, 255),
                               ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 11.0f);
    alg_canvas_pop_scale(cv);
}

// ============================================================================
// 54. 筛选标签弹入 Filter Chip
// ============================================================================
void c54_init(Card& c) {
    c.counter = 5; // bit0=1, bit1=0, bit2=1
    alg_spring_init(&c.s1, 1.0f, 0.26f, 0.58f);
    alg_spring_init(&c.s2, 0.0f, 0.26f, 0.58f);
    alg_spring_init(&c.s3, 1.0f, 0.26f, 0.58f);
}
void c54_click(Card& c, float nx, float ny) {
    const int32_t idx = (ny > 0.5f) ? 2 : (nx < 0.5f ? 0 : 1);
    c.counter ^= (1 << idx);
    alg_spring_set_target(&c.s1, (c.counter & 1) ? 1.0f : 0.0f);
    alg_spring_set_target(&c.s2, (c.counter & 2) ? 1.0f : 0.0f);
    alg_spring_set_target(&c.s3, (c.counter & 4) ? 1.0f : 0.0f);
}
void c54_paint(alg_canvas* cv, alg_widget owner, const Card& c,
               const alg_rect& s, const Theme& th, float /*time_s*/) {
    static const char* const kTxt[3] = {"设计", "动效", "3D 渲染"};
    static const alg_color kCol[3] = {
        rgba(56, 189, 248, 255), rgba(168, 85, 247, 255), rgba(16, 185, 129, 255)
    };
    const float vals[3] = {c.s1.value, c.s2.value, c.s3.value};
    const float cx = s.x + s.w * 0.5f;
    const float cy = s.y + s.h * 0.5f;

    auto draw_chip = [&](int32_t i, float chip_cx, float chip_cy, float base_w) {
        const float t = clampf(vals[i], 0.0f, 1.15f);
        const float tc = clampf(t, 0.0f, 1.0f);
        const float w = base_w + tc * 14.0f;
        const float h = 26.0f;
        const alg_rect r{chip_cx - w * 0.5f, chip_cy - h * 0.5f, w, h};
        alg_canvas_fill_round_rect(cv, &r, h * 0.5f,
                                   lerp_color(track_col(th), with_alpha(kCol[i], th.dark ? 0.28f : 0.20f), tc));
        alg_canvas_stroke_round_rect(cv, &r, h * 0.5f, lerp_color(border_col(th), kCol[i], tc), 1.2f);
        if (tc > 0.08f) {
            const float cr = 6.5f * fmax2(0.15f, t);
            draw_circle(cv, r.x + 12.0f, chip_cy, fmin2(7.5f, cr), kCol[i]);
            draw_check(cv, r.x + 12.0f, chip_cy, 6.8f, rgba(255, 255, 255, 255), 1.7f, tc);
        }
        const alg_rect tr{r.x + tc * 14.0f, r.y, r.w - tc * 14.0f, r.h};
        alg_canvas_draw_text_sized(cv, owner, kTxt[i], &tr,
                                   lerp_color(th.subtext, th.text, tc),
                                   ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 10.0f);
    };

    draw_chip(0, cx - 36.0f, cy - 16.0f, 48.0f);
    draw_chip(1, cx + 36.0f, cy - 16.0f, 48.0f);
    draw_chip(2, cx, cy + 17.0f, 64.0f);
}

// ============================================================================
// 55. 排序箭头翻转 Sort Flip
// ============================================================================
void c55_init(Card& c) { alg_spring_init(&c.s1, 0.0f, 0.28f, 0.60f); }
void c55_click(Card& c, float /*nx*/, float /*ny*/) {
    c.toggled = !c.toggled;
    alg_spring_set_target(&c.s1, c.toggled ? 1.0f : 0.0f);
}
void c55_paint(alg_canvas* cv, alg_widget owner, const Card& c,
               const alg_rect& s, const Theme& th, float /*time_s*/) {
    const float t = clampf(c.s1.value, -0.15f, 1.15f);
    const float tc = clampf(t, 0.0f, 1.0f);
    const float w = fmin2(s.w - 18.0f, 140.0f);
    const float h = 40.0f;
    const float x = s.x + (s.w - w) * 0.5f;
    const float y = s.y + (s.h - h) * 0.5f;
    const alg_rect pill{x, y, w, h};
    const alg_color ac = lerp_color(rgba(56, 189, 248, 255), rgba(168, 85, 247, 255), tc);

    alg_canvas_fill_round_rect(cv, &pill, 12.0f, panel_col(th));
    alg_canvas_stroke_round_rect(cv, &pill, 12.0f, lerp_color(border_col(th), ac, 0.55f), 1.3f);

    // 3 horizontal bars inverting lengths
    const float bw[3] = {lerpf(8.0f, 20.0f, tc), 14.0f, lerpf(20.0f, 8.0f, tc)};
    for (int32_t i = 0; i < 3; ++i) {
        const alg_rect br{x + 14.0f, y + 11.0f + static_cast<float>(i) * 7.0f, bw[i], 3.2f};
        alg_canvas_fill_round_rect(cv, &br, 1.6f, with_alpha(ac, 0.9f));
    }

    const alg_rect tr{x + 40.0f, y, w - 74.0f, h};
    alg_canvas_draw_text_sized(cv, owner, c.toggled ? "降序" : "升序", &tr, th.text,
                               ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 11.0f);

    // 180deg flipping arrow on right
    const float ax = x + w - 22.0f;
    const float ay = y + h * 0.5f;
    alg_canvas_push_rotation(cv, 180.0f * t, ax, ay);
    draw_line(cv, ax, ay - 7.5f, ax, ay + 7.5f, ac, 2.2f);
    algui::PathBuilder head;
    head.move_to(ax - 5.0f, ay - 2.5f).line_to(ax, ay - 8.0f).line_to(ax + 5.0f, ay - 2.5f);
    stroke_path_ex(cv, head, ac, 2.2f);
    alg_canvas_pop_rotation(cv);
}

// ============================================================================
// 56. 搜索框展开 Search Expand
// ============================================================================
void c56_init(Card& c) {
    c.toggled = true;
    alg_spring_init(&c.s1, 1.0f, 0.28f, 0.64f);
}
void c56_click(Card& c, float /*nx*/, float /*ny*/) {
    c.toggled = !c.toggled;
    alg_spring_set_target(&c.s1, c.toggled ? 1.0f : 0.0f);
}
void c56_paint(alg_canvas* cv, alg_widget owner, const Card& c,
               const alg_rect& s, const Theme& th, float time_s) {
    const float t = clampf(c.s1.value, 0.0f, 1.08f);
    const float tc = clampf(t, 0.0f, 1.0f);
    const float h = 36.0f;
    const float w = lerpf(h, fmin2(s.w - 16.0f, 148.0f), t);
    const float x = s.x + (s.w - w) * 0.5f;
    const float y = s.y + (s.h - h) * 0.5f;
    const alg_rect box{x, y, w, h};
    const alg_color ac = rgba(56, 189, 248, 255);

    alg_canvas_draw_round_rect_shadow(cv, &box, h * 0.5f, 0.0f, 3.0f, 9.0f, 0.0f, with_alpha(ac, 0.26f * tc));
    alg_canvas_fill_round_rect(cv, &box, h * 0.5f, panel_col(th));
    alg_canvas_stroke_round_rect(cv, &box, h * 0.5f, lerp_color(border_col(th), ac, 0.35f + 0.65f * tc), 1.4f);

    alg_canvas_push_clip_round_rect(cv, &box, h * 0.5f);
    // Magnifier icon
    const float mx = x + 17.0f;
    const float my = y + h * 0.5f - 1.0f;
    const alg_rect lens{mx - 5.5f, my - 5.5f, 11.0f, 11.0f};
    alg_canvas_stroke_round_rect(cv, &lens, 5.5f, lerp_color(th.text, ac, tc), 1.9f);
    draw_line(cv, mx + 4.0f, my + 4.0f, mx + 8.0f, my + 8.0f, lerp_color(th.text, ac, tc), 2.0f);

    if (tc > 0.25f) {
        const float op = clampf((tc - 0.25f) / 0.75f, 0.0f, 1.0f);
        const alg_rect tr{x + 30.0f, y, w - 54.0f, h};
        alg_canvas_draw_text_sized(cv, owner, "Search UI", &tr, with_alpha(th.subtext, op),
                                   ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 10.0f);
        if (std::sin(time_s * 5.5f) > 0.0f) {
            draw_line(cv, x + 84.0f, y + 11.0f, x + 84.0f, y + 25.0f, with_alpha(ac, op), 1.5f);
        }
        // Close x
        const float xx = x + w - 16.0f;
        const float xy = y + h * 0.5f;
        draw_line(cv, xx - 3.5f, xy - 3.5f, xx + 3.5f, xy + 3.5f, with_alpha(th.muted, op), 1.6f);
        draw_line(cv, xx + 3.5f, xy - 3.5f, xx - 3.5f, xy + 3.5f, with_alpha(th.muted, op), 1.6f);
    }
    alg_canvas_pop_clip(cv);
}

// ============================================================================
// 57. 文件夹探头 Folder Peek
// ============================================================================
void c57_init(Card& c) { alg_spring_init(&c.s1, 0.42f, 0.30f, 0.60f); }
void c57_hover(Card& c, bool enter, float /*nx*/, float /*ny*/) {
    alg_spring_set_target(&c.s1, enter ? 1.0f : (c.toggled ? 0.92f : 0.42f));
}
void c57_click(Card& c, float /*nx*/, float /*ny*/) {
    c.toggled = !c.toggled;
    alg_spring_set_target(&c.s1, c.toggled ? 1.0f : 0.30f);
}
void c57_paint(alg_canvas* cv, alg_widget /*owner*/, const Card& c,
               const alg_rect& s, const Theme& /*th*/, float /*time_s*/) {
    const float t = clampf(c.s1.value, 0.0f, 1.18f);
    const float cx = s.x + s.w * 0.5f;
    const float cy = s.y + s.h * 0.5f + 8.0f;
    const float fw = 84.0f;
    const float fh = 52.0f;

    // Back plate + tab
    const alg_rect tab{cx - fw * 0.5f, cy - fh * 0.5f - 9.0f, 34.0f, 16.0f};
    alg_canvas_fill_round_rect(cv, &tab, 6.0f, rgba(217, 119, 6, 255));
    const alg_rect back{cx - fw * 0.5f, cy - fh * 0.5f, fw, fh};
    alg_canvas_fill_round_rect(cv, &back, 9.0f, rgba(217, 119, 6, 255));

    // 3 peeking paper cards fanning out
    static const alg_color kDocs[3] = {
        rgba(56, 189, 248, 255), rgba(244, 63, 94, 255), rgba(248, 250, 252, 255)
    };
    const float angles[3] = {-13.0f * t, 12.0f * t, 0.0f};
    const float oxs[3] = {-14.0f * t, 14.0f * t, 0.0f};
    for (int32_t i = 0; i < 3; ++i) {
        const float px = cx + oxs[i];
        const float py = cy - 4.0f - (12.0f + static_cast<float>(i) * 3.5f) * t;
        alg_canvas_push_rotation(cv, angles[i], px, py);
        const alg_rect doc{px - 22.0f, py - 18.0f, 44.0f, 34.0f};
        alg_canvas_fill_round_rect(cv, &doc, 5.0f, kDocs[i]);
        const alg_rect ln{doc.x + 7.0f, doc.y + 8.0f, 24.0f, 3.5f};
        alg_canvas_fill_round_rect(cv, &ln, 1.7f, rgba(15, 23, 42, 65));
        alg_canvas_pop_rotation(cv);
    }

    // Front flap with 3D perspective tilt anchored at bottom edge
    alg_transform_3d tf{};
    tf.struct_size = sizeof(tf);
    tf.cx = cx;
    tf.cy = cy + fh * 0.5f;
    tf.perspective = 320.0f;
    tf.rotate_x_deg = -28.0f * t;
    alg_canvas_push_perspective_3d(cv, &tf);
    const alg_rect front{cx - fw * 0.5f, cy - fh * 0.5f + 7.0f, fw, fh - 7.0f};
    alg_canvas_draw_round_rect_shadow(cv, &front, 9.0f, 0.0f, 4.0f, 8.0f, 0.0f, rgba(0, 0, 0, 80));
    alg_canvas_fill_round_rect_gradient(cv, &front, 9.0f,
                                        rgba(251, 191, 36, 255), rgba(245, 158, 11, 255), 0);
    alg_canvas_pop_transform(cv);
}

// ============================================================================
// 58. 头像堆叠散开 Avatar Spread
// ============================================================================
void c58_init(Card& c) { alg_spring_init(&c.s1, 0.22f, 0.30f, 0.60f); }
void c58_hover(Card& c, bool enter, float /*nx*/, float /*ny*/) {
    alg_spring_set_target(&c.s1, enter ? 1.0f : (c.toggled ? 1.0f : 0.22f));
}
void c58_click(Card& c, float /*nx*/, float /*ny*/) {
    c.toggled = !c.toggled;
    alg_spring_set_target(&c.s1, c.toggled ? 1.0f : 0.0f);
}
void c58_paint(alg_canvas* cv, alg_widget owner, const Card& c,
               const alg_rect& s, const Theme& th, float /*time_s*/) {
    const float t = clampf(c.s1.value, 0.0f, 1.15f);
    const float cx = s.x + s.w * 0.5f;
    const float cy = s.y + s.h * 0.5f;
    static const alg_color kAv[4] = {
        rgba(99, 102, 241, 255), rgba(244, 63, 94, 255),
        rgba(245, 158, 11, 255), rgba(16, 185, 129, 255)
    };
    const float step = lerpf(16.0f, 30.0f, t);
    const float total = step * 4.0f;
    const float x0 = cx - total * 0.5f;
    const float r = 14.0f;

    for (int32_t i = 0; i < 5; ++i) {
        const float px = x0 + static_cast<float>(i) * step;
        const float arc = -std::sin(static_cast<float>(i) * (kPi / 4.0f)) * 5.0f * clampf(t, 0.0f, 1.0f);
        const float py = cy + arc;
        draw_circle(cv, px, py, r + 2.2f, th.card_bg);
        if (i < 4) {
            draw_circle(cv, px, py, r, kAv[i]);
            // Minimalist head + shoulder silhouette
            draw_circle(cv, px, py - 3.2f, 3.8f, rgba(255, 255, 255, 235));
            const alg_rect sh{px - 6.8f, py + 2.2f, 13.6f, 7.2f};
            alg_canvas_fill_round_rect(cv, &sh, 3.6f, rgba(255, 255, 255, 220));
        } else {
            draw_circle(cv, px, py, r, panel_col(th));
            const alg_rect br{px - r, py - r, r * 2.0f, r * 2.0f};
            alg_canvas_stroke_round_rect(cv, &br, r, border_col(th), 1.2f);
            alg_canvas_draw_text_sized(cv, owner, "+3", &br, th.text,
                                       ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 9.5f);
        }
    }
}

// ============================================================================
// 59. 通知角标跳动 Badge Bounce
// ============================================================================
void c59_init(Card& c) {
    c.counter = 3;
    alg_spring_init(&c.s1, 0.0f, 0.22f, 0.40f);
    alg_spring_init(&c.s2, 0.0f, 0.28f, 0.36f);
}
void c59_click(Card& c, float /*nx*/, float /*ny*/) {
    c.counter = (c.counter % 10) + 1;
    c.f1 = 1.0f;
    alg_spring_impulse(&c.s1, 13.0f);
    alg_spring_impulse(&c.s2, 17.0f);
}
void c59_tick(Card& c, float dt_ms, float /*time_s*/) {
    if (c.f1 > 0.0f) {
        c.f1 = fmax2(0.0f, c.f1 - dt_ms * 0.0022f);
    }
}
void c59_paint(alg_canvas* cv, alg_widget owner, const Card& c,
               const alg_rect& s, const Theme& th, float time_s) {
    const float cx = s.x + s.w * 0.5f;
    const float cy = s.y + s.h * 0.5f + 2.0f;
    const alg_rect tile{cx - 26.0f, cy - 26.0f, 52.0f, 52.0f};
    alg_canvas_draw_round_rect_shadow(cv, &tile, 15.0f, 0.0f, 4.0f, 9.0f, 0.0f,
                                      rgba(0, 0, 0, th.dark ? 90 : 30));
    alg_canvas_fill_round_rect(cv, &tile, 15.0f, panel_col(th));
    alg_canvas_stroke_round_rect(cv, &tile, 15.0f, border_col(th), 1.2f);

    // Swinging bell icon
    const float swing = clampf(c.s2.value * 24.0f, -34.0f, 34.0f);
    alg_canvas_push_rotation(cv, swing, cx, cy - 11.0f);
    algui::PathBuilder bell;
    bell.move_to(cx - 10.5f, cy + 7.0f)
        .quad_to(cx - 9.0f, cy - 9.5f, cx, cy - 10.0f)
        .quad_to(cx + 9.0f, cy - 9.5f, cx + 10.5f, cy + 7.0f)
        .close();
    bell.fill(cv, lerp_color(th.subtext, th.text, 0.5f));
    draw_circle(cv, cx, cy + 10.0f, 3.0f, th.accent);
    alg_canvas_pop_rotation(cv);

    // Top-right bouncing badge + ripple
    const float bx = cx + 21.0f;
    const float by = cy - 21.0f;
    const float idle_r = 10.5f + 4.5f * std::fmod(time_s * 0.9f, 1.0f);
    const float idle_a = 1.0f - std::fmod(time_s * 0.9f, 1.0f);
    draw_circle(cv, bx, by, idle_r, with_alpha(rgba(244, 63, 94, 255), 0.35f * idle_a));
    if (c.f1 > 0.02f) {
        const float rp = 1.0f - c.f1;
        draw_circle(cv, bx, by, 10.0f + rp * 18.0f, with_alpha(rgba(244, 63, 94, 255), 0.55f * c.f1));
    }

    const float b = clampf(c.s1.value, -0.35f, 0.65f);
    const float sx = fmax2(0.6f, 1.0f + b * 0.38f);
    const float sy = fmax2(0.6f, 1.0f - b * 0.24f);
    alg_canvas_push_scale(cv, sx, sy, bx, by);
    const float bw = c.counter >= 10 ? 24.0f : 20.0f;
    const alg_rect badge{bx - bw * 0.5f, by - 10.0f, bw, 20.0f};
    alg_canvas_fill_round_rect(cv, &badge, 10.0f, rgba(244, 63, 94, 255));
    alg_canvas_stroke_round_rect(cv, &badge, 10.0f, th.card_bg, 1.8f);
    char num[8];
    if (c.counter >= 10) std::snprintf(num, sizeof(num), "9+");
    else std::snprintf(num, sizeof(num), "%d", c.counter);
    alg_canvas_draw_text_sized(cv, owner, num, &badge, rgba(255, 255, 255, 255),
                               ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 9.5f);
    alg_canvas_pop_scale(cv);
}

} // namespace

void register_set_2(std::vector<Card>& out) {
    push_card(out, 30, "蠕虫分段", "Worm Segmented", "点击切换分段",
              c30_init, click_three_tabs, nullptr, nullptr, c30_paint);
    push_card(out, 31, "液态导航", "Gooey Tab", "点击切换液滴标签",
              c31_init, click_three_tabs, nullptr, nullptr, c31_paint);
    push_card(out, 32, "磁吸 Dock", "Mac Dock", "悬停滑动 / 点击弹跳",
              c32_init, c32_click, c32_hover, nullptr, c32_paint);
    push_card(out, 33, "汉堡变叉", "Hamburger X", "点击切换菜单/关闭",
              c33_init, c33_click, nullptr, nullptr, c33_paint);
    push_card(out, 34, "汉堡变箭头", "Hamburger Arrow", "点击切换返回箭头",
              c34_init, c34_click, nullptr, nullptr, c34_paint);
    push_card(out, 35, "扇形悬浮菜单", "FAB Fan", "点击展开扇形菜单",
              c35_init, c35_click, nullptr, nullptr, c35_paint);
    push_card(out, 36, "径向轮盘", "Radial Pie", "悬停高亮 / 点击切扇区",
              c36_init, c36_click, c36_hover, nullptr, c36_paint);
    push_card(out, 37, "下划线滑轨", "Slide Underline", "点击切换弹性下划线",
              c37_init, c37_click, nullptr, nullptr, c37_paint);
    push_card(out, 38, "面包屑胶囊", "Pill Breadcrumb", "点击展开/折叠路径",
              c38_init, c38_click, nullptr, nullptr, c38_paint);
    push_card(out, 39, "弹性分页点", "Dot Pagination", "点击切换液态分页",
              c39_init, c39_click, nullptr, nullptr, c39_paint);
    push_card(out, 40, "步骤进度条", "Stepper Track", "点击节点选择步骤",
              c40_init, c40_click, nullptr, nullptr, c40_paint);
    push_card(out, 41, "抽屉边缘拉出", "Drawer Pull", "点击拉出/收起侧边抽屉",
              c41_init, c41_click, nullptr, nullptr, c41_paint);
    push_card(out, 42, "底部面板拉条", "Sheet Handle", "悬停/点击展开底部面板",
              c42_init, c42_click, c42_hover, nullptr, c42_paint);
    push_card(out, 43, "命令面板呼出", "Command Trigger", "点击呼出 ⌘K 命令面板",
              c43_init, c43_click, nullptr, nullptr, c43_paint);
    push_card(out, 44, "弹性侧栏项", "Elastic Sidebar", "点击切换侧栏激活项",
              c44_init, c44_click, nullptr, nullptr, c44_paint);
    push_card(out, 45, "分割条手柄", "Split Handle", "点击或拖动调整分割比例",
              c45_init, c45_click, c45_hover, nullptr, c45_paint);
    push_card(out, 46, "滚动进度环", "Scroll Ring", "点击推进阅读进度",
              c46_init, c46_click, nullptr, nullptr, c46_paint);
    push_card(out, 47, "返回顶部火箭", "Top Rocket", "点击发射返回顶部",
              c47_init, c47_click, c47_hover, c47_tick, c47_paint);
    push_card(out, 48, "标签关闭顺移", "Tab Shift", "点击关闭标签并顺移补位",
              c48_init, c48_click, nullptr, nullptr, c48_paint);
    push_card(out, 49, "气泡菜单弹出", "Popover Pop", "点击弹出气泡菜单",
              c49_init, c49_click, nullptr, nullptr, c49_paint);
    push_card(out, 50, "轮播卡片窥视", "Carousel Peek", "点击切换 3D 轮播卡片",
              c50_init, c50_click, nullptr, nullptr, c50_paint);
    push_card(out, 51, "弧形快捷拨号", "Speed Dial", "点击展开弧形拨号",
              c51_init, c51_click, nullptr, nullptr, c51_paint);
    push_card(out, 52, "角落丝带标", "Corner Ribbon", "悬停光泽 / 点击切换徽标",
              c52_init, c52_click, c52_hover, nullptr, c52_paint);
    push_card(out, 53, "状态胶囊变形", "Status Morph", "点击切换状态形态",
              c53_init, c53_click, nullptr, nullptr, c53_paint);
    push_card(out, 54, "筛选标签弹入", "Filter Chip", "点击勾选/弹出筛选胶囊",
              c54_init, c54_click, nullptr, nullptr, c54_paint);
    push_card(out, 55, "排序箭头翻转", "Sort Flip", "点击翻转升降序",
              c55_init, c55_click, nullptr, nullptr, c55_paint);
    push_card(out, 56, "搜索框展开", "Search Expand", "点击展开/收起搜索框",
              c56_init, c56_click, nullptr, nullptr, c56_paint);
    push_card(out, 57, "文件夹探头", "Folder Peek", "悬停/点击探出内部文件",
              c57_init, c57_click, c57_hover, nullptr, c57_paint);
    push_card(out, 58, "头像堆叠散开", "Avatar Spread", "悬停/点击散开成员头像",
              c58_init, c58_click, c58_hover, nullptr, c58_paint);
    push_card(out, 59, "通知角标跳动", "Badge Bounce", "点击触发新通知跳动",
              c59_init, c59_click, nullptr, c59_tick, c59_paint);
}

} // namespace micro
