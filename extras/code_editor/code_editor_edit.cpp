#include "code_editor_internal.h"

#include "../base/edit_line.h"

#include <cmath>
#include <cstring>

namespace algui::code_editor {

bool run_before_commit(alg_widget self, CodeEditor& editor, int row, int col, std::string& value) {
    if (!editor.before_commit) return false;
    char rewritten_buf[4096];
    rewritten_buf[0] = '\0';
    const int32_t cb = algui_code_editor_active_caret_byte(self);
    if (!editor.before_commit(self, row, col, value.c_str(), cb,
                              rewritten_buf, static_cast<int32_t>(sizeof(rewritten_buf)),
                              editor.before_commit_user)) {
        return false;
    }
    value = rewritten_buf;
    if (editor.input.widget) alg_widget_set_text(editor.input.widget, value.c_str());
    return true;
}

void notify_source_preview(alg_widget self, const CodeEditor& editor, int32_t error_line) {
    if (editor.source_mode && editor.preview) {
        const auto source = serialize_source(editor);
        editor.preview(self, source.c_str(), error_line, editor.preview_user);
    }
}

bool commit_rewritten_statement(alg_widget self, CodeEditor& editor, int row,
                                std::string_view rewritten_in, bool format_stmt,
                                bool notify_change, bool notify_preview) {
    auto* cell = cell_at(editor, row, 0);
    if (!cell) return false;
    std::string final_text(rewritten_in);
    if (format_stmt) {
        const std::string formatted = format_easy_statement(final_text);
        if (!formatted.empty() && !invalid_source_cell(editor, editor.source_blocks, row, 0, formatted)) {
            final_text = formatted;
        }
    }
    if (final_text == cell->text || invalid_source_cell(editor, editor.source_blocks, row, 0, final_text)) {
        return false;
    }
    push_undo_snapshot(editor);
    cell->text = final_text;
    cell->spans.clear();
    cell->width_gen = 0;
    invalidate_source_cache(editor);
    editor.layout_dirty = true;
    if (notify_change && editor.change) {
        editor.change(self, row, 0, cell->text.c_str(), editor.change_user);
    }
    if (notify_preview) {
        notify_source_preview(self, editor, 0);
    }
    return true;
}

alg_rect clip_input_rect_x(const CodeEditor& editor, const alg_rect& body, const alg_rect& target) {
    alg_rect r = target;
    const float left = body.x + (editor.source_mode ? 22.0f + editor.number_gutter + editor.fold_gutter : 0.0f);
    const float right = std::min(r.x + r.w, body.x + editor.viewport.view_w);
    r.x = std::max(r.x, left);
    r.w = right - r.x;
    return r;
}

void sync_live_edit_layout(alg_widget self, CodeEditor& editor, bool keep_caret) {
    if (!editor.editing_param && editor.source_mode && editor.row >= 0 &&
        static_cast<size_t>(editor.row) < editor.declarations.size() &&
        editor.declarations[static_cast<size_t>(editor.row)].kind != Declaration::None) {
        editor.decl_scope_dirty = true;
    }
    editor.layout_dirty = true;
    const alg_rect body = alg_widget_get_bounds(self);
    sync_view(self, editor, body);
    sync_input(self, editor, body);
    if (keep_caret && editor.input.widget) {
        int32_t s = 0, e = 0;
        algui_edit_box_selection(editor.input.widget, &s, &e);
        if (s == e) algui_edit_box_set_caret(editor.input.widget, e);
    }
}

void sync_param_draft_preview(alg_widget self, CodeEditor& editor, std::string_view draft,
                              bool relayout_and_draft) {
    bool owner_variadic = false;
    if (auto it = editor.param_tables.find(editor.active_param_row); it != editor.param_tables.end()) {
        ExpandedParamTable* node = nullptr;
        int leaf_idx = -1;
        if (find_param_table_and_index(it->second, editor.active_param_path, node, leaf_idx)) {
            owner_variadic = node->variadic;
            node->values[static_cast<size_t>(leaf_idx)] = std::string(draft);
        }
    }
    if (relayout_and_draft) {
        sync_live_edit_layout(self, editor, true);
        if (editor.draft && editor.active_param_row >= 0) {
            const std::string copy(draft);
            editor.draft(self, editor.active_param_row, 0, copy.c_str(), editor.draft_user);
        }
    }
    if (editor.source_mode && editor.preview && editor.active_param_row >= 0 &&
        !editor.active_param_path.empty()) {
        if (const auto* parent = cell_at(editor, editor.active_param_row, 0)) {
            std::string rewritten;
            if (rewrite_statement_call_arg_path(parent->text, editor.active_param_path, 0, draft,
                                                rewritten, !owner_variadic)) {
                const auto source = serialize_source(editor, editor.active_param_row, 0, rewritten);
                editor.preview(self, source.c_str(), 0, editor.preview_user);
            }
        }
    }
}

void place_caret_in_empty_parens(CodeEditor& editor) {
    if (!editor.input.widget) return;
    const char* raw = alg_widget_get_text(editor.input.widget);
    const std::string_view cur = raw ? raw : "";
    const size_t open_p = cur.rfind('(');
    if (open_p != std::string_view::npos) {
        set_edit_caret_byte(editor.input.widget, open_p + 1);
        const std::string_view tail = cur.substr(open_p + 1);
        editor.pending_auto_close_tail =
            is_auto_close_tail_at(cur, open_p + 1) ? std::string(tail) : std::string(")");
    }
}

int find_enclosing_sub_row(const CodeEditor& editor, int cur_row) {
    if (!editor.source_mode || editor.declarations.empty()) return -1;
    const int start = std::min(cur_row, static_cast<int>(editor.declarations.size()) - 1);
    for (int r = start; r >= 0; --r) {
        const auto k = editor.declarations[static_cast<size_t>(r)].kind;
        if (k == Declaration::Sub) return r;
        if (is_top_level_decl(k)) break;
    }
    return -1;
}

int find_decl_cluster_end(const CodeEditor& editor, int row, Declaration host_kind) {
    int after = row;
    const int n = static_cast<int>(editor.declarations.size());
    for (int r = row + 1; r < n; ++r) {
        const auto& d = editor.declarations[static_cast<size_t>(r)];
        const auto ek = decl_effective_kind(d.kind, d.host_kind);
        bool belongs = false;
        if (host_kind == Declaration::Assembly || host_kind == Declaration::Class) {
            belongs = (ek == Declaration::AssemblyVar ||
                       (d.kind == Declaration::Attribute && d.host_kind == host_kind));
        } else if (host_kind == Declaration::DataType) {
            belongs = (ek == Declaration::Member ||
                       (d.kind == Declaration::Attribute && d.host_kind == Declaration::DataType));
        } else if (dll_row(host_kind)) {
            belongs = (ek == Declaration::DllLib || ek == Declaration::DllApi || ek == Declaration::DllParam ||
                       (d.kind == Declaration::Attribute && d.host_kind == Declaration::DllCmd));
        }
        if (belongs) after = r;
        else break;
    }
    return after;
}

void toggle_row_flag(alg_widget self, CodeEditor& editor, int row, uint32_t flag_bit) {
    if (row < 0 || row >= static_cast<int>(editor.rows.size())) return;
    if (editor.row_flags.size() <= static_cast<size_t>(row)) {
        editor.row_flags.resize(editor.rows.size(), 0u);
    }
    editor.row_flags[static_cast<size_t>(row)] ^= flag_bit;
    alg_widget_invalidate(self);
}

void finish(alg_widget self, CodeEditor& editor, bool commit, bool focus,
            bool accept_condition, bool notify) {
    if (editor.readonly) commit = false;
    editor.pending_auto_close_tail.clear();
    editor.suppress_next_space = false;
    if (editor.editing_param) {
        finish_param_edit(self, editor, commit, focus, notify);
        return;
    }
    auto* cell = cell_at(editor, editor.row, editor.column);
    if (!cell) return;
    const int row = editor.row, col = editor.column;
    const char* raw = alg_widget_get_text(editor.input.widget);
    std::string text = raw ? raw : "";
    if (commit) {
        run_before_commit(self, editor, row, col, text);
    }
    const Declaration decl_kind = (editor.source_mode && row >= 0 &&
        static_cast<size_t>(row) < editor.declarations.size())
        ? editor.declarations[static_cast<size_t>(row)].kind : Declaration::None;
    if (editor.source_mode && commit && is_array_spec_column(decl_kind, col)) {
        const std::string_view trimmed = trim_source(text);
        if (is_valid_array_spec(trimmed)) {
            text = normalize_array_spec_input(trimmed, false);
        }
    } else if (editor.source_mode && commit && decl_kind == Declaration::None && col == 0 && !text.empty()) {
        if (code_style_flag(self, "code-auto-format", true)) {
            const std::string formatted = format_easy_statement(text);
            if (!formatted.empty() && !invalid_source_cell(editor, editor.source_blocks, row, col, formatted)) {
                text = formatted;
            }
        }
        // “.判断开始”显示为“判断”，序列化时写回完整关键字。
        for (const auto& sl : editor.source_lines) {
            if (sl.row != row) continue;
            if (!sl.source_directive_word.empty() && !sl.display_directive_word.empty()) {
                const std::string_view tv = trim_source(text);
                if (starts_with_directive(tv, sl.source_directive_word)) {
                    text = sl.display_directive_word + std::string(tv.substr(sl.source_directive_word.size()));
                }
            }
            break;
        }
    }
    const bool changed = text != cell->text;
    const auto error = editor.source_mode && changed && commit
        ? invalid_source_cell(editor, editor.source_blocks, row, col, text) : 0;
    editor.row = editor.column = -1;
    alg_widget_set_visible(editor.input.widget, 0);

    // 更换流控关键字时更新块边界。清空指令或改成普通语句时保留块内语句。
    bool is_directive_row = false;
    if (editor.source_mode && decl_kind == Declaration::None && col == 0) {
        for (const auto& sl : editor.source_lines) {
            if (sl.row == row) {
                is_directive_row = sl.prefix.ends_with('.');
                break;
            }
        }
    }
    if (editor.source_mode && commit && changed && error != 0 &&
        decl_kind == Declaration::None && col == 0 && is_directive_row) {
        const std::string_view tv = trim_source(text);
        if (!tv.empty() && tv.find_first_of("\r\n") == std::string_view::npos &&
            convert_flow_block_from_edit(self, editor, row, tv, focus, false, false)) {
            if (notify && editor.edit_end) editor.edit_end(self, editor.edit_end_user);
            return;
        }
        std::string plain_repl;
        bool allow_structural_replace = tv.empty() || is_empty_parens_only(tv);
        if (!allow_structural_replace && tv.find_first_of("\r\n") == std::string_view::npos) {
            std::string_view clean_tv = tv;
            if (clean_tv.starts_with('.')) clean_tv = trim_source(clean_tv.substr(1));
            if (clean_tv.empty() || is_empty_parens_only(clean_tv)) {
                allow_structural_replace = true;
            } else {
                plain_repl = code_style_flag(self, "code-auto-format", true)
                    ? format_easy_statement(clean_tv) : std::string{};
                if (plain_repl.empty()) plain_repl = std::string(clean_tv);
                allow_structural_replace = true;
            }
        }
        if (allow_structural_replace &&
            delete_or_replace_flow_directive_row(self, editor, row, plain_repl, focus, false)) {
            if (notify && editor.edit_end) editor.edit_end(self, editor.edit_end_user);
            return;
        }
    }

    if (editor.source_mode && commit && changed && !is_directive_row &&
        decl_kind == Declaration::None && col == 0 && !trim_source(text).empty() &&
        code_style_flag(self, "code-auto-close-pairs", true) &&
        expand_plain_row_to_flow_block(self, editor, row, text, focus)) {
        if (notify && editor.edit_end) editor.edit_end(self, editor.edit_end_user);
        return;
    }

    if (focus) alg_widget_set_focus(self);
    bool inserted = false;
    if (commit && !error && accept_condition && !editor.source_mode && !is_group_row(editor, row) &&
        col == 0 && algui_edit_box_caret(editor.input.widget) == algui_edit_box_length(editor.input.widget)) {
        inserted = insert_condition(self, editor, row, text);
        cell = cell_at(editor, row, col);
    }
    if (commit && changed && !error) {
        if (editor.source_mode) {
            const DeclarationRow dr = (row >= 0 && static_cast<size_t>(row) < editor.declarations.size())
                ? editor.declarations[static_cast<size_t>(row)] : DeclarationRow{};
            const Declaration eff_k = decl_effective_kind(dr.kind, dr.host_kind);
            const int attr_nc = decl_attr_name_cell(eff_k);
            if (attr_nc >= 0 && col == attr_nc) {
                const bool was_empty = trim_source(cell->text).empty();
                const bool now_empty = trim_source(text).empty();
                if (was_empty != now_empty || dr.kind == Declaration::Sub) {
                    const std::string rebuilt = serialize_source(editor, row, col, text);
                    const int target_r = (dr.kind == Declaration::Attribute && now_empty)
                        ? std::max(0, row - 1) : row;
                    const int target_c = (dr.kind == Declaration::Attribute && now_empty) ? attr_nc : col;
                    if (apply_rebuilt_source(self, editor, rebuilt, target_r, target_c, 0,
                                             false, false, std::string::npos, 0, focus)) {
                        if (notify && editor.edit_end) editor.edit_end(self, editor.edit_end_user);
                        return;
                    }
                }
            }
            push_undo_snapshot(editor);
        }
        cell->text = text;
        cell->spans.clear();
        cell->width_gen = 0;
        invalidate_source_cache(editor);
        if (editor.source_mode) {
            if (decl_kind != Declaration::None || is_directive_row) {
                editor.decl_scope_dirty = true;
            }
            editor.layout_dirty = true;
        }
        if (editor.change) editor.change(self, row, col, text.c_str(), editor.change_user);
    } else if (editor.source_mode && decl_kind != Declaration::None && (!commit || error != 0)) {
        editor.decl_scope_dirty = true;
        editor.layout_dirty = true;
    }
    if (inserted) edit_inserted_row(self, editor, row + 1);
    alg_widget_invalidate(self);
    if (notify && editor.source_mode && editor.preview) {
        const auto source = error ? serialize_source(editor, row, col, text) : serialize_source(editor);
        editor.preview(self, source.c_str(), error, editor.preview_user);
    }
    if (notify && editor.edit_end) editor.edit_end(self, editor.edit_end_user);
}

void sync_input(alg_widget self, CodeEditor& editor, const alg_rect& body) {
    if (editor.editing_param) {
        if (!editor.input.widget) return;
        const auto it = editor.param_tables.find(editor.active_param_row);
        const ExpandedParamTable* node = nullptr;
        int leaf_idx = -1;
        if (it == editor.param_tables.end() ||
            !find_param_table_and_index(it->second, editor.active_param_path, node, leaf_idx)) {
            finish_param_edit(self, editor, true, true);
            return;
        }
        const alg_rect raw_bounds = editor.editing_param_key
            ? param_key_cell_rect(editor, body, *node, leaf_idx)
            : param_value_cell_rect(editor, body, *node, leaf_idx);
        const alg_rect bounds = clip_input_rect_x(editor, body, raw_bounds);
        if (bounds.h <= 0 || bounds.w <= 0 ||
            bounds.y < body.y || bounds.y + bounds.h > body.y + editor.viewport.view_h) {
            finish_param_edit(self, editor, true, true);
            return;
        }
        alg_widget_set_bounds(editor.input.widget, &bounds);
        sync_input_style(self, editor, algui_edit_box_preedit(editor.input.widget, nullptr, 0) == 0);
        return;
    }
    if (editor.row < 0) return;
    if (editor.drag.cross_row ||
        (editor.drag.mode == DragMode::Cell && editor.drag.crossed_row)) {
        sync_input_style(self, editor, true);
        return;
    }
    alg_rect bounds = clip_input_rect_x(editor, body, cell_rect(editor, body, editor.row, editor.column));
    const bool grouped = is_group_row(editor, editor.row);
    if (grouped) {
        const float bottom = std::min(bounds.y + bounds.h, body.y + editor.viewport.view_h);
        bounds.y = std::max(bounds.y, body.y);
        bounds.h = bottom - bounds.y;
    }
    if ((!grouped && editor.slots[static_cast<size_t>(editor.row)] < 0) || bounds.h <= 0 ||
        bounds.y < body.y || bounds.y + bounds.h > body.y + editor.viewport.view_h ||
        bounds.w <= 0) {
        finish(self, editor, true, true);
        return;
    }
    alg_widget_set_bounds(editor.input.widget, &bounds);
    sync_input_style(self, editor, algui_edit_box_preedit(editor.input.widget, nullptr, 0) == 0);
}

void focus_flag_cell(alg_widget self, CodeEditor& editor, int row, int col, int sub) {
    if (!editor.source_mode || row < 0 || row >= static_cast<int>(editor.rows.size())) return;
    if (!is_flag_cell(editor, row, col)) return;
    const auto kind = editor.declarations[static_cast<size_t>(row)].kind;
    scroll_row_into_view(self, editor, row);
    clear_row_selection(editor);
    editor.active_row = row;
    editor.active_col = col;
    editor.active_flag_sub = std::clamp(sub, 0, flag_sub_count(kind, col) - 1);
    editor.flag_caret_phase_ms = 0.0f;
    editor.flag_caret_on = true;
    alg_widget_set_focus(self);
    editor.self_focused = true;
    alg_widget_request_frame(self, 530.0f);
    alg_widget_invalidate(self);
}

void focus_cell(alg_widget self, CodeEditor& editor, int target_row, int target_col,
                bool start_edit, float caret_x, bool select_all, bool focus_widget) {
    if (target_row < 0 || target_row >= static_cast<int>(editor.rows.size())) return;
    scroll_row_into_view(self, editor, target_row);
    const int col = pick_editable_col(editor, target_row, target_col, start_edit);
    editor.active_row = target_row;
    editor.active_col = col >= 0 ? col : 0;
    editor.active_flag_sub = 0;
    editor.range_sel_row = -1;
    editor.range_sel_byte_len = 0;
    clear_row_selection(editor);
    if (start_edit && col >= 0) {
        if (editor.cell_activate_cb &&
            editor.cell_activate_cb(self, target_row, col, 0, editor.cell_activate_user)) {
            if (focus_widget) {
                alg_widget_set_focus(self);
                editor.self_focused = true;
            }
            alg_widget_invalidate(self);
            return;
        }
        const alg_rect body = alg_widget_get_bounds(self);
        sync_view(self, editor, body);
        const alg_rect rect = cell_rect(editor, body, target_row, col);
        if (begin(self, editor, rect, target_row, col, caret_x)) {
            if (select_all) {
                algui_edit_box_set_selection(editor.input.widget, 0, algui_edit_box_length(editor.input.widget));
            }
        }
    } else {
        if (focus_widget) alg_widget_set_focus(self);
        if (editor.source_mode && col >= 0 && is_flag_cell(editor, target_row, col)) {
            editor.flag_caret_phase_ms = 0.0f;
            editor.flag_caret_on = true;
            if (focus_widget) {
                editor.self_focused = true;
                alg_widget_request_frame(self, 530.0f);
            }
        }
        alg_widget_invalidate(self);
    }
}

void step_tab_cell(alg_widget self, CodeEditor& editor, int cur_row, int cur_col,
                   bool backward, bool start_edit) {
    if (editor.visible.empty()) return;
    const int cur_slot = (cur_row >= 0 && cur_row < static_cast<int>(editor.slots.size()))
        ? editor.slots[static_cast<size_t>(cur_row)] : -1;
    if (cur_slot < 0) return;
    if (editor.source_mode && editor.row < 0 && !editor.editing_param &&
        cur_row >= 0 && cur_row < static_cast<int>(editor.declarations.size()) &&
        editor.declarations[static_cast<size_t>(cur_row)].kind == Declaration::Param &&
        cur_col == col_index(ParamCol::Flags)) {
        if (!backward && editor.active_flag_sub < col_index(ParamFlagSub::Count) - 1) {
            focus_flag_cell(self, editor, cur_row, col_index(ParamCol::Flags), editor.active_flag_sub + 1);
            return;
        }
        if (backward && editor.active_flag_sub > 0) {
            focus_flag_cell(self, editor, cur_row, col_index(ParamCol::Flags), editor.active_flag_sub - 1);
            return;
        }
    }
    const auto target = tab_destination(editor, editor.visible, cur_slot, cur_col, backward);
    if (!target) return;
    const auto [row, col] = *target;
    const auto kind = editor.source_mode ? editor.declarations[static_cast<size_t>(row)].kind : Declaration::None;
    if (editor.source_mode && is_flag_cell(editor, row, col)) {
        const int sub = (kind == Declaration::Param && col == col_index(ParamCol::Flags) && backward)
            ? (col_index(ParamFlagSub::Count) - 1) : col_index(ParamFlagSub::ByRef);
        focus_flag_cell(self, editor, row, col, sub);
        return;
    }
    const bool select_decl = editor.source_mode && kind != Declaration::None;
    focus_cell(self, editor, row, col, start_edit, 1e6f, select_decl);
}

bool toggle_flag_cell(alg_widget self, CodeEditor& editor, int row, int col, int flag_sub) {
    if (editor.readonly) return false;
    auto* cell = cell_at(editor, row, col);
    if (!cell || !cell->editable || !editor.source_mode) return false;
    const auto& data = editor.declarations[static_cast<size_t>(row)];
    if (!is_flag_cell(editor, row, col)) return false;
    const int sub = std::clamp(flag_sub, 0, flag_sub_count(data.kind, col) - 1);
    push_undo_snapshot(editor);
    if (data.kind == Declaration::Param && col == col_index(ParamCol::Flags)) {
        const char* flags[] = {"参考", "可空", "数组"};
        bool has[3] = {
            flag_sub_is_checked(editor, row, col, col_index(ParamFlagSub::ByRef)),
            flag_sub_is_checked(editor, row, col, col_index(ParamFlagSub::Optional)),
            flag_sub_is_checked(editor, row, col, col_index(ParamFlagSub::Array))
        };
        has[sub] = !has[sub];
        std::string out;
        for (int i = 0; i < 3; ++i) {
            if (!has[i]) continue;
            if (!out.empty()) out += ' ';
            out += flags[i];
        }
        cell->text = std::move(out);
    } else {
        const char* flag = single_flag_label(data.kind, col);
        const bool present = flag_sub_is_checked(editor, row, col, 0);
        cell->text = present ? "" : flag;
    }
    cell->spans.clear();
    cell->width_gen = 0;
    invalidate_source_cache(editor);
    editor.layout_dirty = true;
    editor.active_row = row;
    editor.active_col = col;
    editor.active_flag_sub = sub;
    editor.flag_caret_phase_ms = 0.0f;
    editor.flag_caret_on = true;
    clear_row_selection(editor);
    alg_widget_set_focus(self);
    editor.self_focused = true;
    alg_widget_request_frame(self, 530.0f);
    if (editor.change) editor.change(self, row, col, cell->text.c_str(), editor.change_user);
    notify_source_preview(self, editor, 0);
    alg_widget_invalidate(self);
    return true;
}

void notify_caret_change(alg_widget self, CodeEditor& editor) {
    if (!editor.input.widget) return;
    alg_widget_invalidate(self);
    if (!editor.caret_change) return;
    const int r = editor.editing_param ? editor.active_param_row : editor.row;
    const int c_col = editor.editing_param ? 0 : editor.column;
    if (r < 0) return;
    const char* raw = alg_widget_get_text(editor.input.widget);
    const std::string_view text = raw ? raw : "";
    const auto b = edit_offsets(text);
    const int32_t c = std::clamp(algui_edit_box_caret(editor.input.widget), 0, static_cast<int32_t>(b.size()) - 1);
    const int32_t caret_byte = static_cast<int32_t>(b[static_cast<size_t>(c)]);
    editor.caret_change(self, r, c_col, caret_byte, raw ? raw : "", editor.caret_change_user);
}

int32_t normalize_key_code(int32_t kc) {
#ifndef _WIN32
    if (kc >= 'a' && kc <= 'z') return kc - 'a' + 'A';
#endif
    if (kc >= 0xFFBE && kc <= 0xFFC9) return 0x70 + (kc - 0xFFBE); // X11 F1..F12 -> VK_F1..VK_F12
    if (kc == 0xFF63 || kc == 0xFF9E) return 0x2D;                // X11 Insert -> VK_INSERT
    if (kc == 0xBF || kc == 0x1F) return '/';                     // VK_OEM_2 / Ctrl+/ -> '/'
    return kc;
}

void arm_ctrl_char_suppression(CodeEditor& editor, int32_t norm_kc, int32_t ctrl, int32_t alt) {
    if (ctrl && !alt) {
        if (norm_kc >= 'A' && norm_kc <= 'Z') {
            editor.suppress_ctrl_char = static_cast<uint8_t>(norm_kc - 'A' + 1);
        } else if (norm_kc == '/') {
            editor.suppress_ctrl_char = 0x1Fu;
        } else if (norm_kc == '=' || norm_kc == '+' || norm_kc == 0xBB ||
                   norm_kc == 0x6B || norm_kc == 0xFFAB) {
            editor.suppress_ctrl_char = '=';
        }
    }
}

bool consume_suppressed_ctrl_char(CodeEditor& editor, const char* text_utf8, int32_t ctrl, int32_t alt) {
    if (editor.suppress_ctrl_char == 0) return false;
    const uint8_t expected = editor.suppress_ctrl_char;
    editor.suppress_ctrl_char = 0;
    if (ctrl && !alt && text_utf8 && text_utf8[0]) {
        const unsigned char ch = static_cast<unsigned char>(text_utf8[0]);
        if (ch == expected ||
            (expected == 0x1Fu && ch == '/') ||
            (expected == '=' && (ch == '=' || ch == '+'))) return true;
    }
    return false;
}

std::string filter_cell_insert_text(alg_widget input, Declaration kind, int col,
                                    std::string_view raw, bool& out_rejected_all) {
    out_rejected_all = false;
    if (is_array_spec_column(kind, col)) {
        const std::string filtered = normalize_array_spec_input(raw, false);
        if (filtered.empty()) {
            out_rejected_all = true;
            return {};
        }
        const char* cur_raw = input ? alg_widget_get_text(input) : nullptr;
        const std::string_view cur = cur_raw ? cur_raw : "";
        int32_t s = 0, e = 0;
        if (input) algui_edit_box_selection(input, &s, &e);
        if (s > e) std::swap(s, e);
        const auto b = edit_offsets(cur);
        const size_t lo = b[std::min<size_t>(static_cast<size_t>(std::max(0, s)), b.size() - 1)];
        const size_t hi = b[std::min<size_t>(static_cast<size_t>(std::max(0, e)), b.size() - 1)];
        int existing_commas = 0;
        for (size_t i = 0; i < cur.size(); ++i) {
            if (i >= lo && i < hi) continue;
            if (cur[i] == ',') ++existing_commas;
        }
        constexpr int kMaxCommas = 126; // Up to 127 dimensions
        std::string capped;
        capped.reserve(filtered.size());
        int total_commas = existing_commas;
        for (char ch : filtered) {
            if (ch == ',') {
                if (total_commas >= kMaxCommas) continue;
                ++total_commas;
            }
            capped.push_back(ch);
        }
        if (capped.empty()) {
            out_rejected_all = true;
            return {};
        }
        return capped;
    }
    if (is_decl_name_column(kind, col)) {
        std::string filtered;
        filtered.reserve(raw.size());
        for (size_t i = 0; i < raw.size();) {
            const uint32_t cp = decode_codepoint(raw, i);
            const size_t next = next_codepoint(raw, i);
            if (is_decl_ident_codepoint(cp)) {
                filtered.append(raw.data() + i, next - i);
            }
            i = next;
        }
        if (filtered.empty()) {
            out_rejected_all = true;
            return {};
        }
        return filtered;
    }
    if (is_decl_type_column(kind, col)) {
        std::string filtered;
        filtered.reserve(raw.size());
        for (size_t i = 0; i < raw.size();) {
            const uint32_t cp = decode_codepoint(raw, i);
            const size_t next = next_codepoint(raw, i);
            if (cp != ',' && cp != 0xFF0Cu && cp != '\r' && cp != '\n') {
                filtered.append(raw.data() + i, next - i);
            }
            i = next;
        }
        if (filtered.empty()) {
            out_rejected_all = true;
            return {};
        }
        return filtered;
    }
    return std::string(raw);
}

bool handle_column_text_input(alg_widget self, CodeEditor& editor, std::string_view text_utf8) {
    if (!editor.source_mode || editor.row < 0 || !editor.input.widget) return false;
    const Declaration kind = editor.declarations[static_cast<size_t>(editor.row)].kind;
    const int col = editor.column;
    if (is_array_spec_column(kind, col) || is_decl_name_column(kind, col) ||
        is_decl_type_column(kind, col)) {
        bool rejected = false;
        const std::string filtered = filter_cell_insert_text(editor.input.widget, kind, col, text_utf8, rejected);
        if (rejected) return true;
        if (filtered == text_utf8) return false;
        algui_edit_box_insert_text(editor.input.widget, filtered.c_str());
        return true;
    }
    if (kind == Declaration::None && col == 0) {
        return handle_auto_pair(self, editor, text_utf8);
    }
    return false;
}

bool ensure_input_widget(alg_widget self, CodeEditor& editor, const alg_rect& bounds) {
    if (editor.input.widget) return true;
    editor.input.widget = alg_widget_create_ex(self, ALGUI_CLASS_EDIT_BOX, &bounds);
    if (!editor.input.widget) return false;
    algui_edit_box_set_readonly(editor.input.widget, editor.readonly);
    algui_edit_box_on_change(editor.input.widget, input_changed, alg_widget_to_user(self));
    algui_edit_box_on_caret_change(editor.input.widget, input_caret_changed, alg_widget_to_user(self));
    algui_edit_box_on_drag(editor.input.widget, input_drag, alg_widget_to_user(self));
    alg_widget_set_style_color_all(editor.input.widget, ALG_STYLE_BACKGROUND, {0, 0, 0, 0});
    alg_widget_set_style_color_all(editor.input.widget, ALG_STYLE_BORDER_COLOR, {0, 0, 0, 0});
    alg_widget_set_style_number(editor.input.widget, ALG_STYLE_BORDER_WIDTH, 0, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(editor.input.widget, ALG_STYLE_BORDER_RADIUS, 0, ALG_STYLE_ANY_STATE);
    algui_edit_box_on_text_filter(editor.input.widget, input_filter, alg_widget_to_user(self));
    algui_edit_box_on_key_code(editor.input.widget, input_key, alg_widget_to_user(self));
    alg_widget_on_focus(editor.input.widget, input_focus, alg_widget_to_user(self));
    algui_edit_box_on_context_menu(editor.input.widget, input_context_menu, alg_widget_to_user(self));
    return true;
}

bool begin(alg_widget self, CodeEditor& editor, const alg_rect& bounds, int row, int col, float x) {
    if (editor.editing_param) finish_param_edit(self, editor, true, false, false);
    editor.active_param_label = false;
    auto* cell = cell_at(editor, row, col);
    if (!cell || !cell->editable) return false;
    if (!ensure_input_widget(self, editor, bounds)) return false;
    sync_input_style(self, editor, true);
    alg_widget_set_style_number(editor.input.widget, ALG_STYLE_PADDING_X, cell_padding(editor, row), ALG_STYLE_ANY_STATE);
    const bool is_stmt = editor.source_mode &&
                         static_cast<size_t>(row) < editor.declarations.size() &&
                         editor.declarations[static_cast<size_t>(row)].kind == Declaration::None;
    alg_widget_set_style_number(editor.input.widget, ALG_STYLE_PADDING_Y, is_stmt ? 0.0f : 1.0f, ALG_STYLE_ANY_STATE);
    editor.row = row;
    editor.column = col;
    editor.active_row = row;
    editor.active_col = col;
    editor.active_flag_sub = 0;
    editor.range_sel_row = -1;
    editor.range_sel_byte_len = 0;
    editor.active_param_row = -1;
    editor.active_param_path.clear();
    editor.editing_param = false;
    editor.goal_x = -1.0f;
    editor.pending_auto_close_tail.clear();
    alg_rect clipped_bounds = bounds;
    {
        const alg_rect body = alg_widget_get_bounds(self);
        const alg_rect clipped = clip_input_rect_x(editor, body, bounds);
        clipped_bounds.x = clipped.x;
        if (clipped.w > 0.0f) clipped_bounds.w = clipped.w;
    }
    alg_widget_set_bounds(editor.input.widget, &clipped_bounds);
    alg_widget_set_text(editor.input.widget, cell->text.c_str());
    if (editor.source_mode && !is_stmt) {
        sync_live_edit_layout(self, editor, false);
    }
    algui_edit_box_empty_undo(editor.input.widget);
    alg_widget_set_visible(editor.input.widget, 1);
    alg_widget_set_focus(editor.input.widget);
    algui_edit_box_set_caret(editor.input.widget, edit_caret_at_x(self, cell->text, x));
    notify_caret_change(self, editor);
    alg_widget_invalidate(self);
    return true;
}

void select_easy_word_in_input(alg_widget self, CodeEditor& editor, float local_x) {
    if (!editor.input.widget) return;
    const char* raw = alg_widget_get_text(editor.input.widget);
    const std::string text = raw ? raw : "";
    if (text.empty()) return;
    std::vector<size_t> breaks;
    std::vector<float> positions;
    const bool shaped = measure_grapheme_xs(self, text, breaks, positions);
    const int32_t cp_count = static_cast<int32_t>(breaks.size()) - 1;
    if (cp_count <= 0) return;

    int32_t idx = cp_count - 1;
    if (local_x <= 0.0f) {
        idx = 0;
    } else if (shaped) {
        if (local_x > positions.back() + 6.0f) {
            algui_edit_box_set_caret(editor.input.widget, cp_count);
            notify_caret_change(self, editor);
            alg_widget_invalidate(self);
            return;
        }
        idx = cp_count - 1;
        for (int32_t i = 0; i < cp_count; ++i) {
            if (local_x < positions[static_cast<size_t>(i + 1)]) {
                idx = i;
                break;
            }
        }
    }

    const auto cp_at = [&](int32_t i) -> uint32_t {
        return decode_codepoint(text, breaks[static_cast<size_t>(i)]);
    };
    const auto is_digit = [](uint32_t c) noexcept -> bool {
        return c >= '0' && c <= '9';
    };
    const auto is_space = [](uint32_t c) noexcept -> bool {
        return c == ' ' || c == '\t' || c == 0x3000u;
    };
    const auto pure_digits = [&](int32_t a, int32_t b) -> bool {
        if (a >= b) return false;
        for (int32_t i = a; i < b; ++i) {
            if (!is_digit(cp_at(i))) return false;
        }
        return true;
    };

    const uint32_t cp = cp_at(idx);
    int32_t lo = idx;
    int32_t hi = idx + 1;

    if (cp == '#' && idx + 1 < cp_count && is_easy_ident_cp(cp_at(idx + 1))) {
        hi = idx + 1;
        while (hi < cp_count && is_easy_ident_cp(cp_at(hi))) ++hi;
    } else if (cp == '.' && idx > 0 && idx + 1 < cp_count &&
               is_digit(cp_at(idx - 1)) && is_digit(cp_at(idx + 1))) {
        int32_t l = idx;
        while (l > 0 && is_easy_ident_cp(cp_at(l - 1))) --l;
        int32_t r = idx + 1;
        while (r < cp_count && is_easy_ident_cp(cp_at(r))) ++r;
        if (pure_digits(l, idx) && pure_digits(idx + 1, r)) {
            lo = l;
            hi = r;
        }
    } else if (is_easy_ident_cp(cp)) {
        while (lo > 0 && is_easy_ident_cp(cp_at(lo - 1))) --lo;
        while (hi < cp_count && is_easy_ident_cp(cp_at(hi))) ++hi;
        if (pure_digits(lo, hi)) {
            if (hi + 1 < cp_count && cp_at(hi) == '.' && is_digit(cp_at(hi + 1))) {
                int32_t r = hi + 1;
                while (r < cp_count && is_easy_ident_cp(cp_at(r))) ++r;
                if (pure_digits(hi + 1, r)) hi = r;
            } else if (lo >= 2 && cp_at(lo - 1) == '.' && is_digit(cp_at(lo - 2))) {
                int32_t l = lo - 1;
                while (l > 0 && is_easy_ident_cp(cp_at(l - 1))) --l;
                if (pure_digits(l, lo - 1)) lo = l;
            }
        } else if (lo > 0 && cp_at(lo - 1) == '#') {
            --lo;
        }
    } else if (is_space(cp)) {
        while (lo > 0 && is_space(cp_at(lo - 1))) --lo;
        while (hi < cp_count && is_space(cp_at(hi))) ++hi;
    }

    algui_edit_box_set_selection(editor.input.widget, lo, hi);
    notify_caret_change(self, editor);
    alg_widget_invalidate(self);
}

void install_source(alg_widget widget, CodeEditor* editor, SourceDocument& parsed) {
    finish(widget, *editor, false, false, false, false);
    SourceDocument& document = *editor;
    document = std::move(parsed);
    editor->groups.clear();
    editor->pending_auto_close_tail.clear();
    clear_row_selection(*editor);
    if (editor->rows.empty()) {
        editor->active_row = -1;
        editor->active_col = 0;
    } else if (editor->active_row >= static_cast<int>(editor->rows.size())) {
        editor->active_row = static_cast<int>(editor->rows.size()) - 1;
    }
    editor->source_mode = true;
    editor->decl_scope_dirty = true;
    invalidate_source_cache(*editor);
    editor->layout_dirty = true;
    alg_widget_invalidate(widget);
}

size_t source_line_index_of(const CodeEditor& editor, int row) {
    for (size_t i = 0; i < editor.source_lines.size(); ++i) {
        if (editor.source_lines[i].row == row) return i;
    }
    return std::string::npos;
}

bool line_byte_bounds(std::string_view source, bool bom, size_t line_idx,
                      size_t& out_start, size_t& out_content_end, size_t& out_eol_end) {
    size_t pos = bom ? 3 : 0;
    for (size_t i = 0; i < line_idx; ++i) {
        const size_t nl = source.find('\n', pos);
        if (nl == std::string_view::npos) return false;
        pos = nl + 1;
    }
    if (pos > source.size()) return false;
    out_start = pos;
    const size_t nl = source.find('\n', pos);
    if (nl == std::string_view::npos) {
        out_eol_end = source.size();
        out_content_end = (out_eol_end > out_start && source[out_eol_end - 1] == '\r')
            ? out_eol_end - 1 : out_eol_end;
    } else {
        out_eol_end = nl + 1;
        out_content_end = (nl > out_start && source[nl - 1] == '\r') ? nl - 1 : nl;
    }
    return true;
}

std::string detect_source_eol(std::string_view source) {
    const size_t nl = source.find('\n');
    return (nl != std::string_view::npos && nl > 0 && source[nl - 1] == '\r') ? "\r\n" : "\n";
}

bool is_deletable_declaration(Declaration k) {
    return k == Declaration::Local || k == Declaration::Param ||
           k == Declaration::AssemblyVar || k == Declaration::Global ||
           k == Declaration::Member || k == Declaration::Constant ||
           k == Declaration::DllParam || k == Declaration::Resource;
}

bool is_plain_statement_line(const CodeEditor& editor, size_t line_idx) {
    if (line_idx >= editor.source_lines.size()) return false;
    const auto& ln = editor.source_lines[line_idx];
    if (ln.row < 0 || ln.row >= static_cast<int>(editor.declarations.size())) return false;
    if (editor.declarations[static_cast<size_t>(ln.row)].kind != Declaration::None) return false;
    if (ln.prefix.ends_with('.')) return false;
    return true;
}

std::vector<size_t> edit_grapheme_offsets(std::string_view text) {
    return edit_offsets(text);
}

void set_edit_caret_byte(alg_widget input, size_t byte_offset) {
    const char* raw = alg_widget_get_text(input);
    const std::string_view tv = raw ? raw : "";
    const auto b = edit_offsets(tv);
    const auto it = std::lower_bound(b.begin(), b.end(), std::min(byte_offset, tv.size()));
    const int32_t cl = static_cast<int32_t>(std::min<size_t>(
        static_cast<size_t>(it - b.begin()), b.empty() ? 0 : b.size() - 1));
    algui_edit_box_set_caret(input, cl);
}

} // namespace algui::code_editor
