#include "code_editor_internal.h"

#include "../base/edit_line.h"
#include "../shared/extras_util.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace algui::code_editor {

void normalize_sel_ranges(CodeEditor& editor) {
    const int n = static_cast<int>(editor.rows.size());
    if (n <= 0) {
        editor.selection.ranges.clear();
        editor.selection.anchor = editor.selection.focus = -1;
        editor.selection.all = false;
        return;
    }
    std::vector<RowRange> valid;
    valid.reserve(editor.selection.ranges.size());
    for (auto r : editor.selection.ranges) {
        if (r.first > r.last) std::swap(r.first, r.last);
        r.first = std::clamp(r.first, 0, n - 1);
        r.last = std::clamp(r.last, 0, n - 1);
        if (r.first <= r.last) valid.push_back(r);
    }
    std::sort(valid.begin(), valid.end(), [](const RowRange& a, const RowRange& b) {
        return a.first != b.first ? a.first < b.first : a.last < b.last;
    });
    editor.selection.ranges.clear();
    for (const auto& r : valid) {
        if (!editor.selection.ranges.empty() && r.first <= editor.selection.ranges.back().last + 1) {
            editor.selection.ranges.back().last = std::max(editor.selection.ranges.back().last, r.last);
        } else {
            editor.selection.ranges.push_back(r);
        }
    }
    editor.selection.all = (editor.selection.ranges.size() == 1 &&
                            editor.selection.ranges[0].first == 0 &&
                            editor.selection.ranges[0].last == n - 1);
}

void clear_row_selection(CodeEditor& editor) {
    editor.selection.ranges.clear();
    editor.selection.headings.clear();
    editor.selection.anchor = -1;
    editor.selection.focus = -1;
    editor.selection.all = false;
}

bool has_row_selection(const CodeEditor& editor) {
    return !editor.selection.ranges.empty();
}

bool is_row_selected(const CodeEditor& editor, int row) {
    if (row < 0 || editor.selection.ranges.empty()) return false;
    for (const auto& r : editor.selection.ranges) {
        if (row < r.first) return false;
        if (row <= r.last) return true;
    }
    return false;
}

bool can_drag_select_row(const CodeEditor& editor, int row) {
    if (row < 0 || row >= static_cast<int>(editor.rows.size())) return false;
    if (!editor.source_mode) return true;
    return static_cast<size_t>(row) < editor.declarations.size();
}

bool is_decl_heading_selected(const CodeEditor& editor, int row) {
    if (!editor.source_mode || row < 0 || static_cast<size_t>(row) >= editor.declarations.size()) return false;
    const auto& data = editor.declarations[static_cast<size_t>(row)];
    if (!data.heading || data.kind == Declaration::None) return false;
    if (!is_row_selected(editor, row)) return false;
    if (assembly_row(data.kind) || data.kind == Declaration::Sub ||
        data.kind == Declaration::DataType || data.kind == Declaration::DllCmd) {
        return true;
    }
    if (editor.selection.all || editor.selection.headings.count(row) != 0) return true;
    if (row > 0 && is_row_selected(editor, row - 1)) return true;
    return false;
}

float declaration_table_width(const CodeEditor& editor, int row) {
    if (!editor.source_mode || row < 0 || static_cast<size_t>(row) >= editor.declarations.size()) return 0.0f;
    const auto& data = editor.declarations[static_cast<size_t>(row)];
    if (data.kind == Declaration::None || data.table < 0 ||
        static_cast<size_t>(data.table) >= editor.table_widths.size()) return 0.0f;
    const auto& widths = editor.table_widths[static_cast<size_t>(data.table)];
    const Declaration eff_kind = decl_effective_kind(data.kind, data.host_kind);
    const int slots = decl_visual_slot_count(eff_kind);
    float total = 0.0f;
    for (int i = 0; i < slots; ++i) {
        total += widths[static_cast<size_t>(i)];
    }
    return total;
}

int selected_row_count(const CodeEditor& editor) {
    int total = 0;
    for (const auto& r : editor.selection.ranges) {
        total += (r.last - r.first + 1);
    }
    return total;
}

void set_single_row_range(CodeEditor& editor, int anchor, int focus) {
    const int n = static_cast<int>(editor.rows.size());
    if (n <= 0) { clear_row_selection(editor); return; }
    anchor = std::clamp(anchor, 0, n - 1);
    focus = std::clamp(focus, 0, n - 1);
    editor.selection.ranges = {{std::min(anchor, focus), std::max(anchor, focus)}};
    editor.selection.anchor = anchor;
    editor.selection.focus = focus;
    editor.selection.all = (editor.selection.ranges[0].first == 0 && editor.selection.ranges[0].last == n - 1);
}

void add_row_range(CodeEditor& editor, int a, int b) {
    const int n = static_cast<int>(editor.rows.size());
    if (n <= 0) return;
    if (a > b) std::swap(a, b);
    editor.selection.ranges.push_back({std::clamp(a, 0, n - 1), std::clamp(b, 0, n - 1)});
    normalize_sel_ranges(editor);
}

void remove_row_range(CodeEditor& editor, int a, int b) {
    if (editor.selection.ranges.empty()) return;
    if (a > b) std::swap(a, b);
    std::vector<RowRange> next;
    next.reserve(editor.selection.ranges.size() + 1);
    for (const auto& r : editor.selection.ranges) {
        if (b < r.first || a > r.last) {
            next.push_back(r);
            continue;
        }
        if (a > r.first) next.push_back({r.first, a - 1});
        if (b < r.last) next.push_back({b + 1, r.last});
    }
    editor.selection.ranges = std::move(next);
    normalize_sel_ranges(editor);
    if (editor.selection.ranges.empty()) {
        editor.selection.anchor = -1;
        editor.selection.focus = -1;
    }
}

void reset_drag_state(CodeEditor& editor) {
    editor.drag.mode = DragMode::None;
    editor.drag.start_row = -1;
    editor.drag.start_col = 0;
    editor.drag.anchor_cp = 0;
    editor.drag.crossed_row = false;
    editor.drag.ctrl_remove = false;
    editor.drag.cross_row = false;
    editor.drag.base_ranges.clear();
    editor.drag.autoscroll_accum_ms = 0.0f;
}

namespace {

constexpr const char* kAssemblyTitles[] = {"程序集名", "保 留", "保 留", "属性名", "属性值", "备 注"};
constexpr const char* kClassTitles[] = {"类名", "基 类", "公开", "属性名", "属性值", "备 注"};
constexpr const char* kAssemblyVarTitles[] = {"变量名", "类 型", "公开", "数组", "属性名", "属性值", "备 注"};
constexpr const char* kSubTitles[] = {"子程序名", "返回值类型", "公开", "属性名", "属性值", "备 注"};
constexpr const char* kParamTitles[] = {"参数名", "类 型", "参考", "可空", "数组", "属性名", "属性值", "备 注"};
constexpr const char* kLocalTitles[] = {"变量名", "类 型", "静态", "数组", "属性名", "属性值", "备 注"};
constexpr const char* kGlobalTitles[] = {"全局变量名", "类 型", "公开", "数组", "属性名", "属性值", "备 注"};
constexpr const char* kDataTypeTitles[] = {"数据类型名", "公开", "属性名", "属性值", "备 注"};
constexpr const char* kMemberTitles[] = {"成员名", "类 型", "传址", "数组", "属性名", "属性值", "备 注"};
constexpr const char* kDllCmdTitles[] = {"动态库命令名", "返回值类型", "公开", "属性名", "属性值", "备 注"};
constexpr const char* kDllLibTitles[] = {"库文件名:"};
constexpr const char* kDllApiTitles[] = {"在库中对应命令名:"};
constexpr const char* kDllParamTitles[] = {"参数名", "类 型", "传址", "数组", "属性名", "属性值", "备 注"};
constexpr const char* kConstantTitles[] = {"常量名称", "常量值", "公开", "备 注"};
constexpr const char* kResourceTitles[] = {"资源名称", "内容", "公开", "备 注"};
constexpr const char* kAttributeTitles[] = {"属性名", "属性值"};

bool is_ctrl_link_ident_byte(unsigned char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '_' || c >= 0x80u;
}

bool compute_ctrl_link_rect(alg_widget self, CodeEditor& editor, const alg_rect& body,
                            const algui_code_hover_info& hi, alg_rect& out_rect) {
    if (hi.row < 0 || static_cast<size_t>(hi.row) >= editor.rows.size() || hi.on_heading != 0)
        return false;
    const auto& cells = editor.rows[static_cast<size_t>(hi.row)];
    const bool is_decl = static_cast<size_t>(hi.row) < editor.declarations.size() &&
                         editor.declarations[static_cast<size_t>(hi.row)].kind != Declaration::None;
    if (is_decl) {
        if (hi.column < 0 || static_cast<size_t>(hi.column) >= cells.size()) return false;
        const std::string& txt = cells[static_cast<size_t>(hi.column)].text;
        if (txt.empty()) return false;
        const alg_rect cr = cell_rect(editor, body, hi.row, hi.column);
        const float pad = cell_padding(editor, hi.row);
        const float tw = std::min(std::max(10.0f, table_text_width(self, txt)), std::max(0.0f, cr.w - pad * 2.0f));
        out_rect = {cr.x + pad, cr.y + 1.0f, tw, std::max(4.0f, cr.h - 2.0f)};
        return tw > 2.0f;
    }
    if (hi.byte_offset < 0 || cells.empty()) return false;
    const char* live_raw = (editor.row == hi.row && editor.column == 0 && !editor.editing_param && editor.input.widget)
        ? alg_widget_get_text(editor.input.widget) : nullptr;
    const std::string_view text = live_raw ? std::string_view(live_raw) : std::string_view(cells[0].text);
    if (text.empty()) return false;
    size_t pos = std::min<size_t>(static_cast<size_t>(hi.byte_offset), text.size());
    if (pos == text.size() && pos > 0) --pos;
    if (pos < text.size() && (text[pos] == '#' || text[pos] == '&') &&
        pos + 1 < text.size() && is_ctrl_link_ident_byte(static_cast<unsigned char>(text[pos + 1]))) {
        ++pos;
    }
    if (pos >= text.size() || !is_ctrl_link_ident_byte(static_cast<unsigned char>(text[pos])))
        return false;
    size_t b = pos, e = pos;
    while (b > 0 && is_ctrl_link_ident_byte(static_cast<unsigned char>(text[b - 1]))) --b;
    while (e < text.size() && is_ctrl_link_ident_byte(static_cast<unsigned char>(text[e]))) ++e;
    if (b > 0 && (text[b - 1] == '#' || text[b - 1] == '&')) --b;
    if (e <= b) return false;

    const alg_rect cr = cell_rect(editor, body, hi.row, 0);
    const float pad = cell_padding(editor, hi.row);
    const float scroll_x = (editor.row == hi.row && editor.column == 0 && !editor.editing_param && editor.input.widget)
        ? compute_input_scroll_x(self, editor.input.widget, text, pad) : 0.0f;
    const float tx = cr.x + pad - scroll_x;
    std::vector<size_t> breaks;
    std::vector<float> px_pos;
    if (!measure_grapheme_xs(self, text, breaks, px_pos) || breaks.size() < 2) return false;
    auto x_for_byte = [&](size_t target) -> float {
        size_t i = 0;
        while (i + 1 < breaks.size() && breaks[i] < target) ++i;
        return tx + px_pos[i];
    };
    const float x0 = x_for_byte(b);
    const float x1 = x_for_byte(e);
    if (x1 <= x0 + 2.0f) return false;
    out_rect = {x0, hi.anchor_rect.y, x1 - x0, hi.anchor_rect.h};
    return true;
}

} // namespace

const char* const* declaration_titles(Declaration kind) {
    switch (kind) {
        case Declaration::Assembly:    return kAssemblyTitles;
        case Declaration::Class:       return kClassTitles;
        case Declaration::AssemblyVar: return kAssemblyVarTitles;
        case Declaration::Sub:         return kSubTitles;
        case Declaration::Param:       return kParamTitles;
        case Declaration::Local:       return kLocalTitles;
        case Declaration::Global:      return kGlobalTitles;
        case Declaration::DataType:    return kDataTypeTitles;
        case Declaration::Member:      return kMemberTitles;
        case Declaration::DllCmd:      return kDllCmdTitles;
        case Declaration::DllLib:      return kDllLibTitles;
        case Declaration::DllApi:      return kDllApiTitles;
        case Declaration::DllParam:    return kDllParamTitles;
        case Declaration::Constant:    return kConstantTitles;
        case Declaration::Resource:    return kResourceTitles;
        case Declaration::Attribute:   return kAttributeTitles;
        default:                       return kLocalTitles;
    }
}

int declaration_columns(Declaration kind) {
    switch (kind) {
        case Declaration::Constant:
        case Declaration::Resource:    return 4;
        case Declaration::DataType:    return 5;
        case Declaration::Attribute:   return 2;
        case Declaration::DllLib:
        case Declaration::DllApi:      return 1;
        case Declaration::Assembly:
        case Declaration::Class:
        case Declaration::Sub:
        case Declaration::DllCmd:      return 6;
        case Declaration::Param:       return 8;
        case Declaration::AssemblyVar:
        case Declaration::Local:
        case Declaration::Global:
        case Declaration::Member:
        case Declaration::DllParam:
        default:                       return 7;
    }
}

int decl_visual_slot_count(Declaration eff_kind) {
    switch (eff_kind) {
        case Declaration::Sub:
        case Declaration::Param:       return 8;
        case Declaration::DataType:
        case Declaration::Member:
        case Declaration::Local:
        case Declaration::Assembly:
        case Declaration::Class:
        case Declaration::AssemblyVar:
        case Declaration::Global:
        case Declaration::DllCmd:
        case Declaration::DllLib:
        case Declaration::DllApi:
        case Declaration::DllParam:    return 7;
        case Declaration::Constant:
        case Declaration::Resource:    return 4;
        case Declaration::Attribute:   return 2;
        default:                       return 7;
    }
}

void decl_cell_visual_span(Declaration eff_kind, int col, int& slot_first, int& slot_end) {
    if (dll_span_row(eff_kind)) {
        slot_first = 0;
        slot_end = 7;
        return;
    }
    if (eff_kind == Declaration::DataType) {
        static constexpr int kFirst[5] = {0, 2, 4, 5, 6};
        static constexpr int kEnd[5]   = {2, 4, 5, 6, 7};
        if (col >= 0 && col < 5) {
            slot_first = kFirst[col];
            slot_end = kEnd[col];
            return;
        }
    } else if (eff_kind == Declaration::Sub || eff_kind == Declaration::Param) {
        static constexpr int kFirst[6] = {0, 1, 2, 5, 6, 7};
        static constexpr int kEnd[6]   = {1, 2, 5, 6, 7, 8};
        if (col >= 0 && col < 6) {
            slot_first = kFirst[col];
            slot_end = kEnd[col];
            return;
        }
    } else if (eff_kind == Declaration::DllCmd || assembly_row(eff_kind)) {
        static constexpr int kFirst[6] = {0, 1, 2, 4, 5, 6};
        static constexpr int kEnd[6]   = {1, 2, 4, 5, 6, 7};
        if (col >= 0 && col < 6) {
            slot_first = kFirst[col];
            slot_end = kEnd[col];
            return;
        }
    }
    slot_first = col;
    slot_end = col + 1;
}

int decl_header_visual_spans(Declaration eff_kind, int out_first[8], int out_end[8]) {
    if (dll_span_row(eff_kind)) {
        out_first[0] = 0;
        out_end[0] = 7;
        return 1;
    }
    if (eff_kind == Declaration::Param) {
        for (int i = 0; i < 8; ++i) {
            out_first[i] = i;
            out_end[i] = i + 1;
        }
        return 8;
    }
    const int n = declaration_columns(eff_kind);
    for (int i = 0; i < n && i < 8; ++i) {
        decl_cell_visual_span(eff_kind, i, out_first[i], out_end[i]);
    }
    return std::min(n, 8);
}

std::string read_live_edit_with_preedit(alg_widget input) {
    std::string live_buf;
    if (!input) return live_buf;
    const char* raw = alg_widget_get_text(input);
    if (raw) live_buf = raw;
    const int32_t pre_len = algui_edit_box_preedit(input, nullptr, 0);
    if (pre_len > 0) {
        std::string pre(static_cast<size_t>(pre_len) + 1, '\0');
        const int32_t got = algui_edit_box_preedit(input, pre.data(), static_cast<int32_t>(pre.size()));
        if (got > 0) {
            pre.resize(static_cast<size_t>(got));
            live_buf += pre;
        }
    }
    return live_buf;
}

float table_text_width(alg_widget self, std::string_view text) {
    if (text.empty()) return 0;
    const size_t endpoints[] = {0, text.size()};
    float positions[2]{};
    if (!algui_edit_line_positions(self, text, endpoints, 2, positions)) {
        const std::string terminated(text);
        return alg_window_measure_text(alg_widget_window(self), self, terminated.c_str(), 0).w;
    }
    return std::ceil(positions[1]);
}

float cached_table_text_width(alg_widget self, CodeEditor& editor, std::string_view text) {
    if (text.empty()) return 0;
    const std::string key(text);
    if (const auto wit = editor.metrics.statement_widths.find(key); wit != editor.metrics.statement_widths.end()) {
        return wit->second;
    }
    const float w = table_text_width(self, text);
    editor.metrics.statement_widths.emplace(key, w);
    return w;
}

void measure_tables(alg_widget self, CodeEditor& editor) {
    const bool has_live = (editor.source_mode && !editor.editing_param && editor.row >= 0 && editor.input.widget);
    const std::string live_buf = has_live ? read_live_edit_with_preedit(editor.input.widget) : std::string{};
    const auto cell_width = [&](size_t r, size_t field) -> float {
        if (has_live && static_cast<int>(r) == editor.row && static_cast<int>(field) == editor.column) {
            return table_text_width(self, live_buf);
        }
        return cached_table_text_width(self, editor, editor.rows[r][field].text);
    };
    const bool compact = editor.metrics.compact;
    constexpr float kDeclCellPad = 16.0f; // 左右各 6px 内边距，另为光标预留 4px
    for (size_t row = 0; row < editor.declarations.size(); ++row) {
        const auto& data = editor.declarations[row];
        if (data.kind == Declaration::None || data.table < 0 ||
            static_cast<size_t>(data.table) >= editor.table_widths.size()) continue;
        auto& widths = editor.table_widths[static_cast<size_t>(data.table)];
        const auto& cells = editor.rows[row];
        const Declaration eff_kind = decl_effective_kind(data.kind, data.host_kind);
        const bool is_first_in_table = (row == 0 || editor.declarations[row - 1].table != data.table);
        if (is_first_in_table) {
            switch (eff_kind) {
                case Declaration::Sub:
                case Declaration::Param:
                    // 参数表头存在时，“参考、可空、数组”三个槽会按标题分别扩展。
                    widths = {64, 72, 36, 36, 36, 68, 72, 64};
                    if (compact) widths[2] = widths[3] = widths[4] = 12;
                    break;
                case Declaration::DataType:
                case Declaration::Member:
                    widths = {84, 66, 38, 46, 68, 72, 84, 0};
                    break;
                case Declaration::Local:
                    widths = {56, 52, 36, 36, 68, 72, 64, 0};
                    if (compact) widths[0] = widths[1] = 48;
                    break;
                case Declaration::AssemblyVar:
                case Declaration::Global:
                    widths = {78, 66, 38, 46, 68, 72, 84, 0};
                    break;
                case Declaration::Assembly:
                case Declaration::Class:
                    widths = {eff_kind == Declaration::Class ? 72.0f : 60.0f, 54, 24, 24, 68, 72, 64, 0};
                    break;
                case Declaration::DllCmd:
                case Declaration::DllLib:
                case Declaration::DllApi:
                case Declaration::DllParam:
                    widths = {104, 78, 40, 42, 68, 72, 96, 0};
                    break;
                case Declaration::Constant:
                case Declaration::Resource:
                    widths = {104, 132, 40, 110, 0, 0, 0, 0};
                    break;
                case Declaration::Attribute:
                    widths = {96, 128, 0, 0, 0, 0, 0, 0};
                    break;
                default:
                    widths = {60, 72, 36, 36, 68, 72, 64, 0};
                    break;
            }
        }
        if (is_first_in_table && compact) {
            // 空属性和备注只需容纳表头，后面的测量会把同表各行的内容和输入法预编辑计入。
            const int attr = decl_attr_name_cell(eff_kind);
            if (attr >= 0 && eff_kind != Declaration::Attribute) {
                int first = 0, end = 0;
                decl_cell_visual_span(eff_kind, attr, first, end);
                if (first + 2 < static_cast<int>(widths.size())) {
                    widths[static_cast<size_t>(first)] = widths[static_cast<size_t>(first + 1)] = 48;
                    widths[static_cast<size_t>(first + 2)] = 42;
                }
            }
        }
        const auto ensure_span_width = [&](int s0, int s1, float needed, int grow_slot = -1) {
            if (s0 < 0 || s1 <= s0 || s1 > 8) return;
            float cur = 0.0f;
            for (int s = s0; s < s1; ++s) cur += widths[static_cast<size_t>(s)];
            if (needed > cur) {
                const int target = (grow_slot >= s0 && grow_slot < s1) ? grow_slot : (s1 - 1);
                widths[static_cast<size_t>(target)] += (needed - cur);
            }
        };
        const auto* titles = declaration_titles(eff_kind);
        if (data.heading) {
            int hs0[8]{}, hs1[8]{};
            const int hcount = decl_header_visual_spans(eff_kind, hs0, hs1);
            for (int i = 0; i < hcount; ++i) {
                const int grow = (eff_kind == Declaration::DataType && i == 0) ? 0 : -1;
                ensure_span_width(hs0[i], hs1[i], cached_table_text_width(self, editor, titles[i]) + 12.0f, grow);
            }
        }
        const bool is_attr_cont = (data.kind == Declaration::Attribute && data.host_kind != Declaration::None);
        const int attr_nc = decl_attr_name_cell(eff_kind);
        const int attr_vc = decl_attr_value_cell(eff_kind);
        for (size_t c = 0; c < cells.size(); ++c) {
            const int ci = static_cast<int>(c);
            if (is_attr_cont && ci != attr_nc && ci != attr_vc) continue;
            if (!is_attr_cont && is_flag_cell_kind(data.kind, ci)) continue;
            int s0 = 0, s1 = 1;
            decl_cell_visual_span(eff_kind, ci, s0, s1);
            const float pad = (assembly_row(eff_kind) && ci == 1) ? 24.0f : kDeclCellPad;
            const int grow = (eff_kind == Declaration::DataType && ci == 0) ? 0 : -1;
            ensure_span_width(s0, s1, cell_width(row, c) + pad, grow);
        }
    }
}

bool is_top_level_decl(Declaration kind) {
    return kind == Declaration::Sub || assembly_row(kind) || kind == Declaration::Global ||
           kind == Declaration::DataType || kind == Declaration::DllCmd ||
           kind == Declaration::Constant || kind == Declaration::Resource;
}

int sub_body_end(const SourceDocument& doc, int sub_row) {
    if (sub_row < 0 || sub_row >= static_cast<int>(doc.declarations.size()) ||
        doc.declarations[static_cast<size_t>(sub_row)].kind != Declaration::Sub)
        return sub_row;
    int end = sub_row;
    for (int r = sub_row + 1; r < static_cast<int>(doc.declarations.size()); ++r) {
        if (is_top_level_decl(doc.declarations[static_cast<size_t>(r)].kind)) break;
        end = r;
    }
    return end;
}

int sub_body_end(const CodeEditor& editor, int sub_row) {
    if (!editor.source_mode) return sub_row;
    return sub_body_end(static_cast<const SourceDocument&>(editor), sub_row);
}

Flow* flow_at_head(CodeEditor& editor, int row) {
    for (auto& flow : editor.flows) {
        if (flow.first == row) return &flow;
    }
    return nullptr;
}

const Flow* flow_at_head(const CodeEditor& editor, int row) {
    for (const auto& flow : editor.flows) {
        if (flow.first == row) return &flow;
    }
    return nullptr;
}

bool is_foldable_row(const CodeEditor& editor, int row, bool* out_folded) {
    if (row < 0 || row >= static_cast<int>(editor.rows.size())) return false;
    if (editor.source_mode && row < static_cast<int>(editor.declarations.size()) &&
        editor.declarations[static_cast<size_t>(row)].kind == Declaration::Sub &&
        sub_body_end(editor, row) > row) {
        if (out_folded) *out_folded = editor.declarations[static_cast<size_t>(row)].sub_folded;
        return true;
    }
    if (const Flow* f = flow_at_head(editor, row)) {
        if (f->last > f->first) {
            if (out_folded) *out_folded = f->folded;
            return true;
        }
    }
    return false;
}

bool row_inside_foldable(const CodeEditor& editor, int row) {
    if (!editor.source_mode || row < 0 || row >= static_cast<int>(editor.declarations.size())) return false;
    if (static_cast<size_t>(row) < editor.row_in_foldable.size()) {
        return editor.row_in_foldable[static_cast<size_t>(row)] != 0u;
    }
    return false;
}

bool is_flag_cell_kind(Declaration kind, int col) {
    return (kind != Declaration::None && kind != Declaration::Assembly &&
            kind != Declaration::Attribute && !dll_span_row(kind)) &&
           ((kind == Declaration::DataType && col == 1) ||
            (kind == Declaration::DllParam && (col == 2 || col == 3)) ||
            (kind != Declaration::DataType && kind != Declaration::DllParam && col == 2));
}

int flag_sub_count(Declaration kind, int col) {
    return (kind == Declaration::Param && col == 2) ? 3 : 1;
}

bool is_active_flag_cell(const CodeEditor& editor) {
    if (!editor.source_mode || editor.row >= 0 || editor.editing_param) return false;
    if (has_row_selection(editor)) return false;
    if (editor.active_row < 0 || editor.active_row >= static_cast<int>(editor.rows.size())) return false;
    const auto kind = editor.declarations[static_cast<size_t>(editor.active_row)].kind;
    if (!is_flag_cell_kind(kind, editor.active_col)) return false;
    const auto* cell = cell_at(editor, editor.active_row, editor.active_col);
    return cell && cell->editable;
}

int flag_sub_from_local_x(const CodeEditor& editor, int row, int col, float local_x) {
    if (!editor.source_mode || row < 0 || row >= static_cast<int>(editor.declarations.size())) return 0;
    const auto& data = editor.declarations[static_cast<size_t>(row)];
    if (data.kind == Declaration::Param && col == 2 &&
        data.table >= 0 && static_cast<size_t>(data.table) < editor.table_widths.size() &&
        editor.table_widths[static_cast<size_t>(data.table)].size() >= 5) {
        const auto& widths = editor.table_widths[static_cast<size_t>(data.table)];
        if (local_x >= widths[2] + widths[3]) return 2;
        if (local_x >= widths[2]) return 1;
    }
    return 0;
}

alg_rect flag_sub_rect(const CodeEditor& editor, const alg_rect& cell_bounds, int row, int col, int sub) {
    if (!editor.source_mode || row < 0 || row >= static_cast<int>(editor.declarations.size())) return cell_bounds;
    const auto& data = editor.declarations[static_cast<size_t>(row)];
    if (data.kind == Declaration::Param && col == 2 &&
        data.table >= 0 && static_cast<size_t>(data.table) < editor.table_widths.size() &&
        editor.table_widths[static_cast<size_t>(data.table)].size() >= 5) {
        const auto& widths = editor.table_widths[static_cast<size_t>(data.table)];
        const int s = std::clamp(sub, 0, 2);
        float sx = cell_bounds.x;
        if (s >= 1) sx += widths[2];
        if (s >= 2) sx += widths[3];
        return {sx, cell_bounds.y, widths[static_cast<size_t>(2 + s)], cell_bounds.h};
    }
    return cell_bounds;
}

const char* single_flag_label(Declaration kind, int col) {
    if (kind == Declaration::Local) return "静态";
    if (kind == Declaration::Member || (kind == Declaration::DllParam && col == 2)) return "传址";
    if (kind == Declaration::DllParam && col == 3) return "数组";
    return "公开";
}

bool flag_sub_is_checked(const CodeEditor& editor, int row, int col, int sub) {
    const auto* cell = cell_at(editor, row, col);
    if (!cell || cell->text.empty() || !editor.source_mode) return false;
    const auto kind = editor.declarations[static_cast<size_t>(row)].kind;
    if (kind == Declaration::Param && col == 2) {
        const int s = std::clamp(sub, 0, 2);
        if (s == 0) return cell->text.find("参考") != std::string::npos || cell->text.find("传址") != std::string::npos;
        if (s == 1) return cell->text.find("可空") != std::string::npos;
        return cell->text.find("数组") != std::string::npos;
    }
    const char* flag = single_flag_label(kind, col);
    return cell->text.find(flag) != std::string::npos ||
           (std::strcmp(flag, "传址") == 0 && cell->text.find("参考") != std::string::npos);
}

alg_rect flag_caret_rect(const CodeEditor& editor, const alg_rect& cell_bounds, int row, int col, int sub) {
    const alg_rect sr = flag_sub_rect(editor, cell_bounds, row, col, sub);
    const bool checked = flag_sub_is_checked(editor, row, col, sub);
    const float cx = checked
        ? std::min(sr.x + sr.w - 3.0f, sr.x + std::floor((sr.w + 9.0f) * 0.5f) + 2.0f)
        : std::floor(sr.x + sr.w * 0.5f);
    return {cx, sr.y + 2.0f, 1.5f, std::max(4.0f, sr.h - 4.0f)};
}

void rebuild(alg_widget self, CodeEditor& editor) {
    const char* cur_fam_c = alg_widget_style_string(self, ALG_STYLE_FONT_FAMILY, nullptr, ALG_STYLE_ANY_STATE);
    const std::string cur_fam = cur_fam_c ? cur_fam_c : "";
    const float cur_size = style_num(self, ALG_STYLE_FONT_SIZE, 0.0f);
    const bool compact = style_on(self, ALGUI_STYLE_CODE_COMPACT, false);
    if (compact != editor.metrics.compact || cur_fam != editor.metrics.family ||
        std::abs(cur_size - editor.metrics.size) > 0.01f) {
        editor.metrics.compact = compact;
        editor.metrics.family = cur_fam;
        editor.metrics.size = cur_size;
        editor.metrics.statement_widths.clear();
        ++editor.metrics.generation;
        if (editor.metrics.generation == 0) editor.metrics.generation = 1;
        editor.metrics.valid = false;
        editor.decl_scope_dirty = true;
        editor.layout_dirty = true;
    }
    const bool cur_simple_param = (style_num(self, ALGUI_CODE_PARAM_EXPAND_STYLE, 0.0f) < 0.5f);
    const bool cur_show_arg_names = style_on(self, "code-show-argument-names", true);
    if (!editor.param_tables.empty() &&
        (cur_simple_param != editor.last_param_expand_simple ||
         cur_show_arg_names != editor.last_show_argument_names)) {
        editor.layout_dirty = true;
    }
    if (!editor.layout_dirty) return;
    editor.layout_dirty = false;
    if (editor.metrics.statement_widths.size() > editor.rows.size() * 2 + 4096) editor.metrics.statement_widths.clear();
    if (!editor.metrics.valid) {
        const alg_window w = alg_widget_window(self);
        const alg_size m = alg_window_measure_text(w, self, "汉", 0);
        const float fh = m.h > 1.0f ? std::ceil(m.h) : (cur_size > 1.0f ? std::ceil(cur_size) : 12.0f);
        // 文本测量已包含字体行间隙。紧凑模式下宋体 12px 的声明行高 21px，
        // 语句占 14px，另加用户设置的行距。大字号与高字身字体仍按实测值扩展。
        editor.metrics.table_row_h = compact ? std::max(21.0f, fh + 6.0f) : std::max(20.0f, fh + 8.0f);
        editor.metrics.stmt_row_h = compact ? std::max({14.0f, cur_size + 2.0f, fh - 1.0f})
                                            : std::max(14.0f, fh + 2.0f);
        editor.metrics.non_source_row_h = std::max(18.0f, fh + 6.0f);
        editor.metrics.number_char_width = std::max(1.0f, table_text_width(self, "0"));
        editor.metrics.wide_char_width = std::max(editor.metrics.number_char_width * 1.5f,
                                                  m.w > 1.0f ? std::ceil(m.w) : table_text_width(self, "汉"));
        if (w) editor.metrics.valid = true;
    }
    if (editor.row_flags.size() < editor.rows.size())
        editor.row_flags.resize(editor.rows.size(), 0);
    editor.folded_counts.assign(editor.rows.size(), 0);
    std::vector<int> hidden(editor.rows.size() + 1, 0);
    for (const auto& flow : editor.flows) {
        if (flow.folded && flow.first >= 0 && flow.last >= flow.first &&
            static_cast<size_t>(flow.last) < editor.rows.size()) {
            ++hidden[static_cast<size_t>(flow.first + 1)];
            --hidden[static_cast<size_t>(flow.last + 1)];
            editor.folded_counts[static_cast<size_t>(flow.first)] =
                std::max(editor.folded_counts[static_cast<size_t>(flow.first)], flow.last - flow.first);
        }
        if (flow.else_folded && flow.otherwise >= 0 && flow.last >= flow.otherwise &&
            static_cast<size_t>(flow.last) < editor.rows.size()) {
            ++hidden[static_cast<size_t>(flow.otherwise)];
            --hidden[static_cast<size_t>(flow.last + 1)];
        }
    }
    if (editor.source_mode) {
        for (int r = 0; r < static_cast<int>(editor.declarations.size()); ++r) {
            if (editor.declarations[static_cast<size_t>(r)].kind == Declaration::Sub &&
                editor.declarations[static_cast<size_t>(r)].sub_folded) {
                const int end = sub_body_end(editor, r);
                if (end > r) {
                    ++hidden[static_cast<size_t>(r + 1)];
                    --hidden[static_cast<size_t>(end + 1)];
                    editor.folded_counts[static_cast<size_t>(r)] = end - r;
                }
            }
        }
    }
    editor.visible.clear();
    editor.slot_tops.clear();
    editor.param_tables.clear();
    // 全部语句行初始记为 2（未知），仅在真正需要显示 [+]/[-]（已展开行与光标行）时按需解析/查询
    editor.row_can_expand.assign(editor.rows.size(), 2u);
    editor.content_bottom = 0;
    editor.source_width = 0;
    editor.max_line_number = 1;
    if (editor.decl_scope_dirty || editor.row_scopes.size() != editor.declarations.size()) {
        measure_tables(self, editor);
        editor.row_scopes.clear();
        editor.local_names.clear();
        editor.declared_functions.clear();
        editor.global_names.clear();
        editor.row_scopes.reserve(editor.declarations.size());
        for (size_t i = 0; i < editor.declarations.size(); ++i) {
            const auto kind = editor.declarations[i].kind;
            if (kind == Declaration::Sub || kind == Declaration::DllCmd) {
                if (kind == Declaration::Sub) editor.local_names.emplace_back();
                if (!editor.rows[i].empty())
                    ++editor.declared_functions[std::string(trim_source(editor.rows[i][0].text))];
            }
            if (kind == Declaration::AssemblyVar || kind == Declaration::Global) {
                if (!editor.rows[i].empty()) editor.global_names[editor.rows[i][0].text] = kind;
            }
            if (!editor.local_names.empty() && !editor.rows[i].empty() &&
                (kind == Declaration::Param || kind == Declaration::Local))
                editor.local_names.back()[editor.rows[i][0].text] = kind;
            if (!editor.local_names.empty() && editor.declarations[i].directive && !editor.rows[i].empty()) {
                std::string_view dt = trim_source(editor.rows[i][0].text);
                if (dt.starts_with("出错")) {
                    dt.remove_prefix(std::string_view("出错").size());
                    dt = trim_source(dt);
                    if (dt.starts_with('(') && dt.ends_with(')') && dt.size() >= 2) {
                        dt = trim_source(dt.substr(1, dt.size() - 2));
                    } else if (dt.starts_with("（") && dt.ends_with("）") && dt.size() >= 6) {
                        dt = trim_source(dt.substr(3, dt.size() - 6));
                    }
                    if (!dt.empty() && is_valid_decl_name(dt)) {
                        editor.local_names.back().emplace(dt, Declaration::Local);
                    }
                }
            }
            editor.row_scopes.push_back(static_cast<int>(editor.local_names.size()) - 1);
        }
    }
    editor.decl_scope_dirty = false;
    // O(N) 预计算每行是否位于未折叠子程序/流程块内，避免绘制折痕时每可见行 O(N) 回扫
    editor.row_in_foldable.assign(editor.rows.size(), 0u);
    if (editor.source_mode && !editor.declarations.empty()) {
        const size_t nrows = editor.declarations.size();
        bool in_open_sub = false;
        for (size_t i = 0; i < nrows; ++i) {
            const auto& d = editor.declarations[i];
            if (d.kind == Declaration::Sub) {
                in_open_sub = !d.sub_folded;
            } else if (is_top_level_decl(d.kind)) {
                in_open_sub = false;
            } else if (in_open_sub) {
                editor.row_in_foldable[i] = 1u;
            }
        }
        std::vector<int> flow_diff(nrows + 1, 0);
        for (const auto& f : editor.flows) {
            if (!f.folded && f.first >= 0 && f.last > f.first) {
                const size_t lo = static_cast<size_t>(f.first + 1);
                const size_t hi = std::min(nrows, static_cast<size_t>(f.last + 1));
                if (lo < hi) {
                    ++flow_diff[lo];
                    --flow_diff[hi];
                }
            }
        }
        int active_f = 0;
        for (size_t i = 0; i < nrows; ++i) {
            active_f += flow_diff[i];
            if (active_f > 0) editor.row_in_foldable[i] = 1u;
        }
    }
    editor.slots.assign(editor.rows.size(), -1);
    editor.visible.reserve(editor.rows.size());
    editor.slot_tops.reserve(editor.rows.size());
    const bool has_expanded_params = !editor.expanded_param_paths.empty();
    // 先估算行宽，只对最宽的八行精确排版，减少加载长文档时的测量次数。
    struct TopWideRow {
        size_t row = 0;
        float  est_total = 0.0f;
        float  base_prefix = 0.0f;
    };
    TopWideRow top_wide[8]{};
    int top_wide_n = 0;
    const float ascii_w = editor.metrics.number_char_width;
    const float wide_w = editor.metrics.wide_char_width;
    auto estimate_stmt_text_w = [&](std::string_view s) noexcept -> float {
        float est = 0.0f;
        for (unsigned char ch : s) {
            if (ch < 0x80u) est += ascii_w;
            else if (ch >= 0xC0u) est += wide_w;
        }
        return est;
    };
    int hidden_depth = 0;
    int source_number = 1; // An assembly owns logical line 1, including for a handler fragment.
    for (size_t i = 0; i < editor.rows.size(); ++i) {
        if (editor.source_mode) {
            auto& data = editor.declarations[i];
            if (data.starts_page) source_number = 0;
            data.number = ++source_number;
            if (data.number > editor.max_line_number) editor.max_line_number = data.number;
        }
        hidden_depth += hidden[i];
        if (hidden_depth != 0) continue;
        editor.slots[i] = static_cast<int>(editor.visible.size());
        editor.visible.push_back(static_cast<int>(i));
        const auto data = editor.source_mode ? editor.declarations[i] : DeclarationRow{};
        if (data.heading) {
            editor.content_bottom += editor.metrics.table_row_h;
            const bool same_table_as_prev = (editor.visible.size() >= 2 &&
                editor.declarations[static_cast<size_t>(editor.visible[editor.visible.size() - 2])].table == data.table);
            if (!same_table_as_prev) {
                if (data.kind == Declaration::Sub || data.kind == Declaration::DataType ||
                    data.kind == Declaration::DllCmd)
                    editor.content_bottom += 8;
                if (assembly_row(data.kind) || data.kind == Declaration::Local ||
                    data.kind == Declaration::AssemblyVar || data.kind == Declaration::Global ||
                    data.kind == Declaration::Member || data.kind == Declaration::Constant ||
                    data.kind == Declaration::Resource)
                    editor.content_bottom += 4;
            }
        }
        const float lead = editor.source_mode && data.kind == Declaration::None ? editor.statement_lead : 0;
        editor.content_bottom += lead;
        editor.slot_tops.push_back(editor.content_bottom);
        editor.content_bottom += data.kind == Declaration::None
            ? (editor.source_mode ? editor.metrics.stmt_row_h : editor.metrics.non_source_row_h)
            : editor.metrics.table_row_h;
        if (editor.source_mode) {
            float width = 0;
            if (data.kind == Declaration::None) {
                const auto& c0 = editor.rows[i][0];
                const float base_pref = static_cast<float>(editor.indents[i]) * kIndent + 2 * kPadding +
                                        (editor.folded_counts[i] > 0 ? 84.0f : 0.0f);
                const float est_w = (c0.width_gen == editor.metrics.generation)
                    ? c0.cached_width
                    : estimate_stmt_text_w(c0.text);
                const float est_total = base_pref + est_w;
                width = est_total;
                if (top_wide_n < 8) {
                    top_wide[top_wide_n++] = {i, est_total, base_pref};
                } else {
                    int min_k = 0;
                    for (int k = 1; k < 8; ++k) {
                        if (top_wide[k].est_total < top_wide[min_k].est_total) min_k = k;
                    }
                    if (est_total > top_wide[min_k].est_total) {
                        top_wide[min_k] = {i, est_total, base_pref};
                    }
                }
            } else {
                for (float col : editor.table_widths[static_cast<size_t>(data.table)]) width += col;
                width += 1; // Last table border.
                if (editor.folded_counts[i] > 0) width += 84.0f;
            }
            editor.source_width = std::max(editor.source_width, width);

            // 仅对已展开参数表的语句行在重建时构建参数树；其余未展开行保持 2（未知），
            // 由 can_expand_call 在光标停靠显示 [+] 时按需解析一次。
            if (has_expanded_params && data.kind == Declaration::None) {
                const int row_i = static_cast<int>(i);
                if (is_param_root_expanded(editor, row_i)) {
                    const bool expandable = !editor.rows[i].empty() && editor.rows[i][0].editable &&
                        can_expand_call_expr(self, editor, row_i, editor.rows[i][0].text, false);
                    editor.row_can_expand[i] = expandable ? 1u : 0u;
                    const bool simple_expand =
                        (alg_widget_style_number(self, ALGUI_CODE_PARAM_EXPAND_STYLE, 0.0f, ALG_STYLE_ANY_STATE) < 0.5f);
                    editor.last_param_expand_simple = simple_expand;
                    editor.last_show_argument_names =
                        (alg_widget_style_number(self, "code-show-argument-names", 1.0f, ALG_STYLE_ANY_STATE) != 0.0f);
                    const float param_top_gap = simple_expand ? 2.0f : 4.0f;
                    const float param_bottom_gap = simple_expand ? 0.0f : 6.0f;
                    const float top_y = editor.content_bottom + param_top_gap;
                    const float left_x = simple_expand
                        ? (static_cast<float>(editor.indents[i] + 2) * kIndent)
                        : (static_cast<float>(editor.indents[i]) * kIndent + 18.0f);
                    ExpandedParamTable tbl;
                    if (expandable && resolve_param_table(self, editor, row_i, tbl, left_x, top_y)) {
                        std::set<ParamPath> valid_paths;
                        collect_valid_expanded_paths(tbl, valid_paths);
                        editor.expanded_param_paths[row_i] = std::move(valid_paths);
                        editor.content_bottom += param_top_gap + tbl.total_h + param_bottom_gap;
                        editor.source_width = std::max(editor.source_width, tbl.subtree_right_x + 16.0f);
                        editor.param_tables.emplace(row_i, std::move(tbl));
                    } else {
                        editor.expanded_param_paths.erase(row_i);
                    }
                }
            }
        }
    }
    if (editor.source_mode && top_wide_n > 0) {
        for (int k = 0; k < top_wide_n; ++k) {
            auto& c0 = editor.rows[top_wide[k].row][0];
            if (c0.width_gen != editor.metrics.generation) {
                const float exact_w = cached_table_text_width(self, editor, c0.text);
                c0.cached_width = exact_w;
                c0.width_gen = editor.metrics.generation;
                editor.source_width = std::max(editor.source_width, top_wide[k].base_prefix + exact_w);
            }
        }
    }
}

float gutter(const alg_rect& body) {
    return std::min(46.0f, body.w * 0.4f);
}

float source_code_lead(const CodeEditor& editor, const alg_rect& body) {
    const float post_gap = editor.fold_gutter > 0.0f ? 8.0f : 22.0f;
    return std::min(22.0f + post_gap, body.w * 0.4f) + editor.number_gutter + editor.fold_gutter;
}

float scroll_bottom_overscroll(alg_widget self, const CodeEditor& editor, float view_h) {
    if (!editor.source_mode || editor.visible.empty() || editor.slot_tops.empty() || view_h <= 1.0f) {
        return 0.0f;
    }
    if (alg_widget_style_number(self, "code-scroll-beyond-last-line", 1.0f, ALG_STYLE_ANY_STATE) <= 0.0f) {
        return 0.0f;
    }
    const float last_top = editor.slot_tops.back();
    const float last_h = std::max(editor.metrics.stmt_row_h, editor.content_bottom - last_top);
    const float keep_top = std::max(editor.metrics.stmt_row_h * 1.5f, 28.0f);
    const float max_safe = std::max(0.0f, view_h - last_h - keep_top);
    return std::min(view_h * 0.72f, max_safe);
}

void sync_view(alg_widget self, CodeEditor& editor, const alg_rect& body) {
    const int32_t want_undo_kb = std::clamp(
        static_cast<int32_t>(std::lround(
            alg_widget_style_number(self, "code-undo-memory-kb", 4096.0f, ALG_STYLE_ANY_STATE))),
        0, 65536);
    editor.history.set_budget(want_undo_kb);
    const float want_lead = std::clamp(
        alg_widget_style_number(self, "code-statement-lead", kStatementLead, ALG_STYLE_ANY_STATE),
        0.0f, 32.0f);
    if (std::fabs(want_lead - editor.statement_lead) > 0.01f) {
        editor.statement_lead = want_lead;
        editor.layout_dirty = true;
    }
    rebuild(self, editor);
    vp_style(self, editor.viewport);
    editor.viewport.step = editor.source_mode ? (editor.metrics.stmt_row_h + editor.statement_lead) : editor.metrics.non_source_row_h;
    auto& vp = editor.viewport;
    float width = body.w, height = body.h;
    float content_width = body.w;
    float scroll_content_h = editor.content_bottom;
    if (editor.source_mode) {
        int digits = 3;
        for (int n = editor.max_line_number; n >= 1000; n /= 10) ++digits;
        editor.number_gutter = style_on(self, ALGUI_STYLE_CODE_SHOW_LINE_NUMBERS, false)
            ? std::ceil(static_cast<float>(digits) * editor.metrics.number_char_width + 12.0f) : 0.0f;
        editor.fold_gutter = style_on(self, ALGUI_STYLE_CODE_SHOW_FOLDS, false) ? 16.0f : 0.0f;
        content_width = source_code_lead(editor, body) + editor.source_width;
        // Reserving one track can expose overflow on the other axis.
        const float vbar = vp.visible(true) ? vp.zone_reach(true) : 0;
        const float hbar = vp.visible(false) ? vp.zone_reach(false) : 0;
        scroll_content_h = editor.content_bottom + scroll_bottom_overscroll(self, editor, height);
        if (scroll_content_h > height + 0.5f) width = std::max(0.0f, body.w - vbar);
        if (content_width > width + 0.5f) {
            height = std::max(0.0f, body.h - hbar);
            scroll_content_h = editor.content_bottom + scroll_bottom_overscroll(self, editor, height);
        }
        if (scroll_content_h > height + 0.5f) width = std::max(0.0f, body.w - vbar);
    }
    vp.set_view(width, height);
    vp.set_content(content_width, scroll_content_h);
    vp.clamp();
}

alg_rect row_rect(CodeEditor& editor, const alg_rect& body, int slot) {
    const float inset = editor.viewport.needs_v() ? editor.viewport.zone_reach(true) : 0;
    const float left = editor.source_mode ? source_code_lead(editor, body) : gutter(body);
    const bool at_end = slot < 0 || slot >= static_cast<int>(editor.visible.size());
    const bool table = !at_end && editor.source_mode &&
        editor.declarations[static_cast<size_t>(editor.visible[static_cast<size_t>(slot)])].kind != Declaration::None;
    const float top = at_end ? editor.content_bottom : editor.slot_tops[static_cast<size_t>(slot)];
    const float width = editor.source_mode ? std::max(editor.viewport.content_w, editor.viewport.view_w) :
                                             body.w - inset;
    return {body.x + left - editor.viewport.x, body.y + top - editor.viewport.y,
            std::max(0.0f, width - left), table ? editor.metrics.table_row_h :
                editor.source_mode ? editor.metrics.stmt_row_h : editor.metrics.non_source_row_h};
}

alg_rect cell_rect(CodeEditor& editor, const alg_rect& body, int row, int col) {
    auto rect = row_rect(editor, body, editor.slots[static_cast<size_t>(row)]);
    const auto& cells = editor.rows[static_cast<size_t>(row)];
    if (is_group_row(editor, row)) {
        const auto& cell = cells[static_cast<size_t>(col)];
        if (cell.span_rows <= 0) return cell_rect(editor, body, row + cell.span_rows, col + cell.span_cols);
        const auto& edges = editor.groups[static_cast<size_t>(cells[0].group)].edges;
        const float left = static_cast<float>(rect.w * edges[static_cast<size_t>(col)] / edges.back());
        const float right = static_cast<float>(rect.w * edges[static_cast<size_t>(col + cell.span_cols)] / edges.back());
        if (cell.span_rows > 1) {
            const auto first = std::lower_bound(editor.visible.begin(), editor.visible.end(), row);
            const auto end = std::lower_bound(first, editor.visible.end(), row + cell.span_rows);
            rect = row_rect(editor, body, static_cast<int>(first - editor.visible.begin()));
            rect.h *= static_cast<float>(end - first);
        }
        rect.x += left;
        rect.w = right - left;
        return rect;
    }
    if (editor.source_mode && editor.declarations[static_cast<size_t>(row)].kind != Declaration::None) {
        const auto& data = editor.declarations[static_cast<size_t>(row)];
        const auto& w = editor.table_widths[static_cast<size_t>(data.table)];
        const Declaration eff_kind = decl_effective_kind(data.kind, data.host_kind);
        int first = col, end = col + 1;
        decl_cell_visual_span(eff_kind, col, first, end);
        for (int i = 0; i < first && i < 8; ++i) rect.x += w[static_cast<size_t>(i)];
        rect.w = 0;
        for (int i = first; i < end && i < 8; ++i) rect.w += w[static_cast<size_t>(i)];
        return rect;
    }
    float total = 0, prefix = 0;
    for (size_t i = 0; i < cells.size(); ++i) {
        total += cells[i].weight;
        if (i < static_cast<size_t>(col)) prefix += cells[i].weight;
    }
    rect.x += rect.w * prefix / total;
    rect.w *= cells[static_cast<size_t>(col)].weight / total;
    if (col == 0) {
        const float depth = static_cast<float>(editor.indents[static_cast<size_t>(row)]) * kIndent;
        const float inset = std::min(rect.w * (editor.source_mode ? 1.0f : 0.75f), depth);
        rect.x += inset;
        rect.w -= inset;
    }
    return rect;
}

StatementAnchor statement_anchor(alg_widget self, CodeEditor& editor, const alg_rect& body, int row) {
    const auto bounds = row_rect(editor, body, editor.slots[static_cast<size_t>(row)]);
    const auto* cell = cell_at(editor, row, 0);
    const float x = (cell ? cell_rect(editor, body, row, 0).x : bounds.x) + (editor.source_mode ? 0 : kPadding);
    float ink_x = x;
    if (cell) {
        const auto leading = cell->text.find_first_not_of(' ');
        if (leading != 0 && leading != std::string::npos) {
            const size_t bytes[] = {0, leading};
            float positions[2]{};
            if (algui_edit_line_positions(self, cell->text, bytes, 2, positions))
                ink_x += positions[1];
        }
    }
    return {x, ink_x, bounds.y, std::floor(bounds.y + bounds.h * 0.5f)};
}

bool fold_badge_rect(alg_widget self, CodeEditor& editor,
                     const alg_rect& body, int row, const alg_rect& bounds,
                     alg_rect& out_pill, std::string* out_label) {
    const int hidden_n = static_cast<size_t>(row) < editor.folded_counts.size()
        ? editor.folded_counts[static_cast<size_t>(row)] : 0;
    if (hidden_n <= 0) return false;
    const auto data = editor.source_mode ? editor.declarations[static_cast<size_t>(row)] : DeclarationRow{};
    float badge_x = bounds.x + 8.0f;
    if (data.kind != Declaration::None) {
        badge_x = bounds.x + declaration_table_width(editor, row) + 10.0f;
    } else if (!editor.rows[static_cast<size_t>(row)].empty()) {
        const auto cr = cell_rect(editor, body, row, 0);
        badge_x = cr.x + cell_padding(editor, row) +
                  table_text_width(self, editor.rows[static_cast<size_t>(row)][0].text) + 12.0f;
    }
    const std::string label = "… (" + std::to_string(hidden_n) + " 行)";
    const float w = std::max(54.0f, table_text_width(self, label) + 12.0f);
    out_pill = alg_rect{badge_x, bounds.y + 1.0f, w, std::max(12.0f, bounds.h - 2.0f)};
    if (out_label) *out_label = label;
    return true;
}

float compute_input_scroll_x(alg_widget self, alg_widget input, std::string_view text_sv, float padding) {
    if (!input || text_sv.empty()) return 0.0f;
    alg_rect cr{};
    if (!algui_edit_box_caret_rect(input, &cr)) return 0.0f;
    std::vector<size_t> breaks;
    std::vector<float> pos;
    if (!measure_grapheme_xs(self, text_sv, breaks, pos)) return 0.0f;
    const int32_t c = std::clamp(algui_edit_box_caret(input), 0, static_cast<int32_t>(pos.size()) - 1);
    return std::max(0.0f, (padding + pos[static_cast<size_t>(c)]) - cr.x);
}

void reveal_row(CodeEditor& editor, int row) {
    if (row < 0 || row >= static_cast<int>(editor.rows.size())) return;
    bool changed = false;
    for (auto& flow : editor.flows) {
        if (flow.folded && row > flow.first && row <= flow.last) {
            flow.folded = false;
            changed = true;
        }
        if (flow.else_folded && flow.otherwise >= 0 && row >= flow.otherwise && row <= flow.last) {
            flow.else_folded = false;
            changed = true;
        }
    }
    if (editor.source_mode) {
        for (int r = 0; r < static_cast<int>(editor.declarations.size()); ++r) {
            if (editor.declarations[static_cast<size_t>(r)].kind == Declaration::Sub &&
                editor.declarations[static_cast<size_t>(r)].sub_folded) {
                const int end = sub_body_end(editor, r);
                if (row > r && row <= end) {
                    editor.declarations[static_cast<size_t>(r)].sub_folded = false;
                    changed = true;
                }
            }
        }
    }
    if (changed) editor.layout_dirty = true;
}

void scroll_row_into_view(alg_widget self, CodeEditor& editor, int row) {
    if (row < 0 || row >= static_cast<int>(editor.rows.size())) return;
    reveal_row(editor, row);
    const alg_rect body = alg_widget_get_bounds(self);
    sync_view(self, editor, body);
    const int slot = editor.slots[static_cast<size_t>(row)];
    if (slot < 0) return;
    const auto bounds = row_rect(editor, body, slot);
    const float head_extra = (editor.source_mode && editor.declarations[static_cast<size_t>(row)].heading)
        ? editor.metrics.table_row_h : 0.0f;
    const float top = bounds.y - head_extra;
    const float bottom = bounds.y + bounds.h;
    auto& vp = editor.viewport;
    const bool overscroll_on = editor.source_mode &&
        alg_widget_style_number(self, "code-scroll-beyond-last-line", 1.0f, ALG_STYLE_ANY_STATE) > 0.0f;
    const float bottom_pad = (overscroll_on && vp.view_h > editor.metrics.stmt_row_h * 6.0f)
        ? std::min(vp.view_h * 0.18f, editor.metrics.stmt_row_h * 3.0f) : 0.0f;
    if (top < body.y) vp.y -= (body.y - top);
    else if (bottom > body.y + vp.view_h) vp.y += (bottom - (body.y + vp.view_h)) + bottom_pad;
    vp.clamp();
    alg_widget_invalidate(self);
}

int pick_editable_col(const CodeEditor& editor, int row, int preferred, bool skip_flags) {
    if (row < 0 || row >= static_cast<int>(editor.rows.size())) return -1;
    const auto& cells = editor.rows[static_cast<size_t>(row)];
    const auto kind = editor.source_mode ? editor.declarations[static_cast<size_t>(row)].kind : Declaration::None;
    const auto ok = [&](int c) {
        if (c < 0 || c >= static_cast<int>(cells.size())) return false;
        if (!cells[static_cast<size_t>(c)].editable) return false;
        if (skip_flags && editor.source_mode && is_flag_cell_kind(kind, c)) return false;
        return true;
    };
    if (ok(preferred)) return preferred;
    for (int c = 0; c < static_cast<int>(cells.size()); ++c) {
        if (ok(c)) return c;
    }
    if (skip_flags) {
        for (int c = 0; c < static_cast<int>(cells.size()); ++c) {
            if (cells[static_cast<size_t>(c)].editable) return c;
        }
    }
    return -1;
}

int step_visible_row(const CodeEditor& editor, int row, int delta) {
    if (editor.visible.empty()) return -1;
    int slot = (row >= 0 && row < static_cast<int>(editor.slots.size()))
        ? editor.slots[static_cast<size_t>(row)] : -1;
    if (slot < 0) slot = delta >= 0 ? 0 : static_cast<int>(editor.visible.size()) - 1;
    else slot = std::clamp(slot + delta, 0, static_cast<int>(editor.visible.size()) - 1);
    return editor.visible[static_cast<size_t>(slot)];
}

int row_at_local_y(const CodeEditor& editor, float local_y) {
    if (editor.visible.empty() || editor.slot_tops.empty()) return -1;
    bool on_heading = false;
    int slot = hit_slot_or_heading(editor, local_y, on_heading);
    slot = std::clamp(slot, 0, static_cast<int>(editor.visible.size()) - 1);
    return editor.visible[static_cast<size_t>(slot)];
}

void select_all_rows(alg_widget self, CodeEditor& editor) {
    if (editor.row >= 0 || editor.editing_param) finish(self, editor, true, false);
    if (editor.rows.empty()) return;
    reset_drag_state(editor);
    const int last = static_cast<int>(editor.rows.size()) - 1;
    set_single_row_range(editor, 0, last);
    editor.selection.all = true;
    if (editor.active_row < 0) editor.active_row = 0;
    editor.active_col = 0;
    alg_widget_set_focus(self);
    alg_widget_invalidate(self);
}

bool select_block_or_sub_at(alg_widget self, CodeEditor& editor, int row) {
    if (row < 0 || row >= static_cast<int>(editor.rows.size())) return false;
    if (editor.row >= 0 || editor.editing_param) finish(self, editor, true, false);
    int lo = row, hi = row;
    if (editor.source_mode && static_cast<size_t>(row) < editor.declarations.size()) {
        if (editor.declarations[static_cast<size_t>(row)].kind == Declaration::Sub) {
            hi = std::max(row, sub_body_end(editor, row));
        } else {
            for (const auto& f : editor.flows) {
                if (f.first == row && f.last > hi) hi = f.last;
            }
        }
    }
    set_single_row_range(editor, lo, hi);
    editor.active_row = lo;
    editor.active_col = 0;
    alg_widget_set_focus(self);
    alg_widget_invalidate(self);
    return true;
}

int hit_slot_or_heading(const CodeEditor& editor, float local_y, bool& out_on_heading) {
    out_on_heading = false;
    if (editor.visible.empty() || editor.slot_tops.empty()) return -1;
    const float doc_y = local_y + editor.viewport.y;
    const int raw_slot = slot_at_doc_y(editor, doc_y);
    if (editor.source_mode) {
        const int next_slot = raw_slot + 1;
        if (next_slot >= 0 && next_slot < static_cast<int>(editor.visible.size())) {
            const int next_row = editor.visible[static_cast<size_t>(next_slot)];
            if (static_cast<size_t>(next_row) < editor.declarations.size() &&
                editor.declarations[static_cast<size_t>(next_row)].heading) {
                const float head_top = editor.slot_tops[static_cast<size_t>(next_slot)] - editor.metrics.table_row_h;
                if (doc_y >= head_top && doc_y < editor.slot_tops[static_cast<size_t>(next_slot)]) {
                    out_on_heading = true;
                    return next_slot;
                }
            }
        }
    }
    return raw_slot;
}

void dismiss_hover(alg_widget self, CodeEditor& editor) {
    editor.hover_pending = false;
    editor.hover_dwell_ms = 0.0f;
    if (editor.hover_active) {
        editor.hover_active = false;
        editor.hover_active_row = -1;
        editor.hover_active_col = -1;
        editor.hover_active_heading = 0;
        editor.hover_active_tag.clear();
        if (editor.hover_cb) {
            algui_code_hover_info hi{};
            hi.struct_size = sizeof(hi);
            hi.active = 0;
            hi.row = -1;
            hi.column = -1;
            hi.byte_offset = -1;
            editor.hover_cb(self, &hi, editor.hover_user);
        }
    }
}

bool code_editor_hit_test_local(alg_widget self, CodeEditor& editor, const alg_rect& body,
                                float local_x, float local_y, algui_code_hover_info& out) {
    out = {};
    out.struct_size = sizeof(out);
    out.active = 1;
    out.row = -1;
    out.column = -1;
    out.byte_offset = -1;
    if (!editor.source_mode || editor.visible.empty()) return false;
    auto& vp = editor.viewport;
    if (local_x < 0.0f || local_y < 0.0f || local_x >= vp.view_w || local_y >= vp.view_h) return false;
    const float fixed = 22.0f + editor.number_gutter + editor.fold_gutter;
    if (local_x < 22.0f) {
        bool on_heading_g = false;
        const int slot_g = hit_slot_or_heading(editor, local_y, on_heading_g);
        if (!on_heading_g && slot_g >= 0 && slot_g < static_cast<int>(editor.visible.size())) {
            const int r_g = editor.visible[static_cast<size_t>(slot_g)];
            const uint32_t fl_g = static_cast<size_t>(r_g) < editor.row_flags.size()
                ? editor.row_flags[static_cast<size_t>(r_g)] : 0u;
            if (fl_g & (ALGUI_CODE_ROW_ERROR | ALGUI_CODE_ROW_WARNING)) {
                const alg_rect gb = row_rect(editor, body, slot_g);
                if (body.y + local_y >= gb.y && body.y + local_y < gb.y + gb.h) {
                    out.row = r_g;
                    out.column = -1;
                    out.on_heading = 3; // 3 = 左侧装订栏诊断徽标
                    out.byte_offset = -1;
                    out.anchor_rect = {body.x + 2.0f, gb.y, 18.0f, gb.h};
                    return true;
                }
            }
        }
        return false;
    }
    if (local_x < fixed) return false;

    bool on_heading = false;
    const int slot = hit_slot_or_heading(editor, local_y, on_heading);
    if (slot < 0 || slot >= static_cast<int>(editor.visible.size())) return false;
    const int row = editor.visible[static_cast<size_t>(slot)];
    const alg_rect bounds = row_rect(editor, body, slot);
    const float px = body.x + local_x;
    const float py = body.y + local_y;

    if (on_heading) {
        if (static_cast<size_t>(row) >= editor.declarations.size()) return false;
        const auto& data = editor.declarations[static_cast<size_t>(row)];
        if (!data.heading || data.kind == Declaration::None || data.table < 0 ||
            static_cast<size_t>(data.table) >= editor.table_widths.size()) return false;
        const auto& widths = editor.table_widths[static_cast<size_t>(data.table)];
        const Declaration eff_kind = decl_effective_kind(data.kind, data.host_kind);
        const auto* labels = declaration_titles(eff_kind);
        const float th = editor.metrics.table_row_h;
        float x = bounds.x;
        if (dll_span_row(eff_kind)) {
            const float w = declaration_table_width(editor, row);
            if (px >= x && px < x + w) {
                out.row = row;
                out.column = 0;
                out.on_heading = 1;
                out.anchor_rect = {x, bounds.y - th, w, th};
                if (labels && labels[0]) std::snprintf(out.heading_utf8, sizeof(out.heading_utf8), "%s", labels[0]);
                return true;
            }
            return false;
        }
        int hs0[8]{}, hs1[8]{};
        const int count = decl_header_visual_spans(eff_kind, hs0, hs1);
        for (int i = 0; i < count; ++i) {
            float w = 0.0f;
            for (int s = hs0[i]; s < hs1[i] && s < 8; ++s) w += widths[static_cast<size_t>(s)];
            if (px >= x && px < x + w) {
                out.row = row;
                out.column = i;
                out.on_heading = 1;
                out.anchor_rect = {x, bounds.y - th, w, th};
                if (labels && labels[i]) std::snprintf(out.heading_utf8, sizeof(out.heading_utf8), "%s", labels[i]);
                return true;
            }
            x += w;
        }
        return false;
    }

    if (py >= bounds.y + bounds.h) {
        if (const auto pt = editor.param_tables.find(row); pt != editor.param_tables.end()) {
            std::string p_callee;
            int p_idx = -1;
            int p_col = -1;
            alg_rect p_rect{};
            if (hit_test_param_hover_node(editor, body, pt->second, px, py,
                                          p_callee, p_idx, p_col, p_rect)) {
                out.row = row;
                out.column = p_idx;
                out.on_heading = 2; // 2 = 展开参数表行（heading_utf8 携带 callee，column 为参数序号）
                out.byte_offset = p_col;
                out.anchor_rect = p_rect;
                std::snprintf(out.heading_utf8, sizeof(out.heading_utf8), "%s", p_callee.c_str());
                return true;
            }
        }
        return false;
    }
    if (py < bounds.y) return false;
    if (static_cast<size_t>(row) >= editor.declarations.size()) return false;
    const auto& data = editor.declarations[static_cast<size_t>(row)];
    const auto& cells = editor.rows[static_cast<size_t>(row)];

    if (data.kind != Declaration::None) {
        const float tw = declaration_table_width(editor, row);
        if (px < bounds.x || px >= bounds.x + tw) return false;
        for (int c = 0; c < static_cast<int>(cells.size()); ++c) {
            const alg_rect cr = cell_rect(editor, body, row, c);
            if (px >= cr.x && px < cr.x + cr.w) {
                out.row = row;
                out.column = c;
                out.on_heading = 0;
                out.byte_offset = -1;
                out.anchor_rect = cr;
                return true;
            }
        }
        return false;
    }

    // 语句行：命中字形盒内返回精确字节偏移；若该行带有编译错误/警告，悬停空白处也命中行以便弹出诊断详情
    const uint32_t stmt_rflags = static_cast<size_t>(row) < editor.row_flags.size()
        ? editor.row_flags[static_cast<size_t>(row)] : 0u;
    const bool has_row_diag = (stmt_rflags & (ALGUI_CODE_ROW_ERROR | ALGUI_CODE_ROW_WARNING)) != 0u;
    if (cells.empty()) return false;
    const char* live_raw = (editor.row == row && editor.column == 0 && !editor.editing_param && editor.input.widget)
        ? alg_widget_get_text(editor.input.widget) : nullptr;
    const std::string_view text = live_raw ? std::string_view(live_raw) : std::string_view(cells[0].text);
    const alg_rect cr = cell_rect(editor, body, row, 0);
    if (text.empty()) {
        if (!has_row_diag) return false;
        out.row = row;
        out.column = 0;
        out.on_heading = 0;
        out.byte_offset = -1;
        out.anchor_rect = {std::max(cr.x, px - 4.0f), bounds.y, 16.0f, bounds.h};
        return true;
    }
    const float pad = cell_padding(editor, row);
    const float scroll_x = (editor.row == row && editor.column == 0 && !editor.editing_param && editor.input.widget)
        ? compute_input_scroll_x(self, editor.input.widget, text, pad) : 0.0f;
    const float tx = cr.x + pad - scroll_x;
    std::vector<size_t> breaks;
    std::vector<float> pos;
    if (!measure_grapheme_xs(self, text, breaks, pos) || breaks.size() < 2) return false;
    const float rel_x = px - tx;
    if (rel_x < -1.0f || rel_x >= pos.back() + 2.0f) {
        if (!has_row_diag) return false;
        out.row = row;
        out.column = 0;
        out.on_heading = 0;
        out.byte_offset = -1;
        out.anchor_rect = {std::max(tx, std::min(px, tx + pos.back())), bounds.y, 16.0f, bounds.h};
        return true;
    }
    size_t idx = 0;
    const size_t n_clusters = breaks.size() - 1;
    while (idx + 1 < n_clusters && rel_x >= pos[idx + 1]) ++idx;
    const float gx0 = tx + pos[idx];
    const float gx1 = tx + pos[idx + 1];
    out.row = row;
    out.column = 0;
    out.on_heading = 0;
    out.byte_offset = static_cast<int32_t>(breaks[idx]);
    out.anchor_rect = {gx0, bounds.y, std::max(8.0f, gx1 - gx0), bounds.h};
    return true;
}

void clear_ctrl_link_hover(alg_widget self, CodeEditor& editor) {
    if (!editor.ctrl_link_active) return;
    editor.ctrl_link_active = false;
    editor.ctrl_link_row = -1;
    editor.ctrl_link_col = -1;
    editor.ctrl_link_byte = -1;
    editor.ctrl_link_rect = {};
    alg_widget_invalidate(self);
}

void update_ctrl_link_hover(alg_widget self, CodeEditor& editor, const alg_rect& body,
                            float local_x, float local_y, bool ctrl_only) {
    if (!ctrl_only || !editor.ctrl_click_cb || editor.drag.mode != DragMode::None || editor.viewport.dragging) {
        clear_ctrl_link_hover(self, editor);
        return;
    }
    algui_code_hover_info hi{};
    if (!code_editor_hit_test_local(self, editor, body, local_x, local_y, hi) || hi.on_heading != 0) {
        clear_ctrl_link_hover(self, editor);
        return;
    }
    if (editor.ctrl_probe_cb &&
        !editor.ctrl_probe_cb(self, hi.row, hi.column, hi.byte_offset, editor.ctrl_probe_user)) {
        clear_ctrl_link_hover(self, editor);
        return;
    }
    alg_rect link_r{};
    if (!compute_ctrl_link_rect(self, editor, body, hi, link_r)) {
        clear_ctrl_link_hover(self, editor);
        return;
    }
    const bool changed = !editor.ctrl_link_active ||
                         editor.ctrl_link_row != hi.row ||
                         editor.ctrl_link_col != hi.column ||
                         std::fabs(editor.ctrl_link_rect.x - link_r.x) > 0.5f ||
                         std::fabs(editor.ctrl_link_rect.w - link_r.w) > 0.5f;
    editor.ctrl_link_active = true;
    editor.ctrl_link_row = hi.row;
    editor.ctrl_link_col = hi.column;
    editor.ctrl_link_byte = hi.byte_offset;
    editor.ctrl_link_rect = link_r;
    if (changed) alg_widget_invalidate(self);
}

void arm_hover_at(alg_widget self, CodeEditor& editor, const alg_rect& body, float local_x, float local_y) {
    if (!editor.hover_cb || !editor.source_mode || editor.drag.mode != DragMode::None ||
        editor.drag.cross_row || editor.viewport.dragging) {
        dismiss_hover(self, editor);
        return;
    }
    (void)body;
    if ((editor.hover_active || editor.hover_pending) &&
        local_x == editor.hover_local_x && local_y == editor.hover_local_y) return;
    if (editor.hover_active) dismiss_hover(self, editor);
    // 移动事件只重置时钟；停止后才计算字符命中和语义。
    editor.hover_since = std::chrono::steady_clock::now();
    editor.hover_local_x = local_x;
    editor.hover_local_y = local_y;
    editor.hover_dwell_ms = 0.0f;
    editor.hover_pending = true;
    const float hover_target_ms = std::clamp(
        alg_widget_style_number(self, ALGUI_CODE_HOVER_DWELL_MS, 700.0f, ALG_STATE_NORMAL),
        50.0f, 5000.0f);
    alg_widget_request_frame(self, hover_target_ms);
}

void resolve_attr_host_cell(CodeEditor& editor, const alg_rect& body, int row, int col,
                            int& anchor_row, int& anchor_col, alg_rect& anchor_rect) {
    const auto& cells = editor.rows[static_cast<size_t>(row)];
    anchor_row = row + std::min(0, cells[static_cast<size_t>(col)].span_rows);
    anchor_col = col + std::min(0, cells[static_cast<size_t>(col)].span_cols);
    if (editor.source_mode &&
        editor.declarations[static_cast<size_t>(anchor_row)].kind == Declaration::Attribute &&
        editor.declarations[static_cast<size_t>(anchor_row)].host_kind != Declaration::None &&
        !cells[static_cast<size_t>(col)].editable) {
        int hr = anchor_row - 1;
        while (hr > 0 && editor.declarations[static_cast<size_t>(hr)].kind == Declaration::Attribute) {
            --hr;
        }
        if (hr >= 0 && static_cast<size_t>(anchor_col) < editor.rows[static_cast<size_t>(hr)].size()) {
            anchor_row = hr;
            anchor_rect = cell_rect(editor, body, anchor_row, anchor_col);
        }
    }
}

bool measure_grapheme_xs(alg_widget self, std::string_view text,
                         std::vector<size_t>& out_breaks, std::vector<float>& out_xs) {
    out_breaks = edit_offsets(text);
    out_xs.assign(out_breaks.size(), 0.0f);
    if (text.empty()) return false;
    return algui_edit_line_positions(self, text, out_breaks.data(), out_breaks.size(), out_xs.data());
}

} // namespace algui::code_editor
