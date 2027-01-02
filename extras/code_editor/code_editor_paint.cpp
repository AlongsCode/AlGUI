#include "code_editor_internal.h"
#include "../base/edit_line.h"

#include <cmath>

namespace algui::code_editor {

namespace {

struct BracketTok {
    size_t start = 0;
    size_t end = 0;
    uint8_t family = 0; // 1=(), 2=[], 3={}
    bool is_open = false;
};

bool find_matching_bracket_bytes(std::string_view text, size_t caret_byte,
                                 size_t& a0, size_t& a1, size_t& b0, size_t& b1) {
    if (text.empty() || text.size() > 4096u) return false;
    std::vector<BracketTok> toks;
    toks.reserve(16);
    for (size_t i = 0; i < text.size();) {
        const size_t start = i;
        const uint32_t cp = decode_codepoint(text, i);
        const size_t next = next_codepoint(text, i);
        if (cp == '\'' || cp == 0x2018u || cp == 0x2019u ||
            (cp == '/' && next < text.size() && text[next] == '/')) {
            break; // line-end comment
        }
        if (cp == '"' || cp == 0x201cu) {
            i = skip_easy_string(text, next, cp, text.size());
            continue;
        }
        uint8_t fam = 0;
        bool open = false;
        if (cp == '(' || cp == 0xff08u) { fam = 1; open = true; }
        else if (cp == ')' || cp == 0xff09u) { fam = 1; open = false; }
        else if (cp == '[' || cp == 0xff3bu || cp == 0x3010u) { fam = 2; open = true; }
        else if (cp == ']' || cp == 0xff3du || cp == 0x3011u) { fam = 2; open = false; }
        else if (cp == '{' || cp == 0xff5bu) { fam = 3; open = true; }
        else if (cp == '}' || cp == 0xff5du) { fam = 3; open = false; }
        if (fam != 0) toks.push_back(BracketTok{start, next, fam, open});
        i = next;
    }
    if (toks.size() < 2u) return false;
    int hit = -1;
    for (size_t k = 0; k < toks.size(); ++k) {
        if (toks[k].end == caret_byte) {
            hit = static_cast<int>(k);
            if (!toks[k].is_open) break; // prefer closing bracket immediately before caret
        } else if (toks[k].start == caret_byte) {
            if (hit < 0 || toks[k].is_open) hit = static_cast<int>(k);
        }
    }
    if (hit < 0) return false;
    const auto& src = toks[static_cast<size_t>(hit)];
    int depth = 0;
    int match = -1;
    if (src.is_open) {
        for (size_t k = static_cast<size_t>(hit) + 1u; k < toks.size(); ++k) {
            if (toks[k].family != src.family) continue;
            if (toks[k].is_open) ++depth;
            else if (depth == 0) { match = static_cast<int>(k); break; }
            else --depth;
        }
    } else {
        for (int k = hit - 1; k >= 0; --k) {
            const auto& tk = toks[static_cast<size_t>(k)];
            if (tk.family != src.family) continue;
            if (!tk.is_open) ++depth;
            else if (depth == 0) { match = k; break; }
            else --depth;
        }
    }
    if (match < 0) return false;
    a0 = src.start;
    a1 = src.end;
    b0 = toks[static_cast<size_t>(match)].start;
    b1 = toks[static_cast<size_t>(match)].end;
    return true;
}

} // namespace

void paint_syntax_line(alg_widget self, const CodeEditor& editor, alg_canvas* canvas,
                       const ResolvedEditorTheme& theme,
                       int row, Declaration kind, int col, std::string_view text_sv,
                       const alg_rect& clip, const std::vector<Span>& extra_spans,
                       float scroll_x, int32_t sel_lo_c, int32_t sel_hi_c, alg_color sel_bg) {
    if (clip.w <= 0.0f || clip.h <= 0.0f) return;
    const bool inactive = (row >= 0 && static_cast<size_t>(row) < editor.row_flags.size() &&
        (editor.row_flags[static_cast<size_t>(row)] & ALGUI_CODE_ROW_INACTIVE));
    const bool cond_attr = !inactive && is_condition_attr_value_cell(editor, row, kind, col);
    auto span = (!inactive && kind == Declaration::None) ? syntax(theme, editor, row, text_sv)
              : cond_attr ? syntax_condition_expr(theme, editor, text_sv, true)
                          : std::vector<Span>{};
    if (!inactive && !extra_spans.empty()) span.insert(span.end(), extra_spans.begin(), extra_spans.end());
    const bool need_search = !text_sv.empty() && !editor.search_query.empty();
    const bool need_sel = !text_sv.empty() && (sel_lo_c < sel_hi_c);
    const bool check_brackets = !inactive && !text_sv.empty() && kind == Declaration::None &&
                                sel_lo_c == sel_hi_c && editor.input.widget != 0 &&
                                row == editor.row && col == editor.column;
    const bool need_range_sel = !text_sv.empty() && editor.row < 0 && !editor.editing_param &&
                                row == editor.range_sel_row && col == editor.range_sel_col &&
                                editor.range_sel_byte_len > 0 &&
                                !(row == editor.search_cur_row && col == editor.search_cur_col &&
                                  editor.range_sel_byte_start == editor.search_cur_byte_start &&
                                  editor.range_sel_byte_len == editor.search_cur_byte_len &&
                                  !editor.search_query.empty());
    const bool need_shaping = need_search || need_sel || need_range_sel || check_brackets || (!inactive && !span.empty());
    std::vector<size_t> breaks;
    std::vector<float> x;
    bool shaped = false;
    if (need_shaping) {
        shaped = measure_grapheme_xs(self, text_sv, breaks, x);
    }
    alg_canvas_push_clip_rect(canvas, &clip);
    if (check_brackets && shaped && breaks.size() >= 2) {
        const size_t ci = std::min<size_t>(static_cast<size_t>(std::max(0, sel_lo_c)), breaks.size() - 1);
        size_t a0 = 0, a1 = 0, b0 = 0, b1 = 0;
        if (find_matching_bracket_bytes(text_sv, breaks[ci], a0, a1, b0, b1)) {
            const alg_color br_fill = theme.dark ? alg_color{96, 165, 250, 56} : alg_color{37, 99, 235, 38};
            const alg_color br_stroke = theme.dark ? alg_color{122, 186, 255, 170} : alg_color{37, 99, 235, 130};
            const auto draw_pair_box = [&](size_t bs, size_t be) {
                const size_t lo_i = static_cast<size_t>(std::lower_bound(breaks.begin(), breaks.end(), bs) - breaks.begin());
                const size_t hi_i = static_cast<size_t>(std::lower_bound(breaks.begin(), breaks.end(), be) - breaks.begin());
                if (lo_i < x.size() && hi_i < x.size() && hi_i > lo_i) {
                    const float bx0 = std::max(clip.x, std::floor(clip.x + x[lo_i] - scroll_x));
                    const float bx1 = std::min(clip.x + clip.w, std::ceil(clip.x + x[hi_i] - scroll_x));
                    if (bx1 > bx0) {
                        const alg_rect hr{bx0, clip.y + 1.0f, bx1 - bx0, std::max(2.0f, clip.h - 2.0f)};
                        alg_canvas_fill_round_rect(canvas, &hr, 2.0f, br_fill);
                        alg_canvas_stroke_round_rect(canvas, &hr, 2.0f, br_stroke, 1.0f);
                    }
                }
            };
            draw_pair_box(a0, a1);
            draw_pair_box(b0, b1);
        }
    }
    if (need_search && shaped && breaks.size() >= 2) {
        const alg_color match_fill = theme.dark ? alg_color{210, 148, 42, 76} : alg_color{245, 198, 70, 108};
        const alg_color cur_fill = theme.dark ? alg_color{240, 164, 46, 152} : alg_color{255, 174, 48, 178};
        const alg_color cur_border = theme.dark ? alg_color{255, 206, 98, 238} : alg_color{214, 118, 0, 238};
        const std::string hay(text_sv);
        uint32_t flags = ALG_FR_DOWN;
        if (editor.search_match_case) flags |= ALG_FR_MATCHCASE;
        if (editor.search_whole_word) flags |= ALG_FR_WHOLEWORD;
        const int32_t hay_len = static_cast<int32_t>(hay.size());
        int32_t pos = 0;
        while (pos <= hay_len) {
            int32_t ms = 0, me = 0;
            if (!algui_find_text_utf8(hay.c_str(), pos, editor.search_query.c_str(), flags, &ms, &me)) break;
            if (me <= ms || me > hay_len) break;
            const size_t lo_i = static_cast<size_t>(
                std::lower_bound(breaks.begin(), breaks.end(), static_cast<size_t>(ms)) - breaks.begin());
            const size_t hi_i = static_cast<size_t>(
                std::lower_bound(breaks.begin(), breaks.end(), static_cast<size_t>(me)) - breaks.begin());
            if (lo_i < x.size() && hi_i < x.size() && hi_i > lo_i) {
                const float hx0 = std::max(clip.x, std::floor(clip.x + x[lo_i] - scroll_x));
                const float hx1 = std::min(clip.x + clip.w, std::ceil(clip.x + x[hi_i] - scroll_x));
                if (hx1 > hx0) {
                    const bool is_cur = (row == editor.search_cur_row &&
                                         col == editor.search_cur_col &&
                                         ms == editor.search_cur_byte_start &&
                                         (me - ms) == editor.search_cur_byte_len);
                    const alg_rect hr{hx0, clip.y + 1.0f, hx1 - hx0, std::max(2.0f, clip.h - 2.0f)};
                    alg_canvas_fill_round_rect(canvas, &hr, 2.5f, is_cur ? cur_fill : match_fill);
                    if (is_cur) {
                        alg_canvas_stroke_round_rect(canvas, &hr, 2.5f, cur_border, 1.0f);
                    }
                }
            }
            pos = me;
        }
    }
    if (need_sel && shaped && breaks.size() >= 2) {
        const size_t lo_i = std::min<size_t>(static_cast<size_t>(std::max(0, sel_lo_c)), x.size() - 1);
        const size_t hi_i = std::min<size_t>(static_cast<size_t>(std::max(0, sel_hi_c)), x.size() - 1);
        const float sx0 = std::max(clip.x, clip.x + x[lo_i] - scroll_x);
        const float sx1 = std::min(clip.x + clip.w, clip.x + x[hi_i] - scroll_x);
        if (sx1 > sx0 && sel_bg.a > 0) {
            const alg_rect sel_rect{sx0, clip.y, sx1 - sx0, clip.h};
            alg_canvas_fill_rect(canvas, &sel_rect, sel_bg);
        }
    } else if (need_range_sel && shaped && breaks.size() >= 2) {
        const size_t bs = static_cast<size_t>(std::max<int32_t>(0, editor.range_sel_byte_start));
        const size_t be = std::min<size_t>(text_sv.size(), bs + static_cast<size_t>(editor.range_sel_byte_len));
        const size_t lo_i = static_cast<size_t>(std::lower_bound(breaks.begin(), breaks.end(), bs) - breaks.begin());
        const size_t hi_i = static_cast<size_t>(std::lower_bound(breaks.begin(), breaks.end(), be) - breaks.begin());
        if (lo_i < x.size() && hi_i < x.size() && hi_i > lo_i) {
            const float sx0 = std::max(clip.x, std::floor(clip.x + x[lo_i] - scroll_x));
            const float sx1 = std::min(clip.x + clip.w, std::ceil(clip.x + x[hi_i] - scroll_x));
            if (sx1 > sx0) {
                const alg_rect rr{sx0, clip.y + 1.0f, sx1 - sx0, std::max(2.0f, clip.h - 2.0f)};
                alg_canvas_fill_round_rect(canvas, &rr, 2.0f, theme.range_selection_color);
            }
        }
    }
    if (text_sv.empty()) {
        alg_canvas_pop_clip(canvas);
        return;
    }
    const auto safe_fast_slice = [&](std::string_view sv) -> std::string_view {
        // 单色超长文本在视口左侧起点处做 UTF-8 安全前缀裁切，防止每帧对数万字符全量塑形
        if (scroll_x <= 0.0f && sv.size() > 1024u) {
            size_t cut = 512u;
            while (cut > 0 && (static_cast<unsigned char>(sv[cut]) & 0xC0u) == 0x80u) --cut;
            if (cut > 0) return sv.substr(0, cut);
        }
        return sv;
    };
    const alg_rect text{clip.x - scroll_x, clip.y,
        shaped ? std::max(clip.w + scroll_x, x.back()) : (clip.w + scroll_x), clip.h};
    if (inactive) {
        algui_draw_edit_line(canvas, self, safe_fast_slice(text_sv), text, theme.inactive_ink);
        alg_canvas_pop_clip(canvas);
        return;
    }
    alg_color ink = theme.text_ink;
    if (kind != Declaration::None && row >= 0 && static_cast<size_t>(row) < editor.rows.size()) {
        const Declaration host_k = (static_cast<size_t>(row) < editor.declarations.size())
            ? editor.declarations[static_cast<size_t>(row)].host_kind : Declaration::None;
        const Declaration eff_kind = decl_effective_kind(kind, host_k);
        const int attr_nc = decl_attr_name_cell(eff_kind);
        const int attr_vc = decl_attr_value_cell(eff_kind);
        const int rem_c = decl_remark_cell(eff_kind);
        if (dll_span_row(eff_kind)) {
            ink = theme.decl_dll_span;
        } else if (col == attr_nc) {
            ink = theme.decl_constant;
        } else if (col == attr_vc) {
            ink = cond_attr ? theme.text_ink : literal_value_color(theme, text_sv, true);
        } else if (kind != Declaration::Attribute) {
            if (is_decl_name_column(kind, col)) {
                ink = variable_color(theme, kind, true);
                if (kind == Declaration::Constant || kind == Declaration::Resource) {
                    ink = theme.decl_constant;
                } else if (kind == Declaration::Sub || assembly_row(kind) ||
                           kind == Declaration::DataType || kind == Declaration::DllCmd) {
                    ink = theme.decl_function;
                }
            } else if (is_decl_value_column(kind, col)) {
                ink = literal_value_color(theme, text_sv, false);
            } else if (is_decl_type_column(kind, col)) {
                ink = theme.decl_type;
            }
            if (col == rem_c) {
                ink = theme.decl_comment;
            }
        }
    }
    if (!shaped || span.empty() || breaks.size() < 2) {
        algui_draw_edit_line(canvas, self, safe_fast_slice(text_sv), text, ink);
    } else {
        // 按字素簇划分互斥的颜色区间，避免抗锯齿边缘重复叠画。
        const size_t n_clusters = breaks.size() - 1;
        std::vector<alg_color> cluster_colors(n_clusters, ink);
        for (const auto& part : span) {
            const auto lo = static_cast<size_t>(std::lower_bound(breaks.begin(), breaks.end(), part.first) - breaks.begin());
            const auto hi = static_cast<size_t>(std::lower_bound(breaks.begin(), breaks.end(), part.last) - breaks.begin());
            const size_t hi_clamped = std::min(hi, n_clusters);
            for (size_t c = lo; c < hi_clamped; ++c) cluster_colors[c] = part.color;
        }
        size_t run_lo = 0;
        while (run_lo < n_clusters) {
            size_t run_hi = run_lo + 1;
            while (run_hi < n_clusters && same_color_rgba(cluster_colors[run_hi], cluster_colors[run_lo])) ++run_hi;
            const float raw_x0 = (run_lo == 0) ? text.x : std::round(text.x + x[run_lo]);
            const float raw_x1 = (run_hi == n_clusters) ? (clip.x + clip.w) : std::round(text.x + x[run_hi]);
            const float x0 = std::max(clip.x, raw_x0);
            const float x1 = std::min(clip.x + clip.w, raw_x1);
            if (x1 > x0) {
                const alg_rect range{x0, text.y, x1 - x0, text.h};
                alg_canvas_push_clip_rect(canvas, &range);
                algui_draw_edit_line(canvas, self, text_sv, text, cluster_colors[run_lo]);
                alg_canvas_pop_clip(canvas);
            }
            run_lo = run_hi;
        }
    }
    alg_canvas_pop_clip(canvas);
}

void paint_live_input_overlay(alg_widget self, const CodeEditor& editor, alg_canvas* canvas,
                              const ResolvedEditorTheme& theme,
                              int row, Declaration kind, int col, float pad, alg_color sel_bg) {
    if (!editor.input.widget) return;
    if (algui_edit_box_preedit(editor.input.widget, nullptr, 0) > 0) return;
    const char* raw = alg_widget_get_text(editor.input.widget);
    const std::string_view live = raw ? raw : "";
    const alg_rect ib = alg_widget_get_bounds(editor.input.widget);
    if (ib.w <= pad * 2.0f) return;
    const alg_rect clip{ib.x + pad, ib.y, ib.w - pad * 2.0f, ib.h};
    int32_t sa = 0, sb = 0;
    algui_edit_box_selection(editor.input.widget, &sa, &sb);
    if (sa > sb) std::swap(sa, sb);
    const float scroll_x = compute_input_scroll_x(self, editor.input.widget, live, pad);
    paint_syntax_line(self, editor, canvas, theme, row, kind, col, live, clip, {}, scroll_x, sa, sb, sel_bg);
}

namespace {

void paint_cell(alg_widget self, CodeEditor& editor, alg_canvas* canvas,
                const ResolvedEditorTheme& theme, int row, int col, const alg_rect& bounds) {
    if (editor.draw && editor.draw(self, canvas, row, col, &bounds, editor.draw_user)) return;
    const auto& cell = *cell_at(editor, row, col);
    if (cell.background.a) alg_canvas_fill_rect(canvas, &bounds, cell.background);
    const auto kind = editor.source_mode ? editor.declarations[static_cast<size_t>(row)].kind : Declaration::None;
    const alg_rect border{bounds.x + bounds.w - 1, bounds.y, 1, bounds.h};
    if (kind == Declaration::None && theme.show_grid) {
        alg_canvas_fill_rect(canvas, &border, {220, 227, 237, 255});
        if (is_group_row(editor, row)) {
            const alg_rect bottom{bounds.x, bounds.y + bounds.h - 1, bounds.w, 1};
            alg_canvas_fill_rect(canvas, &bottom, {218, 226, 237, 255});
        }
    }
    const float padding = cell_padding(editor, row);
    const bool editing_this = (!editor.editing_param &&
                               !editor.drag.cross_row &&
                               !(editor.drag.mode == DragMode::Cell && editor.drag.crossed_row) &&
                               editor.row == row && editor.column == col && editor.input.widget != 0);
    if (editing_this) {
        paint_live_input_overlay(self, editor, canvas, theme, row, kind, col, padding, theme.selection_color);
        return;
    }
    if (is_flag_cell(editor, row, col)) {
        if (bounds.w <= 2.0f) return;
        const auto draw_check = [&](float cx, float cw) {
            const float left = cx + std::floor((cw - 9) / 2);
            const float y = bounds.y + std::floor((bounds.h - 7.0f) * 0.5f);
            const alg_point check[] = {{left,y+2},{left+3,y+4},{left+7,y},{left+9,y},
                                       {left+3,y+7},{left,y+4}};
            alg_canvas_fill_polygon(canvas, check, 6, theme.flag_ink);
        };
        if (!cell.text.empty()) {
            const int sub_count = flag_sub_count(kind, col);
            for (int i = 0; i < sub_count; ++i) {
                if (flag_sub_is_checked(editor, row, col, i)) {
                    const alg_rect sr = flag_sub_rect(editor, bounds, row, col, i);
                    draw_check(sr.x, sr.w);
                }
            }
        }
        if (editor.self_focused && editor.flag_caret_on && is_active_flag_cell(editor) &&
            editor.active_row == row && editor.active_col == col) {
            const alg_rect caret_r = flag_caret_rect(editor, bounds, row, col, editor.active_flag_sub);
            alg_canvas_fill_rect(canvas, &caret_r, theme.flag_ink);
        }
        return;
    }
    if (editor.self_focused && editor.row < 0 && !editor.editing_param &&
        !has_row_selection(editor) && kind != Declaration::None &&
        editor.active_row == row && editor.active_col == col && bounds.w > 2.0f) {
        const alg_color focus_fill = theme.dark ? alg_color{78, 201, 176, 30} : alg_color{0, 128, 128, 22};
        const alg_color focus_ring = theme.dark ? alg_color{78, 201, 176, 175} : alg_color{0, 128, 128, 165};
        const alg_rect inner{bounds.x + 1.0f, bounds.y + 1.0f, std::max(0.0f, bounds.w - 2.0f),
                             std::max(0.0f, bounds.h - 2.0f)};
        alg_canvas_fill_rect(canvas, &inner, focus_fill);
        alg_canvas_stroke_rect(canvas, &inner, focus_ring, 1.0f);
    }
    if (cell.text.empty() || bounds.w <= padding * 2) return;
    const alg_rect clip{bounds.x + padding, bounds.y, bounds.w - padding * 2, bounds.h};
    paint_syntax_line(self, editor, canvas, theme, row, kind, col, cell.text, clip, cell.spans, 0.0f, 0, 0, {0, 0, 0, 0});
}

void paint_declaration_frame(alg_widget self, CodeEditor& editor, alg_canvas* canvas,
                             const ResolvedEditorTheme& theme, int row, const alg_rect& bounds) {
    const auto& data = editor.declarations[static_cast<size_t>(row)];
    const auto& widths = editor.table_widths[static_cast<size_t>(data.table)];
    const Declaration eff_kind = decl_effective_kind(data.kind, data.host_kind);
    const auto* labels = declaration_titles(eff_kind, data.in_class);
    const bool is_attr_cont = (data.kind == Declaration::Attribute && data.host_kind != Declaration::None);
    const bool row_sel = is_row_selected(editor, row);
    const bool head_sel = is_decl_heading_selected(editor, row);
    const alg_color rule_normal = theme.rule_color;
    const alg_color rule_sel = theme.dark ? alg_color{112, 152, 198, 255} : alg_color{92, 138, 196, 255};
    const alg_color rule = (row_sel || head_sel) ? rule_sel : rule_normal;
    const alg_color head_sel_ink = theme.dark ? alg_color{242, 246, 255, 255} : alg_color{14, 46, 98, 255};
    alg_color header_fill{}, header_text{};
    if (data.heading) {
        header_fill = head_sel ? theme.decl_selection_color : theme.header_override;
        header_text = head_sel ? head_sel_ink : theme.header_text_color;
    }
    const alg_color effective_header_fill = header_fill.a ? header_fill : decl_header_fill(theme, eff_kind);
    float x = bounds.x;
    const float th = editor.metrics.table_row_h;
    const int next_slot = (row >= 0 && static_cast<size_t>(row) < editor.slots.size())
        ? editor.slots[static_cast<size_t>(row)] + 1 : -1;
    const bool has_next_visible_same_table =
        (row + 1 < static_cast<int>(editor.declarations.size()) &&
         next_slot >= 0 && next_slot < static_cast<int>(editor.visible.size()) &&
         editor.visible[static_cast<size_t>(next_slot)] == row + 1 &&
         editor.declarations[static_cast<size_t>(row + 1)].table == data.table);
    if (dll_span_row(eff_kind)) {
        const float width = declaration_table_width(editor, row);
        if (data.heading) {
            const alg_rect band{x, bounds.y - th, width, th};
            alg_canvas_fill_rect(canvas, &band, effective_header_fill);
            const alg_rect label{x + kPadding, band.y, width - 2 * kPadding, band.h};
            algui_draw_edit_line(canvas, self, labels[0], label, header_text);
            const alg_rect top_bar{x, band.y, width, 1};
            alg_canvas_fill_rect(canvas, &top_bar, head_sel ? rule_sel : rule_normal);
        }
        const float h = data.heading ? th * 2 : th;
        const alg_rect left_bar{x, bounds.y + bounds.h - h, 1, h};
        const alg_rect right_bar{x + width, bounds.y + bounds.h - h, 1, h};
        const alg_rect top_bar{x, bounds.y, width, 1};
        alg_canvas_fill_rect(canvas, &left_bar, rule);
        alg_canvas_fill_rect(canvas, &right_bar, rule);
        alg_canvas_fill_rect(canvas, &top_bar, rule);
        if (!has_next_visible_same_table) {
            const alg_rect bottom_bar{x, bounds.y + bounds.h - 1, width + 1, 1};
            alg_canvas_fill_rect(canvas, &bottom_bar, row_sel ? rule_sel : rule_normal);
        }
        return;
    }
    int hs0[8]{}, hs1[8]{};
    const int count = decl_header_visual_spans(eff_kind, hs0, hs1);
    for (int i = 0; i < count; ++i) {
        float width = 0.0f;
        for (int s = hs0[i]; s < hs1[i] && s < 8; ++s) width += widths[static_cast<size_t>(s)];
        if (data.heading) {
            const alg_rect band{x, bounds.y - th, width, th};
            alg_canvas_fill_rect(canvas, &band, effective_header_fill);
            const alg_rect label{x + kPadding, band.y, width - 2 * kPadding, band.h};
            algui_draw_edit_line(canvas, self, labels[i], label, header_text);
            const alg_rect top{x, band.y, width, 1};
            alg_canvas_fill_rect(canvas, &top, head_sel ? rule_sel : rule_normal);
        }
        if (data.heading && head_sel != row_sel) {
            const alg_rect v_head{x, bounds.y - th, 1, th};
            const alg_rect v_body{x, bounds.y, 1, th};
            alg_canvas_fill_rect(canvas, &v_head, head_sel ? rule_sel : rule_normal);
            alg_canvas_fill_rect(canvas, &v_body, row_sel ? rule_sel : rule_normal);
        } else {
            const float h = data.heading ? th * 2 : th;
            const alg_rect vertical{x, bounds.y + bounds.h - h, 1, h};
            alg_canvas_fill_rect(canvas, &vertical, rule);
        }
        x += width;
    }
    if (data.heading && head_sel != row_sel) {
        const alg_rect r_head{x, bounds.y - th, 1, th};
        const alg_rect r_body{x, bounds.y, 1, th};
        alg_canvas_fill_rect(canvas, &r_head, head_sel ? rule_sel : rule_normal);
        alg_canvas_fill_rect(canvas, &r_body, row_sel ? rule_sel : rule_normal);
    } else {
        const float height = data.heading ? th * 2 : th;
        const alg_rect right{x, bounds.y + bounds.h - height, 1, height};
        alg_canvas_fill_rect(canvas, &right, rule);
    }
    if (is_attr_cont) {
        int an_s0 = 0, an_s1 = 0, av_s0 = 0, av_s1 = 0;
        decl_cell_visual_span(eff_kind, decl_attr_name_cell(eff_kind), an_s0, an_s1);
        decl_cell_visual_span(eff_kind, decl_attr_value_cell(eff_kind), av_s0, av_s1);
        float ax0 = bounds.x;
        for (int s = 0; s < an_s0 && s < 8; ++s) ax0 += widths[static_cast<size_t>(s)];
        float ax1 = bounds.x;
        for (int s = 0; s < av_s1 && s < 8; ++s) ax1 += widths[static_cast<size_t>(s)];
        if (ax1 > ax0) {
            const alg_rect attr_top{ax0, bounds.y, ax1 - ax0, 1};
            alg_canvas_fill_rect(canvas, &attr_top, rule);
        }
    } else {
        const alg_rect top{bounds.x, bounds.y, x - bounds.x, 1};
        alg_canvas_fill_rect(canvas, &top, rule);
    }
    if (!has_next_visible_same_table) {
        const alg_rect bottom{bounds.x, bounds.y + bounds.h - 1, x - bounds.x + 1, 1};
        alg_canvas_fill_rect(canvas, &bottom, row_sel ? rule_sel : rule_normal);
    }
}

} // namespace

void flow_segment(alg_canvas* canvas, const alg_rect& clip, float x0, float y0, float x1,
                  float y1, alg_color color, bool dashed, bool arrow, bool pixel_mask) {
    const bool vertical = x0 == x1;
    const float start = vertical ? y0 : x0;
    const float end = vertical ? y1 : x1;
    const float direction = end >= start ? 1.0f : -1.0f;
    const float line_end = arrow ? start + direction * std::max(0.0f, std::fabs(end - start) - 4) : end;
    // LineTo includes its starting pixel and excludes its destination in either direction.
    const float reversed = direction < 0 && pixel_mask ? 1.0f : 0.0f;
    float lo = std::min(start, line_end) + reversed;
    const float limit = std::min(std::max(start, line_end), vertical ? clip.y + clip.h : clip.x + clip.w);
    const float clip_start = vertical ? clip.y : clip.x;
    const auto fill = [&](float pos, float length) {
        const alg_rect rect = vertical ? alg_rect{x0, pos, 1, length} : alg_rect{pos, y0, length, 1};
        if (length > 0) alg_canvas_fill_rect(canvas, &rect, color);
    };
    if (dashed) {
        constexpr float period = 6, dash = 3;
        const float phase = direction > 0 ? start : start - dash + 1;
        lo = phase + std::floor((std::max(lo, clip_start) - phase) / period) * period;
        const float first = std::max(std::min(start, line_end) + reversed, clip_start);
        for (; lo < limit; lo += period) {
            const float from = std::max(lo, first);
            fill(from, std::min(lo + dash, limit) - from);
        }
    } else {
        lo = std::max(lo, clip_start);
        fill(lo, limit - lo);
    }
    if (!arrow) return;
    const float dir = direction;
    if (pixel_mask) {
        for (int i = 0; i < 4; ++i) {
            const float radius = static_cast<float>(3 - i);
            const float axis = dir > 0 ? end - 4 + i : end + 3 - i;
            const alg_rect stripe = vertical ? alg_rect{x1 - radius, axis, radius * 2 + 1, 1} :
                                               alg_rect{axis, y1 - radius, 1, radius * 2 + 1};
            alg_canvas_fill_rect(canvas, &stripe, color);
        }
        return;
    }
    const alg_point head[] = {{x1, y1},
        {vertical ? x1 - 3 : x1 - 4 * dir, vertical ? y1 - 4 * dir : y1 - 3},
        {vertical ? x1 + 3 : x1 - 4 * dir, vertical ? y1 - 4 * dir : y1 + 3}};
    alg_canvas_fill_polygon(canvas, head, 3, color);
}

namespace {

void paint_flows(alg_widget self, CodeEditor& editor, alg_canvas* canvas,
                 const alg_rect& body, const ResolvedEditorTheme& theme) {
    if (!theme.show_block_lines) return;
    const bool allow_dotted = theme.dotted_branch_lines;
    const auto anchor = [&](int row) { return statement_anchor(self, editor, body, row); };
    const auto slot = [&](int row) { return editor.slots[static_cast<size_t>(row)]; };
    const auto has_unfolded_loop_end = [&](int row) {
        for (const auto& f : editor.flows)
            if (!f.folded && f.kind == FlowKind::Loop && f.last == row) return true;
        return false;
    };
    const float vp_top = body.y - 48.0f;
    const float vp_bot = body.y + body.h + 48.0f;
    for (const auto& flow : editor.flows) {
        const int head_slot = slot(flow.first);
        if (head_slot < 0) continue;
        const float head_y = body.y + editor.slot_tops[static_cast<size_t>(head_slot)] - editor.viewport.y;
        if (head_y > vp_bot) continue;
        int max_row = std::max(flow.last, flow.continuation);
        if (flow.otherwise > max_row) max_row = flow.otherwise;
        for (int br : flow.branches) {
            if (br > max_row) max_row = br;
        }
        const auto end_it = std::upper_bound(editor.visible.begin(), editor.visible.end(), max_row);
        if (end_it != editor.visible.begin()) {
            const size_t end_slot = static_cast<size_t>(std::prev(end_it) - editor.visible.begin());
            const float tail_y = body.y + editor.slot_tops[end_slot] - editor.viewport.y + editor.metrics.table_row_h;
            if (tail_y < vp_top) continue;
        }
        alg_color color = editor.palette.flow_colors[static_cast<size_t>(flow.depth) % editor.palette.flow_colors.size()];
        if (flow.accent == 1) {
            color = theme.dark ? alg_color{220, 152, 64, 255} : alg_color{196, 110, 0, 255};
        } else if (flow.accent == 2) {
            color = theme.dark ? alg_color{197, 134, 192, 255} : alg_color{175, 0, 219, 255};
        } else if (flow.accent == 3) {
            color = theme.dark ? alg_color{78, 201, 176, 255} : alg_color{0, 121, 107, 255};
        }
        const auto head = anchor(flow.first);
        const float top = head.middle + flow.start_y_offset;
        const float rail = head.layout_x - kIndent + 3;
        const float inner = head.layout_x - std::floor((kIndent + 4) * 0.5f);
        const auto line = [&](float x0, float y0, float x1, float y1, bool dashed, bool arrow = false) {
            flow_segment(canvas, body, x0, y0, x1, y1, color, dashed && allow_dotted, arrow, editor.source_mode);
        };
        const bool loop = flow.kind == FlowKind::Loop;
        const auto arrives_at_top = [&](const StatementAnchor& target) {
            return flow.arrival == ALGUI_CODE_ARRIVAL_TOP ||
                   (flow.arrival == ALGUI_CODE_ARRIVAL_AUTO && (editor.source_mode ?
                    target.layout_x == head.layout_x - kIndent : target.layout_x <= head.layout_x));
        };
        const auto connect_to_continuation = [&](float x, float from_y, bool dashed) {
            if (flow.continuation < 0) {
                line(x, from_y, x, body.y + editor.content_bottom - editor.viewport.y, dashed);
            } else {
                const auto resume = std::lower_bound(editor.visible.begin(), editor.visible.end(), flow.continuation);
                if (resume != editor.visible.end()) {
                    const auto next = anchor(*resume);
                    if (arrives_at_top(next)) {
                        line(x, from_y, x, next.top + flow.end_y_offset, dashed, true);
                    } else {
                        const float y = next.middle - 3 + flow.end_y_offset;
                        line(x, from_y, x, y, dashed);
                        line(x, y, next.ink_x - 3, y, dashed, true);
                    }
                }
            }
        };
        if (!flow.folded && flow.kind == FlowKind::Switch) {
            int test = flow.first;
            bool has_first_exit = false;
            float first_exit_y = 0;
            const auto emit_arm_tail = [&](int next_row) {
                const auto last = std::lower_bound(editor.visible.begin(), editor.visible.end(), next_row);
                if (last != editor.visible.begin()) {
                    const int tail_row = *std::prev(last);
                    if (tail_row > test) {
                        const auto tail = anchor(tail_row);
                        const float tail_y = tail.middle + (has_unfolded_loop_end(tail_row) ? 5.0f : 0.0f);
                        line(tail.ink_x - 3, tail_y, inner, tail_y, true);
                        if (!has_first_exit) {
                            has_first_exit = true;
                            first_exit_y = tail_y;
                        }
                    }
                }
            };
            for (int next_row : flow.branches) {
                const bool is_fallback = (flow.otherwise >= 0 && next_row == flow.otherwise);
                if (slot(next_row) < 0) {
                    if (is_fallback && flow.else_folded) emit_arm_tail(next_row);
                    continue;
                }
                const auto from = anchor(test);
                const auto next = anchor(next_row);
                const float from_y = from.middle + (test == flow.first ? flow.start_y_offset : 5.0f);
                const float next_y = next.middle + (is_fallback ? flow.otherwise_y_offset : -5.0f);
                line(head.layout_x - 3, from_y, rail, from_y, flow.dashed);
                line(rail, from_y, rail, next_y, flow.dashed);
                line(rail, next_y, next.ink_x - 3, next_y, flow.dashed, true);
                emit_arm_tail(next_row);
                test = next_row;
            }
            if (has_first_exit) {
                connect_to_continuation(inner, first_exit_y, true);
            }
            if (flow.otherwise < 0) {
                const auto from = anchor(test);
                const float from_y = from.middle + (test == flow.first ? flow.start_y_offset : 5.0f);
                line(from.ink_x - 3, from_y, rail, from_y, flow.dashed);
                connect_to_continuation(rail, from_y, flow.dashed);
            }
        } else if (!flow.folded && flow.kind == FlowKind::IfElse) {
            const int next_slot = slot(flow.otherwise);
            if (next_slot >= 0) {
                const auto next = anchor(flow.otherwise);
                line(head.ink_x - 3, top, rail, top, flow.dashed);
                const float y = next.middle + flow.otherwise_y_offset;
                line(rail, top, rail, y, flow.dashed);
                line(rail, y, next.ink_x - 3, y, flow.dashed, true);
            }
            const auto true_end = std::upper_bound(editor.visible.begin(), editor.visible.end(), flow.true_last);
            const int tail_slot = static_cast<int>(true_end - editor.visible.begin()) - 1;
            if (tail_slot >= 0) {
                const int tail_row = editor.visible[static_cast<size_t>(tail_slot)];
                if (tail_row > flow.first) {
                    const auto tail_anchor = anchor(tail_row);
                    const float tail = tail_anchor.middle + (has_unfolded_loop_end(tail_row) ? 5.0f : 0.0f);
                    line(tail_anchor.ink_x - 3, tail, inner, tail, true);
                    connect_to_continuation(inner, tail, true);
                }
            }
        } else if (!flow.folded) {
            const int endpoint = !loop && flow.continuation >= 0 ? flow.continuation : flow.last;
            const auto end = std::upper_bound(editor.visible.begin(), editor.visible.end(), endpoint);
            const int tail_slot = static_cast<int>(end - editor.visible.begin()) - 1;
            if (tail_slot > head_slot) {
                const auto tail = anchor(editor.visible[static_cast<size_t>(tail_slot)]);
                if (loop)
                    line(rail, top, head.ink_x - 3, top, flow.dashed, true);
                else
                    line(head.layout_x - 3, top, rail, top, flow.dashed);
                if (!loop && arrives_at_top(tail)) {
                    line(rail, top, rail, tail.top + flow.end_y_offset, flow.dashed, true);
                } else {
                    const float y = tail.middle + flow.end_y_offset - (editor.source_mode && !loop ? 3 : 0);
                    const float x = (loop ? tail.ink_x : tail.layout_x) - 3;
                    line(rail, top, rail, y, flow.dashed);
                    line(rail, y, x, y, flow.dashed, !loop);
                }
            }
        }
    }
}

void paint_original_row_icon(alg_canvas* canvas, float x, float y, int icon_kind, bool dark) {
    const alg_color ink = dark ? alg_color{126, 186, 245, 235} : alg_color{0, 64, 152, 235};
    if (icon_kind == 0) {
        const alg_color outline = dark ? alg_color{235, 200, 185, 235} : alg_color{36, 36, 40, 235};
        const alg_color body = dark ? alg_color{232, 92, 82, 245} : alg_color{214, 42, 36, 245};
        const alg_color tip = dark ? alg_color{245, 220, 165, 245} : alg_color{150, 96, 42, 245};
        const alg_point barrel[] = {
            {x + 3.0f, y + 1.0f}, {x + 5.5f, y + 1.0f},
            {x + 12.5f, y + 8.0f}, {x + 10.0f, y + 10.5f},
            {x + 3.0f, y + 3.5f}
        };
        alg_canvas_fill_polygon(canvas, barrel, 5, body);
        const alg_point nib[] = {
            {x + 10.0f, y + 10.5f}, {x + 12.5f, y + 8.0f}, {x + 14.0f, y + 12.0f}
        };
        alg_canvas_fill_polygon(canvas, nib, 3, tip);
        const alg_rect cap{x + 2.5f, y + 1.0f, 3.0f, 2.0f};
        const alg_rect lead{x + 13.0f, y + 11.0f, 1.5f, 1.5f};
        alg_canvas_fill_rect(canvas, &cap, outline);
        alg_canvas_fill_rect(canvas, &lead, outline);
        return;
    }
    if (icon_kind == 2) {
        const alg_rect l_stem{x + 4.0f, y + 2.0f, 1.5f, 6.5f};
        const alg_rect r_stem{x + 10.0f, y + 2.0f, 1.5f, 6.5f};
        const alg_rect bridge{x + 4.0f, y + 2.0f, 4.5f, 1.5f};
        alg_canvas_fill_rect(canvas, &l_stem, ink);
        alg_canvas_fill_rect(canvas, &r_stem, ink);
        alg_canvas_fill_rect(canvas, &bridge, ink);
        const alg_point l_head[] = {{x + 1.8f, y + 8.0f}, {x + 7.7f, y + 8.0f}, {x + 4.75f, y + 11.8f}};
        const alg_point r_head[] = {{x + 7.8f, y + 8.0f}, {x + 13.7f, y + 8.0f}, {x + 10.75f, y + 11.8f}};
        alg_canvas_fill_polygon(canvas, l_head, 3, ink);
        alg_canvas_fill_polygon(canvas, r_head, 3, ink);
        return;
    }
    if (icon_kind == 3) {
        const alg_rect l_stem{x + 4.0f, y + 4.0f, 1.5f, 6.0f};
        const alg_rect l_foot{x + 4.0f, y + 8.5f, 4.0f, 1.5f};
        const alg_point up_head[] = {{x + 1.8f, y + 4.5f}, {x + 7.7f, y + 4.5f}, {x + 4.75f, y + 1.0f}};
        alg_canvas_fill_rect(canvas, &l_stem, ink);
        alg_canvas_fill_rect(canvas, &l_foot, ink);
        alg_canvas_fill_polygon(canvas, up_head, 3, ink);
        const alg_rect r_stem{x + 10.5f, y + 4.0f, 1.5f, 5.5f};
        const alg_point dn_head[] = {{x + 8.3f, y + 9.0f}, {x + 14.2f, y + 9.0f}, {x + 11.25f, y + 12.5f}};
        alg_canvas_fill_rect(canvas, &r_stem, ink);
        alg_canvas_fill_polygon(canvas, dn_head, 3, ink);
        return;
    }
    const alg_rect stem{x + 7.0f, y + 2.0f, 1.5f, 6.5f};
    alg_canvas_fill_rect(canvas, &stem, ink);
    const alg_point head[] = {{x + 4.2f, y + 8.0f}, {x + 11.3f, y + 8.0f}, {x + 7.75f, y + 12.0f}};
    alg_canvas_fill_polygon(canvas, head, 3, ink);
}

int gutter_semantic_icon_kind(const CodeEditor& editor, int row) {
    if (!editor.source_mode || row < 0 || row >= static_cast<int>(editor.declarations.size())) return 1;
    if (editor.declarations[static_cast<size_t>(row)].kind != Declaration::None) return 0;
    for (const auto& f : editor.flows) {
        if (f.first == row && f.kind != FlowKind::Loop) return 2;
        if (f.kind == FlowKind::Switch) {
            for (int br : f.branches) {
                if (br == row && br != f.otherwise) return 2;
            }
        }
        if (f.last == row && f.kind == FlowKind::Loop) return 3;
    }
    return 1;
}

void paint_gutter_marks(CodeEditor& editor, alg_canvas* canvas,
                        const alg_rect& body, int first, const ResolvedEditorTheme& theme) {
    for (int slot = first; slot < static_cast<int>(editor.visible.size()); ++slot) {
        const int row = editor.visible[static_cast<size_t>(slot)];
        const auto bounds = row_rect(editor, body, slot);
        if (bounds.y >= body.y + editor.viewport.view_h) break;
        const uint32_t flags = static_cast<size_t>(row) < editor.row_flags.size()
            ? editor.row_flags[static_cast<size_t>(row)] : 0u;
        const float cy = bounds.y + bounds.h * 0.5f;
        if (flags & ALGUI_CODE_ROW_BOOKMARK) {
            const alg_rect bm{body.x + 3.0f, cy - 5.0f, 14.0f, 10.0f};
            alg_canvas_fill_round_rect(canvas, &bm, 2.0f,
                theme.dark ? alg_color{46, 134, 222, 255} : alg_color{36, 114, 200, 255});
        }
        if (flags & ALGUI_CODE_ROW_BREAKPOINT) {
            const alg_rect outer{body.x + 4.0f, cy - 5.5f, 11.0f, 11.0f};
            alg_canvas_fill_ellipse(canvas, &outer,
                theme.dark ? alg_color{229, 20, 0, 255} : alg_color{210, 32, 32, 255});
            const alg_rect hi_dot{body.x + 6.5f, cy - 3.5f, 3.0f, 3.0f};
            alg_canvas_fill_ellipse(canvas, &hi_dot, {255, 190, 180, 180});
        }
        if (flags & ALGUI_CODE_ROW_EXEC) {
            const alg_point arrow[] = {
                {body.x + 3.0f, cy - 3.0f}, {body.x + 10.0f, cy - 3.0f},
                {body.x + 10.0f, cy - 5.5f}, {body.x + 16.5f, cy},
                {body.x + 10.0f, cy + 5.5f}, {body.x + 10.0f, cy + 3.0f},
                {body.x + 3.0f, cy + 3.0f}
            };
            alg_canvas_fill_polygon(canvas, arrow, 7, {255, 212, 59, 255});
        }
        if (flags & ALGUI_CODE_ROW_ERROR) {
            const alg_rect err{body.x + 4.5f, cy - 5.0f, 10.0f, 10.0f};
            alg_canvas_fill_ellipse(canvas, &err, {220, 53, 69, 255});
            const alg_rect bang_top{body.x + 9.0f, cy - 3.2f, 1.4f, 4.2f};
            const alg_rect bang_dot{body.x + 9.0f, cy + 2.0f, 1.4f, 1.4f};
            alg_canvas_fill_rect(canvas, &bang_top, {255, 255, 255, 255});
            alg_canvas_fill_rect(canvas, &bang_dot, {255, 255, 255, 255});
        } else if (flags & ALGUI_CODE_ROW_WARNING) {
            const alg_point tri[3] = {
                {body.x + 9.5f, cy - 5.2f},
                {body.x + 15.0f, cy + 4.8f},
                {body.x + 4.0f, cy + 4.8f},
            };
            alg_canvas_fill_polygon(canvas, tri, 3, {236, 166, 20, 255});
            const alg_rect bang_top{body.x + 8.9f, cy - 1.8f, 1.3f, 3.6f};
            const alg_rect bang_dot{body.x + 8.9f, cy + 2.5f, 1.3f, 1.3f};
            alg_canvas_fill_rect(canvas, &bang_top, {36, 24, 0, 255});
            alg_canvas_fill_rect(canvas, &bang_dot, {36, 24, 0, 255});
        }
        if (theme.show_gutter_marks && flags == 0 && (row == editor.active_row || row == editor.row)) {
            float mark_cy = cy;
            const bool param_on_row =
                (row == editor.active_param_row && !editor.active_param_path.empty());
            if (param_on_row) {
                if (const auto pt = editor.param_tables.find(row); pt != editor.param_tables.end()) {
                    const ExpandedParamTable* node = nullptr;
                    int leaf_idx = -1;
                    if (find_param_table_and_index(pt->second, editor.active_param_path, node, leaf_idx)) {
                        const alg_rect tr = param_table_rect_of(editor, body, *node);
                        const float ry = tr.y + param_row_offset_of(*node, leaf_idx);
                        mark_cy = ry + node->row_h * 0.5f;
                    }
                }
            }
            const int icon_kind = (editor.editing_param || param_on_row) ? 0 : gutter_semantic_icon_kind(editor, row);
            paint_original_row_icon(canvas, body.x + 2.0f, std::floor(mark_cy - 6.5f), icon_kind, theme.dark);
        }
    }
}

void paint_fold_gutter(CodeEditor& editor, alg_canvas* canvas,
                       const alg_rect& body, int first, const ResolvedEditorTheme& theme) {
    const float fx = param_gutter_strip_x(editor, body);
    const float fw = param_gutter_strip_w(editor);
    if (editor.fold_gutter > 0.0f) {
        const alg_rect strip{fx, body.y, editor.fold_gutter, editor.viewport.view_h};
        alg_canvas_fill_rect(canvas, &strip, theme.bg);
    }
    const alg_color chev_open = theme.dark ? alg_color{158, 162, 172, 255} : alg_color{108, 114, 128, 255};
    const alg_color chev_closed = theme.dark ? alg_color{176, 200, 236, 255} : alg_color{54, 88, 152, 255};
    const alg_color chev_hover = theme.dark ? alg_color{236, 240, 248, 255} : alg_color{24, 30, 44, 255};
    const alg_color hover_bg = theme.dark ? alg_color{60, 64, 72, 190} : alg_color{224, 230, 240, 190};
    const alg_color guide = theme.dark ? alg_color{58, 60, 66, 220} : alg_color{216, 220, 228, 220};
    const float cx = fx + std::floor(fw * 0.5f) + 0.5f;
    const float guide_x = fx + std::floor(fw * 0.5f);
    for (int slot = first; slot < static_cast<int>(editor.visible.size()); ++slot) {
        const int row = editor.visible[static_cast<size_t>(slot)];
        const auto bounds = row_rect(editor, body, slot);
        if (bounds.y >= body.y + editor.viewport.view_h) break;
        bool folded = false;
        if (editor.fold_gutter > 0.0f && is_foldable_row(editor, row, &folded)) {
            const float cy = std::floor(bounds.y + bounds.h * 0.5f) + 0.5f;
            const bool hovered = (row == editor.hover_fold_row);
            if (hovered) {
                const alg_rect pill{fx + 1.0f, cy - 6.5f, editor.fold_gutter - 2.0f, 13.0f};
                alg_canvas_fill_round_rect(canvas, &pill, 3.0f, hover_bg);
            }
            const alg_color ink = hovered ? chev_hover : (folded ? chev_closed : chev_open);
            if (folded) {
                const alg_point chev_right[] = {
                    {cx - 2.0f, cy - 3.8f}, {cx + 1.8f, cy}, {cx - 2.0f, cy + 3.8f},
                    {cx - 1.1f, cy + 4.7f}, {cx + 3.6f, cy}, {cx - 1.1f, cy - 4.7f},
                };
                alg_canvas_fill_polygon(canvas, chev_right, 6, ink);
            } else {
                const alg_point chev_down[] = {
                    {cx - 3.8f, cy - 2.2f}, {cx, cy + 1.6f}, {cx + 3.8f, cy - 2.2f},
                    {cx + 4.7f, cy - 1.3f}, {cx, cy + 3.4f}, {cx - 4.7f, cy - 1.3f},
                };
                alg_canvas_fill_polygon(canvas, chev_down, 6, ink);
            }
            continue;
        }
        if (editor.fold_gutter > 0.0f && row_inside_foldable(editor, row)) {
            const bool stmt = editor.source_mode &&
                              editor.declarations[static_cast<size_t>(row)].kind == Declaration::None;
            const float top_ext = stmt ? editor.statement_lead : 0.0f;
            float extra_h = 0.0f;
            if (const auto pt = editor.param_tables.find(row); pt != editor.param_tables.end()) {
                extra_h = pt->second.total_h + (pt->second.simple_mode ? 2.0f : 10.0f);
            }
            const alg_rect tick{guide_x, bounds.y - top_ext, 1.0f, bounds.h + top_ext + extra_h};
            alg_canvas_fill_rect(canvas, &tick, guide);
        }
        alg_rect tr{};
        if (param_toggle_rect_of(editor, body, row, tr)) {
            const bool expanded = is_param_root_expanded(editor, row);
            const bool hovered = (row == editor.hover_param_toggle_row && editor.hover_param_toggle_path.empty());
            if (theme.param_expand_simple) alg_canvas_fill_rect(canvas, &tr, theme.bg);
            paint_param_toggle_box(canvas, tr, expanded, hovered, theme.dark, theme.param_expand_simple);
        }
        if (const auto pt = editor.param_tables.find(row); pt != editor.param_tables.end() && pt->second.simple_mode) {
            paint_param_simple_gutter_toggles(editor, canvas, body, row, pt->second, theme);
        }
    }
}

void paint_folded_badge(alg_widget self, CodeEditor& editor, alg_canvas* canvas,
                        const alg_rect& body, int row, const alg_rect& bounds, bool dark) {
    alg_rect pill{};
    std::string label;
    if (!fold_badge_rect(self, editor, body, row, bounds, pill, &label)) return;
    alg_canvas_fill_round_rect(canvas, &pill, 3.0f,
        dark ? alg_color{50, 56, 68, 255} : alg_color{226, 234, 245, 255});
    alg_canvas_stroke_round_rect(canvas, &pill, 3.0f,
        dark ? alg_color{86, 102, 126, 255} : alg_color{160, 178, 204, 255}, 1.0f);
    alg_canvas_draw_text_sized(canvas, self, label.c_str(), &pill,
        dark ? alg_color{180, 206, 235, 255} : alg_color{48, 76, 118, 255},
        ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 11.0f);
}

void paint_squiggle(alg_canvas* canvas, float x1, float x2, float y, alg_color color) {
    if (x2 <= x1 + 2.0f) return;
    bool peak = true;
    for (float x = std::floor(x1); x < x2; x += 2.0f) {
        const float w = std::min(2.0f, x2 - x);
        const alg_rect seg{x, peak ? (y - 1.0f) : y, w, 1.2f};
        alg_canvas_fill_rect(canvas, &seg, color);
        peak = !peak;
    }
}

void paint_code_backdrop(alg_canvas* canvas, alg_widget self, const alg_rect& view) {
    const auto image = alg_widget_style_image(self, ALG_STYLE_BACKGROUND_IMAGE, 0, ALG_STATE_NORMAL);
    if (!image || view.w <= 0 || view.h <= 0) return;
    const auto size = alg_image_size(image);
    if (size.w <= 0 || size.h <= 0) return;
    const float opacity = alg_widget_style_number(self, ALGUI_CODE_IMAGE_OPACITY, 18, ALG_STATE_NORMAL);
    if (opacity <= 0) return;
    const auto mode = alg_widget_style_number(self, ALGUI_CODE_IMAGE_MODE, 0, ALG_STATE_NORMAL);
    alg_rect dst = view;
    if (mode != 2) {
        const float sx = view.w / size.w, sy = view.h / size.h;
        const float scale = mode == 3 ? 1.0f : mode == 1 ? std::min(sx, sy) : std::max(sx, sy);
        dst.w = scale * size.w;
        dst.h = scale * size.h;
        dst.x += (view.w - dst.w) * 0.5f;
        dst.y += (view.h - dst.h) * 0.5f;
    }
    alg_canvas_draw_image(canvas, image, &dst, static_cast<uint8_t>(std::min(opacity, 100.0f) * 2.55f + 0.5f));
}

} // namespace

void paint_code_editor(alg_widget self, CodeEditor& editor, alg_canvas* canvas,
                       const alg_rect& body, bool vertical, bool horizontal,
                       const alg_rect& vbar, const alg_rect& hbar) {
    if (!canvas) return;
    const ResolvedEditorTheme theme = resolve_editor_theme(self, editor);
    if (!editor.param_tables.empty() &&
        (editor.last_param_expand_simple != theme.param_expand_simple ||
         editor.last_show_argument_names != theme.show_argument_names)) {
        editor.layout_dirty = true;
        rebuild(self, editor);
    }
    sync_input(self, editor, body);
    auto& vp = editor.viewport;

    alg_canvas_push_clip_rect(canvas, &body);
    alg_canvas_fill_rect(canvas, &body, theme.bg);
    const alg_rect content{body.x, body.y, vp.view_w, vp.view_h};
    alg_canvas_push_clip_rect(canvas, &content);
    paint_code_backdrop(canvas, self, content);

    const float fixed = editor.source_mode ? 22 + editor.number_gutter + editor.fold_gutter : 0.0f;
    if (editor.source_mode) {
        const alg_rect marks{body.x, body.y, 20, body.h};
        alg_canvas_fill_rect(canvas, &marks, theme.gutter_color);
        const alg_rect numbers{body.x + 22, body.y, editor.number_gutter, body.h};
        if (numbers.w > 0) alg_canvas_fill_rect(canvas, &numbers, theme.gutter_color);
        const alg_rect code{body.x + fixed, body.y, std::max(0.0f, content.w - fixed), content.h};
        alg_canvas_push_clip_rect(canvas, &code);
    }

    const int first = std::max(0, slot_at_doc_y(editor, vp.y));
    for (int slot = first; slot < static_cast<int>(editor.visible.size()); ++slot) {
        const auto bounds = row_rect(editor, body, slot);
        const int row = editor.visible[static_cast<size_t>(slot)];
        const auto data = editor.source_mode ? editor.declarations[static_cast<size_t>(row)] : DeclarationRow{};
        if (bounds.y - (data.heading ? editor.metrics.table_row_h : 0) >= body.y + body.h) break;
        const uint32_t rflags = static_cast<size_t>(row) < editor.row_flags.size()
            ? editor.row_flags[static_cast<size_t>(row)] : 0u;
        const bool is_sel = is_row_selected(editor, row);
        const bool param_on_row =
            (row == editor.active_param_row && !editor.active_param_path.empty() &&
             editor.param_tables.count(row) != 0);
        const bool is_act = theme.show_gutter_marks && !editor.editing_param && !param_on_row &&
                            (row == editor.active_row || row == editor.row);
        const bool stmt_band = (data.kind == Declaration::None);
        const bool diag_focus_row = (row == editor.diag_focus_row) &&
                                    (rflags & (ALGUI_CODE_ROW_ERROR | ALGUI_CODE_ROW_WARNING)) != 0u;
        if ((is_act && !is_sel) || (rflags & ALGUI_CODE_ROW_EXEC) || diag_focus_row) {
            const float decl_w = stmt_band ? 0.0f : declaration_table_width(editor, row);
            const alg_rect band = stmt_band
                ? alg_rect{body.x + fixed, bounds.y - 1.0f,
                           std::max(0.0f, content.w - fixed), bounds.h + 2.0f}
                : alg_rect{bounds.x + 1.0f, bounds.y + 1.0f,
                           std::max(0.0f, decl_w - 1.0f), std::max(0.0f, bounds.h - 1.0f)};
            alg_color hl = theme.active_row_color;
            bool draw_active_frame = false;
            if (rflags & ALGUI_CODE_ROW_EXEC)
                hl = theme.dark ? alg_color{112, 96, 28, 125} : alg_color{255, 246, 172, 195};
            else if (diag_focus_row && (rflags & ALGUI_CODE_ROW_ERROR))
                hl = theme.dark ? alg_color{120, 36, 40, 115} : alg_color{255, 224, 224, 185};
            else if (diag_focus_row && (rflags & ALGUI_CODE_ROW_WARNING))
                hl = theme.dark ? alg_color{108, 82, 20, 95} : alg_color{255, 246, 208, 175};
            else
                draw_active_frame = stmt_band;
            if (band.w > 0.0f && band.h > 0.0f) {
                alg_canvas_fill_rect(canvas, &band, hl);
                if (draw_active_frame && theme.active_row_border.a > 0) {
                    const alg_rect top_edge{band.x, band.y, band.w, 1.0f};
                    const alg_rect bot_edge{band.x, band.y + band.h - 1.0f, band.w, 1.0f};
                    alg_canvas_fill_rect(canvas, &top_edge, theme.active_row_border);
                    alg_canvas_fill_rect(canvas, &bot_edge, theme.active_row_border);
                }
            }
        }
        if (is_sel) {
            if (!stmt_band) {
                const float decl_w = declaration_table_width(editor, row);
                const alg_rect tband{
                    bounds.x + 1.0f,
                    bounds.y + 1.0f,
                    std::max(0.0f, decl_w - 1.0f),
                    std::max(0.0f, bounds.h - 1.0f)
                };
                if (tband.w > 0.0f && tband.h > 0.0f) {
                    alg_canvas_fill_rect(canvas, &tband, theme.selection_color);
                }
            } else if (editor.source_mode && !editor.rows[static_cast<size_t>(row)].empty()) {
                const auto cr = cell_rect(editor, body, row, 0);
                const float tx = cr.x + cell_padding(editor, row);
                const std::string& stxt = editor.rows[static_cast<size_t>(row)][0].text;
                const float tw = stxt.empty()
                    ? std::max(6.0f, editor.metrics.number_char_width)
                    : (table_text_width(self, stxt) + 4.0f);
                const alg_rect sband{
                    stxt.empty() ? tx : (tx - 1.0f),
                    bounds.y - 1.0f,
                    tw,
                    bounds.h + 2.0f
                };
                alg_canvas_fill_rect(canvas, &sband, theme.selection_color);
            } else {
                const alg_rect sband{
                    body.x + fixed, bounds.y, std::max(0.0f, content.w - fixed), bounds.h
                };
                alg_canvas_fill_rect(canvas, &sband, theme.selection_color);
            }
        }
        const auto& cells = editor.rows[static_cast<size_t>(row)];
        for (int col = 0; col < static_cast<int>(cells.size()); ++col) {
            if (is_group_row(editor, row)) {
                const auto& cell = cells[static_cast<size_t>(col)];
                if (cell.span_cols < 0) continue;
                const int anchor = row + std::min(0, cell.span_rows);
                if (slot > first && editor.visible[static_cast<size_t>(slot - 1)] >= anchor) continue;
                const auto rect = cell_rect(editor, body, anchor, col);
                alg_canvas_push_clip_rect(canvas, &rect);
                paint_cell(self, editor, canvas, theme, anchor, col, rect);
                alg_canvas_pop_clip(canvas);
                continue;
            }
            const auto rect = cell_rect(editor, body, row, col);
            paint_cell(self, editor, canvas, theme, row, col, rect);
        }
        if (rflags & (ALGUI_CODE_ROW_ERROR | ALGUI_CODE_ROW_WARNING)) {
            const bool is_err = (rflags & ALGUI_CODE_ROW_ERROR) != 0u;
            const alg_color sq_col = is_err
                ? (theme.dark ? alg_color{244, 86, 92, 245} : alg_color{220, 38, 38, 245})
                : (theme.dark ? alg_color{240, 182, 46, 245} : alg_color{214, 140, 0, 245});
            if (stmt_band && !cells.empty()) {
                const auto cr = cell_rect(editor, body, row, 0);
                const float tx = cr.x + cell_padding(editor, row);
                const float tw = cells[0].text.empty()
                    ? 24.0f
                    : std::max(20.0f, table_text_width(self, cells[0].text));
                const float lead_drop = editor.source_mode
                    ? std::min(2.0f, editor.statement_lead * 0.5f)
                    : 0.0f;
                paint_squiggle(canvas, tx, std::min(body.x + content.w - 4.0f, tx + tw),
                               bounds.y + bounds.h + lead_drop - 0.5f, sq_col);
            } else if (!stmt_band && !cells.empty()) {
                int sq_c0 = 0;
                int sq_c1 = cells.size() > 1 ? 1 : 0;
                if (data.kind == Declaration::Attribute && data.host_kind != Declaration::None) {
                    const int an = decl_attr_name_cell(data.host_kind);
                    const int av = decl_attr_value_cell(data.host_kind);
                    if (an >= 0 && av >= 0) {
                        sq_c0 = an;
                        sq_c1 = av;
                    }
                }
                const auto c0 = cell_rect(editor, body, row, sq_c0);
                const auto c1 = cell_rect(editor, body, row, sq_c1);
                paint_squiggle(canvas, c0.x + 4.0f, c1.x + c1.w - 4.0f,
                               bounds.y + bounds.h - 2.0f, sq_col);
            }
        }
        if (editor.ctrl_link_active && editor.ctrl_link_row == row && editor.ctrl_link_rect.w > 2.0f) {
            const alg_color link_col = theme.dark ? alg_color{96, 172, 248, 255} : alg_color{0, 102, 204, 255};
            const alg_rect ul{
                editor.ctrl_link_rect.x,
                editor.ctrl_link_rect.y + editor.ctrl_link_rect.h - 2.0f,
                editor.ctrl_link_rect.w,
                1.5f
            };
            alg_canvas_fill_rect(canvas, &ul, link_col);
        }
        const alg_rect rule{body.x, bounds.y + bounds.h - 1, body.w, 1};
        if (data.kind != Declaration::None)
            paint_declaration_frame(self, editor, canvas, theme, row, bounds);
        else if (!is_group_row(editor, row) && theme.show_grid)
            alg_canvas_fill_rect(canvas, &rule, {218, 226, 237, 255});
        paint_folded_badge(self, editor, canvas, body, row, bounds, theme.dark);
        if (editor.source_mode && editor.param_tables.count(row)) {
            paint_param_table(self, editor, canvas, body, row, bounds, theme);
        }
        if (!editor.source_mode && theme.show_line_numbers) {
            const std::string number = std::to_string(row + 1);
            const alg_rect label{body.x + 2 - vp.x, bounds.y, 20, bounds.h};
            alg_canvas_draw_text(canvas, self, number.c_str(), &label, {94, 110, 135, 255},
                                 ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE);
        }
    }
    paint_flows(self, editor, canvas, body, theme);
    if (editor.source_mode) alg_canvas_pop_clip(canvas);
    if (editor.source_mode) {
        paint_gutter_marks(editor, canvas, body, first, theme);
        paint_fold_gutter(editor, canvas, body, first, theme);
    }
    if (editor.number_gutter > 0) {
        const float right_edge = body.x + 22.0f + editor.number_gutter - 6.0f;
        const alg_color num_sel_bg = theme.dark ? alg_color{38, 79, 120, 140} : alg_color{185, 218, 252, 200};
        const alg_color num_sel_fg = theme.dark ? alg_color{232, 244, 255, 255} : alg_color{0, 62, 138, 255};
        const alg_color num_act_fg = theme.dark ? alg_color{198, 224, 248, 255} : alg_color{0, 96, 170, 255};
        const alg_color num_nor_fg = theme.line_number_color;
        for (int slot = first; slot < static_cast<int>(editor.visible.size()); ++slot) {
            const int row = editor.visible[static_cast<size_t>(slot)];
            const auto bounds = row_rect(editor, body, slot);
            if (bounds.y >= body.y + vp.view_h) break;
            const bool row_sel = is_row_selected(editor, row);
            const bool row_act = (row == editor.active_row || row == editor.row);
            if (row_sel) {
                const bool statement = editor.declarations[static_cast<size_t>(row)].kind == Declaration::None;
                const float ny0 = statement ? (bounds.y - 1.0f) : bounds.y;
                float ny1 = statement ? (bounds.y + bounds.h + 1.0f) : (bounds.y + bounds.h);
                if (slot + 1 < static_cast<int>(editor.visible.size()) &&
                    !editor.param_tables.count(row)) {
                    const int next_row = editor.visible[static_cast<size_t>(slot + 1)];
                    const auto next_data = editor.source_mode
                        ? editor.declarations[static_cast<size_t>(next_row)] : DeclarationRow{};
                    if (is_row_selected(editor, next_row) && !next_data.heading) {
                        const auto nb = row_rect(editor, body, slot + 1);
                        const float next_y0 = (next_data.kind == Declaration::None) ? (nb.y - 1.0f) : nb.y;
                        if (next_y0 > ny1) ny1 = next_y0;
                    }
                }
                const alg_rect nband{
                    body.x + 22.0f,
                    ny0,
                    editor.number_gutter,
                    std::max(0.0f, ny1 - ny0)
                };
                alg_canvas_fill_rect(canvas, &nband, num_sel_bg);
            }
            const std::string number = std::to_string(editor.declarations[static_cast<size_t>(row)].number);
            const float num_w = static_cast<float>(number.size()) * editor.metrics.number_char_width;
            const bool statement = editor.declarations[static_cast<size_t>(row)].kind == Declaration::None;
            const alg_rect label{std::floor(right_edge - num_w),
                bounds.y - (statement ? 1.0f : 0.0f), num_w + 2.0f, bounds.h};
            algui_draw_edit_line(canvas, self, number, label,
                                 row_sel ? num_sel_fg : (row_act ? num_act_fg : num_nor_fg));
        }
    }
    alg_canvas_pop_clip(canvas);
    if (vertical) vp.paint_bar(canvas, true, {body.x, body.y, vbar.w, vbar.h}, theme.scrollbar_color);
    if (horizontal) vp.paint_bar(canvas, false, {body.x, body.y, hbar.w, hbar.h}, theme.scrollbar_color);
    alg_canvas_pop_clip(canvas);
}

} // namespace algui::code_editor
