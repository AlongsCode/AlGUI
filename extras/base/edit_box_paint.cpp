// 编辑框的绘制流程（背景/选区/文本行/IME 组字/光标/滚动条/搜索框图标）。
#include "edit_box_internal.h"
#include "edit_line.h"
#include "../shared/extras_util.h"
#include "../shared/surface_color.h"

#include <algui/algui.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

namespace algui::edit_box {

namespace {

alg_color edit_selection_background(alg_widget widget, int32_t slot, bool focused) {
    if (focused) {
        return alg_widget_style_color(widget, ALGUI_STYLE_SELECTION_COLOR, kEditSelFocused[slot], slot);
    }
    // 未指定失焦色时优先继承普通选区色，再退回内置灰色。
    const auto fallback = alg_widget_style_color(widget, ALGUI_STYLE_SELECTION_COLOR,
                                                 kEditSelBlurred, ALG_STYLE_ANY_STATE);
    return alg_widget_style_color(widget, ALGUI_STYLE_SELECTION_BLURRED_COLOR,
                                  fallback, ALG_STYLE_ANY_STATE);
}

// 按选区边界分段绘制文本。
void edit_draw_row_runs(alg_widget widget, alg_canvas* canvas, std::string_view display,
                        const EditClusters& clusters,
                        const std::vector<float>& widths, int32_t first, int32_t last,
                        int32_t selection_start, int32_t selection_end, float x, float y,
                        float height, alg_color normal, alg_color selected) {
    const size_t from = clusters.byte(first);
    const size_t to = clusters.byte(last);
    std::string_view row = display.substr(from, to - from);
    while (!row.empty() && row.back() == '\r') row.remove_suffix(1);
    const float base = widths[static_cast<size_t>(first)];
    const alg_rect rect{x, y, widths[static_cast<size_t>(last)] - base, height};
    algui_draw_edit_line(canvas, widget, row, rect, normal);

    const int32_t lo = std::max(first, selection_start);
    const int32_t hi = std::min(last, selection_end);
    if (lo >= hi) return;
    const float left = widths[static_cast<size_t>(lo)] - base;
    const float right = widths[static_cast<size_t>(hi)] - base;
    const alg_rect clip{x + left, y, right - left, height};
    // Color the selected span without changing the shape or the origin of the row.
    alg_canvas_push_clip_rect(canvas, &clip);
    algui_draw_edit_line(canvas, widget, row, rect, selected);
    alg_canvas_pop_clip(canvas);
}

void edit_prepare_springs(alg_widget widget, EditBoxState* state, bool search_mode) {
    if (search_mode) {
        const float want_clear = edit_clear_available(widget) ? 1.0f : 0.0f;
        const float want_focus = state->focused ? 1.0f : 0.0f;
        if (state->painted_once == 0) {
            // 首帧按当前预填/预聚焦态一步就位（例如 Ctrl+F 查找框带预填词首帧即显示 × 按钮与聚焦态）
            alg_spring_snap(&state->clear_spring, want_clear);
            alg_spring_snap(&state->focus_spring, want_focus);
        } else {
            // 若在 edit_touch 之外发生程序化预填（target/value 均为 0 而已有内容），直接就位；
            // 交互式键入已由 edit_touch 先行把 target 置 1，走平滑弹性缩放淡入。
            if (want_clear > 0.5f && state->clear_spring.target == 0.0f &&
                state->clear_spring.value == 0.0f) {
                alg_spring_snap(&state->clear_spring, 1.0f);
            } else {
                edit_sync_clear_target(widget, state);
            }
            if (state->focus_spring.target != want_focus) {
                alg_spring_set_target(&state->focus_spring, want_focus);
                alg_widget_request_frame(widget, 16.0f);
            }
        }
    }
    state->painted_once = 1;
}

// One paint pass owns its strings and borrows the current layout until the clip closes.
struct EditPaint {
    alg_widget widget;
    EditBoxState* state;
    alg_canvas* canvas;
    bool search_mode;
    const float shake_dx = clamp_float(state->shake_spring.value, -4.5f, 4.5f);
    const bool has_shake = std::fabs(shake_dx) > 0.01f;
    const float flash_t = clamp_float(state->shake_flash.value, 0.0f, 1.0f);
    const float focus_t = search_mode ? clamp_float(state->focus_spring.value, 0.0f, 1.0f) : 0.0f;
    const int32_t slot = edit_slot(widget);
    const alg_rect body = alg_widget_get_bounds(widget);
    const alg_color bg = alg_widget_style_color(widget, ALG_STYLE_BACKGROUND, kEditBg[slot], slot);
    const alg_color fg = alg_widget_style_color(widget, ALG_STYLE_TEXT_COLOR, kEditFg[slot], slot);
    const alg_color focus_border_col =
        alg_widget_style_color(widget, ALG_STYLE_BORDER_COLOR, kAccent, ALG_STATE_FOCUSED);
    const float radius =
        alg_widget_style_number(widget, ALG_STYLE_BORDER_RADIUS, 0.0f, ALG_STYLE_ANY_STATE);
    const alg_rect inner = edit_inner_rect(widget);
    const float inner_y = body.y + inner.y;
    const float inner_w = inner.w;
    const float inner_h = inner.h;
    const float text_w = style_flag(widget, ALGUI_STYLE_MULTILINE) != 0
        ? std::max(1.0f, inner_w - kEditVScrollGutter) : inner_w;

    const std::string text = widget_text(widget);
    const bool password = style_flag(widget, ALGUI_STYLE_PASSWORD) != 0;
    const bool multiline = style_flag(widget, ALGUI_STYLE_MULTILINE) != 0;
    const char* placeholder =
        alg_widget_style_string(widget, ALGUI_STYLE_PLACEHOLDER, "", ALG_STYLE_ANY_STATE);
    const std::string display = edit_display_text(widget, text);
    const std::vector<float>& widths = edit_layout(widget, state, text, display);
    const size_t caret = state->text_clusters.clamp(static_cast<size_t>(state->caret_bytes));
    const float line_h = edit_line_height(widget);
    const int32_t caret_line = edit_caret_line(state, static_cast<int32_t>(caret));
    const bool has_preedit = (state->preedit_active != 0 && state->preedit_len > 0);
    const bool inline_preedit = (has_preedit && state->preedit_system_drawn == 0);
    const bool show_placeholder =
        !password && text.empty() && !has_preedit && placeholder != nullptr && placeholder[0] != '\0';
    const bool keep_sel_on_blur =
        alg_widget_style_number(widget, ALGUI_STYLE_SELECTION_KEEP_ON_BLUR, 0.0f,
                                ALG_STYLE_ANY_STATE) >= 0.5f;

    int32_t first_line = 0, last_line = 0;
    float caret_x = 0, caret_y = 0;
    size_t sel_lo = 0, sel_hi = 0;
    std::vector<float> preedit_positions{};
    float preedit_width = 0;

    void prepare_rows();
    void background() const;
    void selection() const;
    void text_rows() const;
    float composition() const;
    void draw_caret(float advance) const;
    void scrollbar() const;
    void search_icons() const;
    void draw();
};

void EditPaint::prepare_rows() {
    state->caret_bytes = static_cast<int32_t>(caret);
    const int32_t rows_visible =
        line_h > 0.0f ? static_cast<int32_t>(inner_h / line_h) : 1;
    // Follow only after caret movement. A wheel or thumb move may deliberately hide it.
    if (!multiline) {
        state->scroll_y = 0.0f;
        state->caret_follow = 0;
    } else if (state->caret_follow) {
        if (static_cast<float>(caret_line) < state->scroll_y) {
            state->scroll_y = static_cast<float>(caret_line);
        } else if (rows_visible > 0 &&
                   static_cast<float>(caret_line) >= state->scroll_y + static_cast<float>(rows_visible)) {
            state->scroll_y = static_cast<float>(caret_line - rows_visible + 1);
        }
        const float max_scroll = static_cast<float>(state->line_count - rows_visible);
        if (state->scroll_y > max_scroll) state->scroll_y = max_scroll > 0.0f ? max_scroll : 0.0f;
        if (state->scroll_y < 0.0f) state->scroll_y = 0.0f;
        state->caret_follow = 0;      // 本帧跟随完毕；下次 edit_touch 再置 1
    }

    edit_ensure_caret_visible(widget, state, text, display, widths);
    caret_x = body.x + inner.x + edit_caret_rel_x(state, widths, caret) - state->scroll_x;
    caret_y =
        multiline ? inner_y + (static_cast<float>(caret_line) - state->scroll_y) * line_h
                  : inner_y + (inner_h - line_h) * 0.5f;
    edit_range(text, state->caret_bytes, state->anchor_bytes, sel_lo, sel_hi);
    if (inline_preedit) {
        const std::string_view pre(state->preedit, static_cast<size_t>(state->preedit_len));
        preedit_positions = edit_shape_line(widget, pre);
        preedit_width = preedit_positions.back();
    }

    // Include partially clipped rows and the exact lower edge, as in row hit testing.
    if (multiline && line_h > 0) {
        first_line = std::max(0, static_cast<int32_t>(state->scroll_y) - 1);
        const float bottom =
            std::min(static_cast<float>(state->line_count), state->scroll_y + inner_h / line_h);
        last_line = std::min(state->line_count, static_cast<int32_t>(bottom) + 1);
    } else {
        first_line = multiline ? 0 : caret_line;
        last_line = multiline ? state->line_count : std::min(state->line_count, first_line + 1);
    }
}

void EditPaint::background() const {
    alg_color border =
        alg_widget_style_color(widget, ALG_STYLE_BORDER_COLOR, kEditBorder[slot], slot);
    const float border_w =
        alg_widget_style_number(widget, ALG_STYLE_BORDER_WIDTH, 1.0f, ALG_STYLE_ANY_STATE);

    if (search_mode && slot != ALG_STATE_DISABLED) {
        const int32_t base_slot = (slot == ALG_STATE_HOVER) ? ALG_STATE_HOVER : ALG_STATE_NORMAL;
        const alg_color base_border =
            alg_widget_style_color(widget, ALG_STYLE_BORDER_COLOR, kEditBorder[base_slot], base_slot);
        border = blend_color(base_border, focus_border_col, focus_t);
    }

    constexpr alg_color kShakeCrimson{235, 82, 98, 255};
    if (flash_t > 0.01f) {
        border = blend_color(border, kShakeCrimson, flash_t * 0.92f);
    }

    // 先绘制外环和错误指示，再用底板覆盖内侧。
    if ((search_mode && focus_t > 0.01f) || flash_t > 0.01f) {
        const alg_rect halo{body.x - 1.0f, body.y - 1.0f, body.w + 2.0f, body.h + 2.0f};
        const float halo_r = radius > 0.0f ? (radius + 1.0f) : 2.0f;
        if (search_mode && focus_t > 0.01f && flash_t < 0.95f) {
            const float a_mul = focus_t * (1.0f - flash_t * 0.8f);
            const alg_color halo_col{
                focus_border_col.r, focus_border_col.g, focus_border_col.b,
                static_cast<uint8_t>(56.0f * a_mul + 0.5f)};
            if (halo_col.a > 0) {
                alg_canvas_stroke_round_rect(canvas, &halo, halo_r, halo_col, 2.2f);
            }
        }
        if (flash_t > 0.01f) {
            const alg_color red_halo{
                kShakeCrimson.r, kShakeCrimson.g, kShakeCrimson.b,
                static_cast<uint8_t>(74.0f * flash_t + 0.5f)};
            if (red_halo.a > 0) {
                alg_canvas_stroke_round_rect(canvas, &halo, halo_r, red_halo, 2.4f);
            }
        }
    }

    if (radius > 0.0f) {
        alg_canvas_fill_round_rect(canvas, &body, radius, bg);
        if (border_w > 0.0f && border.a > 0) {
            alg_canvas_stroke_round_rect(canvas, &body, radius, border, border_w);
        }
    } else {
        alg_canvas_fill_rect(canvas, &body, bg);
        if (border_w > 0.0f && border.a > 0) {
            // 描边以路径为中心，向内缩进半个线宽以保持边框在控件内。
            const float inset = border_w * 0.5f;
            const alg_rect frame{body.x + inset, body.y + inset,
                                 body.w - border_w, body.h - border_w};
            if (frame.w > 0.0f && frame.h > 0.0f) {
                alg_canvas_stroke_rect(canvas, &frame, border, border_w);
            } else {
                alg_canvas_fill_rect(canvas, &body, border);
            }
        }
    }
}

void EditPaint::selection() const {
    if (sel_lo != sel_hi && !show_placeholder && (state->focused || keep_sel_on_blur)) {
        const alg_color sel = edit_selection_background(widget, slot, state->focused != 0);
        if (sel.a > 0) {
            const int32_t lo_line = edit_line_of(state, static_cast<int32_t>(sel_lo));
            const int32_t hi_line = edit_line_of(state, static_cast<int32_t>(sel_hi));
            for (int32_t li = lo_line; li <= hi_line && li < state->line_count; ++li) {
                const float row_y = multiline
                                        ? inner_y + (static_cast<float>(li) - state->scroll_y) * line_h
                                        : inner_y;
                const float row_h = multiline ? line_h : inner_h;
                // 这一行上被选中的区间 [a, b)：首行从 sel_lo 起、末行到 sel_hi 止、中间整行
                const int32_t row_start = state->lines[li].start;
                const int32_t row_end = state->lines[li].end;
                const int32_t a = (static_cast<int32_t>(sel_lo) > row_start)
                                      ? static_cast<int32_t>(sel_lo)
                                      : row_start;
                const int32_t b = (static_cast<int32_t>(sel_hi) < row_end)
                                      ? static_cast<int32_t>(sel_hi)
                                      : row_end;
                const float origin = widths[static_cast<size_t>(state->text_clusters.before(
                    static_cast<size_t>(row_start)))];
                const float origin_x = body.x + inner.x;
                const float x0 = origin_x + widths[static_cast<size_t>(state->text_clusters.before(
                                     static_cast<size_t>(a)))] - origin - state->scroll_x;
                float x1 = origin_x + widths[static_cast<size_t>(state->text_clusters.before(
                                      static_cast<size_t>(b)))] - origin - state->scroll_x;
                if (b == row_end && li < hi_line) x1 += line_h * 0.5f;
                if (x1 > x0) {
                    const alg_rect sel_rect{x0, row_y, x1 - x0, row_h};
                    alg_canvas_fill_rect(canvas, &sel_rect, sel);
                }
            }
        }
    }
}

void EditPaint::text_rows() const {
    const char* drawing = show_placeholder ? placeholder : display.c_str();
    if (show_placeholder) {
        const alg_color color =
            alg_widget_style_color(widget, ALGUI_STYLE_PLACEHOLDER_COLOR, kPlaceholderFg, slot);
        if (multiline) {
            const bool wrap = style_flag(widget, ALGUI_STYLE_WORD_WRAP) != 0;
            const std::string_view ph(drawing);
            EditClusters ph_clusters;
            std::vector<float> ph_widths;
            if (wrap) {
                ph_clusters.build(ph);
                ph_widths.reserve(ph_clusters.offsets.size());
                const float pad = inner.x;
                size_t s0 = 0;
                for (;;) {
                    const size_t nl = ph.find('\n', s0);
                    const auto seg = edit_shape_line(widget, ph.substr(s0, nl - s0));
                    for (float x : seg) ph_widths.push_back(pad + x);
                    if (nl == std::string_view::npos) break;
                    s0 = nl + 1;
                }
            }
            const int32_t total = static_cast<int32_t>(ph.size());
            int32_t hard_start = 0;
            float row_y = inner_y;
            const alg_rect clip_r{body.x + inner.x, inner_y, text_w, inner_h};
            alg_canvas_push_clip_rect(canvas, &clip_r);
            for (;;) {
                int32_t hard_end = hard_start;
                while (hard_end < total && ph[static_cast<size_t>(hard_end)] != '\n') ++hard_end;
                const bool has_nl = hard_end < total;
                int32_t row_start = hard_start;
                for (;;) {
                    const int32_t row_end = wrap
                        ? edit_wrap_row(ph, ph_clusters, ph_widths, row_start, text_w, hard_end)
                        : hard_end;
                    if (row_y >= inner_y + inner_h) break;
                    if (row_end > row_start) {
                        const std::string line(ph.substr(static_cast<size_t>(row_start),
                                                         static_cast<size_t>(row_end - row_start)));
                        const alg_rect lr{body.x + inner.x, row_y, text_w, line_h};
                        alg_canvas_draw_text(canvas, widget, line.c_str(), &lr, color,
                                             ALG_ALIGN_LEFT, ALG_VALIGN_TOP);
                    }
                    row_y += line_h;
                    if (row_end >= hard_end) break;
                    row_start = row_end;
                }
                if (!has_nl || row_y >= inner_y + inner_h) break;
                hard_start = hard_end + 1;
            }
            alg_canvas_pop_clip(canvas);
        } else {
            const float hint_y = body.y + 1.0f;
            const float hint_h = std::max(1.0f, body.h - 2.0f);
            const alg_rect hint{body.x + inner.x, hint_y, inner_w, hint_h};
            alg_canvas_draw_text(canvas, widget, drawing, &hint, color, ALG_ALIGN_LEFT,
                                 ALG_VALIGN_MIDDLE);
        }
    } else if (drawing[0] != '\0') {
        const alg_color color = fg;
        const alg_color sel_text =
            state->focused
                ? alg_widget_style_color(widget, ALGUI_STYLE_SELECTION_TEXT_COLOR, color, slot)
                : alg_widget_style_color(
                      widget, ALGUI_STYLE_SELECTION_BLURRED_TEXT_COLOR,
                      alg_widget_style_color(widget, ALGUI_STYLE_SELECTION_TEXT_COLOR, color, slot),
                      ALG_STYLE_ANY_STATE);
        const bool repaint_sel =
            sel_lo != sel_hi && (state->focused || keep_sel_on_blur) &&
            (sel_text.r != color.r || sel_text.g != color.g || sel_text.b != color.b ||
             sel_text.a != color.a);
        const float origin_x = body.x + inner.x - state->scroll_x;
        // 选区边界换算成簇号一次（display 与真文本的字节空间不同，不能直接用字节偏移）：
        // sel_lo / sel_hi 是真文本的字节偏移，widths / display 是显示串的簇。
        const int32_t sel_c0 = state->text_clusters.before(sel_lo);
        const int32_t sel_c1 = state->text_clusters.before(sel_hi);
        for (int32_t li = first_line; li < last_line; ++li) {
            const int32_t row_start = state->lines[li].start;
            const int32_t row_end = state->lines[li].end;
            if (row_end <= row_start) continue;                  // 空行：没有要画的字形
            const float row_y =
                multiline ? inner_y + (static_cast<float>(li) - state->scroll_y) * line_h
                          : inner_y;
            const float row_h = multiline ? line_h : inner_h;
            // 跳过视口外的行。
            if (multiline && (row_y + line_h < inner_y || row_y > inner_y + inner_h)) continue;
            // 每段文字只绘制一次，避免重复叠色。
            const int32_t row_c0 = state->text_clusters.before(row_start);
            const int32_t row_c1 = state->text_clusters.before(row_end);
            const alg_color sel_draw = repaint_sel ? sel_text : color;
            const int32_t sel_end_c = repaint_sel ? sel_c1 : sel_c0;
            if (inline_preedit && preedit_width > 0.0f && li == caret_line) {
                const int32_t cc = std::clamp(
                    state->text_clusters.before(caret), row_c0, row_c1);
                if (cc > row_c0) {
                    edit_draw_row_runs(widget, canvas, display, state->display_clusters(),
                                       widths, row_c0, cc, sel_c0,
                                       sel_end_c, origin_x, row_y, row_h, color, sel_draw);
                }
                if (row_c1 > cc) {
                    const float suffix_x =
                        origin_x + (widths[static_cast<size_t>(cc)] - widths[static_cast<size_t>(row_c0)]) +
                        preedit_width;
                    edit_draw_row_runs(widget, canvas, display, state->display_clusters(),
                                       widths, cc, row_c1, sel_c0,
                                       sel_end_c, suffix_x, row_y, row_h, color, sel_draw);
                }
            } else {
                edit_draw_row_runs(widget, canvas, display, state->display_clusters(),
                                   widths, row_c0, row_c1, sel_c0,
                                   sel_end_c, origin_x, row_y, row_h, color, sel_draw);
            }
        }
    }
}

float EditPaint::composition() const {
    float preedit_advance = 0.0f;      // 文本光标 → 组字串内光标 的像素宽
    if (inline_preedit) {
        const std::string_view pre(state->preedit, static_cast<size_t>(state->preedit_len));
        const alg_rect pre_rect{caret_x, caret_y, preedit_width, line_h};
        algui_draw_edit_line(canvas, widget, pre, pre_rect, fg);
        const alg_rect underline{caret_x, caret_y + line_h - 1.0f, preedit_width, 1.0f};
        alg_canvas_fill_rect(canvas, &underline, fg);
        const int32_t at = clusters_before(pre, static_cast<size_t>(state->preedit_caret));
        preedit_advance = preedit_positions[static_cast<size_t>(at)];
    }
    return preedit_advance;
}

void EditPaint::draw_caret(float preedit_advance) const {
    const bool win_active = alg_window_is_active(alg_widget_window(widget)) != 0;
    if (state->focused && win_active && state->caret_on && sel_lo == sel_hi) {
        const alg_color caret_color =
            alg_widget_style_color(widget, ALGUI_STYLE_CARET_COLOR, fg, slot);
        const alg_rect caret_rect{caret_x + preedit_advance, caret_y, 1.5f, line_h};
        alg_canvas_fill_rect(canvas, &caret_rect, caret_color);
    }
}

void EditPaint::scrollbar() const {
    if (multiline) {
        const float content_h = static_cast<float>(state->line_count) * line_h;
        vp_style(widget, state->vp);
        state->vp.set_view(inner_w, inner_h);
        state->vp.set_content(inner_w, content_h);
        state->vp.y = state->scroll_y * line_h;
        state->vp.clamp();
        if (state->vp.needs_v()) {
            // 将控件内的滚动条坐标转换为窗口坐标。
            const alg_rect bar_body{body.x + inner.x, body.y + inner.y, inner_w, inner_h};
            alg_color bar = alg_widget_style_color(widget, ALGUI_STYLE_SCROLLBAR_COLOR,
                                                   kEditScrollBar, ALG_STYLE_ANY_STATE);
            if (state->vp.hot) {
                bar = blend_color(bar, alg_color{255, 255, 255, 255}, 0.20f);
            }
            state->vp.paint_bar(canvas, true, bar_body, bar);
        }
    }
}

void EditPaint::search_icons() const {
    {
        const alg_color muted_icon =
            alg_widget_style_color(widget, ALGUI_STYLE_PLACEHOLDER_COLOR, kPlaceholderFg, slot);
        const alg_color icon_col = (slot == ALG_STATE_DISABLED)
                                       ? muted_icon
                                       : blend_color(muted_icon, focus_border_col, focus_t);
        const float pad_x = edit_pad_x(widget);
        const float r = clamp_float(body.h * 0.19f, 3.6f, 5.0f);
        const float lx = body.x + pad_x + r + 0.8f;
        const float ly = body.y + body.h * 0.5f - 0.8f - 0.5f * focus_t;
        const float k = 0.55228475f * r;
        const float diag = 0.70710678f;
        const float handle_len = r * 0.88f;

        algui::PathBuilder glass;
        glass.move_to(lx + r, ly)
            .cubic_to(lx + r, ly + k, lx + k, ly + r, lx, ly + r)
            .cubic_to(lx - k, ly + r, lx - r, ly + k, lx - r, ly)
            .cubic_to(lx - r, ly - k, lx - k, ly - r, lx, ly - r)
            .cubic_to(lx + k, ly - r, lx + r, ly - k, lx + r, ly)
            .close()
            .move_to(lx + r * diag, ly + r * diag)
            .line_to(lx + (r + handle_len) * diag, ly + (r + handle_len) * diag);

        alg_path_stroke_desc sd{};
        sd.struct_size = sizeof(sd);
        sd.width = 1.45f;
        sd.cap = ALG_CAP_ROUND;
        sd.join = ALG_JOIN_ROUND;
        glass.stroke(canvas, icon_col, &sd);
    }

    // 2) 右侧圆形 × 清除按钮（非空时弹性 0.6 -> 1.0 缩放淡入，悬停高亮）
    const float clear_v = state->clear_spring.value;
    if (clear_v > 0.02f) {
        const float alpha = clamp_float(clear_v, 0.0f, 1.0f);
        const float scale = clamp_float(0.6f + 0.4f * clear_v, 0.5f, 1.15f);
        const alg_rect cb_local = edit_clear_button_rect(widget);
        const alg_rect cb{body.x + cb_local.x, body.y + cb_local.y, cb_local.w, cb_local.h};
        const float cx = cb.x + cb.w * 0.5f;
        const float cy = cb.y + cb.h * 0.5f;

        const bool dark_bg = algui::extras::is_dark_surface(bg);
        const float tint_t = state->clear_pressed != 0
                                 ? (dark_bg ? 0.14f : 0.18f)
                                 : (state->clear_hovered != 0
                                        ? (dark_bg ? 0.22f : 0.14f)
                                        : (dark_bg ? 0.11f : 0.08f));
        const alg_color pill_base = blend_color(
            bg, dark_bg ? alg_color{255, 255, 255, 255} : alg_color{0, 0, 0, 255}, tint_t);
        const alg_color pill_col{
            pill_base.r, pill_base.g, pill_base.b,
            static_cast<uint8_t>(static_cast<float>(pill_base.a) * alpha + 0.5f)};

        const alg_color x_base = (state->clear_hovered != 0 || state->clear_pressed != 0)
                                     ? fg
                                     : blend_color(fg, bg, 0.32f);
        const alg_color x_col{
            x_base.r, x_base.g, x_base.b,
            static_cast<uint8_t>(static_cast<float>(x_base.a) * alpha + 0.5f)};

        alg_canvas_push_scale(canvas, scale, scale, cx, cy);
        alg_canvas_fill_ellipse(canvas, &cb, pill_col);

        const float arm = cb.w * 0.21f;
        algui::PathBuilder cross;
        cross.move_to(cx - arm, cy - arm)
            .line_to(cx + arm, cy + arm)
            .move_to(cx + arm, cy - arm)
            .line_to(cx - arm, cy + arm);
        alg_path_stroke_desc xsd{};
        xsd.struct_size = sizeof(xsd);
        xsd.width = 1.4f;
        xsd.cap = ALG_CAP_ROUND;
        xsd.join = ALG_JOIN_ROUND;
        cross.stroke(canvas, x_col, &xsd);
        alg_canvas_pop_scale(canvas);
    }
}

void EditPaint::draw() {
    prepare_rows();
    if (has_shake) alg_canvas_push_translation(canvas, shake_dx, 0.0f);
    background();
    alg_canvas_push_clip_round_rect(canvas, &body, radius);
    if (search_mode) {
        // 搜索框在放大镜和清除按钮之间裁剪文本、选区和光标。
        const alg_rect text_clip{body.x + inner.x - 1.0f, body.y + 1.0f,
                                 std::max(1.0f, inner_w + 2.0f), std::max(1.0f, body.h - 2.0f)};
        alg_canvas_push_clip_rect(canvas, &text_clip);
    }
    if (multiline) {
        // 文字、选区、光标都裁在滚动条沟槽左侧，避免压到滑块条。
        const alg_rect text_clip{body.x + inner.x, inner_y, text_w, inner_h};
        alg_canvas_push_clip_rect(canvas, &text_clip);
    }
    selection();
    text_rows();
    draw_caret(composition());
    if (multiline) alg_canvas_pop_clip(canvas);
    scrollbar();
    if (search_mode) {
        alg_canvas_pop_clip(canvas);
        search_icons();
    }
    alg_canvas_pop_clip(canvas);
    if (has_shake) alg_canvas_pop_translation(canvas);
}

} // namespace

int32_t edit_paint(alg_widget widget, EditBoxState* state, alg_canvas* canvas) {
    if (!canvas) return 0;
    const bool search_mode = edit_is_search_mode(widget);
    edit_prepare_springs(widget, state, search_mode);
    EditPaint{widget, state, canvas, search_mode}.draw();
    return 1;
}

} // namespace algui::edit_box
