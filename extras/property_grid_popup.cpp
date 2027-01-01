// 属性表（algui.property_grid）颜色调色板弹层与枚举/布尔下拉弹层实现。
#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "property_grid_internal.h"
#include "shared/extras_util.h"
#include "shared/surface_color.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <new>
#include <string>
#include <vector>

namespace algui::property_grid {
namespace {

// 经典和圆角两种调色板。
constexpr int32_t kClrDefaultIdx = -3;
constexpr int32_t kClrCustomIdx  = -2;
constexpr int32_t kClrInvalidIdx = -1;

// 经典几何（border_style == 0）
constexpr int32_t kClassicClrCols   = 7;
constexpr int32_t kClassicClrRows   = 5;
constexpr float   kClassicClrBox    = 18.0f;
constexpr float   kClassicClrMargin = 3.0f;
constexpr float   kClassicClrStripH = 22.0f;

// 圆角调色板的色块几何。
constexpr int32_t kModernClrCols    = 8;
constexpr int32_t kModernClrRows    = 4;
constexpr float   kModernClrTile    = 24.0f;
constexpr float   kModernClrGap     = 5.0f;
constexpr float   kModernClrPad     = 12.0f;
constexpr float   kModernClrHeaderH = 32.0f;
constexpr float   kModernClrStripH  = 26.0f;

struct ColorPopupState {
    uint32_t    magic = 0;
    alg_widget grid =  0;
    int32_t     row  = -1;
    bool        modern = false;
    bool        allow_default = false;
    bool        transparent_default = false;
    uint32_t    initial_color = 0u;
    int32_t     chosen = kClrInvalidIdx;
    int32_t     hover  = kClrInvalidIdx;
    alg_color   bg{34, 34, 46, 255};
    alg_color   border{74, 76, 102, 255};
    alg_color   text{236, 238, 248, 255};
    alg_color   muted{154, 158, 182, 255};
    alg_color   pill_bg{46, 48, 64, 255};
    alg_color   pill_hover{62, 64, 86, 255};
    alg_color   accent{156, 114, 255, 255};

    // 更新选中环和色块缩放，收敛后停止。
    alg_spring  ring_x{};
    alg_spring  ring_y{};
    alg_spring  ring_scale{};
    alg_spring  ring_alpha{};
    alg_spring  swatch_scale[32]{};
    int32_t     ring_target_idx = kClrInvalidIdx;
    int32_t     ring_color_idx  = kClrInvalidIdx;
    bool        ring_initialized = false;
};

void color_popup_init_springs(ColorPopupState& cs) {
    alg_spring_init(&cs.ring_x, 0.0f, 0.24f, 0.62f);
    alg_spring_init(&cs.ring_y, 0.0f, 0.24f, 0.62f);
    alg_spring_init(&cs.ring_scale, 1.0f, 0.22f, 0.48f);
    alg_spring_init(&cs.ring_alpha, 0.0f, 0.16f, 0.90f);
    for (int32_t i = 0; i < 32; ++i) {
        alg_spring_init(&cs.swatch_scale[i], 1.0f, 0.14f, 0.78f);
    }
    cs.ring_target_idx = kClrInvalidIdx;
    cs.ring_color_idx  = kClrInvalidIdx;
    cs.ring_initialized = false;
}

ColorPopupState* color_popup_of(alg_widget w) {
    return static_cast<ColorPopupState*>(state_of(w, kColorPopupMagic));
}

alg_rect color_popup_cell_rect(const ColorPopupState& cs, const alg_rect& body, int32_t idx) {
    if (!cs.modern) {
        const float inner_w = static_cast<float>(kClassicClrCols) * kClassicClrBox;
        const float def_h   = cs.allow_default ? (kClassicClrStripH + kClassicClrMargin) : 0.0f;
        if (idx == kClrDefaultIdx) {
            return alg_rect{body.x + kClassicClrMargin, body.y + kClassicClrMargin, inner_w, kClassicClrStripH};
        }
        if (idx == kClrCustomIdx) {
            const float y = body.y + kClassicClrMargin + def_h
                          + static_cast<float>(kClassicClrRows) * kClassicClrBox + kClassicClrMargin;
            return alg_rect{body.x + kClassicClrMargin, y, inner_w, kClassicClrStripH};
        }
        if (idx < 0 || idx >= 32) return alg_rect{};
        const int32_t r = idx / kClassicClrCols;
        const int32_t c = idx % kClassicClrCols;
        return alg_rect{
            body.x + kClassicClrMargin + static_cast<float>(c) * kClassicClrBox,
            body.y + kClassicClrMargin + def_h + static_cast<float>(r) * kClassicClrBox,
            kClassicClrBox,
            kClassicClrBox
        };
    }

    // 8 × 4 圆形色块。
    const float grid_w = static_cast<float>(kModernClrCols) * kModernClrTile
                       + static_cast<float>(kModernClrCols - 1) * kModernClrGap;
    const float grid_h = static_cast<float>(kModernClrRows) * kModernClrTile
                       + static_cast<float>(kModernClrRows - 1) * kModernClrGap;
    const float after_hdr = body.y + kModernClrPad + kModernClrHeaderH + 8.0f;
    const float def_h = cs.allow_default ? (kModernClrStripH + 8.0f) : 0.0f;
    if (idx == kClrDefaultIdx) {
        return alg_rect{body.x + kModernClrPad, after_hdr, grid_w, kModernClrStripH};
    }
    const float grid_y = after_hdr + def_h;
    if (idx == kClrCustomIdx) {
        return alg_rect{body.x + kModernClrPad, grid_y + grid_h + 10.0f, grid_w, kModernClrStripH};
    }
    if (idx < 0 || idx >= 32) return alg_rect{};
    const int32_t r = idx / kModernClrCols;
    const int32_t c = idx % kModernClrCols;
    return alg_rect{
        body.x + kModernClrPad + static_cast<float>(c) * (kModernClrTile + kModernClrGap),
        grid_y + static_cast<float>(r) * (kModernClrTile + kModernClrGap),
        kModernClrTile,
        kModernClrTile
    };
}

int32_t color_popup_hit(const ColorPopupState& cs, const alg_rect& body, float lx, float ly) {
    const float wx = body.x + lx;
    const float wy = body.y + ly;
    auto inside = [&](const alg_rect& r) {
        return wx >= r.x && wx < r.x + r.w && wy >= r.y && wy < r.y + r.h;
    };
    if (cs.allow_default && inside(color_popup_cell_rect(cs, body, kClrDefaultIdx))) {
        return kClrDefaultIdx;
    }
    if (inside(color_popup_cell_rect(cs, body, kClrCustomIdx))) {
        return kClrCustomIdx;
    }
    for (int32_t i = 0; i < 32; ++i) {
        if (inside(color_popup_cell_rect(cs, body, i))) return i;
    }
    return kClrInvalidIdx;
}

void color_popup_commit(alg_widget /*self*/, ColorPopupState& cs, int32_t idx) {
    alg_widget grid = cs.grid;
    const int32_t row = cs.row;
    auto* gs = prop_of(grid);
    if (gs == nullptr) return;
    prop_close_popup(*gs);
    if (row < 0 || row >= static_cast<int32_t>(gs->rows.size())) return;
    if (idx == kClrCustomIdx) {
        if (gs->on_action != nullptr) gs->on_action(grid, row, gs->action_user);
        return;
    }
    uint32_t next_color = ALGUI_PROP_COLOR_DEFAULT;
    if (idx >= 0 && idx < 32) {
        next_color = kClassicColors[idx].rgb;
    } else if (idx != kClrDefaultIdx) {
        return;
    }
    PropRow& r = gs->rows[static_cast<size_t>(row)];
    const bool transp = (r.flags & ALGUI_PROP_FLAG_COLOR_TRANSPARENT) != 0u;
    const bool changed = (r.color_argb != next_color);
    r.color_argb = next_color;
    r.value = classic_color_name(next_color, transp);
    alg_widget_set_focus(grid);
    alg_widget_invalidate(grid);
    if (changed && gs->on_change != nullptr) {
        gs->on_change(grid, row, r.value.c_str(), r.color_argb, gs->change_user);
    }
}

int32_t color_popup_active_ring_idx(const ColorPopupState& cs) {
    if (cs.hover >= 0 && cs.hover < 32) return cs.hover;
    if (cs.chosen >= 0 && cs.chosen < 32) return cs.chosen;
    return kClrInvalidIdx;
}

void color_popup_sync_springs(ColorPopupState& cs, const alg_rect& body, bool snap_only) {
    if (!cs.modern) return;
    for (int32_t i = 0; i < 32; ++i) {
        const float want = (i == cs.hover) ? 1.12f : 1.0f;
        if (snap_only) alg_spring_snap(&cs.swatch_scale[i], want);
        else alg_spring_set_target(&cs.swatch_scale[i], want);
    }
    const int32_t active = color_popup_active_ring_idx(cs);
    if (active >= 0) {
        const alg_rect rc = color_popup_cell_rect(cs, body, active);
        const float tx = (rc.x - body.x) + rc.w * 0.5f;
        const float ty = (rc.y - body.y) + rc.h * 0.5f;
        cs.ring_color_idx = active;
        if (snap_only || !cs.ring_initialized) {
            alg_spring_snap(&cs.ring_x, tx);
            alg_spring_snap(&cs.ring_y, ty);
            alg_spring_snap(&cs.ring_scale, 1.0f);
            alg_spring_snap(&cs.ring_alpha, 1.0f);
            cs.ring_target_idx = active;
            cs.ring_initialized = true;
        } else {
            if (cs.ring_alpha.value < 0.05f) {
                alg_spring_snap(&cs.ring_x, tx);
                alg_spring_snap(&cs.ring_y, ty);
            } else {
                alg_spring_set_target(&cs.ring_x, tx);
                alg_spring_set_target(&cs.ring_y, ty);
            }
            if (active != cs.ring_target_idx) {
                alg_spring_set_target(&cs.ring_scale, 1.0f);
                alg_spring_impulse(&cs.ring_scale, 3.2f);
                cs.ring_target_idx = active;
            }
            alg_spring_set_target(&cs.ring_alpha, 1.0f);
        }
    } else {
        if (snap_only || !cs.ring_initialized) {
            alg_spring_snap(&cs.ring_scale, 1.0f);
            alg_spring_snap(&cs.ring_alpha, 0.0f);
            cs.ring_target_idx = kClrInvalidIdx;
            cs.ring_initialized = true;
        } else {
            alg_spring_set_target(&cs.ring_alpha, 0.0f);
            cs.ring_target_idx = kClrInvalidIdx;
        }
    }
}

int32_t ALG_CALL color_popup_proc(alg_widget self, int32_t event, const alg_widget_event_info* info,
                         void* /*user*/) {
    if (event == ALG_WE_INIT) {
        void* raw = alg_widget_user_data(self);
        if (raw == nullptr) return 0;
        auto* cs = new (raw) ColorPopupState();
        cs->magic = kColorPopupMagic;
        color_popup_init_springs(*cs);
        return 1;
    }
    ColorPopupState* cs = color_popup_of(self);
    if (cs == nullptr) return 0;

    switch (event) {
        case ALG_WE_DESTROY:
            cs->~ColorPopupState();
            return 1;

        case ALG_WE_TICK: {
            if (!cs->modern || !cs->ring_initialized) return 0;
            const float dt = info != nullptr ? std::max(0.0f, info->delta) : 0.0f;
            bool moving = false;
            bool stepped = false;
            auto step_one = [&](alg_spring& sp) {
                if (alg_spring_is_active(&sp) != 0) {
                    stepped = true;
                    if (alg_spring_step(&sp, dt) != 0) moving = true;
                }
            };
            step_one(cs->ring_x);
            step_one(cs->ring_y);
            step_one(cs->ring_scale);
            step_one(cs->ring_alpha);
            for (int32_t i = 0; i < 32; ++i) {
                step_one(cs->swatch_scale[i]);
            }
            if (stepped) alg_widget_invalidate(self);
            if (moving) {
                alg_widget_request_frame(self, 16.0f);
                return 1;
            }
            return 0;
        }

        case ALG_WE_PAINT: {
            if (info == nullptr || info->canvas == nullptr) return 0;
            alg_canvas* canvas = info->canvas;
            const alg_rect body = alg_widget_get_bounds(self);

            if (!cs->modern) {
                // 经典 Win98 3D 调色板（1:1 保留）
                const alg_color face  {240, 240, 240, 255};
                const alg_color hi    {255, 255, 255, 255};
                const alg_color sh    {128, 128, 128, 255};
                const alg_color dk    { 64,  64,  64, 255};
                const alg_color selbg {226, 232, 244, 255};
                const alg_color txt   {  0,   0,   0, 255};
                alg_canvas_fill_rect(canvas, &body, face);
                draw_3d_rect(canvas, body, hi, dk);

                auto draw_strip = [&](int32_t idx, const char* label) {
                    const alg_rect rc = color_popup_cell_rect(*cs, body, idx);
                    const bool hot = (cs->hover == idx);
                    const bool chosen = (cs->chosen == idx);
                    if (chosen && !hot) alg_canvas_fill_rect(canvas, &rc, selbg);
                    if (hot) draw_3d_rect(canvas, rc, hi, sh);
                    else if (chosen) draw_3d_rect(canvas, rc, sh, hi);
                    else draw_1px_box(canvas, alg_rect{rc.x + 2.0f, rc.y + 2.0f, rc.w - 4.0f, rc.h - 4.0f}, sh);
                    alg_canvas_draw_text(canvas, self, label, &rc, txt, ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE);
                };

                if (cs->allow_default) {
                    draw_strip(kClrDefaultIdx, cs->transparent_default ? kColorTransparent : kColorDefault);
                }
                for (int32_t i = 0; i < 32; ++i) {
                    const alg_rect rc = color_popup_cell_rect(*cs, body, i);
                    const bool hot = (cs->hover == i);
                    const bool chosen = (cs->chosen == i);
                    if (chosen && !hot) alg_canvas_fill_rect(canvas, &rc, hi);
                    if (hot) draw_3d_rect(canvas, rc, hi, sh);
                    else if (chosen) draw_3d_rect(canvas, rc, sh, hi);
                    const alg_rect sw{rc.x + 3.0f, rc.y + 3.0f, rc.w - 6.0f, rc.h - 6.0f};
                    alg_canvas_fill_rect(canvas, &sw, rgb_to_alg_color(kClassicColors[i].rgb));
                    draw_1px_box(canvas, sw, sh);
                }
                draw_strip(kClrCustomIdx, kColorOtherDots);
                return 1;
            }

            // 首帧立即吸附到初始选中色块，保证无帧推进时的静态截屏也能清晰呈现同心环
            if (!cs->ring_initialized) {
                color_popup_sync_springs(*cs, body, true);
            }

            // 绘制圆角调色板。
            const bool dark_pop = algui::extras::is_dark_surface(cs->bg);
            alg_canvas_fill_round_rect(canvas, &body, 10.0f, cs->bg);
            const alg_rect frame_r{body.x + 0.5f, body.y + 0.5f, body.w - 1.0f, body.h - 1.0f};
            alg_canvas_stroke_round_rect(canvas, &frame_r, 10.0f, cs->border, 1.0f);

            // 预览栏显示色点、名称和十六进制色值。
            uint32_t prev_clr = cs->initial_color;
            if (cs->hover >= 0 && cs->hover < 32) prev_clr = kClassicColors[cs->hover].rgb;
            else if (cs->hover == kClrDefaultIdx) prev_clr = ALGUI_PROP_COLOR_DEFAULT;
            const bool is_special = (prev_clr == ALGUI_PROP_COLOR_DEFAULT || prev_clr == ALGUI_PROP_COLOR_UNSET);
            const float hdr_y = body.y + kModernClrPad;
            const float hdr_cy = hdr_y + kModernClrHeaderH * 0.5f;

            const float prev_r = 8.5f;
            const float prev_cx = body.x + kModernClrPad + prev_r + 2.5f;
            const alg_rect prev_dot{prev_cx - prev_r, hdr_cy - prev_r, prev_r * 2.0f, prev_r * 2.0f};
            if (is_special) {
                alg_canvas_fill_ellipse(canvas, &prev_dot, cs->pill_bg);
                alg_canvas_stroke_round_rect(canvas, &prev_dot, prev_r, cs->border, 1.0f);
            } else {
                const alg_color prev_c = rgb_to_alg_color(prev_clr);
                const alg_color prev_ring_c = swatch_ring_color(prev_c, cs->accent, dark_pop);
                const float outer_r = prev_r + 2.5f;
                const alg_rect prev_ring{prev_cx - outer_r, hdr_cy - outer_r, outer_r * 2.0f, outer_r * 2.0f};
                alg_canvas_stroke_round_rect(canvas, &prev_ring, outer_r, color_with_alpha(prev_ring_c, 0.52f), 1.3f);
                alg_canvas_fill_ellipse(canvas, &prev_dot, prev_c);
                draw_swatch_contrast_rim(canvas, prev_dot, prev_r, prev_c, dark_pop);
            }

            char hex_buf[16];
            if (prev_clr == ALGUI_PROP_COLOR_DEFAULT) std::snprintf(hex_buf, sizeof(hex_buf), "DEFAULT");
            else if (prev_clr == ALGUI_PROP_COLOR_UNSET) std::snprintf(hex_buf, sizeof(hex_buf), "UNSET");
            else std::snprintf(hex_buf, sizeof(hex_buf), "#%06X", static_cast<unsigned>(prev_clr & 0x00FFFFFFu));

            const float pill_w = 72.0f;
            const float pill_h = 22.0f;
            const alg_rect hex_pill{body.x + body.w - kModernClrPad - pill_w,
                                    hdr_cy - pill_h * 0.5f, pill_w, pill_h};
            if (is_special) {
                alg_canvas_fill_round_rect(canvas, &hex_pill, pill_h * 0.5f, cs->pill_bg);
                alg_canvas_stroke_round_rect(canvas, &hex_pill, pill_h * 0.5f,
                                             color_with_alpha(cs->border, 0.85f), 1.0f);
                alg_canvas_draw_text_sized(canvas, self, hex_buf, &hex_pill, cs->muted,
                                           ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 10.0f);
            } else {
                const alg_color prev_c = rgb_to_alg_color(prev_clr);
                const alg_color pill_tint = swatch_pill_tint_color(prev_c, cs->muted, dark_pop);
                const alg_color pill_txt = swatch_pill_text_color(prev_c, dark_pop);
                alg_canvas_fill_round_rect(canvas, &hex_pill, pill_h * 0.5f,
                                           color_with_alpha(pill_tint, dark_pop ? 0.22f : 0.14f));
                alg_canvas_stroke_round_rect(canvas, &hex_pill, pill_h * 0.5f,
                                             color_with_alpha(pill_tint, dark_pop ? 0.68f : 0.60f), 1.0f);
                alg_canvas_draw_text_sized(canvas, self, hex_buf, &hex_pill, pill_txt,
                                           ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 10.5f);
            }

            const char* cname = classic_color_name(prev_clr, cs->transparent_default);
            const float name_x = prev_cx + prev_r + 10.0f;
            const alg_rect name_r{name_x, hdr_y, std::max(0.0f, hex_pill.x - 6.0f - name_x), kModernClrHeaderH};
            alg_canvas_draw_text_weighted(canvas, self, cname, &name_r, cs->text,
                                          ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 600);

            const alg_rect sep{body.x + kModernClrPad, hdr_y + kModernClrHeaderH + 2.0f,
                               body.w - kModernClrPad * 2.0f, 1.0f};
            alg_canvas_fill_rect(canvas, &sep, color_with_alpha(cs->border, 0.55f));

            auto draw_modern_pill = [&](int32_t idx, const char* label) {
                const alg_rect rc = color_popup_cell_rect(*cs, body, idx);
                const bool hot = (cs->hover == idx);
                const bool chosen = (cs->chosen == idx);
                alg_color fill = hot ? cs->pill_hover : cs->pill_bg;
                if (chosen && !hot) {
                    fill = blend_color(cs->pill_bg, cs->accent, dark_pop ? 0.20f : 0.11f);
                }
                alg_canvas_fill_round_rect(canvas, &rc, 6.0f, fill);
                const alg_rect sr{rc.x + 0.5f, rc.y + 0.5f, rc.w - 1.0f, rc.h - 1.0f};
                alg_canvas_stroke_round_rect(canvas, &sr, 6.0f,
                                             (hot || chosen) ? cs->accent : cs->border,
                                             (hot || chosen) ? 1.5f : 1.0f);
                if (chosen) {
                    const float dy = rc.y + rc.h * 0.5f;
                    const alg_rect dot{rc.x + 10.0f, dy - 3.0f, 6.0f, 6.0f};
                    alg_canvas_fill_ellipse(canvas, &dot, cs->accent);
                }
                alg_canvas_draw_text(canvas, self, label, &rc, cs->text, ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE);
            };

            if (cs->allow_default) {
                draw_modern_pill(kClrDefaultIdx, cs->transparent_default ? kColorTransparent : kColorDefault);
            }

            // 2) 8×4 圆形色块（悬停弹簧缩放微抬升 + 选中色块中心高对比圆点）
            const int32_t active_ring = color_popup_active_ring_idx(*cs);
            for (int32_t i = 0; i < 32; ++i) {
                const alg_rect rc = color_popup_cell_rect(*cs, body, i);
                const float cx = rc.x + rc.w * 0.5f;
                const float cy = rc.y + rc.h * 0.5f;
                const bool chosen = (cs->chosen == i);
                const float sc = clamp_float(cs->swatch_scale[i].value, 0.90f, 1.24f);
                const alg_color sw_clr = rgb_to_alg_color(kClassicColors[i].rgb);
                const float base_r = chosen ? 8.8f : 8.2f;

                // 悬停抬升微阴影
                if (sc > 1.02f) {
                    const float lift = clamp_float((sc - 1.0f) / 0.12f, 0.0f, 1.0f);
                    const float sh_r = base_r * sc + 0.6f;
                    const alg_rect sh_rc{cx - sh_r, cy - sh_r + 1.6f, sh_r * 2.0f, sh_r * 2.0f};
                    alg_canvas_fill_ellipse(canvas, &sh_rc,
                                            alg_color{0, 0, 0, static_cast<uint8_t>((dark_pop ? 72.0f : 38.0f) * lift)});
                }

                // 悬停其他色块时保留选中项的外环。
                if (chosen && active_ring != i) {
                    const float rest_r = 11.8f;
                    const alg_rect rest_rc{cx - rest_r, cy - rest_r, rest_r * 2.0f, rest_r * 2.0f};
                    const alg_color rest_c = swatch_ring_color(sw_clr, cs->accent, dark_pop);
                    alg_canvas_stroke_round_rect(canvas, &rest_rc, rest_r, color_with_alpha(rest_c, 0.48f), 1.3f);
                }

                alg_canvas_push_scale(canvas, sc, sc, cx, cy);
                const alg_rect sw_rc{cx - base_r, cy - base_r, base_r * 2.0f, base_r * 2.0f};
                alg_canvas_fill_ellipse(canvas, &sw_rc, sw_clr);
                draw_swatch_contrast_rim(canvas, sw_rc, base_r, sw_clr, dark_pop);
                if (chosen) {
                    const float dot_r = 2.7f;
                    const alg_rect inner{cx - dot_r, cy - dot_r, dot_r * 2.0f, dot_r * 2.0f};
                    alg_canvas_fill_ellipse(canvas, &inner, swatch_center_dot_color(sw_clr));
                }
                alg_canvas_pop_scale(canvas);
            }

            // 绘制选中环。
            const float r_alpha = clamp_float(cs->ring_alpha.value, 0.0f, 1.0f);
            if (r_alpha > 0.02f) {
                const int32_t cidx = (active_ring >= 0) ? active_ring : cs->ring_color_idx;
                const alg_color base_sw = (cidx >= 0 && cidx < 32)
                    ? rgb_to_alg_color(kClassicColors[cidx].rgb)
                    : cs->accent;
                const alg_color ring_c = color_with_alpha(
                    swatch_ring_color(base_sw, cs->accent, dark_pop), r_alpha);
                const float rx = body.x + cs->ring_x.value;
                const float ry = body.y + cs->ring_y.value;
                const float rsc = clamp_float(cs->ring_scale.value, 0.84f, 1.24f);
                const float ring_r = 12.0f;
                alg_canvas_push_scale(canvas, rsc, rsc, rx, ry);
                const alg_rect ring_rc{rx - ring_r, ry - ring_r, ring_r * 2.0f, ring_r * 2.0f};
                alg_canvas_stroke_round_rect(canvas, &ring_rc, ring_r, ring_c, 2.0f);
                alg_canvas_pop_scale(canvas);
            }

            draw_modern_pill(kClrCustomIdx, kColorOtherDots);
            return 1;
        }

        case ALG_WE_POINTER_MOVE: {
            if (info == nullptr) return 0;
            const alg_rect body = alg_widget_get_bounds(self);
            const int32_t hit = color_popup_hit(*cs, body, info->x, info->y);
            if (hit != cs->hover) {
                cs->hover = hit;
                if (cs->modern) {
                    color_popup_sync_springs(*cs, body, false);
                    alg_widget_request_frame(self, 16.0f);
                }
                alg_widget_invalidate(self);
            }
            return 1;
        }

        case ALG_WE_POINTER_LEAVE:
            if (cs->hover != kClrInvalidIdx) {
                cs->hover = kClrInvalidIdx;
                if (cs->modern) {
                    color_popup_sync_springs(*cs, alg_widget_get_bounds(self), false);
                    alg_widget_request_frame(self, 16.0f);
                }
                alg_widget_invalidate(self);
            }
            return 1;

        case ALG_WE_POINTER_DOWN: {
            if (info == nullptr) return 0;
            const alg_rect body = alg_widget_get_bounds(self);
            const int32_t hit = color_popup_hit(*cs, body, info->x, info->y);
            if (hit != kClrInvalidIdx) color_popup_commit(self, *cs, hit);
            return 1;
        }

        case ALG_WE_KEY_DOWN: {
            if (info == nullptr) return 0;
            if (info->key == ALG_KEY_ESCAPE) {
                if (auto* gs = prop_of(cs->grid)) prop_close_popup(*gs);
                return 1;
            }
            if (info->key == ALG_KEY_ENTER || info->key == ALG_KEY_SPACE) {
                const int32_t target = cs->hover != kClrInvalidIdx ? cs->hover : cs->chosen;
                if (target != kClrInvalidIdx) color_popup_commit(self, *cs, target);
                return 1;
            }
            if (cs->modern) {
                const int32_t cols = kModernClrCols;
                int32_t cur = (cs->hover >= 0 && cs->hover < 32)
                    ? cs->hover
                    : ((cs->chosen >= 0 && cs->chosen < 32) ? cs->chosen : -1);
                int32_t next = cur;
                switch (info->key) {
                    case ALG_KEY_LEFT:  next = (cur < 0) ? 0 : std::max(0, cur - 1); break;
                    case ALG_KEY_RIGHT: next = (cur < 0) ? 0 : std::min(31, cur + 1); break;
                    case ALG_KEY_UP:    next = (cur < 0) ? 0 : std::max(0, cur - cols); break;
                    case ALG_KEY_DOWN:  next = (cur < 0) ? 0 : std::min(31, cur + cols); break;
                    default: return 0;
                }
                if (next != cs->hover) {
                    cs->hover = next;
                    color_popup_sync_springs(*cs, alg_widget_get_bounds(self), false);
                    alg_widget_request_frame(self, 16.0f);
                    alg_widget_invalidate(self);
                }
                return 1;
            }
            return 0;
        }

        default:
            return 0;
    }
}

void prop_ensure_color_popup_class(alg_engine engine) {
    if (engine == 0) return;
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = kColorPopupClass;
    cls.user_data_size = sizeof(ColorPopupState);
    cls.flags = ALG_WCF_INTERACTIVE | ALG_WCF_FOCUSABLE;
    cls.cursor = ALG_CURSOR_HAND;
    cls.proc = &color_popup_proc;
    cls.user = nullptr;
    (void)alg_widget_class_register(engine, &cls);
}

void prop_list_popup_commit(alg_widget grid, int32_t id) {
    auto* s = prop_of(grid);
    if (s == nullptr) return;
    const int32_t row = s->popup_row;
    if (row < 0 || row >= static_cast<int32_t>(s->rows.size())) {
        prop_close_popup(*s);
        return;
    }
    PropRow& r = s->rows[static_cast<size_t>(row)];
    std::string chosen;
    if (r.kind == ALGUI_PROP_BOOL) {
        chosen = (id == 0) ? "真" : "假";
    } else if (id >= 0 && id < static_cast<int32_t>(r.options.size())) {
        chosen = r.options[static_cast<size_t>(id)];
    }
    prop_close_popup(*s);
    if (!chosen.empty() && chosen != r.value) {
        r.value = chosen;
        if (s->on_change != nullptr) {
            s->on_change(grid, row, r.value.c_str(), r.color_argb, s->change_user);
        }
    }
    alg_widget_set_focus(grid);
    alg_widget_invalidate(grid);
}

// 打开下拉列表 / 颜色弹层 / 省略号回调
void ALG_CALL prop_list_popup_select(alg_widget list, int32_t id, void* user) {
    if (alg_widget_get_state(list) != ALG_STATE_PRESSED) return;
    prop_list_popup_commit(alg_widget_from_user(user), id);
}

void ALG_CALL prop_list_popup_activate(alg_widget /*list*/, int32_t id, void* user) {
    prop_list_popup_commit(alg_widget_from_user(user), id);
}

} // namespace

int32_t prop_open_popup_internal(alg_widget self, PropGridState& s, int32_t row) {
    if (row < 0 || row >= static_cast<int32_t>(s.rows.size())) return 0;
    const PropRow& r = s.rows[static_cast<size_t>(row)];
    if (r.kind == ALGUI_PROP_CATEGORY) {
        prop_toggle_category(self, s, row);
        return 1;
    }
    if ((r.flags & ALGUI_PROP_FLAG_READ_ONLY) != 0u) return 0;

    if (r.kind == ALGUI_PROP_ELLIPSIS || r.kind == ALGUI_PROP_TEXT_ELLIPSIS) {
        if (s.on_action != nullptr) {
            s.on_action(self, row, s.action_user);
            return 1;
        }
        return 0;
    }

    prop_close_popup(s);
    if (s.edit_row >= 0) prop_commit_edit_internal(self, s, false);

    const PropGeo g = prop_layout(self, s);
    const int32_t vpos = prop_find_visible_pos(g.vis, row);
    if (vpos < 0) return 0;
    const float row_y = g.grid.y + static_cast<float>(vpos - s.scroll_row) * g.pitch;
    alg_window win = alg_widget_window(self);
    alg_widget root = win != 0 ? alg_window_root(win) : 0;
    const alg_rect root_r = root != 0 ? alg_widget_get_bounds(root) : alg_rect{0.0f, 0.0f, 1024.0f, 768.0f};
    const alg_size win_sz{root_r.w, root_r.h};
    const float grid_font_sz = style_num(self, ALG_STYLE_FONT_SIZE, 12.0f);
    const char* grid_font_fam = alg_widget_style_string(self, ALG_STYLE_FONT_FAMILY, "", ALG_STYLE_ANY_STATE);
    const bool modern = prop_border_style(self) != 0;

    const alg_color cell_bg = style_color(self, ALGUI_STYLE_PROP_CELL_BG, kClassicCellBg);
    const alg_color line_c  = style_color(self, ALGUI_STYLE_PROP_LINE_COLOR, kClassicLine);
    const alg_color val_fg  = style_color(self, ALGUI_STYLE_PROP_VALUE_COLOR, kClassicValue);
    const alg_color sel_bg  = style_color(self, ALGUI_STYLE_PROP_SEL_BG, kClassicSelBg);
    const alg_color btn_bg  = style_color(self, ALGUI_STYLE_PROP_BTN_BG, kClassicBtnBg);
    const alg_color pop_bg  = style_color(self, ALGUI_STYLE_PROP_POPUP_BG, cell_bg);
    const alg_color pop_bd  = style_color(self, ALGUI_STYLE_PROP_POPUP_BORDER, line_c);
    const alg_color accent  = style_color(self, ALGUI_STYLE_PROP_ACCENT, kModernAccentDef);

    if (r.kind == ALGUI_PROP_COLOR) {
        prop_ensure_color_popup_class(alg_widget_engine(self));
        const bool allow_def = (r.flags & ALGUI_PROP_FLAG_COLOR_ALLOW_DEFAULT) != 0u;
        const bool transp    = (r.flags & ALGUI_PROP_FLAG_COLOR_TRANSPARENT) != 0u;
        float pw = 0.0f, ph = 0.0f;
        if (!modern) {
            pw = static_cast<float>(kClassicClrCols) * kClassicClrBox + kClassicClrMargin * 2.0f;
            ph = static_cast<float>(kClassicClrRows) * kClassicClrBox + kClassicClrStripH + kClassicClrMargin * 3.0f
               + (allow_def ? (kClassicClrStripH + kClassicClrMargin) : 0.0f);
        } else {
            const float grid_w = static_cast<float>(kModernClrCols) * kModernClrTile
                               + static_cast<float>(kModernClrCols - 1) * kModernClrGap;
            const float grid_h = static_cast<float>(kModernClrRows) * kModernClrTile
                               + static_cast<float>(kModernClrRows - 1) * kModernClrGap;
            pw = grid_w + kModernClrPad * 2.0f;
            ph = kModernClrPad * 2.0f + kModernClrHeaderH + 8.0f
               + (allow_def ? (kModernClrStripH + 8.0f) : 0.0f)
               + grid_h + 10.0f + kModernClrStripH;
        }
        float px = modern ? (g.grid.x + g.grid.w - pw) : (g.grid.x + g.gutter_w + g.name_col);
        float py = row_y + g.pitch + (modern ? 2.0f : 0.0f);
        if (px + pw > win_sz.w - 6.0f) px = std::max(6.0f, win_sz.w - pw - 6.0f);
        if (px < 6.0f) px = 6.0f;
        if (py + ph > win_sz.h - 6.0f) py = std::max(6.0f, row_y - ph - 2.0f);

        alg_popup_desc desc{};
        desc.struct_size = sizeof(desc);
        desc.owner = self;
        desc.x = px;
        desc.y = py;
        desc.w = pw;
        desc.h = ph;
        desc.close_on_outside = 1;
        alg_widget panel = algui_popup_open(&desc);
        if (panel == 0) return 0;
        alg_widget_set_style_color_all(panel, ALGUI_STYLE_POPUP_BG, modern ? pop_bg : alg_color{0, 0, 0, 0});
        alg_widget_set_style_color_all(panel, ALGUI_STYLE_POPUP_BORDER, modern ? pop_bd : alg_color{0, 0, 0, 0});
        alg_widget_set_style_number(panel, ALGUI_STYLE_POPUP_RADIUS, modern ? 10.0f : 0.0f, ALG_STYLE_ANY_STATE);
        alg_widget_set_style_number(panel, ALGUI_STYLE_POPUP_PAD, 0.0f, ALG_STYLE_ANY_STATE);

        const alg_rect child_r{px, py, pw, ph};
        alg_widget cp = alg_widget_create_ex(panel, kColorPopupClass, &child_r);
        if (cp == 0) {
            algui_popup_close(panel);
            return 0;
        }
        alg_widget_set_font_size(cp, grid_font_sz);
        if (grid_font_fam != nullptr && grid_font_fam[0] != '\0') alg_widget_set_font_family(cp, grid_font_fam);
        if (auto* cs = color_popup_of(cp)) {
            cs->grid = self;
            cs->row  = row;
            cs->modern = modern;
            cs->allow_default = allow_def;
            cs->transparent_default = transp;
            cs->initial_color = r.color_argb;
            cs->bg = pop_bg;
            cs->border = pop_bd;
            cs->text = val_fg;
            cs->muted = style_color(self, ALGUI_STYLE_PROP_DISABLED_COLOR, kClassicDisabled);
            cs->pill_bg = btn_bg;
            const bool dark_pop = algui::extras::color_luma(pop_bg) < 120;
            cs->pill_hover = dark_pop
                ? alg_color{static_cast<uint8_t>(std::min(255, static_cast<int>(btn_bg.r) + 18)),
                            static_cast<uint8_t>(std::min(255, static_cast<int>(btn_bg.g) + 18)),
                            static_cast<uint8_t>(std::min(255, static_cast<int>(btn_bg.b) + 22)), 255}
                : alg_color{static_cast<uint8_t>(std::max(0, static_cast<int>(btn_bg.r) - 14)),
                            static_cast<uint8_t>(std::max(0, static_cast<int>(btn_bg.g) - 14)),
                            static_cast<uint8_t>(std::max(0, static_cast<int>(btn_bg.b) - 10)), 255};
            cs->accent = accent;
            cs->chosen = kClrInvalidIdx;
            if (r.color_argb == ALGUI_PROP_COLOR_DEFAULT && allow_def) {
                cs->chosen = kClrDefaultIdx;
            } else if (r.color_argb != ALGUI_PROP_COLOR_UNSET && r.color_argb != ALGUI_PROP_COLOR_DEFAULT) {
                const uint32_t rgb = r.color_argb & 0x00FFFFFFu;
                for (int32_t i = 0; i < 32; ++i) {
                    if (kClassicColors[i].rgb == rgb) {
                        cs->chosen = i;
                        break;
                    }
                }
            }
            if (modern) {
                color_popup_sync_springs(*cs, child_r, true);
            }
        }
        s.popup_panel = panel;
        s.popup_child = cp;
        s.popup_row   = row;
        s.popup_kind  = 2;
        return 1;
    }

    if (r.kind == ALGUI_PROP_BOOL || r.kind == ALGUI_PROP_ENUM) {
        std::vector<std::string> items;
        if (r.kind == ALGUI_PROP_BOOL) {
            items.emplace_back("真");
            items.emplace_back("假");
        } else {
            items = r.options;
        }
        if (items.empty()) return 0;

        const float item_h = modern ? 24.0f : std::max(18.0f, g.pitch + 1.0f);
        const float pad    = modern ? 3.0f : 1.0f;
        const float pw = std::max(modern ? 112.0f : 88.0f, g.grid.w - g.gutter_w - g.name_col);
        const float ph = std::min(200.0f, static_cast<float>(items.size()) * item_h + pad * 2.0f + 2.0f);
        float px = g.grid.x + g.gutter_w + g.name_col;
        float py = row_y + g.pitch + (modern ? 2.0f : 0.0f);
        if (px + pw > win_sz.w - 6.0f) px = std::max(6.0f, win_sz.w - pw - 6.0f);
        if (py + ph > win_sz.h - 6.0f) py = std::max(6.0f, row_y - ph - 2.0f);

        alg_popup_desc desc{};
        desc.struct_size = sizeof(desc);
        desc.owner = self;
        desc.x = px;
        desc.y = py;
        desc.w = pw;
        desc.h = ph;
        desc.close_on_outside = 1;
        alg_widget panel = algui_popup_open(&desc);
        if (panel == 0) return 0;

        alg_widget_set_style_color_all(panel, ALGUI_STYLE_POPUP_BG, modern ? pop_bg : cell_bg);
        alg_widget_set_style_color_all(panel, ALGUI_STYLE_POPUP_BORDER, modern ? pop_bd : line_c);
        alg_widget_set_style_number(panel, ALGUI_STYLE_POPUP_RADIUS, modern ? 6.0f : 0.0f, ALG_STYLE_ANY_STATE);
        alg_widget_set_style_number(panel, ALGUI_STYLE_POPUP_PAD, pad, ALG_STYLE_ANY_STATE);

        const alg_rect lr{px + pad, py + pad, pw - pad * 2.0f, ph - pad * 2.0f};
        alg_widget list = alg_widget_create_ex(panel, ALGUI_CLASS_LIST_VIEW, &lr);
        if (list == 0) {
            algui_popup_close(panel);
            return 0;
        }
        const float widths[1] = {lr.w};
        const char* titles[1] = {""};
        algui_list_view_set_columns(list, widths, titles, 1);
        alg_widget_set_style_number(list, ALGUI_STYLE_LIST_HEADER_HEIGHT, 0.0f, ALG_STYLE_ANY_STATE);
        alg_widget_set_style_number(list, ALGUI_STYLE_LIST_ROW_HEIGHT, item_h, ALG_STYLE_ANY_STATE);
        alg_widget_set_style_number(list, ALGUI_STYLE_LIST_CELL_PAD, modern ? 8.0f : 5.0f, ALG_STYLE_ANY_STATE);
        alg_widget_set_style_color_all(list, ALG_STYLE_BACKGROUND, alg_color{0, 0, 0, 0});
        alg_widget_set_style_color_all(list, ALG_STYLE_TEXT_COLOR, val_fg);
        alg_widget_set_style_color_all(list, ALGUI_STYLE_LIST_HOVER_COLOR,
                                       modern ? btn_bg : alg_color{sel_bg.r, sel_bg.g, sel_bg.b, 55});
        alg_widget_set_style_color_all(list, ALGUI_STYLE_LIST_SELECT_COLOR,
                                       modern ? sel_bg : alg_color{sel_bg.r, sel_bg.g, sel_bg.b, 95});
        alg_widget_set_font_size(list, grid_font_sz);
        if (grid_font_fam != nullptr && grid_font_fam[0] != '\0') alg_widget_set_font_family(list, grid_font_fam);

        int32_t cur_idx = -1;
        for (int32_t i = 0; i < static_cast<int32_t>(items.size()); ++i) {
            const char* one[1] = {items[static_cast<size_t>(i)].c_str()};
            algui_list_view_add_row(list, one, 1);
            if (items[static_cast<size_t>(i)] == r.value) cur_idx = i;
        }
        if (cur_idx >= 0) algui_list_view_set_selected(list, cur_idx);
        algui_list_view_on_select(list, &prop_list_popup_select, alg_widget_to_user(self));
        algui_list_view_on_activate(list, &prop_list_popup_activate, alg_widget_to_user(self));

        s.popup_panel = panel;
        s.popup_child = list;
        s.popup_row   = row;
        s.popup_kind  = 1;
        return 1;
    }

    return 0;
}

} // namespace algui::property_grid
