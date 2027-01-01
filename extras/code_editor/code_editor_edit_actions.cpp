#include "code_editor_internal.h"

#include "../base/edit_line.h"

#include <cstring>

namespace algui::code_editor {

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
    if (!code_style_flag(self, "code-auto-close-pairs", true)) return false;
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
