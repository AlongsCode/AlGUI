#include "code_editor_param_internal.h"

#include "../base/edit_line.h"

#include <cmath>

namespace algui::code_editor {

namespace {

void paint_l_connector(alg_canvas* canvas, float lx, float ly0, float ly1, float rx, alg_color color) {
    if (lx < rx && ly1 > ly0) {
        const alg_rect vseg{lx, ly0, 1.0f, ly1 - ly0 + 1.0f};
        const alg_rect hseg{lx, ly1, rx - lx, 1.0f};
        alg_canvas_fill_rect(canvas, &vseg, color);
        alg_canvas_fill_rect(canvas, &hseg, color);
    }
}

void paint_param_table_node(alg_widget self, CodeEditor& editor, alg_canvas* canvas,
                            const alg_rect& body, int row, const ExpandedParamTable& tbl,
                            const ResolvedEditorTheme& theme) {
    const alg_rect tr = param_table_rect_of(editor, body, tbl);
    if (tr.y >= body.y + editor.viewport.view_h || tr.y + tr.h <= body.y) return;

    const bool dark = theme.dark;
    const bool odd_depth = (tbl.depth % 2) != 0;
    const alg_color card_bg = dark
        ? (odd_depth ? alg_color{30, 31, 36, 255} : alg_color{34, 34, 38, 255})
        : (odd_depth ? alg_color{245, 247, 252, 255} : alg_color{250, 251, 254, 255});
    const alg_color header_bg = theme.header_override.a ? theme.header_override : dark
        ? (odd_depth ? alg_color{40, 43, 50, 255} : alg_color{44, 44, 50, 255})
        : (odd_depth ? alg_color{228, 234, 246, 255} : alg_color{236, 240, 248, 255});
    const alg_color border_col   = dark ? alg_color{68, 68, 76, 255}  : alg_color{196, 206, 224, 255};
    const alg_color grid_col     = dark ? alg_color{52, 52, 58, 255}  : alg_color{218, 224, 236, 255};
    const alg_color accent_col   = odd_depth
        ? (dark ? alg_color{78, 196, 180, 255} : alg_color{26, 132, 128, 255})
        : (dark ? alg_color{138, 126, 224, 255} : alg_color{86, 73, 176, 255});
    const alg_color header_ink   = theme.param_header_ink;
    const alg_color name_ink     = theme.param_name_ink;
    const alg_color type_ink     = theme.param_type_ink;
    const alg_color remark_ink   = theme.param_remark_ink;
    const alg_color input_bg     = dark ? alg_color{28, 28, 31, 255}  : alg_color{255, 255, 255, 255};
    const alg_color input_border = dark ? alg_color{62, 62, 70, 255}  : alg_color{200, 210, 226, 255};
    const alg_color empty_ink    = dark ? alg_color{114, 116, 126, 255} : alg_color{154, 162, 176, 255};
    const alg_color active_row_bg = theme.active_row_color;
    const alg_color sel_col      = theme.selection_color;
    const alg_color conn_col     = odd_depth
        ? (dark ? alg_color{74, 148, 142, 210} : alg_color{106, 168, 164, 210})
        : (dark ? alg_color{92, 86, 138, 210} : alg_color{148, 142, 198, 210});

    // 卡片底色与表头底色
    alg_canvas_fill_round_rect(canvas, &tr, 4.0f, card_bg);
    const alg_rect hdr_band{tr.x + 1.0f, tr.y + 1.0f, std::max(0.0f, tr.w - 2.0f), tbl.header_h - 1.0f};
    alg_canvas_fill_rect(canvas, &hdr_band, header_bg);

    // 表头文字与表头列分隔线
    const bool is_json_obj = (tbl.kind == ExpandedParamTable::TableKind::JsonObject);
    const bool is_json_arr = (tbl.kind == ExpandedParamTable::TableKind::JsonArray);
    std::string hdr0;
    std::string_view hdr2;
    param_table_headers(tbl, hdr0, hdr2);
    const std::string_view headers[4] = {hdr0, "类型", hdr2, "备注"};
    const char* vhint_text = is_json_obj ? "末行回车追加键值"
                           : is_json_arr ? "末行回车追加元素"
                                         : "末行回车追加参数";
    const bool show_arg_lines = theme.show_argument_lines;
    float cx = tr.x;
    for (int c = 0; c < 4; ++c) {
        const float cw = (c == 3) ? std::max(tbl.col_widths[3], tr.w - (cx - tr.x)) : tbl.col_widths[static_cast<size_t>(c)];
        const alg_rect hlabel{cx + 8.0f, tr.y, std::max(0.0f, cw - 12.0f), tbl.header_h};
        alg_canvas_push_clip_rect(canvas, &hlabel);
        algui_draw_edit_line(canvas, self, headers[c], hlabel, header_ink);
        if (c == 3 && tbl.variadic && cw >= 132.0f) {
            const alg_rect vhint{cx + 44.0f, tr.y, std::max(0.0f, cw - 52.0f), tbl.header_h};
            alg_canvas_draw_text_sized(canvas, self, vhint_text, &vhint, empty_ink,
                                       ALG_ALIGN_RIGHT, ALG_VALIGN_MIDDLE, 10.5f);
        }
        alg_canvas_pop_clip(canvas);
        if (c > 0 && show_arg_lines) {
            const alg_rect vline{std::floor(cx), tr.y + 1.0f, 1.0f, std::max(0.0f, tbl.header_h - 1.0f)};
            alg_canvas_fill_rect(canvas, &vline, grid_col);
        }
        cx += tbl.col_widths[static_cast<size_t>(c)];
    }
    const alg_rect hdr_rule{tr.x + 1.0f, std::floor(tr.y + tbl.header_h), std::max(0.0f, tr.w - 2.0f), 1.0f};
    alg_canvas_fill_rect(canvas, &hdr_rule, border_col);

    // 逐行绘制参数条目（并在展开嵌套调用时于其下方缩进递归绘制子表）
    for (size_t k = 0; k < tbl.values.size(); ++k) {
        const float ry = tr.y + param_row_offset_of(tbl, static_cast<int>(k));
        ParamPath item_path = tbl.path;
        item_path.push_back(static_cast<int>(k));
        const bool is_active_p = (editor.active_param_row == row && editor.active_param_path == item_path);
        const bool has_child = (k < tbl.children.size() && tbl.children[k] != nullptr);
        const bool expandable = (k < tbl.can_expand.size() && tbl.can_expand[k] != 0);

        if (is_active_p) {
            const alg_rect rband{tr.x + 1.0f, ry, std::max(0.0f, tr.w - 2.0f), tbl.row_h};
            alg_canvas_fill_rect(canvas, &rband, active_row_bg);
        }
        if (show_arg_lines) {
            float vx = tr.x;
            for (int c = 1; c < 4; ++c) {
                vx += tbl.col_widths[static_cast<size_t>(c - 1)];
                const alg_rect vline{std::floor(vx), ry, 1.0f, tbl.row_h};
                alg_canvas_fill_rect(canvas, &vline, grid_col);
            }
        }

        const auto& meta = tbl.meta[k];
        float x = tr.x;

        // Col 0: 参数名 / JSON 键名
        {
            const float cw = tbl.col_widths[0];
            if (expandable) {
                const alg_rect tbox = param_child_toggle_rect(editor, body, tbl, static_cast<int>(k));
                const bool hovered = (editor.hover_param_toggle_row == row &&
                                      editor.hover_param_toggle_path == item_path);
                paint_param_toggle_box(canvas, tbox, has_child, hovered, dark);
            } else {
                const float dcx = x + 12.0f;
                const float dcy = std::floor(ry + tbl.row_h * 0.5f) + 0.5f;
                const alg_point diamond[] = {
                    {dcx, dcy - 2.8f}, {dcx + 2.8f, dcy}, {dcx, dcy + 2.8f}, {dcx - 2.8f, dcy}
                };
                alg_canvas_fill_polygon(canvas, diamond, 4, meta.optional ? empty_ink : accent_col);
            }
            if (is_json_obj) {
                const alg_rect kr = param_key_cell_rect(editor, body, tbl, static_cast<int>(k));
                alg_canvas_fill_round_rect(canvas, &kr, 2.5f, input_bg);
                const bool editing_key = (editor.editing_param && editor.editing_param_key && is_active_p && editor.input.widget != 0);
                alg_canvas_stroke_round_rect(canvas, &kr, 2.5f,
                    editing_key ? accent_col : (is_active_p ? border_col : input_border), 1.0f);
                constexpr float kKeyPad = 5.0f;
                if (editing_key) {
                    paint_live_input_overlay(self, editor, canvas, theme, row, Declaration::None, 0, kKeyPad, sel_col);
                } else {
                    const alg_rect r0{kr.x + kKeyPad, kr.y, std::max(0.0f, kr.w - kKeyPad * 2.0f), kr.h};
                    alg_canvas_push_clip_rect(canvas, &r0);
                    algui_draw_edit_line(canvas, self, meta.name, r0, name_ink);
                    alg_canvas_pop_clip(canvas);
                }
            } else {
                const alg_rect r0{x + 22.0f, ry, std::max(0.0f, cw - 26.0f), tbl.row_h};
                alg_canvas_push_clip_rect(canvas, &r0);
                algui_draw_edit_line(canvas, self, meta.name, r0, name_ink);
                alg_canvas_pop_clip(canvas);
            }
            x += cw;
        }
        // Col 1: 类型 / 修饰符
        {
            const float cw = tbl.col_widths[1];
            const std::string tf = format_param_type_flags(meta);
            if (!tf.empty()) {
                const alg_rect r1{x + 8.0f, ry, std::max(0.0f, cw - 12.0f), tbl.row_h};
                alg_canvas_push_clip_rect(canvas, &r1);
                algui_draw_edit_line(canvas, self, tf, r1, type_ink);
                alg_canvas_pop_clip(canvas);
            }
            x += cw;
        }
        // Col 2: 可编辑参数值
        {
            const float cw = tbl.col_widths[2];
            const alg_rect vr = param_value_cell_rect(editor, body, tbl, static_cast<int>(k));
            alg_canvas_fill_round_rect(canvas, &vr, 2.5f, input_bg);
            const bool editing_val = (editor.editing_param && !editor.editing_param_key && is_active_p && editor.input.widget != 0);
            alg_canvas_stroke_round_rect(canvas, &vr, 2.5f,
                editing_val ? accent_col : (is_active_p ? border_col : input_border), 1.0f);
            constexpr float kValPad = 5.0f;
            if (editing_val) {
                paint_live_input_overlay(self, editor, canvas, theme, row, Declaration::None, 0, kValPad, sel_col);
            } else {
                const alg_rect vclip{vr.x + kValPad, vr.y, std::max(0.0f, vr.w - kValPad * 2.0f), vr.h};
                if (!tbl.values[k].empty()) {
                    paint_syntax_line(self, editor, canvas, theme, row, Declaration::None, 0,
                                      tbl.values[k], vclip, {}, 0.0f, 0, 0, sel_col);
                } else {
                    alg_canvas_push_clip_rect(canvas, &vclip);
                    algui_draw_edit_line(canvas, self, meta.optional ? "〈省略〉" : "", vclip, empty_ink);
                    alg_canvas_pop_clip(canvas);
                }
            }
            x += cw;
        }
        // Col 3: 备注说明
        {
            const float cw = std::max(tbl.col_widths[3], tr.w - (x - tr.x));
            if (!meta.remark.empty()) {
                const float avail_w = std::max(0.0f, cw - 12.0f);
                const alg_rect r3{x + 8.0f, ry, avail_w, tbl.row_h};
                std::string disp = meta.remark;
                if (avail_w > 18.0f && table_text_width(self, disp) > avail_w) {
                    const float ell_w = table_text_width(self, "…");
                    const float limit = std::max(0.0f, avail_w - ell_w - 2.0f);
                    const auto bks = edit_offsets(disp);
                    size_t best = 0;
                    size_t lo = 0, hi = bks.size() > 1 ? (bks.size() - 1) : 0;
                    while (lo < hi) {
                        const size_t mid = lo + (hi - lo + 1) / 2;
                        const std::string_view sub(disp.data(), bks[mid]);
                        if (table_text_width(self, sub) <= limit) {
                            best = mid;
                            lo = mid;
                        } else {
                            hi = mid - 1;
                        }
                    }
                    disp.resize(bks[best]);
                    while (!disp.empty() && disp.back() == ' ') disp.pop_back();
                    disp += "…";
                }
                alg_canvas_push_clip_rect(canvas, &r3);
                algui_draw_edit_line(canvas, self, disp, r3, remark_ink);
                alg_canvas_pop_clip(canvas);
            }
        }

        if (has_child) {
            const ExpandedParamTable& child = *tbl.children[k];
            const alg_rect ctr = param_table_rect_of(editor, body, child);
            const alg_rect tbox = param_child_toggle_rect(editor, body, tbl, static_cast<int>(k));
            if (show_arg_lines) {
                paint_l_connector(canvas,
                                  std::floor(tbox.x + tbox.w * 0.5f),
                                  std::floor(tbox.y + tbox.h),
                                  std::floor(ctr.y + child.header_h * 0.5f),
                                  ctr.x, conn_col);
            }
            paint_param_table_node(self, editor, canvas, body, row, child, theme);
            if (show_arg_lines && k + 1 < tbl.values.size()) {
                const alg_rect hrule{tr.x + 1.0f, std::floor(ctr.y + ctr.h + 5.0f),
                                     std::max(0.0f, tr.w - 2.0f), 1.0f};
                alg_canvas_fill_rect(canvas, &hrule, grid_col);
            }
        } else if (show_arg_lines && k + 1 < tbl.values.size()) {
            const alg_rect hrule{tr.x + 1.0f, std::floor(ry + tbl.row_h), std::max(0.0f, tr.w - 2.0f), 1.0f};
            alg_canvas_fill_rect(canvas, &hrule, grid_col);
        }
    }

    // 外描边和左侧标记。
    alg_canvas_stroke_round_rect(canvas, &tr, 4.0f, border_col, 1.0f);
    const alg_rect stripe{tr.x + 1.0f, tr.y + 3.0f, 2.5f, std::max(0.0f, tr.h - 6.0f)};
    alg_canvas_fill_round_rect(canvas, &stripe, 1.0f, accent_col);
}

// 经典简单展开（逐像素对齐原版易语言 5.9 / MFC）：
// 无 4 列表格卡片，按原版 indent*(depth+1) 缩进、带 ※参数名： 前缀及顶部 7×4 实心向上箭头参数流程线。
void paint_param_table_simple_node(alg_widget self, CodeEditor& editor, alg_canvas* canvas,
                                   const alg_rect& body, int row, const ExpandedParamTable& tbl,
                                   float parent_bottom_y, const ResolvedEditorTheme& theme) {
    const alg_rect tr = param_table_rect_of(editor, body, tbl);
    if (tr.y >= body.y + editor.viewport.view_h || tr.y + tr.h <= body.y) return;
    if (tbl.values.empty()) return;

    const bool dark = theme.dark;
    const alg_color active_row_bg = theme.active_row_color;
    const alg_color active_border = theme.active_row_border;
    const alg_color name_ink      = theme.param_name_ink;
    const alg_color empty_ink     = dark ? alg_color{110, 114, 128, 255} : alg_color{150, 158, 174, 255};
    const alg_color sel_col       = theme.selection_color;
    const alg_color flow_col      = editor.palette.flow_colors.empty()
                                        ? alg_color{128, 128, 128, 255}
                                        : editor.palette.flow_colors[0];

    const bool is_json_obj = (tbl.kind == ExpandedParamTable::TableKind::JsonObject);
    const bool show_prefix = tbl.show_arg_names || is_json_obj;

    // 1) 先画活跃参数行底色，避免后续遮挡参数流程线与 7×4 向上箭头
    for (size_t k = 0; k < tbl.values.size(); ++k) {
        ParamPath item_path = tbl.path;
        item_path.push_back(static_cast<int>(k));
        if (editor.active_param_row == row && editor.active_param_path == item_path) {
            const float ry = tr.y + param_row_offset_of(tbl, static_cast<int>(k));
            const alg_rect rband{body.x, ry, editor.viewport.view_w, tbl.row_h};
            alg_canvas_fill_rect(canvas, &rband, active_row_bg);
            if (active_border.a > 0) {
                const alg_rect top_ln{body.x, ry, editor.viewport.view_w, 1.0f};
                const alg_rect bot_ln{body.x, ry + tbl.row_h - 1.0f, editor.viewport.view_w, 1.0f};
                alg_canvas_fill_rect(canvas, &top_ln, active_border);
                alg_canvas_fill_rect(canvas, &bot_ln, active_border);
            }
        }
    }

    // 2) 参数流程连接线（逐像素对齐原版 ECode_BuildArgumentFlow：
    //    rail = r.left - indent/2，首参带 7×4 实心向上箭头指向父行底边，每参支线至 r.left - 3）
    if (theme.show_argument_lines) {
        const float rail = std::floor(tr.x - kIndent * 0.5f);
        const float stub_right = std::floor(tr.x - 3.0f);
        const float first_ry = tr.y + param_row_offset_of(tbl, 0);
        const float first_mid_y = std::floor(first_ry + tbl.row_h * 0.5f);
        const float top_target_y = std::floor(parent_bottom_y);
        const bool dotted = theme.dotted_branch_lines;
        if (first_mid_y > top_target_y) {
            flow_segment(canvas, body, rail, first_mid_y, rail, top_target_y,
                         flow_col, dotted, /*arrow=*/true, editor.source_mode);
        }
        float prev_mid_y = first_mid_y;
        for (size_t k = 0; k < tbl.values.size(); ++k) {
            const float ry = tr.y + param_row_offset_of(tbl, static_cast<int>(k));
            const float mid_y = std::floor(ry + tbl.row_h * 0.5f);
            if (k > 0) {
                flow_segment(canvas, body, rail, prev_mid_y, rail, mid_y,
                             flow_col, dotted, /*arrow=*/false, editor.source_mode);
                prev_mid_y = mid_y;
            }
            if (stub_right > rail) {
                flow_segment(canvas, body, stub_right, mid_y, rail, mid_y,
                             flow_col, dotted, /*arrow=*/false, editor.source_mode);
            }
        }
    }

    // 3) 逐行绘制 ※参数名： 前缀、实参表达式与嵌套子调用
    for (size_t k = 0; k < tbl.values.size(); ++k) {
        const float ry = tr.y + param_row_offset_of(tbl, static_cast<int>(k));
        ParamPath item_path = tbl.path;
        item_path.push_back(static_cast<int>(k));
        const bool is_active_p = (editor.active_param_row == row && editor.active_param_path == item_path);
        const bool has_child = (k < tbl.children.size() && tbl.children[k] != nullptr);

        const auto& meta = tbl.meta[k];
        if (show_prefix && !meta.name.empty()) {
            const alg_rect kr = param_key_cell_rect(editor, body, tbl, static_cast<int>(k));
            const bool editing_key = (is_json_obj && editor.editing_param && editor.editing_param_key &&
                                      is_active_p && editor.input.widget != 0);
            if (editing_key) {
                paint_live_input_overlay(self, editor, canvas, theme, row, Declaration::None, 0, 2.0f, sel_col);
            } else {
                const std::string pfx = format_simple_param_prefix(tbl.kind, meta.name);
                alg_canvas_push_clip_rect(canvas, &kr);
                algui_draw_edit_line(canvas, self, pfx, kr, name_ink);
                alg_canvas_pop_clip(canvas);
            }
        }

        const alg_rect vr = param_value_cell_rect(editor, body, tbl, static_cast<int>(k));
        const bool editing_val = (editor.editing_param && !editor.editing_param_key &&
                                  is_active_p && editor.input.widget != 0);
        constexpr float kValPad = 2.0f;
        if (editing_val) {
            paint_live_input_overlay(self, editor, canvas, theme, row, Declaration::None, 0, kValPad, sel_col);
        } else {
            const alg_rect vclip{vr.x + kValPad, vr.y, std::max(0.0f, vr.w - kValPad * 2.0f), vr.h};
            if (!tbl.values[k].empty()) {
                paint_syntax_line(self, editor, canvas, theme, row, Declaration::None, 0,
                                  tbl.values[k], vclip, {}, 0.0f, 0, 0, sel_col);
            } else if (!show_prefix && meta.optional) {
                alg_canvas_push_clip_rect(canvas, &vclip);
                algui_draw_edit_line(canvas, self, "〈省略〉", vclip, empty_ink);
                alg_canvas_pop_clip(canvas);
            }
        }

        if (has_child) {
            paint_param_table_simple_node(self, editor, canvas, body, row, *tbl.children[k],
                                          ry + tbl.row_h, theme);
        }
    }
}

} // namespace

void paint_param_toggle_box(alg_canvas* canvas, const alg_rect& tr, bool expanded, bool hovered,
                            bool dark, bool classic_simple) {
    if (classic_simple) {
        // 对齐原版易语言 kGlyphPlus9 / kGlyphMinus9：9×9 纯净 + / - 符号（亮色藏青 #000080，无外框）
        if (hovered) {
            const alg_color hbg = dark ? alg_color{60, 66, 80, 185} : alg_color{220, 230, 246, 200};
            alg_canvas_fill_round_rect(canvas, &tr, 2.5f, hbg);
        }
        const alg_color ink = hovered
            ? (dark ? alg_color{204, 228, 255, 255} : alg_color{0, 0, 196, 255})
            : (dark ? alg_color{138, 180, 242, 255} : alg_color{0, 0, 128, 255});
        const float cx = std::floor(tr.x + tr.w * 0.5f);
        const float cy = std::floor(tr.y + tr.h * 0.5f);
        const alg_rect hbar{cx - 4.0f, cy, 9.0f, 1.0f};
        alg_canvas_fill_rect(canvas, &hbar, ink);
        if (!expanded) {
            const alg_rect vbar{cx, cy - 4.0f, 1.0f, 9.0f};
            alg_canvas_fill_rect(canvas, &vbar, ink);
        }
        return;
    }
    const alg_color box_bg = hovered
        ? (dark ? alg_color{58, 58, 66, 255} : alg_color{224, 232, 248, 255})
        : (expanded ? (dark ? alg_color{46, 44, 66, 255} : alg_color{234, 230, 252, 255})
                    : (dark ? alg_color{38, 38, 42, 255} : alg_color{244, 247, 252, 255}));
    const alg_color box_border = hovered
        ? (dark ? alg_color{158, 146, 238, 255} : alg_color{86, 73, 176, 255})
        : (expanded ? (dark ? alg_color{138, 126, 224, 255} : alg_color{112, 72, 232, 255})
                    : (dark ? alg_color{86, 88, 98, 255} : alg_color{164, 178, 202, 255}));
    const alg_color sign_ink = hovered
        ? (dark ? alg_color{246, 246, 255, 255} : alg_color{42, 36, 120, 255})
        : (expanded ? (dark ? alg_color{210, 200, 255, 255} : alg_color{86, 73, 176, 255})
                    : (dark ? alg_color{156, 220, 254, 255} : alg_color{36, 92, 178, 255}));
    alg_canvas_fill_round_rect(canvas, &tr, 2.0f, box_bg);
    alg_canvas_stroke_round_rect(canvas, &tr, 2.0f, box_border, 1.0f);
    const alg_rect hbar{tr.x + 3.0f, std::floor(tr.y + tr.h * 0.5f), tr.w - 6.0f, 1.0f};
    alg_canvas_fill_rect(canvas, &hbar, sign_ink);
    if (!expanded) {
        const alg_rect vbar{std::floor(tr.x + tr.w * 0.5f), tr.y + 3.0f, 1.0f, tr.h - 6.0f};
        alg_canvas_fill_rect(canvas, &vbar, sign_ink);
    }
}

void paint_param_simple_gutter_toggles(CodeEditor& editor, alg_canvas* canvas,
                                       const alg_rect& body, int row,
                                       const ExpandedParamTable& tbl,
                                       const ResolvedEditorTheme& theme) {
    if (!tbl.simple_mode) return;
    for (size_t k = 0; k < tbl.values.size(); ++k) {
        const bool has_child = (k < tbl.children.size() && tbl.children[k] != nullptr);
        const bool expandable = (k < tbl.can_expand.size() && tbl.can_expand[k] != 0);
        if (expandable) {
            ParamPath item_path = tbl.path;
            item_path.push_back(static_cast<int>(k));
            const alg_rect tbox = param_child_toggle_rect(editor, body, tbl, static_cast<int>(k));
            if (tbox.y + tbox.h > body.y && tbox.y < body.y + editor.viewport.view_h) {
                const bool hovered = (editor.hover_param_toggle_row == row &&
                                      editor.hover_param_toggle_path == item_path);
                alg_canvas_fill_rect(canvas, &tbox, theme.bg);
                paint_param_toggle_box(canvas, tbox, has_child, hovered, theme.dark, true);
            }
        }
        if (has_child) {
            paint_param_simple_gutter_toggles(editor, canvas, body, row, *tbl.children[k], theme);
        }
    }
}

void paint_param_table(alg_widget self, CodeEditor& editor, alg_canvas* canvas,
                       const alg_rect& body, int row, const alg_rect& parent_bounds,
                       const ResolvedEditorTheme& theme) {
    const auto it = editor.param_tables.find(row);
    if (it == editor.param_tables.end()) return;
    const ExpandedParamTable& tbl = it->second;
    const alg_rect tr = param_table_rect_of(editor, body, tbl);
    if (tr.y >= body.y + editor.viewport.view_h || tr.y + tr.h <= body.y) return;

    if (tbl.simple_mode) {
        paint_param_table_simple_node(self, editor, canvas, body, row, tbl,
                                      parent_bounds.y + parent_bounds.h, theme);
        return;
    }

    if (theme.show_argument_lines) {
        const alg_color conn_col = theme.dark ? alg_color{92, 86, 138, 210} : alg_color{148, 142, 198, 210};
        const alg_rect parent_cell = cell_rect(editor, body, row, 0);
        paint_l_connector(canvas,
                          std::floor(parent_cell.x + 6.0f),
                          std::floor(parent_bounds.y + parent_bounds.h),
                          std::floor(tr.y + tbl.header_h * 0.5f),
                          tr.x, conn_col);
    }
    paint_param_table_node(self, editor, canvas, body, row, tbl, theme);
}

void paint_inline_argument_names(alg_widget self, CodeEditor& editor, alg_canvas* canvas,
                                 const alg_rect& body, int row, const alg_rect& bounds,
                                 const ResolvedEditorTheme& theme) {
    if (!editor.source_mode || !editor.param_provider) return;
    if (row < 0 || static_cast<size_t>(row) >= editor.rows.size()) return;
    if (editor.row == row || editor.param_tables.count(row) != 0) return;
    if (editor.rows[static_cast<size_t>(row)].empty()) return;
    const std::string& stmt = editor.rows[static_cast<size_t>(row)][0].text;
    if (stmt.empty()) return;

    ParsedCall call;
    if (!parse_statement_call(stmt, call, true)) return;
    if (call.kind != ParsedCall::Kind::Call || call.callee.empty() || call.args.empty()) return;

    constexpr int kMaxHintParams = 16;
    std::array<algui_code_param_meta, kMaxHintParams> raw_meta{};
    for (auto& m : raw_meta) m.struct_size = sizeof(algui_code_param_meta);
    int32_t variadic = 0;
    const int32_t total = editor.param_provider(
        self, row, stmt.c_str(), call.callee.c_str(), static_cast<int32_t>(call.open_paren_byte),
        raw_meta.data(), kMaxHintParams, &variadic, editor.param_provider_user);
    if (total <= 0) return;

    const int n_show = std::min<int>(std::min<int>(total, kMaxHintParams),
                                     std::min<int>(static_cast<int>(call.args.size()), 6));
    if (n_show <= 0) return;
    std::string hint = "参数: ";
    int added = 0;
    for (int i = 0; i < n_show; ++i) {
        if (!validate_param_meta(raw_meta[static_cast<size_t>(i)])) return;
        if (!raw_meta[static_cast<size_t>(i)].name_utf8[0]) continue;
        if (added > 0) hint += ", ";
        hint += raw_meta[static_cast<size_t>(i)].name_utf8;
        ++added;
    }
    if (added == 0) return;
    if (static_cast<int>(call.args.size()) > n_show || total > n_show) hint += " …";

    const alg_rect cr = cell_rect(editor, body, row, 0);
    const float stmt_w = table_text_width(self, stmt);
    const float badge_x = std::floor(cr.x + cell_padding(editor, row) + stmt_w + 14.0f);
    const float max_right = body.x + editor.viewport.view_w - 6.0f;
    if (badge_x + 36.0f >= max_right) return;
    const float hint_w = table_text_width(self, hint);
    const float badge_w = std::min(hint_w + 12.0f, max_right - badge_x);
    const float badge_h = std::max(14.0f, bounds.h - 4.0f);
    const alg_rect pill{badge_x, bounds.y + (bounds.h - badge_h) * 0.5f, badge_w, badge_h};
    const alg_color pill_bg = theme.dark ? alg_color{46, 46, 56, 175} : alg_color{236, 238, 248, 210};
    const alg_color pill_fg = theme.dark ? alg_color{158, 166, 198, 235} : alg_color{92, 98, 134, 235};
    alg_canvas_fill_round_rect(canvas, &pill, 3.0f, pill_bg);
    const alg_rect txt_r{pill.x + 6.0f, pill.y, std::max(1.0f, pill.w - 12.0f), pill.h};
    alg_canvas_push_clip_rect(canvas, &txt_r);
    alg_canvas_draw_text_sized(canvas, self, hint.c_str(), &txt_r, pill_fg,
                               ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 10.5f);
    alg_canvas_pop_clip(canvas);
}

} // namespace algui::code_editor
