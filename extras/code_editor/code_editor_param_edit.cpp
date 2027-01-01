#include "code_editor_param_internal.h"

#include "../base/edit_line.h"

#include <cmath>

namespace algui::code_editor {

void finish_param_edit(alg_widget self, CodeEditor& editor, bool commit, bool focus, bool notify) {
    if (!editor.editing_param) return;
    if (editor.readonly) commit = false;
    const int prow = editor.active_param_row;
    const ParamPath ppath = editor.active_param_path;
    const bool was_key = editor.editing_param_key;
    bool owner_variadic = false;
    if (const auto it = editor.param_tables.find(prow); it != editor.param_tables.end()) {
        const ExpandedParamTable* node = nullptr;
        int leaf_idx = -1;
        if (find_param_table_and_index(it->second, ppath, node, leaf_idx) && node) {
            owner_variadic = node->variadic;
        }
    }
    const char* raw = editor.input.widget ? alg_widget_get_text(editor.input.widget) : nullptr;
    std::string val = raw ? raw : "";
    editor.suppress_next_space = false;
    if (commit && !was_key && prow >= 0) {
        run_before_commit(self, editor, prow, 0, val);
    }
    editor.editing_param = false;
    editor.editing_param_key = false;
    if (focus) alg_widget_set_focus(self);
    if (editor.input.widget) alg_widget_set_visible(editor.input.widget, 0);

    bool changed = false;
    std::string final_stmt;
    if (commit && prow >= 0 && !ppath.empty()) {
        if (auto* parent = cell_at(editor, prow, 0)) {
            std::string rewritten;
            const bool ok_rewrite = was_key
                ? rewrite_statement_json_key_path(parent->text, ppath, 0, val, rewritten)
                : rewrite_statement_call_arg_path(parent->text, ppath, 0, val, rewritten, !owner_variadic);
            if (ok_rewrite) {
                const bool auto_fmt =
                    alg_widget_style_number(self, "code-auto-format", 1.0f, ALG_STYLE_ANY_STATE) != 0.0f;
                if (commit_rewritten_statement(self, editor, prow, rewritten, auto_fmt, false, false)) {
                    changed = true;
                    final_stmt = parent->text;
                }
            }
        }
    }
    editor.layout_dirty = true;
    alg_widget_invalidate(self);
    if (changed && editor.change) {
        editor.change(self, prow, 0, final_stmt.c_str(), editor.change_user);
    }
    if (notify) {
        notify_source_preview(self, editor, 0);
    }
    if (notify && editor.edit_end) editor.edit_end(self, editor.edit_end_user);
}

int32_t parameter_key(alg_widget owner, CodeEditor* code, int32_t key, int32_t key_code,
                      int32_t shift, int32_t ctrl, int32_t alt) {
    if (handle_editor_shortcuts(owner, *code, key, key_code, shift, ctrl, alt, true)) {
        return 1;
    }
    const int prow = code->active_param_row;
    const ParamPath ppath = code->active_param_path;
    std::vector<ParamPath> order;
    if (const auto it = code->param_tables.find(prow); it != code->param_tables.end()) {
        collect_visible_param_paths(it->second, order);
    }
    int cur_pos = -1;
    for (int i = 0; i < static_cast<int>(order.size()); ++i) {
        if (order[static_cast<size_t>(i)] == ppath) { cur_pos = i; break; }
    }
    if (key == ALG_KEY_ESCAPE) {
        finish_param_edit(owner, *code, false, true);
        focus_cell(owner, *code, prow, 0, false);
        return 1;
    }
    // 可变参数多追加出的空参数位：按 Backspace 或 F10 便捷移除并回到上一参
    {
        const int32_t norm_kc = normalize_key_code(key_code);
        const bool want_remove_extra =
            (!shift && !ctrl && !alt &&
             ((key == ALG_KEY_BACKSPACE && code->input.widget && algui_edit_box_length(code->input.widget) == 0) ||
              norm_kc == 0x79));
        if (want_remove_extra && !ppath.empty()) {
            bool can_remove = false;
            ParamPath prev_path;
            if (const auto it = code->param_tables.find(prow); it != code->param_tables.end()) {
                const ExpandedParamTable* node = nullptr;
                int leaf_idx = -1;
                if (find_param_table_and_index(it->second, ppath, node, leaf_idx) && node &&
                    node->variadic && leaf_idx >= std::max(1, node->base_meta_count)) {
                    can_remove = true;
                    prev_path = node->path;
                    prev_path.push_back(leaf_idx - 1);
                }
            }
            if (can_remove) {
                finish_param_edit(owner, *code, false, true, false);
                if (auto* parent = cell_at(*code, prow, 0)) {
                    std::string rewritten;
                    if (remove_statement_call_arg_path(parent->text, ppath, 0, rewritten)) {
                        commit_rewritten_statement(owner, *code, prow, rewritten, true, true, true);
                    }
                }
                if (!begin_param_edit_path(owner, *code, prow, prev_path, 1e6f)) {
                    focus_cell(owner, *code, prow, 0, false);
                }
                return 1;
            }
        }
    }
    if (key == ALG_KEY_ENTER) {
        const bool was_key = code->editing_param_key;
        if (was_key && !shift && !ctrl && !alt) {
            finish_param_edit(owner, *code, true, true);
            if (!begin_param_edit_path(owner, *code, prow, ppath, 1e6f, false)) {
                focus_cell(owner, *code, prow, 0, false);
            }
            return 1;
        }
        bool should_append_variadic = false;
        bool appended_is_json_obj = false;
        ParamPath variadic_table_path;
        int next_slot_idx = -1;
        if (!shift && !ctrl && !alt && !ppath.empty()) {
            if (const auto it = code->param_tables.find(prow); it != code->param_tables.end()) {
                const ExpandedParamTable* node = nullptr;
                int leaf_idx = -1;
                if (find_param_table_and_index(it->second, ppath, node, leaf_idx) && node) {
                    const bool has_child = (static_cast<size_t>(leaf_idx) < node->children.size() &&
                                            node->children[static_cast<size_t>(leaf_idx)] != nullptr);
                    if (node->variadic && !has_child &&
                        leaf_idx + 1 == static_cast<int>(node->values.size())) {
                        should_append_variadic = true;
                        appended_is_json_obj = (node->kind == ExpandedParamTable::TableKind::JsonObject);
                        variadic_table_path = node->path;
                        next_slot_idx = leaf_idx + 1;
                    }
                }
            }
        }
        finish_param_edit(owner, *code, true, true);
        if (should_append_variadic && next_slot_idx > 0) {
            bool appended = false;
            if (auto* parent = cell_at(*code, prow, 0)) {
                std::string rewritten;
                if (append_statement_call_arg_path(parent->text, variadic_table_path, 0,
                                                   next_slot_idx + 1, rewritten)) {
                    appended = commit_rewritten_statement(owner, *code, prow, rewritten, true, true, true);
                }
            }
            if (appended) {
                ParamPath next_path = variadic_table_path;
                next_path.push_back(next_slot_idx);
                if (begin_param_edit_path(owner, *code, prow, next_path, 0.0f, appended_is_json_obj)) {
                    return 1;
                }
            }
        }
        if (cur_pos >= 0 && cur_pos + 1 < static_cast<int>(order.size())) {
            begin_param_edit_path(owner, *code, prow, order[static_cast<size_t>(cur_pos + 1)], 1e6f, false);
        } else {
            focus_cell(owner, *code, prow, 0, false);
        }
        return 1;
    }
    if (key == ALG_KEY_TAB) {
        const bool was_key = code->editing_param_key;
        bool cur_is_json_obj = false;
        if (const auto it = code->param_tables.find(prow); it != code->param_tables.end()) {
            const ExpandedParamTable* node = nullptr;
            int leaf_idx = -1;
            if (find_param_table_and_index(it->second, ppath, node, leaf_idx) && node) {
                cur_is_json_obj = (node->kind == ExpandedParamTable::TableKind::JsonObject);
            }
        }
        finish_param_edit(owner, *code, true, true);
        if (cur_is_json_obj && was_key && !shift) {
            begin_param_edit_path(owner, *code, prow, ppath, 1e6f, false);
            return 1;
        }
        if (cur_is_json_obj && !was_key && shift) {
            begin_param_edit_path(owner, *code, prow, ppath, 1e6f, true);
            return 1;
        }
        const int next_pos = cur_pos + (shift ? -1 : 1);
        if (cur_pos >= 0 && next_pos >= 0 && next_pos < static_cast<int>(order.size())) {
            const ParamPath& np = order[static_cast<size_t>(next_pos)];
            bool next_is_json_obj = false;
            if (const auto it = code->param_tables.find(prow); it != code->param_tables.end()) {
                const ExpandedParamTable* nnode = nullptr;
                int nleaf = -1;
                if (find_param_table_and_index(it->second, np, nnode, nleaf) && nnode) {
                    next_is_json_obj = (nnode->kind == ExpandedParamTable::TableKind::JsonObject);
                }
            }
            begin_param_edit_path(owner, *code, prow, np, 1e6f, next_is_json_obj && !shift);
        } else {
            focus_cell(owner, *code, prow, 0, false);
        }
        return 1;
    }
    if (!ctrl && !alt && (key == ALG_KEY_UP || key == ALG_KEY_DOWN)) {
        finish_param_edit(owner, *code, true, true);
        if (key == ALG_KEY_UP) {
            if (cur_pos > 0) begin_param_edit_path(owner, *code, prow, order[static_cast<size_t>(cur_pos - 1)], 1e6f);
            else focus_cell(owner, *code, prow, 0, true, 1e6f);
        } else {
            if (cur_pos >= 0 && cur_pos + 1 < static_cast<int>(order.size())) {
                begin_param_edit_path(owner, *code, prow, order[static_cast<size_t>(cur_pos + 1)], 1e6f);
            } else {
                const int next_r = step_visible_row(*code, prow, 1);
                if (next_r >= 0) focus_cell(owner, *code, next_r, 0, true, 0.0f);
            }
        }
        return 1;
    }
    return 0;
}

bool set_param_path_expanded_impl(alg_widget self, CodeEditor& editor, int row,
                                  const ParamPath& path, bool expanded) {
    if (!editor.source_mode || row < 0 || row >= static_cast<int>(editor.rows.size())) return false;
    if (static_cast<int>(path.size()) > kMaxParamExpandDepth) return false;
    if (expanded) {
        if (editor.row == row) finish(self, editor, true, false, false, false);
        else if (editor.editing_param && editor.active_param_row == row) {
            finish_param_edit(self, editor, true, false, false);
        }
        if (!can_expand_call_live(self, editor, row)) return false;
        auto& set = editor.expanded_param_paths[row];
        ParamPath prefix;
        set.insert(prefix);
        for (int idx : path) {
            if (idx < 0) return false;
            prefix.push_back(idx);
            set.insert(prefix);
        }
        editor.layout_dirty = true;
        rebuild(self, editor);
        alg_widget_invalidate(self);
        const auto pt = editor.param_tables.find(row);
        return pt != editor.param_tables.end() && find_param_table_node(pt->second, path) != nullptr;
    }
    if (editor.editing_param && editor.active_param_row == row &&
        is_path_prefix(path, editor.active_param_path)) {
        finish_param_edit(self, editor, true, true);
    }
    if (editor.active_param_row == row && is_path_prefix(path, editor.active_param_path)) {
        if (path.empty()) {
            editor.active_param_row = -1;
            editor.active_param_path.clear();
        } else {
            editor.active_param_path = path;
        }
    }
    if (auto it = editor.expanded_param_paths.find(row); it != editor.expanded_param_paths.end()) {
        for (auto pit = it->second.begin(); pit != it->second.end(); ) {
            if (is_path_prefix(path, *pit)) pit = it->second.erase(pit);
            else ++pit;
        }
        if (it->second.empty()) editor.expanded_param_paths.erase(it);
    }
    editor.layout_dirty = true;
    rebuild(self, editor);
    alg_widget_invalidate(self);
    return true;
}

bool toggle_param_path_expand_impl(alg_widget self, CodeEditor& editor, int row, const ParamPath& path) {
    if (!editor.source_mode || row < 0 || row >= static_cast<int>(editor.rows.size())) return false;
    const bool currently = is_param_path_expanded(editor, row, path);
    return set_param_path_expanded_impl(self, editor, row, path, !currently);
}

bool select_param_label_path(alg_widget self, CodeEditor& editor, int row, const ParamPath& path) {
    if (!editor.source_mode || row < 0 || row >= static_cast<int>(editor.rows.size()) || path.empty()) {
        return false;
    }
    if (editor.row >= 0 || editor.editing_param) finish(self, editor, true, false, false, false);
    const ParamPath table_path(path.begin(), path.end() - 1);
    if (!is_param_path_expanded(editor, row, table_path)) return false;
    const alg_rect body = alg_widget_get_bounds(self);
    sync_view(self, editor, body);
    const auto it = editor.param_tables.find(row);
    const ExpandedParamTable* node = nullptr;
    int leaf_idx = -1;
    if (it == editor.param_tables.end() || !find_param_table_and_index(it->second, path, node, leaf_idx)) {
        return false;
    }
    if (!node || leaf_idx < 0) return false;
    editor.row = -1;
    editor.column = -1;
    editor.active_row = row;
    editor.active_col = 0;
    editor.active_param_row = row;
    editor.active_param_path = path;
    editor.editing_param = false;
    editor.editing_param_key = false;
    editor.active_param_label = true;
    clear_row_selection(editor);
    if (editor.input.widget) alg_widget_set_visible(editor.input.widget, 0);
    alg_widget_set_focus(self);
    if (editor.caret_change) editor.caret_change(self, row, 0, 0, "", editor.caret_change_user);
    alg_widget_invalidate(self);
    return true;
}

bool begin_param_edit_path(alg_widget self, CodeEditor& editor, int row,
                           const ParamPath& path, float local_x, bool edit_key) {
    if (editor.readonly || !editor.source_mode || row < 0 || row >= static_cast<int>(editor.rows.size()) || path.empty()) {
        return false;
    }
    if (editor.row >= 0 || editor.editing_param) finish(self, editor, true, false, false, false);
    ParamPath table_path(path.begin(), path.end() - 1);
    if (!is_param_path_expanded(editor, row, table_path)) {
        if (!set_param_path_expanded_impl(self, editor, row, table_path, true)) return false;
    }
    const alg_rect body = alg_widget_get_bounds(self);
    sync_view(self, editor, body);
    const auto it = editor.param_tables.find(row);
    const ExpandedParamTable* node = nullptr;
    int leaf_idx = -1;
    if (it == editor.param_tables.end() ||
        !find_param_table_and_index(it->second, path, node, leaf_idx)) {
        return false;
    }
    const bool do_key = edit_key && (node->kind == ExpandedParamTable::TableKind::JsonObject);
    alg_rect vr = do_key
        ? param_key_cell_rect(editor, body, *node, leaf_idx)
        : param_value_cell_rect(editor, body, *node, leaf_idx);
    if (vr.y < body.y) {
        editor.viewport.y += vr.y - body.y - 4.0f;
        editor.viewport.clamp();
        vr = do_key
            ? param_key_cell_rect(editor, body, *node, leaf_idx)
            : param_value_cell_rect(editor, body, *node, leaf_idx);
    } else if (vr.y + vr.h > body.y + editor.viewport.view_h) {
        editor.viewport.y += (vr.y + vr.h) - (body.y + editor.viewport.view_h) + 4.0f;
        editor.viewport.clamp();
        vr = do_key
            ? param_key_cell_rect(editor, body, *node, leaf_idx)
            : param_value_cell_rect(editor, body, *node, leaf_idx);
    }
    if (!ensure_input_widget(self, editor, vr)) return false;
    sync_input_style(self, editor, true);
    alg_widget_set_style_number(editor.input.widget, ALG_STYLE_PADDING_X,
                                node->simple_mode ? 2.0f : 5.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(editor.input.widget, ALG_STYLE_PADDING_Y, 0.0f, ALG_STYLE_ANY_STATE);

    const std::string val = do_key
        ? node->meta[static_cast<size_t>(leaf_idx)].name
        : node->values[static_cast<size_t>(leaf_idx)];
    editor.row = -1;
    editor.column = -1;
    editor.active_row = row;
    editor.active_col = 0;
    editor.active_param_row = row;
    editor.active_param_path = path;
    editor.editing_param = true;
    editor.editing_param_key = do_key;
    editor.active_param_label = false;
    clear_row_selection(editor);
    editor.goal_x = -1.0f;

    alg_widget_set_bounds(editor.input.widget, &vr);
    alg_widget_set_text(editor.input.widget, val.c_str());
    editor.layout_dirty = true;
    sync_view(self, editor, body);
    sync_input(self, editor, body);
    algui_edit_box_empty_undo(editor.input.widget);
    alg_widget_set_visible(editor.input.widget, 1);
    alg_widget_set_focus(editor.input.widget);
    algui_edit_box_set_caret(editor.input.widget, edit_caret_at_x(self, val, local_x));
    notify_caret_change(self, editor);
    alg_widget_invalidate(self);
    return true;
}

bool begin_param_edit(alg_widget self, CodeEditor& editor, int row, int param_index, float local_x) {
    if (param_index < 0) return false;
    return begin_param_edit_path(self, editor, row, ParamPath{param_index}, local_x);
}

bool expand_all_param_paths_recursive(alg_widget self, CodeEditor& editor, int row) {
    if (!editor.source_mode || row < 0 || row >= static_cast<int>(editor.rows.size())) return false;
    if (editor.declarations[static_cast<size_t>(row)].kind != Declaration::None) return false;
    if (editor.row == row) finish(self, editor, true, false, false, false);
    else if (editor.editing_param && editor.active_param_row == row) {
        finish_param_edit(self, editor, true, false, false);
    }
    if (!can_expand_call_live(self, editor, row)) return false;

    auto& set = editor.expanded_param_paths[row];
    set.insert(ParamPath{});
    editor.layout_dirty = true;
    rebuild(self, editor);

    for (int depth = 0; depth < kMaxParamExpandDepth; ++depth) {
        const auto pt = editor.param_tables.find(row);
        if (pt == editor.param_tables.end()) break;
        std::vector<ParamPath> to_expand;
        collect_unexpanded_param_paths(pt->second, set, to_expand);
        if (to_expand.empty()) break;
        for (const auto& p : to_expand) {
            set.insert(p);
        }
        editor.layout_dirty = true;
        rebuild(self, editor);
    }
    alg_widget_invalidate(self);
    return editor.param_tables.find(row) != editor.param_tables.end();
}

} // namespace algui::code_editor
