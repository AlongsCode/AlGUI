#include "code_editor_flow_internal.h"

#include <iterator>

namespace algui::code_editor {

namespace source_delete {

namespace {

std::string leading_ws_of(std::string_view s) {
    const size_t nb = s.find_first_not_of(" \t");
    return (nb == std::string_view::npos) ? std::string(s) : std::string(s.substr(0, nb));
}

void dedent_line_levels(std::string& ln, int levels) {
    for (int k = 0; k < levels; ++k) {
        if (ln.empty()) break;
        if (ln.front() == '\t') {
            ln.erase(0, 1);
        } else {
            size_t sp = 0;
            while (sp < 4 && sp < ln.size() && ln[sp] == ' ') ++sp;
            if (sp > 0) ln.erase(0, sp);
            else break;
        }
    }
}

std::string promote_switch_branch_to_start(const std::string& ln, const SourceBlock& rule) {
    const size_t nb = ln.find_first_not_of(" \t");
    if (nb == std::string::npos || ln[nb] != '.') return ln;
    const std::string_view after_dot = std::string_view(ln).substr(nb + 1);
    if (!rule.branch.empty() && starts_with_directive(after_dot, rule.branch)) {
        std::string out = ln.substr(0, nb + 1);
        out += rule.start;
        out.append(after_dot.substr(rule.branch.size()));
        return out;
    }
    return ln;
}

bool is_sub_header_or_local_trimmed(std::string_view body) {
    return starts_with_decl_kw(body, ".子程序") ||
           starts_with_decl_kw(body, ".参数") ||
           starts_with_decl_kw(body, ".局部变量");
}

} // namespace

std::vector<SourceFlowBlock> collect_source_flow_blocks(const std::vector<std::string>& lines,
                                                        const std::vector<SourceBlock>& grammar) {
    std::vector<SourceFlowBlock> blocks;
    std::vector<SourceFlowBlock> stack;
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string_view body = trim_source(lines[i]);
        if (!body.starts_with('.')) continue;
        SourceRole role = SourceRole::Plain;
        const SourceBlock* rule = source_marker(grammar, body.substr(1), role);
        if (!rule) continue;
        if (role == SourceRole::Start) {
            SourceFlowBlock blk;
            blk.rule = rule;
            blk.open_idx = i;
            blk.indent = leading_ws_of(lines[i]);
            blk.kind = flow_kind_for_block(*rule);
            stack.push_back(std::move(blk));
        } else if (role == SourceRole::Branch) {
            if (!stack.empty() && stack.back().rule == rule && stack.back().else_idx == std::string::npos) {
                stack.back().branch_idxs.push_back(i);
            }
        } else if (role == SourceRole::Fallback) {
            if (!stack.empty() && stack.back().rule == rule && stack.back().else_idx == std::string::npos) {
                stack.back().else_idx = i;
            }
        } else if (role == SourceRole::End) {
            if (!stack.empty() && stack.back().rule == rule) {
                stack.back().close_idx = i;
                blocks.push_back(std::move(stack.back()));
                stack.pop_back();
            }
        }
    }
    std::sort(blocks.begin(), blocks.end(),
              [](const SourceFlowBlock& a, const SourceFlowBlock& b) { return a.open_idx < b.open_idx; });
    return blocks;
}

// 非循环分支和块尾后需要真实的可编辑空行，占位行不能接收输入。
std::vector<std::string> repair_source_boundaries(const std::vector<std::string>& input,
                                                  const std::vector<SourceBlock>& grammar) {
    struct OpenFrame {
        const SourceBlock* rule = nullptr;
        FlowKind           kind = FlowKind::Path;
        std::string        indent;
        bool               arm_has_stmt = false;
    };
    std::vector<OpenFrame> stack;
    std::vector<std::string> out;
    out.reserve(input.size() + 8);
    bool in_subprogram = false;
    bool in_body = false;
    bool after_non_loop_end = false;
    std::string pending_indent;

    auto emit_arm_blank = [&](const std::string& blk_indent) {
        out.push_back(blk_indent + "    ");
    };

    for (const auto& ln : input) {
        const std::string_view body = trim_source(ln);
        if (starts_with_directive(body, ".版本") || starts_with_directive(body, ".支持库")) {
            out.push_back(ln);
            continue;
        }
        if (is_single_decl_directive(body)) {
            if (after_non_loop_end) {
                out.push_back(pending_indent);
                after_non_loop_end = false;
            }
            out.push_back(ln);
            in_subprogram = is_sub_header_or_local_trimmed(body);
            in_body = false;
            continue;
        }
        SourceRole role = SourceRole::Plain;
        const SourceBlock* rule = body.starts_with('.') ? source_marker(grammar, body.substr(1), role) : nullptr;
        if (rule && (role == SourceRole::Branch || role == SourceRole::Fallback)) {
            if (!stack.empty() && stack.back().rule == rule) {
                if (after_non_loop_end || !stack.back().arm_has_stmt) {
                    emit_arm_blank(stack.back().indent);
                    after_non_loop_end = false;
                }
                stack.back().arm_has_stmt = false;
            }
            out.push_back(ln);
            continue;
        }
        if (rule && role == SourceRole::End) {
            if (!stack.empty() && stack.back().rule == rule) {
                const OpenFrame blk = stack.back();
                if (blk.kind != FlowKind::Loop) {
                    if (after_non_loop_end || !blk.arm_has_stmt) {
                        emit_arm_blank(blk.indent);
                        after_non_loop_end = false;
                    }
                }
                out.push_back(ln);
                stack.pop_back();
                if (blk.kind != FlowKind::Loop) {
                    after_non_loop_end = true;
                    pending_indent = blk.indent;
                    if (!stack.empty()) stack.back().arm_has_stmt = true;
                } else {
                    after_non_loop_end = false;
                    if (!stack.empty()) stack.back().arm_has_stmt = true;
                }
                continue;
            }
            out.push_back(ln);
            continue;
        }
        if (rule && role == SourceRole::Start) {
            after_non_loop_end = false;
            in_body = true;
            if (!stack.empty()) stack.back().arm_has_stmt = true;
            OpenFrame fr;
            fr.rule = rule;
            fr.indent = leading_ws_of(ln);
            fr.kind = flow_kind_for_block(*rule);
            stack.push_back(std::move(fr));
            out.push_back(ln);
            continue;
        }
        if (body.empty() && !in_body) {
            out.push_back(ln);
            in_body = in_subprogram;
            continue;
        }
        after_non_loop_end = false;
        in_body = true;
        if (!stack.empty()) stack.back().arm_has_stmt = true;
        out.push_back(ln);
    }
    if (after_non_loop_end) {
        out.push_back(pending_indent);
    }
    return out;
}

bool erase_range(const SourceDocument& doc, const std::vector<SourceBlock>& grammar,
                 const std::string& source, int lo, int hi,
                 std::string& out_source, int& out_target_row,
                 size_t& out_anchor_idx, int& out_line_delta,
                 bool& out_noop,
                 std::string_view replacement_line = {},
                 bool preserve_empty_sub_body = false) {
    out_noop = false;
    const int nrows = static_cast<int>(doc.rows.size());
    if (lo < 0 || hi < lo || hi >= nrows) return false;

    // 保护顶层程序集和类模块的声明行。
    while (lo <= hi && static_cast<size_t>(lo) < doc.declarations.size() &&
           assembly_row(doc.declarations[static_cast<size_t>(lo)].kind)) {
        ++lo;
    }
    while (hi >= lo && static_cast<size_t>(hi) < doc.declarations.size() &&
           assembly_row(doc.declarations[static_cast<size_t>(hi)].kind)) {
        --hi;
    }
    if (lo > hi) return false;

    // 仅对已折叠块和 .子程序 表头扩展删除范围。
    bool expanded = true;
    while (expanded) {
        expanded = false;
        for (const auto& f : doc.flows) {
            if (f.folded && f.first >= lo && f.first <= hi && f.last > hi) {
                hi = f.last;
                expanded = true;
            }
        }
        for (int r = lo; r <= hi && r < static_cast<int>(doc.declarations.size()); ++r) {
            if (doc.declarations[static_cast<size_t>(r)].kind == Declaration::Sub) {
                const int end = sub_body_end(doc, r);
                if (end > hi) {
                    hi = end;
                    expanded = true;
                }
            }
        }
    }

    // 只选中占位行时没有可删除的源文本，保持焦点。
    size_t begin_idx = std::string::npos;
    size_t end_idx = std::string::npos;
    for (size_t i = 0; i < doc.source_lines.size(); ++i) {
        const int r = doc.source_lines[i].row;
        if (r >= lo && r <= hi) {
            if (begin_idx == std::string::npos) begin_idx = i;
            end_idx = i;
        }
    }
    if (begin_idx == std::string::npos) {
        out_source = source;
        out_target_row = lo;
        out_anchor_idx = std::string::npos;
        out_line_delta = 0;
        out_noop = true;
        return true;
    }

    const size_t nlines = doc.source_lines.size();
    const std::string eol = detect_source_eol(source);
    const bool had_trailing_eol = !source.empty() && source.back() == '\n';
    std::vector<std::string> lines = split_source_lines_indexed(source, doc.source_bom);
    if (lines.size() != nlines) return false;

    // 按起始行逆序处理结构块，先内层后外层。
    const auto blocks = collect_source_flow_blocks(lines, grammar);
    std::vector<bool> erase_line(nlines, false);
    for (size_t i = begin_idx; i <= end_idx; ++i) erase_line[i] = true;
    std::vector<bool> has_replace(nlines, false);
    std::vector<std::string> replace_line(nlines);
    std::vector<int> dedent_delta(nlines, 0);
    // carry_items: {owner_open_idx, "." + keyword}，最终缩进取 owner_open_idx 经过外层 dedent 后的缩进
    std::vector<std::pair<size_t, std::string>> carry_items;

    for (size_t rev = blocks.size(); rev > 0; --rev) {
        const auto& b = blocks[rev - 1];
        if (b.close_idx == std::string::npos) continue;
        if (b.open_idx > end_idx || b.close_idx < begin_idx) continue;

        if (b.kind == FlowKind::IfElse || b.kind == FlowKind::Path) {
            if (b.open_idx < begin_idx) {
                if (b.close_idx > end_idx) {
                    if (b.kind == FlowKind::IfElse && b.else_idx != std::string::npos &&
                        b.else_idx >= begin_idx && b.else_idx <= end_idx) {
                        carry_items.push_back({b.open_idx, "." + b.rule->fallback});
                    }
                } else {
                    if (b.kind == FlowKind::IfElse && b.else_idx != std::string::npos &&
                        b.else_idx >= begin_idx) {
                        carry_items.push_back({b.open_idx, "." + b.rule->fallback});
                    }
                    carry_items.push_back({b.open_idx, "." + b.rule->end});
                }
            } else {
                if (b.close_idx > end_idx) {
                    erase_line[b.close_idx] = true;
                    if (b.kind == FlowKind::IfElse && b.else_idx != std::string::npos &&
                        b.else_idx > end_idx) {
                        erase_line[b.else_idx] = true;
                    }
                    for (size_t i = end_idx + 1; i < b.close_idx; ++i) dedent_delta[i] += 1;
                }
            }
        } else if (b.kind == FlowKind::Loop) {
            if (b.open_idx < begin_idx && b.close_idx > end_idx) {
                continue;
            } else if (b.open_idx >= begin_idx && b.close_idx <= end_idx) {
                continue;
            } else if (b.open_idx < begin_idx && b.close_idx <= end_idx) {
                // 删除循环尾时，循环首保留为空行。
                has_replace[b.open_idx] = true;
                replace_line[b.open_idx] = b.indent;
                for (size_t i = b.open_idx + 1; i < begin_idx; ++i) dedent_delta[i] += 1;
            } else {
                // 删除循环首时，循环尾保留为空行。
                has_replace[b.close_idx] = true;
                replace_line[b.close_idx] = b.indent;
                for (size_t i = end_idx + 1; i < b.close_idx; ++i) dedent_delta[i] += 1;
            }
        } else if (b.kind == FlowKind::Switch) {
            if (b.open_idx < begin_idx) {
                // .判断开始 存活：区间内被删的 .判断 (...) 自动并入前分支；
                // 跨越 .默认 或 .判断结束 时移动结构分隔符。
                if (b.else_idx != std::string::npos &&
                    b.else_idx >= begin_idx && b.else_idx <= end_idx) {
                    carry_items.push_back({b.open_idx, "." + b.rule->fallback});
                }
                if (b.close_idx >= begin_idx && b.close_idx <= end_idx) {
                    carry_items.push_back({b.open_idx, "." + b.rule->end});
                }
            } else {
                // .判断开始 在删除区间内
                if (b.close_idx > end_idx) {
                    size_t next_head = std::string::npos;
                    if (!is_paired_branch_block(*b.rule)) {
                        for (size_t br : b.branch_idxs) {
                            if (br > end_idx) {
                                next_head = br;
                                break;
                            }
                        }
                    }
                    if (next_head != std::string::npos) {
                        // 把下一个 .判断 (...) 提升为 .判断开始 (...)，保留两者之间的语句并减少一级缩进。
                        has_replace[next_head] = true;
                        replace_line[next_head] = promote_switch_branch_to_start(lines[next_head], *b.rule);
                        for (size_t i = end_idx + 1; i < next_head; ++i) dedent_delta[i] += 1;
                    } else {
                        // 若已无其他判断分支（或如 .尝试/.出错 属于成对双段块），移除分支/默认与结束行，保留语句体。
                        if (is_paired_branch_block(*b.rule)) {
                            for (size_t br : b.branch_idxs) {
                                if (br > end_idx) erase_line[br] = true;
                            }
                        }
                        if (b.else_idx != std::string::npos && b.else_idx > end_idx) {
                            erase_line[b.else_idx] = true;
                        }
                        erase_line[b.close_idx] = true;
                        for (size_t i = end_idx + 1; i < b.close_idx; ++i) dedent_delta[i] += 1;
                    }
                }
            }
        }
    }

    std::vector<std::string> rebuilt;
    rebuilt.reserve(nlines + carry_items.size());
    for (size_t i = 0; i < nlines; ++i) {
        if (i == begin_idx) {
            for (const auto& [owner_open, kw] : carry_items) {
                std::string ind = leading_ws_of(lines[owner_open]);
                if (dedent_delta[owner_open] > 0) dedent_line_levels(ind, dedent_delta[owner_open]);
                rebuilt.push_back(ind + kw);
            }
            if (!replacement_line.empty()) {
                size_t p = 0;
                while (p <= replacement_line.size()) {
                    const size_t nl = replacement_line.find('\n', p);
                    std::string seg = (nl == std::string_view::npos)
                        ? std::string(replacement_line.substr(p))
                        : std::string(replacement_line.substr(p, nl - p));
                    if (!seg.empty() && seg.back() == '\r') seg.pop_back();
                    rebuilt.push_back(std::move(seg));
                    if (nl == std::string_view::npos) break;
                    p = nl + 1;
                }
            }
        }
        if (erase_line[i]) continue;
        std::string ln = has_replace[i] ? replace_line[i] : lines[i];
        if (dedent_delta[i] > 0) dedent_line_levels(ln, dedent_delta[i]);
        rebuilt.push_back(std::move(ln));
    }

    // 修复结构边界。
    std::vector<std::string> repaired = repair_source_boundaries(rebuilt, grammar);

    // 删除唯一的流控块后保留可编辑行。解析时首个空行会作为声明分隔符隐藏。
    if (preserve_empty_sub_body && replacement_line.empty() && !repaired.empty()) {
        size_t scan = std::min(begin_idx, repaired.size());
        size_t decl_end = std::string::npos;
        while (scan > 0) {
            --scan;
            const std::string_view bt = trim_source(repaired[scan]);
            if (bt.empty()) continue;
            if (is_sub_header_or_local_trimmed(bt) || starts_with_decl_kw(bt, ".属性")) {
                // 确认该声明簇属于某个 .子程序
                size_t probe = scan;
                bool in_sub = is_sub_header_or_local_trimmed(bt);
                while (!in_sub && probe > 0) {
                    --probe;
                    const std::string_view pt = trim_source(repaired[probe]);
                    if (pt.empty()) continue;
                    if (is_sub_header_or_local_trimmed(pt)) { in_sub = true; break; }
                    if (is_single_decl_directive(pt) && !starts_with_decl_kw(pt, ".属性")) break;
                }
                if (in_sub) decl_end = scan;
            }
            break;
        }
        if (decl_end != std::string::npos) {
            size_t sub_end = decl_end + 1;
            size_t non_blank = 0;
            size_t blank_cnt = 0;
            while (sub_end < repaired.size()) {
                const std::string_view bt = trim_source(repaired[sub_end]);
                if (is_single_decl_directive(bt)) break;
                if (bt.empty()) ++blank_cnt;
                else ++non_blank;
                ++sub_end;
            }
            if (non_blank == 0 && blank_cnt <= 1) {
                const size_t need = 2u - blank_cnt;
                repaired.insert(repaired.begin() + static_cast<ptrdiff_t>(sub_end), need, std::string{});
            }
        }
    }

    out_source = join_source_lines_with_eol(repaired, doc.source_bom, eol, had_trailing_eol);
    out_target_row = std::max(0, lo);
    out_anchor_idx = begin_idx;
    out_line_delta = static_cast<int>(repaired.size()) - static_cast<int>(nlines);
    return true;
}

} // namespace source_delete

bool delete_selected_ranges(alg_widget self, CodeEditor& editor, const std::vector<RowRange>& ranges) {
    if (!editor.source_mode || ranges.empty()) return false;

    std::vector<RowRange> sorted_ranges = ranges;
    std::sort(sorted_ranges.begin(), sorted_ranges.end(),
              [](const RowRange& a, const RowRange& b) { return a.first < b.first; });
    std::vector<RowRange> merged_ranges;
    for (const auto& r : sorted_ranges) {
        if (!merged_ranges.empty() && r.first <= merged_ranges.back().last + 1) {
            merged_ranges.back().last = std::max(merged_ranges.back().last, r.last);
        } else {
            merged_ranges.push_back(r);
        }
    }

    std::string cur_src = serialize_source(editor);
    const std::string orig_src = cur_src;
    SourceDocument cur_doc;
    const SourceDocument* active_doc = &editor;
    bool applied_any = false;
    bool all_noop = true;
    int final_target_row = merged_ranges.front().first;
    size_t final_anchor = std::string::npos;
    int final_delta = 0;

    // 逆序删除各选区，防止靠前的区间偏移。
    for (size_t k = merged_ranges.size(); k > 0; --k) {
        const RowRange rr = merged_ranges[k - 1];
        std::string next_src;
        int trow = 0;
        size_t anchor = std::string::npos;
        int delta = 0;
        bool noop = false;
        if (!source_delete::erase_range(
                *active_doc, editor.source_blocks, cur_src, rr.first, rr.last,
                next_src, trow, anchor, delta, noop)) {
            continue;
        }
        applied_any = true;
        final_target_row = trow;
        if (!noop) {
            all_noop = false;
            cur_src = std::move(next_src);
            if (merged_ranges.size() == 1) {
                final_anchor = anchor;
                final_delta = delta;
            }
            if (k > 1) {
                SourceDocument reparsed;
                int32_t err_ln = 0;
                if (!parse_code_source(cur_src, reparsed, err_ln, editor.source_blocks)) {
                    return false;
                }
                cur_doc = std::move(reparsed);
                active_doc = &cur_doc;
            }
        }
    }

    if (!applied_any) return false;
    if (all_noop || cur_src == orig_src) {
        clear_row_selection(editor);
        const int clamped = editor.rows.empty()
            ? 0 : std::clamp(final_target_row, 0, static_cast<int>(editor.rows.size()) - 1);
        focus_cell(self, editor, clamped, 0, false);
        return true;
    }

    return apply_rebuilt_source(self, editor, cur_src, final_target_row, 0, -1,
                                false, false, final_anchor, final_delta);
}

bool delete_selected_rows(alg_widget self, CodeEditor& editor, int lo, int hi) {
    if (!editor.source_mode || lo < 0 || hi < lo || hi >= static_cast<int>(editor.rows.size())) return false;
    return delete_selected_ranges(self, editor, {{lo, hi}});
}

bool delete_or_replace_flow_directive_row(alg_widget self, CodeEditor& editor, int row,
                                          std::string_view plain_replacement,
                                          bool focus_widget, bool start_edit,
                                          int target_row_offset) {
    if (!editor.source_mode || row < 0 || row >= static_cast<int>(editor.rows.size())) return false;
    const size_t idx = source_line_index_of(editor, row);
    if (idx == std::string::npos || !editor.source_lines[idx].prefix.ends_with('.')) return false;

    int del_lo = row;
    int del_hi = row;
    if (const Flow* fl = flow_at_head(editor, row)) {
        auto is_empty_switch_branch_row = [&](int r) -> bool {
            if (fl->kind != FlowKind::Switch) return false;
            for (int br : fl->branches) {
                if (br != r || (fl->otherwise >= 0 && br == fl->otherwise)) continue;
                const std::string_view t = trim_source(editor.rows[static_cast<size_t>(r)][0].text);
                const size_t op = t.find('(');
                const size_t cp = t.rfind(')');
                if (op != std::string_view::npos && cp != std::string_view::npos && cp > op) {
                    return trim_source(t.substr(op + 1, cp - op - 1)).empty();
                }
                return t == "判断" || t == "条件判断";
            }
            return false;
        };
        bool body_empty = true;
        for (int r = fl->first + 1; r <= fl->last; ++r) {
            if (r < static_cast<int>(editor.rows.size()) && !editor.rows[static_cast<size_t>(r)].empty()) {
                const size_t ridx = source_line_index_of(editor, r);
                const bool is_loop_end = (fl->kind == FlowKind::Loop && r == fl->last);
                if (is_loop_end || is_empty_switch_branch_row(r)) continue;
                if (!trim_source(editor.rows[static_cast<size_t>(r)][0].text).empty()) {
                    body_empty = false;
                    break;
                }
                if (ridx != std::string::npos && editor.source_lines[ridx].prefix.ends_with('.')) {
                    body_empty = false;
                    break;
                }
            }
        }
        del_lo = fl->first;
        del_hi = body_empty ? fl->last : row;
    }

    std::string repl_line;
    if (!plain_replacement.empty()) {
        std::string ind = editor.source_lines[idx].prefix;
        if (ind.ends_with('.')) ind.pop_back();
        size_t p = 0;
        while (p <= plain_replacement.size()) {
            const size_t nl = plain_replacement.find('\n', p);
            const std::string_view seg = (nl == std::string_view::npos)
                ? plain_replacement.substr(p)
                : plain_replacement.substr(p, nl - p);
            if (!repl_line.empty()) repl_line.push_back('\n');
            repl_line += ind;
            repl_line.append(seg.data(), seg.size());
            if (nl == std::string_view::npos) break;
            p = nl + 1;
        }
    }

    const std::string orig_src = serialize_source(editor);
    std::string next_src;
    int target_row = del_lo;
    size_t anchor_idx = std::string::npos;
    int delta = 0;
    bool noop = false;
    if (!source_delete::erase_range(
            editor, editor.source_blocks, orig_src, del_lo, del_hi,
            next_src, target_row, anchor_idx, delta, noop, repl_line,
            plain_replacement.empty())) {
        return false;
    }
    if (noop || next_src == orig_src) {
        clear_row_selection(editor);
        const int clamped = editor.rows.empty()
            ? 0 : std::clamp(target_row, 0, static_cast<int>(editor.rows.size()) - 1);
        focus_cell(self, editor, clamped, 0, start_edit, 0.0f, false, focus_widget);
        return true;
    }
    return apply_rebuilt_source(self, editor, next_src, target_row + target_row_offset, 0,
                                start_edit ? 0 : -1, false, start_edit,
                                anchor_idx, delta, focus_widget);
}

} // namespace algui::code_editor
