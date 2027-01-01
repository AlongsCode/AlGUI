#include "code_editor_internal.h"

#include "../base/edit_line.h"

#include <climits>
#include <cmath>
#include <cstring>
#include <iterator>

using namespace algui::code_editor;

int32_t ALG_CALL algui_code_editor_register_block(alg_widget widget, int32_t kind, const char* start,
                                                  const char* end, const char* branch, const char* fallback) {
    auto* editor = code_of(widget);
    if (!editor || !start || !*start || !end || !*end) return 0;
    SourceBlock rule{kind, start, end, branch ? branch : "", fallback ? fallback : ""};
    if (kind < ALGUI_CODE_BLOCK_IF || kind > ALGUI_CODE_BLOCK_SWITCH ||
        (kind == ALGUI_CODE_BLOCK_SWITCH) != !rule.branch.empty() ||
        (kind == ALGUI_CODE_BLOCK_LOOP && !rule.fallback.empty())) return 0;
    std::unordered_set<std::string_view> used{
        "版本", "支持库", "程序集", "类", "程序集变量", "子程序", "参数", "局部变量",
        "全局变量", "数据类型", "成员", "DLL命令", "DLL库", "DLL入口", "DLL参数",
        "常量", "图片资源", "声音资源", "属性"};
    for (const auto* name : {&rule.start, &rule.end, &rule.branch, &rule.fallback}) {
        if (name->empty()) continue;
        SourceRole role;
        if (name->find_first_of(".,() \r\n\t") != name->npos || name->find("（") != name->npos ||
            name->find("）") != name->npos || source_marker(*editor, *name, role) ||
            !used.insert(*name).second) return 0;
    }
    editor->source_blocks.push_back(std::move(rule));
    alg_widget_invalidate(widget);
    return 1;
}

void ALG_CALL algui_code_editor_set_readonly(alg_widget widget, int32_t readonly) {
    auto* editor = code_of(widget);
    if (!editor || editor->readonly == (readonly != 0)) return;
    if (editor->row >= 0 || editor->editing_param) finish(widget, *editor, true, false);
    editor->readonly = readonly != 0;
    if (editor->input.widget) algui_edit_box_set_readonly(editor->input.widget, readonly);
    reset_drag_state(*editor);
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_code_editor_readonly(alg_widget widget) {
    const auto* editor = code_of(widget);
    return editor && editor->readonly;
}

void ALG_CALL algui_code_editor_set_decl_insert_defaults(alg_widget widget, int32_t enable) {
    auto* editor = code_of(widget);
    if (!editor) return;
    editor->decl_insert_defaults = (enable != 0);
}

int32_t ALG_CALL algui_code_editor_decl_insert_defaults(alg_widget widget) {
    const auto* editor = code_of(widget);
    return (editor && editor->decl_insert_defaults) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_load_source(alg_widget widget, const char* utf8, int32_t* error_line) {
    if (error_line) *error_line = 0;
    auto* editor = code_of(widget);
    if (!editor || !utf8) return 0;
    SourceDocument parsed;
    int32_t line = 0;
    if (!parse_code_source(utf8, parsed, line, editor->source_blocks)) {
        if (error_line) *error_line = line;
        return 0;
    }
    editor->history.undo.clear();
    editor->history.redo.clear();
    editor->active_row = -1;
    editor->active_col = 0;
    editor->diag_focus_row = -1;
    editor->active_flag_sub = 0;
    editor->flag_toggled_on_press = false;
    editor->search_query.clear();
    editor->search_cur_row = -1;
    editor->search_cur_col = -1;
    editor->search_cur_byte_start = -1;
    editor->search_cur_byte_len = 0;
    editor->range_sel_row = -1;
    editor->range_sel_col = -1;
    editor->range_sel_byte_start = -1;
    editor->range_sel_byte_len = 0;
    clear_row_selection(*editor);
    reset_drag_state(*editor);
    clear_ctrl_link_hover(widget, *editor);
    editor->expanded_param_paths.clear();
    editor->param_tables.clear();
    editor->row_can_expand.clear();
    editor->hover_param_toggle_row = -1;
    editor->hover_param_toggle_path.clear();
    editor->active_param_row = -1;
    editor->active_param_path.clear();
    editor->editing_param = false;
    editor->viewport.x = 0.0f;
    editor->viewport.y = 0.0f;
    install_source(widget, editor, parsed);
    return 1;
}

int32_t ALG_CALL algui_code_editor_replace_source_undoable(alg_widget widget, const char* utf8,
                                                           int32_t* error_line) {
    if (error_line) *error_line = 0;
    auto* editor = code_of(widget);
    if (!editor || editor->readonly || !utf8) return 0;
    if (editor->row >= 0 || editor->editing_param) {
        finish(widget, *editor, true, false, false, false);
    }
    SourceDocument parsed;
    int32_t line = 0;
    if (!parse_code_source(utf8, parsed, line, editor->source_blocks)) {
        if (error_line) *error_line = line;
        return 0;
    }
    if (editor->source_mode) {
        push_undo_snapshot(*editor);
    }
    clear_row_selection(*editor);
    reset_drag_state(*editor);
    clear_ctrl_link_hover(widget, *editor);
    install_source(widget, editor, parsed);
    if (editor->change) {
        const int r = editor->active_row >= 0 ? editor->active_row : 0;
        const std::string txt = (!editor->rows.empty() && r < static_cast<int>(editor->rows.size()) &&
                                 !editor->rows[static_cast<size_t>(r)].empty())
            ? editor->rows[static_cast<size_t>(r)][0].text : std::string{};
        editor->change(widget, r, 0, txt.c_str(), editor->change_user);
    }
    if (editor->preview) editor->preview(widget, utf8, 0, editor->preview_user);
    return 1;
}

size_t ALG_CALL algui_code_editor_export_source(alg_widget widget, char* buffer, size_t capacity) {
    const auto* editor = code_of(widget);
    if (!editor || !editor->source_mode) return 0;
    const auto& text = cached_serialize_source(*editor);
    const size_t required = text.size() + 1;
    if (buffer && capacity >= required) std::memcpy(buffer, text.c_str(), required);
    return required;
}

int32_t ALG_CALL algui_code_editor_add_row(alg_widget widget) {
    auto* editor = code_of(widget);
    if (!editor || editor->source_mode) return -1;
    editor->rows.emplace_back();
    editor->indents.push_back(0);
    editor->row_flags.push_back(0);
    editor->layout_dirty = true;
    alg_widget_invalidate(widget);
    return static_cast<int32_t>(editor->rows.size() - 1);
}

int32_t ALG_CALL algui_code_editor_add_cell(alg_widget widget, int32_t row, const char* text,
    float width, alg_color background, int32_t editable) {
    auto* editor = code_of(widget);
    if (!editor || editor->source_mode || row < 0 || row >= static_cast<int>(editor->rows.size()) ||
        is_group_row(*editor, row) || !std::isfinite(width) || width <= 0 || width > 1000000 ||
        !text || std::strpbrk(text, "\r\n")) return -1;
    auto& cells = editor->rows[static_cast<size_t>(row)];
    cells.push_back({text, width, background, editable != 0, {}});
    alg_widget_invalidate(widget);
    return static_cast<int32_t>(cells.size() - 1);
}

int32_t ALG_CALL algui_code_editor_add_cell_group(alg_widget widget, int32_t rows, int32_t cols) {
    auto* editor = code_of(widget);
    if (!editor || editor->source_mode || rows <= 0 || cols <= 0 || rows > 1048576 / cols ||
        editor->rows.size() > static_cast<size_t>(INT32_MAX - rows)) return -1;
    const int first = static_cast<int>(editor->rows.size());
    try {
        CellGroup group;
        group.widths.assign(cols, 1);
        group.edges.resize(cols + 1);
        for (int c = 0; c <= cols; ++c) group.edges[c] = c;
        std::vector<Cell> cells(cols, Cell{"", 1, {}, true, {}});
        cells[0].group = static_cast<int>(editor->groups.size());
        std::vector<std::vector<Cell>> added(rows, cells);
        const size_t size = editor->rows.size() + rows;
        editor->rows.reserve(size);
        editor->indents.reserve(size);
        editor->groups.push_back(std::move(group));
        editor->rows.insert(editor->rows.end(), std::make_move_iterator(added.begin()),
                            std::make_move_iterator(added.end()));
        editor->indents.resize(size, 0);
        editor->row_flags.resize(size, 0);
    } catch (const std::bad_alloc&) {
        return -1;
    }
    editor->layout_dirty = true;
    alg_widget_invalidate(widget);
    return first;
}

int32_t ALG_CALL algui_code_editor_set_group_column_weight(alg_widget widget, int32_t row,
                                                         int32_t col, float weight) {
    auto* editor = code_of(widget);
    if (!editor || !cell_at(*editor, row, col) || !is_group_row(*editor, row) ||
        !std::isfinite(weight) || weight <= 0 || weight > 1000000) return 0;
    auto& group = editor->groups[editor->rows[row][0].group];
    double edge = group.edges[col];
    for (size_t c = col; c < group.widths.size(); ++c) {
        const double next = edge + (c == static_cast<size_t>(col) ? weight : group.widths[c]);
        if (next <= edge) return 0;
        edge = next;
    }
    group.widths[col] = weight;
    for (size_t c = col; c < group.widths.size(); ++c)
        group.edges[c + 1] = group.edges[c] + group.widths[c];
    alg_widget_invalidate(widget);
    return 1;
}

int32_t ALG_CALL algui_code_editor_merge_cells(alg_widget widget, int32_t row, int32_t col,
                                               int32_t rows, int32_t cols) {
    auto* editor = code_of(widget);
    if (!editor || !cell_at(*editor, row, col) || !is_group_row(*editor, row) ||
        rows <= 0 || cols <= 0 || (rows == 1 && cols == 1) ||
        rows > static_cast<int>(editor->rows.size()) - row ||
        cols > static_cast<int>(editor->rows[row].size()) - col) return 0;
    const int id = editor->rows[row][0].group;
    for (int r = row; r < row + rows; ++r) {
        if (!is_group_row(*editor, r) || editor->rows[r][0].group != id) return 0;
        for (int c = col; c < col + cols; ++c) {
            const auto& cell = editor->rows[r][c];
            if (cell.span_rows != 1 || cell.span_cols != 1) return 0;
            if ((r != row || c != col) && r == editor->row && c == editor->column) return 0;
        }
    }
    for (int r = row; r < row + rows; ++r) {
        for (int c = col; c < col + cols; ++c) {
            auto& cell = editor->rows[r][c];
            cell.span_rows = row - r;
            cell.span_cols = col - c;
        }
    }
    auto& anchor = editor->rows[row][col];
    anchor.span_rows = rows;
    anchor.span_cols = cols;
    alg_widget_invalidate(widget);
    return 1;
}

int32_t ALG_CALL algui_code_editor_unmerge_cells(alg_widget widget, int32_t row, int32_t col) {
    auto* editor = code_of(widget);
    const Cell* member = editor ? cell_at(*editor, row, col) : nullptr;
    if (!member || (member->span_rows == 1 && member->span_cols == 1)) return 0;
    row += std::min(0, member->span_rows);
    col += std::min(0, member->span_cols);
    const auto& anchor = editor->rows[row][col];
    const int end_row = row + anchor.span_rows, end_col = col + anchor.span_cols;
    for (int r = row; r < end_row; ++r) {
        for (int c = col; c < end_col; ++c) {
            editor->rows[r][c].span_rows = 1;
            editor->rows[r][c].span_cols = 1;
        }
    }
    alg_widget_invalidate(widget);
    return 1;
}

int32_t ALG_CALL algui_code_editor_set_cell(alg_widget widget, int32_t row, int32_t col,
                                           const char* text, int32_t editable) {
    auto* editor = code_of(widget);
    auto* cell = editor && !editor->source_mode ? cell_at(*editor, row, col) : nullptr;
    if (!cell || !text || std::strpbrk(text, "\r\n")) return 0;
    cell->text = text;
    cell->editable = editable != 0;
    cell->spans.clear();
    cell->width_gen = 0;
    if (row == editor->row && col == editor->column) {
        if (cell->editable) alg_widget_set_text(editor->input.widget, cell->text.c_str());
        else finish(widget, *editor, false, true);
    }
    alg_widget_invalidate(widget);
    return 1;
}

const char* ALG_CALL algui_code_editor_cell_text(alg_widget widget, int32_t row, int32_t col) {
    auto* editor = code_of(widget);
    auto* cell = editor ? cell_at(*editor, row, col) : nullptr;
    return cell ? cell->text.c_str() : nullptr;
}

void ALG_CALL algui_code_editor_set_cell_background(alg_widget widget, int32_t row,
    int32_t col, alg_color color) {
    auto* editor = code_of(widget);
    if (auto* cell = editor ? cell_at(*editor, row, col) : nullptr) {
        cell->background = color;
        alg_widget_invalidate(widget);
    }
}

void ALG_CALL algui_code_editor_set_words(alg_widget widget, int32_t functions,
    const char* const* words, int32_t count) {
    auto* editor = code_of(widget);
    if (!editor) return;
    if (functions == ALGUI_CODE_WORDS_MACROS) {
        std::unordered_set<std::string> next;
        for (int i = 0; words && i < count; ++i) {
            if (words[i] && words[i][0]) next.emplace(fold_ascii_lower(words[i]));
        }
        if (next == editor->defined_macros) return;
        editor->defined_macros = std::move(next);
        alg_widget_invalidate(widget);
        return;
    }
    auto& set = functions == ALGUI_CODE_WORDS_GLOBALS ? editor->project_globals :
                functions ? editor->functions : editor->keywords;
    set.clear();
    for (int i = 0; words && i < count; ++i) {
        if (words[i] && words[i][0]) set.emplace(words[i]);
    }
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_code_editor_set_condition_words(alg_widget widget, const char* if_true,
    const char* if_else) {
    if (auto* editor = code_of(widget)) {
        editor->if_true_word = if_true ? if_true : "";
        editor->if_else_word = if_else ? if_else : "";
    }
}

void ALG_CALL algui_code_editor_color_span(alg_widget widget, int32_t row, int32_t col,
    int32_t start, int32_t end, alg_color color) {
    auto* editor = code_of(widget);
    auto* cell = editor ? cell_at(*editor, row, col) : nullptr;
    if (!cell || start < 0 || end <= start || static_cast<size_t>(end) > cell->text.size()) return;
    cell->spans.push_back({static_cast<size_t>(start), static_cast<size_t>(end), color});
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_code_editor_set_palette(alg_widget widget, int32_t brackets,
    const alg_color* colors, int32_t count) {
    auto* editor = code_of(widget);
    if (!editor) return;
    auto& palette = brackets ? editor->palette.bracket_colors : editor->palette.flow_colors;
    if (colors && count > 0) {
        palette.assign(colors, colors + count);
        if (brackets) editor->palette.custom_bracket_palette = true;
    } else if (brackets) {
        palette.assign(std::begin(kBracketColors), std::end(kBracketColors));
        editor->palette.custom_bracket_palette = false;
    } else {
        palette.assign(std::begin(kFlowColors), std::end(kFlowColors));
    }
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_code_editor_add_flow(alg_widget widget, int32_t first, int32_t last,
    int32_t depth, int32_t dashed) {
    auto* editor = code_of(widget);
    if (!editor || first < 0 || last <= first || last >= static_cast<int>(editor->rows.size()) || depth < 0) return -1;
    editor->flows.push_back({first, last, depth, dashed != 0});
    editor->layout_dirty = true;
    alg_widget_invalidate(widget);
    return static_cast<int32_t>(editor->flows.size() - 1);
}

void ALG_CALL algui_code_editor_set_row_indent(alg_widget widget, int32_t row, int32_t level) {
    auto* editor = code_of(widget);
    if (!editor || row < 0 || row >= static_cast<int>(editor->indents.size()) || level < 0) return;
    editor->indents[static_cast<size_t>(row)] = level;
    if (editor->source_mode) editor->layout_dirty = true;
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_code_editor_add_loop(alg_widget widget, int32_t first, int32_t last,
    int32_t depth, int32_t dashed) {
    const int32_t id = algui_code_editor_add_flow(widget, first, last, depth, dashed);
    if (id >= 0) code_of(widget)->flows[static_cast<size_t>(id)].kind = FlowKind::Loop;
    return id;
}

int32_t ALG_CALL algui_code_editor_add_if_else(alg_widget widget, int32_t first, int32_t true_last,
    int32_t otherwise, int32_t last, int32_t continuation, int32_t depth) {
    const auto* editor = code_of(widget);
    if (!editor || first >= true_last || true_last >= otherwise || otherwise > last ||
        (continuation != -1 && (continuation <= last || continuation >= static_cast<int>(editor->rows.size())))) return -1;
    const int32_t id = algui_code_editor_add_flow(widget, first, last, depth, 1);
    if (id >= 0) {
        auto& flow = code_of(widget)->flows[static_cast<size_t>(id)];
        flow.kind = FlowKind::IfElse;
        flow.true_last = true_last;
        flow.otherwise = otherwise;
        flow.continuation = continuation;
    }
    return id;
}

void ALG_CALL algui_code_editor_set_flow_attachment(alg_widget widget, int32_t id,
    int32_t arrival, float start_y_offset, float end_y_offset) {
    auto* editor = code_of(widget);
    if (!editor || id < 0 || id >= static_cast<int>(editor->flows.size()) ||
        arrival < ALGUI_CODE_ARRIVAL_AUTO || arrival > ALGUI_CODE_ARRIVAL_TOP ||
        !std::isfinite(start_y_offset) || !std::isfinite(end_y_offset)) return;
    auto& flow = editor->flows[static_cast<size_t>(id)];
    flow.arrival = arrival;
    flow.start_y_offset = start_y_offset;
    flow.end_y_offset = end_y_offset;
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_code_editor_set_else_folded(alg_widget widget, int32_t id, int32_t folded) {
    auto* editor = code_of(widget);
    if (!editor || id < 0 || id >= static_cast<int>(editor->flows.size())) return;
    auto& flow = editor->flows[static_cast<size_t>(id)];
    if (flow.kind != FlowKind::IfElse) return;
    flow.else_folded = folded != 0;
    editor->layout_dirty = true;
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_code_editor_set_folded(alg_widget widget, int32_t flow, int32_t folded) {
    auto* editor = code_of(widget);
    if (!editor || flow < 0 || flow >= static_cast<int>(editor->flows.size())) return;
    auto& block = editor->flows[static_cast<size_t>(flow)];
    block.folded = folded != 0;
    editor->layout_dirty = true;
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_code_editor_on_change(alg_widget widget, algui_code_editor_change_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->change = fn;
        editor->change_user = user;
    }
}

void ALG_CALL algui_code_editor_on_source_preview(alg_widget widget, algui_code_editor_source_preview_fn fn,
                                                  void* user) {
    if (auto* editor = code_of(widget)) {
        editor->preview = fn;
        editor->preview_user = user;
    }
}

void ALG_CALL algui_code_editor_on_draw(alg_widget widget, algui_code_editor_draw_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->draw = fn;
        editor->draw_user = user;
        alg_widget_invalidate(widget);
    }
}

int32_t ALG_CALL algui_code_editor_flow_range(alg_widget widget, int32_t index,
    int32_t* first, int32_t* otherwise, int32_t* last) {
    const auto* editor = code_of(widget);
    if (!editor || index < 0 || static_cast<size_t>(index) >= editor->flows.size()) return 0;
    const auto& flow = editor->flows[static_cast<size_t>(index)];
    if (first) *first = flow.first;
    if (otherwise) *otherwise = flow.otherwise;
    if (last) *last = flow.last;
    return 1;
}

int32_t ALG_CALL algui_code_editor_row_count(alg_widget widget) {
    const auto* editor = code_of(widget);
    return editor ? static_cast<int32_t>(editor->rows.size()) : 0;
}

int32_t ALG_CALL algui_code_editor_row_decl_kind(alg_widget widget, int32_t row) {
    static_assert(static_cast<int32_t>(Declaration::None) == ALGUI_CODE_DECL_NONE);
    static_assert(static_cast<int32_t>(Declaration::Assembly) == ALGUI_CODE_DECL_ASSEMBLY);
    static_assert(static_cast<int32_t>(Declaration::Class) == ALGUI_CODE_DECL_CLASS);
    static_assert(static_cast<int32_t>(Declaration::AssemblyVar) == ALGUI_CODE_DECL_ASSEMBLY_VAR);
    static_assert(static_cast<int32_t>(Declaration::Sub) == ALGUI_CODE_DECL_SUB);
    static_assert(static_cast<int32_t>(Declaration::Param) == ALGUI_CODE_DECL_PARAM);
    static_assert(static_cast<int32_t>(Declaration::Local) == ALGUI_CODE_DECL_LOCAL);
    static_assert(static_cast<int32_t>(Declaration::Global) == ALGUI_CODE_DECL_GLOBAL);
    static_assert(static_cast<int32_t>(Declaration::DataType) == ALGUI_CODE_DECL_DATA_TYPE);
    static_assert(static_cast<int32_t>(Declaration::Member) == ALGUI_CODE_DECL_MEMBER);
    static_assert(static_cast<int32_t>(Declaration::DllCmd) == ALGUI_CODE_DECL_DLL_CMD);
    static_assert(static_cast<int32_t>(Declaration::DllLib) == ALGUI_CODE_DECL_DLL_LIB);
    static_assert(static_cast<int32_t>(Declaration::DllApi) == ALGUI_CODE_DECL_DLL_API);
    static_assert(static_cast<int32_t>(Declaration::DllParam) == ALGUI_CODE_DECL_DLL_PARAM);
    static_assert(static_cast<int32_t>(Declaration::Constant) == ALGUI_CODE_DECL_CONSTANT);
    static_assert(static_cast<int32_t>(Declaration::Resource) == ALGUI_CODE_DECL_RESOURCE);
    static_assert(static_cast<int32_t>(Declaration::Attribute) == ALGUI_CODE_DECL_ATTRIBUTE);
    const auto* editor = code_of(widget);
    if (!editor || !editor->source_mode || row < 0 ||
        static_cast<size_t>(row) >= editor->declarations.size()) {
        return ALGUI_CODE_DECL_NONE;
    }
    return static_cast<int32_t>(editor->declarations[static_cast<size_t>(row)].kind);
}

int32_t ALG_CALL algui_code_editor_active_cell(alg_widget widget, int32_t* out_row, int32_t* out_col) {
    const auto* editor = code_of(widget);
    if (!editor) return 0;
    const int r = editor->editing_param ? editor->active_param_row
                : (editor->row >= 0 ? editor->row : editor->active_row);
    const int c = editor->editing_param ? 0
                : (editor->row >= 0 ? editor->column : editor->active_col);
    if (out_row) *out_row = r;
    if (out_col) *out_col = c;
    return r >= 0 ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_focus_cell(alg_widget widget, int32_t row,
                                              int32_t column, int32_t start_edit) {
    auto* editor = code_of(widget);
    if (!editor || row < 0 || row >= static_cast<int32_t>(editor->rows.size())) return 0;
    if (editor->row >= 0 || editor->editing_param) finish(widget, *editor, true, false);
    if (start_edit != 0 && is_synthetic_blank_landing(*editor, row)) {
        return materialize_blank_landing(widget, *editor, row, true) ? 1 : 0;
    }
    focus_cell(widget, *editor, row, column, start_edit != 0, 1e6f, false);
    return 1;
}

void ALG_CALL algui_code_editor_set_search_highlight(
    alg_widget widget, const char* query_utf8, int32_t match_case, int32_t whole_word,
    int32_t cur_row, int32_t cur_col, int32_t cur_byte_start, int32_t cur_byte_len) {
    auto* editor = code_of(widget);
    if (!editor) return;
    if (!query_utf8 || !query_utf8[0]) {
        editor->search_query.clear();
        editor->search_match_case = false;
        editor->search_whole_word = false;
        editor->search_cur_row = -1;
        editor->search_cur_col = -1;
        editor->search_cur_byte_start = -1;
        editor->search_cur_byte_len = 0;
    } else {
        editor->search_query = query_utf8;
        editor->search_match_case = (match_case != 0);
        editor->search_whole_word = (whole_word != 0);
        editor->search_cur_row = cur_row;
        editor->search_cur_col = cur_col;
        editor->search_cur_byte_start = cur_byte_start;
        editor->search_cur_byte_len = std::max<int32_t>(0, cur_byte_len);
    }
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_code_editor_select_cell_range(
    alg_widget widget, int32_t row, int32_t col, int32_t byte_start, int32_t byte_len) {
    auto* editor = code_of(widget);
    if (!editor || row < 0 || row >= static_cast<int32_t>(editor->rows.size())) return 0;
    const auto* cell = cell_at(*editor, row, col);
    if (!cell) return 0;

    const bool had_auto_tail = (!editor->editing_param && editor->row == row && editor->column == col &&
                                !editor->pending_auto_close_tail.empty());
    if (editor->row >= 0 || editor->editing_param) finish(widget, *editor, true, false);
    scroll_row_into_view(widget, *editor, row);

    const size_t txt_len = cell->text.size();
    const size_t bs = std::min<size_t>(txt_len, static_cast<size_t>(std::max<int32_t>(0, byte_start)));
    const size_t bl = std::min<size_t>(txt_len - bs, static_cast<size_t>(std::max<int32_t>(0, byte_len)));
    const size_t be = bs + bl;

    std::vector<size_t> breaks;
    std::vector<float> pos;
    const bool measured = measure_grapheme_xs(widget, cell->text, breaks, pos);
    const int32_t lo_cp = static_cast<int32_t>(
        std::lower_bound(breaks.begin(), breaks.end(), bs) - breaks.begin());
    const int32_t hi_cp = static_cast<int32_t>(
        std::lower_bound(breaks.begin(), breaks.end(), be) - breaks.begin());

    const alg_rect body = alg_widget_get_bounds(widget);
    sync_view(widget, *editor, body);
    const alg_rect rect = cell_rect(*editor, body, row, col);

    // 水平滚入视口，确保命中的子串位于可见区
    float sub_x0 = 0.0f;
    float sub_x1 = 0.0f;
    if (measured) {
        sub_x0 = pos[std::min<size_t>(static_cast<size_t>(lo_cp), pos.size() - 1)];
        sub_x1 = pos[std::min<size_t>(static_cast<size_t>(hi_cp), pos.size() - 1)];
        const float pad = cell_padding(*editor, row);
        const float left_edge = body.x + (editor->source_mode ? 22.0f + editor->number_gutter + editor->fold_gutter : 0.0f);
        const float right_edge = body.x + editor->viewport.view_w - 12.0f;
        const float abs_x0 = rect.x + pad + sub_x0;
        const float abs_x1 = rect.x + pad + sub_x1;
        if (abs_x1 > right_edge && right_edge > left_edge) {
            editor->viewport.x += (abs_x1 - right_edge) + 24.0f;
            editor->viewport.clamp();
        } else if (abs_x0 < left_edge) {
            editor->viewport.x = std::max(0.0f, editor->viewport.x - (left_edge - abs_x0) - 16.0f);
            editor->viewport.clamp();
        }
    }

    clear_row_selection(*editor);
    editor->active_row = row;
    editor->active_col = col;
    editor->active_flag_sub = 0;

    // 当查找栏等外部控件持有焦点时，只更新区间高亮，保留原焦点。
    alg_window win = alg_widget_window(widget);
    const alg_widget fw = win ? alg_window_focused_widget(win) : 0;
    const bool external_focus = (fw != 0 && fw != widget && fw != editor->input.widget);
    const bool can_inline_edit = !external_focus && !editor->readonly && cell->editable &&
                                 !(editor->source_mode && is_flag_cell(*editor, row, col));

    if (can_inline_edit) {
        const alg_rect fresh_rect = cell_rect(*editor, body, row, col);
        if (begin(widget, *editor, fresh_rect, row, col, sub_x1)) {
            algui_edit_box_set_selection(editor->input.widget, lo_cp, hi_cp);
            if (had_auto_tail) {
                const char* cur_txt = alg_widget_get_text(editor->input.widget);
                const std::string_view cur_sv = cur_txt ? cur_txt : "";
                if (be < cur_sv.size()) {
                    const std::string_view tail_after = cur_sv.substr(be);
                    size_t dlen = 0;
                    if (is_auto_close_delim_suffix(tail_after) &&
                        (is_auto_close_delim_prefix(tail_after, dlen) ||
                         tail_after.starts_with(",") || tail_after.starts_with("，"))) {
                        editor->pending_auto_close_tail.assign(tail_after.data(), tail_after.size());
                    }
                }
            }
            notify_caret_change(widget, *editor);
        }
    } else {
        editor->range_sel_row = row;
        editor->range_sel_col = col;
        editor->range_sel_byte_start = static_cast<int32_t>(bs);
        editor->range_sel_byte_len = static_cast<int32_t>(bl);
    }
    alg_widget_invalidate(widget);
    return 1;
}

int32_t ALG_CALL algui_code_editor_caret_rect(alg_widget widget, alg_rect* out_rect) {
    auto* editor = code_of(widget);
    if (!editor || !out_rect) return 0;
    const alg_rect body = alg_widget_get_bounds(widget);
    sync_view(widget, *editor, body);
    if ((editor->row >= 0 || editor->editing_param) && editor->input.widget) {
        const alg_rect ib = alg_widget_get_bounds(editor->input.widget);
        const char* raw = alg_widget_get_text(editor->input.widget);
        const std::string_view text = raw ? raw : "";
        const int32_t caret = std::max<int32_t>(0, algui_edit_box_caret(editor->input.widget));
        std::vector<size_t> breaks;
        std::vector<float> pos;
        float cx = 0.0f;
        if (measure_grapheme_xs(widget, text, breaks, pos)) {
            const size_t idx = std::min(static_cast<size_t>(caret), pos.size() - 1);
            cx = pos[idx];
        }
        float px = cell_padding(*editor, editor->row);
        if (editor->editing_param) {
            const auto pt = editor->param_tables.find(editor->active_param_row);
            px = (pt != editor->param_tables.end() && pt->second.simple_mode) ? 2.0f : 5.0f;
        }
        const float x = std::clamp(ib.x + px + cx, ib.x, ib.x + std::max(0.0f, ib.w));
        *out_rect = {x, ib.y, 1.0f, ib.h};
        return 1;
    }
    if (editor->active_row >= 0 && editor->active_row < static_cast<int>(editor->slots.size()) &&
        editor->slots[static_cast<size_t>(editor->active_row)] >= 0) {
        const int col = std::clamp(editor->active_col, 0,
            std::max(0, static_cast<int>(editor->rows[static_cast<size_t>(editor->active_row)].size()) - 1));
        const alg_rect r = cell_rect(*editor, body, editor->active_row, col);
        if (is_active_flag_cell(*editor)) {
            *out_rect = flag_caret_rect(*editor, r, editor->active_row, col, editor->active_flag_sub);
            return 1;
        }
        *out_rect = {r.x + cell_padding(*editor, editor->active_row), r.y, 1.0f, r.h};
        return 1;
    }
    return 0;
}

int32_t ALG_CALL algui_code_editor_active_caret_byte(alg_widget widget) {
    const auto* editor = code_of(widget);
    if (!editor || (!editor->editing_param && editor->row < 0) || !editor->input.widget) return -1;
    const char* raw = alg_widget_get_text(editor->input.widget);
    const std::string_view text = raw ? raw : "";
    const auto b = edit_offsets(text);
    const int32_t c = std::clamp(algui_edit_box_caret(editor->input.widget), 0, static_cast<int32_t>(b.size()) - 1);
    return static_cast<int32_t>(b[static_cast<size_t>(c)]);
}

const char* ALG_CALL algui_code_editor_active_text(alg_widget widget) {
    const auto* editor = code_of(widget);
    if (!editor || (!editor->editing_param && editor->row < 0) || !editor->input.widget) return nullptr;
    return alg_widget_get_text(editor->input.widget);
}

int32_t ALG_CALL algui_code_editor_set_active_text_ex(alg_widget widget, const char* text_utf8,
                                                      int32_t caret_byte) {
    auto* editor = code_of(widget);
    if (!editor || editor->readonly || !text_utf8) return 0;
    // 若用户点击补全弹框导致 editor.input.widget 刚失焦，先恢复该单元格或参数格的编辑态再写回
    if (!editor->editing_param && (editor->row < 0 || !editor->input.widget)) {
        if (editor->active_param_row >= 0 && !editor->active_param_path.empty() &&
            is_param_root_expanded(*editor, editor->active_param_row)) {
            begin_param_edit_path(widget, *editor, editor->active_param_row, editor->active_param_path, 1e6f);
        } else if (editor->active_row >= 0) {
            focus_cell(widget, *editor, editor->active_row, editor->active_col, true, 1e6f);
        }
    }
    if ((!editor->editing_param && editor->row < 0) || !editor->input.widget) return 0;
    alg_widget_set_text(editor->input.widget, text_utf8);
    if (editor->editing_param ||
        (editor->source_mode && editor->row >= 0 &&
         static_cast<size_t>(editor->row) < editor->declarations.size() &&
         editor->declarations[static_cast<size_t>(editor->row)].kind != Declaration::None)) {
        // 补全写回声明表或参数子表单元格时先扩宽列宽再设光标，避免横向滚动截断前缀
        sync_live_edit_layout(widget, *editor, false);
    }
    const size_t new_len = std::strlen(text_utf8);
    if (caret_byte < 0) {
        algui_edit_box_set_caret(editor->input.widget, algui_edit_box_length(editor->input.widget));
        editor->pending_auto_close_tail.clear();
    } else {
        const size_t pos = std::min<size_t>(static_cast<size_t>(caret_byte), new_len);
        set_edit_caret_byte(editor->input.widget, pos);
        const std::string_view full_sv(text_utf8, new_len);
        if (is_auto_close_tail_at(full_sv, pos)) {
            editor->pending_auto_close_tail.assign(text_utf8 + pos, new_len - pos);
        } else {
            editor->pending_auto_close_tail.clear();
        }
    }
    alg_widget_set_focus(editor->input.widget);
    alg_widget_invalidate(widget);
    if (editor->editing_param) {
        sync_param_draft_preview(widget, *editor, text_utf8, false);
    } else if (editor->source_mode && editor->preview) {
        const auto source = serialize_source(*editor, editor->row, editor->column, text_utf8);
        editor->preview(widget, source.c_str(), 0, editor->preview_user);
    }
    notify_caret_change(widget, *editor);
    return 1;
}

int32_t ALG_CALL algui_code_editor_set_active_text(alg_widget widget, const char* text_utf8) {
    return algui_code_editor_set_active_text_ex(widget, text_utf8, -1);
}

void ALG_CALL algui_code_editor_set_row_flags(alg_widget widget, int32_t row, uint32_t flags) {
    auto* editor = code_of(widget);
    if (!editor || row < 0 || row >= static_cast<int>(editor->rows.size())) return;
    if (editor->row_flags.size() < editor->rows.size())
        editor->row_flags.resize(editor->rows.size(), 0);
    editor->row_flags[static_cast<size_t>(row)] = flags;
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_code_editor_set_diag_focus(alg_widget widget, int32_t row) {
    CodeEditor* editor = code_of(widget);
    if (!editor) return;
    if (editor->diag_focus_row == row) return;
    editor->diag_focus_row = row;
    alg_widget_invalidate(widget);
}

uint32_t ALG_CALL algui_code_editor_row_flags(alg_widget widget, int32_t row) {
    const auto* editor = code_of(widget);
    if (!editor || row < 0 || static_cast<size_t>(row) >= editor->row_flags.size()) return 0;
    return editor->row_flags[static_cast<size_t>(row)];
}

int32_t ALG_CALL algui_code_editor_toggle_fold(alg_widget widget, int32_t row) {
    auto* editor = code_of(widget);
    if (!editor || row < 0 || row >= static_cast<int>(editor->rows.size())) return 0;
    if (editor->source_mode && row < static_cast<int>(editor->declarations.size()) &&
        editor->declarations[static_cast<size_t>(row)].kind == Declaration::Sub) {
        const int end = sub_body_end(*editor, row);
        if (end <= row) return 0;
        const bool next = !editor->declarations[static_cast<size_t>(row)].sub_folded;
        if (next && ((editor->row > row && editor->row <= end) ||
                     (editor->editing_param && editor->active_param_row > row && editor->active_param_row <= end))) {
            finish(widget, *editor, true, true);
        }
        editor->declarations[static_cast<size_t>(row)].sub_folded = next;
        editor->layout_dirty = true;
        alg_widget_invalidate(widget);
        return 1;
    }
    if (Flow* f = flow_at_head(*editor, row)) {
        if (f->last <= f->first) return 0;
        const bool next = !f->folded;
        if (next && ((editor->row > f->first && editor->row <= f->last) ||
                     (editor->editing_param && editor->active_param_row > f->first && editor->active_param_row <= f->last))) {
            finish(widget, *editor, true, true);
        }
        f->folded = next;
        editor->layout_dirty = true;
        alg_widget_invalidate(widget);
        return 1;
    }
    return 0;
}

void ALG_CALL algui_code_editor_fold_all(alg_widget widget, int32_t folded) {
    auto* editor = code_of(widget);
    if (!editor) return;
    const bool f = folded != 0;
    if (f && (editor->row >= 0 || editor->editing_param)) finish(widget, *editor, true, true);
    if (editor->source_mode) {
        for (int r = 0; r < static_cast<int>(editor->declarations.size()); ++r) {
            if (editor->declarations[static_cast<size_t>(r)].kind == Declaration::Sub &&
                sub_body_end(*editor, r) > r) {
                editor->declarations[static_cast<size_t>(r)].sub_folded = f;
            }
        }
    }
    for (auto& flow : editor->flows) {
        if (flow.last > flow.first) flow.folded = f;
    }
    editor->layout_dirty = true;
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_code_editor_scroll_to_row(alg_widget widget, int32_t row) {
    auto* editor = code_of(widget);
    if (!editor) return;
    scroll_row_into_view(widget, *editor, row);
}

int32_t ALG_CALL algui_code_editor_edit_state(alg_widget widget) {
    const auto* editor = code_of(widget);
    if (!editor) return 0;
    const auto input = (editor->row >= 0 || editor->editing_param) ? editor->input.widget : 0;
    int32_t start = 0, end = 0;
    if (input) algui_edit_box_selection(input, &start, &end);
    int32_t flags = (start != end || has_row_selection(*editor)) ? ALGUI_CODE_HAS_SELECTION : 0;
    if (input && start == end && !editor->pending_auto_close_tail.empty()) {
        const char* raw = alg_widget_get_text(input);
        const std::string_view cur = raw ? std::string_view(raw) : std::string_view{};
        const auto b = edit_offsets(cur);
        const size_t idx_c = std::min<size_t>(static_cast<size_t>(std::max(0, start)), b.size() - 1);
        const size_t caret = b[idx_c];
        if (caret > 0 && caret < cur.size() && cur.substr(caret) == editor->pending_auto_close_tail) {
            flags |= ALGUI_CODE_IN_AUTO_CLOSE_TAIL;
        }
    }
    if (!editor->readonly) {
        if ((input && algui_edit_box_can_undo(input)) || (editor->source_mode && !editor->history.undo.empty()))
            flags |= ALGUI_CODE_CAN_UNDO;
        if ((input && algui_edit_box_can_redo(input)) || (editor->source_mode && !editor->history.redo.empty()))
            flags |= ALGUI_CODE_CAN_REDO;
    }
    return flags;
}

int32_t ALG_CALL algui_code_editor_undo(alg_widget widget) {
    auto* editor = code_of(widget);
    if (!editor || editor->readonly) return 0;
    if ((editor->row >= 0 || editor->editing_param) && editor->input.widget && algui_edit_box_can_undo(editor->input.widget))
        return algui_edit_box_undo(editor->input.widget);
    return apply_history_step(widget, editor, editor->history.undo, editor->history.redo);
}

int32_t ALG_CALL algui_code_editor_redo(alg_widget widget) {
    auto* editor = code_of(widget);
    if (!editor || editor->readonly) return 0;
    if ((editor->row >= 0 || editor->editing_param) && editor->input.widget && algui_edit_box_can_redo(editor->input.widget))
        return algui_edit_box_redo(editor->input.widget);
    return apply_history_step(widget, editor, editor->history.redo, editor->history.undo);
}
