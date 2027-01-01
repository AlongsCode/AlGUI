// 属性表（algui.property_grid）经典与圆角风格绘制实现。
#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "property_grid_internal.h"
#include "shared/extras_draw.h"
#include "shared/surface_color.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace algui::property_grid {
namespace {

// 绘制下拉、更多和展开图标。
void draw_classic_arrow_7x4(alg_canvas* canvas, const alg_rect& btn, alg_color fg) {
    const float ox = btn.x + std::floor((btn.w - 7.0f) * 0.5f);
    const float oy = btn.y + std::floor((btn.h - 4.0f) * 0.5f);
    for (int32_t row = 0; row < 4; ++row) {
        const float w = static_cast<float>(7 - row * 2);
        const alg_rect r{ox + static_cast<float>(row), oy + static_cast<float>(row), w, 1.0f};
        alg_canvas_fill_rect(canvas, &r, fg);
    }
}

void draw_classic_dots_8x2(alg_canvas* canvas, const alg_rect& btn, alg_color fg) {
    const float ox = btn.x + std::floor((btn.w - 8.0f) * 0.5f);
    const float oy = btn.y + std::floor((btn.h - 2.0f) * 0.5f);
    for (int32_t k = 0; k < 3; ++k) {
        const alg_rect dot{ox + static_cast<float>(k * 3), oy, 2.0f, 2.0f};
        alg_canvas_fill_rect(canvas, &dot, fg);
    }
}

void draw_modern_chevron_down(alg_canvas* canvas, const alg_rect& btn, alg_color fg) {
    // 复用抗锯齿下拉箭头。
    draw_fluent_chevron(canvas, btn.x + btn.w * 0.5f, btn.y + btn.h * 0.5f, 3, 4.0f, 1.35f, fg);
}

void draw_modern_dots(alg_canvas* canvas, const alg_rect& btn, alg_color fg) {
    const float cx = btn.x + btn.w * 0.5f;
    const float cy = btn.y + btn.h * 0.5f;
    for (int32_t k = -1; k <= 1; ++k) {
        const alg_rect d{cx + static_cast<float>(k) * 3.8f - 1.1f, cy - 1.1f, 2.2f, 2.2f};
        alg_canvas_fill_round_rect(canvas, &d, 1.1f, fg);
    }
}

void draw_category_toggle_box(alg_canvas* canvas, float gx, float top, float pitch,
                              bool collapsed, alg_color fg) {
    const float sz = 9.0f;
    const float bx = gx + std::floor((kGutterW - sz) * 0.5f);
    const float by = top + std::floor((pitch - 1.0f - sz) * 0.5f);
    draw_1px_box(canvas, alg_rect{bx, by, sz, sz}, alg_color{fg.r, fg.g, fg.b, 190});
    const alg_rect hbar{bx + 2.0f, by + 4.0f, 5.0f, 1.0f};
    alg_canvas_fill_rect(canvas, &hbar, fg);
    if (collapsed) {
        const alg_rect vbar{bx + 4.0f, by + 2.0f, 1.0f, 5.0f};
        alg_canvas_fill_rect(canvas, &vbar, fg);
    }
}

void draw_classic_sunken_frame(alg_canvas* canvas, const alg_rect& b) {
    draw_3d_rect(canvas, b, alg_color{100, 100, 100, 255}, alg_color{100, 100, 100, 255});
    draw_3d_rect(canvas, alg_rect{b.x + 1.0f, b.y + 1.0f, b.w - 2.0f, b.h - 2.0f},
                 alg_color{160, 160, 160, 255}, alg_color{255, 255, 255, 255});
    draw_3d_rect(canvas, alg_rect{b.x + 2.0f, b.y + 2.0f, b.w - 4.0f, b.h - 4.0f},
                 alg_color{105, 105, 105, 255}, alg_color{227, 227, 227, 255});
}

} // namespace

int32_t prop_grid_paint(alg_widget self, PropGridState* s, const alg_widget_event_info* info) {
    if (info == nullptr || info->canvas == nullptr) return 0;
    alg_canvas* canvas = info->canvas;
    const PropGeo g = prop_layout(self, *s);

    const alg_color bg_c      = style_color(self, ALGUI_STYLE_PROP_BG, kClassicBg);
    const alg_color cell_c    = style_color(self, ALGUI_STYLE_PROP_CELL_BG, kClassicCellBg);
    const alg_color line_c    = style_color(self, ALGUI_STYLE_PROP_LINE_COLOR, kClassicLine);
    const alg_color text_c    = style_color(self, ALGUI_STYLE_PROP_TEXT_COLOR, kClassicText);
    const alg_color value_c   = style_color(self, ALGUI_STYLE_PROP_VALUE_COLOR, kClassicValue);
    const alg_color sel_bg    = style_color(self, ALGUI_STYLE_PROP_SEL_BG, kClassicSelBg);
    const alg_color sel_fg    = style_color(self, ALGUI_STYLE_PROP_SEL_TEXT, kClassicSelText);
    const alg_color dim_c     = style_color(self, ALGUI_STYLE_PROP_DISABLED_COLOR, kClassicDisabled);
    const alg_color sb_bg     = style_color(self, ALGUI_STYLE_PROP_SCROLL_BG, kClassicScrollBg);
    const alg_color sb_thumb  = style_color(self, ALGUI_STYLE_PROP_SCROLL_THUMB, kClassicScrollThumb);
    const alg_color btn_bg    = style_color(self, ALGUI_STYLE_PROP_BTN_BG, kClassicBtnBg);
    const alg_color btn_fg    = style_color(self, ALGUI_STYLE_PROP_BTN_FG, kClassicBtnFg);
    const alg_color gutter_c  = style_color(self, ALGUI_STYLE_PROP_GUTTER_BG, bg_c);
    const alg_color cat_bg    = style_color(self, ALGUI_STYLE_PROP_CATEGORY_BG, gutter_c);
    const alg_color cat_fg    = style_color(self, ALGUI_STYLE_PROP_CATEGORY_FG, text_c);
    const alg_color accent_c  = style_color(self, ALGUI_STYLE_PROP_ACCENT, kModernAccentDef);
    const int32_t bstyle      = prop_border_style(self);
    const bool modern         = (bstyle != 0);
    const bool dark_grid      = algui::extras::is_dark_surface(cell_c);

    // 1) 外框
    alg_canvas_fill_rect(canvas, &g.body, modern ? cell_c : bg_c);
    if (!modern) draw_classic_sunken_frame(canvas, g.body);
    else draw_1px_box(canvas, g.body, line_c);

    // 2) 空态
    alg_canvas_push_clip_rect(canvas, &g.inner);
    if (g.vis.empty()) {
        const alg_rect empty_r{g.grid.x + 3.0f, g.grid.y + 3.0f,
                               std::max(0.0f, g.grid.w - 6.0f), g.pitch};
        alg_canvas_draw_text(canvas, self, s->empty_text.c_str(), &empty_r,
                             text_c, ALG_ALIGN_LEFT, ALG_VALIGN_TOP);
        alg_canvas_pop_clip(canvas);
        return 1;
    }

    // 3) 行下空白填值列底色；左折叠槽铺底；名称列铺底；纵向分列线
    const int32_t total = static_cast<int32_t>(g.vis.size());
    const float content_bottom = std::min(
        g.grid.y + g.grid.h,
        g.grid.y + static_cast<float>(total - s->scroll_row) * g.pitch);
    if (content_bottom < g.grid.y + g.grid.h) {
        const alg_rect below{g.grid.x, content_bottom, g.grid.w,
                             g.grid.y + g.grid.h - content_bottom};
        alg_canvas_fill_rect(canvas, &below, cell_c);
    }
    if (g.gutter_w > 0.0f) {
        const alg_rect full_gutter{g.grid.x, g.grid.y, g.gutter_w, g.grid.h};
        alg_canvas_fill_rect(canvas, &full_gutter, gutter_c);
    }

    const float name_x = g.grid.x + g.gutter_w;
    const alg_rect name_col_bg{name_x, g.grid.y, g.name_col,
                               std::max(0.0f, content_bottom - g.grid.y)};
    alg_canvas_fill_rect(canvas, &name_col_bg, bg_c);
    const alg_rect vsep{name_x + g.name_col, g.grid.y, 1.0f,
                        std::max(0.0f, content_bottom - g.grid.y)};
    alg_canvas_fill_rect(canvas, &vsep, line_c);

    // 4) 逐可见行绘制
    const float val_x_base = name_x + g.name_col + 1.0f;
    const float val_w_base = std::max(0.0f, g.grid.w - g.gutter_w - g.name_col - 1.0f);
    for (int32_t vi = s->scroll_row; vi < total; ++vi) {
        const float top = g.grid.y + static_cast<float>(vi - s->scroll_row) * g.pitch;
        if (top >= g.grid.y + g.grid.h) break;
        const float row_h = g.pitch - 1.0f;
        const float sep_y = top + row_h;
        const int32_t row_idx = g.vis[static_cast<size_t>(vi)];
        const PropRow& row = s->rows[static_cast<size_t>(row_idx)];
        const bool selected = (row_idx == s->selected);

        if (row.kind == ALGUI_PROP_CATEGORY) {
            // 分组标题行包括底色、展开按钮和组名。
            const alg_rect cat_r{g.grid.x, top, g.grid.w, g.pitch};
            alg_canvas_fill_rect(canvas, &cat_r, selected ? alg_color{sel_bg.r, sel_bg.g, sel_bg.b, 85} : cat_bg);
            const bool is_col = (row.flags & ALGUI_PROP_FLAG_COLLAPSED) != 0u;
            draw_category_toggle_box(canvas, g.grid.x, top, g.pitch, is_col, cat_fg);
            const alg_rect title_r{name_x + 4.0f, top, std::max(0.0f, g.grid.w - g.gutter_w - 8.0f), row_h};
            alg_canvas_push_clip_rect(canvas, &cat_r);
            alg_canvas_draw_text_weighted(canvas, self, row.name.c_str(), &title_r,
                                          cat_fg, ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 600);
            alg_canvas_pop_clip(canvas);
            continue;
        }

        // 左侧折叠槽（保持干净底色，不被紫色选中态侵入）
        if (g.gutter_w > 0.0f) {
            const alg_rect gcell{g.grid.x, top, g.gutter_w, g.pitch};
            alg_canvas_fill_rect(canvas, &gcell, gutter_c);
        }

        // 名称格
        const alg_rect name_cell{name_x, top, g.name_col, row_h};
        alg_canvas_fill_rect(canvas, &name_cell, selected ? sel_bg : bg_c);
        const alg_color name_fg = selected
            ? sel_fg
            : ((row.flags & ALGUI_PROP_FLAG_DISABLED_SUB) != 0u ? dim_c : text_c);
        const float pad_l = modern ? 5.0f : 2.0f;
        const std::string disp_name = prop_display_name(row);
        const alg_rect name_txt{name_x + pad_l, top,
                                std::max(0.0f, g.name_col - pad_l - 2.0f), row_h};
        alg_canvas_push_clip_rect(canvas, &name_cell);
        alg_canvas_draw_text(canvas, self, disp_name.c_str(), &name_txt,
                             name_fg, ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
        alg_canvas_pop_clip(canvas);

        // 纵向分隔线（该行段）
        const alg_rect row_vsep{name_x + g.name_col, top, 1.0f, g.pitch};
        alg_canvas_fill_rect(canvas, &row_vsep, line_c);

        // 值格
        const bool hovered = modern && (row_idx == s->hover_row);
        const alg_rect val_cell{val_x_base, top, val_w_base, row_h};
        alg_canvas_fill_rect(canvas, &val_cell, cell_c);
        if (hovered && !selected) {
            const alg_color wash = dark_grid
                ? alg_color{255, 255, 255, 10}
                : color_with_alpha(accent_c, 0.055f);
            alg_canvas_fill_rect(canvas, &val_cell, wash);
        }

        const bool has_btn = selected && (row.flags & ALGUI_PROP_FLAG_READ_ONLY) == 0u
                             && prop_button_kind(row.kind) != 0;
        const float val_clip_w = std::max(0.0f, val_w_base - (has_btn ? g.pitch : 0.0f));
        const alg_rect val_clip{val_x_base, top, val_clip_w, row_h};
        const alg_color val_draw_fg = (row.flags & ALGUI_PROP_FLAG_DISABLED_SUB) != 0u ? dim_c : value_c;

        if (row_idx != s->edit_row) {
            alg_canvas_push_clip_rect(canvas, &val_clip);
            const float vx = name_x + g.name_col + (modern ? 6.0f : 4.0f);
            if (row.kind == ALGUI_PROP_COLOR) {
                const bool transp = (row.flags & ALGUI_PROP_FLAG_COLOR_TRANSPARENT) != 0u;
                const bool special = (row.color_argb == ALGUI_PROP_COLOR_DEFAULT
                                      || row.color_argb == ALGUI_PROP_COLOR_UNSET);
                const char* lbl = row.value.empty()
                    ? classic_color_name(row.color_argb, transp)
                    : row.value.c_str();
                if (special && !modern) {
                    const alg_rect tr{vx, top, std::max(0.0f, val_clip.x + val_clip.w - vx), row_h};
                    alg_canvas_draw_text(canvas, self, lbl, &tr, val_draw_fg,
                                         ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
                } else if (modern) {
                    const float row_cy = top + row_h * 0.5f;
                    const float dot_r = std::min(5.8f, std::max(4.4f, (row_h - 8.0f) * 0.5f));
                    const float dot_cx = vx + dot_r + 2.0f;
                    const alg_rect dot_rc{dot_cx - dot_r, row_cy - dot_r, dot_r * 2.0f, dot_r * 2.0f};
                    const float ring_r = dot_r + 2.0f;
                    const alg_rect ring_rc{dot_cx - ring_r, row_cy - ring_r, ring_r * 2.0f, ring_r * 2.0f};
                    if (special) {
                        alg_canvas_fill_ellipse(canvas, &dot_rc, btn_bg);
                        alg_canvas_stroke_round_rect(canvas, &dot_rc, dot_r,
                                                     (selected || hovered) ? accent_c : line_c, 1.1f);
                        const float tx = dot_cx + dot_r + 7.0f;
                        const alg_rect tr{tx, top, std::max(0.0f, val_clip.x + val_clip.w - tx), row_h};
                        alg_canvas_draw_text(canvas, self, lbl, &tr, val_draw_fg,
                                             ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
                    } else {
                        const alg_color sw_clr = rgb_to_alg_color(row.color_argb);
                        if (selected || hovered) {
                            const alg_color rc = swatch_ring_color(sw_clr, accent_c, dark_grid);
                            alg_canvas_stroke_round_rect(canvas, &ring_rc, ring_r,
                                                         color_with_alpha(rc, 0.90f), 1.4f);
                        } else {
                            alg_canvas_stroke_round_rect(canvas, &ring_rc, ring_r,
                                                         color_with_alpha(line_c, dark_grid ? 0.50f : 0.62f), 1.0f);
                        }
                        alg_canvas_fill_ellipse(canvas, &dot_rc, sw_clr);
                        draw_swatch_contrast_rim(canvas, dot_rc, dot_r, sw_clr, dark_grid);

                        const float tx = dot_cx + dot_r + 7.0f;
                        const float right_edge = val_clip.x + val_clip.w;
                        const float avail_w = right_edge - tx;
                        float name_right = right_edge;
                        if (avail_w >= 116.0f) {
                            char hex_tag[12];
                            std::snprintf(hex_tag, sizeof(hex_tag), "#%06X",
                                          static_cast<unsigned>(row.color_argb & 0x00FFFFFFu));
                            const float tag_w = 56.0f;
                            const float tag_h = std::min(16.0f, std::max(13.0f, row_h - 4.0f));
                            const alg_rect tag_rc{right_edge - tag_w - 4.0f,
                                                  row_cy - tag_h * 0.5f, tag_w, tag_h};
                            const alg_color pill_tint = swatch_pill_tint_color(sw_clr, dim_c, dark_grid);
                            const alg_color pill_txt = swatch_pill_text_color(sw_clr, dark_grid);
                            alg_canvas_fill_round_rect(canvas, &tag_rc, tag_h * 0.5f,
                                                       color_with_alpha(pill_tint, dark_grid ? 0.20f : 0.12f));
                            alg_canvas_stroke_round_rect(canvas, &tag_rc, tag_h * 0.5f,
                                                         color_with_alpha(pill_tint, dark_grid ? 0.52f : 0.45f), 1.0f);
                            alg_canvas_draw_text_sized(canvas, self, hex_tag, &tag_rc, pill_txt,
                                                       ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 9.5f);
                            name_right = tag_rc.x - 4.0f;
                        }
                        const alg_rect tr{tx, top, std::max(0.0f, name_right - tx), row_h};
                        alg_canvas_draw_text(canvas, self, lbl, &tr, val_draw_fg,
                                             ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
                    }
                } else {
                    const float sw_h = std::max(6.0f, g.pitch - 5.0f);
                    const alg_rect sw{vx, top + 2.0f, kSwatchW, sw_h};
                    alg_canvas_fill_rect(canvas, &sw, rgb_to_alg_color(row.color_argb));
                    draw_1px_box(canvas, sw, line_c);
                    const float tx = sw.x + sw.w + 3.0f;
                    const alg_rect tr{tx, top, std::max(0.0f, val_clip.x + val_clip.w - tx), row_h};
                    alg_canvas_draw_text(canvas, self, lbl, &tr, value_c,
                                         ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
                }
            } else if (!row.value.empty()) {
                const alg_rect tr{vx, top, std::max(0.0f, val_clip.x + val_clip.w - vx), row_h};
                alg_canvas_draw_text(canvas, self, row.value.c_str(), &tr, val_draw_fg,
                                     ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
            }
            alg_canvas_pop_clip(canvas);
        }

        // 行底分隔横线（含折叠槽时从 name_x 开始，避免切断左侧连续槽）
        const alg_rect hsep{name_x, sep_y, g.grid.w - g.gutter_w, 1.0f};
        alg_canvas_fill_rect(canvas, &hsep, line_c);
        if ((row.flags & ALGUI_PROP_FLAG_GROUP_LINE) != 0u) {
            const alg_rect gsep{name_x, sep_y - 1.0f, g.grid.w - g.gutter_w, 1.0f};
            alg_canvas_fill_rect(canvas, &gsep, line_c);
        }
    }

    // 5) 选中行右侧动作按钮
    alg_rect btn{};
    if (s->selected >= 0 && prop_button_rect_window(self, *s, s->selected, btn)) {
        const int32_t bkind = prop_button_kind(s->rows[static_cast<size_t>(s->selected)].kind);
        if (!modern) {
            alg_canvas_fill_rect(canvas, &btn, btn_bg);
            draw_3d_rect(canvas, btn, alg_color{255, 255, 255, 255}, alg_color{0, 0, 0, 255});
            if (bkind == 1) draw_classic_arrow_7x4(canvas, btn, btn_fg);
            else if (bkind == 2) draw_classic_dots_8x2(canvas, btn, btn_fg);
        } else {
            const alg_rect mbtn{btn.x + 1.0f, btn.y + 1.0f, btn.w - 2.0f, btn.h - 2.0f};
            alg_canvas_fill_round_rect(canvas, &mbtn, 3.0f, btn_bg);
            if (bkind == 1) draw_modern_chevron_down(canvas, mbtn, btn_fg);
            else if (bkind == 2) draw_modern_dots(canvas, mbtn, btn_fg);
        }
    }

    // 6) 右侧竖向滚动条
    if (g.has_sb) {
        alg_canvas_fill_rect(canvas, &g.sb_track, sb_bg);
        const float rad = std::min(3.0f, g.sb_thumb.w * 0.5f);
        alg_canvas_fill_round_rect(canvas, &g.sb_thumb, rad, sb_thumb);
    }

    alg_canvas_pop_clip(canvas);
    prop_reposition_edit(self, *s);
    return 1;
}

} // namespace algui::property_grid
