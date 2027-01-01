#include "code_editor_internal.h"

#include "../base/edit_line.h"

#include <cstring>

namespace algui::code_editor {

namespace {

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

} // namespace algui::code_editor
