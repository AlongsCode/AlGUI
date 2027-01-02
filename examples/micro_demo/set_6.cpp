// ============================================================================
//  AlGUI · 180 微交互实验室 — Set 6 (IDs 150..179)
//  输入、滑块、加载与数据反馈 (Inputs, Sliders, Loaders & Micro-Feedback)
// ============================================================================
#include "micro_common.hpp"

namespace micro {
namespace {

inline float minf(float a, float b) { return a < b ? a : b; }
inline float maxf(float a, float b) { return a > b ? a : b; }

inline int32_t clampi(int32_t v, int32_t lo, int32_t hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline float pos_fmod(float x, float m) {
    const float r = std::fmod(x, m);
    return r < 0.0f ? r + m : r;
}

inline void draw_check(alg_canvas* cv, float cx, float cy, float sz,
                       alg_color col, float width, float trim = 1.0f) {
    if (trim <= 0.01f) return;
    algui::PathBuilder p;
    p.move_to(cx - sz * 0.48f, cy + sz * 0.02f)
     .line_to(cx - sz * 0.12f, cy + sz * 0.38f)
     .line_to(cx + sz * 0.52f, cy - sz * 0.34f);
    stroke_path_ex(cv, p, col, width, 0.0f, clampf(trim, 0.0f, 1.0f));
}

inline void draw_star(alg_canvas* cv, float cx, float cy, float r_out, float r_in,
                      alg_color fill, alg_color stroke_col, float stroke_w) {
    algui::PathBuilder p;
    for (int32_t i = 0; i < 10; ++i) {
        const float r = (i % 2 == 0) ? r_out : r_in;
        const float ang = -kPi * 0.5f + static_cast<float>(i) * (kPi * 0.2f);
        const float px = cx + std::cos(ang) * r;
        const float py = cy + std::sin(ang) * r;
        if (i == 0) p.move_to(px, py);
        else p.line_to(px, py);
    }
    p.close();
    if (fill.a > 0) p.fill(cv, fill);
    if (stroke_col.a > 0 && stroke_w > 0.0f) stroke_path_ex(cv, p, stroke_col, stroke_w);
}

inline void draw_heart(alg_canvas* cv, float cx, float cy, float sz, alg_color col) {
    algui::PathBuilder p;
    p.move_to(cx, cy + sz * 0.72f)
     .cubic_to(cx - sz * 1.12f, cy + sz * 0.08f, cx - sz * 0.98f, cy - sz * 0.84f, cx, cy - sz * 0.24f)
     .cubic_to(cx + sz * 0.98f, cy - sz * 0.84f, cx + sz * 1.12f, cy + sz * 0.08f, cx, cy + sz * 0.72f)
     .close();
    p.fill(cv, col);
}

inline void draw_trash(alg_canvas* cv, float cx, float cy, float sz, alg_color col) {
    algui::PathBuilder lid;
    lid.move_to(cx - sz * 0.55f, cy - sz * 0.36f)
       .line_to(cx + sz * 0.55f, cy - sz * 0.36f)
       .move_to(cx - sz * 0.22f, cy - sz * 0.56f)
       .line_to(cx + sz * 0.22f, cy - sz * 0.56f);
    stroke_path_ex(cv, lid, col, 1.8f);

    algui::PathBuilder body;
    body.move_to(cx - sz * 0.42f, cy - sz * 0.22f)
        .line_to(cx - sz * 0.34f, cy + sz * 0.56f)
        .line_to(cx + sz * 0.34f, cy + sz * 0.56f)
        .line_to(cx + sz * 0.42f, cy - sz * 0.22f);
    stroke_path_ex(cv, body, col, 1.8f);

    algui::PathBuilder bars;
    bars.move_to(cx - sz * 0.14f, cy - sz * 0.04f)
        .line_to(cx - sz * 0.12f, cy + sz * 0.36f)
        .move_to(cx + sz * 0.14f, cy - sz * 0.04f)
        .line_to(cx + sz * 0.12f, cy + sz * 0.36f);
    stroke_path_ex(cv, bars, col, 1.5f);
}

inline algui::PathBuilder make_round_rect_path(const alg_rect& r, float rad) {
    const float cr = minf(rad, minf(r.w * 0.5f, r.h * 0.5f));
    const float x0 = r.x;
    const float y0 = r.y;
    const float x1 = r.x + r.w;
    const float y1 = r.y + r.h;
    algui::PathBuilder p;
    p.move_to(x0 + cr, y0)
     .line_to(x1 - cr, y0)
     .quad_to(x1, y0, x1, y0 + cr)
     .line_to(x1, y1 - cr)
     .quad_to(x1, y1, x1 - cr, y1)
     .line_to(x0 + cr, y1)
     .quad_to(x0, y1, x0, y1 - cr)
     .line_to(x0, y0 + cr)
     .quad_to(x0, y0, x0 + cr, y0)
     .close();
    return p;
}

inline Card make_card(int32_t id, const char* zh, const char* en, const char* hint) {
    Card c{};
    c.id = id;
    c.set_id = 6;
    c.zh = zh;
    c.en = en;
    c.hint = hint;
    return c;
}

} // namespace

static float five_icon_width(float width) {
    return 5.f * maxf(1.f, minf(28.f, (width - 28.f) * .25f));
}

void register_set_6(std::vector<Card>& out) {
    // ------------------------------------------------------------------------
    // 150 滚动里程数字 Rolling Counter
    // ------------------------------------------------------------------------
    {
        Card card = make_card(150, "滚动里程数字", "Rolling Counter", "点击 +17 翻滚");
        card.on_init = [](Card& c) {
            c.counter = 428;
            alg_spring_init(&c.s1, 428.0f, 0.55f, 0.80f);
            alg_spring_init(&c.s2, 0.0f, 0.32f, 0.60f);
        };
        card.on_click = [](Card& c, float, float) {
            c.counter = (c.counter + 17) % 10000;
            alg_spring_set_target(&c.s1, static_cast<float>(c.counter));
            alg_spring_snap(&c.s2, 1.0f);
            alg_spring_set_target(&c.s2, 0.0f);
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f;
            const float fw = minf(138.0f, stage.w - 14.0f);
            const float fh = 42.0f;
            const alg_rect frame{cx - fw * 0.5f, cy - fh * 0.5f - 6.0f, fw, fh};
            const float pulse = clampf(c.s2.value, 0.0f, 1.0f);
            alg_canvas_draw_round_rect_shadow(cv, &frame, 10.0f, 0.0f, 4.0f, 8.0f, 0.0f,
                                              with_alpha(rgba(0x00, 0x00, 0x00), th.dark ? 0.35f : 0.12f));
            alg_canvas_fill_round_rect(cv, &frame, 10.0f, th.surface);
            alg_canvas_stroke_round_rect(cv, &frame, 10.0f,
                                         lerp_color(th.card_border, rgba(0x10, 0xB9, 0x81), pulse), 1.3f);

            const float pad = 6.0f;
            const float gap = 4.0f;
            const float sw = (fw - pad * 2.0f - gap * 3.0f) * 0.25f;
            const float sh = fh - 10.0f;
            const float val = maxf(0.0f, c.s1.value);
            const float divs[4] = {1000.0f, 100.0f, 10.0f, 1.0f};
            for (int32_t i = 0; i < 4; ++i) {
                const alg_rect slot{frame.x + pad + static_cast<float>(i) * (sw + gap),
                                    frame.y + 5.0f, sw, sh};
                const alg_color slot_bg = th.dark ? rgba(0x0E, 0x11, 0x1A) : rgba(0xFF, 0xFF, 0xFF);
                alg_canvas_fill_round_rect(cv, &slot, 6.0f, slot_bg);
                alg_canvas_stroke_round_rect(cv, &slot, 6.0f, with_alpha(th.card_border, 0.7f), 1.0f);

                const float d = divs[i];
                float pos = val;
                if (i < 3) {
                    const float rem = pos_fmod(val, d);
                    const float carry = clampf(rem - (d - 1.0f), 0.0f, 1.0f);
                    pos = std::floor(val / d) + carry;
                }
                const float base = std::floor(pos);
                const float frac = pos - base;
                const int32_t d0 = ((static_cast<int32_t>(base) % 10) + 10) % 10;
                const int32_t d1 = (d0 + 1) % 10;

                alg_canvas_push_clip_round_rect(cv, &slot, 6.0f);
                char b0[4];
                char b1[4];
                std::snprintf(b0, sizeof(b0), "%d", d0);
                std::snprintf(b1, sizeof(b1), "%d", d1);
                const alg_rect r0{slot.x, slot.y - frac * sh, slot.w, slot.h};
                const alg_rect r1{slot.x, slot.y + (1.0f - frac) * sh, slot.w, slot.h};
                const alg_color dcol = (i == 3) ? lerp_color(th.accent, rgba(0x10, 0xB9, 0x81), pulse) : th.text;
                alg_canvas_draw_text_sized(cv, owner, b0, &r0, dcol, ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 16.0f);
                alg_canvas_draw_text_sized(cv, owner, b1, &r1, dcol, ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 16.0f);
                alg_canvas_pop_clip(cv);
            }
            const alg_rect cap{cx - 44.0f, frame.y + fh + 6.0f, 88.0f, 16.0f};
            alg_canvas_draw_text_sized(cv, owner, "+17 里程", &cap,
                                       lerp_color(th.subtext, rgba(0x10, 0xB9, 0x81), pulse),
                                       ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 10.0f);
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 151 弹性范围滑块 Elastic Slider
    // ------------------------------------------------------------------------
    {
        Card card = make_card(151, "弹性范围滑块", "Elastic Slider", "点击或拖动滑块调节");
        card.input_width = [](float w) { return maxf(1.f, minf(140.f, w - 42.f)); };
        card.on_drag = drag_slider;
        card.on_init = [](Card& c) {
            alg_spring_init(&c.s1, 0.62f, 0.28f, 0.56f);
            alg_spring_init(&c.s2, 0.0f, 0.26f, 0.45f);
        };
        card.on_hover = [](Card& c, bool enter, float, float ny) {
            alg_spring_set_target(&c.s2, enter ? clampf((ny - 0.5f) * 2.0f, -1.0f, 1.0f) : 0.0f);
        };
        card.on_click = [](Card& c, float nx, float) {
            alg_spring_set_target(&c.s1, nx);
            alg_spring_impulse(&c.s2, -7.5f);
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f;
            const float tw = c.input_width(stage.w);
            const float x0 = cx - tw * 0.5f;
            const float x1 = cx + tw * 0.5f;
            const float ty = cy + 12.0f;
            const float t = clampf(c.s1.value, 0.0f, 1.0f);
            const float bow = clampf(c.s2.value, -1.4f, 1.4f) * 9.0f;

            algui::PathBuilder bg_path;
            bg_path.move_to(x0, ty).quad_to(cx, ty + bow, x1, ty);
            stroke_path_ex(cv, bg_path, th.muted, 6.0f);

            const float kx = lerpf(x0, x1, t);
            const float ky = ty + 2.0f * t * (1.0f - t) * bow;
            const float cpx = lerpf(x0, cx, t);
            const float cpy = lerpf(ty, ty + bow, t);
            algui::PathBuilder fg_path;
            fg_path.move_to(x0, ty).quad_to(cpx, cpy, kx, ky);
            stroke_path_ex(cv, fg_path, rgba(0x38, 0xBD, 0xF8), 6.0f, -1.0f, 1.0f, 1.8f);

            // 速度随动倾角数值气泡
            const float tilt = clampf(c.s1.velocity * 14.0f, -22.0f, 22.0f);
            const float tip_y = ky - 26.0f;
            alg_canvas_push_rotation(cv, tilt, kx, ky - 10.0f);
            const alg_rect pill{kx - 20.0f, tip_y - 10.0f, 40.0f, 20.0f};
            alg_canvas_fill_round_rect_gradient(cv, &pill, 8.0f, rgba(0x63, 0x66, 0xF1), rgba(0x06, 0xB6, 0xD4), 1);
            char buf[12];
            std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int32_t>(std::lround(t * 100.0f)));
            alg_canvas_draw_text_sized(cv, owner, buf, &pill, rgba(255, 255, 255),
                                       ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 10.0f);
            alg_canvas_pop_rotation(cv);

            const float kr = 8.5f + (c.hovered ? 1.5f : 0.0f);
            const alg_rect halo{kx - kr - 4.0f, ky - kr - 4.0f, (kr + 4.0f) * 2.0f, (kr + 4.0f) * 2.0f};
            alg_canvas_fill_ellipse(cv, &halo, with_alpha(rgba(0x38, 0xBD, 0xF8), 0.22f));
            const alg_rect knob{kx - kr, ky - kr, kr * 2.0f, kr * 2.0f};
            alg_canvas_fill_ellipse(cv, &knob, rgba(255, 255, 255));
            const alg_rect core{kx - 4.0f, ky - 4.0f, 8.0f, 8.0f};
            alg_canvas_fill_ellipse(cv, &core, rgba(0x63, 0x66, 0xF1));
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 152 旋钮音量控制 Volume Knob
    // ------------------------------------------------------------------------
    {
        Card card = make_card(152, "旋钮音量控制", "Volume Knob", "点击刻度调音量");
        card.input_width = card.input_height = [](float) { return 80.f; };
        card.on_init = [](Card& c) {
            alg_spring_init(&c.s1, 0.68f, 0.30f, 0.62f);
            alg_spring_init(&c.s2, 0.0f, 0.25f, 0.65f);
        };
        card.on_hover = [](Card& c, bool enter, float, float) {
            alg_spring_set_target(&c.s2, enter ? 1.0f : 0.0f);
        };
        card.on_click = [](Card& c, float nx, float ny) {
            const float dx = nx - .5f, dy = ny - .5f;
            if (dx * dx + dy * dy < .01f) return;
            // The scale covers 270 degrees, with noon at half volume.
            const float turn = std::atan2(dx, -dy) / (1.5f * kPi);
            alg_spring_set_target(&c.s1, clampf(.5f + turn, 0.f, 1.f));
            alg_spring_impulse(&c.s2, 4.5f);
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f;
            const float r_out = 31.0f;
            const float t = clampf(c.s1.value, 0.f, 1.f);
            const alg_rect ring_r{cx - r_out, cy - r_out, r_out * 2.0f, r_out * 2.0f};
            alg_canvas_fill_ring_sector(cv, &ring_r, r_out - 5.5f, 135.0f, 270.0f, th.muted);

            const alg_color arc_col = (t < 0.75f)
                ? lerp_color(rgba(0x06, 0xB6, 0xD4), rgba(0x63, 0x66, 0xF1), t / 0.75f)
                : lerp_color(rgba(0x63, 0x66, 0xF1), rgba(0xF4, 0x3F, 0x5E), (t - 0.75f) / 0.25f);
            const float sweep = 270.0f * t;
            if (sweep > 1.0f) {
                alg_canvas_fill_ring_sector(cv, &ring_r, r_out - 5.5f, 135.0f, sweep, arc_col);
            }

            // 外圈刻度点
            for (int32_t i = 0; i <= 8; ++i) {
                const float f = static_cast<float>(i) / 8.0f;
                const float ang = (135.0f + 270.0f * f) * (kPi / 180.0f);
                const float tx = cx + std::cos(ang) * (r_out + 6.0f);
                const float ty = cy + std::sin(ang) * (r_out + 6.0f);
                const alg_rect dot{tx - 1.6f, ty - 1.6f, 3.2f, 3.2f};
                alg_canvas_fill_ellipse(cv, &dot, f <= t + 0.02f ? arc_col : with_alpha(th.subtext, 0.35f));
            }

            // 旋钮主体
            const float rd = 21.0f + clampf(c.s2.value, 0.0f, 1.2f) * 1.2f;
            const alg_rect dial{cx - rd, cy - rd, rd * 2.0f, rd * 2.0f};
            alg_canvas_draw_round_rect_shadow(cv, &dial, rd, 0.0f, 4.0f, 7.0f, 0.0f,
                                              with_alpha(rgba(0, 0, 0), th.dark ? 0.45f : 0.16f));
            alg_canvas_fill_round_rect_gradient(cv, &dial, rd,
                                                th.dark ? rgba(0x2B, 0x31, 0x45) : rgba(0xFF, 0xFF, 0xFF),
                                                th.dark ? rgba(0x18, 0x1C, 0x28) : rgba(0xE6, 0xEC, 0xF5), 0);
            alg_canvas_stroke_round_rect(cv, &dial, rd, with_alpha(arc_col, 0.55f), 1.2f);

            // 指针亮珠
            const float pang = (135.0f + sweep) * (kPi / 180.0f);
            const float px = cx + std::cos(pang) * (rd - 6.0f);
            const float py = cy + std::sin(pang) * (rd - 6.0f);
            const alg_rect ind{px - 2.6f, py - 2.6f, 5.2f, 5.2f};
            alg_canvas_fill_ellipse(cv, &ind, arc_col);

            char buf[12];
            std::snprintf(buf, sizeof(buf), "%d", static_cast<int32_t>(std::lround(t * 100.0f)));
            alg_canvas_draw_text_sized(cv, owner, buf, &dial, th.text,
                                       ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 11.5f);
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 153 星级扫选评价 Star Rating
    // ------------------------------------------------------------------------
    {
        Card card = make_card(153, "星级扫选评价", "Star Rating", "扫过预览 / 点击评星");
        card.input_width = five_icon_width;
        card.on_init = [](Card& c) {
            c.seg = 4;
            alg_spring_init(&c.s1, 4.0f, 0.28f, 0.58f);
            alg_spring_init(&c.s2, 0.0f, 0.34f, 0.55f);
        };
        card.on_click = [](Card& c, float nx, float) {
            c.seg = segment_at(nx, 5) + 1;
            alg_spring_set_target(&c.s1, static_cast<float>(c.seg));
            alg_spring_snap(&c.s2, 1.0f);
            alg_spring_set_target(&c.s2, 0.0f);
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f - 8.0f;
            const float step = c.input_width(stage.w) / 5.f;
            const float x0 = cx - step * 2.0f;
            const int32_t preview = c.hovered ? segment_at(c.mx, 5) + 1 : c.seg;
            const float burst = clampf(c.s2.value, 0.0f, 1.0f);

            for (int32_t i = 0; i < 5; ++i) {
                const float sx = x0 + static_cast<float>(i) * step;
                const float fill_t = clampf(c.s1.value - static_cast<float>(i), 0.0f, 1.0f);
                const bool hov_lit = c.hovered && (i < preview);
                const float lit = c.hovered ? (hov_lit ? 1.f : 0.f) : fill_t;
                const float pop = (i + 1 == c.seg) ? (1.0f + burst * 0.34f) : (1.0f + (hov_lit ? 0.08f : 0.0f));
                const float sc = clampf(pop, 0.5f, 1.5f);

                if (i + 1 == c.seg && burst > 0.04f) {
                    for (int32_t k = 0; k < 6; ++k) {
                        const float ang = static_cast<float>(k) * (kPi / 3.0f) + 0.3f;
                        const float dist = 11.0f + (1.0f - burst) * 10.0f;
                        const alg_rect sp{sx + std::cos(ang) * dist - 1.8f,
                                          cy + std::sin(ang) * dist - 1.8f, 3.6f, 3.6f};
                        alg_canvas_fill_ellipse(cv, &sp, with_alpha(rgba(0xFB, 0xBF, 0x24), burst));
                    }
                }

                alg_canvas_push_scale(cv, sc, sc, sx, cy);
                const alg_color fill_col = lerp_color(th.muted, rgba(0xF5, 0x9E, 0x0B), lit);
                const alg_color edge_col = lerp_color(th.card_border, rgba(0xFB, 0xBF, 0x24), lit);
                draw_star(cv, sx, cy, 11.5f, 5.2f, fill_col, edge_col, 1.1f);
                alg_canvas_pop_scale(cv);
            }

            const alg_rect badge{cx - 34.0f, cy + 20.0f, 68.0f, 19.0f};
            alg_canvas_fill_round_rect(cv, &badge, 9.5f, th.surface);
            char buf[16];
            std::snprintf(buf, sizeof(buf), "%d.0 / 5", preview);
            alg_canvas_draw_text_sized(cv, owner, buf, &badge, rgba(0xF5, 0x9E, 0x0B),
                                       ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 10.0f);
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 154 密码强度条 Password Meter
    // ------------------------------------------------------------------------
    {
        Card card = make_card(154, "密码强度条", "Password Meter", "点击切换密码强度");
        card.on_init = [](Card& c) {
            c.seg = 2;
            alg_spring_init(&c.s1, 3.0f, 0.30f, 0.65f);
            alg_spring_init(&c.s2, 0.0f, 0.28f, 0.55f);
        };
        card.on_click = [](Card& c, float, float) {
            c.seg = (c.seg + 1) % 4;
            alg_spring_set_target(&c.s1, static_cast<float>(c.seg + 1));
            alg_spring_snap(&c.s2, 1.0f);
            alg_spring_set_target(&c.s2, 0.0f);
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f;
            const float bw = minf(148.0f, stage.w - 14.0f);
            const float x0 = cx - bw * 0.5f;
            static constexpr alg_color kCols[4] = {
                rgba(0xF4, 0x3F, 0x5E), rgba(0xF5, 0x9E, 0x0B),
                rgba(0x06, 0xB6, 0xD4), rgba(0x10, 0xB9, 0x81)
            };
            static constexpr const char* kLabels[4] = {"弱密码", "中等强度", "安全较强", "极强加密"};
            static constexpr int32_t kDots[4] = {4, 7, 10, 13};
            const int32_t lvl = clampi(c.seg, 0, 3);
            const alg_color col = kCols[lvl];

            const alg_rect box{x0, cy - 26.0f, bw, 28.0f};
            alg_canvas_fill_round_rect(cv, &box, 8.0f, th.surface);
            alg_canvas_stroke_round_rect(cv, &box, 8.0f, with_alpha(col, 0.55f), 1.2f);
            const int32_t nd = kDots[lvl];
            for (int32_t i = 0; i < nd; ++i) {
                const float dx = box.x + 11.0f + static_cast<float>(i) * 8.2f;
                if (dx > box.x + bw - 26.0f) break;
                const alg_rect dr{dx - 2.3f, box.y + 11.7f, 4.6f, 4.6f};
                alg_canvas_fill_ellipse(cv, &dr, th.text);
            }
            const float spop = 1.0f + clampf(c.s2.value, 0.0f, 1.0f) * 0.25f;
            const alg_rect sh_dot{box.x + bw - 21.0f, box.y + 6.0f, 16.0f, 16.0f};
            alg_canvas_push_scale(cv, spop, spop, sh_dot.x + 8.0f, sh_dot.y + 8.0f);
            alg_canvas_fill_ellipse(cv, &sh_dot, with_alpha(col, 0.22f));
            if (lvl == 3) {
                draw_check(cv, sh_dot.x + 8.0f, sh_dot.y + 8.0f, 8.5f, col, 1.8f);
            } else {
                const alg_rect cdot{sh_dot.x + 5.5f, sh_dot.y + 5.5f, 5.0f, 5.0f};
                alg_canvas_fill_ellipse(cv, &cdot, col);
            }
            alg_canvas_pop_scale(cv);

            // 4 段弹性强度条
            const float gap = 4.0f;
            const float sw = (bw - gap * 3.0f) * 0.25f;
            const float bar_y = cy + 9.0f;
            for (int32_t i = 0; i < 4; ++i) {
                const alg_rect tr{x0 + static_cast<float>(i) * (sw + gap), bar_y, sw, 6.0f};
                alg_canvas_fill_round_rect(cv, &tr, 3.0f, th.muted);
                const float fill = clampf(c.s1.value - static_cast<float>(i), 0.0f, 1.0f);
                if (fill > 0.02f) {
                    const alg_rect fr{tr.x, tr.y, tr.w * fill, tr.h};
                    alg_canvas_fill_round_rect(cv, &fr, 3.0f, col);
                }
            }

            const alg_rect lrect{x0, bar_y + 11.0f, bw * 0.65f, 16.0f};
            const alg_rect rrect{x0 + bw * 0.60f, bar_y + 11.0f, bw * 0.40f, 16.0f};
            alg_canvas_draw_text_sized(cv, owner, kLabels[lvl], &lrect, col,
                                       ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 10.0f);
            char nbuf[16];
            std::snprintf(nbuf, sizeof(nbuf), "%d/4", lvl + 1);
            alg_canvas_draw_text_sized(cv, owner, nbuf, &rrect, th.subtext,
                                       ALG_ALIGN_RIGHT, ALG_VALIGN_MIDDLE, 10.0f);
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 155 验证码格子 OTP Boxes
    // ------------------------------------------------------------------------
    {
        Card card = make_card(155, "验证码格子", "OTP Boxes", "点击逐格输入验证码");
        card.on_init = [](Card& c) {
            c.counter = 3;
            c.seg = 0;
            alg_spring_init(&c.s1, 3.0f, 0.26f, 0.65f);
            alg_spring_init(&c.s2, 0.0f, 0.24f, 0.50f);
        };
        card.on_click = [](Card& c, float, float) {
            c.counter = (c.counter + 1) % 5;
            if (c.counter == 0) c.seg = (c.seg + 1) % 4;
            alg_spring_set_target(&c.s1, static_cast<float>(c.counter));
            alg_spring_snap(&c.s2, 1.0f);
            alg_spring_set_target(&c.s2, 0.0f);
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float time_s) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f - 6.0f;
            const float gap = 6.0f;
            const float bs = minf(31.0f, (stage.w - 18.0f - gap * 3.0f) * 0.25f);
            const float total_w = bs * 4.0f + gap * 3.0f;
            const float x0 = cx - total_w * 0.5f;
            static constexpr const char* kCodes[4] = {"4829", "7315", "9046", "2581"};
            const char* code = kCodes[clampi(c.seg, 0, 3)];
            const bool done = (c.counter >= 4);
            const float pop = clampf(c.s2.value, 0.0f, 1.0f);

            for (int32_t i = 0; i < 4; ++i) {
                const alg_rect br{x0 + static_cast<float>(i) * (bs + gap), cy - bs * 0.5f, bs, bs + 4.0f};
                const bool filled = (i < c.counter);
                const bool active = (!done && i == c.counter);
                const float sc = (filled && i == c.counter - 1) ? (1.0f + pop * 0.14f) : 1.0f;
                alg_canvas_push_scale(cv, sc, sc, br.x + br.w * 0.5f, br.y + br.h * 0.5f);

                if (active) {
                    alg_canvas_draw_round_rect_shadow(cv, &br, 8.0f, 0.0f, 0.0f, 6.0f, 0.5f,
                                                      with_alpha(th.accent, 0.35f));
                }
                const alg_color bg = done ? with_alpha(rgba(0x10, 0xB9, 0x81), th.dark ? 0.16f : 0.10f) : th.surface;
                const alg_color bd = done ? rgba(0x10, 0xB9, 0x81) : (active ? th.accent : th.card_border);
                alg_canvas_fill_round_rect(cv, &br, 8.0f, bg);
                alg_canvas_stroke_round_rect(cv, &br, 8.0f, bd, active || done ? 1.6f : 1.0f);

                if (filled) {
                    char ch[2] = {code[i], '\0'};
                    alg_canvas_draw_text_sized(cv, owner, ch, &br,
                                               done ? rgba(0x10, 0xB9, 0x81) : th.text,
                                               ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 15.0f);
                } else if (active && std::sin(time_s * 6.5f) > -0.1f) {
                    const alg_rect caret{br.x + br.w * 0.5f - 1.0f, br.y + 8.0f, 2.0f, br.h - 16.0f};
                    alg_canvas_fill_round_rect(cv, &caret, 1.0f, th.accent);
                }
                alg_canvas_pop_scale(cv);
            }

            const alg_rect cap{cx - 64.0f, cy + bs * 0.5f + 10.0f, 128.0f, 16.0f};
            alg_canvas_draw_text_sized(cv, owner, done ? "验证通过 ✓" : "输入 4 位动态码", &cap,
                                       done ? rgba(0x10, 0xB9, 0x81) : th.subtext,
                                       ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 10.0f);
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 156 错误抖动框 Shake Input
    // ------------------------------------------------------------------------
    {
        Card card = make_card(156, "错误抖动框", "Shake Input", "点击触发欠阻尼抖动");
        card.on_init = [](Card& c) {
            c.toggled = true;
            c.f1 = 0.0f;
            alg_spring_init(&c.s1, 0.0f, 0.14f, 0.19f);
            alg_spring_init(&c.s2, 0.85f, 0.35f, 0.78f);
        };
        card.on_click = [](Card& c, float, float) {
            c.toggled = true;
            c.f1 = 2.0f;
            alg_spring_impulse(&c.s1, 140.0f);
            alg_spring_snap(&c.s2, 1.0f);
            alg_spring_set_target(&c.s2, 1.0f);
        };
        card.on_tick = [](Card& c, float dt_ms, float) {
            if (c.f1 > 0.0f) {
                c.f1 -= dt_ms * 0.001f;
                if (c.f1 <= 0.0f) {
                    alg_spring_set_target(&c.s2, 0.45f);
                }
            }
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f;
            const float bw = minf(148.0f, stage.w - 22.0f);
            const float dx = clampf(c.s1.value, -14.0f, 14.0f);
            const float err = clampf(c.s2.value, 0.0f, 1.0f);
            const alg_color red = rgba(0xF4, 0x3F, 0x5E);

            alg_canvas_push_translation(cv, dx, 0.0f);
            const alg_rect box{cx - bw * 0.5f, cy - 20.0f, bw, 32.0f};
            alg_canvas_draw_round_rect_shadow(cv, &box, 9.0f, 0.0f, 0.0f, 7.0f, 0.0f,
                                              with_alpha(red, err * 0.32f));
            alg_canvas_fill_round_rect(cv, &box, 9.0f,
                                       lerp_color(th.surface, with_alpha(red, th.dark ? 0.16f : 0.08f), err));
            alg_canvas_stroke_round_rect(cv, &box, 9.0f,
                                         lerp_color(th.card_border, red, err), 1.5f);

            const alg_rect txt{box.x + 10.0f, box.y, box.w - 34.0f, box.h};
            alg_canvas_draw_text_sized(cv, owner, "bad_email@", &txt, th.text,
                                       ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 11.0f);

            const alg_rect icon{box.x + box.w - 24.0f, box.y + 8.0f, 16.0f, 16.0f};
            alg_canvas_fill_ellipse(cv, &icon, with_alpha(red, 0.25f + 0.75f * err));
            alg_canvas_draw_text_sized(cv, owner, "!", &icon, rgba(255, 255, 255),
                                       ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 10.5f);
            alg_canvas_pop_translation(cv);

            const alg_rect msg{cx - bw * 0.5f + 4.0f, cy + 16.0f, bw - 8.0f, 16.0f};
            alg_canvas_draw_text_sized(cv, owner, "邮箱格式无效，请重填", &msg,
                                       lerp_color(th.subtext, red, err),
                                       ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 9.5f);
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 157 浮动标签框 Float Label
    // ------------------------------------------------------------------------
    {
        Card card = make_card(157, "浮动标签框", "Float Label", "点击聚焦上浮标签");
        card.on_init = [](Card& c) {
            c.toggled = true;
            alg_spring_init(&c.s1, 1.0f, 0.28f, 0.72f);
            alg_spring_init(&c.s2, 0.0f, 0.26f, 0.75f);
        };
        card.on_hover = [](Card& c, bool enter, float, float) {
            alg_spring_set_target(&c.s2, enter ? 1.0f : 0.0f);
        };
        card.on_click = [](Card& c, float, float) {
            c.toggled = !c.toggled;
            alg_spring_set_target(&c.s1, c.toggled ? 1.0f : 0.0f);
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float time_s) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f + 4.0f;
            const float bw = minf(148.0f, stage.w - 16.0f);
            const float t = clampf(c.s1.value, 0.0f, 1.0f);
            const float hov = clampf(c.s2.value, 0.0f, 1.0f);
            const alg_rect box{cx - bw * 0.5f, cy - 18.0f, bw, 36.0f};

            if (t > 0.05f) {
                alg_canvas_draw_round_rect_shadow(cv, &box, 9.0f, 0.0f, 0.0f, 7.0f, 0.0f,
                                                  with_alpha(th.accent, t * 0.28f));
            }
            alg_canvas_fill_round_rect(cv, &box, 9.0f, th.surface);
            alg_canvas_stroke_round_rect(cv, &box, 9.0f,
                                         lerp_color(th.card_border, th.accent, maxf(t, hov * 0.45f)),
                                         lerpf(1.0f, 1.6f, t));

            // 聚焦后显现输入文本与闪烁光标（晚于标签上浮淡入，避免过渡期重叠）
            const float val_a = clampf((t - 0.45f) / 0.55f, 0.0f, 1.0f);
            if (val_a > 0.02f) {
                alg_canvas_push_opacity(cv, val_a, nullptr);
                const alg_rect val_r{box.x + 12.0f, box.y + 4.0f, bw - 24.0f, box.h - 6.0f};
                alg_canvas_draw_text_sized(cv, owner, "hi@algui.dev", &val_r, th.text,
                                           ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 11.5f);
                if (std::sin(time_s * 6.0f) > 0.0f) {
                    const alg_rect cur{box.x + 88.0f, box.y + 11.5f, 1.8f, 14.0f};
                    alg_canvas_fill_round_rect(cv, &cur, 1.0f, th.accent);
                }
                alg_canvas_pop_layer(cv);
            }

            // 浮动标签与边框缺口背景
            const float ly = lerpf(box.y + box.h * 0.5f, box.y, t);
            const float lx = box.x + lerpf(12.0f, 10.0f, t);
            const float lsz = lerpf(11.5f, 9.0f, t);
            if (t > 0.45f) {
                const alg_rect mask{lx - 4.0f, ly - 6.0f, 56.0f, 12.0f};
                alg_canvas_fill_round_rect(cv, &mask, 4.0f,
                                           with_alpha(th.card_bg, val_a));
            }
            const alg_rect lbl{lx, ly - 8.0f, 96.0f, 16.0f};
            alg_canvas_draw_text_sized(cv, owner, "电子邮箱", &lbl,
                                       lerp_color(th.subtext, th.accent, t),
                                       ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, lsz);
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 158 标签输入弹入 Tag Input
    // ------------------------------------------------------------------------
    {
        Card card = make_card(158, "标签输入弹入", "Tag Input", "点击弹入/循环标签");
        card.on_init = [](Card& c) {
            c.counter = 3;
            alg_spring_init(&c.s1, 1.0f, 0.28f, 0.52f);
            alg_spring_init(&c.s2, 1.0f, 0.28f, 0.52f);
            alg_spring_init(&c.s3, 1.0f, 0.28f, 0.52f);
            alg_spring_init(&c.s4, 0.0f, 0.28f, 0.52f);
        };
        card.on_click = [](Card& c, float, float) {
            c.counter = (c.counter % 4) + 1;
            alg_spring* sp[4] = {&c.s1, &c.s2, &c.s3, &c.s4};
            for (int32_t i = 0; i < 4; ++i) {
                alg_spring_set_target(sp[i], i < c.counter ? 1.0f : 0.0f);
            }
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float time_s) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f;
            const float bw = minf(152.0f, stage.w - 12.0f);
            const float bh = 58.0f;
            const alg_rect box{cx - bw * 0.5f, cy - bh * 0.5f, bw, bh};
            alg_canvas_fill_round_rect(cv, &box, 10.0f, th.surface);
            alg_canvas_stroke_round_rect(cv, &box, 10.0f, th.card_border, 1.1f);

            static constexpr const char* kTags[4] = {"Rust", "AlGUI", "Skia", "2D/3D"};
            static constexpr alg_color kCols[4] = {
                rgba(0xF9, 0x73, 0x16), rgba(0x63, 0x66, 0xF1),
                rgba(0x06, 0xB6, 0xD4), rgba(0x10, 0xB9, 0x81)
            };
            const float vals[4] = {c.s1.value, c.s2.value, c.s3.value, c.s4.value};
            const float cw = (bw - 18.0f) * 0.5f;
            const float ch = 21.0f;

            for (int32_t i = 0; i < 4; ++i) {
                const int32_t col_i = i % 2;
                const int32_t row_i = i / 2;
                const float px = box.x + 6.0f + static_cast<float>(col_i) * (cw + 6.0f);
                const float py = box.y + 6.0f + static_cast<float>(row_i) * (ch + 4.0f);
                const float sc = clampf(vals[i], 0.0f, 1.25f);
                if (sc > 0.05f) {
                    const float pcx = px + cw * 0.5f;
                    const float pcy = py + ch * 0.5f;
                    alg_canvas_push_scale(cv, sc, sc, pcx, pcy);
                    const alg_rect pill{px, py, cw, ch};
                    alg_canvas_fill_round_rect(cv, &pill, ch * 0.5f, with_alpha(kCols[i], th.dark ? 0.24f : 0.14f));
                    alg_canvas_stroke_round_rect(cv, &pill, ch * 0.5f, with_alpha(kCols[i], 0.72f), 1.0f);
                    const alg_rect tr{px + 8.0f, py, cw - 20.0f, ch};
                    alg_canvas_draw_text_sized(cv, owner, kTags[i], &tr, kCols[i],
                                               ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 10.0f);
                    const alg_rect xdot{px + cw - 13.0f, pcy - 3.0f, 6.0f, 6.0f};
                    alg_canvas_fill_ellipse(cv, &xdot, with_alpha(kCols[i], 0.55f));
                    alg_canvas_pop_scale(cv);
                } else if (i == c.counter) {
                    const float blink = 0.45f + 0.55f * (0.5f + 0.5f * std::sin(time_s * 5.0f));
                    const alg_rect add{px, py, cw, ch};
                    alg_canvas_stroke_round_rect(cv, &add, ch * 0.5f, with_alpha(th.subtext, 0.35f * blink), 1.0f);
                    alg_canvas_draw_text_sized(cv, owner, "+ 添加", &add, with_alpha(th.subtext, 0.75f * blink),
                                               ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 9.5f);
                }
            }
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 159 弹性步进器 Spring Stepper
    // ------------------------------------------------------------------------
    {
        Card card = make_card(159, "弹性步进器", "Spring Stepper", "点左减 / 点右加");
        card.on_init = [](Card& c) {
            c.counter = 12;
            alg_spring_init(&c.s1, 0.0f, 0.24f, 0.44f);
            alg_spring_init(&c.s2, 1.0f, 0.22f, 0.48f);
            alg_spring_init(&c.s3, 0.0f, 0.28f, 0.65f);
        };
        card.on_click = [](Card& c, float nx, float) {
            const bool minus = nx < .5f;
            if (minus) {
                c.counter = clampi(c.counter - 1, 0, 99);
                alg_spring_impulse(&c.s1, -85.0f);
                alg_spring_snap(&c.s3, -1.0f);
            } else {
                c.counter = clampi(c.counter + 1, 0, 99);
                alg_spring_impulse(&c.s1, 85.0f);
                alg_spring_snap(&c.s3, 1.0f);
            }
            alg_spring_set_target(&c.s3, 0.0f);
            alg_spring_impulse(&c.s2, 4.8f);
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f;
            const float dx = clampf(c.s1.value, -12.0f, 12.0f);
            const float pw = 124.0f;
            const float ph = 40.0f;

            alg_canvas_push_translation(cv, dx, 0.0f);
            const alg_rect pill{cx - pw * 0.5f, cy - ph * 0.5f, pw, ph};
            alg_canvas_draw_round_rect_shadow(cv, &pill, ph * 0.5f, 0.0f, 4.0f, 8.0f, 0.0f,
                                              with_alpha(rgba(0, 0, 0), th.dark ? 0.35f : 0.12f));
            alg_canvas_fill_round_rect(cv, &pill, ph * 0.5f, th.surface);
            alg_canvas_stroke_round_rect(cv, &pill, ph * 0.5f, th.card_border, 1.2f);

            const float fl = clampf(-c.s3.value, 0.0f, 1.0f);
            const float fr = clampf(c.s3.value, 0.0f, 1.0f);
            const alg_rect lbtn{pill.x + 5.0f, cy - 15.0f, 30.0f, 30.0f};
            const alg_rect rbtn{pill.x + pw - 35.0f, cy - 15.0f, 30.0f, 30.0f};
            alg_canvas_fill_ellipse(cv, &lbtn, lerp_color(th.muted, rgba(0xF4, 0x3F, 0x5E), fl));
            alg_canvas_fill_ellipse(cv, &rbtn, lerp_color(th.accent, rgba(0x38, 0xBD, 0xF8), fr));

            algui::PathBuilder minus_p;
            minus_p.move_to(lbtn.x + 10.0f, cy).line_to(lbtn.x + 20.0f, cy);
            stroke_path_ex(cv, minus_p, fl > 0.3f ? rgba(255, 255, 255) : th.text, 2.2f);

            algui::PathBuilder plus_p;
            plus_p.move_to(rbtn.x + 10.0f, cy).line_to(rbtn.x + 20.0f, cy)
                  .move_to(rbtn.x + 15.0f, cy - 5.0f).line_to(rbtn.x + 15.0f, cy + 5.0f);
            stroke_path_ex(cv, plus_p, rgba(255, 255, 255), 2.2f);

            const float sc = clampf(c.s2.value, 0.72f, 1.42f);
            alg_canvas_push_scale(cv, sc, sc, cx, cy);
            char buf[12];
            std::snprintf(buf, sizeof(buf), "%d", c.counter);
            const alg_rect nr{cx - 24.0f, cy - 14.0f, 48.0f, 28.0f};
            alg_canvas_draw_text_sized(cv, owner, buf, &nr, th.text,
                                       ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 16.0f);
            alg_canvas_pop_scale(cv);
            alg_canvas_pop_translation(cv);
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 160 环形上传进度 Upload Ring
    // ------------------------------------------------------------------------
    {
        Card card = make_card(160, "环形上传进度", "Upload Ring", "点击启动/重置上传");
        card.on_init = [](Card& c) {
            c.f1 = 0.72f;
            c.toggled = false;
            alg_spring_init(&c.s1, 0.72f, 0.40f, 0.78f);
            alg_spring_init(&c.s2, 0.0f, 0.30f, 0.65f);
        };
        card.on_click = [](Card& c, float, float) {
            if (c.f1 >= 0.99f) {
                c.f1 = 0.05f;
                c.toggled = true;
                alg_spring_snap(&c.s1, 0.05f);
                alg_spring_set_target(&c.s2, 0.0f);
            } else {
                c.toggled = true;
                c.f1 = minf(1.0f, c.f1 + 0.14f);
            }
            alg_spring_set_target(&c.s1, c.f1);
        };
        card.on_tick = [](Card& c, float dt_ms, float) {
            if (c.toggled) {
                c.f1 = minf(1.0f, c.f1 + dt_ms * 0.00038f);
                alg_spring_set_target(&c.s1, c.f1);
                if (c.f1 >= 0.998f) {
                    c.toggled = false;
                    alg_spring_set_target(&c.s2, 1.0f);
                }
            }
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float time_s) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f;
            const float r = 31.0f;
            const float p = clampf(c.s1.value, 0.0f, 1.0f);
            const float done_t = clampf(c.s2.value, 0.0f, 1.0f);
            const alg_rect ring{cx - r, cy - r, r * 2.0f, r * 2.0f};
            alg_canvas_fill_ring_sector(cv, &ring, r - 6.0f, 0.0f, 360.0f, th.muted);

            const alg_color col = lerp_color(rgba(0x38, 0xBD, 0xF8), rgba(0x10, 0xB9, 0x81), done_t);
            const float sweep = 360.0f * p;
            if (sweep > 1.0f) {
                alg_canvas_fill_ring_sector(cv, &ring, r - 6.0f, -90.0f, sweep, col);
                const float ang = (-90.0f + sweep) * (kPi / 180.0f);
                const float tx = cx + std::cos(ang) * (r - 3.0f);
                const float ty = cy + std::sin(ang) * (r - 3.0f);
                const alg_rect tip{tx - 4.0f, ty - 4.0f, 8.0f, 8.0f};
                alg_canvas_fill_ellipse(cv, &tip, with_alpha(col, 0.45f));
            }

            if (done_t > 0.08f) {
                const alg_rect core{cx - 16.0f, cy - 16.0f, 32.0f, 32.0f};
                alg_canvas_fill_ellipse(cv, &core, with_alpha(rgba(0x10, 0xB9, 0x81), done_t * 0.18f));
                draw_check(cv, cx, cy, 18.0f, rgba(0x10, 0xB9, 0x81), 2.8f, done_t);
            } else {
                const float bob = std::sin(time_s * 5.0f) * (c.toggled ? 2.8f : 1.0f);
                algui::PathBuilder arr;
                arr.move_to(cx, cy - 11.0f + bob).line_to(cx, cy + 2.0f + bob)
                   .move_to(cx - 5.5f, cy - 5.5f + bob).line_to(cx, cy - 11.0f + bob).line_to(cx + 5.5f, cy - 5.5f + bob);
                stroke_path_ex(cv, arr, col, 2.2f);
                char buf[12];
                std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int32_t>(std::lround(p * 100.0f)));
                const alg_rect pr{cx - 22.0f, cy + 6.0f, 44.0f, 14.0f};
                alg_canvas_draw_text_sized(cv, owner, buf, &pr, th.text,
                                           ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 10.0f);
            }
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 161 蠕虫加载条 Worm Loader
    // ------------------------------------------------------------------------
    {
        Card card = make_card(161, "蠕虫加载条", "Worm Loader", "点击切换配色与加速");
        card.on_init = [](Card& c) {
            c.seg = 0;
            c.f1 = 0.0f;
            alg_spring_init(&c.s1, 0.0f, 0.35f, 0.65f);
        };
        card.on_click = [](Card& c, float, float) {
            c.seg = (c.seg + 1) % 3;
            c.f1 += 0.22f;
            alg_spring_snap(&c.s1, 1.0f);
            alg_spring_set_target(&c.s1, 0.0f);
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float time_s) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f - 4.0f;
            const float tw = minf(142.0f, stage.w - 18.0f);
            const float thh = 10.0f + clampf(c.s1.value, 0.0f, 1.0f) * 2.5f;
            const alg_rect track{cx - tw * 0.5f, cy - thh * 0.5f, tw, thh};
            alg_canvas_fill_round_rect(cv, &track, thh * 0.5f, th.muted);

            for (int32_t i = 0; i < 5; ++i) {
                const float mx = track.x + 12.0f + (tw - 24.0f) * (static_cast<float>(i) / 4.0f);
                const alg_rect dot{mx - 1.5f, cy - 1.5f, 3.0f, 3.0f};
                alg_canvas_fill_ellipse(cv, &dot, with_alpha(th.subtext, 0.28f));
            }

            const float cyc = pos_fmod(time_s * 0.72f + c.f1, 1.0f);
            const float head = alg_easing_eval(ALG_EASE_OUT_CUBIC, clampf(cyc * 1.45f, 0.0f, 1.0f));
            const float tail = alg_easing_eval(ALG_EASE_IN_CUBIC, clampf((cyc - 0.28f) * 1.45f, 0.0f, 1.0f));
            const float x0 = track.x + tail * (tw - 20.0f);
            const float x1 = maxf(x0 + 20.0f, track.x + head * tw);
            const alg_rect worm{x0, track.y, minf(x1 - x0, track.x + tw - x0), thh};

            static constexpr alg_color kA[3] = {rgba(0x63, 0x66, 0xF1), rgba(0xF4, 0x3F, 0x5E), rgba(0x10, 0xB9, 0x81)};
            static constexpr alg_color kB[3] = {rgba(0x06, 0xB6, 0xD4), rgba(0xF5, 0x9E, 0x0B), rgba(0x38, 0xBD, 0xF8)};
            const int32_t idx = clampi(c.seg, 0, 2);
            alg_canvas_draw_round_rect_shadow(cv, &worm, thh * 0.5f, 0.0f, 0.0f, 6.0f, 0.0f,
                                              with_alpha(kB[idx], 0.45f));
            alg_canvas_fill_round_rect_gradient(cv, &worm, thh * 0.5f, kA[idx], kB[idx], 1);

            const alg_rect cap{cx - 48.0f, cy + 16.0f, 96.0f, 16.0f};
            alg_canvas_draw_text_sized(cv, owner, "同步数据流...", &cap, th.subtext,
                                       ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 10.0f);
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 162 三点弹跳加载 Bounce Dots
    // ------------------------------------------------------------------------
    {
        Card card = make_card(162, "三点弹跳加载", "Bounce Dots", "点击触发高跳冲击");
        card.on_init = [](Card& c) {
            c.seg = 0;
            alg_spring_init(&c.s1, 1.0f, 0.34f, 0.42f);
        };
        card.on_click = [](Card& c, float, float) {
            c.seg = (c.seg + 1) % 3;
            alg_spring_impulse(&c.s1, 4.5f);
        };
        card.on_paint = [](alg_canvas* cv, alg_widget, const Card& c,
                           const alg_rect& stage, const Theme& th, float time_s) {
            const float cx = stage.x + stage.w * 0.5f;
            const float base_y = stage.y + stage.h * 0.5f + 16.0f;
            const float boost = clampf(c.s1.value, 0.6f, 1.65f);
            static constexpr alg_color kPal[3][3] = {
                {rgba(0x63, 0x66, 0xF1), rgba(0x38, 0xBD, 0xF8), rgba(0xA8, 0x55, 0xF7)},
                {rgba(0xF4, 0x3F, 0x5E), rgba(0xF9, 0x73, 0x16), rgba(0xFB, 0xBF, 0x24)},
                {rgba(0x10, 0xB9, 0x81), rgba(0x06, 0xB6, 0xD4), rgba(0x3B, 0x82, 0xF6)}
            };
            const int32_t pal = clampi(c.seg, 0, 2);

            for (int32_t i = 0; i < 3; ++i) {
                const float dx = cx + static_cast<float>(i - 1) * 29.0f;
                const float ph = pos_fmod(time_s * 1.65f - static_cast<float>(i) * 0.18f, 1.0f);
                float arc = 0.0f;
                float sx = 1.0f;
                float sy = 1.0f;
                if (ph < 0.62f) {
                    const float u = ph / 0.62f;
                    arc = 4.0f * u * (1.0f - u);
                    const float stretch = std::fabs(1.0f - 2.0f * u);
                    sx = 1.0f - stretch * 0.12f;
                    sy = 1.0f + stretch * 0.16f;
                } else {
                    const float u = (ph - 0.62f) / 0.38f;
                    const float sq = std::sin(u * kPi) * 0.22f;
                    sx = 1.0f + sq;
                    sy = 1.0f - sq * 0.78f;
                }

                // 地面动态投影
                const float sh_w = lerpf(18.0f, 8.0f, arc);
                const float sh_a = lerpf(th.dark ? 0.45f : 0.22f, 0.06f, arc);
                const alg_rect sh{dx - sh_w * 0.5f, base_y + 7.0f, sh_w, 4.5f};
                alg_canvas_fill_ellipse(cv, &sh, with_alpha(rgba(0, 0, 0), sh_a));

                const float dy = base_y - arc * 28.0f * boost;
                const float r = 8.5f;
                alg_canvas_push_scale(cv, sx, sy, dx, dy);
                const alg_rect orb{dx - r, dy - r, r * 2.0f, r * 2.0f};
                alg_canvas_fill_ellipse_gradient(cv, &orb, lerp_color(kPal[pal][i], rgba(255, 255, 255), 0.38f),
                                                 kPal[pal][i]);
                alg_canvas_pop_scale(cv);
            }
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 163 交替块加载 Block Loader
    // ------------------------------------------------------------------------
    {
        Card card = make_card(163, "交替块加载", "Block Loader", "点击反转轮换方向");
        card.on_init = [](Card& c) {
            c.toggled = false;
            alg_spring_init(&c.s1, 1.0f, 0.28f, 0.50f);
        };
        card.on_click = [](Card& c, float, float) {
            c.toggled = !c.toggled;
            alg_spring_impulse(&c.s1, 3.8f);
        };
        card.on_paint = [](alg_canvas* cv, alg_widget, const Card& c,
                           const alg_rect& stage, const Theme& th, float time_s) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f;
            const float sc = clampf(c.s1.value, 0.72f, 1.32f);
            alg_canvas_push_scale(cv, sc, sc, cx, cy);

            const float box_s = 58.0f;
            const alg_rect frame{cx - box_s * 0.5f, cy - box_s * 0.5f, box_s, box_s};
            alg_canvas_fill_round_rect(cv, &frame, 13.0f, th.surface);
            alg_canvas_stroke_round_rect(cv, &frame, 13.0f, th.card_border, 1.1f);

            // 4 个 2x2 槽位（顺时针循环）
            const float off = 12.0f;
            const float sx[4] = {cx - off, cx + off, cx + off, cx - off};
            const float sy[4] = {cy - off, cy - off, cy + off, cy + off};
            static constexpr alg_color kCols[3] = {
                rgba(0x63, 0x66, 0xF1), rgba(0x06, 0xB6, 0xD4), rgba(0xF4, 0x3F, 0x5E)
            };

            const float speed = c.toggled ? -2.2f : 2.2f;
            const float t = pos_fmod(time_s * std::fabs(speed), 12.0f);
            const int32_t step = static_cast<int32_t>(std::floor(t));
            const float frac = alg_easing_eval(ALG_EASE_IN_OUT_CUBIC, t - std::floor(t));
            const int32_t dir = c.toggled ? -1 : 1;

            // 空槽位每拍前移 1 格，相邻块平滑滑入空槽
            const int32_t empty_slot = ((step * dir) % 4 + 4) % 4;
            const int32_t moving_from = ((empty_slot + dir) % 4 + 4) % 4;
            for (int32_t k = 0; k < 3; ++k) {
                const int32_t slot = ((empty_slot + (k + 1) * dir) % 4 + 4) % 4;
                float px = sx[slot];
                float py = sy[slot];
                float tile_sc = 1.0f;
                if (slot == moving_from) {
                    px = lerpf(sx[moving_from], sx[empty_slot], frac);
                    py = lerpf(sy[moving_from], sy[empty_slot], frac);
                    tile_sc = 1.0f - std::sin(frac * kPi) * 0.14f;
                }
                const int32_t col_idx = ((k + step) % 3 + 3) % 3;
                const float ts = 20.0f * tile_sc;
                const alg_rect tile{px - ts * 0.5f, py - ts * 0.5f, ts, ts};
                alg_canvas_fill_round_rect(cv, &tile, 6.0f, kCols[col_idx]);
            }
            alg_canvas_pop_scale(cv);
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 164 骨架屏扫光 Skeleton Shimmer
    // ------------------------------------------------------------------------
    {
        Card card = make_card(164, "骨架屏扫光", "Skeleton Shimmer", "点击切换加载完成态");
        card.on_init = [](Card& c) {
            c.toggled = false;
            alg_spring_init(&c.s1, 0.0f, 0.34f, 0.78f);
        };
        card.on_click = [](Card& c, float, float) {
            c.toggled = !c.toggled;
            alg_spring_set_target(&c.s1, c.toggled ? 1.0f : 0.0f);
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float time_s) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f;
            const float cw = minf(152.0f, stage.w - 12.0f);
            const float ch = 66.0f;
            const alg_rect card_r{cx - cw * 0.5f, cy - ch * 0.5f, cw, ch};
            const float rev = clampf(c.s1.value, 0.0f, 1.0f);

            alg_canvas_fill_round_rect(cv, &card_r, 11.0f, th.surface);
            alg_canvas_stroke_round_rect(cv, &card_r, 11.0f, th.card_border, 1.0f);
            alg_canvas_push_clip_round_rect(cv, &card_r, 11.0f);

            const alg_rect av{card_r.x + 10.0f, card_r.y + 12.0f, 28.0f, 28.0f};
            const alg_rect l1{card_r.x + 46.0f, card_r.y + 14.0f, cw - 60.0f, 10.0f};
            const alg_rect l2{card_r.x + 46.0f, card_r.y + 30.0f, (cw - 60.0f) * 0.65f, 8.0f};
            const alg_rect bar{card_r.x + 10.0f, card_r.y + 47.0f, cw - 20.0f, 10.0f};

            if (rev < 0.98f) {
                alg_canvas_push_opacity(cv, 1.0f - rev, nullptr);
                alg_canvas_fill_ellipse(cv, &av, th.muted);
                alg_canvas_fill_round_rect(cv, &l1, 5.0f, th.muted);
                alg_canvas_fill_round_rect(cv, &l2, 4.0f, th.muted);
                alg_canvas_fill_round_rect(cv, &bar, 5.0f, th.muted);

                // 倾斜光带扫光
                const float sweep = pos_fmod(time_s * 0.78f, 1.45f) - 0.25f;
                const float sx = card_r.x + sweep * cw;
                const float pos[3] = {0.0f, 0.5f, 1.0f};
                const alg_color hi = th.dark ? rgba(255, 255, 255, 58) : rgba(255, 255, 255, 195);
                const alg_color cols[3] = {rgba(255, 255, 255, 0), hi, rgba(255, 255, 255, 0)};
                alg_canvas_fill_round_rect_gradient_stops(cv, &card_r, 11.0f, pos, cols, 3,
                                                          sx - 34.0f, card_r.y, sx + 34.0f, card_r.y + 22.0f, 0);
                alg_canvas_pop_layer(cv);
            }

            if (rev > 0.04f) {
                alg_canvas_push_opacity(cv, rev, nullptr);
                alg_canvas_fill_round_rect_gradient(cv, &av, 14.0f, rgba(0x63, 0x66, 0xF1), rgba(0x06, 0xB6, 0xD4), 1);
                alg_canvas_draw_text_sized(cv, owner, "A", &av, rgba(255, 255, 255),
                                           ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 12.0f);
                const alg_rect t1{l1.x, card_r.y + 11.0f, l1.w + 8.0f, 15.0f};
                const alg_rect t2{l2.x, card_r.y + 27.0f, l1.w + 8.0f, 13.0f};
                alg_canvas_draw_text_sized(cv, owner, "AlGUI 卡片", &t1, th.text,
                                           ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 11.0f);
                alg_canvas_draw_text_sized(cv, owner, "数据已加载", &t2, th.subtext,
                                           ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 9.5f);
                alg_canvas_fill_round_rect_gradient(cv, &bar, 5.0f,
                                                    with_alpha(rgba(0x10, 0xB9, 0x81), 0.30f),
                                                    with_alpha(rgba(0x06, 0xB6, 0xD4), 0.30f), 1);
                alg_canvas_pop_layer(cv);
            }
            alg_canvas_pop_clip(cv);
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 165 通知堆叠滑入 Toast Stack
    // ------------------------------------------------------------------------
    {
        Card card = make_card(165, "通知堆叠滑入", "Toast Stack", "悬停展开 / 点击推入新通知");
        card.on_init = [](Card& c) {
            c.counter = 0;
            alg_spring_init(&c.s1, 0.0f, 0.32f, 0.68f);
            alg_spring_init(&c.s2, 1.0f, 0.30f, 0.58f);
        };
        card.on_hover = [](Card& c, bool enter, float, float) {
            alg_spring_set_target(&c.s1, enter ? 1.0f : 0.0f);
        };
        card.on_click = [](Card& c, float, float) {
            c.counter = (c.counter + 1) % 3;
            alg_spring_snap(&c.s2, 0.0f);
            alg_spring_set_target(&c.s2, 1.0f);
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f;
            const float tw = minf(146.0f, stage.w - 14.0f);
            const float thh = 24.0f;
            const float fan = clampf(c.s1.value, 0.0f, 1.0f);
            const float slide = clampf(c.s2.value, 0.0f, 1.2f);
            static constexpr const char* kTitles[3] = {"保存成功", "云端已同步", "收到新评论"};
            static constexpr alg_color kDots[3] = {
                rgba(0x10, 0xB9, 0x81), rgba(0x38, 0xBD, 0xF8), rgba(0xF5, 0x9E, 0x0B)
            };

            const float base_y = cy - lerpf(6.0f, 26.0f, fan);
            for (int32_t i = 2; i >= 0; --i) {
                const int32_t msg_i = (c.counter + i) % 3;
                const float sc = lerpf(1.0f - static_cast<float>(i) * 0.08f, 1.0f, fan);
                const float dy = static_cast<float>(i) * lerpf(9.0f, 24.0f, fan)
                               + (i == 0 ? -(1.0f - slide) * 16.0f : 0.0f);
                const float alpha = lerpf(1.0f - static_cast<float>(i) * 0.22f, 1.0f, fan)
                                  * (i == 0 ? clampf(slide, 0.15f, 1.0f) : 1.0f);
                const float py = base_y + dy;

                alg_canvas_push_opacity(cv, clampf(alpha, 0.05f, 1.0f), nullptr);
                alg_canvas_push_scale(cv, sc, sc, cx, py);
                const alg_rect r{cx - tw * 0.5f, py - thh * 0.5f, tw, thh};
                if (i == 0) {
                    alg_canvas_draw_round_rect_shadow(cv, &r, 8.0f, 0.0f, 4.0f, 7.0f, 0.0f,
                                                      with_alpha(rgba(0, 0, 0), th.dark ? 0.42f : 0.14f));
                }
                alg_canvas_fill_round_rect(cv, &r, 8.0f,
                                           i == 0 ? th.surface : lerp_color(th.surface, th.card_bg, 0.35f));
                alg_canvas_stroke_round_rect(cv, &r, 8.0f,
                                             i == 0 ? with_alpha(kDots[msg_i], 0.60f) : th.card_border, 1.1f);
                const alg_rect dot{r.x + 10.0f, py - 4.0f, 8.0f, 8.0f};
                alg_canvas_fill_ellipse(cv, &dot, kDots[msg_i]);
                const alg_rect tr{r.x + 24.0f, r.y, r.w - 32.0f, r.h};
                alg_canvas_draw_text_sized(cv, owner, kTitles[msg_i], &tr, th.text,
                                           ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 10.5f);
                alg_canvas_pop_scale(cv);
                alg_canvas_pop_layer(cv);
            }
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 166 正在输入气泡 Typing Dots
    // ------------------------------------------------------------------------
    {
        Card card = make_card(166, "正在输入气泡", "Typing Dots", "点击切换已发送消息");
        card.on_init = [](Card& c) {
            c.toggled = false;
            alg_spring_init(&c.s1, 0.0f, 0.30f, 0.62f);
            alg_spring_init(&c.s2, 1.0f, 0.26f, 0.48f);
        };
        card.on_click = [](Card& c, float, float) {
            c.toggled = !c.toggled;
            alg_spring_set_target(&c.s1, c.toggled ? 1.0f : 0.0f);
            alg_spring_impulse(&c.s2, 3.8f);
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float time_s) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f;
            const float t = clampf(c.s1.value, 0.0f, 1.0f);
            const float sc = clampf(c.s2.value, 0.78f, 1.24f);

            // 左侧发送者头像
            const alg_rect av{cx - 58.0f, cy - 11.0f, 24.0f, 24.0f};
            alg_canvas_fill_round_rect_gradient(cv, &av, 12.0f, rgba(0xA8, 0x55, 0xF7), rgba(0x63, 0x66, 0xF1), 1);
            alg_canvas_draw_text_sized(cv, owner, "AI", &av, rgba(255, 255, 255),
                                       ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 9.5f);

            const float bw = lerpf(70.0f, 94.0f, t);
            const float bh = 34.0f;
            const float bx = cx - 26.0f;
            const float by = cy - bh * 0.5f;
            alg_canvas_push_scale(cv, sc, sc, bx + bw * 0.5f, cy);

            const alg_color bcol = lerp_color(th.surface, th.accent, t);
            const alg_rect bub{bx, by, bw, bh};
            alg_canvas_fill_round_rect(cv, &bub, 14.0f, bcol);
            if (t < 0.8f) {
                alg_canvas_stroke_round_rect(cv, &bub, 14.0f, with_alpha(th.card_border, 1.0f - t), 1.1f);
            }
            const alg_point tail[3] = {
                {bx + 2.0f, by + bh - 12.0f},
                {bx - 7.0f, by + bh - 4.0f},
                {bx + 12.0f, by + bh - 3.0f}
            };
            alg_canvas_fill_polygon(cv, tail, 3, bcol);

            if (t < 0.5f) {
                const float fade = 1.0f - t * 2.0f;
                for (int32_t i = 0; i < 3; ++i) {
                    const float wave = std::sin(time_s * 5.2f - static_cast<float>(i) * 0.9f);
                    const float dy = -maxf(0.0f, wave) * 5.0f;
                    const float dr = 3.6f + maxf(0.0f, wave) * 0.9f;
                    const float dx = bx + 19.0f + static_cast<float>(i) * 16.0f;
                    const alg_rect dot{dx - dr, cy + dy - dr, dr * 2.0f, dr * 2.0f};
                    alg_canvas_fill_ellipse(cv, &dot,
                                            with_alpha(th.accent, fade * (0.45f + 0.55f * (0.5f + 0.5f * wave))));
                }
            } else {
                const float fade = (t - 0.5f) * 2.0f;
                alg_canvas_draw_text_sized(cv, owner, "收到，马上好!", &bub,
                                           with_alpha(rgba(255, 255, 255), fade),
                                           ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 10.5f);
            }
            alg_canvas_pop_scale(cv);
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 167 下拉刷新弧 Pull Refresh
    // ------------------------------------------------------------------------
    {
        Card card = make_card(167, "下拉刷新弧", "Pull Refresh", "悬停下拉 / 点击触发刷新");
        card.on_init = [](Card& c) {
            c.f1 = 0.0f;
            alg_spring_init(&c.s1, 0.52f, 0.34f, 0.54f);
            alg_spring_init(&c.s2, 1.0f, 0.35f, 0.72f);
        };
        card.on_hover = [](Card& c, bool enter, float, float) {
            if (c.f1 <= 0.0f) {
                alg_spring_set_target(&c.s1, enter ? 0.82f : 0.52f);
            }
        };
        card.on_click = [](Card& c, float, float) {
            c.f1 = 1.8f;
            alg_spring_set_target(&c.s1, 1.0f);
            alg_spring_impulse(&c.s1, 3.5f);
            alg_spring_snap(&c.s2, 2.8f);
            alg_spring_set_target(&c.s2, 1.0f);
        };
        card.on_tick = [](Card& c, float dt_ms, float) {
            if (c.f1 > 0.0f) {
                c.f1 -= dt_ms * 0.001f;
                if (c.f1 <= 0.0f) {
                    alg_spring_set_target(&c.s1, c.hovered ? 0.80f : 0.52f);
                }
            }
        };
        card.on_paint = [](alg_canvas* cv, alg_widget, const Card& c,
                           const alg_rect& stage, const Theme& th, float time_s) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f;
            const float vw = minf(142.0f, stage.w - 18.0f);
            const float vh = 74.0f;
            const alg_rect box{cx - vw * 0.5f, cy - vh * 0.5f, vw, vh};
            const float pull = clampf(c.s1.value, 0.15f, 1.25f);

            alg_canvas_fill_round_rect(cv, &box, 11.0f, th.surface);
            alg_canvas_push_clip_round_rect(cv, &box, 11.0f);

            // 顶部弹性下拉弧幕
            algui::PathBuilder canopy;
            canopy.move_to(box.x, box.y)
                  .line_to(box.x + vw, box.y)
                  .line_to(box.x + vw, box.y + 8.0f)
                  .quad_to(cx, box.y + 8.0f + pull * 42.0f, box.x, box.y + 8.0f)
                  .close();
            canopy.fill(cv, with_alpha(th.accent, th.dark ? 0.30f : 0.18f));

            // 列表内容行随下拉下移
            const float list_y = box.y + 38.0f + pull * 14.0f;
            const alg_rect r1{box.x + 14.0f, list_y, vw - 28.0f, 8.0f};
            const alg_rect r2{box.x + 14.0f, list_y + 13.0f, (vw - 28.0f) * 0.7f, 7.0f};
            alg_canvas_fill_round_rect(cv, &r1, 4.0f, th.muted);
            alg_canvas_fill_round_rect(cv, &r2, 3.5f, with_alpha(th.muted, 0.7f));

            // 旋转刷新圆球
            const float by = box.y + 13.0f + pull * 18.0f;
            const alg_rect badge{cx - 13.0f, by - 13.0f, 26.0f, 26.0f};
            alg_canvas_draw_round_rect_shadow(cv, &badge, 13.0f, 0.0f, 3.0f, 6.0f, 0.0f,
                                              with_alpha(rgba(0, 0, 0), th.dark ? 0.42f : 0.16f));
            alg_canvas_fill_ellipse(cv, &badge, th.card_bg);

            const float rot = time_s * (180.0f + clampf(c.s2.value, 1.0f, 3.0f) * 140.0f);
            alg_canvas_push_rotation(cv, rot, cx, by);
            algui::PathBuilder arc;
            const alg_rect oval{cx - 7.0f, by - 7.0f, 14.0f, 14.0f};
            arc.arc_to(oval, -90.0f, 235.0f);
            stroke_path_ex(cv, arc, th.accent, 2.4f);
            alg_canvas_pop_rotation(cv);

            alg_canvas_pop_clip(cv);
            alg_canvas_stroke_round_rect(cv, &box, 11.0f, th.card_border, 1.1f);
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 168 左滑删除行 Swipe Delete
    // ------------------------------------------------------------------------
    {
        Card card = make_card(168, "左滑删除行", "Swipe Delete", "点击左滑展开删除区");
        card.on_init = [](Card& c) {
            c.toggled = true;
            alg_spring_init(&c.s1, 1.0f, 0.30f, 0.65f);
            alg_spring_init(&c.s2, 0.0f, 0.22f, 0.40f);
        };
        card.on_click = [](Card& c, float, float) {
            c.toggled = !c.toggled;
            alg_spring_set_target(&c.s1, c.toggled ? 1.0f : 0.0f);
            alg_spring_impulse(&c.s2, c.toggled ? 12.0f : -6.0f);
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f;
            const float rw = minf(152.0f, stage.w - 14.0f);
            const float rh = 42.0f;
            const alg_rect tray{cx - rw * 0.5f, cy - rh * 0.5f, rw, rh};
            const float sw = clampf(c.s1.value, 0.0f, 1.08f);

            alg_canvas_push_clip_round_rect(cv, &tray, 10.0f);
            alg_canvas_fill_round_rect(cv, &tray, 10.0f, rgba(0xEF, 0x44, 0x44));

            // 右侧删除图标（随左滑展开居中放大并微摇）
            if (sw > 0.05f) {
                const float tx = tray.x + rw - 21.0f;
                const float tsc = clampf(0.55f + sw * 0.48f, 0.5f, 1.18f);
                alg_canvas_push_rotation(cv, clampf(c.s2.value * 8.0f, -18.0f, 18.0f), tx, cy);
                alg_canvas_push_scale(cv, tsc, tsc, tx, cy);
                draw_trash(cv, tx, cy, 12.5f, rgba(255, 255, 255));
                alg_canvas_pop_scale(cv);
                alg_canvas_pop_rotation(cv);
            }

            // 前景列表项（左端固定、右缘向左收拢露出完整删除区，图标与文字均不裁切）
            const float item_w = maxf(68.0f, rw - sw * 42.0f);
            const alg_rect item{tray.x, tray.y, item_w, rh};
            alg_canvas_fill_round_rect(cv, &item, 10.0f, th.surface);
            alg_canvas_stroke_round_rect(cv, &item, 10.0f, th.card_border, 1.1f);
            const alg_rect ico{item.x + 8.0f, cy - 11.0f, 22.0f, 22.0f};
            alg_canvas_fill_round_rect_gradient(cv, &ico, 6.0f, rgba(0x63, 0x66, 0xF1), rgba(0x8B, 0x5C, 0xF6), 1);
            alg_canvas_draw_text_sized(cv, owner, "F", &ico, rgba(255, 255, 255),
                                       ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 10.5f);
            const float text_w = maxf(24.0f, item.w - 42.0f);
            const alg_rect lbl{item.x + 36.0f, item.y + 4.0f, text_w, 18.0f};
            const alg_rect sub{item.x + 36.0f, item.y + 21.0f, text_w, 14.0f};
            alg_canvas_draw_text_sized(cv, owner, "设计稿 v2", &lbl, th.text,
                                       ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 11.0f);
            alg_canvas_draw_text_sized(cv, owner, "左滑归档", &sub, th.subtext,
                                       ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 9.0f);
            alg_canvas_pop_clip(cv);
            alg_canvas_stroke_round_rect(cv, &tray, 10.0f, with_alpha(th.card_border, 0.7f), 1.0f);
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 169 拖拽排序手柄 Drag Handle
    // ------------------------------------------------------------------------
    {
        Card card = make_card(169, "拖拽排序手柄", "Drag Handle", "悬停抬起 / 点击换位排序");
        card.on_init = [](Card& c) {
            c.seg = 1;
            alg_spring_init(&c.s1, 1.0f, 0.30f, 0.64f);
            alg_spring_init(&c.s2, 0.30f, 0.28f, 0.62f);
        };
        card.on_hover = [](Card& c, bool enter, float, float) {
            alg_spring_set_target(&c.s2, enter ? 1.0f : 0.30f);
        };
        card.on_click = [](Card& c, float, float) {
            c.seg = (c.seg + 1) % 3;
            alg_spring_set_target(&c.s1, static_cast<float>(c.seg));
            alg_spring_impulse(&c.s2, 5.0f);
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f;
            const float rw = minf(142.0f, stage.w - 18.0f);
            const float rh = 21.0f;
            const float pitch = 25.0f;
            const float top_y = cy - pitch;
            const float pos = clampf(c.s1.value, -0.2f, 2.2f);
            const float lift = clampf(c.s2.value, 0.0f, 1.3f);

            auto draw_row = [&](float y, const char* label, bool active) {
                const alg_rect r{cx - rw * 0.5f, y - rh * 0.5f, rw, rh};
                if (active) {
                    alg_canvas_push_rotation(cv, -1.6f * lift, cx, y);
                    const float sc = 1.0f + 0.045f * lift;
                    alg_canvas_push_scale(cv, sc, sc, cx, y);
                    alg_canvas_draw_round_rect_shadow(cv, &r, 7.0f, 0.0f, 4.0f + 3.0f * lift, 8.0f, 0.0f,
                                                      with_alpha(rgba(0, 0, 0), th.dark ? 0.50f : 0.20f));
                }
                alg_canvas_fill_round_rect(cv, &r, 7.0f,
                                           active ? lerp_color(th.card_bg, with_alpha(th.accent, th.dark ? 0.24f : 0.12f), 0.7f)
                                                  : th.surface);
                alg_canvas_stroke_round_rect(cv, &r, 7.0f, active ? th.accent : th.card_border, active ? 1.4f : 1.0f);

                // 6 点拖柄
                const alg_color gcol = active ? th.accent : with_alpha(th.subtext, 0.55f);
                for (int32_t gy = 0; gy < 3; ++gy) {
                    for (int32_t gx = 0; gx < 2; ++gx) {
                        const alg_rect gd{r.x + 9.0f + static_cast<float>(gx) * 4.5f,
                                          y - 4.5f + static_cast<float>(gy) * 4.2f, 2.2f, 2.2f};
                        alg_canvas_fill_ellipse(cv, &gd, gcol);
                    }
                }
                const alg_rect tr{r.x + 24.0f, r.y, r.w - 30.0f, r.h};
                alg_canvas_draw_text_sized(cv, owner, label, &tr, active ? th.text : th.subtext,
                                           ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 10.0f);
                if (active) {
                    alg_canvas_pop_scale(cv);
                    alg_canvas_pop_rotation(cv);
                }
            };

            // 两个被动槽位随活动行平滑避让
            const float slotA = clampf(1.0f - pos, 0.0f, 1.0f);
            const float slotC = 2.0f - clampf(pos - 1.0f, 0.0f, 1.0f);
            draw_row(top_y + slotA * pitch, "图层 A", false);
            draw_row(top_y + slotC * pitch, "图层 C", false);
            draw_row(top_y + pos * pitch, "图层 B · 拖拽中", true);
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 170 调色板色块 Color Swatch
    // ------------------------------------------------------------------------
    {
        Card card = make_card(170, "调色板色块", "Color Swatch", "点击色块选择主题色");
        card.input_width = five_icon_width;
        card.on_init = [](Card& c) {
            c.seg = 0;
            alg_spring_init(&c.s1, 0.0f, 0.28f, 0.60f);
            alg_spring_init(&c.s2, 1.0f, 0.24f, 0.48f);
        };
        card.on_click = [](Card& c, float nx, float) {
            c.seg = segment_at(nx, 5);
            alg_spring_set_target(&c.s1, static_cast<float>(c.seg));
            alg_spring_impulse(&c.s2, 4.2f);
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f - 10.0f;
            const float step = c.input_width(stage.w) / 5.f;
            const float x0 = cx - step * 2.0f;
            static constexpr alg_color kSwatches[5] = {
                rgba(0x63, 0x66, 0xF1), rgba(0xF4, 0x3F, 0x5E), rgba(0xF5, 0x9E, 0x0B),
                rgba(0x10, 0xB9, 0x81), rgba(0x06, 0xB6, 0xD4)
            };
            static constexpr const char* kHex[5] = {"#6366F1", "#F43F5E", "#F59E0B", "#10B981", "#06B6D4"};
            const int32_t sel = clampi(c.seg, 0, 4);

            for (int32_t i = 0; i < 5; ++i) {
                const float sx = x0 + static_cast<float>(i) * step;
                const float r = (i == sel) ? 10.5f : 9.5f;
                const alg_rect dot{sx - r, cy - r, r * 2.0f, r * 2.0f};
                alg_canvas_fill_ellipse(cv, &dot, kSwatches[i]);
                if (i == sel) {
                    const alg_rect inner{sx - 3.0f, cy - 3.0f, 6.0f, 6.0f};
                    alg_canvas_fill_ellipse(cv, &inner, rgba(255, 255, 255));
                }
            }

            // 弹簧滑动选中外环
            const float rx = x0 + clampf(c.s1.value, -0.3f, 4.3f) * step;
            const float rsc = clampf(c.s2.value, 0.78f, 1.32f);
            alg_canvas_push_scale(cv, rsc, rsc, rx, cy);
            const alg_rect ring{rx - 14.0f, cy - 14.0f, 28.0f, 28.0f};
            alg_canvas_stroke_round_rect(cv, &ring, 14.0f, kSwatches[sel], 2.0f);
            alg_canvas_pop_scale(cv);

            // 底部色值胶囊
            const alg_rect pill{cx - 42.0f, cy + 20.0f, 84.0f, 20.0f};
            alg_canvas_fill_round_rect(cv, &pill, 10.0f, with_alpha(kSwatches[sel], th.dark ? 0.22f : 0.14f));
            alg_canvas_stroke_round_rect(cv, &pill, 10.0f, with_alpha(kSwatches[sel], 0.65f), 1.0f);
            alg_canvas_draw_text_sized(cv, owner, kHex[sel], &pill, kSwatches[sel],
                                       ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 10.0f);
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 171 表情回应条 Emoji React
    // ------------------------------------------------------------------------
    {
        Card card = make_card(171, "表情回应条", "Emoji React", "点击弹出反应气泡");
        card.input_width = [](float w) { return maxf(1.f, minf(122.f, w - 36.f)); };
        card.on_init = [](Card& c) {
            c.seg = 0;
            c.counter = 12;
            alg_spring_init(&c.s1, 0.0f, 0.28f, 0.60f);
            alg_spring_init(&c.s2, 0.0f, 0.30f, 0.50f);
        };
        card.on_click = [](Card& c, float nx, float) {
            c.seg = segment_at(nx, 4);
            c.counter += 1;
            alg_spring_set_target(&c.s1, static_cast<float>(c.seg));
            alg_spring_snap(&c.s2, 1.0f);
            alg_spring_set_target(&c.s2, 0.0f);
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f - 6.0f;
            const float pw = c.input_width(stage.w) + 20.f;
            const float ph = 36.0f;
            const alg_rect bar{cx - pw * 0.5f, cy - ph * 0.5f, pw, ph};
            alg_canvas_draw_round_rect_shadow(cv, &bar, ph * 0.5f, 0.0f, 4.0f, 8.0f, 0.0f,
                                              with_alpha(rgba(0, 0, 0), th.dark ? 0.36f : 0.12f));
            alg_canvas_fill_round_rect(cv, &bar, ph * 0.5f, th.surface);
            alg_canvas_stroke_round_rect(cv, &bar, ph * 0.5f, th.card_border, 1.1f);

            static constexpr alg_color kCols[4] = {
                rgba(0xF4, 0x3F, 0x5E), rgba(0xF5, 0x9E, 0x0B),
                rgba(0x38, 0xBD, 0xF8), rgba(0x10, 0xB9, 0x81)
            };
            const float step = (pw - 20.0f) * 0.25f;
            const float x0 = bar.x + 10.0f + step * 0.5f;
            const float pop = clampf(c.s2.value, 0.0f, 1.0f);
            const int32_t sel = clampi(c.seg, 0, 3);

            // 滑动激活圆底
            const float ax = x0 + clampf(c.s1.value, 0.0f, 3.0f) * step;
            const alg_rect act{ax - 14.0f, cy - 14.0f, 28.0f, 28.0f};
            alg_canvas_fill_ellipse(cv, &act, with_alpha(kCols[sel], th.dark ? 0.24f : 0.16f));

            for (int32_t i = 0; i < 4; ++i) {
                const float ix = x0 + static_cast<float>(i) * step;
                const bool is_sel = (i == sel);
                const float jump = is_sel ? (-pop * 7.0f) : 0.0f;
                const float sc = is_sel ? (1.12f + pop * 0.28f) : 0.92f;
                alg_canvas_push_scale(cv, sc, sc, ix, cy + jump);
                if (i == 0) {
                    draw_heart(cv, ix, cy + jump, 7.5f, kCols[0]);
                } else if (i == 1) {
                    draw_star(cv, ix, cy + jump, 8.2f, 3.8f, kCols[1], rgba(0, 0, 0, 0), 0.0f);
                } else if (i == 2) {
                    algui::PathBuilder bolt;
                    bolt.move_to(ix + 1.5f, cy + jump - 7.5f)
                        .line_to(ix - 4.5f, cy + jump + 0.5f)
                        .line_to(ix + 0.5f, cy + jump + 0.5f)
                        .line_to(ix - 1.5f, cy + jump + 7.5f)
                        .line_to(ix + 4.5f, cy + jump - 0.5f)
                        .line_to(ix - 0.5f, cy + jump - 0.5f)
                        .close();
                    bolt.fill(cv, kCols[2]);
                } else {
                    const alg_rect face{ix - 7.0f, cy + jump - 7.0f, 14.0f, 14.0f};
                    alg_canvas_fill_ellipse(cv, &face, kCols[3]);
                    const alg_rect e1{ix - 3.3f, cy + jump - 2.6f, 2.0f, 2.0f};
                    const alg_rect e2{ix + 1.3f, cy + jump - 2.6f, 2.0f, 2.0f};
                    alg_canvas_fill_ellipse(cv, &e1, rgba(255, 255, 255));
                    alg_canvas_fill_ellipse(cv, &e2, rgba(255, 255, 255));
                    algui::PathBuilder sm;
                    sm.move_to(ix - 3.0f, cy + jump + 1.5f)
                      .quad_to(ix, cy + jump + 4.5f, ix + 3.0f, cy + jump + 1.5f);
                    stroke_path_ex(cv, sm, rgba(255, 255, 255), 1.5f);
                }
                alg_canvas_pop_scale(cv);
            }

            if (pop > 0.06f) {
                for (int32_t k = 0; k < 4; ++k) {
                    const float ang = -kPi * 0.85f + static_cast<float>(k) * 0.65f;
                    const float dist = 12.0f + (1.0f - pop) * 14.0f;
                    const alg_rect sp{ax + std::cos(ang) * dist - 2.0f,
                                      cy - 6.0f + std::sin(ang) * dist - 2.0f, 4.0f, 4.0f};
                    alg_canvas_fill_ellipse(cv, &sp, with_alpha(kCols[sel], pop));
                }
            }

            char buf[20];
            std::snprintf(buf, sizeof(buf), "已回应 · %d", c.counter);
            const alg_rect cnt{cx - 46.0f, bar.y + ph + 6.0f, 92.0f, 16.0f};
            alg_canvas_draw_text_sized(cv, owner, buf, &cnt, kCols[sel],
                                       ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 10.0f);
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 172 投票占比填充 Poll Fill
    // ------------------------------------------------------------------------
    {
        Card card = make_card(172, "投票占比填充", "Poll Fill", "点击对应选项投票");
        card.on_init = [](Card& c) {
            c.seg = 0;
            c.f1 = 0.68f;
            alg_spring_init(&c.s1, 0.68f, 0.40f, 0.72f);
        };
        card.on_click = [](Card& c, float, float ny) {
            c.seg = segment_at(ny, 2);
            c.f1 = (c.seg == 0) ? 0.74f : 0.28f;
            alg_spring_set_target(&c.s1, c.f1);
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f;
            const float bw = minf(152.0f, stage.w - 14.0f);
            const float bh = 27.0f;
            const float p0 = clampf(c.s1.value, 0.12f, 0.88f);
            const float ps[2] = {p0, 1.0f - p0};
            static constexpr const char* kOpts[2] = {"Rust 支持库", "C++20 原生"};
            static constexpr alg_color kCols[2] = {rgba(0x63, 0x66, 0xF1), rgba(0x06, 0xB6, 0xD4)};

            for (int32_t i = 0; i < 2; ++i) {
                const float by = cy + (i == 0 ? -30.0f : 4.0f);
                const bool voted = (c.seg == i);
                const alg_rect bar{cx - bw * 0.5f, by, bw, bh};
                alg_canvas_fill_round_rect(cv, &bar, 8.0f, th.surface);

                alg_canvas_push_clip_round_rect(cv, &bar, 8.0f);
                const alg_rect fill{bar.x, bar.y, bar.w * ps[i], bar.h};
                alg_canvas_fill_round_rect(cv, &fill, 0.0f,
                                           with_alpha(kCols[i], voted ? (th.dark ? 0.34f : 0.22f)
                                                                      : (th.dark ? 0.16f : 0.10f)));
                alg_canvas_pop_clip(cv);

                alg_canvas_stroke_round_rect(cv, &bar, 8.0f,
                                             voted ? kCols[i] : th.card_border, voted ? 1.4f : 1.0f);

                if (voted) {
                    const alg_rect cdot{bar.x + 8.0f, by + 7.5f, 12.0f, 12.0f};
                    alg_canvas_fill_ellipse(cv, &cdot, kCols[i]);
                    draw_check(cv, cdot.x + 6.0f, cdot.y + 6.0f, 6.5f, rgba(255, 255, 255), 1.5f);
                }
                const alg_rect lr{bar.x + (voted ? 24.0f : 10.0f), bar.y, bw - 56.0f, bh};
                alg_canvas_draw_text_sized(cv, owner, kOpts[i], &lr, th.text,
                                           ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 10.5f);
                char pbuf[12];
                std::snprintf(pbuf, sizeof(pbuf), "%d%%", static_cast<int32_t>(std::lround(ps[i] * 100.0f)));
                const alg_rect pr{bar.x + bw - 42.0f, bar.y, 34.0f, bh};
                alg_canvas_draw_text_sized(cv, owner, pbuf, &pr, voted ? kCols[i] : th.subtext,
                                           ALG_ALIGN_RIGHT, ALG_VALIGN_MIDDLE, 10.5f);
            }
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 173 倒计时环 Countdown Ring
    // ------------------------------------------------------------------------
    {
        Card card = make_card(173, "倒计时环", "Countdown Ring", "自动倒计时 / 点击切换紧急态");
        card.on_init = [](Card& c) {
            c.f1 = 7.4f;
            alg_spring_init(&c.s1, 1.0f, 0.28f, 0.48f);
        };
        card.on_click = [](Card& c, float, float) {
            c.f1 = (c.f1 > 4.0f) ? 2.6f : 10.0f;
            alg_spring_impulse(&c.s1, 4.8f);
        };
        card.on_tick = [](Card& c, float dt_ms, float) {
            c.f1 -= dt_ms * 0.001f;
            if (c.f1 <= 0.0f) {
                c.f1 = 10.0f;
                alg_spring_impulse(&c.s1, 4.0f);
            }
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float time_s) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f;
            const float frac = clampf(c.f1 / 10.0f, 0.0f, 1.0f);
            const float hb = (c.f1 < 3.0f) ? (1.0f + 0.06f * std::fabs(std::sin(time_s * 6.5f))) : 1.0f;
            const float sc = clampf(c.s1.value * hb, 0.78f, 1.28f);

            const alg_color col = (frac > 0.5f)
                ? lerp_color(rgba(0xF5, 0x9E, 0x0B), rgba(0x10, 0xB9, 0x81), (frac - 0.5f) * 2.0f)
                : lerp_color(rgba(0xF4, 0x3F, 0x5E), rgba(0xF5, 0x9E, 0x0B), frac * 2.0f);

            alg_canvas_push_scale(cv, sc, sc, cx, cy);
            const float r = 31.0f;
            const alg_rect ring{cx - r, cy - r, r * 2.0f, r * 2.0f};
            alg_canvas_fill_ring_sector(cv, &ring, r - 5.5f, 0.0f, 360.0f, th.muted);
            const float sweep = 360.0f * frac;
            if (sweep > 1.0f) {
                alg_canvas_fill_ring_sector(cv, &ring, r - 5.5f, -90.0f, sweep, col);
                const float ang = (-90.0f + sweep) * (kPi / 180.0f);
                const float tx = cx + std::cos(ang) * (r - 2.75f);
                const float ty = cy + std::sin(ang) * (r - 2.75f);
                const alg_rect tip{tx - 4.2f, ty - 4.2f, 8.4f, 8.4f};
                alg_canvas_fill_ellipse(cv, &tip, col);
            }

            char buf[8];
            std::snprintf(buf, sizeof(buf), "%02d", clampi(static_cast<int32_t>(std::ceil(c.f1)), 0, 10));
            const alg_rect nr{cx - 24.0f, cy - 14.0f, 48.0f, 20.0f};
            const alg_rect sr{cx - 24.0f, cy + 5.0f, 48.0f, 12.0f};
            alg_canvas_draw_text_sized(cv, owner, buf, &nr, th.text,
                                       ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 16.0f);
            alg_canvas_draw_text_sized(cv, owner, "SEC", &sr, col,
                                       ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 8.5f);
            alg_canvas_pop_scale(cv);
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 174 股价闪烁牌 Ticker Flash
    // ------------------------------------------------------------------------
    {
        Card card = make_card(174, "股价闪烁牌", "Ticker Flash", "实时跳价 / 点击触发涨跌闪烁");
        card.on_init = [](Card& c) {
            c.toggled = true;
            c.f1 = 184.20f;
            c.f2 = 2.4f;
            alg_spring_init(&c.s1, 0.72f, 0.42f, 0.85f);
            alg_spring_init(&c.s2, 0.0f, 0.24f, 0.50f);
        };
        card.on_click = [](Card& c, float, float) {
            c.toggled = !c.toggled;
            if (c.toggled) {
                c.f1 += 4.35f;
                c.f2 = 3.8f;
                alg_spring_impulse(&c.s2, -45.0f);
            } else {
                c.f1 -= 3.10f;
                c.f2 = -1.9f;
                alg_spring_impulse(&c.s2, 45.0f);
            }
            alg_spring_snap(&c.s1, 1.0f);
            alg_spring_set_target(&c.s1, 0.12f);
        };
        card.on_tick = [](Card& c, float dt_ms, float) {
            c.counter += static_cast<int32_t>(dt_ms);
            if (c.counter > 2600) {
                c.counter = 0;
                const float step = c.toggled ? 0.45f : -0.35f;
                c.f1 = clampf(c.f1 + step, 140.0f, 260.0f);
                alg_spring_snap(&c.s1, 0.65f);
                alg_spring_set_target(&c.s1, 0.12f);
            }
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f;
            const float bw = minf(152.0f, stage.w - 14.0f);
            const float bh = 54.0f;
            const alg_rect box{cx - bw * 0.5f, cy - bh * 0.5f, bw, bh};
            const alg_color col = c.toggled ? rgba(0x10, 0xB9, 0x81) : rgba(0xF4, 0x3F, 0x5E);
            const float fl = clampf(c.s1.value, 0.0f, 1.0f);

            alg_canvas_fill_round_rect(cv, &box, 10.0f, th.surface);
            alg_canvas_fill_round_rect(cv, &box, 10.0f, with_alpha(col, fl * (th.dark ? 0.28f : 0.18f)));
            alg_canvas_stroke_round_rect(cv, &box, 10.0f,
                                         lerp_color(th.card_border, col, 0.35f + 0.65f * fl), 1.3f);

            const alg_rect sym{box.x + 10.0f, box.y + 7.0f, 56.0f, 16.0f};
            alg_canvas_draw_text_sized(cv, owner, "ALGUI", &sym, th.subtext,
                                       ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 10.0f);

            const alg_rect badge{box.x + bw - 60.0f, box.y + 7.0f, 50.0f, 17.0f};
            alg_canvas_fill_round_rect(cv, &badge, 8.5f, with_alpha(col, 0.20f));
            char dbuf[16];
            std::snprintf(dbuf, sizeof(dbuf), "%+.1f%%", c.f2);
            alg_canvas_draw_text_sized(cv, owner, dbuf, &badge, col,
                                       ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 9.5f);

            const float ny = clampf(c.s2.value, -5.0f, 5.0f);
            char pbuf[20];
            std::snprintf(pbuf, sizeof(pbuf), "$%.2f", c.f1);
            const alg_rect pr{box.x + 10.0f, box.y + 25.0f + ny, bw - 36.0f, 22.0f};
            alg_canvas_draw_text_sized(cv, owner, pbuf, &pr, th.text,
                                       ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 15.0f);

            // 涨跌箭头三角
            const float ax = box.x + bw - 18.0f;
            const float ay = box.y + 36.0f + ny;
            const alg_point pts[3] = {
                {ax, c.toggled ? ay - 5.0f : ay + 5.0f},
                {ax - 5.0f, c.toggled ? ay + 4.0f : ay - 4.0f},
                {ax + 5.0f, c.toggled ? ay + 4.0f : ay - 4.0f}
            };
            alg_canvas_fill_polygon(cv, pts, 3, col);
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 175 文件拖放区 Drop Zone
    // ------------------------------------------------------------------------
    {
        Card card = make_card(175, "文件拖放区", "Drop Zone", "悬停浮起 / 点击模拟投递");
        card.on_init = [](Card& c) {
            c.toggled = false;
            alg_spring_init(&c.s1, 0.0f, 0.28f, 0.60f);
            alg_spring_init(&c.s2, 0.0f, 0.30f, 0.62f);
        };
        card.on_hover = [](Card& c, bool enter, float, float) {
            alg_spring_set_target(&c.s1, enter ? 1.0f : 0.0f);
        };
        card.on_click = [](Card& c, float, float) {
            c.toggled = !c.toggled;
            alg_spring_set_target(&c.s2, c.toggled ? 1.0f : 0.0f);
            alg_spring_impulse(&c.s1, 4.0f);
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float time_s) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f;
            const float dw = minf(144.0f, stage.w - 18.0f);
            const float dh = 66.0f;
            const float hov = clampf(c.s1.value, 0.0f, 1.2f);
            const float dropped = clampf(c.s2.value, 0.0f, 1.0f);
            const float sc = 1.0f + hov * 0.03f;

            alg_canvas_push_scale(cv, sc, sc, cx, cy);
            const alg_rect zone{cx - dw * 0.5f, cy - dh * 0.5f, dw, dh};
            const alg_color col = lerp_color(th.accent, rgba(0x10, 0xB9, 0x81), dropped);
            alg_canvas_fill_round_rect(cv, &zone, 11.0f,
                                       with_alpha(col, (th.dark ? 0.12f : 0.07f) + hov * 0.08f));

            const algui::PathBuilder bp = make_round_rect_path(zone, 11.0f);
            const float dash[2] = {6.0f, 4.0f};
            if (dropped > 0.7f) {
                stroke_path_ex(cv, bp, col, 1.6f);
            } else {
                stroke_path_ex(cv, bp, lerp_color(th.subtext, col, 0.45f + 0.55f * hov),
                               1.5f, -1.0f, 1.0f, 0.0f, dash, 2, -time_s * 18.0f);
            }

            if (dropped > 0.5f) {
                const alg_rect ok{cx - 12.0f, cy - 22.0f, 24.0f, 24.0f};
                alg_canvas_fill_ellipse(cv, &ok, rgba(0x10, 0xB9, 0x81));
                draw_check(cv, cx, cy - 10.0f, 12.0f, rgba(255, 255, 255), 2.2f);
                const alg_rect fn{cx - 56.0f, cy + 8.0f, 112.0f, 16.0f};
                alg_canvas_draw_text_sized(cv, owner, "demo.png 已就绪", &fn, rgba(0x10, 0xB9, 0x81),
                                           ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 10.0f);
            } else {
                const float lift = -hov * 5.0f + std::sin(time_s * 3.0f) * 1.5f;
                const alg_rect doc{cx - 10.0f, cy - 21.0f + lift, 20.0f, 22.0f};
                alg_canvas_fill_round_rect(cv, &doc, 4.0f, with_alpha(col, 0.22f));
                alg_canvas_stroke_round_rect(cv, &doc, 4.0f, col, 1.3f);
                algui::PathBuilder arr;
                arr.move_to(cx, cy - 6.0f + lift).line_to(cx, cy - 15.0f + lift)
                   .move_to(cx - 4.0f, cy - 11.0f + lift).line_to(cx, cy - 15.0f + lift).line_to(cx + 4.0f, cy - 11.0f + lift);
                stroke_path_ex(cv, arr, col, 1.8f);
                const alg_rect tip{cx - 56.0f, cy + 9.0f, 112.0f, 16.0f};
                alg_canvas_draw_text_sized(cv, owner, "拖放文件到此", &tip,
                                           lerp_color(th.subtext, col, hov),
                                           ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 10.0f);
            }
            alg_canvas_pop_scale(cv);
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 176 里程碑节点 Milestones
    // ------------------------------------------------------------------------
    {
        Card card = make_card(176, "里程碑节点", "Milestones", "点击节点切换阶段");
        card.input_width = [](float w) { return maxf(1.f, minf(114.f, w - 44.f)); };
        card.on_init = [](Card& c) {
            c.seg = 2;
            alg_spring_init(&c.s1, 2.0f / 3.0f, 0.40f, 0.72f);
            alg_spring_init(&c.s2, 0.0f, 0.28f, 0.55f);
        };
        card.on_click = [](Card& c, float nx, float) {
            c.seg = static_cast<int32_t>(std::lround(nx * 3.f));
            alg_spring_set_target(&c.s1, static_cast<float>(c.seg) / 3.0f);
            alg_spring_snap(&c.s2, 1.0f);
            alg_spring_set_target(&c.s2, 0.0f);
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float time_s) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f - 8.0f;
            const float span = c.input_width(stage.w);
            const float x0 = cx - span * 0.5f;
            const float step = span / 3.0f;
            const float prog = clampf(c.s1.value, 0.0f, 1.0f);

            algui::PathBuilder line;
            line.move_to(x0, cy).line_to(x0 + span, cy);
            stroke_path_ex(cv, line, th.muted, 3.0f);
            if (prog > 0.01f) {
                stroke_path_ex(cv, line, th.accent, 3.0f, 0.0f, prog, 1.8f);
            }

            static constexpr const char* kSteps[4] = {"设计", "开发", "测试", "发布"};
            const int32_t cur = clampi(c.seg, 0, 3);
            const float pop = clampf(c.s2.value, 0.0f, 1.0f);

            for (int32_t i = 0; i < 4; ++i) {
                const float nx = x0 + static_cast<float>(i) * step;
                const bool done = (i < cur);
                const bool active = (i == cur);
                if (active) {
                    const float pulse = 0.5f + 0.5f * std::sin(time_s * 4.5f);
                    const float hr = 11.0f + pulse * 4.5f + pop * 4.0f;
                    const alg_rect halo{nx - hr, cy - hr, hr * 2.0f, hr * 2.0f};
                    alg_canvas_fill_ellipse(cv, &halo, with_alpha(th.accent, 0.24f * (1.0f - pulse * 0.4f)));
                }
                const float r = active ? 8.5f : 7.5f;
                const alg_rect node{nx - r, cy - r, r * 2.0f, r * 2.0f};
                if (done) {
                    alg_canvas_fill_ellipse(cv, &node, th.accent);
                    draw_check(cv, nx, cy, 8.0f, rgba(255, 255, 255), 1.8f);
                } else if (active) {
                    alg_canvas_fill_ellipse(cv, &node, th.card_bg);
                    alg_canvas_stroke_round_rect(cv, &node, r, th.accent, 2.4f);
                    const alg_rect core{nx - 3.0f, cy - 3.0f, 6.0f, 6.0f};
                    alg_canvas_fill_ellipse(cv, &core, th.accent);
                } else {
                    alg_canvas_fill_ellipse(cv, &node, th.surface);
                    alg_canvas_stroke_round_rect(cv, &node, r, th.card_border, 1.5f);
                }

                const alg_rect lr{nx - 18.0f, cy + 14.0f, 36.0f, 14.0f};
                alg_canvas_draw_text_sized(cv, owner, kSteps[i], &lr,
                                           (done || active) ? th.text : th.subtext,
                                           ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 9.5f);
            }
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 177 实时录制红点 Live Rec Dot
    // ------------------------------------------------------------------------
    {
        Card card = make_card(177, "实时录制红点", "Live Rec Dot", "点击切换录制/暂停");
        card.on_init = [](Card& c) {
            c.toggled = true;
            c.f1 = 14.0f;
            alg_spring_init(&c.s1, 1.0f, 0.28f, 0.68f);
        };
        card.on_click = [](Card& c, float, float) {
            c.toggled = !c.toggled;
            alg_spring_set_target(&c.s1, c.toggled ? 1.0f : 0.0f);
        };
        card.on_tick = [](Card& c, float dt_ms, float) {
            if (c.toggled) {
                c.f1 += dt_ms * 0.001f;
                if (c.f1 >= 3600.0f) c.f1 = 0.0f;
            }
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float time_s) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f;
            const float pw = minf(142.0f, stage.w - 16.0f);
            const float ph = 40.0f;
            const alg_rect pill{cx - pw * 0.5f, cy - ph * 0.5f, pw, ph};
            const float rec = clampf(c.s1.value, 0.0f, 1.0f);
            const alg_color dot_col = lerp_color(rgba(0xF5, 0x9E, 0x0B), rgba(0xEF, 0x44, 0x44), rec);

            alg_canvas_fill_round_rect(cv, &pill, ph * 0.5f, th.surface);
            alg_canvas_stroke_round_rect(cv, &pill, ph * 0.5f,
                                         lerp_color(th.card_border, with_alpha(dot_col, 0.65f), rec), 1.3f);

            const float rx = pill.x + 22.0f;
            if (rec > 0.1f) {
                for (int32_t k = 0; k < 2; ++k) {
                    const float p = pos_fmod(time_s * 0.85f + static_cast<float>(k) * 0.5f, 1.0f);
                    const float rr = 5.5f + p * 11.5f;
                    const alg_rect ring{rx - rr, cy - rr, rr * 2.0f, rr * 2.0f};
                    alg_canvas_stroke_round_rect(cv, &ring, rr, with_alpha(dot_col, (1.0f - p) * 0.7f * rec), 1.5f);
                }
            }
            const alg_rect core{rx - 5.5f, cy - 5.5f, 11.0f, 11.0f};
            alg_canvas_fill_ellipse(cv, &core, dot_col);

            const int32_t sec_all = static_cast<int32_t>(c.f1);
            char buf[20];
            if (c.toggled) {
                std::snprintf(buf, sizeof(buf), "REC %02d:%02d", (sec_all / 60) % 60, sec_all % 60);
            } else {
                std::snprintf(buf, sizeof(buf), "PAUSED");
            }
            const alg_rect tr{pill.x + 36.0f, pill.y, pw - 72.0f, ph};
            alg_canvas_draw_text_sized(cv, owner, buf, &tr, th.text,
                                       ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 11.0f);

            // 右侧实时音轨条
            const float bx0 = pill.x + pw - 32.0f;
            for (int32_t i = 0; i < 4; ++i) {
                const float wave = 0.25f + 0.75f * (0.5f + 0.5f * std::sin(time_s * 7.5f + static_cast<float>(i) * 1.4f));
                const float bh = lerpf(4.0f, 16.0f * wave, rec);
                const alg_rect bar{bx0 + static_cast<float>(i) * 5.0f, cy - bh * 0.5f, 3.0f, bh};
                alg_canvas_fill_round_rect(cv, &bar, 1.5f, with_alpha(dot_col, 0.55f + 0.45f * rec));
            }
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 178 健康度圆弧 Health Arc
    // ------------------------------------------------------------------------
    {
        Card card = make_card(178, "健康度圆弧", "Health Arc", "点击切换系统健康分");
        card.on_init = [](Card& c) {
            c.seg = 0;
            c.f1 = 0.92f;
            alg_spring_init(&c.s1, 0.92f, 0.42f, 0.68f);
        };
        card.on_click = [](Card& c, float, float) {
            static constexpr float kScores[4] = {0.92f, 0.68f, 0.34f, 0.98f};
            c.seg = (c.seg + 1) % 4;
            c.f1 = kScores[c.seg];
            alg_spring_set_target(&c.s1, c.f1);
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f + 12.0f;
            const float r = 35.0f;
            const float v = clampf(c.s1.value, 0.04f, 1.0f);
            const alg_rect ring{cx - r, cy - r, r * 2.0f, r * 2.0f};
            alg_canvas_fill_ring_sector(cv, &ring, r - 7.0f, 160.0f, 220.0f, th.muted);

            const alg_color col = (v >= 0.75f)
                ? lerp_color(rgba(0x10, 0xB9, 0x81), rgba(0x06, 0xB6, 0xD4), (v - 0.75f) * 4.0f)
                : ((v >= 0.45f)
                    ? lerp_color(rgba(0xF5, 0x9E, 0x0B), rgba(0x10, 0xB9, 0x81), (v - 0.45f) / 0.30f)
                    : lerp_color(rgba(0xF4, 0x3F, 0x5E), rgba(0xF5, 0x9E, 0x0B), v / 0.45f));

            const float sweep = 220.0f * v;
            alg_canvas_fill_ring_sector(cv, &ring, r - 7.0f, 160.0f, sweep, col);

            // 外缘发光轨迹
            const alg_rect glow_oval{cx - (r - 3.5f), cy - (r - 3.5f), (r - 3.5f) * 2.0f, (r - 3.5f) * 2.0f};
            algui::PathBuilder ga;
            ga.arc_to(glow_oval, 160.0f, sweep);
            stroke_path_ex(cv, ga, col, 2.2f, -1.0f, 1.0f, 2.0f);

            const float ang = (160.0f + sweep) * (kPi / 180.0f);
            const float tx = cx + std::cos(ang) * (r - 3.5f);
            const float ty = cy + std::sin(ang) * (r - 3.5f);
            const alg_rect tip{tx - 4.2f, ty - 4.2f, 8.4f, 8.4f};
            alg_canvas_fill_ellipse(cv, &tip, rgba(255, 255, 255));
            const alg_rect tc{tx - 2.2f, ty - 2.2f, 4.4f, 4.4f};
            alg_canvas_fill_ellipse(cv, &tc, col);

            char sbuf[12];
            std::snprintf(sbuf, sizeof(sbuf), "%d", static_cast<int32_t>(std::lround(v * 100.0f)));
            const alg_rect sr{cx - 26.0f, cy - 18.0f, 52.0f, 22.0f};
            alg_canvas_draw_text_sized(cv, owner, sbuf, &sr, th.text,
                                       ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 17.0f);
            const char* status = (v >= 0.80f) ? "健康极佳" : ((v >= 0.50f) ? "运行良好" : "需要关注");
            const alg_rect cap{cx - 38.0f, cy + 3.0f, 76.0f, 15.0f};
            alg_canvas_draw_text_sized(cv, owner, status, &cap, col,
                                       ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 9.5f);
        };
        out.push_back(card);
    }

    // ------------------------------------------------------------------------
    // 179 CPU 波动监控 CPU Spark
    // ------------------------------------------------------------------------
    {
        Card card = make_card(179, "CPU 波动监控", "CPU Spark", "实时波形 / 点击触发峰值负载");
        card.on_init = [](Card& c) {
            c.toggled = false;
            c.f1 = 0.42f;
            alg_spring_init(&c.s1, 0.42f, 0.36f, 0.58f);
        };
        card.on_click = [](Card& c, float, float) {
            c.toggled = !c.toggled;
            c.f1 = c.toggled ? 0.84f : 0.38f;
            alg_spring_set_target(&c.s1, c.f1);
            alg_spring_impulse(&c.s1, c.toggled ? 1.8f : -1.2f);
        };
        card.on_paint = [](alg_canvas* cv, alg_widget owner, const Card& c,
                           const alg_rect& stage, const Theme& th, float time_s) {
            const float cx = stage.x + stage.w * 0.5f;
            const float cy = stage.y + stage.h * 0.5f;
            const float bw = minf(154.0f, stage.w - 12.0f);
            const float bh = 68.0f;
            const alg_rect box{cx - bw * 0.5f, cy - bh * 0.5f, bw, bh};
            const float base_load = clampf(c.s1.value, 0.14f, 0.94f);
            const alg_color col = (base_load < 0.60f)
                ? rgba(0x06, 0xB6, 0xD4)
                : lerp_color(rgba(0xF5, 0x9E, 0x0B), rgba(0xF4, 0x3F, 0x5E), (base_load - 0.60f) / 0.34f);

            alg_canvas_fill_round_rect(cv, &box, 10.0f, th.surface);
            alg_canvas_push_clip_round_rect(cv, &box, 10.0f);

            // 背景网格参考线
            for (int32_t g = 1; g <= 2; ++g) {
                const float gy = box.y + 22.0f + static_cast<float>(g) * 14.0f;
                algui::PathBuilder gl;
                gl.move_to(box.x + 6.0f, gy).line_to(box.x + bw - 6.0f, gy);
                stroke_path_ex(cv, gl, with_alpha(th.card_border, 0.55f), 1.0f);
            }

            // 顶部标题与实时百分比
            const alg_rect sdot{box.x + 9.0f, box.y + 9.0f, 6.0f, 6.0f};
            alg_canvas_fill_ellipse(cv, &sdot, col);
            const alg_rect tr{box.x + 19.0f, box.y + 4.0f, 44.0f, 16.0f};
            alg_canvas_draw_text_sized(cv, owner, "CPU", &tr, th.subtext,
                                       ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 9.5f);

            // 22 点实时滚动波形
            constexpr int32_t kN = 22;
            const float gx0 = box.x + 8.0f;
            const float gw = bw - 16.0f;
            const float gy_top = box.y + 22.0f;
            const float gy_bot = box.y + bh - 6.0f;
            const float gh = gy_bot - gy_top;

            algui::PathBuilder line;
            algui::PathBuilder area;
            float last_val = base_load;
            float last_x = gx0;
            float last_y = gy_bot;

            for (int32_t i = 0; i < kN; ++i) {
                const float u = static_cast<float>(i) / static_cast<float>(kN - 1);
                const float phase = u * 8.5f - time_s * 3.2f;
                const float wave = 0.11f * std::sin(phase)
                                 + 0.06f * std::sin(phase * 2.3f + 1.1f)
                                 + 0.03f * std::cos(phase * 4.1f);
                const float v = clampf(base_load + wave, 0.08f, 0.96f);
                const float px = gx0 + u * gw;
                const float py = gy_bot - v * gh;
                if (i == 0) {
                    line.move_to(px, py);
                    area.move_to(px, gy_bot).line_to(px, py);
                } else {
                    line.line_to(px, py);
                    area.line_to(px, py);
                }
                last_val = v;
                last_x = px;
                last_y = py;
            }
            area.line_to(last_x, gy_bot).close();
            area.fill(cv, with_alpha(col, th.dark ? 0.22f : 0.16f));
            stroke_path_ex(cv, line, col, 2.0f, -1.0f, 1.0f, 1.8f);

            const alg_rect head_halo{last_x - 5.0f, last_y - 5.0f, 10.0f, 10.0f};
            alg_canvas_fill_ellipse(cv, &head_halo, with_alpha(col, 0.35f));
            const alg_rect head{last_x - 2.6f, last_y - 2.6f, 5.2f, 5.2f};
            alg_canvas_fill_ellipse(cv, &head, rgba(255, 255, 255));

            char pbuf[12];
            std::snprintf(pbuf, sizeof(pbuf), "%d%%", static_cast<int32_t>(std::lround(last_val * 100.0f)));
            const alg_rect vr{box.x + bw - 48.0f, box.y + 4.0f, 40.0f, 16.0f};
            alg_canvas_draw_text_sized(cv, owner, pbuf, &vr, col,
                                       ALG_ALIGN_RIGHT, ALG_VALIGN_MIDDLE, 10.5f);

            alg_canvas_pop_clip(cv);
            alg_canvas_stroke_round_rect(cv, &box, 10.0f, with_alpha(col, 0.42f), 1.1f);
        };
        out.push_back(card);
    }
}

} // namespace micro
