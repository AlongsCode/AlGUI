#include "code_editor_internal.h"

#include <iterator>

namespace algui::code_editor {

namespace {

inline bool style_flag(alg_widget widget, const char* name, bool fallback) {
    return alg_widget_style_number(widget, name, fallback ? 1.0f : 0.0f, ALG_STYLE_ANY_STATE) != 0.0f;
}

bool condition_matches(std::string_view text, std::string_view word) {
    if (word.empty()) return false;
    const auto start = text.find_first_not_of(" \t");
    if (start == std::string_view::npos || text.substr(start, word.size()) != word) return false;
    text.remove_prefix(start + word.size());
    const auto argument = text.find_first_not_of(" \t");
    return argument == std::string_view::npos || text[argument] == '(' ||
           text.substr(argument, std::string_view("（").size()) == "（";
}

// 在普通语句行回车快速路径下，原地插入一条新行并同步更新所有行索引与结构偏移。
void shift_editor_rows_for_splice(CodeEditor& editor, int anchor_row,
                                  int ins_row, size_t ins_sline_idx,
                                  const std::string& indent, const std::string& new_text,
                                  const std::string& eol, bool extend_enclosing_after) {
    const size_t old_row_count = editor.rows.size();
    const int cur_indent = static_cast<size_t>(anchor_row) < editor.indents.size()
        ? editor.indents[static_cast<size_t>(anchor_row)] : 0;

    for (auto& sl : editor.source_lines) {
        if (sl.row >= ins_row) ++sl.row;
        if (sl.inline_attr_source_line >= static_cast<int>(ins_sline_idx)) ++sl.inline_attr_source_line;
    }
    SourceLine new_sl{};
    new_sl.prefix = indent;
    new_sl.fields.push_back(new_text);
    new_sl.original = indent + new_text + eol;
    new_sl.row = ins_row;
    editor.source_lines.insert(editor.source_lines.begin() + static_cast<ptrdiff_t>(ins_sline_idx),
                               std::move(new_sl));

    for (auto& d : editor.declarations) {
        if (d.synthetic_insert_line != std::string::npos && d.synthetic_insert_line >= ins_sline_idx) {
            ++d.synthetic_insert_line;
        }
    }
    editor.declarations.insert(editor.declarations.begin() + ins_row, DeclarationRow{});

    std::vector<Cell> new_cells;
    new_cells.push_back(Cell{new_text, 1.0f, {}, true, {}});
    editor.rows.insert(editor.rows.begin() + ins_row, std::move(new_cells));
    editor.indents.insert(editor.indents.begin() + ins_row, cur_indent);

    if (editor.row_flags.size() < old_row_count) editor.row_flags.resize(old_row_count, 0u);
    editor.row_flags.insert(editor.row_flags.begin() + ins_row, 0u);

    for (auto& flow : editor.flows) {
        if (flow.first >= ins_row) ++flow.first;
        if (flow.last >= ins_row ||
            (extend_enclosing_after && flow.last == anchor_row && flow.kind != FlowKind::Loop)) {
            ++flow.last;
        }
        if (flow.true_last >= ins_row || (extend_enclosing_after && flow.true_last == anchor_row)) {
            ++flow.true_last;
        }
        if (flow.otherwise >= ins_row) ++flow.otherwise;
        if (flow.continuation >= ins_row) ++flow.continuation;
        for (int& b : flow.branches) {
            if (b >= ins_row) ++b;
        }
    }

    if (!editor.expanded_param_paths.empty()) {
        std::unordered_map<int, std::set<ParamPath>> next_ep;
        next_ep.reserve(editor.expanded_param_paths.size());
        for (auto& kv : editor.expanded_param_paths) {
            const int nr = kv.first >= ins_row ? (kv.first + 1) : kv.first;
            next_ep.emplace(nr, std::move(kv.second));
        }
        editor.expanded_param_paths = std::move(next_ep);
    }

    if (editor.row_scopes.size() == old_row_count) {
        const int cur_scope = editor.row_scopes[static_cast<size_t>(anchor_row)];
        editor.row_scopes.insert(editor.row_scopes.begin() + ins_row, cur_scope);
        editor.decl_scope_dirty = false;
    } else {
        editor.decl_scope_dirty = true;
    }

    editor.row = editor.column = -1;
    alg_widget_set_visible(editor.input.widget, 0);
    clear_row_selection(editor);
    invalidate_source_cache(editor);
    editor.layout_dirty = true;
}

// 构造新建流程块时追加在首行之后的块体、可选回退分支与闭合指令文本。
std::string build_flow_block_insertion(const SourceBlock& rule, std::string_view eol,
                                       std::string_view indent, std::string_view body_indent,
                                       bool is_do_while, std::string_view do_while_cond,
                                       bool add_trailing_eof_indent) {
    std::string insertion;
    insertion.append(eol);
    insertion.append(body_indent);
    if (!rule.fallback.empty()) {
        insertion.append(eol);
        insertion.append(indent);
        insertion.push_back('.');
        insertion += rule.fallback;
        insertion.append(eol);
        insertion.append(body_indent);
    }
    if (is_do_while) {
        const std::string end_raw = rule.end + " (" + std::string(do_while_cond) + ")";
        const std::string end_body = format_easy_statement(end_raw);
        insertion.append(eol);
        insertion.append(indent);
        insertion.push_back('.');
        insertion += end_body.empty() ? end_raw : end_body;
    } else {
        insertion.append(eol);
        insertion.append(indent);
        insertion.push_back('.');
        insertion += rule.end;
        if (rule.kind == ALGUI_CODE_BLOCK_LOOP) insertion += " ()";
    }
    if (add_trailing_eof_indent && rule.kind != ALGUI_CODE_BLOCK_LOOP) {
        insertion.append(eol);
        insertion.append(indent);
    }
    return insertion;
}

namespace source_delete {

struct SourceFlowBlock {
    FlowKind            kind = FlowKind::Path;
    const SourceBlock*  rule = nullptr;
    size_t              open_idx = std::string::npos;
    std::vector<size_t> branch_idxs;
    size_t              else_idx = std::string::npos;
    size_t              close_idx = std::string::npos;
    std::string         indent;
};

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
                    for (size_t br : b.branch_idxs) {
                        if (br > end_idx) {
                            next_head = br;
                            break;
                        }
                    }
                    if (next_head != std::string::npos) {
                        // 把下一个 .判断 (...) 提升为 .判断开始 (...)，保留两者之间的语句并减少一级缩进。
                        has_replace[next_head] = true;
                        replace_line[next_head] = promote_switch_branch_to_start(lines[next_head], *b.rule);
                        for (size_t i = end_idx + 1; i < next_head; ++i) dedent_delta[i] += 1;
                    } else {
                        // 若已无其他判断分支，移除 .默认 和 .判断结束，保留语句体。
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

} // namespace

bool insert_condition(alg_widget self, CodeEditor& editor, int row, std::string_view text) {
    const bool if_else = condition_matches(text, editor.if_else_word);
    if (!if_else && !condition_matches(text, editor.if_true_word)) return false;
    auto existing = std::find_if(editor.flows.begin(), editor.flows.end(),
                                 [row](const Flow& flow) { return flow.first == row; });
    const bool new_condition = existing == editor.flows.end();
    if (!new_condition) existing->folded = false;

    const int body_count = if_else ? 2 : 1;
    const bool at_end = row + 1 == static_cast<int>(editor.rows.size());
    const int inserted = new_condition ? body_count + (at_end ? 1 : 0) : 1;
    const int depth = editor.indents[static_cast<size_t>(row)];
    const int inner_depth = !new_condition && !at_end ? editor.indents[row + 1] : std::min(1000000, depth + 1);
    const std::vector<Cell> blank{{"", 1.0f, {}, true, {}}};
    editor.rows.insert(editor.rows.begin() + row + 1, static_cast<size_t>(inserted), blank);
    editor.indents.insert(editor.indents.begin() + row + 1, static_cast<size_t>(inserted), inner_depth);
    if (editor.row_flags.size() < editor.rows.size() - static_cast<size_t>(inserted))
        editor.row_flags.resize(editor.rows.size() - static_cast<size_t>(inserted), 0);
    editor.row_flags.insert(editor.row_flags.begin() + row + 1, static_cast<size_t>(inserted), 0);
    if (at_end && new_condition) editor.indents.back() = depth;
    for (auto& flow : editor.flows) {
        const bool extend_true = flow.kind == FlowKind::IfElse && flow.true_last == row;
        const bool extend_false = flow.kind == FlowKind::IfElse && flow.last == row;
        const auto shift = [row, inserted](int& index) { if (index > row) index += inserted; };
        shift(flow.first);
        shift(flow.last);
        shift(flow.true_last);
        shift(flow.otherwise);
        shift(flow.continuation);
        for (int& br : flow.branches) shift(br);
        if (extend_true) flow.true_last += inserted;
        if (extend_false) flow.last += inserted;
    }

    editor.layout_dirty = true;
    if (!new_condition) return true;
    const int continuation = row + body_count + 1;
    if (if_else) {
        algui_code_editor_add_if_else(self, row, row + 1, row + 2, row + 2, continuation, depth);
    } else {
        algui_code_editor_add_flow(self, row, continuation, depth, 1);
    }
    return true;
}

const SourceBlock* source_marker(const CodeEditor& editor, std::string_view text, SourceRole& role) {
    return source_marker(editor.source_blocks, text, role);
}

const SourceBlock* find_source_block(const CodeEditor& editor, std::string_view text) {
    SourceRole role;
    const auto* block = source_marker(editor, text, role);
    return role == SourceRole::Start ? block : nullptr;
}

const SourceBlock* find_source_block_at_row(const CodeEditor& editor, int row) {
    for (const auto& sl : editor.source_lines) {
        if (sl.row != row) continue;
        if (!sl.source_directive_word.empty()) {
            return find_source_block(editor, sl.source_directive_word);
        }
        if (!sl.fields.empty()) {
            return find_source_block(editor, sl.fields.front());
        }
        break;
    }
    if (row >= 0 && static_cast<size_t>(row) < editor.rows.size() &&
        !editor.rows[static_cast<size_t>(row)].empty()) {
        return find_source_block(editor, editor.rows[static_cast<size_t>(row)][0].text);
    }
    return nullptr;
}

std::string child_indent(const std::vector<SourceLine>& lines, size_t index, std::string_view indent) {
    const auto whitespace = [](std::string_view line) {
        return line.substr(0, line.find_first_not_of(" \t"));
    };
    if (index + 1 < lines.size()) {
        const auto next = whitespace(lines[index + 1].original);
        if (next.starts_with(indent) && next.size() > indent.size()) return std::string(next);
    }
    // 复用最内层父级缩进的步长（空格、制表符或混合）。
    for (size_t i = index; i > 0; --i) {
        const auto parent = whitespace(lines[i - 1].original);
        if (parent.size() < indent.size() && indent.starts_with(parent))
            return std::string(indent) + std::string(indent.substr(parent.size()));
    }
    return std::string(indent) + "    ";
}

std::vector<std::string> split_source_lines_indexed(const std::string& source, bool bom) {
    std::vector<std::string> lines;
    std::string_view text = source;
    if (bom && text.size() >= 3) text.remove_prefix(3);
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view raw = (nl == std::string_view::npos) ? text : text.substr(0, nl);
        text = (nl == std::string_view::npos) ? std::string_view{} : text.substr(nl + 1);
        if (!raw.empty() && raw.back() == '\r') raw.remove_suffix(1);
        lines.emplace_back(raw);
    }
    return lines;
}

std::string join_source_lines_with_eol(const std::vector<std::string>& lines, bool bom,
                                       std::string_view eol, bool trailing_eol) {
    std::string out = bom ? "\xef\xbb\xbf" : "";
    for (size_t i = 0; i < lines.size(); ++i) {
        out += lines[i];
        if (i + 1u < lines.size() || trailing_eol || lines[i].empty()) {
            out.append(eol.data(), eol.size());
        }
    }
    return out;
}

bool locate_flow_source_span(const CodeEditor& editor, const Flow& f,
                             size_t& out_open, size_t& out_fallback, size_t& out_close) {
    out_open = source_line_index_of(editor, f.first);
    out_fallback = std::string::npos;
    out_close = std::string::npos;
    if (out_open == std::string::npos) return false;
    auto strip_eol_trim = [](std::string_view s) -> std::string_view {
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.remove_suffix(1);
        return trim_source(s);
    };
    int depth = 0;
    for (size_t i = out_open; i < editor.source_lines.size(); ++i) {
        const auto& sl = editor.source_lines[i];
        std::string_view dir_body;
        if (!sl.source_directive_word.empty()) {
            dir_body = sl.source_directive_word;
        } else {
            const std::string_view b = strip_eol_trim(sl.original);
            if (!b.starts_with('.')) continue;
            dir_body = b.substr(1);
        }
        SourceRole role = SourceRole::Plain;
        if (source_marker(editor, dir_body, role)) {
            if (role == SourceRole::Start) {
                ++depth;
            } else if (role == SourceRole::Fallback && depth == 1 && out_fallback == std::string::npos) {
                out_fallback = i;
            } else if (role == SourceRole::End) {
                --depth;
                if (depth == 0) {
                    out_close = i;
                    return true;
                }
            }
        }
    }
    return false;
}

namespace {

// 在多分支块的默认分支首行（row == enclosing.otherwise）输入分支词时，
// 将新分支插到默认分隔符（.默认 / .条件默认）之前，原默认分支及其已有语句顺延下移。
bool insert_switch_case_before_fallback(alg_widget self, CodeEditor& editor,
                                        const Flow& enclosing, int row, size_t index,
                                        const std::string& branch_stmt,
                                        bool start_edit, bool bare_added_parens,
                                        bool focus_widget) {
    size_t open_idx = 0, fb_idx = 0, close_idx = 0;
    if (!locate_flow_source_span(editor, enclosing, open_idx, fb_idx, close_idx)) return false;
    if (fb_idx == std::string::npos || fb_idx >= index || index >= close_idx) return false;

    std::string source = serialize_source(editor);
    const std::string eol = detect_source_eol(source);
    size_t fs = 0, fc = 0, fe = 0;
    size_t is = 0, ic = 0, ie = 0;
    if (!line_byte_bounds(source, editor.source_bom, fb_idx, fs, fc, fe)) return false;
    if (!line_byte_bounds(source, editor.source_bom, index, is, ic, ie)) return false;

    std::string switch_indent = editor.source_lines[open_idx].prefix;
    if (switch_indent.ends_with('.')) switch_indent.pop_back();
    const auto& sl = editor.source_lines[index];
    std::string body_indent =
        (sl.prefix.starts_with(switch_indent) && sl.prefix.size() > switch_indent.size())
            ? sl.prefix
            : child_indent(editor.source_lines, open_idx, switch_indent);

    bool has_more_default_rows = false;
    for (size_t k = index + 1u; k < close_idx && k < editor.source_lines.size(); ++k) {
        if (editor.source_lines[k].row >= 0) {
            has_more_default_rows = true;
            break;
        }
    }

    // 先处理靠后的 index（默认首行），再在 fb_idx（.默认）前插入同级分支，避免前序字节偏移失效。
    if (has_more_default_rows) {
        source.erase(is, ie - is);
    } else {
        source.replace(is, ic - is, body_indent);
    }
    const std::string branch_txt = switch_indent + "." + branch_stmt + eol + body_indent + eol;
    source.insert(fs, branch_txt);

    SourceDocument probe;
    int32_t perr = 0;
    if (!parse_code_source(source, probe, perr, editor.source_blocks)) return false;
    int new_branch_row = row;
    if (fb_idx < probe.source_lines.size() && probe.source_lines[fb_idx].row >= 0) {
        new_branch_row = probe.source_lines[fb_idx].row;
    }
    int new_body_row = new_branch_row;
    if (fb_idx + 1u < probe.source_lines.size() && probe.source_lines[fb_idx + 1u].row >= 0) {
        new_body_row = probe.source_lines[fb_idx + 1u].row;
    }
    const int target_row = (start_edit && !bare_added_parens) ? new_body_row : new_branch_row;
    const int32_t target_caret = (start_edit && !bare_added_parens) ? 0 : -1;
    const int line_delta = static_cast<int>(probe.source_lines.size()) -
                           static_cast<int>(editor.source_lines.size());
    if (!apply_rebuilt_source(self, editor, source, target_row, 0, target_caret,
                              false, start_edit, fb_idx, line_delta, focus_widget)) {
        return false;
    }
    if (start_edit && bare_added_parens && editor.row == new_branch_row && editor.input.widget) {
        place_caret_in_empty_parens(editor);
    }
    return true;
}

} // namespace

bool enter_source_statement(alg_widget self, CodeEditor& editor) {
    const int row = editor.row;
    if (row < 0 || editor.column != 0 || editor.declarations[row].kind != Declaration::None) return false;
    int32_t start, end;
    algui_edit_box_selection(editor.input.widget, &start, &end);
    if (start > end) std::swap(start, end);
    const auto it = std::find_if(editor.source_lines.begin(), editor.source_lines.end(),
                                 [row](const SourceLine& line) { return line.row == row; });
    if (it == editor.source_lines.end()) return false;
    const size_t index = static_cast<size_t>(it - editor.source_lines.begin());
    const char* raw_draft = alg_widget_get_text(editor.input.widget);
    std::string draft = raw_draft ? raw_draft : "";
    const auto breaks = edit_grapheme_offsets(draft);
    const size_t caret = breaks[start];
    draft.erase(caret, breaks[end] - caret);
    const bool before = caret == 0 && !draft.empty();
    const bool directive = it->prefix.ends_with('.');
    const std::string_view tail_sv = caret < draft.size()
        ? std::string_view(draft).substr(caret) : std::string_view{};
    // 自动补全括号/参数槽模板后，若光标仍紧贴该自动补全尾缀（如 `)` 或 `, 0, , )`），回车直接提交整行；
    // 光标一旦被手动移开或处于其他行中位置，回车仍执行常规拆行。
    const bool auto_paren_commit = !editor.pending_auto_close_tail.empty() && !before &&
        !tail_sv.empty() && tail_sv == editor.pending_auto_close_tail;
    editor.pending_auto_close_tail.clear();
    const bool at_end = (caret >= draft.size()) || auto_paren_commit;
    const bool mid_split = !before && !at_end;
    std::string left_part;
    std::string tail_part;
    if (mid_split) {
        left_part = draft.substr(0, caret);
        tail_part = draft.substr(caret);
    }
    SourceRole role = SourceRole::Plain;
    if (directive) {
        source_marker(editor,
                      it->source_directive_word.empty() ? std::string_view(it->fields.front())
                                                        : std::string_view(it->source_directive_word),
                      role);
    }
    auto word = trim_source(draft);
    if (directive && (word.empty() || is_empty_parens_only(word))) {
        editor.row = editor.column = -1;
        alg_widget_set_visible(editor.input.widget, 0);
        if (delete_or_replace_flow_directive_row(self, editor, row, {}, true, true)) {
            if (editor.edit_end) editor.edit_end(self, editor.edit_end_user);
            return true;
        }
        return false;
    }
    // 在流控关键词中按回车会拆成两行普通文本，保留块体。整个操作可一次撤销。
    if (mid_split && directive &&
        invalid_source_cell(editor, editor.source_blocks, row, 0, left_part) != 0) {
        editor.row = editor.column = -1;
        alg_widget_set_visible(editor.input.widget, 0);
        const std::string split_repl = left_part + "\n" + tail_part;
        if (delete_or_replace_flow_directive_row(self, editor, row, split_repl, true, true, 1)) {
            if (editor.edit_end) editor.edit_end(self, editor.edit_end_user);
            return true;
        }
        return false;
    }
    // 在流控指令行改写为另一流控关键字（如 如果真 (a) -> 如果 (a)）或普通语句后按回车：
    // 优先原地转换流程块。转换失败则改为普通语句并在下方插入空行。
    if (directive && !mid_split &&
        invalid_source_cell(editor, editor.source_blocks, row, 0, draft) != 0) {
        editor.row = editor.column = -1;
        alg_widget_set_visible(editor.input.widget, 0);
        if (convert_flow_block_from_edit(self, editor, row, word, true, true, !before)) {
            if (editor.edit_end) editor.edit_end(self, editor.edit_end_user);
            return true;
        }
        std::string_view clean_word = word;
        if (clean_word.starts_with('.')) clean_word = trim_source(clean_word.substr(1));
        std::string plain_repl;
        if (!clean_word.empty() && !is_empty_parens_only(clean_word)) {
            plain_repl = style_flag(self, "code-auto-format", true)
                ? format_easy_statement(clean_word) : std::string{};
            if (plain_repl.empty()) plain_repl = std::string(clean_word);
        }
        const std::string enter_repl = plain_repl.empty()
            ? std::string{}
            : (before ? ("\n" + plain_repl) : (plain_repl + "\n"));
        const int row_off = plain_repl.empty() ? 0 : (before ? 0 : 1);
        if (delete_or_replace_flow_directive_row(self, editor, row, enter_repl, true, true, row_off)) {
            if (editor.edit_end) editor.edit_end(self, editor.edit_end_user);
            return true;
        }
        return false;
    }
    if (word.starts_with('.')) word.remove_prefix(1);
    // 在多分支块的默认首行（row == enclosing->otherwise）输入分支词时，插入到默认分支之前作为同级分支；
    // 在分支体内部或默认后续行输入分支词，则嵌套新的多分支块（如 判断 -> 判断开始）。
    SourceRole typed = SourceRole::Plain;
    const SourceBlock* rule = at_end && !directive ? source_marker(editor, word, typed) : nullptr;
    if (rule && !condition_matches(word, typed == SourceRole::Branch ? rule->branch : rule->start))
        rule = nullptr;
    const Flow* enclosing = nullptr;
    if (rule && typed == SourceRole::Branch) {
        for (const auto& flow : editor.flows) {
            if (flow.first < row && row <= flow.last && (!enclosing || flow.depth > enclosing->depth))
                enclosing = &flow;
        }
    }
    const bool auto_close = style_flag(self, "code-auto-close-pairs", true);
    const bool next_case = auto_close && enclosing && enclosing->kind == FlowKind::Switch &&
        enclosing->otherwise == row &&
        find_source_block_at_row(editor, enclosing->first) == rule;
    const bool make_block = auto_close &&
        rule && (typed == SourceRole::Start || (typed == SourceRole::Branch && !next_case));
    const std::string_view check_cell_text = mid_split ? std::string_view(left_part) : std::string_view(draft);
    if (!make_block && !next_case && invalid_source_cell(editor, editor.source_blocks, row, 0, check_cell_text))
        return false;

    std::string spelling(word);
    if (make_block && typed == SourceRole::Branch) spelling.replace(0, rule->branch.size(), rule->start);
    bool bare_block_added_parens = false;
    if ((make_block || next_case) && spelling.find('(') == std::string::npos &&
        spelling.find("（") == std::string::npos) {
        spelling += " ()";
        bare_block_added_parens = true;
    }
    // 整行回车时自动按易语言规范格式化；行中折行拆分时保持左右两段原文无损拆分
    std::string committed_draft = make_block || next_case ? spelling : (mid_split ? left_part : draft);
    if (!mid_split && !committed_draft.empty() && style_flag(self, "code-auto-format", true)) {
        const std::string fmt = format_easy_statement(committed_draft);
        if (!fmt.empty()) committed_draft = fmt;
    }
    if (next_case) {
        if (insert_switch_case_before_fallback(self, editor, *enclosing, row, index,
                                               committed_draft, true, bare_block_added_parens, true)) {
            return true;
        }
        return false;
    }
    // 若在已有流控头（如刚填完条件的 如果真 (a ＞ 0)）行尾按回车且下一行本身就是空块体行，
    // 直接提交格式化后的流控头并跳入该空行，避免叠出多余空行。
    if (!before && at_end && directive && (role == SourceRole::Start || role == SourceRole::Branch) &&
        index + 1 < editor.source_lines.size() &&
        editor.source_lines[index + 1].row >= 0 &&
        trim_source(editor.rows[static_cast<size_t>(editor.source_lines[index + 1].row)][0].text).empty()) {
        const int next_body_row = editor.source_lines[index + 1].row;
        const std::string fmt_src = serialize_source(editor, row, 0, committed_draft);
        return apply_rebuilt_source(self, editor, fmt_src, next_body_row, 0, 0, false, true, index, 0);
    }
    // 快速路径：普通语句行回车（行尾、行首前插 before、行中拆分 mid_split，无流控块生成/预览回调），
    // 直接原地增行，避免全量序列化与重解析。
    const bool fast_before_safe = !before ||
        (row > 0 && editor.declarations[static_cast<size_t>(row - 1)].kind == Declaration::None);
    const bool fast_mid_safe = !mid_split ||
        (!left_part.empty() && !tail_part.empty() &&
         left_part == trim_source(left_part) && tail_part == trim_source(tail_part) &&
         left_part.front() != '.' && tail_part.front() != '.');
    const bool fast_in_body_safe = !trim_source(committed_draft).empty() ||
        (row > 0 && editor.declarations[static_cast<size_t>(row - 1)].kind == Declaration::None);
    if (!make_block && !next_case && !directive && !editor.preview &&
        fast_before_safe && fast_mid_safe && fast_in_body_safe &&
        committed_draft == trim_source(committed_draft) &&
        !it->original.empty() && it->original.back() == '\n' &&
        !editor.rows[static_cast<size_t>(row)].empty() &&
        editor.rows[static_cast<size_t>(row)][0].editable) {
        push_undo_snapshot(editor);
        const std::string prev_text = editor.rows[static_cast<size_t>(row)][0].text;
        const std::string_view orig_sv(editor.source_lines[index].original);
        const size_t eol_pos = std::min(orig_sv.find_first_of("\r\n"), orig_sv.size());
        const std::string eol(orig_sv.substr(eol_pos));
        const std::string indent = editor.source_lines[index].prefix;
        const bool changed = (prev_text != committed_draft);
        if (changed) {
            editor.source_lines[index].fields = { committed_draft };
            editor.source_lines[index].original = indent + committed_draft + eol;
            editor.rows[static_cast<size_t>(row)][0].text = committed_draft;
            editor.rows[static_cast<size_t>(row)][0].spans.clear();
            editor.rows[static_cast<size_t>(row)][0].width_gen = 0;
        }
        const int ins_row = before ? row : (row + 1);
        const size_t ins_sline_idx = before ? index : (index + 1);
        const std::string new_text = (!before && mid_split) ? tail_part : std::string{};
        shift_editor_rows_for_splice(editor, row, ins_row, ins_sline_idx, indent, new_text, eol, !before);
        edit_inserted_row(self, editor, row + 1);
        if (before) {
            if (editor.change) {
                editor.change(self, row + 1, 0, committed_draft.c_str(), editor.change_user);
            }
        } else if ((changed || mid_split) && editor.change) {
            editor.change(self, row, 0, committed_draft.c_str(), editor.change_user);
        }
        return true;
    }

    std::string source = serialize_source(editor, row, 0, committed_draft);
    size_t offset = editor.source_bom ? 3 : 0;
    for (size_t i = 0; i < index; ++i) offset = source.find('\n', offset) + 1;
    std::string indent = it->prefix;
    if (directive) indent.pop_back();
    if (next_case) {
        const auto opener = std::find_if(editor.source_lines.begin(), it,
            [&](const SourceLine& line) { return line.row == enclosing->first; });
        if (opener == it) return false;
        source.replace(offset, indent.size(), opener->prefix);
        indent = opener->prefix.substr(0, opener->prefix.size() - 1);
    } else if (make_block) {
        source.insert(offset + indent.size(), 1, '.');
    }
    const size_t lf = source.find('\n', offset);
    const size_t prior = offset ? source.rfind('\n', offset - 1) : source.npos;
    const size_t nearby = lf != source.npos ? lf : prior;
    const std::string eol = nearby != source.npos && nearby > 0 && source[nearby - 1] == '\r' ? "\r\n" : "\n";
    const size_t line_end = lf == source.npos ? source.size() :
                            lf - (lf > 0 && source[lf - 1] == '\r' ? 1 : 0);
    const size_t insert_at = before ? offset : line_end;
    std::string body_indent = indent;
    if (next_case && it->prefix.starts_with(indent) && it->prefix.size() > indent.size())
        body_indent = it->prefix;
    else if (make_block || next_case || role == SourceRole::Start || role == SourceRole::Branch)
        body_indent = child_indent(editor.source_lines, index, indent);
    std::string insertion;
    if (make_block) {
        insertion = build_flow_block_insertion(*rule, eol, indent, body_indent, false, {}, false);
    } else {
        insertion = before ? indent + eol : (eol + body_indent + (mid_split ? tail_part : std::string{}));
        if (!before && lf == source.npos && body_indent.empty() && (!mid_split || tail_part.empty())) {
            insertion += eol; // 末尾空行需要自带换行符
        }
    }
    source.insert(insert_at, insertion);

    SourceDocument parsed;
    int32_t error_line = 0;
    if (!parse_code_source(source, parsed, error_line, editor.source_blocks)) return false;
    const int target = bare_block_added_parens ? parsed.source_lines[index].row
                                               : parsed.source_lines[index + 1].row;
    if (target < 0) return false;

    // 保留已有语句的单元格装饰、行标记与折叠状态。
    const size_t added = parsed.source_lines.size() - editor.source_lines.size();
    std::vector<int> moved(editor.rows.size(), -1);
    for (size_t i = 0; i < editor.source_lines.size(); ++i) {
        const int from = editor.source_lines[i].row;
        const int to = parsed.source_lines[i + (i > index || (i == index && before) ? added : 0)].row;
        if (from < 0 || to < 0) continue;
        moved[from] = to;
        if (static_cast<size_t>(from) < editor.row_flags.size() &&
            static_cast<size_t>(to) < parsed.row_flags.size()) {
            parsed.row_flags[static_cast<size_t>(to)] = editor.row_flags[static_cast<size_t>(from)];
        }
        if (static_cast<size_t>(from) < editor.declarations.size() &&
            static_cast<size_t>(to) < parsed.declarations.size()) {
            parsed.declarations[static_cast<size_t>(to)].sub_folded =
                editor.declarations[static_cast<size_t>(from)].sub_folded;
        }
        for (size_t c = 0; c < editor.rows[from].size(); ++c) {
            const auto& old_cell = editor.rows[from][c];
            auto& cell = parsed.rows[to][c];
            cell.background = old_cell.background;
            if (old_cell.text == cell.text) cell.spans = old_cell.spans;
        }
    }
    std::vector<Flow*> blocks(parsed.rows.size());
    for (auto& flow : parsed.flows) blocks[flow.first] = &flow;
    for (const auto& old : editor.flows) {
        const int new_row = moved[old.first];
        auto* existing = new_row < 0 ? nullptr : blocks[new_row];
        if (!existing) continue;
        existing->folded = old.folded && (before || old.first != row);
        existing->else_folded = old.else_folded;
        existing->arrival = old.arrival;
    }

    std::unordered_map<int, std::set<ParamPath>> next_expanded_params;
    for (const auto& kv : editor.expanded_param_paths) {
        const int old_r = kv.first;
        if (old_r >= 0 && static_cast<size_t>(old_r) < moved.size() && moved[static_cast<size_t>(old_r)] >= 0) {
            next_expanded_params.emplace(moved[static_cast<size_t>(old_r)], kv.second);
        }
    }

    push_undo_snapshot(editor);
    const int committed_row = moved[row];
    const std::string committed = committed_row < 0 ? "" : parsed.rows[committed_row][0].text;
    const bool changed = committed_row >= 0 && editor.rows[row][0].text != committed;
    install_source(self, &editor, parsed);
    editor.expanded_param_paths = std::move(next_expanded_params);
    editor.layout_dirty = true;
    edit_inserted_row(self, editor, target);
    if (bare_block_added_parens && editor.row == target && editor.input.widget) {
        place_caret_in_empty_parens(editor);
    }
    if (changed && editor.change) editor.change(self, committed_row, 0, committed.c_str(), editor.change_user);
    if (editor.preview) editor.preview(self, source.c_str(), 0, editor.preview_user);
    return true;
}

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
        const bool new_cond_on_end = (new_rule->start == "循环判断首");
        const bool old_cond_on_end = (b.rule && b.rule->start == "循环判断首");

        std::string eff_inner = typed_inner;
        if (eff_inner.empty() && old_cond_on_end && b.close_idx < lines.size()) {
            eff_inner = extract_flow_parens_inner(lines[b.close_idx]);
        }

        std::string new_open_body;
        std::string new_close_body;
        if (is_loop_end_on_head) {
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
        if (b.else_idx != std::string::npos && new_rule->fallback.empty()) {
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

        for (size_t i = 0; i < nlines; ++i) {
            if (i == b.open_idx) {
                rebuilt.push_back(new_open_line);
                continue;
            }
            if (b.else_idx != std::string::npos && i == b.else_idx) {
                if (!new_rule->fallback.empty()) {
                    rebuilt.push_back(b.indent + "." + new_rule->fallback);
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
                if (new_kind == FlowKind::Switch && !new_rule->branch.empty()) {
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
        const bool new_cond_on_end = (new_rule->start == "循环判断首");
        std::string new_open_body;
        std::string new_close_body;
        if (new_cond_on_end) {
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
    const bool next_case = enclosing && enclosing->kind == FlowKind::Switch &&
        enclosing->otherwise == row &&
        find_source_block_at_row(editor, enclosing->first) == rule;
    const bool make_block = (typed == SourceRole::Start) || (typed == SourceRole::Branch && !next_case);

    std::string spelling(word);
    const bool is_do_while = (make_block && rule->start == "循环判断首");
    std::string do_while_cond;
    if (is_do_while) {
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

    if (next_case) {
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
    if (next_case) {
        const auto opener = std::find_if(editor.source_lines.begin(),
            editor.source_lines.begin() + static_cast<ptrdiff_t>(index),
            [&](const SourceLine& line) { return line.row == enclosing->first; });
        if (opener == editor.source_lines.begin() + static_cast<ptrdiff_t>(index)) return false;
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
                                     is_do_while, do_while_cond, lf == std::string::npos)
        : (eol + body_indent);
    source.insert(line_end, insertion);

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
