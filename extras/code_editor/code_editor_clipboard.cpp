#include "code_editor_internal.h"

#include <cstring>

namespace algui::code_editor {

bool is_decl_source_line(std::string_view text) {
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    size_t p = 0;
    while (p <= text.size()) {
        const size_t nl = text.find('\n', p);
        std::string_view ln = (nl == std::string_view::npos)
            ? text.substr(p) : text.substr(p, nl - p);
        if (!ln.empty() && ln.back() == '\r') ln.remove_suffix(1);
        const auto t = trim_source(ln);
        if (!t.empty() && !is_doc_header_directive(t)) {
            return is_single_decl_directive(t);
        }
        if (nl == std::string_view::npos) break;
        p = nl + 1;
    }
    return false;
}

bool handle_editor_paste(alg_widget self, CodeEditor& editor, bool edit_mode) {
    const std::string clip = algui_edit_box_clipboard_get(editor.input.widget ? editor.input.widget : self);
    if (clip.empty()) return true;
    if (!edit_mode) {
        if (editor.source_mode) paste_multiline_source(self, editor, clip);
        return true;
    }
    if (!editor.input.widget) return false;
    const bool multiline = clip.find('\n') != std::string::npos || clip.find('\r') != std::string::npos;
    if (editor.source_mode && editor.row >= 0) {
        const auto kind = editor.declarations[static_cast<size_t>(editor.row)].kind;
        if ((kind == Declaration::None && multiline) || is_decl_source_line(clip)) {
            if (paste_multiline_source(self, editor, clip)) return true;
        }
    }
    std::string_view first_line = clip;
    const size_t eol = first_line.find_first_of("\r\n");
    if (eol != std::string_view::npos) first_line = first_line.substr(0, eol);
    if (editor.source_mode && editor.row >= 0) {
        const Declaration kind = editor.declarations[static_cast<size_t>(editor.row)].kind;
        if (is_array_spec_column(kind, editor.column) ||
            is_decl_name_column(kind, editor.column) ||
            is_decl_type_column(kind, editor.column)) {
            bool rejected = false;
            const std::string filtered =
                filter_cell_insert_text(editor.input.widget, kind, editor.column, first_line, rejected);
            if (!rejected && !filtered.empty()) {
                algui_edit_box_insert_text(editor.input.widget, filtered.c_str());
            }
            return true;
        }
    }
    if (!first_line.empty()) {
        const std::string single(first_line);
        algui_edit_box_insert_text(editor.input.widget, single.c_str());
    }
    return true;
}

bool expand_row_range_to_source_lines(const CodeEditor& editor, int lo, int hi, bool for_delete,
                                      int& out_lo_row, int& out_hi_row,
                                      size_t& out_first_idx, size_t& out_last_idx) {
    const int nrows = static_cast<int>(editor.rows.size());
    if (!editor.source_mode || lo < 0 || hi < lo || hi >= nrows) return false;
    if (for_delete) {
        // 保留顶层程序集和类模块的声明行。
        while (lo <= hi && static_cast<size_t>(lo) < editor.declarations.size() &&
               assembly_row(editor.declarations[static_cast<size_t>(lo)].kind)) {
            ++lo;
        }
        while (hi >= lo && static_cast<size_t>(hi) < editor.declarations.size() &&
               assembly_row(editor.declarations[static_cast<size_t>(hi)].kind)) {
            --hi;
        }
        if (lo > hi) return false;
    }
    bool expanded = true;
    while (expanded) {
        expanded = false;
        for (const auto& f : editor.flows) {
            // 复制展开的块时只取选区内容。仅删除或块折叠时扩展范围。
            if ((for_delete || f.folded) && f.first >= lo && f.first <= hi && f.last > hi) {
                hi = f.last;
                expanded = true;
            }
            if (for_delete && f.kind == FlowKind::Loop && f.last >= lo && f.last <= hi && f.first < lo) {
                lo = f.first;
                expanded = true;
            }
            if (for_delete && f.first < lo && f.last >= lo) {
                if (f.kind == FlowKind::Switch) {
                    // f.otherwise 指向隐藏 .默认 后的第一条普通语句行；选区完全在 .默认 内 (lo >= f.otherwise)
                    // 仅当选区跨过 .默认 边界时才删除整个判断块。
                    const bool straddles_fallback = (f.otherwise >= 0 && lo < f.otherwise && hi >= f.otherwise);
                    if (straddles_fallback) {
                        lo = std::min(lo, f.first);
                        hi = std::max(hi, f.last);
                        expanded = true;
                    } else {
                        // 命中真实 .判断 (...) 分支指令行（非 f.otherwise）时，仅向后展开至该分支体末尾，
                        // 实现删除单条 .判断 分支而不误删整块判断。
                        for (size_t bi = 0; bi < f.branches.size(); ++bi) {
                            const int br = f.branches[bi];
                            if (f.otherwise >= 0 && br == f.otherwise) continue;
                            if (br >= lo && br <= hi) {
                                const int next_start = (bi + 1 < f.branches.size())
                                    ? f.branches[bi + 1] : (f.last + 1);
                                const int branch_end = std::max(br, next_start - 1);
                                if (branch_end > hi) {
                                    hi = branch_end;
                                    expanded = true;
                                }
                            }
                        }
                    }
                } else if (f.kind == FlowKind::IfElse) {
                    // f.otherwise 是隐藏 .否则 后的首条语句。仅删除该行时保留整个条件结构。
                    if (f.otherwise >= 0 && lo < f.otherwise && hi >= f.otherwise) {
                        lo = std::min(lo, f.first);
                        hi = std::max(hi, f.last);
                        expanded = true;
                    }
                }
            }
        }
        if (for_delete) {
            for (int r = lo; r <= hi && r < static_cast<int>(editor.declarations.size()); ++r) {
                if (editor.declarations[static_cast<size_t>(r)].kind == Declaration::Sub) {
                    const int end = sub_body_end(editor, r);
                    if (end > hi) {
                        hi = end;
                        expanded = true;
                    }
                }
            }
        }
        // 选中任意宿主声明行时，联动包含其尾随的同表多属性续行，避免删除/复制残留孤立 .属性 行
        for (int r = lo; r <= hi && r < static_cast<int>(editor.declarations.size()); ++r) {
            const auto rk = editor.declarations[static_cast<size_t>(r)].kind;
            if (rk != Declaration::Attribute && rk != Declaration::None) {
                const int end = decl_block_end_row(editor, r);
                if (end > hi) {
                    hi = end;
                    expanded = true;
                }
            }
        }
    }

    size_t first_idx = std::string::npos;
    size_t last_idx = std::string::npos;
    for (size_t i = 0; i < editor.source_lines.size(); ++i) {
        const int r = editor.source_lines[i].row;
        if (r >= lo && r <= hi) {
            if (first_idx == std::string::npos) first_idx = i;
            last_idx = i;
            const int folded = editor.source_lines[i].inline_attr_source_line;
            if (folded >= 0 && static_cast<size_t>(folded) < editor.source_lines.size()) {
                last_idx = std::max(last_idx, static_cast<size_t>(folded));
            }
        }
    }
    if (first_idx == std::string::npos) return false;

    // 使用非循环流控块嵌套深度计数，吸收 [first_idx..last_idx] 内开启且尚未闭合的尾部结构指令
    // （如 .如果结束 / .如果真结束 / .判断结束 及紧接其前的空分支 .否则 / .默认），不误吞外层块的结束符。
    const auto strip_eol_trim = [](std::string_view s) -> std::string_view {
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.remove_suffix(1);
        return trim_source(s);
    };
    int open_non_loop = 0;
    for (size_t i = first_idx; i <= last_idx; ++i) {
        const auto b = strip_eol_trim(editor.source_lines[i].original);
        if (!b.starts_with('.')) continue;
        SourceRole role = SourceRole::Plain;
        const auto* rule = source_marker(editor, b.substr(1), role);
        if (!rule || rule->kind == ALGUI_CODE_BLOCK_LOOP) continue;
        if (role == SourceRole::Start) ++open_non_loop;
        else if (role == SourceRole::End && open_non_loop > 0) --open_non_loop;
    }
    while (open_non_loop > 0 && last_idx + 1 < editor.source_lines.size() &&
           editor.source_lines[last_idx + 1].row < 0) {
        const auto b = strip_eol_trim(editor.source_lines[last_idx + 1].original);
        if (b.starts_with('.')) {
            SourceRole role = SourceRole::Plain;
            const auto* rule = source_marker(editor, b.substr(1), role);
            if (rule && rule->kind != ALGUI_CODE_BLOCK_LOOP) {
                if (role == SourceRole::End) {
                    ++last_idx;
                    --open_non_loop;
                    continue;
                }
                if (role == SourceRole::Fallback) {
                    ++last_idx;
                    continue;
                }
            }
        }
        break;
    }

    out_lo_row = lo;
    out_hi_row = hi;
    out_first_idx = first_idx;
    out_last_idx = last_idx;
    return true;
}

std::vector<std::pair<size_t, size_t>> collect_merged_selection_line_spans(
    const CodeEditor& editor, const std::vector<RowRange>& ranges, bool for_delete,
    bool require_all, int* out_first_lo_row) {
    std::vector<std::pair<size_t, size_t>> line_spans;
    int first_lo_row = -1;
    for (const auto& r : ranges) {
        int xlo = 0, xhi = 0;
        size_t fidx = 0, lidx = 0;
        if (!expand_row_range_to_source_lines(editor, r.first, r.last, for_delete, xlo, xhi, fidx, lidx)) {
            if (require_all) return {};
            continue;
        }
        if (first_lo_row < 0 || xlo < first_lo_row) first_lo_row = xlo;
        line_spans.push_back({fidx, lidx});
    }
    if (out_first_lo_row) *out_first_lo_row = first_lo_row;
    if (line_spans.empty()) return {};
    std::sort(line_spans.begin(), line_spans.end());
    std::vector<std::pair<size_t, size_t>> merged;
    for (const auto& sp : line_spans) {
        if (!merged.empty() && sp.first <= merged.back().second + 1) {
            merged.back().second = std::max(merged.back().second, sp.second);
        } else {
            merged.push_back(sp);
        }
    }
    return merged;
}

std::vector<std::string> strip_common_indent(const std::vector<std::string>& raw_lines) {
    size_t common_indent = std::string::npos;
    for (const auto& ln : raw_lines) {
        const size_t first_nb = ln.find_first_not_of(" \t");
        if (first_nb == std::string::npos) continue;
        common_indent = (common_indent == std::string::npos) ? first_nb : std::min(common_indent, first_nb);
    }
    if (common_indent == std::string::npos) common_indent = 0;
    std::vector<std::string> out;
    out.reserve(raw_lines.size());
    for (const auto& ln : raw_lines) {
        if (ln.size() <= common_indent) out.emplace_back();
        else out.emplace_back(ln.substr(common_indent));
    }
    return out;
}

bool copy_selection_to_clipboard(alg_widget self, const CodeEditor& editor) {
    if (editor.rows.empty()) return false;
    if (editor.source_mode && editor.selection.all) {
        std::string full = serialize_source(editor);
        if (full.starts_with("\xef\xbb\xbf")) full.erase(0, 3);
        if (!full.empty()) {
            algui_edit_box_clipboard_put(self, full);
            return true;
        }
        return false;
    }

    std::vector<RowRange> ranges = editor.selection.ranges;
    if (ranges.empty() && editor.active_row >= 0 &&
        editor.active_row < static_cast<int>(editor.rows.size())) {
        ranges.push_back({editor.active_row, editor.active_row});
    }
    if (ranges.empty()) return false;

    std::string out;
    if (editor.source_mode) {
        const std::string source = serialize_source(editor);
        const std::string eol = detect_source_eol(source);
        const auto line_spans = collect_merged_selection_line_spans(editor, ranges, false, false, nullptr);
        std::vector<std::string> copied_lines;
        for (const auto& sp : line_spans) {
            for (size_t idx = sp.first; idx <= sp.second; ++idx) {
                size_t s0 = 0, c0 = 0, e0 = 0;
                if (!line_byte_bounds(source, editor.source_bom, idx, s0, c0, e0)) continue;
                copied_lines.emplace_back(source, s0, c0 - s0);
            }
        }
        // 剥离选中代码段的公共外层缩进：复制单行缩进语句不带多余前导空格，复制嵌套块保留相对缩进
        const auto stripped = strip_common_indent(copied_lines);
        for (size_t i = 0; i < stripped.size(); ++i) {
            if (i > 0) out += eol;
            out += stripped[i];
        }
    } else {
        for (const auto& rr : ranges) {
            for (int r = rr.first; r <= rr.last && r < static_cast<int>(editor.rows.size()); ++r) {
                if (!out.empty()) out += '\n';
                for (size_t c = 0; c < editor.rows[static_cast<size_t>(r)].size(); ++c) {
                    if (c > 0) out += '\t';
                    out += editor.rows[static_cast<size_t>(r)][c].text;
                }
            }
        }
    }
    if (out.empty()) return false;
    algui_edit_box_clipboard_put(self, out);
    return true;
}

bool replace_row_selection_with_text(alg_widget self, CodeEditor& editor, const char* text_utf8) {
    if (!editor.source_mode || !has_row_selection(editor) || !text_utf8 || !text_utf8[0]) return false;
    // 仅当选区全部落在普通语句行且不跨声明表行时直接用新语句替换；含声明表行时退回安全单元格编辑
    for (const auto& r : editor.selection.ranges) {
        for (int row = r.first; row <= r.last; ++row) {
            if (row < 0 || row >= static_cast<int>(editor.declarations.size())) return false;
            if (editor.declarations[static_cast<size_t>(row)].kind != Declaration::None) return false;
        }
    }
    int first_lo_row = -1;
    const auto merged = collect_merged_selection_line_spans(
        editor, editor.selection.ranges, true, true, &first_lo_row);
    if (merged.empty()) return false;

    std::string source = serialize_source(editor);
    const std::string eol = detect_source_eol(source);
    std::string indent = editor.source_lines[merged[0].first].prefix;
    if (indent.ends_with('.')) indent.pop_back();
    std::string next_src = source;
    for (size_t k = merged.size(); k > 0; --k) {
        const auto& sp = merged[k - 1];
        size_t s0 = 0, c0 = 0, e0 = 0;
        size_t s1 = 0, c1 = 0, e1 = 0;
        if (!line_byte_bounds(next_src, editor.source_bom, sp.first, s0, c0, e0)) return false;
        if (!line_byte_bounds(next_src, editor.source_bom, sp.second, s1, c1, e1)) return false;
        if (k == 1) {
            const std::string repl = indent + std::string(text_utf8) + ((e1 > c1) ? eol : std::string{});
            next_src.replace(s0, e1 - s0, repl);
        } else {
            next_src.erase(s0, e1 - s0);
        }
    }
    const size_t anchor_idx = (merged.size() == 1) ? merged[0].first : std::string::npos;
    const int delta = (merged.size() == 1)
        ? (1 - static_cast<int>(merged[0].second - merged[0].first + 1)) : 0;
    const int32_t caret_b = static_cast<int32_t>(std::strlen(text_utf8));
    return apply_rebuilt_source(self, editor, next_src, std::max(0, first_lo_row), 0, caret_b,
                                false, true, anchor_idx, delta);
}

namespace {

std::string rewrite_switch_head_keyword(const std::string& line,
                                        std::string_view from_kw,
                                        std::string_view to_kw) {
    const size_t nb = line.find_first_not_of(" \t");
    if (nb == std::string::npos || line[nb] != '.') return line;
    const size_t kw_pos = nb + 1u;
    if (line.compare(kw_pos, from_kw.size(), from_kw) != 0) return line;
    std::string out = line;
    out.replace(kw_pos, from_kw.size(), to_kw);
    return out;
}

bool extract_switch_merge_branches(const CodeEditor& editor,
                                   const std::vector<std::string>& pasted,
                                   const SourceBlock*& out_rule,
                                   std::vector<std::string>& out_branches) {
    out_rule = nullptr;
    out_branches.clear();
    size_t first = pasted.size(), last = pasted.size();
    for (size_t i = 0; i < pasted.size(); ++i) {
        if (!trim_source(pasted[i]).empty()) {
            if (first == pasted.size()) first = i;
            last = i;
        }
    }
    if (first == pasted.size()) return false;
    const std::string_view head_trim = trim_source(pasted[first]);
    if (!head_trim.starts_with('.')) return false;
    SourceRole first_role = SourceRole::Plain;
    const SourceBlock* rule = source_marker(editor, head_trim.substr(1), first_role);
    if (!rule || flow_kind_for_block(*rule) != FlowKind::Switch || rule->branch.empty()) {
        return false;
    }

    auto ensure_trailing_body = [&](std::vector<std::string>& lines) {
        for (size_t i = lines.size(); i > 0; --i) {
            const std::string_view t = trim_source(lines[i - 1u]);
            if (t.empty()) continue;
            if (t.starts_with('.')) {
                SourceRole r = SourceRole::Plain;
                if (source_marker(editor, t.substr(1), r) == rule && r == SourceRole::Branch) {
                    lines.emplace_back("    ");
                }
            }
            break;
        }
    };

    if (first_role == SourceRole::Branch) {
        int depth = 0;
        for (size_t i = first; i <= last; ++i) {
            const std::string_view t = trim_source(pasted[i]);
            if (!t.starts_with('.')) continue;
            SourceRole r = SourceRole::Plain;
            if (source_marker(editor, t.substr(1), r)) {
                if (r == SourceRole::Start) ++depth;
                else if (r == SourceRole::End) {
                    --depth;
                    if (depth < 0) return false;
                } else if (r == SourceRole::Fallback && depth == 0) {
                    return false;
                }
            }
        }
        if (depth != 0) return false;
        out_branches.assign(pasted.begin() + static_cast<ptrdiff_t>(first),
                            pasted.begin() + static_cast<ptrdiff_t>(last + 1u));
        ensure_trailing_body(out_branches);
        out_rule = rule;
        return !out_branches.empty();
    }

    if (first_role == SourceRole::Start) {
        int depth = 1;
        size_t fb_at = std::string::npos;
        for (size_t i = first + 1u; i <= last; ++i) {
            const std::string_view t = trim_source(pasted[i]);
            if (!t.starts_with('.')) continue;
            SourceRole r = SourceRole::Plain;
            const SourceBlock* mr = source_marker(editor, t.substr(1), r);
            if (!mr) continue;
            if (r == SourceRole::Start) {
                ++depth;
            } else if (r == SourceRole::Fallback && depth == 1 && mr == rule && fb_at == std::string::npos) {
                fb_at = i;
            } else if (r == SourceRole::End) {
                --depth;
                if (depth < 0) return false;
                if (depth == 0) {
                    if (i != last || mr != rule) return false;
                }
            }
        }
        if (depth != 0) return false;
        if (fb_at != std::string::npos) {
            for (size_t k = fb_at + 1u; k < last; ++k) {
                if (!trim_source(pasted[k]).empty()) return false;
            }
        }
        const size_t body_end = (fb_at != std::string::npos) ? fb_at : last;
        out_branches.push_back(rewrite_switch_head_keyword(pasted[first], rule->start, rule->branch));
        for (size_t i = first + 1u; i < body_end; ++i) {
            out_branches.push_back(pasted[i]);
        }
        ensure_trailing_body(out_branches);
        out_rule = rule;
        return !out_branches.empty();
    }
    return false;
}

bool try_paste_switch_merge(alg_widget self, CodeEditor& editor, int row, size_t idx,
                            std::string_view before_txt, std::string_view after_txt,
                            const std::vector<std::string>& pasted_lines,
                            const std::string& source, size_t ls, size_t lc, size_t le,
                            const std::string& eol) {
    const SourceBlock* merge_rule = nullptr;
    std::vector<std::string> merge_branches;
    if (!extract_switch_merge_branches(editor, pasted_lines, merge_rule, merge_branches)) {
        return false;
    }

    const bool is_directive = editor.source_lines[idx].prefix.ends_with('.');
    auto format_branch_block = [&](const std::string& switch_indent, const std::string& body_indent) {
        std::string block;
        for (const auto& ln : merge_branches) {
            if (trim_source(ln).empty()) block += body_indent;
            else block += switch_indent + ln;
            block += eol;
        }
        return block;
    };

    // 情况 1（afterElse）：粘贴到默认分支首行（row == enclosing->otherwise）时，合并插入到 .默认 之前
    if (!is_directive && before_txt.empty() && after_txt.empty()) {
        const Flow* enclosing = nullptr;
        for (const auto& flow : editor.flows) {
            if (flow.first < row && row <= flow.last && (!enclosing || flow.depth > enclosing->depth)) {
                enclosing = &flow;
            }
        }
        if (enclosing && enclosing->kind == FlowKind::Switch && enclosing->otherwise == row &&
            find_source_block_at_row(editor, enclosing->first) == merge_rule) {
            size_t open_idx = 0, fb_idx = 0, close_idx = 0;
            if (!locate_flow_source_span(editor, *enclosing, open_idx, fb_idx, close_idx)) return false;
            if (fb_idx == std::string::npos || fb_idx >= idx || idx >= close_idx) return false;
            size_t fs = 0, fc = 0, fe = 0;
            if (!line_byte_bounds(source, editor.source_bom, fb_idx, fs, fc, fe)) return false;

            std::string switch_indent = editor.source_lines[open_idx].prefix;
            if (switch_indent.ends_with('.')) switch_indent.pop_back();
            const std::string body_indent =
                (editor.source_lines[idx].prefix.starts_with(switch_indent) &&
                 editor.source_lines[idx].prefix.size() > switch_indent.size())
                    ? editor.source_lines[idx].prefix
                    : child_indent(editor.source_lines, open_idx, switch_indent);

            bool has_more_default_rows = false;
            for (size_t k = idx + 1u; k < close_idx && k < editor.source_lines.size(); ++k) {
                if (editor.source_lines[k].row >= 0) {
                    has_more_default_rows = true;
                    break;
                }
            }
            std::string next_src = source;
            if (has_more_default_rows) next_src.erase(ls, le - ls);
            else next_src.replace(ls, lc - ls, body_indent);
            next_src.insert(fs, format_branch_block(switch_indent, body_indent));

            SourceDocument probe;
            int32_t perr = 0;
            if (!parse_code_source(next_src, probe, perr, editor.source_blocks)) return false;
            int target_row = row;
            if (fb_idx < probe.source_lines.size() && probe.source_lines[fb_idx].row >= 0) {
                target_row = probe.source_lines[fb_idx].row;
            }
            const int delta = static_cast<int>(probe.source_lines.size()) -
                              static_cast<int>(editor.source_lines.size());
            return apply_rebuilt_source(self, editor, next_src, target_row, 0, 0,
                                        false, false, fb_idx, delta);
        }
    }

    // 情况 2（oldJudge）：非编辑态粘贴到已有 .判断开始 / .判断 分支头时，合并为前置同级分支
    if (is_directive && editor.row != row) {
        const auto& sl = editor.source_lines[idx];
        const std::string_view dir_word = !sl.source_directive_word.empty()
            ? std::string_view(sl.source_directive_word)
            : (!sl.fields.empty() ? std::string_view(sl.fields.front()) : std::string_view{});
        SourceRole target_role = SourceRole::Plain;
        const SourceBlock* target_rule = source_marker(editor, dir_word, target_role);
        if (target_rule == merge_rule &&
            (target_role == SourceRole::Start || target_role == SourceRole::Branch)) {
            std::string switch_indent = sl.prefix;
            if (switch_indent.ends_with('.')) switch_indent.pop_back();
            const std::string body_indent = child_indent(editor.source_lines, idx, switch_indent);
            std::string next_src = source;
            if (target_role == SourceRole::Start) {
                merge_branches[0] = rewrite_switch_head_keyword(
                    merge_branches[0], merge_rule->branch, merge_rule->start);
                const std::string old_head = next_src.substr(ls, lc - ls);
                const std::string demoted = rewrite_switch_head_keyword(
                    old_head, merge_rule->start, merge_rule->branch);
                next_src.replace(ls, lc - ls, demoted);
            }
            next_src.insert(ls, format_branch_block(switch_indent, body_indent));

            SourceDocument probe;
            int32_t perr = 0;
            if (!parse_code_source(next_src, probe, perr, editor.source_blocks)) return false;
            const int delta = static_cast<int>(probe.source_lines.size()) -
                              static_cast<int>(editor.source_lines.size());
            return apply_rebuilt_source(self, editor, next_src, row, 0, 0,
                                        false, false, idx, delta);
        }
    }
    return false;
}

bool document_has_assembly_row(const CodeEditor& editor) {
    for (const auto& d : editor.declarations) {
        if (assembly_row(d.kind)) return true;
    }
    return false;
}

bool is_assembly_header_line(std::string_view line) {
    const auto trimmed = trim_source(line);
    return starts_with_decl_kw(trimmed, ".程序集") || starts_with_decl_kw(trimmed, ".类");
}

// 同一代码页仅允许存在一个顶层 .程序集 / 类模块头。
// keep_first=false 时剥离剪贴板中的全部 .程序集 声明行及其紧随 .属性 续行；
// keep_first=true 时仅保留首个 .程序集，防止全选整页粘贴损坏的重复程序集文本。
bool strip_pasted_assembly_headers(std::vector<std::string>& lines, bool keep_first) {
    size_t asm_count = 0;
    for (const auto& ln : lines) {
        if (is_assembly_header_line(ln)) ++asm_count;
    }
    if (asm_count == 0 || (keep_first && asm_count == 1)) return false;

    bool seen_first = false;
    std::vector<std::string> out;
    out.reserve(lines.size());
    size_t i = 0;
    while (i < lines.size()) {
        const auto t = trim_source(lines[i]);
        if (is_assembly_header_line(t)) {
            if (keep_first && !seen_first) {
                seen_first = true;
                out.push_back(std::move(lines[i++]));
                continue;
            }
            ++i;
            while (i < lines.size() && starts_with_decl_kw(trim_source(lines[i]), ".属性")) {
                ++i;
            }
            continue;
        }
        out.push_back(std::move(lines[i++]));
    }
    size_t first_non_blank = 0;
    while (first_non_blank < out.size() && trim_source(out[first_non_blank]).empty()) {
        ++first_non_blank;
    }
    if (first_non_blank > 0) {
        out.erase(out.begin(), out.begin() + static_cast<ptrdiff_t>(first_non_blank));
    }
    lines = std::move(out);
    return true;
}

} // namespace

bool paste_multiline_source(alg_widget self, CodeEditor& editor, std::string_view clip_utf8) {
    if (!editor.source_mode || clip_utf8.empty()) return false;

    // 拆出剪贴板行，并规范化原版 e.exe 的 .DLL命令/.参数 格式与多余 .版本/.支持库 头
    std::vector<std::string> raw_lines = split_lines_crlf(clip_utf8, false);

    // 全选后粘贴含版本和程序集声明的完整源文件时，整页替换只记一次撤销。
    if (editor.selection.all) {
        std::vector<std::string> full_lines = raw_lines;
        normalize_easy_clipboard_lines(full_lines, false);
        strip_pasted_assembly_headers(full_lines, /*keep_first=*/true);
        std::string full_clip;
        for (size_t i = 0; i < full_lines.size(); ++i) {
            if (i > 0) full_clip += '\n';
            full_clip += full_lines[i];
        }
        if (!full_clip.empty() && full_clip.back() != '\n') full_clip += '\n';
        SourceDocument probe;
        int32_t probe_err = 0;
        if (parse_code_source(full_clip, probe, probe_err, editor.source_blocks) && !probe.rows.empty()) {
            return apply_rebuilt_source(self, editor, full_clip, 0, 0, 0, false, false, std::string::npos, 0);
        }
    }

    normalize_easy_clipboard_lines(raw_lines, true);
    if (document_has_assembly_row(editor)) {
        const bool stripped_asm = strip_pasted_assembly_headers(raw_lines, /*keep_first=*/false);
        const bool has_non_blank = std::any_of(raw_lines.begin(), raw_lines.end(), [](const std::string& s) {
            return !trim_source(s).empty();
        });
        if (stripped_asm && !has_non_blank) {
            // 剪贴板仅包含 .程序集 声明行时静默吞掉，绝不生成第二个程序集头，也不退化为单元格文本粘贴。
            return true;
        }
    }
    if (raw_lines.empty()) return false;
    const std::vector<std::string> pasted_lines = strip_common_indent(raw_lines);

    // 1) 行选区态粘贴：整体替换选中行区间（支持多区间、含隐藏结构行），保留首行所在块缩进
    if (has_row_selection(editor)) {
        int first_lo_row = -1;
        const auto merged = collect_merged_selection_line_spans(
            editor, editor.selection.ranges, true, false, &first_lo_row);
        if (merged.empty()) return false;

        std::string source = serialize_source(editor);
        const std::string eol = detect_source_eol(source);
        std::string indent = editor.source_lines[merged[0].first].prefix;
        if (indent.ends_with('.')) indent.pop_back();
        const bool pasted_has_decl = !pasted_lines.empty() && is_single_decl_directive(pasted_lines[0]);
        const std::string use_indent = pasted_has_decl ? std::string{} : indent;
        std::string replacement;
        for (size_t i = 0; i < pasted_lines.size(); ++i) {
            if (i > 0) replacement += eol;
            replacement += pasted_lines[i].empty() ? std::string{} : (use_indent + pasted_lines[i]);
        }
        std::string next_src = source;
        for (size_t k = merged.size(); k > 0; --k) {
            const auto& sp = merged[k - 1];
            size_t s0 = 0, c0 = 0, e0 = 0;
            size_t s1 = 0, c1 = 0, e1 = 0;
            if (!line_byte_bounds(next_src, editor.source_bom, sp.first, s0, c0, e0)) return false;
            if (!line_byte_bounds(next_src, editor.source_bom, sp.second, s1, c1, e1)) return false;
            if (k == 1) {
                const std::string tail_eol = (e1 > c1) ? next_src.substr(c1, e1 - c1) : std::string{};
                next_src.replace(s0, e1 - s0, replacement + tail_eol);
            } else {
                next_src.erase(s0, e1 - s0);
            }
        }
        const size_t anchor_idx = (merged.size() == 1) ? merged[0].first : std::string::npos;
        const int delta = (merged.size() == 1)
            ? (static_cast<int>(pasted_lines.size()) - static_cast<int>(merged[0].second - merged[0].first + 1)) : 0;
        return apply_rebuilt_source(self, editor, next_src, std::max(0, first_lo_row), 0, -1,
                                    false, false, anchor_idx, delta);
    }

    // 1.5) 空文档默认粘贴（例如 0 行声明页直接按 Ctrl+V）
    const bool pasted_has_decl = !pasted_lines.empty() && is_single_decl_directive(pasted_lines[0]);
    if (editor.declarations.empty()) {
        std::string source = serialize_source(editor);
        const std::string eol = detect_source_eol(source);
        if (!source.empty() && source.back() != '\n') source += eol;
        for (size_t i = 0; i < pasted_lines.size(); ++i) {
            if (i > 0) source += eol;
            source += pasted_lines[i];
        }
        source += eol;
        return apply_rebuilt_source(self, editor, source, 0, 0, 0, false, false, std::string::npos, 0);
    }

    // 2) 非行选区态：若在声明表行且剪贴板含声明行，直接按源行插入到声明块之后
    const int row = editor.row >= 0 ? editor.row : (editor.active_row >= 0 ? editor.active_row : 0);
    if (row < 0 || row >= static_cast<int>(editor.declarations.size())) return false;
    const Declaration cur_kind = editor.declarations[static_cast<size_t>(row)].kind;
    if (cur_kind != Declaration::None) {
        if (!pasted_has_decl) return false;
        if (editor.row >= 0) finish(self, editor, true, false, false, false);
        int anchor_row = row;
        const std::string_view first_t = trim_source(pasted_lines[0]);
        if (first_t.starts_with(".子程序")) {
            bool found_sub = false;
            for (int r = row; r >= 0; --r) {
                if (editor.declarations[static_cast<size_t>(r)].kind == Declaration::Sub) {
                    anchor_row = std::max(row, sub_body_end(editor, r));
                    found_sub = true;
                    break;
                }
            }
            if (!found_sub) {
                // 光标位于 .程序集 / .程序集变量 区时，把新 .子程序 贴在程序集变量声明区之后，避免插断程序集头与程序集变量
                int scan = decl_block_end_row(editor, row);
                while (scan + 1 < static_cast<int>(editor.declarations.size())) {
                    const auto nk = editor.declarations[static_cast<size_t>(scan + 1)].kind;
                    if (nk == Declaration::AssemblyVar || nk == Declaration::Attribute) {
                        ++scan;
                    } else {
                        break;
                    }
                }
                anchor_row = scan;
            }
        } else if (first_t.starts_with(".程序集变量")) {
            anchor_row = decl_block_end_row(editor, row);
        } else if (first_t.starts_with(".DLL命令")) {
            anchor_row = find_decl_cluster_end(editor, row, Declaration::DllCmd);
        } else if (first_t.starts_with(".数据类型")) {
            anchor_row = find_decl_cluster_end(editor, row, Declaration::DataType);
        }
        const size_t idx = source_line_end_index_of(editor, anchor_row);
        if (idx == std::string::npos) return false;
        std::string source = serialize_source(editor);
        size_t ls = 0, lc = 0, le = 0;
        if (!line_byte_bounds(source, editor.source_bom, idx, ls, lc, le)) return false;
        const std::string eol = detect_source_eol(source);
        const bool need_sep_blank = first_t.starts_with(".子程序") || first_t.starts_with(".DLL命令") ||
                                    first_t.starts_with(".数据类型");
        std::string ins;
        if (need_sep_blank) ins += eol;
        for (size_t i = 0; i < pasted_lines.size(); ++i) {
            if (i > 0) ins += eol;
            ins += pasted_lines[i];
        }
        const bool has_eol = (le > lc);
        std::string next_src = source;
        next_src.insert(le, has_eol ? (ins + eol) : (eol + ins + eol));
        return apply_rebuilt_source(self, editor, next_src, anchor_row + 1, 0, 0,
                                    false, false, idx + 1, static_cast<int>(pasted_lines.size()));
    }
    if (is_synthetic_blank_landing(editor, row)) {
        if (!materialize_blank_landing(self, editor, row, false)) return false;
    }
    const size_t idx = source_line_index_of(editor, row);
    if (idx == std::string::npos) return false;

    std::string draft = (editor.row == row && editor.input.widget && alg_widget_get_text(editor.input.widget))
        ? std::string(alg_widget_get_text(editor.input.widget))
        : editor.rows[static_cast<size_t>(row)][0].text;
    size_t caret = draft.size();
    size_t sel_end = draft.size();
    if (editor.row == row && editor.input.widget) {
        int32_t s = 0, e = 0;
        algui_edit_box_selection(editor.input.widget, &s, &e);
        if (s > e) std::swap(s, e);
        const auto b = edit_grapheme_offsets(draft);
        caret = b[std::min<size_t>(static_cast<size_t>(std::max(0, s)), b.size() - 1)];
        sel_end = b[std::min<size_t>(static_cast<size_t>(std::max(0, e)), b.size() - 1)];
    }
    const std::string before_txt = draft.substr(0, caret);
    const std::string after_txt = draft.substr(sel_end);

    std::string source = serialize_source(editor);
    size_t ls = 0, lc = 0, le = 0;
    if (!line_byte_bounds(source, editor.source_bom, idx, ls, lc, le)) return false;
    const std::string eol = detect_source_eol(source);
    if (!pasted_has_decl &&
        try_paste_switch_merge(self, editor, row, idx, before_txt, after_txt,
                               pasted_lines, source, ls, lc, le, eol)) {
        return true;
    }
    std::string indent = editor.source_lines[idx].prefix;
    if (indent.ends_with('.')) indent.pop_back();
    const std::string use_indent = pasted_has_decl ? std::string{} : indent;

    std::string replacement;
    for (size_t i = 0; i < pasted_lines.size(); ++i) {
        if (i > 0) replacement += eol;
        std::string content = pasted_lines[i];
        if (i == 0 && !before_txt.empty()) content = before_txt + content;
        if (i + 1 == pasted_lines.size() && !after_txt.empty()) content += after_txt;
        replacement += content.empty() ? std::string{} : (use_indent + content);
    }
    if (le > lc) replacement += source.substr(lc, le - lc);
    std::string next_src = source;
    next_src.replace(ls, le - ls, replacement);
    const int delta = static_cast<int>(pasted_lines.size()) - 1;
    const int target_row = pasted_has_decl ? row : (row + std::max(0, delta));
    return apply_rebuilt_source(self, editor, next_src, target_row, 0, pasted_has_decl ? 0 : -1,
                                false, !pasted_has_decl, idx + 1, delta);
}

bool copy_selection_action(alg_widget self, CodeEditor& editor, bool edit_mode) {
    if (edit_mode && editor.input.widget && !has_row_selection(editor)) {
        int32_t s = 0, e = 0;
        algui_edit_box_selection(editor.input.widget, &s, &e);
        if (s != e) {
            algui_edit_box_copy(editor.input.widget);
            return true;
        }
        const char* cur = alg_widget_get_text(editor.input.widget);
        if (cur && cur[0]) {
            algui_edit_box_clipboard_put(editor.input.widget, cur);
            return true;
        }
        return false;
    }
    return copy_selection_to_clipboard(self, editor);
}

bool cut_selection_action(alg_widget self, CodeEditor& editor, bool edit_mode, bool fallback_first_row) {
    if (editor.readonly) return false;
    if (edit_mode && editor.input.widget && !has_row_selection(editor)) {
        int32_t s = 0, e = 0;
        algui_edit_box_selection(editor.input.widget, &s, &e);
        if (s != e) {
            algui_edit_box_cut(editor.input.widget);
            return true;
        }
        if (editor.source_mode && !editor.editing_param && editor.row >= 0 && editor.column == 0 &&
            editor.declarations[static_cast<size_t>(editor.row)].kind == Declaration::None) {
            const int del_row = editor.row;
            finish(self, editor, true, false, false, false);
            set_single_row_range(editor, del_row, del_row);
            const bool copied = copy_selection_to_clipboard(self, editor);
            const bool deleted = delete_selected_ranges(self, editor, editor.selection.ranges);
            return copied || deleted;
        }
        return false;
    }
    if (!editor.source_mode) {
        return !fallback_first_row && copy_selection_to_clipboard(self, editor);
    }
    if (edit_mode || editor.row >= 0 || editor.editing_param) {
        finish(self, editor, true, false, false, false);
    }
    const bool copied = copy_selection_to_clipboard(self, editor);
    bool deleted = false;
    if (has_row_selection(editor)) {
        const auto ranges = editor.selection.ranges;
        deleted = delete_selected_ranges(self, editor, ranges);
    } else {
        const int target = fallback_first_row ? active_or_edit_row(editor) : editor.active_row;
        if (target >= 0) {
            deleted = delete_selected_rows(self, editor, target, target);
        }
    }
    return copied || deleted;
}

bool delete_selection_action(alg_widget self, CodeEditor& editor, bool whole_row_only) {
    if (editor.readonly || !editor.source_mode) return false;
    if (has_row_selection(editor)) {
        if (editor.row >= 0 || editor.editing_param) {
            finish(self, editor, !whole_row_only, false, false, false);
        }
        const auto ranges = editor.selection.ranges;
        return delete_selected_ranges(self, editor, ranges);
    }
    if (editor.row >= 0 && editor.input.widget) {
        if (!whole_row_only) {
            int32_t s = 0, e = 0;
            algui_edit_box_selection(editor.input.widget, &s, &e);
            if (s != e) {
                algui_edit_box_insert_text(editor.input.widget, "");
                return true;
            }
        }
        const int del_row = editor.row;
        finish(self, editor, false, false, false, false);
        return delete_selected_rows(self, editor, del_row, del_row);
    }
    const int target = whole_row_only ? active_or_edit_row(editor) : editor.active_row;
    if (target >= 0) {
        return delete_selected_rows(self, editor, target, target);
    }
    return false;
}

} // namespace algui::code_editor
