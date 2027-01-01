#include "code_editor_internal.h"

#include "../base/edit_line.h"

#include <cmath>
#include <cstring>

namespace algui::code_editor {

bool handle_editor_ctrl_text(alg_widget self, CodeEditor& editor, const char* text_utf8,
                             int32_t shift, int32_t ctrl, int32_t alt, bool edit_mode) {
    if (consume_suppressed_ctrl_char(editor, text_utf8, ctrl, alt)) return true;
    if (!ctrl || alt || !text_utf8 || !text_utf8[0]) return false;
    const unsigned char ch = static_cast<unsigned char>(text_utf8[0]);
    // 区分 Backspace、Tab、LF、CR 和 Ctrl+H、Ctrl+I、Ctrl+J、Ctrl+M。
    if (ch == 0x08u || ch == 0x09u || ch == 0x0Au || ch == 0x0Du) return true;
    int32_t mapped_kc = 0;
    if (ch >= 0x01u && ch <= 0x1Au) mapped_kc = 'A' + static_cast<int32_t>(ch - 1);
    else if (ch == 0x1Fu || ch == '/') mapped_kc = '/';
    else if (ch == '=' || ch == '+') mapped_kc = '=';
    if (mapped_kc == 0) return false;
    const bool handled = handle_editor_shortcuts(self, editor, ALG_KEY_NONE, mapped_kc, shift, ctrl, alt, edit_mode);
    editor.suppress_ctrl_char = 0;
    return handled;
}

int32_t handle_code_editor_key_down(alg_widget self, CodeEditor& editor,
                                    const alg_widget_event_info* info, const alg_rect& body) {
    dismiss_hover(self, editor);
    clear_ctrl_link_hover(self, editor);
    const bool is_shift_f10 = (info->key_code == 0x79 || info->key_code == 0xFFC7) &&
                              info->shift && !info->ctrl && !info->alt;
    const bool is_apps_key = (info->key_code == 0x5D || info->key_code == 0xFF67) &&
                             !info->shift && !info->ctrl && !info->alt;
    if ((is_shift_f10 || is_apps_key) && editor.context_menu_cb) {
        return dispatch_code_context_menu(self, editor, body, -1.0f, -1.0f, true);
    }
    if (handle_editor_shortcuts(self, editor, info->key, info->key_code,
                                info->shift, info->ctrl, info->alt, false)) {
        return 1;
    }
    if (editor.visible.empty()) return 0;
    const int cur_row = editor.active_row >= 0 ? editor.active_row : editor.visible.front();
    const float step = std::max(1.0f, editor.viewport.step);
    const int page = std::max(1, static_cast<int>(editor.viewport.view_h / step) - 2);
    const auto move_row = [&](int target_row) {
        if (target_row < 0) return;
        if (info->shift) {
            const int anchor = editor.selection.anchor >= 0 ? editor.selection.anchor : cur_row;
            set_single_row_range(editor, anchor, target_row);
        } else {
            clear_row_selection(editor);
        }
        editor.active_row = target_row;
        editor.active_flag_sub = 0;
        if (!info->shift && is_active_flag_cell(editor)) {
            editor.flag_caret_phase_ms = 0.0f;
            editor.flag_caret_on = true;
            if (editor.self_focused) alg_widget_request_frame(self, 530.0f);
        }
        scroll_row_into_view(self, editor, target_row);
        alg_widget_invalidate(self);
    };
    if (info->alt) return 0;
    switch (info->key) {
        case ALG_KEY_UP:
            move_row(step_visible_row(editor, cur_row, -1));
            return 1;
        case ALG_KEY_DOWN:
            move_row(step_visible_row(editor, cur_row, 1));
            return 1;
        case ALG_KEY_PAGE_UP:
            move_row(step_visible_row(editor, cur_row, -page));
            return 1;
        case ALG_KEY_PAGE_DOWN:
            move_row(step_visible_row(editor, cur_row, page));
            return 1;
        case ALG_KEY_HOME:
            move_row(editor.visible.front());
            return 1;
        case ALG_KEY_END:
            move_row(editor.visible.back());
            return 1;
        case ALG_KEY_LEFT:
        case ALG_KEY_RIGHT: {
            const int ncols = static_cast<int>(editor.rows[static_cast<size_t>(cur_row)].size());
            if (ncols > 0) {
                const int dir = (info->key == ALG_KEY_LEFT) ? -1 : 1;
                const auto kind = editor.source_mode
                    ? editor.declarations[static_cast<size_t>(cur_row)].kind : Declaration::None;
                if (is_active_flag_cell(editor) && kind == Declaration::Param &&
                    editor.active_col == col_index(ParamCol::Flags)) {
                    const int next_sub = editor.active_flag_sub + dir;
                    if (next_sub >= 0 && next_sub < col_index(ParamFlagSub::Count)) {
                        focus_flag_cell(self, editor, cur_row, col_index(ParamCol::Flags), next_sub);
                        return 1;
                    }
                }
                clear_row_selection(editor);
                const int next_col = std::clamp(editor.active_col + dir, 0, ncols - 1);
                if (editor.source_mode && is_flag_cell(editor, cur_row, next_col) &&
                    editor.rows[static_cast<size_t>(cur_row)][static_cast<size_t>(next_col)].editable) {
                    const int sub = (dir < 0) ? (flag_sub_count(kind, next_col) - 1) : 0;
                    focus_flag_cell(self, editor, cur_row, next_col, sub);
                    return 1;
                }
                editor.active_row = cur_row;
                editor.active_col = next_col;
                editor.active_flag_sub = 0;
                alg_widget_invalidate(self);
            }
            return 1;
        }
        case ALG_KEY_TAB:
            if (!info->ctrl && !info->alt) {
                const bool start_edit = is_active_flag_cell(editor) ||
                    (editor.active_row >= 0 && !has_row_selection(editor));
                step_tab_cell(self, editor, cur_row, editor.active_col, info->shift != 0, start_edit);
                return 1;
            }
            return 0;
        case ALG_KEY_BACKSPACE:
        case ALG_KEY_DELETE: {
            if (editor.source_mode && !info->ctrl && !info->alt) {
                if (has_row_selection(editor)) {
                    const auto ranges = editor.selection.ranges;
                    if (delete_selected_ranges(self, editor, ranges)) return 1;
                } else if (is_active_flag_cell(editor)) {
                    return 1;
                } else if (delete_selected_rows(self, editor, cur_row, cur_row)) {
                    return 1;
                }
            }
            return 0;
        }
        case ALG_KEY_ENTER: {
            if (is_active_flag_cell(editor)) {
                if (!editor.readonly) {
                    insert_after_declaration_row_on_enter(self, editor, cur_row, editor.active_col);
                }
                return 1;
            }
            if (editor.cell_activate_cb &&
                editor.cell_activate_cb(self, cur_row, editor.active_col, 2, editor.cell_activate_user)) {
                return 1;
            }
            if (is_synthetic_blank_landing(editor, cur_row)) {
                (void)materialize_blank_landing(self, editor, cur_row, true);
            } else {
                focus_cell(self, editor, cur_row, editor.active_col, true);
            }
            return 1;
        }
        case ALG_KEY_ESCAPE: {
            if (has_row_selection(editor)) {
                clear_row_selection(editor);
                alg_widget_invalidate(self);
                return 1;
            }
            return 0;
        }
        case ALG_KEY_SPACE: {
            if (info->ctrl && is_foldable_row(editor, cur_row)) {
                algui_code_editor_toggle_fold(self, cur_row);
                return 1;
            }
            if (is_active_flag_cell(editor)) {
                toggle_flag_cell(self, editor, cur_row, editor.active_col, editor.active_flag_sub);
                return 1;
            }
            return 0;
        }
        default:
            return 0;
    }
}

int32_t handle_code_editor_text_input(alg_widget self, CodeEditor& editor,
                                      const alg_widget_event_info* info) {
    dismiss_hover(self, editor);
    if (!info->text_utf8 || !info->text_utf8[0]) return 0;
    if (handle_editor_ctrl_text(self, editor, info->text_utf8,
                                info->shift, info->ctrl, info->alt, false)) {
        return 1;
    }
    if (editor.readonly) return 1;
    if (info->ctrl && !info->alt) return 0;
    // 行选中态下直接打字：若选中语句行则替换选区并落入新行，否则进入单元格编辑
    if (!info->ctrl && !info->alt && !editor.visible.empty()) {
        const unsigned char lead = static_cast<unsigned char>(info->text_utf8[0]);
        if (lead >= 0x20u && lead != 0x7Fu) {
            if (editor.source_mode && has_row_selection(editor) &&
                replace_row_selection_with_text(self, editor, info->text_utf8)) {
                return 1;
            }
            if (editor.source_mode && !has_row_selection(editor) && is_active_flag_cell(editor)) {
                return 1;
            }
            const int target_row = editor.active_row >= 0 ? editor.active_row : editor.visible.front();
            const int target_col = editor.active_col >= 0 ? editor.active_col : 0;
            if (editor.cell_activate_cb &&
                editor.cell_activate_cb(self, target_row, target_col, 0, editor.cell_activate_user)) {
                return 1;
            }
            if (is_synthetic_blank_landing(editor, target_row)) {
                (void)materialize_blank_landing(self, editor, target_row, true);
            } else {
                focus_cell(self, editor, target_row, target_col, true, 1e6f);
            }
            if (editor.row >= 0 && editor.input.widget) {
                if (alg_window win = alg_widget_window(self)) {
                    alg_window_inject_text(win, info->text_utf8);
                }
                return 1;
            }
        }
    }
    return 0;
}

bool handle_editor_shortcuts(alg_widget self, CodeEditor& editor, int32_t key, int32_t raw_key_code,
                             int32_t shift, int32_t ctrl, int32_t alt, bool edit_mode) {
    editor.suppress_ctrl_char = 0;
    editor.suppress_next_space = false;
    const int32_t norm_kc = normalize_key_code(raw_key_code);
    if (editor.readonly) {
        if (key == ALG_KEY_BACKSPACE || key == ALG_KEY_DELETE || key == ALG_KEY_ENTER ||
            (norm_kc == 0x2D && (!ctrl || shift)) || norm_kc == 0x79) return true;
        const bool copy_or_select = ctrl && !shift && !alt &&
            (norm_kc == 'A' || norm_kc == 'C' || norm_kc == 0x2D);
        const bool navigate = key == ALG_KEY_UP || key == ALG_KEY_DOWN ||
            key == ALG_KEY_LEFT || key == ALG_KEY_RIGHT || norm_kc == 0x78 ||
            norm_kc == 0x71 || norm_kc == 0x75 ||
            (ctrl && !alt && (norm_kc == '=' || norm_kc == '+' || norm_kc == 0xBB ||
                              norm_kc == 0x6B || norm_kc == 0xFFAB));
        if (!copy_or_select && !navigate) return false;
    }
    if (editor.key_code_preview &&
        editor.key_code_preview(self, key, norm_kc, shift, ctrl, alt, editor.key_code_preview_user)) {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        if (key == ALG_KEY_SPACE && !ctrl && !alt) editor.suppress_next_space = true;
        return true;
    }
    if (editor.key_preview &&
        editor.key_preview(self, key, shift, ctrl, alt, editor.key_preview_user)) {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        if (key == ALG_KEY_SPACE && !ctrl && !alt) editor.suppress_next_space = true;
        return true;
    }

    const auto active_row_or_first = [&]() -> int {
        if (edit_mode && editor.row >= 0) return editor.row;
        if (editor.active_row >= 0) return editor.active_row;
        return editor.visible.empty() ? -1 : editor.visible.front();
    };
    const auto active_range = [&](int& lo, int& hi) -> bool {
        if (!edit_mode && has_row_selection(editor)) {
            lo = editor.selection.ranges.front().first;
            hi = editor.selection.ranges.back().last;
            return true;
        }
        const int r = active_row_or_first();
        if (r < 0) return false;
        lo = hi = r;
        return true;
    };

    // Undo / Redo: Ctrl+Z, Alt+Backspace, Ctrl+Y, Ctrl+Shift+Z
    if ((!shift && ctrl && !alt && norm_kc == 'Z') ||
        (!shift && !ctrl && alt && key == ALG_KEY_BACKSPACE)) {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        algui_code_editor_undo(self);
        return true;
    }
    if ((!shift && ctrl && !alt && norm_kc == 'Y') ||
        (shift && ctrl && !alt && norm_kc == 'Z')) {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        algui_code_editor_redo(self);
        return true;
    }
    // Insert param: Ctrl+Shift+A / Ctrl+Alt+P
    if (editor.source_mode &&
        ((shift && ctrl && !alt && norm_kc == 'A') ||
         (!shift && ctrl && alt && norm_kc == 'P'))) {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        insert_param_in_current_sub(self, editor);
        return true;
    }
    // Insert local variable: Ctrl+L
    if (editor.source_mode && !shift && ctrl && !alt && norm_kc == 'L') {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        insert_local_variable_in_current_sub(self, editor);
        return true;
    }
    // Comment (Ctrl+K), Uncomment (Ctrl+M), Toggle comment (Ctrl+/)
    if (editor.source_mode && !shift && ctrl && !alt &&
        (norm_kc == 'K' || norm_kc == 'M' || norm_kc == '/')) {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        const CommentOp op = norm_kc == 'K' ? CommentOp::Comment
                           : norm_kc == 'M' ? CommentOp::Uncomment
                                            : CommentOp::Toggle;
        if (!edit_mode && has_row_selection(editor)) {
            const auto ranges = editor.selection.ranges;
            for (const auto& r : ranges) {
                apply_comment_rows(self, editor, r.first, r.last, op, false);
            }
        } else {
            int lo = -1, hi = -1;
            if (active_range(lo, hi)) {
                apply_comment_rows(self, editor, lo, hi, op, edit_mode);
            }
        }
        return true;
    }
    // Duplicate current row: Ctrl+D
    if (editor.source_mode && !shift && ctrl && !alt && norm_kc == 'D') {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        duplicate_current_row(self, editor, edit_mode);
        return true;
    }
    // 在展开的参数格中只全选该格，其他位置全选整页。
    if (!shift && ctrl && !alt && norm_kc == 'A') {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        if (editor.editing_param && editor.input.widget) {
            algui_edit_box_select_all(editor.input.widget);
            notify_caret_change(self, editor);
        } else {
            select_all_rows(self, editor);
        }
        return true;
    }
    // Copy: Ctrl+C / Ctrl+Insert
    if (!shift && ctrl && !alt && (norm_kc == 'C' || norm_kc == 0x2D)) {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        copy_selection_action(self, editor, edit_mode);
        return true;
    }
    // Cut: Ctrl+X / Shift+Delete
    if ((!shift && ctrl && !alt && norm_kc == 'X') ||
        (shift && !ctrl && !alt && key == ALG_KEY_DELETE)) {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        cut_selection_action(self, editor, edit_mode, true);
        return true;
    }
    // Paste: Ctrl+V / Shift+Insert
    if ((!shift && ctrl && !alt && norm_kc == 'V') ||
        (shift && !ctrl && !alt && norm_kc == 0x2D)) {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        return handle_editor_paste(self, editor, edit_mode);
    }
    // Insert blank row / same-kind declaration before current row: bare Insert
    if (editor.source_mode && !shift && !ctrl && !alt && norm_kc == 0x2D) {
        insert_before_current_row(self, editor);
        return true;
    }
    // Delete current/selected rows: bare F10
    if (editor.source_mode && !shift && !ctrl && !alt && norm_kc == 0x79) {
        delete_selection_action(self, editor, true);
        return true;
    }
    // Commit & validate current line: Shift+Enter
    if (editor.source_mode && shift && !ctrl && !alt && key == ALG_KEY_ENTER) {
        if (edit_mode) {
            finish(self, editor, true, true, false, true);
        } else {
            notify_source_preview(self, editor, 0);
        }
        return true;
    }
    // Insert blank statement row below: Ctrl+Enter
    if (editor.source_mode && !shift && ctrl && !alt && key == ALG_KEY_ENTER) {
        insert_blank_row_below(self, editor);
        return true;
    }
    // Fold / Unfold enclosing block or subprogram: Alt+Left / Alt+Right
    if (!shift && !ctrl && alt && (key == ALG_KEY_LEFT || key == ALG_KEY_RIGHT)) {
        fold_or_unfold_enclosing(self, editor, key == ALG_KEY_LEFT);
        return true;
    }
    // Recursively expand all expandable call arguments on active statement row: Ctrl+=
    if (editor.source_mode && ctrl && !alt &&
        (norm_kc == '=' || norm_kc == '+' || norm_kc == 0xBB || norm_kc == 0x6B || norm_kc == 0xFFAB)) {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        const int r = editor.editing_param ? editor.active_param_row : active_row_or_first();
        if (r >= 0) {
            expand_all_param_paths_recursive(self, editor, r);
        }
        return true;
    }
    // Expand / Collapse call statement parameter sub-table: Alt+Down / Alt+Plus / Alt+Minus
    if (editor.source_mode && !shift && !ctrl && alt) {
        const bool is_plus = (norm_kc == '+' || norm_kc == '=' || norm_kc == 0xBB ||
                              norm_kc == 0x6B || norm_kc == 0xFFAB);
        const bool is_minus = (norm_kc == 0xBD || norm_kc == 0x6D || norm_kc == 0xFFAD
#ifndef _WIN32
                               || norm_kc == '-'
#endif
        );
        if (key == ALG_KEY_DOWN || is_plus || is_minus) {
            if (editor.editing_param && editor.active_param_row >= 0 && !editor.active_param_path.empty()) {
                const int prow = editor.active_param_row;
                const ParamPath ppath = editor.active_param_path;
                const auto pt = editor.param_tables.find(prow);
                const ExpandedParamTable* node = nullptr;
                int leaf_idx = -1;
                if (pt != editor.param_tables.end() &&
                    find_param_table_and_index(pt->second, ppath, node, leaf_idx) &&
                    static_cast<size_t>(leaf_idx) < node->can_expand.size() &&
                    node->can_expand[static_cast<size_t>(leaf_idx)] != 0) {
                    if (key == ALG_KEY_DOWN) toggle_param_path_expand_impl(self, editor, prow, ppath);
                    else set_param_path_expanded_impl(self, editor, prow, ppath, is_plus);
                    return true;
                }
            }
            const int r = editor.editing_param ? editor.active_param_row : active_row_or_first();
            if (r >= 0 && can_expand_call_live(self, editor, r)) {
                if (editor.row >= 0 || editor.editing_param) finish(self, editor, true, true);
                if (key == ALG_KEY_DOWN) algui_code_editor_toggle_param_expand(self, r);
                else algui_code_editor_set_param_expanded(self, r, is_plus ? 1 : 0);
                return true;
            }
        }
    }
    // Breakpoint toggle fallback (F9)
    if (editor.source_mode && !shift && !ctrl && !alt && norm_kc == 0x78) {
        toggle_row_flag(self, editor, active_row_or_first(), ALGUI_CODE_ROW_BREAKPOINT);
        return true;
    }
    // Bookmark toggle fallback (Ctrl+F2 / Ctrl+F6)
    if (editor.source_mode && !shift && ctrl && !alt && (norm_kc == 0x71 || norm_kc == 0x75)) {
        toggle_row_flag(self, editor, active_row_or_first(), ALGUI_CODE_ROW_BOOKMARK);
        return true;
    }
    // Scroll viewport without moving caret: Ctrl+Up / Ctrl+Down
    if (!shift && ctrl && !alt && (key == ALG_KEY_UP || key == ALG_KEY_DOWN)) {
        const alg_rect body = alg_widget_get_bounds(self);
        editor.viewport.y += (key == ALG_KEY_UP ? -editor.viewport.step : editor.viewport.step);
        editor.viewport.clamp();
        sync_input(self, editor, body);
        alg_widget_invalidate(self);
        return true;
    }
    // Jump to previous/next subprogram: Ctrl+Alt+Up / Ctrl+Alt+Down
    if (editor.source_mode && !shift && ctrl && alt && (key == ALG_KEY_UP || key == ALG_KEY_DOWN)) {
        jump_adjacent_sub(self, editor, key == ALG_KEY_UP ? -1 : 1, edit_mode);
        return true;
    }
    return false;
}

void ALG_CALL input_changed(alg_widget input, void* user) {
    auto owner = alg_widget_from_user(user);
    auto* code = code_of(owner);
    if (!code || code->readonly) return;
    dismiss_hover(owner, *code);
    // 实时重绘父代码编辑器以保持活跃编辑行的语法高亮
    alg_widget_invalidate(owner);
    const char* txt = alg_widget_get_text(input);
    if (code->editing_param) {
        sync_param_draft_preview(owner, *code, txt ? txt : "", true);
        notify_caret_change(owner, *code);
        return;
    }
    if (code->source_mode && code->row >= 0 &&
        static_cast<size_t>(code->row) < code->declarations.size() &&
        code->declarations[static_cast<size_t>(code->row)].kind != Declaration::None) {
        sync_live_edit_layout(owner, *code, true);
    }
    if (code->draft && code->row >= 0) {
        code->draft(owner, code->row, code->column, txt ? txt : "", code->draft_user);
    }
    if (code->source_mode && code->preview && code->row >= 0) {
        const auto source = serialize_source(*code, code->row, code->column, txt ? txt : "");
        code->preview(owner, source.c_str(), 0, code->preview_user);
    }
    notify_caret_change(owner, *code);
}

void ALG_CALL input_caret_changed(alg_widget, void* user) {
    auto owner = alg_widget_from_user(user);
    if (auto* code = code_of(owner)) {
        alg_widget_invalidate(owner);
        notify_caret_change(owner, *code);
    }
}

int32_t input_drag(alg_widget input, int32_t phase, float x, float y, int32_t shift, int32_t ctrl, void* user) {
    auto owner = alg_widget_from_user(user);
    auto* code = code_of(owner);
    if (!code || code->editing_param || code->row < 0) return 0;
    const alg_rect ib = alg_widget_get_bounds(input);
    const alg_rect body = alg_widget_get_bounds(owner);
    const float local_x = (ib.x - body.x) + x;
    const float local_y = (ib.y - body.y) + y;
    if (phase == 4) {
        // 内联编辑框双击：先给宿主 cell_activate_cb(trigger=1) 接管机会，接管则关闭内联编辑并吞掉双击。
        dismiss_hover(owner, *code);
        code->pending_auto_close_tail.clear();
        const int edit_row = code->row;
        const int edit_col = code->column;
        if (code->cell_activate_cb && edit_row >= 0 && edit_col >= 0 &&
            code->cell_activate_cb(owner, edit_row, edit_col, 1, code->cell_activate_user)) {
            reset_drag_state(*code);
            if (code->row >= 0) {
                finish(owner, *code, false, true, false, true);
            }
            return 1;
        }
        return 0;
    }
    if (phase == 3) {
        update_ctrl_link_hover(owner, *code, body, local_x, local_y, ctrl != 0 && !shift);
        arm_hover_at(owner, *code, body, local_x, local_y);
        return 0;
    }
    if (phase == 0) {
        dismiss_hover(owner, *code);
        code->pending_auto_close_tail.clear();
        if (ctrl && !shift && code->ctrl_click_cb) {
            algui_code_hover_info hi{};
            if (code_editor_hit_test_local(owner, *code, body, local_x, local_y, hi) &&
                hi.on_heading == 0) {
                clear_ctrl_link_hover(owner, *code);
                if (code->ctrl_click_cb(owner, hi.row, hi.column, hi.byte_offset,
                                        code->ctrl_click_user)) {
                    return 1;
                }
            }
        }
        clear_ctrl_link_hover(owner, *code);
        code->drag.start_row = code->row;
        code->drag.start_col = code->column;
        code->drag.cross_row = false;
        code->drag.last_x = local_x;
        code->drag.last_y = local_y;
        code->drag.autoscroll_accum_ms = 0.0f;
        return 0;
    }
    if (phase == 1) {
        code->drag.last_x = local_x;
        code->drag.last_y = local_y;
        const int target_row = row_at_local_y(*code, local_y);
        if (target_row >= 0 && code->drag.start_row >= 0 && target_row != code->drag.start_row &&
            can_drag_select_row(*code, code->drag.start_row) &&
            can_drag_select_row(*code, target_row)) {
            code->drag.cross_row = true;
            set_single_row_range(*code, code->drag.start_row, target_row);
            code->active_row = target_row;
            if (local_y < 0.0f || local_y >= code->viewport.view_h) {
                alg_widget_request_frame(owner, 16);
            }
            sync_input_style(owner, *code, true);
            alg_widget_invalidate(owner);
            return 1;
        }
        if (code->drag.cross_row) {
            code->drag.cross_row = false;
            clear_row_selection(*code);
            code->active_row = code->drag.start_row;
            sync_input_style(owner, *code, true);
            alg_widget_invalidate(owner);
        }
        return 0;
    }
    if (phase == 2) {
        const bool crossed = code->drag.cross_row;
        code->drag.cross_row = false;
        code->drag.start_row = -1;
        code->drag.autoscroll_accum_ms = 0.0f;
        if (crossed) {
            finish(owner, *code, true, true, false, true);
            alg_widget_invalidate(owner);
            return 1;
        }
        return 0;
    }
    return 0;
}

int32_t input_filter(alg_widget, const char* text_utf8, int32_t shift, int32_t ctrl, int32_t alt, void* user) {
    auto owner = alg_widget_from_user(user);
    auto* code = code_of(owner);
    if (!code || !text_utf8 || !text_utf8[0]) return 0;
    dismiss_hover(owner, *code);
    code->goal_x = -1.0f;
    if (handle_editor_ctrl_text(owner, *code, text_utf8, shift, ctrl, alt, true)) return 1;
    if (code->readonly) return 1;
    if (code->suppress_next_space) {
        code->suppress_next_space = false;
        if (!ctrl && !alt && text_utf8[0] == ' ' && text_utf8[1] == '\0') return 1;
    }
    if (ctrl && !alt) return 0;
    if (code->editing_param) {
        if (!ctrl && !alt && handle_auto_pair(owner, *code, text_utf8)) return 1;
        return 0;
    }
    if (!ctrl && !alt && handle_column_text_input(owner, *code, text_utf8)) return 1;
    return 0;
}

int32_t input_key(alg_widget, int32_t key, int32_t key_code, int32_t shift, int32_t ctrl, int32_t alt, void* user) {
    auto owner = alg_widget_from_user(user);
    auto* code = code_of(owner);
    if (!code) return 0;
    dismiss_hover(owner, *code);
    if (algui_edit_box_preedit(code->input.widget, nullptr, 0)) return 0;
    if (code->editing_param) return parameter_key(owner, code, key, key_code, shift, ctrl, alt);
    if (handle_editor_shortcuts(owner, *code, key, key_code, shift, ctrl, alt, true)) {
        return 1;
    }
    if (key == ALG_KEY_BACKSPACE && !ctrl && !alt && code->source_mode) {
        code->goal_x = -1.0f;
        if (backspace_source_cell(owner, *code)) return 1;
        return 0;
    }
    if (key == ALG_KEY_DELETE && !ctrl && !alt && !shift && code->source_mode) {
        code->goal_x = -1.0f;
        if (delete_source_cell(owner, *code)) return 1;
        return 0;
    }
    if (key == ALG_KEY_ENTER || key == ALG_KEY_ESCAPE) {
        code->goal_x = -1.0f;
        if (key == ALG_KEY_ENTER && code->source_mode) {
            if (enter_source_statement(owner, *code)) return 1;
            if (enter_source_declaration(owner, *code)) return 1;
        }
        finish(owner, *code, key == ALG_KEY_ENTER, true, key == ALG_KEY_ENTER);
        return 1;
    }
    if (code->source_mode && shift && ctrl && !alt &&
        (key == ALG_KEY_HOME || key == ALG_KEY_END) && !code->visible.empty()) {
        const int cur_row = code->row;
        const int target_row = (key == ALG_KEY_HOME) ? code->visible.front() : code->visible.back();
        finish(owner, *code, true, true);
        set_single_row_range(*code, cur_row, target_row);
        code->active_row = target_row;
        scroll_row_into_view(owner, *code, target_row);
        alg_widget_invalidate(owner);
        return 1;
    }
    if (key == ALG_KEY_TAB && !ctrl && !alt) {
        code->goal_x = -1.0f;
        const int cur_row = code->row;
        const int cur_col = code->column;
        const size_t rows_before = code->rows.size();
        finish(owner, *code, true, true);
        if (code->rows.size() != rows_before) {
            sync_view(owner, *code, alg_widget_get_bounds(owner));
            const int safe_row = code->rows.empty()
                ? 0 : std::clamp(code->active_row, 0, static_cast<int>(code->rows.size()) - 1);
            step_tab_cell(owner, *code, safe_row, cur_col, shift != 0, true);
        } else {
            step_tab_cell(owner, *code, cur_row, cur_col, shift != 0, true);
        }
        return 1;
    }
    if (!code->source_mode || ctrl || alt) return 0;
    if ((key == ALG_KEY_LEFT || key == ALG_KEY_RIGHT) && !shift) {
        code->goal_x = -1.0f;
        int32_t s = 0, e = 0;
        algui_edit_box_selection(code->input.widget, &s, &e);
        if (key == ALG_KEY_RIGHT && s == e && !code->pending_auto_close_tail.empty()) {
            const char* raw = alg_widget_get_text(code->input.widget);
            const std::string_view cur = raw ? std::string_view(raw) : std::string_view{};
            const auto b = edit_offsets(cur);
            const size_t idx_c = std::min<size_t>(static_cast<size_t>(std::max(0, s)), b.size() - 1);
            const size_t caret = b[idx_c];
            const std::string_view tail = cur.substr(caret);
            bool stepped_close = false;
            if (tail == code->pending_auto_close_tail && idx_c + 1 < b.size()) {
                const size_t step_len = b[idx_c + 1] - caret;
                const std::string_view ch = tail.substr(0, step_len);
                if (ch == "\"" || ch == "”" || ch == ")" || ch == "]" || ch == "}" ||
                    ch == "）" || ch == "】" || ch == "］" || ch == "｝") {
                    code->pending_auto_close_tail.erase(0, step_len);
                    stepped_close = true;
                }
            }
            if (!stepped_close) code->pending_auto_close_tail.clear();
        } else {
            code->pending_auto_close_tail.clear();
        }
        alg_widget_invalidate(owner);
        const int32_t len = algui_edit_box_length(code->input.widget);
        if (s == e && key == ALG_KEY_LEFT && s == 0) {
            const int cur_row = code->row;
            const int cur_col = code->column;
            if (cur_col > 0 && code->declarations[static_cast<size_t>(cur_row)].kind != Declaration::None) {
                finish(owner, *code, true, true);
                step_tab_cell(owner, *code, cur_row, cur_col, true, true);
                return 1;
            }
            const int prev_row = step_visible_row(*code, cur_row, -1);
            if (prev_row >= 0 && prev_row != cur_row) {
                const size_t rows_before = code->rows.size();
                finish(owner, *code, true, true);
                if (code->rows.size() != rows_before) {
                    sync_view(owner, *code, alg_widget_get_bounds(owner));
                    const int np = step_visible_row(*code, code->active_row, -1);
                    if (np >= 0) focus_cell(owner, *code, np, 0, true, 1e6f);
                } else {
                    focus_cell(owner, *code, prev_row, 0, true, 1e6f);
                }
                return 1;
            }
        } else if (s == e && key == ALG_KEY_RIGHT && s == len) {
            const int cur_row = code->row;
            const int cur_col = code->column;
            const int ncols = static_cast<int>(code->rows[static_cast<size_t>(cur_row)].size());
            if (cur_col + 1 < ncols && code->declarations[static_cast<size_t>(cur_row)].kind != Declaration::None) {
                finish(owner, *code, true, true);
                step_tab_cell(owner, *code, cur_row, cur_col, false, true);
                return 1;
            }
            const int next_row = step_visible_row(*code, cur_row, 1);
            if (next_row >= 0 && next_row != cur_row) {
                const size_t rows_before = code->rows.size();
                finish(owner, *code, true, true);
                if (code->rows.size() != rows_before) {
                    sync_view(owner, *code, alg_widget_get_bounds(owner));
                    if (code->active_row >= 0) focus_cell(owner, *code, code->active_row, 0, true, 0.0f);
                } else {
                    focus_cell(owner, *code, next_row, 0, true, 0.0f);
                }
                return 1;
            }
        }
        return 0;
    }
    if (key == ALG_KEY_UP || key == ALG_KEY_DOWN ||
        key == ALG_KEY_PAGE_UP || key == ALG_KEY_PAGE_DOWN) {
        const int cur_row = code->row;
        const int cur_col = code->column;
        const float step = std::max(1.0f, code->viewport.step);
        const int page = std::max(1, static_cast<int>(code->viewport.view_h / step) - 2);
        const int delta = (key == ALG_KEY_UP) ? -1 :
                          (key == ALG_KEY_DOWN) ? 1 :
                          (key == ALG_KEY_PAGE_UP) ? -page : page;
        if (shift) {
            const size_t rows_before = code->rows.size();
            finish(owner, *code, true, true);
            if (code->rows.size() != rows_before) sync_view(owner, *code, alg_widget_get_bounds(owner));
            const int base_row = (code->rows.size() != rows_before && code->active_row >= 0)
                ? code->active_row : cur_row;
            const int next_row = step_visible_row(*code, base_row, delta);
            if (next_row >= 0) {
                set_single_row_range(*code, base_row, next_row);
                code->active_row = next_row;
                scroll_row_into_view(owner, *code, next_row);
                alg_widget_invalidate(owner);
            }
            return 1;
        }
        // 垂直移动时保留水平像素位置。
        float keep_x = code->goal_x;
        if (keep_x < 0.0f) {
            const char* raw = alg_widget_get_text(code->input.widget);
            const std::string_view tv = raw ? raw : "";
            std::vector<size_t> b;
            std::vector<float> pos;
            if (measure_grapheme_xs(owner, tv, b, pos)) {
                const int32_t c_idx = std::clamp(algui_edit_box_caret(code->input.widget),
                                                 0, static_cast<int32_t>(pos.size()) - 1);
                keep_x = pos[static_cast<size_t>(c_idx)];
            } else {
                keep_x = 0.0f;
            }
        }
        const size_t rows_before = code->rows.size();
        finish(owner, *code, true, true);
        if (code->rows.size() != rows_before) {
            sync_view(owner, *code, alg_widget_get_bounds(owner));
            const int target_row = (delta > 0)
                ? std::clamp(code->active_row, 0, std::max(0, static_cast<int>(code->rows.size()) - 1))
                : step_visible_row(*code, code->active_row, delta);
            if (target_row >= 0) {
                focus_cell(owner, *code, target_row, cur_col, true, keep_x);
                code->goal_x = keep_x;
            }
            return 1;
        }
        const int next_row = step_visible_row(*code, cur_row, delta);
        if (next_row >= 0) {
            focus_cell(owner, *code, next_row, cur_col, true, keep_x);
            code->goal_x = keep_x;
        }
        return 1;
    }
    if (key == ALG_KEY_HOME || key == ALG_KEY_END) {
        code->goal_x = -1.0f;
        code->pending_auto_close_tail.clear();
    }
    return 0;
}

void ALG_CALL input_focus(alg_widget, int32_t focused, void* user) {
    auto owner = alg_widget_from_user(user);
    if (!focused) {
        auto* code = code_of(owner);
        if (!code) return;
        if (code->opening_context_menu || algui_popup_top() != 0) return;
        finish(owner, *code, true, false);
    }
}

int32_t ALG_CALL input_context_menu(alg_widget, float wx, float wy, void* user) {
    auto owner = alg_widget_from_user(user);
    auto* code = code_of(owner);
    if (!code) return 0;
    const alg_rect body = alg_widget_get_bounds(owner);
    const bool kb = (wx < 0.0f && wy < 0.0f);
    return dispatch_code_context_menu(owner, *code, body,
                                      kb ? -1.0f : (wx - body.x),
                                      kb ? -1.0f : (wy - body.y), kb);
}

int32_t dispatch_code_context_menu(alg_widget self, CodeEditor& editor, const alg_rect& body,
                                   float local_x, float local_y, bool keyboard) {
    dismiss_hover(self, editor);
    if (!editor.context_menu_cb) return 0;
    sync_view(self, editor, body);

    algui_code_context_info ctx{};
    ctx.struct_size = sizeof(ctx);
    ctx.row = -1;
    ctx.column = -1;
    ctx.zone = ALGUI_CODE_CTX_ZONE_CODE;
    ctx.decl_kind = ALGUI_CODE_DECL_NONE;
    ctx.in_param_table = 0;
    ctx.byte_offset = -1;

    if (keyboard) {
        ctx.row = active_or_edit_row(editor);
        ctx.column = editor.row >= 0 ? editor.column : std::max(0, editor.active_col);
        if (editor.row >= 0 && editor.row == ctx.row && editor.column == ctx.column &&
            !editor.editing_param && editor.input.widget) {
            ctx.byte_offset = algui_code_editor_active_caret_byte(self);
        }
        alg_rect cr{};
        if (algui_code_editor_caret_rect(self, &cr)) {
            ctx.window_x = cr.x + 4.0f;
            ctx.window_y = cr.y + cr.h + 2.0f;
        } else {
            ctx.window_x = body.x + 36.0f;
            ctx.window_y = body.y + 36.0f;
        }
        ctx.in_param_table = editor.editing_param ? 1 : 0;
    } else {
        ctx.window_x = body.x + local_x + 2.0f;
        ctx.window_y = body.y + local_y + 2.0f;
        bool on_heading = false;
        const int slot = hit_slot_or_heading(editor, local_y, on_heading);
        if (slot >= 0 && slot < static_cast<int>(editor.visible.size())) {
            const int hit_row = editor.visible[static_cast<size_t>(slot)];
            const auto bounds = row_rect(editor, body, slot);
            ctx.row = hit_row;
            if (editor.source_mode) {
                const float fold_start = 22.0f + editor.number_gutter;
                const float strip_w = param_gutter_strip_w(editor);
                if (local_x < 20.0f) {
                    ctx.zone = ALGUI_CODE_CTX_ZONE_MARKS;
                } else if (editor.number_gutter > 0.0f && local_x >= 22.0f && local_x < fold_start) {
                    ctx.zone = ALGUI_CODE_CTX_ZONE_LINENUM;
                } else if (local_x >= fold_start && local_x < fold_start + std::max(editor.fold_gutter, strip_w)) {
                    ctx.zone = ALGUI_CODE_CTX_ZONE_FOLD;
                } else if (on_heading) {
                    ctx.zone = ALGUI_CODE_CTX_ZONE_HEADING;
                } else if (body.y + local_y >= bounds.y + bounds.h) {
                    if (editor.param_tables.count(hit_row)) ctx.in_param_table = 1;
                }
            }

            const float px = body.x + local_x;
            const auto& cells = editor.rows[static_cast<size_t>(hit_row)];
            ctx.column = 0;
            if (ctx.zone == ALGUI_CODE_CTX_ZONE_CODE && !ctx.in_param_table && cells.size() > 1) {
                for (int c = 0; c < static_cast<int>(cells.size()); ++c) {
                    const auto cr = cell_rect(editor, body, hit_row, c);
                    if (px >= cr.x && px < cr.x + cr.w) {
                        ctx.column = c;
                        break;
                    }
                }
            }

            if (ctx.zone == ALGUI_CODE_CTX_ZONE_CODE && !ctx.in_param_table) {
                algui_code_hover_info hi{};
                hi.struct_size = sizeof(hi);
                if (code_editor_hit_test_local(self, editor, body, local_x, local_y, hi) &&
                    hi.on_heading == 0 && hi.row == hit_row && hi.column == ctx.column) {
                    ctx.byte_offset = hi.byte_offset;
                }
            }

            // 右键点击选区外时移动活动光标，保留原选区。
            bool inside_existing_sel = is_row_selected(editor, hit_row);
            if (!inside_existing_sel && editor.row == hit_row && editor.input.widget && !editor.editing_param) {
                int32_t s = 0, e = 0;
                algui_edit_box_selection(editor.input.widget, &s, &e);
                if (s != e) inside_existing_sel = true;
            }
            if (!inside_existing_sel) {
                if (editor.row >= 0 && (editor.row != hit_row || editor.column != ctx.column ||
                                        ctx.zone != ALGUI_CODE_CTX_ZONE_CODE)) {
                    finish(self, editor, true, false);
                }
                clear_row_selection(editor);
                editor.active_row = hit_row;
                editor.active_col = std::max(0, ctx.column);
                alg_widget_invalidate(self);
            }
        }
    }

    if (ctx.row >= 0 && editor.source_mode &&
        static_cast<size_t>(ctx.row) < editor.declarations.size()) {
        ctx.decl_kind = static_cast<int32_t>(editor.declarations[static_cast<size_t>(ctx.row)].kind);
    }

    bool has_sel = has_row_selection(editor);
    if (!has_sel && editor.row >= 0 && editor.input.widget) {
        int32_t s = 0, e = 0;
        algui_edit_box_selection(editor.input.widget, &s, &e);
        if (s != e) has_sel = true;
    }
    ctx.has_selection = has_sel ? 1 : 0;

    editor.opening_context_menu = true;
    const int32_t handled = editor.context_menu_cb(self, &ctx, editor.context_menu_user);
    editor.opening_context_menu = false;
    return handled ? 1 : 0;
}

} // namespace algui::code_editor
