#include "code_editor_flow_internal.h"

#include <iterator>

namespace algui::code_editor {

std::string extract_flow_parens_inner(std::string_view line) {
    size_t open = line.find('(');
    size_t open_len = 1u;
    const size_t open_fw = line.find("（");
    if (open_fw != std::string_view::npos && (open == std::string_view::npos || open_fw < open)) {
        open = open_fw;
        open_len = 3u;
    }
    if (open == std::string_view::npos) return {};
    size_t close = line.rfind(')');
    const size_t close_fw = line.rfind("）");
    if (close_fw != std::string_view::npos && (close == std::string_view::npos || close_fw > close)) {
        close = close_fw;
    }
    if (close == std::string_view::npos || close <= open + open_len) return {};
    return std::string(trim_source(line.substr(open + open_len, close - (open + open_len))));
}

bool convert_flow_block_from_edit(alg_widget self, CodeEditor& editor, int row,
                                  std::string_view raw_text,
                                  bool focus_widget, bool start_edit,
                                  bool enter_after) {
    if (!editor.source_mode || row < 0 || row >= static_cast<int>(editor.rows.size())) return false;
    const size_t idx = source_line_index_of(editor, row);
    if (idx == std::string::npos || !editor.source_lines[idx].prefix.ends_with('.')) return false;

    std::string_view word = trim_source(raw_text);
    if (word.starts_with('.')) word = trim_source(word.substr(1));
    if (word.empty() || word.find_first_of("\r\n") != std::string_view::npos) return false;

    SourceRole new_role = SourceRole::Plain;
    const SourceBlock* new_rule = source_marker(editor.source_blocks, word, new_role);
    if (!new_rule) return false;

    std::string_view matched_kw;
    if (new_role == SourceRole::Start) matched_kw = new_rule->start;
    else if (new_role == SourceRole::Branch) matched_kw = new_rule->branch;
    else if (new_role == SourceRole::End) matched_kw = new_rule->end;
    else return false;
    if (matched_kw.empty() || !condition_matches(word, matched_kw)) return false;

    const std::string orig_src = serialize_source(editor);
    const std::string eol = detect_source_eol(orig_src);
    const bool had_trailing_eol = !orig_src.empty() && orig_src.back() == '\n';
    const size_t nlines = editor.source_lines.size();
    std::vector<std::string> lines = split_source_lines_indexed(orig_src, editor.source_bom);
    if (lines.size() != nlines) return false;

    const auto blocks = source_delete::collect_source_flow_blocks(lines, editor.source_blocks);
    const source_delete::SourceFlowBlock* owner_blk = nullptr;
    enum class EditPos { None, Head, LoopFoot, SecondaryBranch };
    EditPos edit_pos = EditPos::None;
    for (const auto& b : blocks) {
        if (b.close_idx == std::string::npos) continue;
        if (b.open_idx == idx) {
            owner_blk = &b;
            edit_pos = EditPos::Head;
            break;
        }
        if (b.close_idx == idx && b.kind == FlowKind::Loop) {
            owner_blk = &b;
            edit_pos = EditPos::LoopFoot;
            break;
        }
        for (size_t bi : b.branch_idxs) {
            if (bi == idx) {
                owner_blk = &b;
                edit_pos = EditPos::SecondaryBranch;
                break;
            }
        }
        if (owner_blk) break;
    }
    if (!owner_blk || edit_pos == EditPos::None) return false;

    auto fmt_directive = [](const std::string& no_dot) -> std::string {
        const std::string f = format_easy_statement(no_dot);
        return f.empty() ? no_dot : f;
    };

    const std::string_view rest_raw = trim_source(word.substr(matched_kw.size()));
    const bool bare_kw_typed = rest_raw.empty();
    const std::string typed_inner = extract_flow_parens_inner(word);

    std::vector<std::string> rebuilt;
    rebuilt.reserve(nlines + 4u);
    int target_row = row;
    bool bare_added_parens = false;

    if (edit_pos == EditPos::Head) {
        const bool is_loop_end_on_head = (new_role == SourceRole::End && new_rule->kind == ALGUI_CODE_BLOCK_LOOP);
        const bool is_switch_branch_as_head = (new_role == SourceRole::Branch && new_rule->kind == ALGUI_CODE_BLOCK_SWITCH);
        if (new_role != SourceRole::Start && !is_switch_branch_as_head && !is_loop_end_on_head) {
            return false;
        }
        const auto& b = *owner_blk;
        const FlowKind new_kind = flow_kind_for_block(*new_rule);
        const bool new_paired = is_paired_branch_block(*new_rule);
        const bool new_cond_on_end = (new_rule->start == "循环判断首");
        const bool old_cond_on_end = (b.rule && b.rule->start == "循环判断首");

        std::string eff_inner = typed_inner;
        if (eff_inner.empty() && old_cond_on_end && b.close_idx < lines.size()) {
            eff_inner = extract_flow_parens_inner(lines[b.close_idx]);
        }

        std::string new_open_body;
        std::string new_close_body;
        std::string paired_branch_body;
        if (new_paired) {
            new_open_body = new_rule->start;
            new_close_body = new_rule->end;
            paired_branch_body = default_paired_branch_statement(
                *new_rule, new_role == SourceRole::Branch ? word : std::string_view{});
        } else if (is_loop_end_on_head) {
            new_open_body = new_rule->start + " ()";
            const std::string fargs = bare_kw_typed ? std::string("()") : std::string(rest_raw);
            new_close_body = new_rule->end + " " + fargs;
        } else if (new_cond_on_end) {
            new_open_body = new_rule->start + " ()";
            new_close_body = new_rule->end + " (" + eff_inner + ")";
        } else {
            std::string oargs = bare_kw_typed ? std::string("()") : std::string(rest_raw);
            if (old_cond_on_end && is_empty_parens_only(oargs) && !eff_inner.empty()) {
                oargs = "(" + eff_inner + ")";
            } else if (bare_kw_typed && !old_cond_on_end) {
                bare_added_parens = true;
            }
            new_open_body = new_rule->start + " " + oargs;
            new_close_body = (new_kind == FlowKind::Loop) ? (new_rule->end + " ()") : new_rule->end;
        }

        const std::string new_open_line = b.indent + "." + fmt_directive(new_open_body);
        const std::string new_close_line = b.indent + "." +
            (new_kind == FlowKind::Loop ? fmt_directive(new_close_body) : new_close_body);

        // 判断旧 .否则/.默认 分支体是否为空（空分支整体移除，非空分支保留全部用户语句）
        bool erase_else_arm_blanks = false;
        if (b.else_idx != std::string::npos && new_rule->fallback.empty() && !new_paired) {
            bool else_has_code = false;
            for (size_t k = b.else_idx + 1u; k < b.close_idx; ++k) {
                if (!trim_source(lines[k]).empty()) {
                    else_has_code = true;
                    break;
                }
            }
            erase_else_arm_blanks = !else_has_code;
        }

        // 记录待移除或改写的旧 .判断 分支头（仅在脱离 Switch 或切换不同 Switch 语法时触发）
        std::unordered_set<size_t> branch_set(b.branch_idxs.begin(), b.branch_idxs.end());
        const bool leaving_switch = (b.kind == FlowKind::Switch && (new_kind != FlowKind::Switch || new_rule != b.rule));
        bool emitted_paired_branch = (new_paired && b.rule == new_rule && !b.branch_idxs.empty());

        for (size_t i = 0; i < nlines; ++i) {
            if (i == b.open_idx) {
                rebuilt.push_back(new_open_line);
                continue;
            }
            if (b.else_idx != std::string::npos && i == b.else_idx) {
                if (!new_rule->fallback.empty()) {
                    rebuilt.push_back(b.indent + "." + new_rule->fallback);
                } else if (new_paired && !emitted_paired_branch) {
                    rebuilt.push_back(b.indent + "." + paired_branch_body);
                    emitted_paired_branch = true;
                }
                continue;
            }
            if (erase_else_arm_blanks && b.else_idx != std::string::npos &&
                i > b.else_idx && i < b.close_idx) {
                continue;
            }
            if (leaving_switch && branch_set.count(i)) {
                const std::string_view orig_t = trim_source(lines[i]);
                const std::string_view no_dot = orig_t.starts_with('.') ? orig_t.substr(1) : orig_t;
                const std::string binner = extract_flow_parens_inner(no_dot);
                if (new_paired && !emitted_paired_branch) {
                    rebuilt.push_back(b.indent + "." + paired_branch_body);
                    emitted_paired_branch = true;
                } else if (new_kind == FlowKind::Switch && !new_paired && !new_rule->branch.empty()) {
                    rebuilt.push_back(b.indent + "." + fmt_directive(new_rule->branch + " (" + binner + ")"));
                } else if (!binner.empty()) {
                    // 空条件分支头直接移除，带条件分支头转为注释保留语义并保留分支体语句
                    rebuilt.push_back(b.indent + "    ' " + std::string(no_dot));
                }
                continue;
            }
            if (i == b.close_idx) {
                if (b.else_idx == std::string::npos && !new_rule->fallback.empty()) {
                    rebuilt.push_back(b.indent + "." + new_rule->fallback);
                    rebuilt.push_back(b.indent + "    ");
                } else if (new_paired && !emitted_paired_branch) {
                    rebuilt.push_back(b.indent + "." + paired_branch_body);
                    rebuilt.push_back(b.indent + "    ");
                    emitted_paired_branch = true;
                }
                rebuilt.push_back(new_close_line);
                continue;
            }
            rebuilt.push_back(lines[i]);
        }
    } else if (edit_pos == EditPos::LoopFoot) {
        if (new_rule->kind != ALGUI_CODE_BLOCK_LOOP || new_role != SourceRole::End) return false;
        const auto& b = *owner_blk;
        const bool new_cond_on_end = (new_rule->start == "循环判断首");
        const bool old_cond_on_end = (b.rule && b.rule->start == "循环判断首");

        const std::string old_head_inner = extract_flow_parens_inner(lines[b.open_idx]);
        const std::string old_foot_inner = extract_flow_parens_inner(lines[b.close_idx]);

        std::string new_open_body;
        std::string new_close_body;
        if (new_cond_on_end) {
            new_open_body = new_rule->start + " ()";
            const std::string fargs = bare_kw_typed
                ? ("(" + old_head_inner + ")")
                : (is_empty_parens_only(rest_raw) && !old_head_inner.empty()
                    ? ("(" + old_head_inner + ")") : std::string(rest_raw));
            new_close_body = new_rule->end + " " + fargs;
        } else {
            std::string hinner = old_head_inner;
            if (hinner.empty() && old_cond_on_end) {
                hinner = !typed_inner.empty() ? typed_inner : old_foot_inner;
            }
            new_open_body = new_rule->start + " (" + hinner + ")";
            const std::string fargs = bare_kw_typed ? std::string("()") : std::string(rest_raw);
            new_close_body = new_rule->end + " " + fargs;
        }
        const std::string new_open_line = b.indent + "." + fmt_directive(new_open_body);
        const std::string new_close_line = b.indent + "." + fmt_directive(new_close_body);
        for (size_t i = 0; i < nlines; ++i) {
            if (i == b.open_idx) rebuilt.push_back(new_open_line);
            else if (i == b.close_idx) rebuilt.push_back(new_close_line);
            else rebuilt.push_back(lines[i]);
        }
    } else {
        // SecondaryBranch：将 .判断 (...) 改写为另一流控头，将当前分支语句移入上一分支的新流程块。
        const bool ok_branch_target = (new_role == SourceRole::Start) ||
            (new_role == SourceRole::Branch && new_rule->kind == ALGUI_CODE_BLOCK_SWITCH && new_rule != owner_blk->rule);
        if (!ok_branch_target) return false;
        const auto& b = *owner_blk;
        size_t arm_end = b.close_idx;
        if (b.else_idx != std::string::npos && b.else_idx > idx && b.else_idx < arm_end) arm_end = b.else_idx;
        for (size_t bi : b.branch_idxs) {
            if (bi > idx && bi < arm_end) {
                arm_end = bi;
                break;
            }
        }
        const std::string inner_ind = b.indent + "    ";
        const bool new_is_loop = (new_rule->kind == ALGUI_CODE_BLOCK_LOOP);
        const bool new_paired = is_paired_branch_block(*new_rule);
        const bool new_cond_on_end = (new_rule->start == "循环判断首");
        std::string new_open_body;
        std::string new_close_body;
        std::string paired_branch_body;
        if (new_paired) {
            new_open_body = new_rule->start;
            new_close_body = new_rule->end;
            paired_branch_body = default_paired_branch_statement(
                *new_rule, new_role == SourceRole::Branch ? word : std::string_view{});
        } else if (new_cond_on_end) {
            new_open_body = new_rule->start + " ()";
            new_close_body = new_rule->end + " (" + typed_inner + ")";
        } else {
            const std::string oargs = bare_kw_typed ? std::string("()") : std::string(rest_raw);
            if (bare_kw_typed) bare_added_parens = true;
            new_open_body = new_rule->start + " " + oargs;
            new_close_body = new_is_loop ? (new_rule->end + " ()") : new_rule->end;
        }
        const std::string open_ln = inner_ind + "." + fmt_directive(new_open_body);
        const std::string close_ln = inner_ind + "." +
            (new_is_loop ? fmt_directive(new_close_body) : new_close_body);

        for (size_t i = 0; i < nlines; ++i) {
            if (i == idx) {
                rebuilt.push_back(open_ln);
                bool has_arm_line = false;
                for (size_t k = idx + 1u; k < arm_end; ++k) {
                    if (!trim_source(lines[k]).empty()) {
                        rebuilt.push_back("    " + lines[k]);
                        has_arm_line = true;
                    }
                }
                if (!has_arm_line) rebuilt.push_back(inner_ind + "    ");
                if (!new_rule->fallback.empty()) {
                    rebuilt.push_back(inner_ind + "." + new_rule->fallback);
                    rebuilt.push_back(inner_ind + "    ");
                } else if (new_paired) {
                    rebuilt.push_back(inner_ind + "." + paired_branch_body);
                    rebuilt.push_back(inner_ind + "    ");
                }
                rebuilt.push_back(close_ln);
                i = arm_end - 1u;
                continue;
            }
            rebuilt.push_back(lines[i]);
        }
    }

    const auto repaired = source_delete::repair_source_boundaries(rebuilt, editor.source_blocks);
    const std::string next_src = join_source_lines_with_eol(repaired, editor.source_bom, eol, had_trailing_eol);
    if (next_src == orig_src) {
        if (focus_widget) alg_widget_set_focus(self);
        alg_widget_invalidate(self);
        return true;
    }

    const int line_delta = static_cast<int>(repaired.size()) - static_cast<int>(nlines);
    int32_t target_caret = -1;
    if (enter_after) {
        if (bare_added_parens && edit_pos != EditPos::LoopFoot) {
            target_row = row;
            target_caret = -1;
        } else {
            target_row = row + 1;
            target_caret = 0;
        }
    }
    if (!apply_rebuilt_source(self, editor, next_src, target_row, 0, target_caret,
                              false, start_edit, idx, line_delta, focus_widget)) {
        return false;
    }
    if (enter_after && bare_added_parens && start_edit && editor.row == target_row && editor.input.widget) {
        place_caret_in_empty_parens(editor);
    }
    return true;
}

bool expand_plain_row_to_flow_block(alg_widget self, CodeEditor& editor, int row,
                                    std::string_view raw_text,
                                    bool focus_widget) {
    if (!editor.source_mode || row < 0 || row >= static_cast<int>(editor.rows.size())) return false;
    if (editor.declarations[static_cast<size_t>(row)].kind != Declaration::None) return false;
    const size_t index = source_line_index_of(editor, row);
    if (index == std::string::npos || editor.source_lines[index].prefix.ends_with('.')) return false;

    std::string_view word = trim_source(raw_text);
    if (word.starts_with('.')) word = trim_source(word.substr(1));
    if (word.empty() || word.find_first_of("\r\n") != std::string_view::npos) {
        return false;
    }

    SourceRole typed = SourceRole::Plain;
    const SourceBlock* rule = source_marker(editor.source_blocks, word, typed);
    if (!rule || (typed != SourceRole::Start && typed != SourceRole::Branch)) return false;
    const std::string_view kw = (typed == SourceRole::Branch) ? std::string_view(rule->branch)
                                                              : std::string_view(rule->start);
    if (!condition_matches(word, kw)) return false;

    const Flow* enclosing = nullptr;
    if (typed == SourceRole::Branch) {
        for (const auto& flow : editor.flows) {
            if (flow.first < row && row <= flow.last && (!enclosing || flow.depth > enclosing->depth)) {
                enclosing = &flow;
            }
        }
    }
    const bool paired_rule = is_paired_branch_block(*rule);
    const bool paired_branch_insert = paired_rule && typed == SourceRole::Branch &&
        enclosing && enclosing->kind == FlowKind::Switch && enclosing->branches.empty() &&
        find_source_block_at_row(editor, enclosing->first) == rule;
    const bool switch_case_insert = enclosing && enclosing->kind == FlowKind::Switch &&
        enclosing->otherwise == row &&
        find_source_block_at_row(editor, enclosing->first) == rule;
    const bool next_case = switch_case_insert || paired_branch_insert;
    const bool make_block = (typed == SourceRole::Start) || (typed == SourceRole::Branch && !next_case);

    std::string spelling(word);
    std::string paired_branch_stmt;
    const bool is_do_while = (make_block && rule->start == "循环判断首");
    std::string do_while_cond;
    if (make_block && paired_rule) {
        if (typed == SourceRole::Branch) {
            paired_branch_stmt = default_paired_branch_statement(*rule, word);
        }
        spelling = rule->start;
    } else if (paired_branch_insert) {
        spelling = default_paired_branch_statement(*rule, word);
    } else if (is_do_while) {
        do_while_cond = extract_flow_parens_inner(word);
        spelling = rule->start + " ()";
    } else {
        if (make_block && typed == SourceRole::Branch) {
            spelling.replace(0, rule->branch.size(), rule->start);
        }
        if (spelling.find('(') == std::string::npos && spelling.find("（") == std::string::npos) {
            spelling += " ()";
        }
        const std::string fmt = format_easy_statement(spelling);
        if (!fmt.empty()) spelling = fmt;
    }

    if (switch_case_insert) {
        return insert_switch_case_before_fallback(self, editor, *enclosing, row, index,
                                                  spelling, false, false, focus_widget);
    }

    std::string source = serialize_source(editor, row, 0, spelling);
    size_t offset = editor.source_bom ? 3u : 0u;
    for (size_t i = 0; i < index; ++i) {
        const size_t nl = source.find('\n', offset);
        if (nl == std::string::npos) return false;
        offset = nl + 1u;
    }

    const auto& sl = editor.source_lines[index];
    std::string indent = sl.prefix;
    bool need_try_blank = false;
    if (next_case) {
        const auto opener = std::find_if(editor.source_lines.begin(),
            editor.source_lines.begin() + static_cast<ptrdiff_t>(index),
            [&](const SourceLine& line) { return line.row == enclosing->first; });
        if (opener == editor.source_lines.begin() + static_cast<ptrdiff_t>(index)) return false;
        const size_t opener_idx = static_cast<size_t>(opener - editor.source_lines.begin());
        need_try_blank = paired_branch_insert && (opener_idx + 1u == index);
        source.replace(offset, indent.size(), opener->prefix);
        indent = opener->prefix.substr(0, opener->prefix.size() - 1u);
    } else if (make_block) {
        source.insert(offset + indent.size(), 1u, '.');
    }

    const size_t lf = source.find('\n', offset);
    const size_t prior = offset ? source.rfind('\n', offset - 1u) : std::string::npos;
    const size_t nearby = lf != std::string::npos ? lf : prior;
    const std::string eol = (nearby != std::string::npos && nearby > 0u && source[nearby - 1u] == '\r')
        ? "\r\n" : "\n";
    const size_t line_end = (lf == std::string::npos)
        ? source.size()
        : lf - (lf > 0u && source[lf - 1u] == '\r' ? 1u : 0u);

    std::string body_indent = indent;
    if (next_case && sl.prefix.starts_with(indent) && sl.prefix.size() > indent.size()) {
        body_indent = sl.prefix;
    } else {
        body_indent = child_indent(editor.source_lines, index, indent);
    }
    std::string insertion = make_block
        ? build_flow_block_insertion(*rule, eol, indent, body_indent,
                                     is_do_while, do_while_cond, lf == std::string::npos,
                                     paired_branch_stmt)
        : (eol + body_indent);
    source.insert(line_end, insertion);
    if (need_try_blank) {
        source.insert(offset, body_indent + eol);
    }

    SourceDocument probe;
    int32_t perr = 0;
    if (!parse_code_source(source, probe, perr, editor.source_blocks)) return false;
    const int line_delta = static_cast<int>(probe.source_lines.size()) - static_cast<int>(editor.source_lines.size());
    return apply_rebuilt_source(self, editor, source, row, 0, -1, false, false, index, line_delta, focus_widget);
}

const WrapBlockSpec* wrap_block_spec_for(int32_t kind) noexcept {
    static constexpr WrapBlockSpec kSpecs[] = {
        {".如果",       "()",         ".否则", ".如果结束",   false, false}, // 0
        {".如果真",     "()",         "",      ".如果真结束", false, false}, // 1
        {".判断开始",   "()",         ".默认", ".判断结束",   false, false}, // 2
        {".判断循环首", "()",         "",      ".判断循环尾", true,  false}, // 3
        {".循环判断首", "()",         "",      ".循环判断尾", true,  true }, // 4
        {".计次循环首", "(, )",       "",      ".计次循环尾", true,  false}, // 5
        {".变量循环首", "(, , , )",   "",      ".变量循环尾", true,  false}, // 6
    };
    if (kind < 0 || kind >= static_cast<int32_t>(std::size(kSpecs))) return nullptr;
    return &kSpecs[kind];
}

const Flow* find_innermost_enclosing_flow(const CodeEditor& editor, int row, bool switch_only) noexcept {
    if (row < 0) return nullptr;
    const Flow* best = nullptr;
    for (const auto& f : editor.flows) {
        if (switch_only && f.kind != FlowKind::Switch) continue;
        if (f.first <= row && row <= f.last) {
            if (!best || f.depth > best->depth || (f.depth == best->depth && f.first > best->first)) {
                best = &f;
            }
        }
    }
    return best;
}

bool wrap_lines_in_block(alg_widget self, CodeEditor& editor, int32_t wrap_kind) {
    const auto* spec = wrap_block_spec_for(wrap_kind);
    if (!spec || !editor.source_mode || editor.rows.empty()) return false;
    int lo = -1, hi = -1;
    if (has_row_selection(editor)) {
        lo = editor.selection.ranges.front().first;
        hi = editor.selection.ranges.back().last;
    } else {
        lo = hi = active_or_edit_row(editor);
    }
    if (lo < 0 || hi < lo || hi >= static_cast<int>(editor.declarations.size())) return false;
    for (int r = lo; r <= hi; ++r) {
        if (editor.declarations[static_cast<size_t>(r)].kind != Declaration::None) return false;
    }
    if (editor.row >= 0) finish(self, editor, true, false, false, false);
    int xlo = 0, xhi = 0;
    size_t fidx = 0, lidx = 0;
    if (!expand_row_range_to_source_lines(editor, lo, hi, true, xlo, xhi, fidx, lidx)) return false;

    std::string source = serialize_source(editor);
    const std::string eol = detect_source_eol(source);
    size_t s0 = 0, c0 = 0, e0 = 0;
    size_t s1 = 0, c1 = 0, e1 = 0;
    if (!line_byte_bounds(source, editor.source_bom, fidx, s0, c0, e0)) return false;
    if (!line_byte_bounds(source, editor.source_bom, lidx, s1, c1, e1)) return false;

    std::string indent = editor.source_lines[fidx].prefix;
    if (indent.ends_with('.')) indent.pop_back();

    std::string body_block;
    for (size_t i = fidx; i <= lidx; ++i) {
        size_t ls = 0, lc = 0, le = 0;
        if (!line_byte_bounds(source, editor.source_bom, i, ls, lc, le)) continue;
        const std::string ln = source.substr(ls, lc - ls);
        if (!trim_source(ln).empty()) body_block += "    " + ln;
        body_block += eol;
    }

    std::string wrapped = indent + spec->head_kw + " " + spec->default_args + eol + body_block;
    if (spec->fallback_kw[0]) {
        wrapped += indent + spec->fallback_kw + eol + indent + "    " + eol;
    }
    wrapped += indent + spec->end_kw + (spec->end_has_parens ? " ()" : "");
    const std::string tail_eol = (e1 > c1) ? source.substr(c1, e1 - c1) : eol;
    wrapped += tail_eol;

    source.replace(s0, e1 - s0, wrapped);
    // 将光标落在新块首行的括号内（如 "如果 ()" 的 '(' 之后）
    const std::string display_head = (wrap_kind == ALGUI_CODE_WRAP_SWITCH)
        ? std::string("判断 ") + spec->default_args
        : (std::string(spec->head_kw + 1) + " " + spec->default_args);
    const size_t open_p = display_head.find('(');
    const int32_t caret_b = (open_p != std::string::npos) ? static_cast<int32_t>(open_p + 1) : -1;
    return apply_rebuilt_source(self, editor, source, xlo, 0, caret_b, false, true, fidx, 1);
}

bool convert_enclosing_block(alg_widget self, CodeEditor& editor, int32_t wrap_kind) {
    const auto* spec = wrap_block_spec_for(wrap_kind);
    if (!spec || !editor.source_mode || editor.rows.empty()) return false;
    const int cur = active_or_edit_row(editor);
    const Flow* f = find_innermost_enclosing_flow(editor, cur, false);
    if (!f) return false;
    if (editor.row >= 0) finish(self, editor, true, false, false, false);

    size_t open_idx = 0, fb_idx = 0, close_idx = 0;
    if (!locate_flow_source_span(editor, *f, open_idx, fb_idx, close_idx)) return false;

    std::string source = serialize_source(editor);
    const std::string eol = detect_source_eol(source);

    size_t os = 0, oc = 0, oe = 0;
    size_t cs = 0, cc = 0, ce = 0;
    if (!line_byte_bounds(source, editor.source_bom, open_idx, os, oc, oe)) return false;
    if (!line_byte_bounds(source, editor.source_bom, close_idx, cs, cc, ce)) return false;

    const std::string open_line = source.substr(os, oc - os);
    const std::string close_line = source.substr(cs, cc - cs);
    std::string cond = extract_flow_parens_inner(open_line);
    if (cond.empty()) cond = extract_flow_parens_inner(close_line);

    std::string indent = editor.source_lines[open_idx].prefix;
    if (indent.ends_with('.')) indent.pop_back();

    const std::string new_open_args = spec->cond_on_end
        ? std::string("()")
        : (cond.empty() ? std::string(spec->default_args) : ("(" + cond + ")"));
    const std::string new_close_args = spec->cond_on_end
        ? (cond.empty() ? std::string(" ()") : (" (" + cond + ")"))
        : (spec->end_has_parens ? std::string(" ()") : std::string{});

    const std::string new_open = indent + spec->head_kw + " " + new_open_args;
    const std::string new_close = indent + spec->end_kw + new_close_args;

    // 从后往前替换（close -> fallback -> 顶层 .判断 分支 -> open），保证前序字节偏移不受影响
    source.replace(cs, cc - cs, new_close);
    if (fb_idx != std::string::npos) {
        size_t fs = 0, fc = 0, fe = 0;
        if (line_byte_bounds(source, editor.source_bom, fb_idx, fs, fc, fe)) {
            if (spec->fallback_kw[0]) {
                source.replace(fs, fc - fs, indent + spec->fallback_kw);
            } else {
                // 目标块无否则/默认分支：删除旧的 .否则/.默认 行，保留其分支体语句
                source.erase(fs, fe - fs);
            }
        }
    } else if (spec->fallback_kw[0]) {
        // 原块无否则/默认分支而目标块需要：在 close_idx 前补一行 .否则 / .默认
        size_t ncs = 0, ncc = 0, nce = 0;
        if (line_byte_bounds(source, editor.source_bom, close_idx, ncs, ncc, nce)) {
            source.insert(ncs, indent + spec->fallback_kw + eol + indent + "    " + eol);
        }
    }
    // 当原块是多分支 .判断开始 且目标不是判断块时，将块内顶层 .判断 (...) 分支转为注释行
    if (f->kind == FlowKind::Switch && wrap_kind != ALGUI_CODE_WRAP_SWITCH) {
        std::vector<size_t> branch_indices;
        int depth = 0;
        for (size_t i = open_idx; i < close_idx && i < editor.source_lines.size(); ++i) {
            const auto& sl = editor.source_lines[i];
            std::string_view orig_trim = sl.original;
            while (!orig_trim.empty() && (orig_trim.back() == '\r' || orig_trim.back() == '\n')) orig_trim.remove_suffix(1);
            orig_trim = trim_source(orig_trim);
            if (!orig_trim.starts_with('.')) continue;
            SourceRole role = SourceRole::Plain;
            if (source_marker(editor, orig_trim.substr(1), role)) {
                if (role == SourceRole::Start) ++depth;
                else if (role == SourceRole::End && depth > 0) --depth;
                else if (role == SourceRole::Branch && depth == 1) branch_indices.push_back(i);
            }
        }
        for (size_t k = branch_indices.size(); k > 0; --k) {
            const size_t bi = branch_indices[k - 1];
            size_t bs = 0, bc = 0, be = 0;
            if (line_byte_bounds(source, editor.source_bom, bi, bs, bc, be)) {
                const std::string_view orig_ln = trim_source(std::string_view(source).substr(bs, bc - bs));
                const std::string_view no_dot = orig_ln.starts_with('.') ? orig_ln.substr(1) : orig_ln;
                source.replace(bs, bc - bs, indent + "    ' " + std::string(no_dot));
            }
        }
    }
    source.replace(os, oc - os, new_open);
    return apply_rebuilt_source(self, editor, source, f->first, 0, -1, false, false, open_idx, 0);
}

bool insert_switch_branch_at_cur(alg_widget self, CodeEditor& editor) {
    if (!editor.source_mode || editor.rows.empty()) return false;
    const int cur = active_or_edit_row(editor);
    const Flow* f = find_innermost_enclosing_flow(editor, cur, true);
    if (!f) return false;
    if (editor.row >= 0) finish(self, editor, true, false, false, false);

    size_t open_idx = 0, fb_idx = 0, close_idx = 0;
    if (!locate_flow_source_span(editor, *f, open_idx, fb_idx, close_idx)) return false;

    const size_t insert_before_idx = (fb_idx != std::string::npos) ? fb_idx : close_idx;
    std::string source = serialize_source(editor);
    const std::string eol = detect_source_eol(source);
    size_t is = 0, ic = 0, ie = 0;
    if (!line_byte_bounds(source, editor.source_bom, insert_before_idx, is, ic, ie)) return false;

    const SourceBlock* blk = find_source_block_at_row(editor, f->first);
    const std::string branch_kw = (blk && !blk->branch.empty()) ? blk->branch : std::string("判断");
    std::string indent = editor.source_lines[open_idx].prefix;
    if (indent.ends_with('.')) indent.pop_back();
    const std::string branch_txt = indent + "." + branch_kw + " ()" + eol + indent + "    " + eol;
    source.insert(is, branch_txt);

    // 预解析查出新插入 .判断 () / .条件判断 () 对应的显示行号，并将光标落入括号内
    SourceDocument probe;
    int32_t perr = 0;
    if (!parse_code_source(source, probe, perr, editor.source_blocks)) return false;
    int target_row = f->first;
    if (insert_before_idx < probe.source_lines.size() && probe.source_lines[insert_before_idx].row >= 0) {
        target_row = probe.source_lines[insert_before_idx].row;
    }
    const int32_t caret_b = static_cast<int32_t>((branch_kw + " (").size());
    return apply_rebuilt_source(self, editor, source, target_row, 0, caret_b, false, true, insert_before_idx, 2);
}

} // namespace algui::code_editor
