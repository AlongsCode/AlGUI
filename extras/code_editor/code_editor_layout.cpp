#include "code_editor_internal.h"

#include "../base/edit_line.h"
#include "../shared/extras_util.h"

#include <cmath>
#include <cstring>

namespace algui::code_editor {

namespace {


constexpr const char* kAssemblyTitles[] = {"程序集名", "保 留", "保 留", "属性名", "属性值", "备 注"};
constexpr const char* kClassTitles[] = {"类名", "基 类", "公开", "属性名", "属性值", "备 注"};
constexpr const char* kAssemblyVarTitles[] = {"变量名", "类 型", "公开", "数组", "属性名", "属性值", "备 注"};
constexpr const char* kClassMemberVarTitles[] = {"私有成员名", "类 型", "保 留", "数组", "属性名", "属性值", "备 注"};
constexpr const char* kSubTitles[] = {"子程序名", "返回值类型", "公开", "属性名", "属性值", "备 注"};
constexpr const char* kClassMethodTitles[] = {"方法名", "返回值类型", "公开", "属性名", "属性值", "备 注"};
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

} // namespace

const char* const* declaration_titles(Declaration kind, bool in_class) {
    switch (kind) {
        case Declaration::Assembly:    return kAssemblyTitles;
        case Declaration::Class:       return kClassTitles;
        case Declaration::AssemblyVar: return in_class ? kClassMemberVarTitles : kAssemblyVarTitles;
        case Declaration::Sub:         return in_class ? kClassMethodTitles : kSubTitles;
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
        const auto* titles = declaration_titles(eff_kind, data.in_class);
        if (data.heading) {
            int hs0[8]{}, hs1[8]{};
            const int hcount = decl_header_visual_spans(eff_kind, hs0, hs1);
            for (int i = 0; i < hcount; ++i) {
                const int grow = (eff_kind == Declaration::DataType && i == col_index(DataTypeCol::Name)) ? 0 : -1;
                ensure_span_width(hs0[i], hs1[i], cached_table_text_width(self, editor, titles[i]) + 12.0f, grow);
            }
        }
        const bool is_attr_cont = (data.kind == Declaration::Attribute && data.host_kind != Declaration::None);
        const int attr_nc = decl_attr_name_cell(eff_kind);
        const int attr_vc = decl_attr_value_cell(eff_kind);
        for (size_t c = 0; c < cells.size(); ++c) {
            const int ci = static_cast<int>(c);
            if (is_attr_cont && ci != attr_nc && ci != attr_vc) continue;
            if (!is_attr_cont && is_flag_cell_kind(data.kind, ci, data.in_class)) continue;
            int s0 = 0, s1 = 1;
            decl_cell_visual_span(eff_kind, ci, s0, s1);
            const float pad = (assembly_row(eff_kind) && ci == col_index(ClassCol::BaseClass)) ? 24.0f : kDeclCellPad;
            const int grow = (eff_kind == Declaration::DataType && ci == col_index(DataTypeCol::Name)) ? 0 : -1;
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

bool is_flag_cell_kind(Declaration kind, int col, bool in_class) {
    switch (kind) {
        case Declaration::Class:       return col == col_index(ClassCol::Public);
        case Declaration::AssemblyVar: return !in_class && col == col_index(AssemblyVarCol::Public);
        case Declaration::Sub:         return col == col_index(SubCol::Public);
        case Declaration::Param:       return col == col_index(ParamCol::Flags);
        case Declaration::Local:       return col == col_index(LocalCol::Static);
        case Declaration::Global:      return col == col_index(GlobalCol::Public);
        case Declaration::DataType:    return col == col_index(DataTypeCol::Public);
        case Declaration::Member:      return col == col_index(MemberCol::ByRef);
        case Declaration::DllCmd:      return col == col_index(DllCmdCol::Public);
        case Declaration::DllParam:    return col == col_index(DllParamCol::ByRef) || col == col_index(DllParamCol::Array);
        case Declaration::Constant:    return col == col_index(ConstantCol::Public);
        case Declaration::Resource:    return col == col_index(ResourceCol::Public);
        default:                       return false;
    }
}

bool is_flag_cell(const CodeEditor& editor, int row, int col) {
    if (!editor.source_mode || row < 0 || static_cast<size_t>(row) >= editor.declarations.size()) return false;
    const auto& decl = editor.declarations[static_cast<size_t>(row)];
    return is_flag_cell_kind(decl.kind, col, decl.in_class);
}

int flag_sub_count(Declaration kind, int col) {
    return (kind == Declaration::Param && col == col_index(ParamCol::Flags)) ? col_index(ParamFlagSub::Count) : 1;
}

bool is_active_flag_cell(const CodeEditor& editor) {
    if (!editor.source_mode || editor.row >= 0 || editor.editing_param) return false;
    if (has_row_selection(editor)) return false;
    if (editor.active_row < 0 || editor.active_row >= static_cast<int>(editor.rows.size())) return false;
    if (!is_flag_cell(editor, editor.active_row, editor.active_col)) return false;
    const auto* cell = cell_at(editor, editor.active_row, editor.active_col);
    return cell && cell->editable;
}

int flag_sub_from_local_x(const CodeEditor& editor, int row, int col, float local_x) {
    if (!editor.source_mode || row < 0 || row >= static_cast<int>(editor.declarations.size())) return 0;
    const auto& data = editor.declarations[static_cast<size_t>(row)];
    if (data.kind == Declaration::Param && col == col_index(ParamCol::Flags) &&
        data.table >= 0 && static_cast<size_t>(data.table) < editor.table_widths.size() &&
        editor.table_widths[static_cast<size_t>(data.table)].size() >= 5) {
        const auto& widths = editor.table_widths[static_cast<size_t>(data.table)];
        const size_t base = static_cast<size_t>(col_index(ParamCol::Flags));
        if (local_x >= widths[base] + widths[base + 1]) return col_index(ParamFlagSub::Array);
        if (local_x >= widths[base]) return col_index(ParamFlagSub::Optional);
    }
    return col_index(ParamFlagSub::ByRef);
}

alg_rect flag_sub_rect(const CodeEditor& editor, const alg_rect& cell_bounds, int row, int col, int sub) {
    if (!editor.source_mode || row < 0 || row >= static_cast<int>(editor.declarations.size())) return cell_bounds;
    const auto& data = editor.declarations[static_cast<size_t>(row)];
    if (data.kind == Declaration::Param && col == col_index(ParamCol::Flags) &&
        data.table >= 0 && static_cast<size_t>(data.table) < editor.table_widths.size() &&
        editor.table_widths[static_cast<size_t>(data.table)].size() >= 5) {
        const auto& widths = editor.table_widths[static_cast<size_t>(data.table)];
        const size_t base = static_cast<size_t>(col_index(ParamCol::Flags));
        const int s = std::clamp(sub, 0, col_index(ParamFlagSub::Count) - 1);
        float sx = cell_bounds.x;
        if (s >= col_index(ParamFlagSub::Optional)) sx += widths[base];
        if (s >= col_index(ParamFlagSub::Array)) sx += widths[base + 1];
        return {sx, cell_bounds.y, widths[base + static_cast<size_t>(s)], cell_bounds.h};
    }
    return cell_bounds;
}

const char* single_flag_label(Declaration kind, int col) {
    if (kind == Declaration::Local && col == col_index(LocalCol::Static)) return "静态";
    if ((kind == Declaration::Member && col == col_index(MemberCol::ByRef)) ||
        (kind == Declaration::DllParam && col == col_index(DllParamCol::ByRef))) return "传址";
    if (kind == Declaration::DllParam && col == col_index(DllParamCol::Array)) return "数组";
    return "公开";
}

bool flag_sub_is_checked(const CodeEditor& editor, int row, int col, int sub) {
    const auto* cell = cell_at(editor, row, col);
    if (!cell || cell->text.empty() || !editor.source_mode) return false;
    const auto kind = editor.declarations[static_cast<size_t>(row)].kind;
    if (kind == Declaration::Param && col == col_index(ParamCol::Flags)) {
        const int s = std::clamp(sub, 0, col_index(ParamFlagSub::Count) - 1);
        if (s == col_index(ParamFlagSub::ByRef)) {
            return cell->text.find("参考") != std::string::npos || cell->text.find("传址") != std::string::npos;
        }
        if (s == col_index(ParamFlagSub::Optional)) return cell->text.find("可空") != std::string::npos;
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

bool measure_grapheme_xs(alg_widget self, std::string_view text,
                         std::vector<size_t>& out_breaks, std::vector<float>& out_xs) {
    out_breaks = edit_offsets(text);
    out_xs.assign(out_breaks.size(), 0.0f);
    if (text.empty()) return false;
    return algui_edit_line_positions(self, text, out_breaks.data(), out_breaks.size(), out_xs.data());
}

} // namespace algui::code_editor
