#include "code_editor_internal.h"

#include "../base/edit_line.h"

#include <cmath>
#include <cstring>

namespace algui::code_editor {

namespace {

bool style_flag(alg_widget widget, const char* name, bool fallback) {
    return alg_widget_style_number(widget, name, fallback ? 1.0f : 0.0f, ALG_STYLE_ANY_STATE) != 0.0f;
}

std::string unique_decl_name(const CodeEditor& editor, const std::string& base) {
    std::unordered_set<std::string> used;
    for (size_t r = 0; r < editor.rows.size(); ++r) {
        if (!editor.rows[r].empty() && editor.declarations[r].kind != Declaration::None) {
            used.insert(editor.rows[r][0].text);
        }
    }
    for (int n = 1; n < 9999; ++n) {
        std::string cand = base + std::to_string(n);
        if (!used.count(cand)) return cand;
    }
    return base + "_新";
}

bool make_default_decl_line(const CodeEditor& editor, Declaration kind, std::string& out_line) {
    struct DefaultDeclSpec {
        Declaration kind;
        const char* prefix;
        const char* base_name;
        const char* default_tail;
    };
    static constexpr DefaultDeclSpec kSpecs[] = {
        {Declaration::Local,       ".局部变量 ",            "局部变量",   ", 整数型"},
        {Declaration::Param,       ".参数 ",                "参数",       ", 整数型"},
        {Declaration::AssemblyVar, ".程序集变量 ",          "程序集变量", ", 整数型"},
        {Declaration::Global,      ".全局变量 ",            "全局变量",   ", 整数型"},
        {Declaration::Member,      "    .成员 ",            "成员",       ", 整数型"},
        {Declaration::Constant,    ".常量 ",                "常量",       ", \"\""},
        {Declaration::DllParam,    ".DLL参数 ",             "参数",       ", 整数型"},
        {Declaration::Attribute,   "        .属性 JSON名, ", nullptr,     nullptr   },
    };
    for (const auto& s : kSpecs) {
        if (s.kind != kind) continue;
        if (!editor.decl_insert_defaults || !s.base_name) {
            out_line = s.prefix;
        } else {
            out_line = std::string(s.prefix) + unique_decl_name(editor, s.base_name) + s.default_tail;
        }
        return true;
    }
    return false;
}

} // namespace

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
        if (style_flag(self, "code-auto-format", true)) {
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
                plain_repl = style_flag(self, "code-auto-format", true)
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
        style_flag(self, "code-auto-close-pairs", true) &&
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
    const auto kind = editor.declarations[static_cast<size_t>(row)].kind;
    if (!is_flag_cell_kind(kind, col)) return;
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
        if (editor.source_mode && col >= 0 &&
            is_flag_cell_kind(editor.declarations[static_cast<size_t>(target_row)].kind, col)) {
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
        cur_col == 2) {
        if (!backward && editor.active_flag_sub < 2) {
            focus_flag_cell(self, editor, cur_row, 2, editor.active_flag_sub + 1);
            return;
        }
        if (backward && editor.active_flag_sub > 0) {
            focus_flag_cell(self, editor, cur_row, 2, editor.active_flag_sub - 1);
            return;
        }
    }
    const auto target = tab_destination(editor, editor.visible, cur_slot, cur_col, backward);
    if (!target) return;
    const auto [row, col] = *target;
    const auto kind = editor.source_mode ? editor.declarations[static_cast<size_t>(row)].kind : Declaration::None;
    if (editor.source_mode && is_flag_cell_kind(kind, col)) {
        const int sub = (kind == Declaration::Param && col == 2 && backward) ? 2 : 0;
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
    if (!is_flag_cell_kind(data.kind, col)) return false;
    const int sub = std::clamp(flag_sub, 0, flag_sub_count(data.kind, col) - 1);
    push_undo_snapshot(editor);
    if (data.kind == Declaration::Param && col == 2) {
        const char* flags[] = {"参考", "可空", "数组"};
        bool has[3] = {
            flag_sub_is_checked(editor, row, col, 0),
            flag_sub_is_checked(editor, row, col, 1),
            flag_sub_is_checked(editor, row, col, 2)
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

bool apply_rebuilt_source(alg_widget self, CodeEditor& editor, const std::string& new_source,
                          int target_row, int target_col, int32_t target_caret_byte,
                          bool select_all_cell, bool start_edit,
                          size_t anchor_line_idx, int line_delta,
                          bool focus_widget) {
    SourceDocument parsed;
    int32_t err_line = 0;
    if (!parse_code_source(new_source, parsed, err_line, editor.source_blocks)) return false;

    std::unordered_map<int, std::set<ParamPath>> next_expanded_params;
    if (anchor_line_idx != std::string::npos) {
        for (size_t i = 0; i < editor.source_lines.size(); ++i) {
            const int from = editor.source_lines[i].row;
            if (from < 0) continue;
            size_t mapped_i = i;
            if (line_delta < 0 && i >= anchor_line_idx && i < anchor_line_idx + static_cast<size_t>(-line_delta)) {
                continue;
            }
            if (i >= anchor_line_idx) {
                const int64_t next_i = static_cast<int64_t>(i) + line_delta;
                if (next_i < 0 || static_cast<size_t>(next_i) >= parsed.source_lines.size()) continue;
                mapped_i = static_cast<size_t>(next_i);
            }
            if (mapped_i >= parsed.source_lines.size()) continue;
            const int to = parsed.source_lines[mapped_i].row;
            if (to < 0) continue;
            if (static_cast<size_t>(from) < editor.row_flags.size() &&
                static_cast<size_t>(to) < parsed.row_flags.size()) {
                parsed.row_flags[static_cast<size_t>(to)] = editor.row_flags[static_cast<size_t>(from)];
            }
            if (static_cast<size_t>(from) < editor.declarations.size() &&
                static_cast<size_t>(to) < parsed.declarations.size()) {
                parsed.declarations[static_cast<size_t>(to)].sub_folded =
                    editor.declarations[static_cast<size_t>(from)].sub_folded;
            }
            if (const auto ep = editor.expanded_param_paths.find(from); ep != editor.expanded_param_paths.end()) {
                next_expanded_params.emplace(to, ep->second);
            }
        }
    }

    push_undo_snapshot(editor);
    install_source(self, &editor, parsed);
    editor.expanded_param_paths = std::move(next_expanded_params);
    editor.layout_dirty = true;
    const int clamped_row = editor.rows.empty()
        ? -1 : std::clamp(target_row, 0, static_cast<int>(editor.rows.size()) - 1);
    if (clamped_row >= 0) {
        const float init_x = (target_caret_byte == 0) ? 0.0f : 1e6f;
        focus_cell(self, editor, clamped_row, target_col, start_edit, init_x, select_all_cell, focus_widget);
        if (start_edit && !select_all_cell && target_caret_byte >= 0 && editor.row == clamped_row && editor.input.widget) {
            set_edit_caret_byte(editor.input.widget, static_cast<size_t>(target_caret_byte));
        }
    }
    if (editor.change) {
        const std::string txt = (clamped_row >= 0 && !editor.rows[static_cast<size_t>(clamped_row)].empty())
            ? editor.rows[static_cast<size_t>(clamped_row)][0].text : std::string{};
        editor.change(self, std::max(0, clamped_row), std::max(0, target_col), txt.c_str(), editor.change_user);
    }
    if (editor.preview) editor.preview(self, new_source.c_str(), 0, editor.preview_user);
    return true;
}

bool is_synthetic_blank_landing(const CodeEditor& editor, int row) noexcept {
    if (!editor.source_mode || row < 0 ||
        static_cast<size_t>(row) >= editor.declarations.size() ||
        static_cast<size_t>(row) >= editor.rows.size()) {
        return false;
    }
    const auto& dr = editor.declarations[static_cast<size_t>(row)];
    return dr.kind == Declaration::None &&
           dr.synthetic_insert_line != std::string::npos &&
           !editor.rows[static_cast<size_t>(row)].empty() &&
           !editor.rows[static_cast<size_t>(row)][0].editable;
}

bool materialize_blank_landing(alg_widget self, CodeEditor& editor, int row, bool start_edit) {
    if (editor.readonly) return false;
    if (!is_synthetic_blank_landing(editor, row)) return false;
    const auto& dr = editor.declarations[static_cast<size_t>(row)];
    const size_t insert_idx = std::min(dr.synthetic_insert_line, editor.source_lines.size());
    const int indent_lvl = std::max(0, dr.synthetic_indent_level);
    const std::string indent(static_cast<size_t>(indent_lvl) * 4u, ' ');

    std::string source = serialize_source(editor);
    const std::string eol = detect_source_eol(source);
    if (insert_idx < editor.source_lines.size()) {
        size_t ls = 0, lc = 0, le = 0;
        if (!line_byte_bounds(source, editor.source_bom, insert_idx, ls, lc, le)) return false;
        source.insert(ls, indent + eol);
    } else {
        if (!source.empty() && source.back() != '\n') source += eol;
        source += indent + eol;
    }
    return apply_rebuilt_source(self, editor, source, row, 0, 0, false, start_edit, insert_idx, 1);
}

bool backspace_source_cell(alg_widget self, CodeEditor& editor) {
    const int row = editor.row;
    const int col = editor.column;
    if (row < 0 || !editor.input.widget) return false;
    int32_t s = 0, e = 0;
    algui_edit_box_selection(editor.input.widget, &s, &e);
    if (s != e) return false;

    const char* raw = alg_widget_get_text(editor.input.widget);
    std::string draft = raw ? raw : "";
    const auto breaks = edit_offsets(draft);
    const size_t caret = breaks[std::min<size_t>(static_cast<size_t>(std::max(0, s)), breaks.size() - 1)];

    // 1) 光标位于空括号/空引号中间时，一次退格成对删除
    if (caret > 0 && caret < draft.size() && col == 0 &&
        editor.declarations[static_cast<size_t>(row)].kind == Declaration::None) {
        const size_t prev_b = breaks[static_cast<size_t>(s - 1)];
        const size_t next_b = breaks[static_cast<size_t>(s + 1)];
        const std::string_view lv(draft.data() + prev_b, caret - prev_b);
        const std::string_view rv(draft.data() + caret, next_b - caret);
        if ((lv == "(" && rv == ")") || (lv == "[" && rv == "]") || (lv == "{" && rv == "}") ||
            (lv == "\"" && rv == "\"") || (lv == "“" && rv == "”") ||
            (lv == "（" && rv == "）") || (lv == "【" && rv == "】") ||
            (lv == "［" && rv == "］") || (lv == "｛" && rv == "｝")) {
            const std::string_view tail_before = std::string_view(draft).substr(caret);
            if (!editor.pending_auto_close_tail.empty() && tail_before == editor.pending_auto_close_tail &&
                editor.pending_auto_close_tail.size() >= rv.size()) {
                editor.pending_auto_close_tail.erase(0, rv.size());
            }
            draft.erase(prev_b, next_b - prev_b);
            alg_widget_set_text(editor.input.widget, draft.c_str());
            algui_edit_box_set_caret(editor.input.widget, s - 1);
            alg_widget_invalidate(self);
            if (editor.draft && editor.row >= 0) {
                editor.draft(self, editor.row, editor.column, draft.c_str(), editor.draft_user);
            }
            if (editor.source_mode && editor.preview && editor.row >= 0) {
                const auto source = serialize_source(editor, editor.row, editor.column, draft);
                editor.preview(self, source.c_str(), 0, editor.preview_user);
            }
            notify_caret_change(self, editor);
            return true;
        }
    }

    if (caret > 0) return false;

    // 2) 行首退格
    const size_t idx = source_line_index_of(editor, row);
    if (idx == std::string::npos) return false;
    const auto decl_kind = editor.declarations[static_cast<size_t>(row)].kind;

    // 2a) 可删除声明表的第 0 列被删空后再按退格 -> 直接删掉该声明行
    if (decl_kind != Declaration::None) {
        if (col == 0 && is_deletable_declaration(decl_kind) && trim_source(draft).empty()) {
            std::string source = serialize_source(editor);
            size_t ls = 0, lc = 0, le = 0;
            if (line_byte_bounds(source, editor.source_bom, idx, ls, lc, le)) {
                source.erase(ls, le - ls);
                const int prev_row = step_visible_row(editor, row, -1);
                return apply_rebuilt_source(self, editor, source, std::max(0, prev_row), 0, -1, false, true, idx, -1);
            }
        }
        return false;
    }

    if (col != 0) return false;
    const bool directive = editor.source_lines[idx].prefix.ends_with('.');

    // 2b) 流程块头或分支行文字清空后按退格
    if (directive) {
        if (!trim_source(draft).empty()) return false;
        editor.row = editor.column = -1;
        alg_widget_set_visible(editor.input.widget, 0);
        return delete_or_replace_flow_directive_row(self, editor, row, {}, true, true);
    }

    // 2c) 空语句行按退格
    const bool blank_draft = trim_source(draft).empty();
    int prev_vis = -1;
    bool prev_is_decl = false;
    if (blank_draft) {
        prev_vis = step_visible_row(editor, row, -1);
        prev_is_decl = (prev_vis >= 0 && prev_vis < row &&
            static_cast<size_t>(prev_vis) < editor.declarations.size() &&
            editor.declarations[static_cast<size_t>(prev_vis)].kind != Declaration::None);
        const int next_vis = step_visible_row(editor, row, 1);
        const bool next_is_stmt = (next_vis > row &&
            static_cast<size_t>(next_vis) < editor.declarations.size() &&
            editor.declarations[static_cast<size_t>(next_vis)].kind == Declaration::None);
        if (prev_is_decl && !next_is_stmt) {
            return true;
        }
        const int cur_ind = static_cast<size_t>(row) < editor.indents.size() ? editor.indents[static_cast<size_t>(row)] : 0;
        const bool prev_same_plain = (idx > 0 && is_plain_statement_line(editor, idx - 1) &&
            editor.source_lines[idx - 1].row >= 0 &&
            editor.indents[static_cast<size_t>(editor.source_lines[idx - 1].row)] == cur_ind);
        const bool next_same_plain = (idx + 1 < editor.source_lines.size() && is_plain_statement_line(editor, idx + 1) &&
            editor.source_lines[idx + 1].row >= 0 &&
            editor.indents[static_cast<size_t>(editor.source_lines[idx + 1].row)] == cur_ind);
        if (!editor.preview && (prev_same_plain || next_same_plain) && editor.rows.size() > 1) {
            const int target_row = prev_is_decl
                ? row
                : ((prev_vis >= 0 && prev_vis < row) ? prev_vis : std::max(0, row - 1));
            push_undo_snapshot(editor);
            const size_t old_row_count = editor.rows.size();
            editor.source_lines.erase(editor.source_lines.begin() + static_cast<ptrdiff_t>(idx));
            for (auto& sl : editor.source_lines) {
                if (sl.row > row) --sl.row;
                if (sl.inline_attr_source_line > static_cast<int>(idx)) --sl.inline_attr_source_line;
            }
            for (auto& d : editor.declarations) {
                if (d.synthetic_insert_line != std::string::npos && d.synthetic_insert_line > idx) {
                    --d.synthetic_insert_line;
                }
            }
            editor.declarations.erase(editor.declarations.begin() + row);
            editor.rows.erase(editor.rows.begin() + row);
            if (static_cast<size_t>(row) < editor.indents.size()) {
                editor.indents.erase(editor.indents.begin() + row);
            }
            if (static_cast<size_t>(row) < editor.row_flags.size()) {
                editor.row_flags.erase(editor.row_flags.begin() + row);
            }
            for (auto& flow : editor.flows) {
                if (flow.first > row) --flow.first;
                if (flow.last >= row) --flow.last;
                if (flow.true_last >= row) --flow.true_last;
                if (flow.otherwise > row) --flow.otherwise;
                if (flow.continuation > row) --flow.continuation;
                for (int& b : flow.branches) {
                    if (b > row) --b;
                }
            }
            if (!editor.expanded_param_paths.empty()) {
                std::unordered_map<int, std::set<ParamPath>> next_ep;
                next_ep.reserve(editor.expanded_param_paths.size());
                for (auto& kv : editor.expanded_param_paths) {
                    if (kv.first == row) continue;
                    const int nr = kv.first > row ? (kv.first - 1) : kv.first;
                    next_ep.emplace(nr, std::move(kv.second));
                }
                editor.expanded_param_paths = std::move(next_ep);
            }
            if (editor.row_scopes.size() == old_row_count) {
                editor.row_scopes.erase(editor.row_scopes.begin() + row);
                editor.decl_scope_dirty = false;
            } else {
                editor.decl_scope_dirty = true;
            }
            editor.row = editor.column = -1;
            alg_widget_set_visible(editor.input.widget, 0);
            clear_row_selection(editor);
            invalidate_source_cache(editor);
            editor.layout_dirty = true;
            const int clamped_target = std::clamp(target_row, 0, static_cast<int>(editor.rows.size()) - 1);
            focus_cell(self, editor, clamped_target, 0, true, prev_is_decl ? 0.0f : 1e6f, false, true);
            if (editor.change) {
                const std::string& txt = editor.rows[static_cast<size_t>(clamped_target)].empty()
                    ? std::string{} : editor.rows[static_cast<size_t>(clamped_target)][0].text;
                editor.change(self, clamped_target, 0, txt.c_str(), editor.change_user);
            }
            return true;
        }
    }

    std::string source = serialize_source(editor, row, 0, draft);
    size_t ls = 0, lc = 0, le = 0;
    if (!line_byte_bounds(source, editor.source_bom, idx, ls, lc, le)) return false;

    if (blank_draft) {
        std::string next_src = source;
        next_src.erase(ls, le - ls);
        SourceDocument probe;
        int32_t probe_err = 0;
        if (!parse_code_source(next_src, probe, probe_err, editor.source_blocks)) return false;
        if (probe.rows.size() >= editor.rows.size() &&
            row < static_cast<int>(probe.rows.size()) &&
            !probe.rows[static_cast<size_t>(row)].empty() &&
            !probe.rows[static_cast<size_t>(row)][0].editable) {
            if (!prev_is_decl && prev_vis >= 0 && prev_vis != row) {
                finish(self, editor, true, true);
                focus_cell(self, editor, prev_vis, 0, true, 1e6f);
                return true;
            }
            return true;
        }
        const int target_row = prev_is_decl
            ? row
            : ((prev_vis >= 0 && prev_vis < row) ? prev_vis : std::max(0, row - 1));
        return apply_rebuilt_source(self, editor, next_src, target_row, 0, prev_is_decl ? 0 : -1, false, true, idx, -1);
    }

    // 2d) 非空语句行行首按退格（对齐原版 JoinStatementRow：支持同缩进普通行与直接相邻的流控指令行合并）
    if (idx > 0 && editor.source_lines[idx - 1].row >= 0) {
        const int prev_row = editor.source_lines[idx - 1].row;
        const bool prev_is_plain = is_plain_statement_line(editor, idx - 1) &&
            editor.indents[static_cast<size_t>(prev_row)] == editor.indents[static_cast<size_t>(row)];
        const bool prev_is_flow_dir =
            editor.source_lines[idx - 1].prefix.ends_with('.') &&
            static_cast<size_t>(prev_row) < editor.declarations.size() &&
            editor.declarations[static_cast<size_t>(prev_row)].kind == Declaration::None;
        if (prev_is_plain || prev_is_flow_dir) {
            size_t ps = 0, pc = 0, pe = 0;
            if (line_byte_bounds(source, editor.source_bom, idx - 1, ps, pc, pe)) {
                const std::string prev_text = editor.rows[static_cast<size_t>(prev_row)][0].text;
                if (prev_is_plain && trim_source(prev_text).empty()) {
                    std::string next_src = source;
                    next_src.erase(ps, pe - ps);
                    return apply_rebuilt_source(self, editor, next_src, prev_row, 0, 0, false, true, idx - 1, -1);
                }
                const std::string prev_eol = (pe > pc) ? source.substr(pc, pe - pc) : std::string{};
                const std::string cur_eol = (le > lc) ? source.substr(lc, le - lc) : prev_eol;
                const std::string merged_raw_prev = prev_is_flow_dir
                    ? (source.substr(ps, pc - ps) + draft)
                    : (editor.source_lines[idx - 1].prefix + prev_text + draft);

                std::string next_src_erase = source;
                next_src_erase.replace(ps, le - ps, merged_raw_prev + cur_eol);
                if (prev_is_flow_dir) {
                    SourceDocument probe;
                    int32_t probe_err = 0;
                    const bool erase_ok = parse_code_source(next_src_erase, probe, probe_err, editor.source_blocks);
                    const bool need_blank_body = !erase_ok ||
                        (probe.rows.size() >= editor.rows.size() &&
                         row < static_cast<int>(probe.rows.size()) &&
                         !probe.rows[static_cast<size_t>(row)].empty() &&
                         !probe.rows[static_cast<size_t>(row)][0].editable);
                    if (need_blank_body) {
                        std::string next_src_keep = source;
                        next_src_keep.replace(ps, le - ps,
                                              merged_raw_prev + prev_eol + editor.source_lines[idx].prefix + cur_eol);
                        return apply_rebuilt_source(self, editor, next_src_keep, prev_row, 0,
                                                    static_cast<int32_t>(prev_text.size()), false, true, idx, 0);
                    }
                }
                return apply_rebuilt_source(self, editor, next_src_erase, prev_row, 0,
                                            static_cast<int32_t>(prev_text.size()), false, true, idx, -1);
            }
        }
    }
    return false;
}

bool delete_source_cell(alg_widget self, CodeEditor& editor) {
    const int row = editor.row;
    const int col = editor.column;
    if (row < 0 || col != 0 || !editor.input.widget) return false;
    if (editor.declarations[static_cast<size_t>(row)].kind != Declaration::None) return false;
    int32_t s = 0, e = 0;
    algui_edit_box_selection(editor.input.widget, &s, &e);
    if (s != e) return false;
    const int32_t len = algui_edit_box_length(editor.input.widget);
    if (s < len) return false;

    const size_t idx = source_line_index_of(editor, row);
    if (idx == std::string::npos) return false;
    const char* raw = alg_widget_get_text(editor.input.widget);
    const std::string draft = raw ? raw : "";
    const bool is_directive = editor.source_lines[idx].prefix.ends_with('.');
    if (is_directive && trim_source(draft).empty()) {
        editor.row = editor.column = -1;
        alg_widget_set_visible(editor.input.widget, 0);
        return delete_or_replace_flow_directive_row(self, editor, row, {}, true, true);
    }
    std::string source = serialize_source(editor, row, 0, draft);
    size_t ls = 0, lc = 0, le = 0;
    if (!line_byte_bounds(source, editor.source_bom, idx, ls, lc, le)) return false;

    if (!is_directive && trim_source(draft).empty()) {
        std::string next_src = source;
        next_src.erase(ls, le - ls);
        SourceDocument probe;
        int32_t probe_err = 0;
        if (!parse_code_source(next_src, probe, probe_err, editor.source_blocks)) return false;
        if (probe.rows.size() >= editor.rows.size() &&
            row < static_cast<int>(probe.rows.size()) &&
            !probe.rows[static_cast<size_t>(row)].empty() &&
            !probe.rows[static_cast<size_t>(row)][0].editable) {
            return true;
        }
        const int target_row = std::min(row, std::max(0, static_cast<int>(probe.rows.size()) - 1));
        return apply_rebuilt_source(self, editor, next_src, target_row, 0, 0, false, true, idx, -1);
    }

    if (idx + 1 < editor.source_lines.size() && is_plain_statement_line(editor, idx + 1)) {
        const int next_row = editor.source_lines[idx + 1].row;
        const bool same_indent = editor.indents[static_cast<size_t>(next_row)] == editor.indents[static_cast<size_t>(row)];
        if (same_indent || is_directive) {
            size_t ns = 0, nc = 0, ne = 0;
            if (line_byte_bounds(source, editor.source_bom, idx + 1, ns, nc, ne)) {
                const std::string next_text = editor.rows[static_cast<size_t>(next_row)][0].text;
                const std::string cur_eol = (le > lc) ? source.substr(lc, le - lc) : std::string{};
                const std::string next_eol = (ne > nc) ? source.substr(nc, ne - nc) : cur_eol;
                const std::string new_line = is_directive
                    ? (source.substr(ls, lc - ls) + next_text)
                    : (editor.source_lines[idx].prefix + draft + next_text);
                std::string next_src_erase = source;
                next_src_erase.replace(ls, ne - ls, new_line + next_eol);
                if (is_directive) {
                    SourceDocument probe;
                    int32_t probe_err = 0;
                    const bool erase_ok = parse_code_source(next_src_erase, probe, probe_err, editor.source_blocks);
                    const bool need_blank_body = !erase_ok ||
                        (probe.rows.size() >= editor.rows.size() &&
                         next_row < static_cast<int>(probe.rows.size()) &&
                         !probe.rows[static_cast<size_t>(next_row)].empty() &&
                         !probe.rows[static_cast<size_t>(next_row)][0].editable);
                    if (need_blank_body) {
                        if (trim_source(next_text).empty()) return true;
                        std::string next_src_keep = source;
                        next_src_keep.replace(ls, ne - ls,
                                              new_line + cur_eol + editor.source_lines[idx + 1].prefix + next_eol);
                        return apply_rebuilt_source(self, editor, next_src_keep, row, 0,
                                                    static_cast<int32_t>(draft.size()), false, true, idx + 1, 0);
                    }
                }
                return apply_rebuilt_source(self, editor, next_src_erase, row, 0,
                                            static_cast<int32_t>(draft.size()), false, true, idx + 1, -1);
            }
        }
    }
    return false;
}

size_t source_line_end_index_of(const CodeEditor& editor, int row) {
    const size_t idx = source_line_index_of(editor, row);
    if (idx == std::string::npos) return std::string::npos;
    const int folded = editor.source_lines[idx].inline_attr_source_line;
    if (folded >= 0 && static_cast<size_t>(folded) < editor.source_lines.size()) {
        return std::max(idx, static_cast<size_t>(folded));
    }
    return idx;
}

int decl_block_end_row(const CodeEditor& editor, int row) {
    if (row < 0 || static_cast<size_t>(row) >= editor.declarations.size()) return row;
    if (editor.declarations[static_cast<size_t>(row)].kind == Declaration::Attribute) return row;
    int end = row;
    while (end + 1 < static_cast<int>(editor.declarations.size()) &&
           editor.declarations[static_cast<size_t>(end + 1)].kind == Declaration::Attribute &&
           editor.declarations[static_cast<size_t>(end + 1)].host_kind != Declaration::None) {
        ++end;
    }
    return end;
}

int find_dll_header_end(const CodeEditor& editor, int row) {
    if (row < 0 || static_cast<size_t>(row) >= editor.declarations.size()) return row;
    int end = row;
    const int n = static_cast<int>(editor.declarations.size());
    for (int r = row + 1; r < n; ++r) {
        const auto& d = editor.declarations[static_cast<size_t>(r)];
        if (d.kind == Declaration::DllLib || d.kind == Declaration::DllApi ||
            (d.kind == Declaration::Attribute && d.host_kind == Declaration::DllCmd)) {
            end = r;
        } else {
            break;
        }
    }
    return end;
}

bool insert_declaration_after_row(alg_widget self, CodeEditor& editor, int after_row, Declaration kind,
                                  int target_col) {
    const int anchor_row = (kind == Declaration::Attribute) ? after_row : decl_block_end_row(editor, after_row);
    const size_t idx = source_line_end_index_of(editor, anchor_row);
    if (idx == std::string::npos) return false;
    std::string line_text;
    if (kind == Declaration::Attribute) {
        const size_t base_idx = source_line_index_of(editor, anchor_row);
        std::string indent = "    ";
        if (base_idx != std::string::npos) {
            const auto& sl = editor.source_lines[base_idx];
            if (editor.declarations[static_cast<size_t>(anchor_row)].kind == Declaration::Attribute) {
                const size_t ws = std::min(sl.prefix.size(), sl.prefix.find_first_not_of(" \t"));
                indent = sl.prefix.substr(0, ws);
            } else if (sl.inline_attr_source_line >= 0 &&
                       static_cast<size_t>(sl.inline_attr_source_line) < editor.source_lines.size()) {
                const auto& asl = editor.source_lines[static_cast<size_t>(sl.inline_attr_source_line)];
                const size_t ws = std::min(asl.prefix.size(), asl.prefix.find_first_not_of(" \t"));
                indent = asl.prefix.substr(0, ws);
            } else {
                const size_t ws = std::min(sl.prefix.size(), sl.prefix.find_first_not_of(" \t"));
                indent = sl.prefix.substr(0, ws) + "    ";
            }
        }
        line_text = indent + ".属性 属性名, ";
    } else if (!make_default_decl_line(editor, kind, line_text)) {
        return false;
    }
    std::string source = serialize_source(editor);
    size_t ls = 0, lc = 0, le = 0;
    if (!line_byte_bounds(source, editor.source_bom, idx, ls, lc, le)) return false;
    const std::string eol = detect_source_eol(source);
    const bool has_eol = (le > lc);
    std::string next_src = source;
    next_src.insert(le, has_eol ? (line_text + eol) : (eol + line_text + eol));
    const bool select_all_cell = (kind == Declaration::Attribute) || editor.decl_insert_defaults;
    return apply_rebuilt_source(self, editor, next_src, anchor_row + 1, target_col, 0, select_all_cell, true, idx + 1, 1);
}

bool insert_declaration_before_row(alg_widget self, CodeEditor& editor, int before_row, Declaration kind) {
    const size_t idx = source_line_index_of(editor, before_row);
    if (idx == std::string::npos) return false;
    std::string line_text;
    if (!make_default_decl_line(editor, kind, line_text)) return false;
    std::string source = serialize_source(editor);
    size_t ls = 0, lc = 0, le = 0;
    if (!line_byte_bounds(source, editor.source_bom, idx, ls, lc, le)) return false;
    const std::string eol = detect_source_eol(source);
    std::string next_src = source;
    next_src.insert(ls, line_text + eol);
    const bool select_all_cell = (kind == Declaration::Attribute) || editor.decl_insert_defaults;
    return apply_rebuilt_source(self, editor, next_src, before_row, 0, 0, select_all_cell, true, idx, 1);
}

bool insert_after_declaration_row_on_enter(alg_widget self, CodeEditor& editor, int row, int col) {
    if (row < 0 || !editor.source_mode || row >= static_cast<int>(editor.declarations.size())) return false;
    const auto decl = editor.declarations[static_cast<size_t>(row)];
    const auto kind = decl.kind;
    if (kind == Declaration::None) return false;
    const Declaration eff_kind = decl_effective_kind(decl.kind, decl.host_kind);
    const int attr_nc = decl_attr_name_cell(eff_kind);
    const int attr_vc = decl_attr_value_cell(eff_kind);

    if (attr_nc >= 0 && (col == attr_nc || col == attr_vc) &&
        row < static_cast<int>(editor.rows.size()) &&
        static_cast<size_t>(attr_nc) < editor.rows[static_cast<size_t>(row)].size() &&
        !trim_source(editor.rows[static_cast<size_t>(row)][static_cast<size_t>(attr_nc)].text).empty()) {
        return insert_declaration_after_row(self, editor, row, Declaration::Attribute, attr_nc);
    }
    if (kind == Declaration::Assembly || kind == Declaration::Class) {
        return insert_declaration_after_row(self, editor, row, Declaration::AssemblyVar);
    }
    if (kind == Declaration::Sub) {
        return insert_declaration_after_row(self, editor, row, Declaration::Param);
    }
    if (kind == Declaration::DataType) {
        return insert_declaration_after_row(self, editor, row, Declaration::Member);
    }
    if (kind == Declaration::DllCmd || kind == Declaration::DllLib || kind == Declaration::DllApi) {
        const int header_end = find_dll_header_end(editor, row);
        return insert_declaration_after_row(self, editor, header_end, Declaration::DllParam);
    }
    if (kind == Declaration::Local || kind == Declaration::Param ||
        kind == Declaration::AssemblyVar || kind == Declaration::Global ||
        kind == Declaration::Member || kind == Declaration::Constant ||
        kind == Declaration::DllParam) {
        return insert_declaration_after_row(self, editor, row, kind);
    }
    return false;
}

bool enter_source_declaration(alg_widget self, CodeEditor& editor) {
    const int row = editor.row;
    const int col = editor.column;
    if (row < 0 || !editor.source_mode) return false;
    if (editor.declarations[static_cast<size_t>(row)].kind == Declaration::None) return false;

    const char* raw = alg_widget_get_text(editor.input.widget);
    const std::string draft = raw ? raw : "";
    if (invalid_source_cell(editor, editor.source_blocks, row, col, draft)) return false;
    const size_t rows_before = editor.rows.size();
    finish(self, editor, true, false, false, false);

    // 清空属性名触发 finish() 删除续行时，原行号已指向下一行，直接结束编辑而非误插声明。
    if (editor.rows.size() < rows_before) {
        alg_widget_set_focus(self);
        editor.self_focused = true;
        if (editor.edit_end) editor.edit_end(self, editor.edit_end_user);
        return true;
    }

    if (insert_after_declaration_row_on_enter(self, editor, row, col)) {
        return true;
    }
    // finish(..., focus=false, notify=false) 已退出内联编辑态，此处补回焦点与预览/结束通知。
    alg_widget_set_focus(self);
    editor.self_focused = true;
    notify_source_preview(self, editor, 0);
    if (editor.edit_end) editor.edit_end(self, editor.edit_end_user);
    return true;
}

bool insert_local_variable_in_current_sub(alg_widget self, CodeEditor& editor) {
    if (!editor.source_mode || editor.rows.empty()) return false;
    const int cur_row = editor.row >= 0 ? editor.row : (editor.active_row >= 0 ? editor.active_row : 0);
    if (editor.row >= 0) finish(self, editor, true, false, false, false);
    const int sub_row = find_enclosing_sub_row(editor, cur_row);
    if (sub_row < 0) return false;
    int insert_after = sub_row;
    const int end = sub_body_end(editor, sub_row);
    for (int r = sub_row + 1; r <= end; ++r) {
        const auto& d = editor.declarations[static_cast<size_t>(r)];
        const auto ek = decl_effective_kind(d.kind, d.host_kind);
        if (ek == Declaration::Sub || ek == Declaration::Param || ek == Declaration::Local) insert_after = r;
        else break;
    }
    return insert_declaration_after_row(self, editor, insert_after, Declaration::Local);
}

bool insert_param_in_current_sub(alg_widget self, CodeEditor& editor) {
    if (!editor.source_mode || editor.rows.empty()) return false;
    const int cur_row = editor.row >= 0 ? editor.row : (editor.active_row >= 0 ? editor.active_row : 0);
    if (editor.row >= 0) finish(self, editor, true, false, false, false);
    const int clamped = std::min(cur_row, static_cast<int>(editor.rows.size()) - 1);
    const auto clamped_ek = decl_effective_kind(editor.declarations[static_cast<size_t>(clamped)].kind,
                                                editor.declarations[static_cast<size_t>(clamped)].host_kind);
    if (dll_row(clamped_ek)) {
        const int last_dll = find_decl_cluster_end(editor, clamped, Declaration::DllCmd);
        return insert_declaration_after_row(self, editor, last_dll, Declaration::DllParam);
    }
    const int sub_row = find_enclosing_sub_row(editor, clamped);
    if (sub_row < 0) return false;
    int insert_after = sub_row;
    const int end = sub_body_end(editor, sub_row);
    for (int r = sub_row + 1; r <= end; ++r) {
        const auto& d = editor.declarations[static_cast<size_t>(r)];
        const auto ek = decl_effective_kind(d.kind, d.host_kind);
        if (ek == Declaration::Param || (d.kind == Declaration::Attribute && d.host_kind == Declaration::Sub))
            insert_after = r;
        else break;
    }
    return insert_declaration_after_row(self, editor, insert_after, Declaration::Param);
}

bool insert_before_current_row(alg_widget self, CodeEditor& editor) {
    if (!editor.source_mode || editor.rows.empty()) return false;
    const int cur_row = active_or_edit_row(editor);
    if (cur_row < 0 || cur_row >= static_cast<int>(editor.rows.size())) return false;
    if (editor.row >= 0) {
        const char* raw = alg_widget_get_text(editor.input.widget);
        const std::string draft = raw ? raw : "";
        if (invalid_source_cell(editor, editor.source_blocks, editor.row, editor.column, draft)) return false;
        finish(self, editor, true, false, false, false);
    }
    const auto kind = editor.declarations[static_cast<size_t>(cur_row)].kind;
    if (kind == Declaration::Local || kind == Declaration::Param ||
        kind == Declaration::AssemblyVar || kind == Declaration::Global ||
        kind == Declaration::Member || kind == Declaration::Constant ||
        kind == Declaration::DllParam) {
        return insert_declaration_before_row(self, editor, cur_row, kind);
    }
    if (kind != Declaration::None) return false;
    if (is_synthetic_blank_landing(editor, cur_row)) {
        return materialize_blank_landing(self, editor, cur_row, true);
    }
    const size_t idx = source_line_index_of(editor, cur_row);
    if (idx == std::string::npos) return false;
    std::string source = serialize_source(editor);
    size_t ls = 0, lc = 0, le = 0;
    if (!line_byte_bounds(source, editor.source_bom, idx, ls, lc, le)) return false;
    const std::string eol = detect_source_eol(source);
    std::string indent = editor.source_lines[idx].prefix;
    if (indent.ends_with('.')) indent.pop_back();
    bool needs_sep = false;
    if (idx > 0 && editor.source_lines[idx - 1].row >= 0) {
        const auto pk = editor.declarations[static_cast<size_t>(editor.source_lines[idx - 1].row)].kind;
        if (pk != Declaration::None) needs_sep = true;
    }
    const std::string insertion = needs_sep ? (eol + indent + eol) : (indent + eol);
    const int delta = needs_sep ? 2 : 1;
    source.insert(ls, insertion);
    return apply_rebuilt_source(self, editor, source, cur_row, 0, 0, false, true, idx, delta);
}

bool insert_blank_row_below(alg_widget self, CodeEditor& editor) {
    if (editor.readonly) return false;
    if (!editor.source_mode || editor.rows.empty()) return false;
    const int cur_row = active_or_edit_row(editor);
    if (cur_row < 0 || cur_row >= static_cast<int>(editor.rows.size())) return false;
    if (editor.row >= 0) {
        const char* raw = alg_widget_get_text(editor.input.widget);
        const std::string draft = raw ? raw : "";
        if (invalid_source_cell(editor, editor.source_blocks, editor.row, editor.column, draft)) return false;
        finish(self, editor, true, false, false, false);
    }
    const auto kind = editor.declarations[static_cast<size_t>(cur_row)].kind;
    if (kind == Declaration::None) {
        if (is_synthetic_blank_landing(editor, cur_row)) {
            return materialize_blank_landing(self, editor, cur_row, true);
        }
        const size_t idx = source_line_index_of(editor, cur_row);
        if (idx == std::string::npos) return false;
        std::string source = serialize_source(editor);
        size_t ls = 0, lc = 0, le = 0;
        if (!line_byte_bounds(source, editor.source_bom, idx, ls, lc, le)) return false;
        const std::string eol = detect_source_eol(source);
        const bool directive = editor.source_lines[idx].prefix.ends_with('.');
        std::string indent = editor.source_lines[idx].prefix;
        if (directive) indent.pop_back();
        SourceRole role = SourceRole::Plain;
        if (directive && !editor.source_lines[idx].fields.empty()) {
            const auto& sl = editor.source_lines[idx];
            source_marker(editor,
                          sl.source_directive_word.empty() ? std::string_view(sl.fields.front())
                                                           : std::string_view(sl.source_directive_word),
                          role);
        }
        const std::string body_indent = (role == SourceRole::Start || role == SourceRole::Branch)
            ? child_indent(editor.source_lines, idx, indent) : indent;
        const bool has_eol = (le > lc);
        source.insert(le, has_eol ? (body_indent + eol) : (eol + body_indent + eol));
        return apply_rebuilt_source(self, editor, source, cur_row + 1, 0, 0, false, true, idx + 1, 1);
    }
    if (kind == Declaration::Sub || kind == Declaration::Param || kind == Declaration::Local) {
        const int found_sub = find_enclosing_sub_row(editor, cur_row);
        const int sub_row = found_sub >= 0 ? found_sub : cur_row;
        if (editor.declarations[static_cast<size_t>(sub_row)].sub_folded) {
            editor.declarations[static_cast<size_t>(sub_row)].sub_folded = false;
        }
        const int end = sub_body_end(editor, sub_row);
        int last_decl = sub_row;
        bool has_stmt = false;
        for (int r = sub_row + 1; r <= end; ++r) {
            const auto& d = editor.declarations[static_cast<size_t>(r)];
            const auto ek = decl_effective_kind(d.kind, d.host_kind);
            if (ek == Declaration::Sub || ek == Declaration::Param || ek == Declaration::Local) last_decl = r;
            else { has_stmt = true; break; }
        }
        const size_t idx = source_line_end_index_of(editor, last_decl);
        if (idx == std::string::npos) return false;
        std::string source = serialize_source(editor);
        size_t ls = 0, lc = 0, le = 0;
        if (!line_byte_bounds(source, editor.source_bom, idx, ls, lc, le)) return false;
        const std::string eol = detect_source_eol(source);
        const bool has_eol = (le > lc);
        if (has_stmt) {
            size_t sep_idx = idx;
            if (idx + 1 < editor.source_lines.size() && editor.source_lines[idx + 1].row < 0) {
                sep_idx = idx + 1;
                line_byte_bounds(source, editor.source_bom, sep_idx, ls, lc, le);
            }
            const bool sep_has_eol = (le > lc);
            source.insert(le, sep_has_eol ? eol : (eol + eol));
            return apply_rebuilt_source(self, editor, source, last_decl + 1, 0, 0, false, true, sep_idx + 1, 1);
        }
        const bool has_hidden_sep = (idx + 1 < editor.source_lines.size() &&
                                     editor.source_lines[idx + 1].row < 0 &&
                                     editor.source_lines[idx + 1].original.find_first_not_of(" \t\r\n") == std::string::npos);
        const int ins_lines = has_hidden_sep ? 1 : 2;
        if (has_hidden_sep) {
            source.insert(le, has_eol ? eol : (eol + eol));
        } else {
            source.insert(le, has_eol ? (eol + eol) : (eol + eol + eol));
        }
        return apply_rebuilt_source(self, editor, source, last_decl + 1, 0, 0, false, true, idx + 1, ins_lines);
    }
    if (kind == Declaration::AssemblyVar || kind == Declaration::Global ||
        kind == Declaration::Member || kind == Declaration::Constant ||
        kind == Declaration::DllParam) {
        return insert_declaration_after_row(self, editor, cur_row, kind);
    }
    if (kind == Declaration::DataType) {
        return insert_declaration_after_row(self, editor, cur_row, Declaration::Member);
    }
    if (kind == Declaration::DllCmd || kind == Declaration::DllLib || kind == Declaration::DllApi) {
        const int header_end = find_dll_header_end(editor, cur_row);
        return insert_declaration_after_row(self, editor, header_end, Declaration::DllParam);
    }
    return false;
}

bool duplicate_current_row(alg_widget self, CodeEditor& editor, bool keep_edit) {
    if (!editor.source_mode || editor.rows.empty()) return false;
    const int cur_row = active_or_edit_row(editor);
    if (cur_row < 0 || cur_row >= static_cast<int>(editor.rows.size())) return false;
    if (editor.row >= 0) {
        const char* raw = alg_widget_get_text(editor.input.widget);
        const std::string draft = raw ? raw : "";
        if (invalid_source_cell(editor, editor.source_blocks, editor.row, editor.column, draft)) return false;
        finish(self, editor, true, false, false, false);
    }
    const size_t idx = source_line_index_of(editor, cur_row);
    if (idx == std::string::npos) return false;
    const auto kind = editor.declarations[static_cast<size_t>(cur_row)].kind;
    if (kind == Declaration::None) {
        if (editor.source_lines[idx].prefix.ends_with('.')) return false;
        std::string source = serialize_source(editor);
        size_t ls = 0, lc = 0, le = 0;
        if (!line_byte_bounds(source, editor.source_bom, idx, ls, lc, le)) return false;
        const std::string line_copy = source.substr(ls, lc - ls);
        const std::string eol = detect_source_eol(source);
        const bool has_eol = (le > lc);
        source.insert(le, has_eol ? (line_copy + eol) : (eol + line_copy + eol));
        return apply_rebuilt_source(self, editor, source, cur_row + 1, 0, -1, false, keep_edit, idx + 1, 1);
    }
    if (kind == Declaration::Local || kind == Declaration::Param ||
        kind == Declaration::AssemblyVar || kind == Declaration::Global ||
        kind == Declaration::Member || kind == Declaration::Constant ||
        kind == Declaration::DllParam) {
        std::string source = serialize_source(editor);
        size_t ls = 0, lc = 0, le = 0;
        if (!line_byte_bounds(source, editor.source_bom, idx, ls, lc, le)) return false;
        std::string line_copy = source.substr(ls, lc - ls);
        const size_t pref_len = editor.source_lines[idx].prefix.size();
        const std::string base = editor.rows[static_cast<size_t>(cur_row)].empty()
            ? std::string("变量") : editor.rows[static_cast<size_t>(cur_row)][0].text;
        const std::string fresh = unique_decl_name(editor, base);
        if (pref_len <= line_copy.size()) {
            const size_t comma = line_copy.find(',', pref_len);
            const size_t name_end = (comma == std::string::npos) ? line_copy.size() : comma;
            line_copy.replace(pref_len, name_end - pref_len, fresh);
        }
        const int end_row = decl_block_end_row(editor, cur_row);
        const size_t end_idx = source_line_end_index_of(editor, end_row);
        size_t els = 0, elc = 0, ele = 0;
        if (end_idx == std::string::npos || !line_byte_bounds(source, editor.source_bom, end_idx, els, elc, ele))
            return false;
        const std::string eol = detect_source_eol(source);
        const bool has_eol = (ele > elc);
        source.insert(ele, has_eol ? (line_copy + eol) : (eol + line_copy + eol));
        return apply_rebuilt_source(self, editor, source, end_row + 1, 0, 0, keep_edit, keep_edit, end_idx + 1, 1);
    }
    return false;
}

bool fold_or_unfold_enclosing(alg_widget self, CodeEditor& editor, bool want_fold) {
    if (editor.rows.empty()) return false;
    if ((editor.editing_param || (editor.active_param_row >= 0 && !editor.active_param_path.empty())) &&
        editor.active_param_row >= 0 && !editor.active_param_path.empty()) {
        const int prow = editor.active_param_row;
        const ParamPath ppath = editor.active_param_path;
        if (want_fold) {
            if (is_param_path_expanded(editor, prow, ppath)) {
                set_param_path_expanded_impl(self, editor, prow, ppath, false);
                begin_param_edit_path(self, editor, prow, ppath, 1e6f);
                return true;
            }
            if (editor.editing_param) finish_param_edit(self, editor, true, true);
            const ParamPath parent_tbl(ppath.begin(), ppath.end() - 1);
            if (parent_tbl.empty()) {
                editor.active_param_row = -1;
                editor.active_param_path.clear();
                focus_cell(self, editor, prow, 0, false);
            } else {
                begin_param_edit_path(self, editor, prow, parent_tbl, 1e6f);
            }
            return true;
        }
        const auto pt = editor.param_tables.find(prow);
        const ExpandedParamTable* node = nullptr;
        int leaf_idx = -1;
        if (pt != editor.param_tables.end() &&
            find_param_table_and_index(pt->second, ppath, node, leaf_idx) &&
            static_cast<size_t>(leaf_idx) < node->can_expand.size() &&
            node->can_expand[static_cast<size_t>(leaf_idx)] != 0 &&
            !is_param_path_expanded(editor, prow, ppath)) {
            set_param_path_expanded_impl(self, editor, prow, ppath, true);
            return true;
        }
        return false;
    }
    const bool was_editing = (editor.row >= 0);
    const int cur_row = active_or_edit_row(editor);
    if (cur_row < 0 || cur_row >= static_cast<int>(editor.rows.size())) return false;
    const int cur_col = was_editing ? editor.column : editor.active_col;
    const Declaration kind = editor.source_mode
        ? editor.declarations[static_cast<size_t>(cur_row)].kind : Declaration::None;

    if (editor.source_mode && kind != Declaration::None && kind != Declaration::Sub) {
        const bool start_edit = was_editing || is_active_flag_cell(editor);
        if (was_editing) finish(self, editor, true, true);
        step_tab_cell(self, editor, cur_row, cur_col, want_fold, start_edit);
        return true;
    }

    if (want_fold) {
        if (editor.source_mode && is_param_root_expanded(editor, cur_row)) {
            algui_code_editor_set_param_expanded(self, cur_row, 0);
            return true;
        }
        if (Flow* f = flow_at_head(editor, cur_row); f && f->last > f->first && !f->folded) {
            f->folded = true;
            editor.layout_dirty = true;
            alg_widget_invalidate(self);
            return true;
        }
        Flow* inner = nullptr;
        for (auto& f : editor.flows) {
            if (!f.folded && f.first < cur_row && cur_row <= f.last &&
                (!inner || f.first > inner->first)) {
                inner = &f;
            }
        }
        if (inner) {
            if (editor.row > inner->first && editor.row <= inner->last) finish(self, editor, true, true);
            inner->folded = true;
            editor.active_row = inner->first;
            editor.active_col = 0;
            editor.layout_dirty = true;
            scroll_row_into_view(self, editor, inner->first);
            alg_widget_invalidate(self);
            return true;
        }
        if (editor.source_mode) {
            const int r = find_enclosing_sub_row(editor, cur_row);
            if (r >= 0) {
                const int end = sub_body_end(editor, r);
                if (end > r && !editor.declarations[static_cast<size_t>(r)].sub_folded) {
                    if (editor.row > r && editor.row <= end) finish(self, editor, true, true);
                    editor.declarations[static_cast<size_t>(r)].sub_folded = true;
                    editor.active_row = r;
                    editor.active_col = 0;
                    editor.layout_dirty = true;
                    scroll_row_into_view(self, editor, r);
                    alg_widget_invalidate(self);
                    return true;
                }
            }
        }
        return false;
    }
    if (Flow* f = flow_at_head(editor, cur_row); f && f->last > f->first && f->folded) {
        f->folded = false;
        editor.layout_dirty = true;
        alg_widget_invalidate(self);
        return true;
    }
    if (editor.source_mode && kind == Declaration::Sub) {
        if (editor.declarations[static_cast<size_t>(cur_row)].sub_folded) {
            editor.declarations[static_cast<size_t>(cur_row)].sub_folded = false;
            editor.layout_dirty = true;
            alg_widget_invalidate(self);
            return true;
        }
        const bool start_edit = was_editing || is_active_flag_cell(editor);
        if (was_editing) finish(self, editor, true, true);
        step_tab_cell(self, editor, cur_row, cur_col, false, start_edit);
        return true;
    }
    if (editor.source_mode && can_expand_call_live(self, editor, cur_row) &&
        !is_param_root_expanded(editor, cur_row)) {
        algui_code_editor_set_param_expanded(self, cur_row, 1);
        return true;
    }
    return false;
}

bool jump_adjacent_sub(alg_widget self, CodeEditor& editor, int dir, bool keep_edit) {
    if (!editor.source_mode || editor.declarations.empty()) return false;
    const int cur_row = editor.row >= 0 ? editor.row
        : (editor.active_row >= 0 ? editor.active_row : 0);
    const int n = static_cast<int>(editor.declarations.size());
    int target = -1;
    for (int r = cur_row + dir; r >= 0 && r < n; r += dir) {
        if (editor.declarations[static_cast<size_t>(r)].kind == Declaration::Sub) {
            target = r;
            break;
        }
    }
    if (target < 0) return false;
    if (editor.row >= 0) finish(self, editor, true, false);
    focus_cell(self, editor, target, 0, keep_edit, 0.0f, false);
    return true;
}

bool apply_comment_rows(alg_widget self, CodeEditor& editor, int lo, int hi, CommentOp op, bool keep_edit) {
    if (!editor.source_mode || lo < 0 || hi < lo || hi >= static_cast<int>(editor.rows.size())) return false;
    if (editor.row >= 0) finish(self, editor, true, false, false, false);
    const auto is_commented_sv = [](std::string_view t) -> bool {
        return t.starts_with('\'') || t.starts_with("’") || t.starts_with("‘") || t.starts_with("//");
    };
    bool all_commented = true;
    bool has_any = false;
    for (int r = lo; r <= hi; ++r) {
        if (editor.declarations[static_cast<size_t>(r)].kind != Declaration::None) continue;
        const size_t idx = source_line_index_of(editor, r);
        if (idx == std::string::npos || editor.source_lines[idx].prefix.ends_with('.')) continue;
        const auto t = trim_source(editor.rows[static_cast<size_t>(r)][0].text);
        if (t.empty()) continue;
        has_any = true;
        if (!is_commented_sv(t)) all_commented = false;
    }
    if (!has_any) return false;
    const bool do_uncomment = (op == CommentOp::Uncomment) || (op == CommentOp::Toggle && all_commented);
    push_undo_snapshot(editor);
    bool modified = false;
    for (int r = lo; r <= hi; ++r) {
        if (editor.declarations[static_cast<size_t>(r)].kind != Declaration::None) continue;
        const size_t idx = source_line_index_of(editor, r);
        if (idx == std::string::npos || editor.source_lines[idx].prefix.ends_with('.')) continue;
        std::string& txt = editor.rows[static_cast<size_t>(r)][0].text;
        const auto t = trim_source(txt);
        if (t.empty()) continue;
        if (do_uncomment) {
            const size_t lead = txt.find_first_not_of(" \t");
            if (lead != std::string::npos) {
                const std::string_view rest = std::string_view(txt).substr(lead);
                if (rest.starts_with("' ")) { txt.erase(lead, 2); modified = true; }
                else if (rest.starts_with("'")) { txt.erase(lead, 1); modified = true; }
                else if (rest.starts_with("’ ")) { txt.erase(lead, std::string_view("’ ").size()); modified = true; }
                else if (rest.starts_with("’")) { txt.erase(lead, std::string_view("’").size()); modified = true; }
                else if (rest.starts_with("‘ ")) { txt.erase(lead, std::string_view("‘ ").size()); modified = true; }
                else if (rest.starts_with("‘")) { txt.erase(lead, std::string_view("‘").size()); modified = true; }
                else if (rest.starts_with("// ")) { txt.erase(lead, 3); modified = true; }
                else if (rest.starts_with("//")) { txt.erase(lead, 2); modified = true; }
            }
        } else {
            if (!is_commented_sv(t)) {
                txt = "' " + txt;
                modified = true;
            }
        }
        editor.rows[static_cast<size_t>(r)][0].spans.clear();
    }
    if (!modified) {
        if (keep_edit && lo == hi) focus_cell(self, editor, lo, 0, true, 1e6f);
        return true;
    }
    invalidate_source_cache(editor);
    editor.layout_dirty = true;
    const std::string src = serialize_source(editor);
    if (keep_edit && lo == hi) focus_cell(self, editor, lo, 0, true, 1e6f);
    else alg_widget_invalidate(self);
    if (editor.change) editor.change(self, lo, 0, editor.rows[static_cast<size_t>(lo)][0].text.c_str(), editor.change_user);
    if (editor.preview) editor.preview(self, src.c_str(), 0, editor.preview_user);
    return true;
}

bool handle_auto_pair(alg_widget self, CodeEditor& editor, std::string_view text_utf8) {
    if (!editor.input.widget || text_utf8.empty()) return false;
    if (!style_flag(self, "code-auto-close-pairs", true)) return false;
    const auto close_for_open = [](std::string_view open_tok) noexcept -> const char* {
        if (open_tok == "(") return ")";
        if (open_tok == "[") return "]";
        if (open_tok == "{") return "}";
        if (open_tok == "\"") return "\"";
        if (open_tok == "“") return "”";
        if (open_tok == "（") return "）";
        if (open_tok == "【") return "】";
        if (open_tok == "［") return "］";
        if (open_tok == "｛") return "｝";
        return nullptr;
    };
    const char* exact_close = close_for_open(text_utf8);
    const bool is_open = (exact_close != nullptr);
    const bool is_close = (text_utf8 == ")" || text_utf8 == "]" || text_utf8 == "}" ||
                           text_utf8 == "”" || text_utf8 == "）" || text_utf8 == "】" ||
                           text_utf8 == "］" || text_utf8 == "｝");

    const char* suffix_close = nullptr;
    if (!is_open && !is_close) {
        static constexpr std::string_view kSuffixOpens[] = {"（", "【", "［", "｛", "“", "(", "[", "{"};
        for (std::string_view so : kSuffixOpens) {
            if (text_utf8.size() > so.size() && text_utf8.ends_with(so)) {
                suffix_close = close_for_open(so);
                break;
            }
        }
        if (!suffix_close) return false;
    }

    int32_t s = 0, e = 0;
    algui_edit_box_selection(editor.input.widget, &s, &e);
    const char* raw = alg_widget_get_text(editor.input.widget);
    std::string cur = raw ? raw : "";
    const auto b = edit_offsets(cur);
    if (s != e) {
        if (!is_open) return false;
        const int32_t lo = std::min(s, e);
        const int32_t hi = std::max(s, e);
        const size_t lo_i = std::min<size_t>(static_cast<size_t>(std::max(0, lo)), b.size() - 1);
        const size_t hi_i = std::min<size_t>(static_cast<size_t>(std::max(0, hi)), b.size() - 1);
        const size_t b_lo = b[lo_i];
        const size_t b_hi = b[hi_i];
        const std::string selected = cur.substr(b_lo, b_hi - b_lo);
        const std::string wrapped = std::string(text_utf8) + selected + exact_close;
        const auto open_breaks = edit_offsets(text_utf8);
        const int32_t open_cps = std::max<int32_t>(1, static_cast<int32_t>(open_breaks.size()) - 1);
        cur.replace(b_lo, b_hi - b_lo, wrapped);
        editor.pending_auto_close_tail.clear();
        alg_widget_set_text(editor.input.widget, cur.c_str());
        algui_edit_box_set_selection(editor.input.widget, lo + open_cps, hi + open_cps);
        alg_widget_invalidate(self);
        if (editor.draft && editor.row >= 0) {
            editor.draft(self, editor.row, editor.column, cur.c_str(), editor.draft_user);
        }
        if (editor.source_mode && editor.preview && editor.row >= 0) {
            const auto source = serialize_source(editor, editor.row, editor.column, cur);
            editor.preview(self, source.c_str(), 0, editor.preview_user);
        }
        notify_caret_change(self, editor);
        return true;
    }

    const size_t idx_c = std::min<size_t>(static_cast<size_t>(std::max(0, s)), b.size() - 1);
    const size_t caret = b[idx_c];
    const std::string_view tail = std::string_view(cur).substr(caret);

    if ((is_close || text_utf8 == "\"") && tail.starts_with(text_utf8)) {
        if (!editor.pending_auto_close_tail.empty() && tail == editor.pending_auto_close_tail) {
            editor.pending_auto_close_tail.erase(0, text_utf8.size());
        }
        algui_edit_box_set_caret(editor.input.widget, s + 1);
        alg_widget_invalidate(self);
        notify_caret_change(self, editor);
        return true;
    }
    if (!is_open && !suffix_close) return false;

    if (text_utf8 == "\"") {
        size_t quotes_before = 0;
        for (size_t qi = 0; qi < caret; ++qi) {
            if (cur[qi] == '"') ++quotes_before;
        }
        if ((quotes_before & 1u) != 0u) return false;
    }

    if (!tail.empty()) {
        const char nc = tail.front();
        const bool boundary = (nc == ' ' || nc == '\t' || nc == ')' || nc == ']' || nc == '}' || nc == ',' || nc == '\'' ||
                               tail.starts_with("）") || tail.starts_with("】") || tail.starts_with("］") ||
                               tail.starts_with("｝") || tail.starts_with("，") || tail.starts_with("”"));
        if (!boundary) return false;
    }
    const char* close_str = exact_close ? exact_close : suffix_close;
    const auto in_breaks = edit_offsets(text_utf8);
    const int32_t in_cps = std::max<int32_t>(1, static_cast<int32_t>(in_breaks.size()) - 1);
    // 先拷贝插入前的尾缀，避免 cur.insert(...) 导致 string_view tail 悬空或内容错位
    const bool extend_auto_tail = tail.empty() ||
        (!editor.pending_auto_close_tail.empty() && tail == editor.pending_auto_close_tail);
    const std::string old_tail(tail);
    cur.insert(caret, std::string(text_utf8) + close_str);
    alg_widget_set_text(editor.input.widget, cur.c_str());
    algui_edit_box_set_caret(editor.input.widget, s + in_cps);
    if (extend_auto_tail &&
        (std::strcmp(close_str, ")") == 0 || std::strcmp(close_str, "]") == 0 || std::strcmp(close_str, "}") == 0 ||
         std::strcmp(close_str, "\"") == 0 || std::strcmp(close_str, "”") == 0 ||
         std::strcmp(close_str, "）") == 0 || std::strcmp(close_str, "】") == 0 ||
         std::strcmp(close_str, "］") == 0 || std::strcmp(close_str, "｝") == 0)) {
        editor.pending_auto_close_tail = std::string(close_str) + old_tail;
    }
    alg_widget_invalidate(self);
    if (editor.draft && editor.row >= 0) {
        editor.draft(self, editor.row, editor.column, cur.c_str(), editor.draft_user);
    }
    if (editor.source_mode && editor.preview && editor.row >= 0) {
        const auto source = serialize_source(editor, editor.row, editor.column, cur);
        editor.preview(self, source.c_str(), 0, editor.preview_user);
    }
    notify_caret_change(self, editor);
    return true;
}

void edit_inserted_row(alg_widget self, CodeEditor& editor, int target) {
    const auto body = alg_widget_get_bounds(self);
    sync_view(self, editor, body);
    auto bounds = cell_rect(editor, body, target, 0);
    auto& vp = editor.viewport;
    vp.y += std::min(0.0f, bounds.y - body.y) +
            std::max(0.0f, bounds.y + bounds.h - (body.y + vp.view_h));
    const float left = body.x + (editor.source_mode ? 22 + editor.number_gutter + editor.fold_gutter : 0);
    if (bounds.x < left) vp.x -= left - bounds.x;
    if (bounds.x + kPadding > body.x + vp.view_w) vp.x += bounds.x + kPadding - (body.x + vp.view_w);
    vp.clamp();
    bounds = cell_rect(editor, body, target, 0);
    if (begin(self, editor, bounds, target, 0, 0)) algui_edit_box_set_caret(editor.input.widget, 0);
}

int32_t apply_history_step(alg_widget widget, CodeEditor* editor,
                           std::vector<std::string>& from_stack,
                           std::vector<std::string>& to_stack) {
    if (!editor || !editor->source_mode) return 0;
    const bool is_undo = (&from_stack == &editor->history.undo);
    if (editor->row >= 0 || editor->editing_param) {
        finish(widget, *editor, is_undo, false, false, false);
    }
    if (from_stack.empty()) {
        alg_widget_set_focus(widget);
        return 0;
    }
    std::string current = serialize_source(*editor);
    std::string target = std::move(from_stack.back());
    from_stack.pop_back();
    SourceDocument parsed;
    int32_t err = 0;
    if (!parse_code_source(target, parsed, err, editor->source_blocks)) {
        alg_widget_set_focus(widget);
        return 0;
    }
    to_stack.push_back(std::move(current));
    editor->history.trim(to_stack);
    install_source(widget, editor, parsed);
    if (!editor->rows.empty()) {
        editor->active_row = std::clamp(editor->active_row < 0 ? 0 : editor->active_row,
                                        0, static_cast<int>(editor->rows.size()) - 1);
        scroll_row_into_view(widget, *editor, editor->active_row);
    }
    alg_widget_set_focus(widget);
    if (editor->change) {
        const int r = std::max(0, editor->active_row);
        const std::string txt = (!editor->rows.empty() && r < static_cast<int>(editor->rows.size()) &&
                                 !editor->rows[static_cast<size_t>(r)].empty())
            ? editor->rows[static_cast<size_t>(r)][0].text : std::string{};
        editor->change(widget, r, 0, txt.c_str(), editor->change_user);
    }
    if (editor->preview) editor->preview(widget, target.c_str(), 0, editor->preview_user);
    return 1;
}

bool format_current_statement_line(alg_widget self, CodeEditor& editor) {
    if (!editor.source_mode || editor.rows.empty()) return false;
    const int cur = active_or_edit_row(editor);
    if (cur < 0 || cur >= static_cast<int>(editor.declarations.size())) return false;
    if (editor.row >= 0) finish(self, editor, true, false, false, false);
    if (editor.declarations[static_cast<size_t>(cur)].kind != Declaration::None) return true;
    auto* cell = cell_at(editor, cur, 0);
    if (!cell || trim_source(cell->text).empty()) return true;
    const std::string formatted = format_easy_statement(cell->text);
    if (!formatted.empty() && formatted != cell->text) {
        push_undo_snapshot(editor);
        cell->text = formatted;
        cell->spans.clear();
        cell->width_gen = 0;
        invalidate_source_cache(editor);
        editor.layout_dirty = true;
        if (editor.change) editor.change(self, cur, 0, cell->text.c_str(), editor.change_user);
        notify_source_preview(self, editor, 0);
        alg_widget_invalidate(self);
    }
    return true;
}

bool jump_bookmark_dir(alg_widget self, CodeEditor& editor, int dir) {
    const int n = static_cast<int>(editor.rows.size());
    if (n <= 0 || editor.row_flags.empty()) return false;
    const int cur = std::clamp(active_or_edit_row(editor), 0, n - 1);
    for (int step = 1; step <= n; ++step) {
        const int r = (cur + dir * step + n * 2) % n;
        if (static_cast<size_t>(r) < editor.row_flags.size() &&
            (editor.row_flags[static_cast<size_t>(r)] & ALGUI_CODE_ROW_BOOKMARK)) {
            if (editor.row >= 0) finish(self, editor, true, false);
            focus_cell(self, editor, r, 0, false);
            return true;
        }
    }
    return false;
}

} // namespace algui::code_editor
