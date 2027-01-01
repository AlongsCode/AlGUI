// 选项卡（algui.tab）多风格标签条、卡片接缝、滚动箭头与焦点环绘制。
#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "shared/extras_draw.h"
#include "shared/extras_util.h"
#include "tab_ctl_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace algui::tab {
namespace {

/// 焦点是否落在本选择夹或其任意子控件（如当前页里的代码编辑框）上。
/// 焦点位于页内编辑器时，外层标签保留焦点边框。
bool tab_subtree_focused(alg_widget self) {
    alg_window win = alg_widget_window(self);
    if (win == 0 || !alg_window_is_active(win)) return false;
    if (alg_widget_get_state(self) == ALG_STATE_FOCUSED) return true;
    alg_widget cur = alg_window_focused_widget(win);
    while (cur != 0) {
        if (cur == self) return true;
        cur = alg_widget_parent(cur);
    }
    return false;
}

/// 绘制关闭按钮的细叉。
void tab_draw_close_x(alg_canvas* canvas, float wx, float wy, float size, alg_color color) {
    if (canvas == nullptr || color.a == 0 || size < 6.0f) return;
    const float half_arm = std::clamp(size * 0.24f, 3.0f, 4.5f);
    draw_fluent_cross(canvas, wx + size * 0.5f, wy + size * 0.5f, half_arm, 1.15f, color);
}

/// 画滚动箭头 Fluent 细折线（dir: 0 左 ‹, 1 右 ›, 2 上 ∧, 3 下 ∨）。
void tab_draw_arrow_tri(alg_canvas* canvas, const alg_rect& r, int32_t dir, alg_color color) {
    if (canvas == nullptr || color.a == 0 || r.w <= 0.0f || r.h <= 0.0f) return;
    const float cx = r.x + r.w * 0.5f;
    const float cy = r.y + r.h * 0.5f;
    const float arm = std::clamp(std::min(r.w, r.h) * 0.20f, 3.2f, 4.5f);
    draw_fluent_chevron(canvas, cx, cy, dir, arm, 1.3f, color);
}

/// 画单个标签的内部内容（图标 + 标题 + 未保存圆点 / 关闭叉）。
void tab_draw_item_content(alg_canvas* canvas, alg_widget self, const TabState& s,
                           int32_t i, int32_t placement, alg_color text_c, alg_color text_on,
                           alg_color disabled_c, alg_color accent, alg_color close_c,
                           alg_color hover_c) {
    const alg_rect& r = s.rects[static_cast<size_t>(i)];
    if (r.w <= 0.0f || r.h <= 0.0f) return;

    const bool active = (i == s.selected);
    const bool disabled = tab_item_disabled(s, i);
    const alg_color fg = disabled ? disabled_c : (active ? text_on : text_c);

    alg_rect icon_r{};
    const bool has_icon = tab_icon_rect_win(self, s, i, &icon_r);
    if (has_icon) {
        alg_canvas_draw_image(canvas, s.icons[static_cast<size_t>(i)], &icon_r,
                              disabled ? 110u : 255u);
    }

    alg_rect close_local{};
    const bool show_close = tab_close_rect_local(self, s, i, &close_local) != 0;
    const bool modified = tab_item_modified(s, i);
    alg_rect slot_w{};
    const bool has_slot = (show_close || modified) && tab_close_slot_win(self, s, i, &slot_w);

    // 横排标签在没有图标和关闭按钮时居中显示文字。
    alg_rect tr = r;
    alg_halign halign = ALG_ALIGN_CENTER;
    if (tab_is_vertical_placement(placement) || has_icon || has_slot) {
        const float pad = std::min(style_num(self, ALGUI_STYLE_TAB_PAD_X, 14.0f), r.w * 0.2f);
        float left = has_icon ? (icon_r.x + icon_r.w + 6.0f)
                              : (tab_is_vertical_placement(placement) ? (r.x + pad) : (r.x + std::max(6.0f, pad * 0.6f)));
        float right = has_slot ? (slot_w.x - 4.0f) : (r.x + r.w - pad * 0.5f);
        if (right < left) right = left;
        tr = alg_rect{left, r.y, right - left, r.h};
        halign = (tab_is_vertical_placement(placement) || has_icon) ? ALG_ALIGN_LEFT : ALG_ALIGN_CENTER;
    }
    if (tr.w > 1.0f) {
        alg_canvas_push_clip_rect(canvas, &tr);
        if (active && tab_variant_of(self) == ALGUI_TAB_VARIANT_CARD) {
            // 活动标签使用半粗字重。
            alg_canvas_draw_text_weighted(canvas, self, s.titles[static_cast<size_t>(i)].c_str(),
                                          &tr, fg, halign, ALG_VALIGN_MIDDLE, 600);
        } else {
            alg_canvas_draw_text(canvas, self, s.titles[static_cast<size_t>(i)].c_str(), &tr,
                                 fg, halign, ALG_VALIGN_MIDDLE);
        }
        alg_canvas_pop_clip(canvas);
    }

    if (has_slot) {
        const bool close_hovered = show_close && (s.hover_close == i);
        if (close_hovered) {
            // 独立提亮关闭叉悬停胶囊，避免复用 tab-hover 在悬停非活动标签上隐身
            const alg_color cbg = hover_c.a > 0
                ? alg_color{
                      static_cast<uint8_t>(hover_c.r + (static_cast<int>(text_on.r) - hover_c.r) * 26 / 100),
                      static_cast<uint8_t>(hover_c.g + (static_cast<int>(text_on.g) - hover_c.g) * 26 / 100),
                      static_cast<uint8_t>(hover_c.b + (static_cast<int>(text_on.b) - hover_c.b) * 26 / 100),
                      hover_c.a}
                : alg_color{text_on.r, text_on.g, text_on.b, 36};
            alg_canvas_fill_round_rect(canvas, &slot_w, 4.0f, cbg);
        }
        if (modified && !close_hovered) {
            const float dot_d = std::clamp(slot_w.w * 0.42f, 5.0f, 7.0f);
            const alg_rect dot{slot_w.x + (slot_w.w - dot_d) * 0.5f,
                               slot_w.y + (slot_w.h - dot_d) * 0.5f, dot_d, dot_d};
            alg_canvas_fill_ellipse(canvas, &dot, active ? accent : fg);
        } else if (show_close && close_c.a > 0) {
            tab_draw_close_x(canvas, slot_w.x, slot_w.y, slot_w.w, close_hovered ? text_on : close_c);
        }
    }
}

/// 绘制文档页签的外轮廓、焦点边框及其与内容区的接缝。
void tab_draw_card_active(alg_canvas* canvas, const TabState& s, const alg_rect& r,
                          int32_t placement, float radius, float frame_w,
                          alg_color pill, alg_color page_bg, alg_color track,
                          alg_color border_c,
                          alg_color drag_wash = alg_color{0, 0, 0, 0}) {
    if (r.w <= 0.0f || r.h <= 0.0f) return;
    // 整像素对齐标签边，避免 1px 竖向/横向细描边因小数坐标被抗锯齿糊成 2px 虚边
    const float rx = std::round(r.x);
    const float ry = std::round(r.y);
    const float rx2 = std::round(r.x + r.w);
    const float ry2 = std::round(r.y + r.h);
    const alg_rect sr_rect{rx, ry, std::max(0.0f, rx2 - rx), std::max(0.0f, ry2 - ry)};
    if (sr_rect.w <= 0.0f || sr_rect.h <= 0.0f) return;

    float rad = radius;
    if (rad > sr_rect.w * 0.45f) rad = sr_rect.w * 0.45f;
    if (rad > sr_rect.h * 0.45f) rad = sr_rect.h * 0.45f;
    const alg_color fill = pill.a > 0 ? pill : page_bg;
    const float fw = frame_w > 0.0f ? frame_w : 1.0f;
    const float half = fw * 0.5f;

    const bool touches_seam =
        (placement == ALGUI_TAB_TOP    && std::fabs(ry2 - s.content.y) <= 1.5f) ||
        (placement == ALGUI_TAB_BOTTOM && std::fabs(ry - (s.content.y + s.content.h)) <= 1.5f) ||
        (placement == ALGUI_TAB_LEFT   && std::fabs(rx2 - s.content.x) <= 1.5f) ||
        (placement == ALGUI_TAB_RIGHT  && std::fabs(rx - (s.content.x + s.content.w)) <= 1.5f);

    if (!touches_seam) {
        // 多行未贴缝（COMPRESS_WRAP 非末行）：画完整四边圆角卡片
        if (fill.a > 0) alg_canvas_fill_round_rect(canvas, &sr_rect, rad, fill);
        if (drag_wash.a > 0) alg_canvas_fill_round_rect(canvas, &sr_rect, rad, drag_wash);
        if (border_c.a > 0 && frame_w > 0.0f) {
            const alg_rect sr{sr_rect.x + half, sr_rect.y + half,
                              std::max(0.0f, sr_rect.w - fw), std::max(0.0f, sr_rect.h - fw)};
            alg_canvas_stroke_round_rect(canvas, &sr, rad, border_c, fw);
        }
        return;
    }

    // 贴缝卡片：把圆角矩形向接缝外延 rad + fw，再用裁剪框在接缝处齐平切掉内侧底边，
    // 外侧保留抗锯齿圆角，内侧与文档框衔接。
    alg_rect clip{};
    alg_rect ext{};
    alg_rect bridge{};
    const float extend = rad + fw + 4.0f;
    const float seam_y_top = std::round(s.content.y);
    const float seam_y_bot = std::round(s.content.y + s.content.h);
    const float seam_x_left = std::round(s.content.x);
    const float seam_x_right = std::round(s.content.x + s.content.w);
    if (placement == ALGUI_TAB_TOP) {
        clip = alg_rect{rx - 1.0f, ry - 1.0f, sr_rect.w + 2.0f, (seam_y_top - ry) + fw + 1.0f};
        ext  = alg_rect{rx + half, ry + half, std::max(0.0f, sr_rect.w - fw), sr_rect.h + extend};
        bridge = alg_rect{rx + fw, seam_y_top - 1.0f, std::max(0.0f, sr_rect.w - fw * 2.0f), fw + 2.0f};
    } else if (placement == ALGUI_TAB_BOTTOM) {
        clip = alg_rect{rx - 1.0f, seam_y_bot - fw, sr_rect.w + 2.0f, (ry2 - seam_y_bot) + fw + 1.0f};
        ext  = alg_rect{rx + half, ry - extend, std::max(0.0f, sr_rect.w - fw), sr_rect.h + extend - half};
        bridge = alg_rect{rx + fw, seam_y_bot - fw - 1.0f,
                          std::max(0.0f, sr_rect.w - fw * 2.0f), fw + 2.0f};
    } else if (placement == ALGUI_TAB_LEFT) {
        clip = alg_rect{rx - 1.0f, ry - 1.0f, (seam_x_left - rx) + fw + 1.0f, sr_rect.h + 2.0f};
        ext  = alg_rect{rx + half, ry + half, sr_rect.w + extend, std::max(0.0f, sr_rect.h - fw)};
        bridge = alg_rect{seam_x_left - 1.0f, ry + fw, fw + 2.0f, std::max(0.0f, sr_rect.h - fw * 2.0f)};
    } else {
        clip = alg_rect{seam_x_right - fw, ry - 1.0f, (rx2 - seam_x_right) + fw + 1.0f, sr_rect.h + 2.0f};
        ext  = alg_rect{rx - extend, ry + half, sr_rect.w + extend - half, std::max(0.0f, sr_rect.h - fw)};
        bridge = alg_rect{seam_x_right - fw - 1.0f, ry + fw,
                          fw + 2.0f, std::max(0.0f, sr_rect.h - fw * 2.0f)};
    }

    alg_canvas_push_clip_rect(canvas, &clip);
    if (fill.a > 0) alg_canvas_fill_round_rect(canvas, &ext, rad, fill);
    if (drag_wash.a > 0) alg_canvas_fill_round_rect(canvas, &ext, rad, drag_wash);
    if (border_c.a > 0 && frame_w > 0.0f) {
        alg_canvas_stroke_round_rect(canvas, &ext, rad, border_c, fw);
    }
    alg_canvas_pop_clip(canvas);

    // 用活动标签覆盖下方内容框的顶边。
    if (fill.a > 0 && bridge.w > 0.0f && bridge.h > 0.0f) {
        alg_canvas_fill_rect(canvas, &bridge, fill);
    }

    // 未贴近边缘的一侧使用 3px 内凹圆角衔接内容区。
    const float fillet = std::min(rad, 3.0f);
    if (frame_w > 0.0f && fillet >= 1.5f && border_c.a > 0 && fill.a > 0 && track.a > 0) {
        auto draw_concave = [&](const alg_rect& quad, float cx, float cy) {
            if (quad.w <= 0.0f || quad.h <= 0.0f) return;
            const alg_rect circle{cx - fillet, cy - fillet, fillet * 2.0f, fillet * 2.0f};
            alg_canvas_push_clip_rect(canvas, &quad);
            alg_canvas_fill_rect(canvas, &quad, fill);
            alg_canvas_fill_round_rect(canvas, &circle, fillet, track);
            alg_canvas_stroke_round_rect(canvas, &circle, fillet, border_c, fw);
            alg_canvas_pop_clip(canvas);
        };
        if (placement == ALGUI_TAB_TOP || placement == ALGUI_TAB_BOTTOM) {
            const float lim_l = s.has_scroll_arrows ? s.tab_clip_rect.x : s.content.x;
            const float lim_r = s.has_scroll_arrows ? (s.tab_clip_rect.x + s.tab_clip_rect.w)
                                                    : (s.content.x + s.content.w);
            const bool do_l = (rx - lim_l) > fillet + 0.5f;
            const bool do_r = (lim_r - rx2) > fillet + 0.5f;
            if (placement == ALGUI_TAB_TOP) {
                if (do_l) {
                    const float cx = (rx + half) - fillet;
                    const float cy = (seam_y_top + half) - fillet;
                    draw_concave(alg_rect{cx, cy, fillet + half, fillet + half}, cx, cy);
                }
                if (do_r) {
                    const float cx = (rx2 - half) + fillet;
                    const float cy = (seam_y_top + half) - fillet;
                    draw_concave(alg_rect{rx2 - fw, cy, fillet + half, fillet + half}, cx, cy);
                }
            } else {
                if (do_l) {
                    const float cx = (rx + half) - fillet;
                    const float cy = (seam_y_bot - half) + fillet;
                    draw_concave(alg_rect{cx, seam_y_bot - fw, fillet + half, fillet + half}, cx, cy);
                }
                if (do_r) {
                    const float cx = (rx2 - half) + fillet;
                    const float cy = (seam_y_bot - half) + fillet;
                    draw_concave(alg_rect{rx2 - fw, seam_y_bot - fw, fillet + half, fillet + half}, cx, cy);
                }
            }
        } else {
            const float lim_t = s.has_scroll_arrows ? s.tab_clip_rect.y : s.content.y;
            const float lim_b = s.has_scroll_arrows ? (s.tab_clip_rect.y + s.tab_clip_rect.h)
                                                    : (s.content.y + s.content.h);
            const bool do_t = (ry - lim_t) > fillet + 0.5f;
            const bool do_b = (lim_b - ry2) > fillet + 0.5f;
            if (placement == ALGUI_TAB_LEFT) {
                if (do_t) {
                    const float cx = (seam_x_left + half) - fillet;
                    const float cy = (ry + half) - fillet;
                    draw_concave(alg_rect{cx, cy, fillet + half, fillet + half}, cx, cy);
                }
                if (do_b) {
                    const float cx = (seam_x_left + half) - fillet;
                    const float cy = (ry2 - half) + fillet;
                    draw_concave(alg_rect{cx, ry2 - fw, fillet + half, fillet + half}, cx, cy);
                }
            } else {
                if (do_t) {
                    const float cx = (seam_x_right - half) + fillet;
                    const float cy = (ry + half) - fillet;
                    draw_concave(alg_rect{seam_x_right - fw, cy, fillet + half, fillet + half}, cx, cy);
                }
                if (do_b) {
                    const float cx = (seam_x_right - half) + fillet;
                    const float cy = (ry2 - half) + fillet;
                    draw_concave(alg_rect{seam_x_right - fw, ry2 - fw, fillet + half, fillet + half}, cx, cy);
                }
            }
        }
    }
}

} // namespace

int32_t tab_paint(alg_widget self, TabState* s, const alg_widget_event_info* info) {
    alg_canvas* canvas = info->canvas;
    if (canvas == nullptr) return 0;
    tab_settle(self, *s);

    const int32_t placement = tab_placement_of(self);
    const int32_t variant = tab_variant_of(self);
    const float frame_w = tab_frame_border_of(self, variant);
    const bool focused_well = tab_subtree_focused(self);

    const alg_color track = alg_widget_style_color(self, ALGUI_STYLE_TAB_TRACK, kTabTrack,
                                                   ALG_STYLE_ANY_STATE);
    const alg_color pill = alg_widget_style_color(self, ALGUI_STYLE_TAB_PILL, kTabPill,
                                                  ALG_STYLE_ANY_STATE);
    const alg_color hover_c = alg_widget_style_color(self, ALGUI_STYLE_TAB_HOVER, kTabHover,
                                                     ALG_STYLE_ANY_STATE);
    const alg_color text_c = alg_widget_style_color(self, ALGUI_STYLE_TAB_TEXT, kTabText,
                                                    ALG_STYLE_ANY_STATE);
    const alg_color text_on = alg_widget_style_color(self, ALGUI_STYLE_TAB_TEXT_ACTIVE,
                                                     kTabTextOn, ALG_STYLE_ANY_STATE);
    const alg_color page_bg = alg_widget_style_color(self, ALGUI_STYLE_TAB_PAGE_BG,
                                                     kTabPageBg, ALG_STYLE_ANY_STATE);
    const alg_color line_c = alg_widget_style_color(self, ALGUI_STYLE_TAB_LINE, kTabLine,
                                                    ALG_STYLE_ANY_STATE);
    const alg_color accent = alg_widget_style_color(self, ALGUI_STYLE_TAB_ACCENT,
                                                    kTabAccent, ALG_STYLE_ANY_STATE);
    const alg_color unfocused_accent = alg_widget_style_color(
        self, ALGUI_STYLE_TAB_UNFOCUSED_ACCENT,
        variant == ALGUI_TAB_VARIANT_CARD ? kTabUnfocused : line_c, ALG_STYLE_ANY_STATE);
    const alg_color disabled_c = alg_widget_style_color(
        self, ALGUI_STYLE_TAB_DISABLED_TEXT, kTabDisabled, ALG_STYLE_ANY_STATE);
    const alg_color close_c = alg_widget_style_color(self, ALGUI_STYLE_TAB_CLOSE_COLOR,
                                                     text_c, ALG_STYLE_ANY_STATE);
    const alg_color active_border = focused_well ? accent : unfocused_accent;
    const float radius = style_num(self, ALG_STYLE_BORDER_RADIUS,
                                   variant == ALGUI_TAB_VARIANT_CARD ? 5.0f : 8.0f);

    // 1) 铺页区底色与标签条底色
    if (page_bg.a > 0 && s->content.w > 0.0f && s->content.h > 0.0f) {
        alg_canvas_fill_rect(canvas, &s->content, page_bg);
    }
    if (track.a > 0 && s->strip.w > 0.0f && s->strip.h > 0.0f) {
        alg_canvas_fill_rect(canvas, &s->strip, track);
    }

    const alg_color custom_frame = alg_widget_style_color(
        self, "tab-frame-color", alg_color{0, 0, 0, 0}, ALG_STYLE_ANY_STATE);
    const alg_color frame_c = custom_frame.a > 0 ? custom_frame : active_border;
    if (frame_w > 0.0f && frame_c.a > 0 &&
        s->content.w > frame_w * 2.0f && s->content.h > frame_w * 2.0f) {
        const float half = frame_w * 0.5f;
        const alg_rect fr{s->content.x + half, s->content.y + half,
                          s->content.w - frame_w, s->content.h - frame_w};
        alg_canvas_stroke_rect(canvas, &fr, frame_c, frame_w);
    }

    // 同步静态平板位置
    if (s->selected >= 0 && s->selected < static_cast<int32_t>(s->rects.size())) {
        if (!s->animating || s->pill_w <= 0.0f) {
            tab_pill_goal(*s, s->selected, s->pill_x, s->pill_y, s->pill_w, s->pill_h);
        }
    }

    // 裁剪标签条，防止标签绘制到箭头按钮下方。
    const bool clipped = s->has_scroll_arrows && s->tab_clip_rect.w > 0.0f && s->tab_clip_rect.h > 0.0f;
    if (clipped) alg_canvas_push_clip_rect(canvas, &s->tab_clip_rect);

    const int32_t n = static_cast<int32_t>(s->rects.size());
    if (variant == ALGUI_TAB_VARIANT_PILL) {
        if (s->selected >= 0 && s->selected < n && s->pill_w > 0.0f && pill.a > 0) {
            alg_rect pr{s->pill_x, s->pill_y, s->pill_w, s->pill_h};
            float r = std::min(radius, std::min(pr.w * 0.5f, pr.h * 0.5f));
            alg_canvas_fill_round_rect(canvas, &pr, r, pill);
        }
        if (s->hover >= 0 && s->hover != s->selected && s->hover < n &&
            !tab_item_disabled(*s, s->hover) && hover_c.a > 0) {
            const alg_rect& hr = s->rects[static_cast<size_t>(s->hover)];
            if (hr.w > 0.0f && hr.h > 0.0f) {
                float r = std::min(radius, std::min(hr.w * 0.5f, hr.h * 0.5f));
                alg_canvas_fill_round_rect(canvas, &hr, r, hover_c);
            }
        }
        for (int32_t i = 0; i < n; ++i) {
            if (tab_item_hidden(*s, i)) continue;
            tab_draw_item_content(canvas, self, *s, i, placement, text_c, text_on,
                                  disabled_c, accent, close_c, hover_c);
        }
    } else if (variant == ALGUI_TAB_VARIANT_CARD) {
        // 最后绘制选中页签，覆盖接缝。
        for (int32_t i = 0; i < n; ++i) {
            if (i == s->selected || tab_item_hidden(*s, i)) continue;
            const alg_rect& r = s->rects[static_cast<size_t>(i)];
            if (r.w <= 0.0f || r.h <= 0.0f) continue;
            if (i == s->hover && !tab_item_disabled(*s, i) && hover_c.a > 0) {
                const alg_rect hr{r.x + 1.0f, r.y + 2.0f, std::max(0.0f, r.w - 2.0f),
                                  std::max(0.0f, r.h - 4.0f)};
                const float rr = std::min(radius, std::min(hr.w * 0.5f, hr.h * 0.5f));
                alg_canvas_fill_round_rect(canvas, &hr, rr, hover_c);
            }
            // 非选中标签间的淡分隔线（横排）
            if (!tab_is_vertical_placement(placement) && line_c.a > 0 && i + 1 < n &&
                i + 1 != s->selected && i != s->hover && i + 1 != s->hover &&
                s->item_rows[static_cast<size_t>(i)] == s->item_rows[static_cast<size_t>(i + 1)]) {
                const alg_rect dv{std::floor(r.x + r.w), std::floor(r.y + r.h * 0.24f), 1.0f,
                                  std::floor(r.h * 0.52f)};
                alg_canvas_fill_rect(canvas, &dv, alg_color{line_c.r, line_c.g, line_c.b,
                                                            static_cast<uint8_t>(line_c.a / 2)});
            }
            tab_draw_item_content(canvas, self, *s, i, placement, text_c, text_on,
                                  disabled_c, accent, close_c, hover_c);
        }
        if (clipped) alg_canvas_pop_clip(canvas);
        // 选中卡片绘制在页区边框之上（滚动模式下仍受水平范围约束，但不裁接缝桥）
        if (s->selected >= 0 && s->selected < n && !tab_item_hidden(*s, s->selected)) {
            const alg_rect& sr = s->rects[static_cast<size_t>(s->selected)];
            if (sr.w > 0.0f && sr.h > 0.0f) {
                if (clipped) {
                    alg_rect active_clip = s->tab_clip_rect;
                    if (placement == ALGUI_TAB_TOP) active_clip.h += frame_w + 3.0f;
                    else if (placement == ALGUI_TAB_BOTTOM) { active_clip.y -= frame_w + 3.0f; active_clip.h += frame_w + 3.0f; }
                    else if (placement == ALGUI_TAB_LEFT) active_clip.w += frame_w + 3.0f;
                    else { active_clip.x -= frame_w + 3.0f; active_clip.w += frame_w + 3.0f; }
                    alg_canvas_push_clip_rect(canvas, &active_clip);
                }
                const bool dragging_selected =
                    s->dragging && s->drag_index == s->selected && accent.a > 0;
                const alg_color drag_wash =
                    dragging_selected ? alg_color{accent.r, accent.g, accent.b, 38}
                                      : alg_color{0, 0, 0, 0};
                tab_draw_card_active(canvas, *s, sr, placement, radius, frame_w,
                                     pill, page_bg, track,
                                     dragging_selected ? accent : active_border,
                                     drag_wash);
                tab_draw_item_content(canvas, self, *s, s->selected, placement, text_c,
                                      text_on, disabled_c, accent, close_c, hover_c);
                if (clipped) alg_canvas_pop_clip(canvas);
            }
        }
    } else if (variant == ALGUI_TAB_VARIANT_UNDERLINE) {
        // 现代扁平下划线 + 滑动强调条
        if (s->hover >= 0 && s->hover < n && !tab_item_disabled(*s, s->hover) && hover_c.a > 0) {
            const alg_rect& hr = s->rects[static_cast<size_t>(s->hover)];
            if (hr.w > 0.0f && hr.h > 0.0f) {
                const float rr = std::min(radius, std::min(hr.w * 0.5f, hr.h * 0.5f));
                alg_canvas_fill_round_rect(canvas, &hr, rr, hover_c);
            }
        }
        for (int32_t i = 0; i < n; ++i) {
            if (tab_item_hidden(*s, i)) continue;
            tab_draw_item_content(canvas, self, *s, i, placement, text_c, text_on,
                                  disabled_c, accent, close_c, hover_c);
        }
        if (s->selected >= 0 && s->selected < n && s->pill_w > 0.0f && active_border.a > 0) {
            const float bar_t = 3.0f;
            alg_rect ind{};
            if (placement == ALGUI_TAB_TOP) {
                ind = alg_rect{s->pill_x + 4.0f, s->pill_y + s->pill_h - bar_t,
                               std::max(4.0f, s->pill_w - 8.0f), bar_t};
            } else if (placement == ALGUI_TAB_BOTTOM) {
                ind = alg_rect{s->pill_x + 4.0f, s->pill_y,
                               std::max(4.0f, s->pill_w - 8.0f), bar_t};
            } else if (placement == ALGUI_TAB_LEFT) {
                ind = alg_rect{s->pill_x + s->pill_w - bar_t, s->pill_y + 4.0f,
                               bar_t, std::max(4.0f, s->pill_h - 8.0f)};
            } else {
                ind = alg_rect{s->pill_x, s->pill_y + 4.0f,
                               bar_t, std::max(4.0f, s->pill_h - 8.0f)};
            }
            alg_canvas_fill_round_rect(canvas, &ind, 1.5f, active_border);
        }
    } else {
        // 普通按钮与扁平按钮。
        const bool flat = (variant == ALGUI_TAB_VARIANT_FLAT_BUTTONS);
        for (int32_t i = 0; i < n; ++i) {
            if (tab_item_hidden(*s, i)) continue;
            const alg_rect& r = s->rects[static_cast<size_t>(i)];
            if (r.w <= 0.0f || r.h <= 0.0f) continue;
            const alg_rect br{r.x + 1.0f, r.y + 2.0f, std::max(0.0f, r.w - 2.0f),
                              std::max(0.0f, r.h - 4.0f)};
            const float rr = std::min(radius, std::min(br.w * 0.5f, br.h * 0.5f));
            const bool active = (i == s->selected);
            const bool hovered = (i == s->hover && !tab_item_disabled(*s, i));
            if (active) {
                if (pill.a > 0) alg_canvas_fill_round_rect(canvas, &br, rr, pill);
                if (active_border.a > 0) {
                    alg_canvas_stroke_round_rect(canvas, &br, rr, active_border, 1.5f);
                }
            } else if (hovered && hover_c.a > 0) {
                alg_canvas_fill_round_rect(canvas, &br, rr, hover_c);
                if (!flat && line_c.a > 0) {
                    alg_canvas_stroke_round_rect(canvas, &br, rr, line_c, 1.0f);
                }
            } else if (!flat && line_c.a > 0) {
                alg_canvas_stroke_round_rect(canvas, &br, rr, line_c, 1.0f);
            }
            if (flat && !tab_is_vertical_placement(placement) && line_c.a > 0 &&
                i + 1 < n && s->item_rows[static_cast<size_t>(i)] == s->item_rows[static_cast<size_t>(i + 1)]) {
                const alg_rect sep{r.x + r.w + 0.5f, r.y + 6.0f, 1.0f, std::max(2.0f, r.h - 12.0f)};
                alg_canvas_fill_rect(canvas, &sep, line_c);
            }
            tab_draw_item_content(canvas, self, *s, i, placement, text_c, text_on,
                                  disabled_c, accent, close_c, hover_c);
        }
    }

    if (clipped && variant != ALGUI_TAB_VARIANT_CARD) {
        alg_canvas_pop_clip(canvas);
    }

    if (s->has_scroll_arrows) {
        const bool vert = tab_is_vertical_placement(placement);
        const bool can_prev = s->first_visible > 0;
        const bool can_next = s->first_visible < s->max_first_visible;
        auto draw_btn = [&](const alg_rect& br, int32_t which, int32_t tri_dir, bool enabled) {
            if (br.w <= 0.0f || br.h <= 0.0f) return;
            if (enabled && s->hover_arrow == which && hover_c.a > 0) {
                alg_canvas_fill_round_rect(canvas, &br, 4.0f, hover_c);
            }
            tab_draw_arrow_tri(canvas, br, tri_dir, enabled ? text_on : disabled_c);
        };
        draw_btn(s->scroll_prev_rect, 0, vert ? 2 : 0, can_prev);
        draw_btn(s->scroll_next_rect, 1, vert ? 3 : 1, can_next);
    }

    // 5) 键盘焦点环（CARD 已有整圈聚焦强调边；非 CARD 保持原有外描边焦点环）
    if (variant != ALGUI_TAB_VARIANT_CARD && style_on(self, ALGUI_STYLE_FOCUS_RING, true) &&
        alg_widget_get_state(self) == ALG_STATE_FOCUSED && s->selected >= 0 && s->selected < n) {
        alg_rect ring = s->rects[static_cast<size_t>(s->selected)];
        if (ring.w > 0.0f && ring.h > 0.0f) {
            ring.x -= 1.5f;
            ring.y -= 1.5f;
            ring.w += 3.0f;
            ring.h += 3.0f;
            float rr = std::min(radius + 1.5f, std::min(ring.w * 0.5f, ring.h * 0.5f));
            alg_canvas_stroke_round_rect(canvas, &ring, rr, alg_color{96, 150, 220, 200}, 2.0f);
        }
    }

    // 6) 标签条与页区之间的 1px 分隔线（CARD 且已画文档框时由框本身承担接缝）
    if (!(variant == ALGUI_TAB_VARIANT_CARD && frame_w > 0.0f) &&
        line_c.a > 0 && s->strip.w > 0.0f && s->strip.h > 0.0f &&
        s->content.w > 0.0f && s->content.h > 0.0f) {
        alg_rect sep{};
        if (placement == ALGUI_TAB_TOP) {
            sep = alg_rect{s->strip.x, s->strip.y + s->strip.h, s->strip.w, 1.0f};
        } else if (placement == ALGUI_TAB_BOTTOM) {
            sep = alg_rect{s->strip.x, s->strip.y - 1.0f, s->strip.w, 1.0f};
        } else if (placement == ALGUI_TAB_LEFT) {
            sep = alg_rect{s->strip.x + s->strip.w, s->strip.y, 1.0f, s->strip.h};
        } else {
            sep = alg_rect{s->strip.x - 1.0f, s->strip.y, 1.0f, s->strip.h};
        }
        alg_canvas_fill_rect(canvas, &sep, line_c);
    }

    // 圆角卡片已单独绘制高亮，避免在圆角外重复绘制提示条。
    // 其余样式沿外边缘绘制，避开圆角和滚动箭头。
    if (variant != ALGUI_TAB_VARIANT_CARD &&
        s->dragging && s->drag_index >= 0 && s->drag_index < n && accent.a > 0) {
        const alg_rect& dr = s->rects[static_cast<size_t>(s->drag_index)];
        if (dr.w > 0.0f && dr.h > 0.0f) {
            if (clipped) alg_canvas_push_clip_rect(canvas, &s->tab_clip_rect);
            const bool vert = tab_is_vertical_placement(placement);
            const float span = vert ? dr.h : dr.w;
            const float inset = std::min(span * 0.25f, std::max(4.0f, radius));
            const float thick = 2.5f;
            alg_rect ind{};
            if (placement == ALGUI_TAB_TOP) {
                ind = alg_rect{dr.x + inset, dr.y, std::max(2.0f, dr.w - inset * 2.0f), thick};
            } else if (placement == ALGUI_TAB_BOTTOM) {
                ind = alg_rect{dr.x + inset, dr.y + dr.h - thick,
                               std::max(2.0f, dr.w - inset * 2.0f), thick};
            } else if (placement == ALGUI_TAB_LEFT) {
                ind = alg_rect{dr.x, dr.y + inset, thick, std::max(2.0f, dr.h - inset * 2.0f)};
            } else {
                ind = alg_rect{dr.x + dr.w - thick, dr.y + inset,
                               thick, std::max(2.0f, dr.h - inset * 2.0f)};
            }
            alg_canvas_fill_round_rect(canvas, &ind, 1.2f, accent);
            if (clipped) alg_canvas_pop_clip(canvas);
        }
    }
    return 1;
}

} // namespace algui::tab
