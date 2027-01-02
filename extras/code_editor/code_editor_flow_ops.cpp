#include "code_editor_flow_internal.h"

#include <iterator>

namespace algui::code_editor {

namespace {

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

} // namespace

bool condition_matches(std::string_view text, std::string_view word) {
    if (word.empty()) return false;
    const auto start = text.find_first_not_of(" \t");
    if (start == std::string_view::npos || text.substr(start, word.size()) != word) return false;
    text.remove_prefix(start + word.size());
    const auto argument = text.find_first_not_of(" \t");
    return argument == std::string_view::npos || text[argument] == '(' ||
           text.substr(argument, std::string_view("（").size()) == "（";
}

std::string default_paired_branch_statement(const SourceBlock& rule, std::string_view typed_branch) {
    const std::string_view trimmed = trim_source(typed_branch);
    std::string raw;
    if (!trimmed.empty()) {
        const std::string_view rest = trimmed.starts_with(rule.branch)
            ? trim_source(trimmed.substr(rule.branch.size()))
            : std::string_view{};
        if (rest.empty() && rule.start == "尝试") {
            raw = rule.branch + " (错误)";
        } else {
            raw = std::string(trimmed);
        }
    } else if (rule.start == "尝试") {
        raw = rule.branch + " (错误)";
    } else {
        raw = rule.branch;
    }
    const std::string fmt = format_easy_statement(raw);
    return fmt.empty() ? raw : fmt;
}

// 构造新建流程块时追加在首行之后的块体、可选回退分支与闭合指令文本。
std::string build_flow_block_insertion(const SourceBlock& rule, std::string_view eol,
                                       std::string_view indent, std::string_view body_indent,
                                       bool is_do_while, std::string_view do_while_cond,
                                       bool add_trailing_eof_indent,
                                       std::string_view paired_branch_stmt) {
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
    } else if (is_paired_branch_block(rule)) {
        insertion.append(eol);
        insertion.append(indent);
        insertion.push_back('.');
        insertion += default_paired_branch_statement(rule, paired_branch_stmt);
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
            plain_repl = code_style_flag(self, "code-auto-format", true)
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
    const bool auto_close = code_style_flag(self, "code-auto-close-pairs", true);
    const bool paired_rule = (rule && is_paired_branch_block(*rule));
    const bool paired_branch_insert = auto_close && paired_rule && typed == SourceRole::Branch &&
        enclosing && enclosing->kind == FlowKind::Switch && enclosing->branches.empty() &&
        find_source_block_at_row(editor, enclosing->first) == rule;
    const bool switch_case_insert = auto_close && enclosing && enclosing->kind == FlowKind::Switch &&
        enclosing->otherwise == row &&
        find_source_block_at_row(editor, enclosing->first) == rule;
    const bool next_case = switch_case_insert || paired_branch_insert;
    const bool make_block = auto_close &&
        rule && (typed == SourceRole::Start || (typed == SourceRole::Branch && !next_case));
    const std::string_view check_cell_text = mid_split ? std::string_view(left_part) : std::string_view(draft);
    if (!make_block && !next_case && invalid_source_cell(editor, editor.source_blocks, row, 0, check_cell_text))
        return false;

    std::string spelling(word);
    std::string paired_branch_stmt;
    bool bare_block_added_parens = false;
    if (make_block && paired_rule) {
        if (typed == SourceRole::Branch) {
            paired_branch_stmt = default_paired_branch_statement(*rule, word);
        }
        spelling = rule->start;
    } else if (paired_branch_insert) {
        spelling = default_paired_branch_statement(*rule, word);
    } else {
        if (make_block && typed == SourceRole::Branch) spelling.replace(0, rule->branch.size(), rule->start);
        if ((make_block || next_case) && spelling.find('(') == std::string::npos &&
            spelling.find("（") == std::string::npos) {
            spelling += " ()";
            bare_block_added_parens = true;
        }
    }
    // 整行回车时自动按易语言规范格式化；行中折行拆分时保持左右两段原文无损拆分
    std::string committed_draft = make_block || next_case ? spelling : (mid_split ? left_part : draft);
    if (!mid_split && !committed_draft.empty() && code_style_flag(self, "code-auto-format", true)) {
        const std::string fmt = format_easy_statement(committed_draft);
        if (!fmt.empty()) committed_draft = fmt;
    }
    if (switch_case_insert) {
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
    bool need_try_blank = false;
    if (next_case) {
        const auto opener = std::find_if(editor.source_lines.begin(), it,
            [&](const SourceLine& line) { return line.row == enclosing->first; });
        if (opener == it) return false;
        const size_t opener_idx = static_cast<size_t>(opener - editor.source_lines.begin());
        need_try_blank = paired_branch_insert && (opener_idx + 1u == index);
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
        insertion = build_flow_block_insertion(*rule, eol, indent, body_indent, false, {}, false,
                                               paired_branch_stmt);
    } else {
        insertion = before ? indent + eol : (eol + body_indent + (mid_split ? tail_part : std::string{}));
        if (!before && lf == source.npos && body_indent.empty() && (!mid_split || tail_part.empty())) {
            insertion += eol; // 末尾空行需要自带换行符
        }
    }
    source.insert(insert_at, insertion);
    if (need_try_blank) {
        source.insert(offset, body_indent + eol);
    }

    SourceDocument parsed;
    int32_t error_line = 0;
    if (!parse_code_source(source, parsed, error_line, editor.source_blocks)) return false;
    const size_t effective_index = index + (need_try_blank ? 1u : 0u);
    const int target = bare_block_added_parens ? parsed.source_lines[effective_index].row
                                               : parsed.source_lines[effective_index + 1].row;
    if (target < 0) return false;

    // 保留已有语句的单元格装饰、行标记与折叠状态。
    const size_t added = parsed.source_lines.size() - editor.source_lines.size();
    std::vector<int> moved(editor.rows.size(), -1);
    for (size_t i = 0; i < editor.source_lines.size(); ++i) {
        const int from = editor.source_lines[i].row;
        const size_t shift = (i > index || (i == index && before))
            ? added
            : ((i == index && need_try_blank) ? 1u : 0u);
        const int to = parsed.source_lines[i + shift].row;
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

} // namespace algui::code_editor
