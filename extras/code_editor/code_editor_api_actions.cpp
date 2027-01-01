#include "code_editor_internal.h"

#include "../base/edit_line.h"
#include "../shared/abi_size.h"

#include <cstring>

using namespace algui::code_editor;

namespace {

void copy_utf8_field(char* dst, size_t cap, std::string_view src) {
    if (!dst || cap == 0) return;
    const size_t room = cap > 1 ? cap - 1 : 0;
    size_t n = std::min(src.size(), room);
    n = clamp_caret(src, n);
    if (n > 0) std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

bool readonly_code_action(int32_t action) {
    switch (action) {
        case ALGUI_CODE_ACT_FOLD_ENCLOSING:
        case ALGUI_CODE_ACT_UNFOLD_ENCLOSING:
        case ALGUI_CODE_ACT_PREV_SUB:
        case ALGUI_CODE_ACT_NEXT_SUB:
        case ALGUI_CODE_ACT_TOGGLE_BOOKMARK:
        case ALGUI_CODE_ACT_PREV_BOOKMARK:
        case ALGUI_CODE_ACT_NEXT_BOOKMARK:
        case ALGUI_CODE_ACT_TOGGLE_BREAKPOINT:
        case ALGUI_CODE_ACT_CLEAR_ALL_BREAKPOINTS:
        case ALGUI_CODE_ACT_GOTO_EXEC_ROW:
            return true;
        default:
            return false;
    }
}

} // namespace

void ALG_CALL algui_code_editor_on_draft(alg_widget widget, algui_code_editor_change_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->draft = fn;
        editor->draft_user = user;
    }
}

void ALG_CALL algui_code_editor_on_gutter_click(alg_widget widget, algui_code_editor_gutter_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->gutter_click = fn;
        editor->gutter_user = user;
    }
}

void ALG_CALL algui_code_editor_on_key_preview(alg_widget widget, algui_code_editor_key_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->key_preview = fn;
        editor->key_preview_user = user;
    }
}

void ALG_CALL algui_code_editor_on_key_code_preview(alg_widget widget, algui_code_editor_key_code_fn fn,
                                                    void* user) {
    if (auto* editor = code_of(widget)) {
        editor->key_code_preview = fn;
        editor->key_code_preview_user = user;
    }
}

void ALG_CALL algui_code_editor_on_caret_change(alg_widget widget, algui_code_editor_caret_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->caret_change = fn;
        editor->caret_change_user = user;
    }
}

void ALG_CALL algui_code_editor_on_before_commit(alg_widget widget, algui_code_editor_before_commit_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->before_commit = fn;
        editor->before_commit_user = user;
    }
}

void ALG_CALL algui_code_editor_on_cell_activate(alg_widget widget, algui_code_editor_cell_activate_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->cell_activate_cb = fn;
        editor->cell_activate_user = user;
    }
}

void ALG_CALL algui_code_editor_on_edit_end(alg_widget widget, alg_click_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->edit_end = fn;
        editor->edit_end_user = user;
    }
}

void ALG_CALL algui_code_editor_set_param_provider(alg_widget widget,
                                                   algui_code_editor_param_provider_fn fn,
                                                   void* user) {
    if (auto* editor = code_of(widget)) {
        editor->param_provider = fn;
        editor->param_provider_user = user;
        editor->layout_dirty = true;
        alg_widget_invalidate(widget);
    }
}

int32_t ALG_CALL algui_code_editor_can_expand_params(alg_widget widget, int32_t row) {
    const auto* editor = code_of(widget);
    return (editor && can_expand_call_live(widget, *editor, row)) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_set_param_expanded(alg_widget widget, int32_t row, int32_t expanded) {
    auto* editor = code_of(widget);
    if (!editor) return 0;
    return set_param_path_expanded_impl(widget, *editor, row, ParamPath{}, expanded != 0) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_toggle_param_expand(alg_widget widget, int32_t row) {
    auto* editor = code_of(widget);
    if (!editor) return 0;
    return toggle_param_path_expand_impl(widget, *editor, row, ParamPath{}) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_is_param_expanded(alg_widget widget, int32_t row) {
    const auto* editor = code_of(widget);
    if (!editor || !editor->source_mode || row < 0) return 0;
    return is_param_root_expanded(*editor, row) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_param_count(alg_widget widget, int32_t row) {
    auto* editor = code_of(widget);
    if (!editor || !editor->source_mode || row < 0 || row >= static_cast<int32_t>(editor->rows.size())) {
        return 0;
    }
    rebuild(widget, *editor);
    if (const auto it = editor->param_tables.find(row); it != editor->param_tables.end()) {
        return static_cast<int32_t>(it->second.values.size());
    }
    ExpandedParamTable tbl;
    return resolve_param_table(widget, *editor, row, tbl)
        ? static_cast<int32_t>(tbl.values.size()) : 0;
}

int32_t ALG_CALL algui_code_editor_get_param_item(alg_widget widget, int32_t row, int32_t param_index,
                                                  algui_code_param_meta* out_meta,
                                                  char* value_buf, int32_t value_cap) {
    if (out_meta && !algui::abi::output_fits(out_meta)) return 0;
    auto* editor = code_of(widget);
    if (!editor || !editor->source_mode || row < 0 || param_index < 0 ||
        row >= static_cast<int32_t>(editor->rows.size())) {
        return 0;
    }
    rebuild(widget, *editor);
    ExpandedParamTable local_tbl;
    const ExpandedParamTable* tbl = nullptr;
    if (const auto it = editor->param_tables.find(row); it != editor->param_tables.end()) {
        tbl = &it->second;
    } else if (resolve_param_table(widget, *editor, row, local_tbl)) {
        tbl = &local_tbl;
    }
    if (!tbl || param_index >= static_cast<int32_t>(tbl->values.size())) return 0;
    if (out_meta) {
        std::memset(out_meta, 0, sizeof(*out_meta));
        out_meta->struct_size = sizeof(*out_meta);
        const auto& m = tbl->meta[static_cast<size_t>(param_index)];
        copy_utf8_field(out_meta->name_utf8, sizeof(out_meta->name_utf8), m.name);
        copy_utf8_field(out_meta->type_utf8, sizeof(out_meta->type_utf8), m.type);
        copy_utf8_field(out_meta->flags_utf8, sizeof(out_meta->flags_utf8), m.flags);
        copy_utf8_field(out_meta->remark_utf8, sizeof(out_meta->remark_utf8), m.remark);
        out_meta->optional = m.optional ? 1 : 0;
        int32_t ac = 0;
        for (const auto& at : m.attrs) {
            if (ac >= ALGUI_CODE_PARAM_ATTR_MAX) break;
            copy_utf8_field(out_meta->attrs[ac].name_utf8,
                            sizeof(out_meta->attrs[ac].name_utf8), at.first);
            copy_utf8_field(out_meta->attrs[ac].value_utf8,
                            sizeof(out_meta->attrs[ac].value_utf8), at.second);
            ++ac;
        }
        out_meta->attr_count = ac;
    }
    if (value_buf && value_cap > 0) {
        copy_utf8_field(value_buf, static_cast<size_t>(value_cap),
                        tbl->values[static_cast<size_t>(param_index)]);
    }
    return 1;
}

int32_t ALG_CALL algui_code_editor_set_param_value(alg_widget widget, int32_t row, int32_t param_index,
                                                   const char* value_utf8) {
    auto* editor = code_of(widget);
    if (!editor || editor->readonly || !editor->source_mode || !value_utf8 || row < 0 || param_index < 0 ||
        row >= static_cast<int32_t>(editor->rows.size())) {
        return 0;
    }
    if (editor->row >= 0 || editor->editing_param) {
        finish(widget, *editor, true, false, false, false);
    }
    auto* cell = cell_at(*editor, row, 0);
    if (!cell || !cell->editable ||
        editor->declarations[static_cast<size_t>(row)].kind != Declaration::None) {
        return 0;
    }
    std::string rewritten;
    if (!rewrite_statement_call_arg(cell->text, param_index, value_utf8, rewritten)) return 0;
    const std::string formatted = format_easy_statement(rewritten);
    if (!formatted.empty() && !invalid_source_cell(*editor, editor->source_blocks, row, 0, formatted)) {
        rewritten = formatted;
    }
    if (invalid_source_cell(*editor, editor->source_blocks, row, 0, rewritten)) return 0;
    (void)commit_rewritten_statement(widget, *editor, row, rewritten, false, false, false);
    editor->layout_dirty = true;
    rebuild(widget, *editor);
    alg_widget_invalidate(widget);
    if (editor->change) editor->change(widget, row, 0, cell->text.c_str(), editor->change_user);
    notify_source_preview(widget, *editor, 0);
    return 1;
}

int32_t ALG_CALL algui_code_editor_focus_param_cell(alg_widget widget, int32_t row, int32_t param_index,
                                                    int32_t start_edit) {
    if (param_index < 0) return 0;
    return algui_code_editor_focus_param_path_cell(widget, row, &param_index, 1, start_edit);
}

int32_t ALG_CALL algui_code_editor_param_toggle_rect(alg_widget widget, int32_t row, alg_rect* out_rect) {
    auto* editor = code_of(widget);
    if (!editor || !out_rect) return 0;
    const alg_rect body = alg_widget_get_bounds(widget);
    sync_view(widget, *editor, body);
    return param_toggle_rect_of(*editor, body, row, *out_rect) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_set_param_path_expanded(alg_widget widget, int32_t row,
                                                           const int32_t* path, int32_t depth,
                                                           int32_t expanded) {
    auto* editor = code_of(widget);
    if (!editor || depth < 0 || depth > kMaxParamExpandDepth || (depth > 0 && !path)) return 0;
    ParamPath p;
    p.reserve(static_cast<size_t>(depth));
    for (int32_t i = 0; i < depth; ++i) p.push_back(path[i]);
    return set_param_path_expanded_impl(widget, *editor, row, p, expanded != 0) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_is_param_path_expanded(alg_widget widget, int32_t row,
                                                          const int32_t* path, int32_t depth) {
    const auto* editor = code_of(widget);
    if (!editor || !editor->source_mode || row < 0 || depth < 0 || (depth > 0 && !path)) return 0;
    ParamPath p;
    p.reserve(static_cast<size_t>(depth));
    for (int32_t i = 0; i < depth; ++i) p.push_back(path[i]);
    return is_param_path_expanded(*editor, row, p) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_param_path_toggle_rect(alg_widget widget, int32_t row,
                                                          const int32_t* path, int32_t depth,
                                                          alg_rect* out_rect) {
    auto* editor = code_of(widget);
    if (!editor || !out_rect || depth < 0 || (depth > 0 && !path)) return 0;
    const alg_rect body = alg_widget_get_bounds(widget);
    sync_view(widget, *editor, body);
    if (depth == 0) return param_toggle_rect_of(*editor, body, row, *out_rect) ? 1 : 0;
    const auto it = editor->param_tables.find(row);
    if (it == editor->param_tables.end()) return 0;
    ParamPath p;
    p.reserve(static_cast<size_t>(depth));
    for (int32_t i = 0; i < depth; ++i) p.push_back(path[i]);
    const ExpandedParamTable* node = nullptr;
    int leaf_idx = -1;
    if (!find_param_table_and_index(it->second, p, node, leaf_idx)) return 0;
    if (static_cast<size_t>(leaf_idx) >= node->can_expand.size() ||
        node->can_expand[static_cast<size_t>(leaf_idx)] == 0) {
        return 0;
    }
    *out_rect = param_child_toggle_rect(*editor, body, *node, leaf_idx);
    return 1;
}

int32_t ALG_CALL algui_code_editor_focus_param_path_cell(alg_widget widget, int32_t row,
                                                         const int32_t* path, int32_t depth,
                                                         int32_t start_edit) {
    auto* editor = code_of(widget);
    if (!editor || !editor->source_mode || row < 0 || row >= static_cast<int32_t>(editor->rows.size()) ||
        depth <= 0 || depth > kMaxParamExpandDepth + 1 || !path) {
        return 0;
    }
    ParamPath p;
    p.reserve(static_cast<size_t>(depth));
    for (int32_t i = 0; i < depth; ++i) {
        if (path[i] < 0) return 0;
        p.push_back(path[i]);
    }
    if (start_edit) {
        return begin_param_edit_path(widget, *editor, row, p, 1e6f) ? 1 : 0;
    }
    ParamPath table_path(p.begin(), p.end() - 1);
    if (!is_param_path_expanded(*editor, row, table_path)) {
        if (!set_param_path_expanded_impl(widget, *editor, row, table_path, true)) return 0;
    }
    if (editor->row >= 0 || editor->editing_param) finish(widget, *editor, true, false);
    rebuild(widget, *editor);
    const auto it = editor->param_tables.find(row);
    const ExpandedParamTable* node = nullptr;
    int leaf_idx = -1;
    if (it == editor->param_tables.end() || !find_param_table_and_index(it->second, p, node, leaf_idx)) {
        return 0;
    }
    editor->active_row = row;
    editor->active_col = 0;
    editor->active_param_row = row;
    editor->active_param_path = p;
    alg_widget_set_focus(widget);
    if (editor->caret_change && node && leaf_idx >= 0 &&
        static_cast<size_t>(leaf_idx) < node->values.size()) {
        editor->caret_change(widget, row, 0, 0,
                             node->values[static_cast<size_t>(leaf_idx)].c_str(),
                             editor->caret_change_user);
    }
    alg_widget_invalidate(widget);
    return 1;
}

int32_t ALG_CALL algui_code_editor_active_param_info(alg_widget widget,
                                                     algui_code_active_param_info* out_info) {
    if (!out_info) return 0;
    const uint32_t req_size = out_info->struct_size;
    if (req_size != 0 && req_size < sizeof(algui_code_active_param_info)) return 0;
    std::memset(out_info, 0, sizeof(*out_info));
    out_info->struct_size = sizeof(*out_info);
    out_info->row = -1;
    out_info->param_index = -1;
    out_info->meta.struct_size = sizeof(out_info->meta);

    auto* editor = code_of(widget);
    if (!editor || !editor->source_mode || editor->active_param_row < 0 ||
        editor->active_param_path.empty()) {
        return 0;
    }
    const int prow = editor->active_param_row;
    if (prow >= static_cast<int>(editor->rows.size())) return 0;
    if (editor->layout_dirty) rebuild(widget, *editor);
    const auto it = editor->param_tables.find(prow);
    if (it == editor->param_tables.end()) return 0;
    const ExpandedParamTable* node = nullptr;
    int leaf_idx = -1;
    if (!find_param_table_and_index(it->second, editor->active_param_path, node, leaf_idx) ||
        !node || leaf_idx < 0 || static_cast<size_t>(leaf_idx) >= node->values.size()) {
        return 0;
    }
    out_info->row = prow;
    out_info->param_index = leaf_idx;
    out_info->editing = editor->editing_param ? 1 : 0;
    out_info->is_key = (editor->editing_param && editor->editing_param_key) ? 1 : 0;
    out_info->label_hit = editor->active_param_label ? 1 : 0;
    copy_utf8_field(out_info->callee_utf8, sizeof(out_info->callee_utf8), node->callee);
    if (static_cast<size_t>(leaf_idx) < node->meta.size()) {
        const auto& pm = node->meta[static_cast<size_t>(leaf_idx)];
        copy_utf8_field(out_info->meta.name_utf8, sizeof(out_info->meta.name_utf8), pm.name);
        copy_utf8_field(out_info->meta.type_utf8, sizeof(out_info->meta.type_utf8), pm.type);
        copy_utf8_field(out_info->meta.flags_utf8, sizeof(out_info->meta.flags_utf8), pm.flags);
        copy_utf8_field(out_info->meta.remark_utf8, sizeof(out_info->meta.remark_utf8), pm.remark);
        out_info->meta.optional = pm.optional ? 1 : 0;
        int32_t ac = 0;
        for (const auto& at : pm.attrs) {
            if (ac >= ALGUI_CODE_PARAM_ATTR_MAX) break;
            copy_utf8_field(out_info->meta.attrs[ac].name_utf8,
                            sizeof(out_info->meta.attrs[ac].name_utf8), at.first);
            copy_utf8_field(out_info->meta.attrs[ac].value_utf8,
                            sizeof(out_info->meta.attrs[ac].value_utf8), at.second);
            ++ac;
        }
        out_info->meta.attr_count = ac;
    }
    return 1;
}

int32_t ALG_CALL algui_code_editor_visible_row_count(alg_widget widget) {
    auto* editor = code_of(widget);
    if (!editor) return 0;
    rebuild(widget, *editor);
    int32_t count = static_cast<int32_t>(editor->visible.size());
    for (const auto& kv : editor->param_tables) {
        count += count_param_table_visible_rows(kv.second);
    }
    return count;
}

void ALG_CALL algui_code_editor_select_all(alg_widget widget) {
    auto* editor = code_of(widget);
    if (!editor) return;
    select_all_rows(widget, *editor);
}

int32_t ALG_CALL algui_code_editor_select_row(alg_widget widget, int32_t row) {
    auto* editor = code_of(widget);
    if (!editor || editor->rows.empty()) return 0;
    if (row < 0 || row >= static_cast<int32_t>(editor->rows.size())) return 0;
    if (editor->row >= 0 || editor->editing_param) finish(widget, *editor, true, false);
    reset_drag_state(*editor);
    set_single_row_range(*editor, row, row);
    editor->selection.anchor = row;
    editor->selection.focus = row;
    editor->selection.all = false;
    editor->active_row = row;
    editor->active_col = 0;
    alg_widget_set_focus(widget);
    alg_widget_invalidate(widget);
    return 1;
}

void ALG_CALL algui_code_editor_clear_selection(alg_widget widget) {
    auto* editor = code_of(widget);
    if (!editor) return;
    clear_row_selection(*editor);
    reset_drag_state(*editor);
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_code_editor_has_row_selection(alg_widget widget) {
    const auto* editor = code_of(widget);
    return (editor && has_row_selection(*editor)) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_is_row_selected(alg_widget widget, int32_t row) {
    const auto* editor = code_of(widget);
    return (editor && is_row_selected(*editor, row)) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_selected_row_count(alg_widget widget) {
    const auto* editor = code_of(widget);
    return editor ? selected_row_count(*editor) : 0;
}

int32_t ALG_CALL algui_code_editor_copy_selection(alg_widget widget) {
    auto* editor = code_of(widget);
    if (!editor) return 0;
    const bool edit_mode = (editor->row >= 0 || editor->editing_param);
    return copy_selection_action(widget, *editor, edit_mode) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_cut_selection(alg_widget widget) {
    auto* editor = code_of(widget);
    if (!editor || editor->readonly) return 0;
    const bool edit_mode = (editor->row >= 0 || editor->editing_param);
    return cut_selection_action(widget, *editor, edit_mode, false) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_paste_selection(alg_widget widget) {
    auto* editor = code_of(widget);
    if (!editor || editor->readonly) return 0;
    const bool edit_mode = (editor->row >= 0 || editor->editing_param) && editor->input.widget != 0 &&
                           !has_row_selection(*editor);
    return handle_editor_paste(widget, *editor, edit_mode) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_delete_selection(alg_widget widget) {
    auto* editor = code_of(widget);
    if (!editor) return 0;
    return delete_selection_action(widget, *editor, false) ? 1 : 0;
}

void ALG_CALL algui_code_editor_on_hover(alg_widget widget, algui_code_editor_hover_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->hover_cb = fn;
        editor->hover_user = user;
        if (!fn) {
            editor->hover_pending = false;
            editor->hover_active = false;
            editor->hover_dwell_ms = 0.0f;
        }
    }
}

int32_t ALG_CALL algui_code_editor_hit_test(alg_widget widget, float window_x, float window_y,
                                            algui_code_hover_info* out_info) {
    auto* editor = code_of(widget);
    if (!editor || !algui::abi::output_fits(out_info)) return 0;
    const alg_rect body = alg_widget_get_bounds(widget);
    sync_view(widget, *editor, body);
    return code_editor_hit_test_local(widget, *editor, body, window_x - body.x, window_y - body.y, *out_info) ? 1 : 0;
}

void ALG_CALL algui_code_editor_on_ctrl_click(alg_widget widget, algui_code_editor_ctrl_click_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->ctrl_click_cb = fn;
        editor->ctrl_click_user = user;
        if (!fn) clear_ctrl_link_hover(widget, *editor);
    }
}

void ALG_CALL algui_code_editor_on_ctrl_probe(alg_widget widget, algui_code_editor_ctrl_click_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->ctrl_probe_cb = fn;
        editor->ctrl_probe_user = user;
    }
}

void ALG_CALL algui_code_editor_on_context_menu(alg_widget widget,
                                                algui_code_editor_context_menu_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->context_menu_cb = fn;
        editor->context_menu_user = user;
    }
}

int32_t ALG_CALL algui_code_editor_can_exec_action(alg_widget widget, int32_t action, int32_t param) {
    auto* editor = code_of(widget);
    if (!editor || !editor->source_mode || editor->rows.empty()) return 0;
    if (editor->readonly && !readonly_code_action(action)) return 0;
    const int cur = active_or_edit_row(*editor);
    if (cur < 0 || cur >= static_cast<int>(editor->declarations.size())) return 0;
    const DeclarationRow decl = editor->declarations[static_cast<size_t>(cur)];
    const Declaration kind = decl.kind;
    const Declaration eff_kind = decl_effective_kind(decl.kind, decl.host_kind);
    switch (action) {
        case ALGUI_CODE_ACT_INSERT_NEW_LINE:
            return (kind == Declaration::None || kind == Declaration::Local || kind == Declaration::Param ||
                    kind == Declaration::AssemblyVar || kind == Declaration::Global ||
                    kind == Declaration::Member || kind == Declaration::Constant ||
                    kind == Declaration::DllParam) ? 1 : 0;
        case ALGUI_CODE_ACT_INSERT_LINE_BELOW:
            return 1;
        case ALGUI_CODE_ACT_DELETE_LINE:
            return (!assembly_row(kind) || has_row_selection(*editor)) ? 1 : 0;
        case ALGUI_CODE_ACT_DUPLICATE_LINE:
            return (kind == Declaration::None || kind == Declaration::Local || kind == Declaration::Param ||
                    kind == Declaration::AssemblyVar || kind == Declaration::Global ||
                    kind == Declaration::Member || kind == Declaration::Constant ||
                    kind == Declaration::DllParam) ? 1 : 0;
        case ALGUI_CODE_ACT_INSERT_LOCAL_VAR:
            return find_enclosing_sub_row(*editor, cur) >= 0 ? 1 : 0;
        case ALGUI_CODE_ACT_INSERT_PARAM:
            return (find_enclosing_sub_row(*editor, cur) >= 0 || dll_row(eff_kind)) ? 1 : 0;
        case ALGUI_CODE_ACT_INSERT_DECL_AFTER:
            return (kind == Declaration::Assembly || kind == Declaration::Class ||
                    kind == Declaration::AssemblyVar || kind == Declaration::Global ||
                    kind == Declaration::DataType || kind == Declaration::Member ||
                    kind == Declaration::Constant || dll_row(eff_kind) ||
                    kind == Declaration::Local || kind == Declaration::Param) ? 1 : 0;
        case ALGUI_CODE_ACT_FORMAT_CURRENT_LINE:
            return kind == Declaration::None ? 1 : 0;
        case ALGUI_CODE_ACT_COMMENT_LINES:
        case ALGUI_CODE_ACT_UNCOMMENT_LINES: {
            int lo = cur, hi = cur;
            if (has_row_selection(*editor)) {
                lo = editor->selection.ranges.front().first;
                hi = editor->selection.ranges.back().last;
            }
            for (int r = lo; r <= hi && r < static_cast<int>(editor->declarations.size()); ++r) {
                if (editor->declarations[static_cast<size_t>(r)].kind == Declaration::None) return 1;
            }
            return 0;
        }
        case ALGUI_CODE_ACT_FOLD_ENCLOSING:
        case ALGUI_CODE_ACT_UNFOLD_ENCLOSING:
        case ALGUI_CODE_ACT_PREV_SUB:
        case ALGUI_CODE_ACT_NEXT_SUB:
        case ALGUI_CODE_ACT_TOGGLE_BOOKMARK:
        case ALGUI_CODE_ACT_TOGGLE_BREAKPOINT:
            return 1;
        case ALGUI_CODE_ACT_WRAP_BLOCK: {
            if (!wrap_block_spec_for(param)) return 0;
            int lo = cur, hi = cur;
            if (has_row_selection(*editor)) {
                lo = editor->selection.ranges.front().first;
                hi = editor->selection.ranges.back().last;
            }
            for (int r = lo; r <= hi && r < static_cast<int>(editor->declarations.size()); ++r) {
                if (editor->declarations[static_cast<size_t>(r)].kind != Declaration::None) return 0;
            }
            return 1;
        }
        case ALGUI_CODE_ACT_CONVERT_BLOCK:
            return (wrap_block_spec_for(param) && find_innermost_enclosing_flow(*editor, cur, false) != nullptr) ? 1 : 0;
        case ALGUI_CODE_ACT_INSERT_SWITCH_CASE:
            return find_innermost_enclosing_flow(*editor, cur, true) != nullptr ? 1 : 0;
        case ALGUI_CODE_ACT_PREV_BOOKMARK:
        case ALGUI_CODE_ACT_NEXT_BOOKMARK:
            for (uint32_t fl : editor->row_flags) if (fl & ALGUI_CODE_ROW_BOOKMARK) return 1;
            return 0;
        case ALGUI_CODE_ACT_CLEAR_ALL_BREAKPOINTS:
            for (uint32_t fl : editor->row_flags) if (fl & ALGUI_CODE_ROW_BREAKPOINT) return 1;
            return 0;
        case ALGUI_CODE_ACT_GOTO_EXEC_ROW:
            for (uint32_t fl : editor->row_flags) if (fl & ALGUI_CODE_ROW_EXEC) return 1;
            return 0;
        default:
            return 0;
    }
}

int32_t ALG_CALL algui_code_editor_exec_action(alg_widget widget, int32_t action, int32_t param) {
    auto* editor = code_of(widget);
    if (!editor || !editor->source_mode || editor->rows.empty()) return 0;
    if (editor->readonly && !readonly_code_action(action)) return 0;
    const int cur = active_or_edit_row(*editor);
    if (cur < 0 || cur >= static_cast<int>(editor->declarations.size())) return 0;
    switch (action) {
        case ALGUI_CODE_ACT_INSERT_NEW_LINE:
            return insert_before_current_row(widget, *editor) ? 1 : 0;
        case ALGUI_CODE_ACT_INSERT_LINE_BELOW:
            return insert_blank_row_below(widget, *editor) ? 1 : 0;
        case ALGUI_CODE_ACT_DELETE_LINE:
            return algui_code_editor_delete_selection(widget);
        case ALGUI_CODE_ACT_DUPLICATE_LINE:
            return duplicate_current_row(widget, *editor, false) ? 1 : 0;
        case ALGUI_CODE_ACT_INSERT_LOCAL_VAR:
            return insert_local_variable_in_current_sub(widget, *editor) ? 1 : 0;
        case ALGUI_CODE_ACT_INSERT_PARAM:
            return insert_param_in_current_sub(widget, *editor) ? 1 : 0;
        case ALGUI_CODE_ACT_INSERT_DECL_AFTER: {
            if (editor->row >= 0) finish(widget, *editor, true, false, false, false);
            if (editor->declarations.empty()) return 0;
            const int safe_cur = std::clamp(cur, 0, static_cast<int>(editor->declarations.size()) - 1);
            const DeclarationRow cur_decl = editor->declarations[static_cast<size_t>(safe_cur)];
            const Declaration cur_kind = cur_decl.kind;
            if (cur_kind == Declaration::Assembly || cur_kind == Declaration::Class) {
                const int after = find_decl_cluster_end(*editor, safe_cur, cur_kind);
                return insert_declaration_after_row(widget, *editor, after, Declaration::AssemblyVar) ? 1 : 0;
            }
            if (cur_kind == Declaration::DataType) {
                const int after = find_decl_cluster_end(*editor, safe_cur, Declaration::DataType);
                return insert_declaration_after_row(widget, *editor, after, Declaration::Member) ? 1 : 0;
            }
            if (cur_kind == Declaration::DllCmd || cur_kind == Declaration::DllLib || cur_kind == Declaration::DllApi ||
                (cur_kind == Declaration::Attribute && cur_decl.host_kind == Declaration::DllCmd)) {
                const int after = find_decl_cluster_end(*editor, safe_cur, Declaration::DllCmd);
                return insert_declaration_after_row(widget, *editor, after, Declaration::DllParam) ? 1 : 0;
            }
            if (cur_kind == Declaration::Attribute && cur_decl.host_kind == Declaration::DllParam) {
                int after = safe_cur;
                const int n = static_cast<int>(editor->declarations.size());
                while (after + 1 < n &&
                       editor->declarations[static_cast<size_t>(after + 1)].kind == Declaration::Attribute &&
                       editor->declarations[static_cast<size_t>(after + 1)].host_kind == Declaration::DllParam) {
                    ++after;
                }
                return insert_declaration_after_row(widget, *editor, after, Declaration::DllParam) ? 1 : 0;
            }
            if (cur_kind == Declaration::Local) return insert_local_variable_in_current_sub(widget, *editor) ? 1 : 0;
            if (cur_kind == Declaration::Param) return insert_param_in_current_sub(widget, *editor) ? 1 : 0;
            if (cur_kind == Declaration::AssemblyVar || cur_kind == Declaration::Global ||
                cur_kind == Declaration::Member || cur_kind == Declaration::Constant ||
                cur_kind == Declaration::DllParam) {
                return insert_declaration_after_row(widget, *editor, safe_cur, cur_kind) ? 1 : 0;
            }
            return 0;
        }
        case ALGUI_CODE_ACT_FORMAT_CURRENT_LINE:
            return format_current_statement_line(widget, *editor) ? 1 : 0;
        case ALGUI_CODE_ACT_COMMENT_LINES:
        case ALGUI_CODE_ACT_UNCOMMENT_LINES: {
            int lo = cur, hi = cur;
            if (has_row_selection(*editor)) {
                lo = editor->selection.ranges.front().first;
                hi = editor->selection.ranges.back().last;
            }
            return apply_comment_rows(widget, *editor, lo, hi,
                                      action == ALGUI_CODE_ACT_COMMENT_LINES ? CommentOp::Comment : CommentOp::Uncomment,
                                      false) ? 1 : 0;
        }
        case ALGUI_CODE_ACT_FOLD_ENCLOSING:
            return fold_or_unfold_enclosing(widget, *editor, true) ? 1 : 0;
        case ALGUI_CODE_ACT_UNFOLD_ENCLOSING:
            return fold_or_unfold_enclosing(widget, *editor, false) ? 1 : 0;
        case ALGUI_CODE_ACT_PREV_SUB:
            return jump_adjacent_sub(widget, *editor, -1, false) ? 1 : 0;
        case ALGUI_CODE_ACT_NEXT_SUB:
            return jump_adjacent_sub(widget, *editor, +1, false) ? 1 : 0;
        case ALGUI_CODE_ACT_WRAP_BLOCK:
            return wrap_lines_in_block(widget, *editor, param) ? 1 : 0;
        case ALGUI_CODE_ACT_CONVERT_BLOCK:
            return convert_enclosing_block(widget, *editor, param) ? 1 : 0;
        case ALGUI_CODE_ACT_INSERT_SWITCH_CASE:
            return insert_switch_branch_at_cur(widget, *editor) ? 1 : 0;
        case ALGUI_CODE_ACT_TOGGLE_BOOKMARK:
            toggle_row_flag(widget, *editor, cur, ALGUI_CODE_ROW_BOOKMARK);
            return 1;
        case ALGUI_CODE_ACT_PREV_BOOKMARK:
            return jump_bookmark_dir(widget, *editor, -1) ? 1 : 0;
        case ALGUI_CODE_ACT_NEXT_BOOKMARK:
            return jump_bookmark_dir(widget, *editor, +1) ? 1 : 0;
        case ALGUI_CODE_ACT_TOGGLE_BREAKPOINT:
            toggle_row_flag(widget, *editor, cur, ALGUI_CODE_ROW_BREAKPOINT);
            return 1;
        case ALGUI_CODE_ACT_CLEAR_ALL_BREAKPOINTS: {
            bool any = false;
            for (auto& fl : editor->row_flags) {
                if (fl & ALGUI_CODE_ROW_BREAKPOINT) {
                    fl &= ~ALGUI_CODE_ROW_BREAKPOINT;
                    any = true;
                }
            }
            if (any) alg_widget_invalidate(widget);
            return any ? 1 : 0;
        }
        case ALGUI_CODE_ACT_GOTO_EXEC_ROW: {
            for (size_t r = 0; r < editor->row_flags.size(); ++r) {
                if (editor->row_flags[r] & ALGUI_CODE_ROW_EXEC) {
                    if (editor->row >= 0) finish(widget, *editor, true, false);
                    focus_cell(widget, *editor, static_cast<int>(r), 0, false);
                    return 1;
                }
            }
            return 0;
        }
        default:
            return 0;
    }
}
