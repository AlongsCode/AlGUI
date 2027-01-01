#include "code_editor_internal.h"

#include "../shared/surface_color.h"
#include "../shared/utf8.h"

#include <cmath>

namespace algui::code_editor {

ResolvedEditorTheme resolve_editor_theme(alg_widget self, const CodeEditor& editor) {
    ResolvedEditorTheme t;
    const auto color = [self](const char* key, alg_color fallback) {
        return alg_widget_style_color(self, key, fallback, ALG_STATE_NORMAL);
    };
    const auto flag = [self](const char* key, bool fallback) {
        return alg_widget_style_number(self, key, fallback ? 1.0f : 0.0f, ALG_STYLE_ANY_STATE) != 0.0f;
    };

    t.bg = color(ALG_STYLE_BACKGROUND, {255, 255, 255, 255});
    t.dark = algui::extras::is_dark_surface(t.bg);
    t.text_ink = color(ALG_STYLE_TEXT_COLOR, {28, 38, 56, 255});
    t.ink_dark = algui::extras::color_luma(t.text_ink) > 140;
    t.input_ink = color(ALG_STYLE_TEXT_COLOR,
                        t.dark ? alg_color{228, 228, 228, 255} : alg_color{30, 30, 36, 255});

    constexpr alg_color kClassicNavy{0, 0, 128, 255};
    constexpr alg_color kClassicMaroon{128, 0, 0, 255};
    const alg_color fn_raw = color(ALGUI_CODE_FUNCTION_COLOR, {});
    t.classic_easy_light = !t.dark &&
        editor.palette.custom_bracket_palette && editor.palette.bracket_colors.size() == 1u &&
        same_color_rgba(editor.palette.bracket_colors[0], kClassicNavy) &&
        same_color_rgba(fn_raw, kClassicMaroon);

    t.flag_ink = (!t.dark && same_color_rgba(fn_raw, kClassicMaroon))
        ? kClassicMaroon
        : color(ALG_STYLE_TEXT_COLOR, {80, 90, 70, 255});

    const auto gray = static_cast<uint8_t>(algui::extras::color_luma(t.text_ink));
    t.inactive_ink = color(ALGUI_CODE_INACTIVE_COLOR,
                           {gray, gray, gray, static_cast<uint8_t>(t.text_ink.a * 3 / 5)});

    t.selection_color = color(ALGUI_CODE_SELECTION_COLOR,
                              t.dark ? alg_color{38, 79, 120, 185} : alg_color{173, 214, 255, 160});
    t.range_selection_color = color(ALGUI_CODE_SELECTION_COLOR,
                                    t.dark ? alg_color{38, 79, 120, 185} : alg_color{173, 214, 255, 165});
    t.decl_selection_color = color(ALGUI_CODE_SELECTION_COLOR,
                                   t.dark ? alg_color{38, 79, 120, 200} : alg_color{173, 214, 255, 195});
    t.active_row_color = color(ALGUI_CODE_ACTIVE_ROW_COLOR,
                               t.dark ? alg_color{40, 40, 42, 255} : alg_color{238, 243, 250, 255});
    t.active_row_border = color(ALGUI_CODE_ACTIVE_ROW_BORDER_COLOR,
                                t.dark ? alg_color{56, 56, 61, 255} : alg_color{212, 224, 240, 255});
    t.header_override = color(ALGUI_CODE_HEADER_COLOR, {});
    t.header_text_color = color(ALGUI_CODE_HEADER_TEXT_COLOR,
                                t.dark ? alg_color{150, 150, 150, 255} : alg_color{32, 32, 32, 255});
    t.rule_color = color(ALGUI_CODE_RULE_COLOR,
                         t.dark ? alg_color{60, 60, 60, 255} : alg_color{136, 136, 136, 255});
    t.gutter_color = color(ALGUI_CODE_GUTTER_COLOR,
                           t.dark ? alg_color{51, 51, 51, 255} : alg_color{236, 236, 236, 255});
    t.line_number_color = color(ALGUI_CODE_LINE_NUMBER_COLOR,
                                t.dark ? alg_color{112, 166, 210, 255} : alg_color{0, 133, 196, 255});
    t.scrollbar_color = color(ALGUI_STYLE_SCROLLBAR_COLOR, {144, 144, 144, 255});

    // 语句语法色
    t.keyword = color(ALGUI_CODE_KEYWORD_COLOR, {38, 75, 180, 255});
    t.function = color(ALGUI_CODE_FUNCTION_COLOR, {131, 56, 145, 255});
    t.string_lit = color(ALGUI_CODE_STRING_COLOR, {158, 64, 39, 255});
    t.number_lit = color(ALGUI_CODE_NUMBER_COLOR, {26, 108, 117, 255});
    t.comment = color(ALGUI_CODE_COMMENT_COLOR, {71, 109, 67, 255});
    t.constant = color(ALGUI_CODE_CONSTANT_COLOR,
                       t.dark ? alg_color{197, 134, 192, 255} : alg_color{136, 23, 152, 255});
    t.macro = color(ALGUI_CODE_MACRO_COLOR,
                    t.dark ? alg_color{210, 140, 232, 255} : alg_color{136, 23, 152, 255});
    t.local_var = color(ALGUI_CODE_VARIABLE_COLOR, {180, 85, 0, 255});
    t.param_var = color(ALGUI_CODE_PARAMETER_COLOR, t.local_var);
    t.member_var = color(ALGUI_CODE_MEMBER_COLOR, t.local_var);
    t.global_var = color(ALGUI_CODE_GLOBAL_COLOR, t.local_var);

    // 声明表单元格着色（沿用正文亮度判定）
    t.decl_string = color(ALGUI_CODE_STRING_COLOR,
                          t.ink_dark ? alg_color{206, 145, 120, 255} : alg_color{163, 21, 21, 255});
    t.decl_dll_span = (!t.ink_dark && same_color_rgba(fn_raw, kClassicMaroon))
        ? kClassicMaroon
        : color(ALGUI_CODE_STRING_COLOR,
                t.ink_dark ? alg_color{206, 145, 120, 255} : alg_color{128, 0, 0, 255});
    t.decl_constant = color(ALGUI_CODE_CONSTANT_COLOR,
                            t.ink_dark ? alg_color{197, 134, 192, 255} : alg_color{136, 23, 152, 255});
    t.decl_keyword = color(ALGUI_CODE_KEYWORD_COLOR,
                           t.ink_dark ? alg_color{86, 156, 214, 255} : alg_color{0, 0, 220, 255});
    t.decl_number = color(ALGUI_CODE_NUMBER_COLOR,
                          t.ink_dark ? alg_color{181, 206, 168, 255} : alg_color{128, 0, 0, 255});
    const alg_color decl_fn_raw = color(ALGUI_CODE_FUNCTION_COLOR,
                                        t.ink_dark ? alg_color{220, 220, 170, 255} : kClassicNavy);
    t.decl_function = (!t.ink_dark && same_color_rgba(decl_fn_raw, kClassicMaroon)) ? kClassicNavy : decl_fn_raw;
    t.decl_type = color(ALGUI_CODE_TYPE_COLOR,
                        t.ink_dark ? alg_color{78, 201, 176, 255} : alg_color{0, 0, 192, 255});
    t.decl_comment = color(ALGUI_CODE_COMMENT_COLOR,
                           t.ink_dark ? alg_color{87, 166, 74, 255} : alg_color{0, 128, 0, 255});
    t.decl_local_var = color(ALGUI_CODE_VARIABLE_COLOR, t.text_ink);
    t.decl_param_var = color(ALGUI_CODE_PARAMETER_COLOR, t.decl_local_var);
    t.decl_member_var = color(ALGUI_CODE_MEMBER_COLOR, t.decl_local_var);
    t.decl_global_var = color(ALGUI_CODE_GLOBAL_COLOR, t.decl_local_var);

    // 参数展开子表配色
    t.param_header_ink = color(ALGUI_CODE_HEADER_TEXT_COLOR,
                               t.dark ? alg_color{176, 178, 188, 255} : alg_color{74, 82, 100, 255});
    const alg_color param_var_base = color(ALGUI_CODE_VARIABLE_COLOR,
                                           t.dark ? alg_color{156, 220, 254, 255} : alg_color{0, 56, 148, 255});
    t.param_name_ink = color(ALGUI_CODE_PARAMETER_COLOR, param_var_base);
    t.param_type_ink = color(ALGUI_CODE_TYPE_COLOR,
                             t.dark ? alg_color{78, 201, 176, 255} : alg_color{38, 127, 153, 255});
    t.param_remark_ink = color(ALGUI_CODE_COMMENT_COLOR,
                               t.dark ? alg_color{134, 174, 122, 255} : alg_color{74, 114, 74, 255});

    // 每帧布尔样式开关
    t.show_grid = flag(ALGUI_STYLE_CODE_SHOW_GRID, false);
    t.show_gutter_marks = flag(ALGUI_STYLE_CODE_SHOW_GUTTER_MARKS, false);
    t.show_line_numbers = flag(ALGUI_STYLE_CODE_SHOW_LINE_NUMBERS, false);
    t.show_block_lines = flag("code-show-block-lines", true);
    t.dotted_branch_lines = flag("code-dotted-branch-lines", true);
    t.show_argument_lines = flag("code-show-argument-lines", true);
    t.show_argument_names = flag("code-show-argument-names", true);
    t.param_expand_simple =
        (alg_widget_style_number(self, ALGUI_CODE_PARAM_EXPAND_STYLE, 0.0f, ALG_STYLE_ANY_STATE) < 0.5f);
    return t;
}

alg_color decl_header_fill(const ResolvedEditorTheme& theme, Declaration eff_kind) {
    if (dll_span_row(eff_kind)) {
        return theme.dark ? alg_color{37, 37, 38, 255} : alg_color{230, 237, 228, 255};
    }
    if (assembly_row(eff_kind) || eff_kind == Declaration::AssemblyVar ||
        eff_kind == Declaration::Global || eff_kind == Declaration::DataType ||
        eff_kind == Declaration::Constant || eff_kind == Declaration::Resource) {
        return theme.dark ? alg_color{37, 37, 38, 255} : alg_color{236, 236, 236, 255};
    }
    if (eff_kind == Declaration::Local && !theme.dark) {
        return alg_color{217, 227, 240, 255};
    }
    return theme.dark ? theme.bg : alg_color{230, 237, 228, 255};
}

alg_color literal_value_color(const ResolvedEditorTheme& theme, std::string_view text, bool attr_value) {
    const auto v = trim_source(text);
    if (!attr_value && v.size() >= 2 && v.front() == '<' && v.back() == '>') {
        return theme.ink_dark ? alg_color{78, 201, 176, 255} : alg_color{0, 128, 128, 255};
    }
    if (v == "真" || v == "假") {
        return theme.decl_keyword;
    }
    if (!v.empty() && ((v.front() >= '0' && v.front() <= '9') || v.front() == '-' ||
                       (!attr_value && v.front() == '['))) {
        return theme.decl_number;
    }
    if (attr_value || (!v.empty() && (v.front() == '"' || v.starts_with("“")))) {
        return theme.decl_string;
    }
    return theme.text_ink;
}

void sync_input_style(alg_widget self, CodeEditor& editor, bool transparent_text) {
    if (!editor.input.widget) return;
    const ResolvedEditorTheme theme = resolve_editor_theme(self, editor);
    const bool hide_caret = editor.drag.cross_row ||
                            (editor.drag.mode == DragMode::Cell && editor.drag.crossed_row);
    const alg_color want_text = (transparent_text || hide_caret) ? alg_color{0, 0, 0, 0} : theme.input_ink;
    const alg_color want_caret = hide_caret ? alg_color{0, 0, 0, 0} : theme.input_ink;
    const alg_color want_sel = (transparent_text || hide_caret) ? alg_color{0, 0, 0, 0} : theme.selection_color;

    if (!same_color_rgba(editor.input.text_color, want_text)) {
        alg_widget_set_style_color_all(editor.input.widget, ALG_STYLE_TEXT_COLOR, want_text);
        editor.input.text_color = want_text;
    }
    if (!same_color_rgba(editor.input.caret_color, want_caret)) {
        alg_widget_set_style_color_all(editor.input.widget, ALGUI_STYLE_CARET_COLOR, want_caret);
        editor.input.caret_color = want_caret;
    }
    if (!same_color_rgba(editor.input.selection_color, want_sel)) {
        alg_widget_set_style_color_all(editor.input.widget, ALGUI_STYLE_SELECTION_COLOR, want_sel);
        alg_widget_set_style_color_all(editor.input.widget, ALGUI_STYLE_SELECTION_BLURRED_COLOR, want_sel);
        editor.input.selection_color = want_sel;
    }
    const char* fam_c = alg_widget_style_string(self, ALG_STYLE_FONT_FAMILY, nullptr, ALG_STYLE_ANY_STATE);
    const std::string fam = fam_c ? fam_c : "";
    if (!fam.empty() && fam != editor.input.font_family) {
        alg_widget_set_font_family(editor.input.widget, fam.c_str());
        editor.input.font_family = fam;
    }
    const float sz = alg_widget_style_number(self, ALG_STYLE_FONT_SIZE, 0.0f, ALG_STYLE_ANY_STATE);
    if (sz > 0.0f && std::abs(sz - editor.input.font_size) > 0.01f) {
        alg_widget_set_font_size(editor.input.widget, sz);
        editor.input.font_size = sz;
    }
}

bool is_easy_ident_cp(uint32_t cp) {
    return (cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') ||
           (cp >= 'a' && cp <= 'z') || cp == '_' ||
           (cp >= 0x80 && cp != 0x3000 && !(cp >= 0x3001 && cp <= 0x303f) &&
            !(cp >= 0xff00 && cp <= 0xff65) &&
            cp != 0x00d7 && cp != 0x00f7 && cp != 0x2260 && cp != 0x2264 && cp != 0x2265 &&
            cp != 0x2018 && cp != 0x2019 && cp != 0x201c && cp != 0x201d);
}

size_t skip_easy_string(std::string_view text, size_t after_open, uint32_t open_cp, size_t limit) {
    const uint32_t closing = (open_cp == 0x201cu) ? 0x201du : open_cp;
    const size_t bound = std::min(limit, text.size());
    size_t j = after_open;
    while (j < bound) {
        const uint32_t c2 = decode_codepoint(text, j);
        j = next_codepoint(text, j);
        if (c2 == closing) break;
    }
    return j;
}

bool is_date_literal_inner(std::string_view inner) noexcept {
    return inner.find("年") != std::string_view::npos ||
           inner.find("月") != std::string_view::npos ||
           inner.find("日") != std::string_view::npos ||
           inner.find("时") != std::string_view::npos;
}

bool is_comment_start(std::string_view text, size_t pos, uint32_t cp) noexcept {
    return (pos + 1 < text.size() && text[pos] == '/' && text[pos + 1] == '/') ||
           cp == '\'' || cp == 0x2018u || cp == 0x2019u;
}

bool editing_subprogram_name(const CodeEditor& editor) {
    return editor.source_mode && editor.row >= 0 && editor.column == col_index(SubCol::Name) &&
           editor.declarations[static_cast<size_t>(editor.row)].kind == Declaration::Sub;
}

bool declared_call(const CodeEditor& editor, const std::string& word, std::string_view line,
                   size_t start, size_t end) {
    if (!editor.source_mode) return false;
    auto next = line.substr(end);
    while (!next.empty()) {
        if (next.front() == ' ' || next.front() == '\t') next.remove_prefix(1);
        else if (next.starts_with("　")) next.remove_prefix(std::string_view("　").size());
        else break;
    }
    if (!next.starts_with('(') && !next.starts_with("（")) return false;
    auto prefix = line.substr(0, start);
    while (!prefix.empty()) {
        if (prefix.back() == ' ' || prefix.back() == '\t') prefix.remove_suffix(1);
        else if (prefix.ends_with("　")) prefix.remove_suffix(std::string_view("　").size());
        else break;
    }
    if (prefix.ends_with('.') || prefix.ends_with("．")) return false;

    const auto found = editor.declared_functions.find(word);
    if (editing_subprogram_name(editor)) {
        if (word == trim_source(alg_widget_get_text(editor.input.widget))) return true;
        // The edited declaration temporarily contributes its draft name. Other
        // declarations with the same original spelling still match that name.
        if (word == trim_source(editor.rows[static_cast<size_t>(editor.row)][0].text))
            return found != editor.declared_functions.end() && found->second > 1;
    }
    return found != editor.declared_functions.end();
}

Declaration variable_kind(const CodeEditor& editor, int scope, const std::string& word) {
    if (scope >= 0) {
        const auto& locals = editor.local_names[static_cast<size_t>(scope)];
        if (auto it = locals.find(word); it != locals.end()) return it->second;
    }
    if (auto it = editor.global_names.find(word); it != editor.global_names.end()) return it->second;
    return editor.project_globals.count(word) ? Declaration::Global : Declaration::None;
}

alg_color variable_color(const ResolvedEditorTheme& theme, Declaration kind, bool for_decl) {
    switch (kind) {
        case Declaration::Param:
        case Declaration::DllParam:
            return for_decl ? theme.decl_param_var : theme.param_var;
        case Declaration::Member:
        case Declaration::AssemblyVar:
            return for_decl ? theme.decl_member_var : theme.member_var;
        case Declaration::Global:
            return for_decl ? theme.decl_global_var : theme.global_var;
        case Declaration::Local:
            return for_decl ? theme.decl_local_var : theme.local_var;
        default:
            return for_decl ? theme.text_ink : theme.local_var;
    }
}

namespace {

bool match_scope_sep(std::string_view text, size_t pos, size_t& after_sep) noexcept {
    if (pos >= text.size()) return false;
    const uint32_t c1 = decode_codepoint(text, pos);
    if (c1 != ':' && c1 != 0xff1au) return false;
    const size_t n1 = next_codepoint(text, pos);
    if (n1 >= text.size()) return false;
    const uint32_t c2 = decode_codepoint(text, n1);
    if (c2 != ':' && c2 != 0xff1au) return false;
    after_sep = next_codepoint(text, n1);
    return true;
}

bool is_cond_macro_cp(uint32_t cp) noexcept {
    if (!is_easy_ident_cp(cp)) return false;
    // 条件编译表达式中 “且”、“或”、“非” 是独立逻辑运算符，不并入宏名。
    return cp != 0x4e14u && cp != 0x6216u && cp != 0x975eu;
}

} // namespace

std::string fold_ascii_lower(std::string_view text) {
    std::string out(text);
    for (char& ch : out) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return out;
}

bool is_condition_attr_value_cell(const CodeEditor& editor, int row, Declaration kind, int col) {
    if (kind == Declaration::None || row < 0 || static_cast<size_t>(row) >= editor.rows.size()) return false;
    const Declaration host_k = (static_cast<size_t>(row) < editor.declarations.size())
        ? editor.declarations[static_cast<size_t>(row)].host_kind : Declaration::None;
    const Declaration eff_kind = decl_effective_kind(kind, host_k);
    const int attr_nc = decl_attr_name_cell(eff_kind);
    const int attr_vc = decl_attr_value_cell(eff_kind);
    if (attr_nc < 0 || col != attr_vc) return false;
    const auto* name_cell = cell_at(editor, row, attr_nc);
    if (!name_cell) return false;
    std::string_view an = trim_source(name_cell->text);
    if (an.starts_with('@')) an.remove_prefix(1);
    else if (an.starts_with("\xef\xbc\xa0")) an.remove_prefix(3); // 全角 ＠
    return an == "启用条件" || fold_ascii_lower(an) == "cfg";
}

std::vector<Span> syntax_condition_expr(const ResolvedEditorTheme& theme, const CodeEditor& editor,
                                        std::string_view text, bool for_decl) {
    std::vector<Span> result;
    size_t depth = 0;
    const auto bracket_color_at = [&](size_t d) -> alg_color {
        if (editor.palette.custom_bracket_palette && !editor.palette.bracket_colors.empty()) {
            return editor.palette.bracket_colors[d % editor.palette.bracket_colors.size()];
        }
        return theme.dark ? kBracketColorsDark[d % std::size(kBracketColorsDark)]
                          : kBracketColors[d % std::size(kBracketColors)];
    };
    constexpr alg_color kClassicNavy{0, 0, 128, 255};
    const alg_color kw_ink = theme.classic_easy_light ? kClassicNavy
                                                      : (for_decl ? theme.decl_keyword : theme.keyword);
    const alg_color cmt_ink = for_decl ? theme.decl_comment : theme.comment;
    for (size_t i = 0; i < text.size();) {
        const size_t start = i;
        const uint32_t cp = decode_codepoint(text, i);
        i = next_codepoint(text, i);
        if (cp == ' ' || cp == '\t' || cp == 0x3000) continue;
        if (is_comment_start(text, start, cp)) {
            result.push_back({start, text.size(), cmt_ink});
            break;
        }
        const bool opening = cp == '(' || cp == 0xff08;
        const bool closing = cp == ')' || cp == 0xff09;
        if (opening || closing) {
            if (closing && depth > 0) --depth;
            result.push_back({start, i, bracket_color_at(depth)});
            if (opening) ++depth;
        } else if (cp == 0x4e14u || cp == 0x6216u || cp == 0x975eu) {
            result.push_back({start, i, kw_ink});
        } else if (is_cond_macro_cp(cp)) {
            while (i < text.size() && is_cond_macro_cp(decode_codepoint(text, i))) {
                i = next_codepoint(text, i);
            }
            const std::string_view word = text.substr(start, i - start);
            if (word == "真" || word == "假") {
                result.push_back({start, i, kw_ink});
            } else if (!editor.defined_macros.empty() &&
                       editor.defined_macros.count(fold_ascii_lower(word))) {
                result.push_back({start, i, theme.macro});
            }
        } else if (theme.classic_easy_light &&
                   (cp == '=' || cp == '!' || cp == '<' || cp == '>' ||
                    cp == 0xff1d || cp == 0x2260)) {
            result.push_back({start, i, kClassicNavy});
        }
    }
    return result;
}

std::vector<Span> syntax(const ResolvedEditorTheme& theme, const CodeEditor& editor,
                         int row, std::string_view text) {
    // 条件编译指令行：条件判断 / 条件判断开始 (...) 内按条件宏表达式高亮，避免误染成变量或数字。
    {
        size_t lead = 0;
        while (lead < text.size() && (text[lead] == ' ' || text[lead] == '\t')) ++lead;
        const std::string_view rest = text.substr(lead);
        size_t cond_kw_len = 0;
        if (rest.starts_with("条件判断开始")) cond_kw_len = std::string_view("条件判断开始").size();
        else if (rest.starts_with("条件判断")) cond_kw_len = std::string_view("条件判断").size();
        if (cond_kw_len > 0) {
            const size_t after_kw = lead + cond_kw_len;
            size_t after_sp = after_kw;
            while (after_sp < text.size()) {
                if (text[after_sp] == ' ' || text[after_sp] == '\t') ++after_sp;
                else if (text.substr(after_sp).starts_with("　")) after_sp += 3;
                else break;
            }
            if (after_sp < text.size() &&
                (text[after_sp] == '(' || text.substr(after_sp).starts_with("（"))) {
                std::vector<Span> out;
                out.push_back({lead, after_kw, theme.keyword});
                auto tail = syntax_condition_expr(theme, editor, text.substr(after_sp), false);
                out.reserve(out.size() + tail.size());
                for (auto& sp : tail) {
                    sp.first += after_sp;
                    sp.last += after_sp;
                    out.push_back(sp);
                }
                return out;
            }
        }
    }
    std::vector<Span> result;
    size_t depth = 0;
    bool after_dot = false;
    bool after_scope = false;
    bool after_value = false;
    const auto bracket_color_at = [&](size_t d) -> alg_color {
        if (editor.palette.custom_bracket_palette && !editor.palette.bracket_colors.empty()) {
            return editor.palette.bracket_colors[d % editor.palette.bracket_colors.size()];
        }
        return theme.dark ? kBracketColorsDark[d % std::size(kBracketColorsDark)]
                          : kBracketColors[d % std::size(kBracketColors)];
    };
    constexpr alg_color kClassicNavy{0, 0, 128, 255};
    for (size_t i = 0; i < text.size();) {
        const size_t start = i;
        const uint32_t cp = decode_codepoint(text, i);
        i = next_codepoint(text, i);
        if (cp == ' ' || cp == '\t' || cp == 0x3000) continue;
        // Easy Language remarks (', ‘, ’) and // line comments run to end of line.
        if (is_comment_start(text, start, cp)) {
            result.push_back({start, text.size(), theme.comment});
            break;
        }
        if (cp == '"' || cp == 0x201c) {
            i = skip_easy_string(text, i, cp, text.size());
            result.push_back({start, i, theme.string_lit});
            after_dot = false;
            after_scope = false;
            after_value = true;
            continue;
        }
        // #常量名 / #前缀::常量名 / #枚举.成员 / #前缀::枚举.成员
        if (cp == '#' && i < text.size() && is_easy_ident_cp(decode_codepoint(text, i))) {
            while (i < text.size() && is_easy_ident_cp(decode_codepoint(text, i))) i = next_codepoint(text, i);
            size_t after_sep = 0;
            while (match_scope_sep(text, i, after_sep) && after_sep < text.size() &&
                   is_easy_ident_cp(decode_codepoint(text, after_sep))) {
                i = after_sep;
                while (i < text.size() && is_easy_ident_cp(decode_codepoint(text, i))) i = next_codepoint(text, i);
            }
            if (i < text.size()) {
                const uint32_t dot_cp = decode_codepoint(text, i);
                if (dot_cp == '.' || dot_cp == 0xff0e) {
                    const size_t after_d = next_codepoint(text, i);
                    if (after_d < text.size() && is_easy_ident_cp(decode_codepoint(text, after_d))) {
                        i = after_d;
                        while (i < text.size() && is_easy_ident_cp(decode_codepoint(text, i))) i = next_codepoint(text, i);
                    }
                }
            }
            result.push_back({start, i, theme.constant});
            after_dot = false;
            after_scope = false;
            after_value = true;
            continue;
        }
        // &子程序 / &前缀::子程序（排除逻辑运算符 &&）
        if (cp == '&' && i < text.size() && is_easy_ident_cp(decode_codepoint(text, i))) {
            while (i < text.size() && is_easy_ident_cp(decode_codepoint(text, i))) i = next_codepoint(text, i);
            size_t after_sep = 0;
            while (match_scope_sep(text, i, after_sep) && after_sep < text.size() &&
                   is_easy_ident_cp(decode_codepoint(text, after_sep))) {
                i = after_sep;
                while (i < text.size() && is_easy_ident_cp(decode_codepoint(text, i))) i = next_codepoint(text, i);
            }
            result.push_back({start, i, theme.function});
            after_dot = false;
            after_scope = false;
            after_value = true;
            continue;
        }
        // Date/time literal [2026年12月4日] when not following an identifier/subscript.
        if (cp == '[' && !after_value) {
            const size_t close = text.find(']', i);
            if (close != std::string_view::npos && is_date_literal_inner(text.substr(i, close - i))) {
                i = close + 1;
                result.push_back({start, i, theme.classic_easy_light ? kClassicNavy : theme.number_lit});
                after_dot = false;
                after_scope = false;
                after_value = true;
                continue;
            }
        }
        if (cp == '.' || cp == 0xff0e) {
            after_dot = true;
            after_scope = false;
            after_value = false;
            continue;
        }
        if (size_t after_sep = 0; match_scope_sep(text, start, after_sep)) {
            i = after_sep;
            after_dot = false;
            after_scope = true;
            after_value = false;
            continue;
        }
        const bool opening = cp == '(' || cp == '[' || cp == '{' || cp == 0xff08;
        const bool closing = cp == ')' || cp == ']' || cp == '}' || cp == 0xff09;
        if (opening || closing) {
            if (closing && depth > 0) --depth;
            result.push_back({start, i, bracket_color_at(depth)});
            if (opening) ++depth;
            after_dot = false;
            after_scope = false;
            after_value = closing;
        } else if (is_easy_ident_cp(cp)) {
            while (i < text.size() && is_easy_ident_cp(decode_codepoint(text, i))) i = next_codepoint(text, i);
            const std::string word(text.substr(start, i - start));
            const int scope = (editor.source_mode && row >= 0 &&
                               static_cast<size_t>(row) < editor.row_scopes.size())
                ? editor.row_scopes[static_cast<size_t>(row)] : -1;
            auto look = text.substr(i);
            while (!look.empty()) {
                if (look.front() == ' ' || look.front() == '\t') look.remove_prefix(1);
                else if (look.starts_with("　")) look.remove_prefix(std::string_view("　").size());
                else break;
            }
            const bool is_call = look.starts_with('(') || look.starts_with("（");
            size_t after_sep = 0;
            const bool before_scope = !(cp >= '0' && cp <= '9') &&
                match_scope_sep(text, i, after_sep) && after_sep < text.size() &&
                is_easy_ident_cp(decode_codepoint(text, after_sep));
            if (after_dot) {
                if (!is_call) {
                    result.push_back({start, i, variable_color(theme, Declaration::Member, false)});
                } else {
                    result.push_back({start, i, theme.function});
                }
            } else if (before_scope) {
                // 作用域限定前缀（程序集/模块/支持库名），保持正文色不误染为局部变量或关键字。
            } else if (after_scope) {
                if (is_call) {
                    result.push_back({start, i, theme.function});
                } else {
                    result.push_back({start, i, variable_color(theme, Declaration::Global, false)});
                }
            } else if (editor.source_mode && row >= 0 &&
                       static_cast<size_t>(row) < editor.declarations.size() &&
                       start == 0 && editor.declarations[static_cast<size_t>(row)].directive) {
                if (word == "尝试" || word == "出错") {
                    result.push_back({start, i,
                        theme.dark ? alg_color{232, 168, 78, 255} : alg_color{196, 110, 0, 255}});
                } else if (word == "并发") {
                    result.push_back({start, i,
                        theme.dark ? alg_color{197, 134, 192, 255} : alg_color{175, 0, 219, 255}});
                } else {
                    result.push_back({start, i, theme.keyword});
                }
            } else if (word == "异步") {
                result.push_back({start, i,
                    theme.dark ? alg_color{197, 134, 192, 255} : alg_color{175, 0, 219, 255}});
            } else if (word == "返回错误") {
                result.push_back({start, i,
                    theme.dark ? alg_color{232, 168, 78, 255} : alg_color{196, 110, 0, 255}});
            } else if (word == "真" || word == "假" || word == "且" || word == "或" || word == "非") {
                result.push_back({start, i, theme.classic_easy_light ? kClassicNavy : theme.keyword});
            } else if (declared_call(editor, word, text, start, i)) {
                result.push_back({start, i, theme.function});
            } else if (auto kind = variable_kind(editor, scope, word); kind != Declaration::None) {
                result.push_back({start, i, variable_color(theme, kind, false)});
            } else if (editor.keywords.count(word)) {
                result.push_back({start, i, theme.keyword});
            } else if (editor.functions.count(word)) {
                result.push_back({start, i, theme.function});
            } else if (cp >= '0' && cp <= '9') {
                result.push_back({start, i, theme.number_lit});
            }
            after_dot = false;
            after_scope = false;
            after_value = true;
        } else {
            if (theme.classic_easy_light &&
                (cp == '=' || cp == '+' || cp == '-' || cp == '*' || cp == '/' || cp == '\\' ||
                 cp == '%' || cp == '<' || cp == '>' || cp == ',' || cp == 0xFF0C ||
                 cp == 0xFF1D || cp == 0xFF0B || cp == 0xFF0D || cp == 0x00D7 || cp == 0x00F7 ||
                 cp == 0xFF1E || cp == 0xFF1C || cp == 0x2265 || cp == 0x2264 || cp == 0x2260)) {
                result.push_back({start, i, kClassicNavy});
            }
            after_dot = false;
            after_scope = false;
            after_value = false;
        }
    }
    return result;
}

// 回车或失焦时格式化语句，保留字符串、日期时间常量和注释。
// = -> ＝, + -> ＋, 二元 - -> － (保留一元负号 -5), * -> ×, / -> ÷,
// > -> ＞, < -> ＜, >= -> ≥, <= -> ≤, <>/!= -> ≠,
// 全角括号/逗号/点号规整、命令后空格 信息框 (...)、数组下标空格 数组 [索引]、逗号后单空格。
std::string format_easy_statement(std::string_view raw) {
    const std::string_view trimmed = trim_source(raw);
    if (trimmed.empty()) return {};
    if (trimmed.starts_with("'") || trimmed.starts_with("//") ||
        trimmed.starts_with("‘") || trimmed.starts_with("’")) {
        return std::string(trimmed);
    }

    enum class PrevTok { None, Value, Ident, Op, Open, Comma, Dot, UnaryKw };
    std::string out;
    out.reserve(trimmed.size() + 16);
    std::string_view comment;
    PrevTok prev = PrevTok::None;

    const auto strip_trailing_space = [&]() {
        while (!out.empty() && out.back() == ' ') out.pop_back();
    };
    const auto ensure_space = [&]() {
        if (!out.empty() && out.back() != ' ' && out.back() != '(' && out.back() != '[' && out.back() != '.') {
            out.push_back(' ');
        }
    };
    const auto emit_binary_op = [&](const char* op_utf8) {
        strip_trailing_space();
        if (!out.empty()) out.push_back(' ');
        out += op_utf8;
        out.push_back(' ');
        prev = PrevTok::Op;
    };

    for (size_t i = 0; i < trimmed.size();) {
        const size_t start = i;
        const uint32_t cp = decode_codepoint(trimmed, i);
        const size_t next = next_codepoint(trimmed, i);

        if (cp == ' ' || cp == '\t' || cp == 0x3000) {
            i = next;
            continue;
        }
        // 行尾注释：原样保留
        if (is_comment_start(trimmed, start, cp)) {
            comment = trimmed.substr(start);
            break;
        }
        // 字符串字面量（"..." / “...”）：易语言不使用反斜杠转义，原样保留
        if (cp == '"' || cp == 0x201c) {
            const size_t j = skip_easy_string(trimmed, next, cp, trimmed.size());
            if (prev == PrevTok::Value || prev == PrevTok::Ident || prev == PrevTok::UnaryKw) ensure_space();
            out.append(trimmed.data() + start, j - start);
            prev = PrevTok::Value;
            i = j;
            continue;
        }
        // 日期时间常量 [2026年12月4日]（含全角 【...】/［...］ 归一化为 [...]）
        if ((cp == '[' || cp == 0x3010 || cp == 0xff3b) && prev != PrevTok::Value && prev != PrevTok::Ident) {
            const std::string_view close_tok = (cp == 0x3010) ? "】" : (cp == 0xff3b) ? "］" : "]";
            const size_t close = trimmed.find(close_tok, next);
            if (close != std::string_view::npos) {
                const auto inner = trimmed.substr(next, close - next);
                if (is_date_literal_inner(inner)) {
                    if (prev == PrevTok::UnaryKw) ensure_space();
                    out.push_back('[');
                    out.append(inner.data(), inner.size());
                    out.push_back(']');
                    prev = PrevTok::Value;
                    i = close + close_tok.size();
                    continue;
                }
            }
        }
        // 逻辑运算符 && / ||（放在 &子程序指针 之前，避免把 && 误判为取址）
        const std::string_view rem = trimmed.substr(start);
        if (rem.starts_with("&&")) { emit_binary_op("且"); i = start + 2; continue; }
        if (rem.starts_with("||")) { emit_binary_op("或"); i = start + 2; continue; }
        // #常量 / &子程序指针（支持 #前缀::常量 与 &前缀::子程序，全角 ：： 归一化为 ::）
        if ((cp == '#' || cp == '&') && next < trimmed.size() &&
            is_easy_ident_cp(decode_codepoint(trimmed, next))) {
            size_t j = next;
            while (j < trimmed.size() && is_easy_ident_cp(decode_codepoint(trimmed, j))) {
                j = next_codepoint(trimmed, j);
            }
            std::string tok;
            tok.append(trimmed.data() + start, j - start);
            size_t after_sep = 0;
            while (match_scope_sep(trimmed, j, after_sep) && after_sep < trimmed.size() &&
                   is_easy_ident_cp(decode_codepoint(trimmed, after_sep))) {
                size_t k = after_sep;
                while (k < trimmed.size() && is_easy_ident_cp(decode_codepoint(trimmed, k))) {
                    k = next_codepoint(trimmed, k);
                }
                tok += "::";
                tok.append(trimmed.data() + after_sep, k - after_sep);
                j = k;
            }
            if (prev == PrevTok::Value || prev == PrevTok::Ident || prev == PrevTok::UnaryKw) ensure_space();
            out += tok;
            prev = PrevTok::Value;
            i = j;
            continue;
        }
        // 复合赋值与自增/自减多字符运算符（必须在单字符运算符之前识别，避免被拆成 ＋ ＝ / ＋ ＋）
        auto match_prefix_op = [&](std::initializer_list<std::string_view> lits, const char* canonical, bool is_inc_dec) -> bool {
            for (std::string_view lit : lits) {
                if (rem.starts_with(lit)) {
                    if (is_inc_dec) {
                        if (prev == PrevTok::Ident || prev == PrevTok::Value) {
                            strip_trailing_space();
                            out += canonical;
                            prev = PrevTok::Value;
                        } else {
                            if (prev == PrevTok::UnaryKw) ensure_space();
                            out += canonical;
                            prev = PrevTok::Op;
                        }
                    } else {
                        emit_binary_op(canonical);
                    }
                    i = start + lit.size();
                    return true;
                }
            }
            return false;
        };
        if (match_prefix_op({"+=", "＋＝", "+＝", "＋="}, "+=", false)) continue;
        if (match_prefix_op({"-=", "－＝", "-＝", "－="}, "-=", false)) continue;
        if (match_prefix_op({"*=", "×＝", "＊＝", "*＝", "×=", "＊="}, "*=", false)) continue;
        if (match_prefix_op({"/=", "÷＝", "／＝", "/＝", "÷=", "／="}, "/=", false)) continue;
        if (match_prefix_op({"\\=", "＼＝", "\\＝", "＼="}, "\\=", false)) continue;
        if (match_prefix_op({"%=", "％＝", "%＝", "％="}, "%=", false)) continue;
        if (match_prefix_op({"++", "＋＋", "+＋", "＋+"}, "++", true)) continue;
        if (match_prefix_op({"--", "－－", "-－", "－-"}, "--", true)) continue;

        // 多字符运算符
        if (rem.starts_with("==")) { emit_binary_op("＝"); i = start + 2; continue; }
        if (rem.starts_with("<>") || rem.starts_with("!=")) { emit_binary_op("≠"); i = start + 2; continue; }
        if (rem.starts_with(">=")) { emit_binary_op("≥"); i = start + 2; continue; }
        if (rem.starts_with("<=")) { emit_binary_op("≤"); i = start + 2; continue; }

        // 单字符 / 全角运算符
        if (cp == '=' || cp == 0xff1d) { emit_binary_op("＝"); i = next; continue; }
        if (cp == 0x2260) { emit_binary_op("≠"); i = next; continue; }
        if (cp == 0x2265) { emit_binary_op("≥"); i = next; continue; }
        if (cp == 0x2264) { emit_binary_op("≤"); i = next; continue; }
        if (cp == '>' || cp == 0xff1e) { emit_binary_op("＞"); i = next; continue; }
        if (cp == '<' || cp == 0xff1c) { emit_binary_op("＜"); i = next; continue; }
        if (cp == '+' || cp == 0xff0b) { emit_binary_op("＋"); i = next; continue; }
        if (cp == '*' || cp == 0x00d7) { emit_binary_op("×"); i = next; continue; }
        if (cp == '/' || cp == 0x00f7) { emit_binary_op("÷"); i = next; continue; }
        if (cp == '\\') { emit_binary_op("\\"); i = next; continue; }
        if (cp == '%') { emit_binary_op("%"); i = next; continue; }
        if (cp == '-' || cp == 0xff0d || cp == 0x2212) {
            if (prev == PrevTok::Value || prev == PrevTok::Ident) {
                emit_binary_op("－");
            } else {
                if (prev == PrevTok::UnaryKw) ensure_space();
                out.push_back('-');
                prev = PrevTok::Op;
            }
            i = next;
            continue;
        }
        // 括号 / 中括号 / 逗号 / 成员点号
        if (cp == '(' || cp == 0xff08) {
            if (prev == PrevTok::Ident || prev == PrevTok::UnaryKw) ensure_space();
            out.push_back('(');
            prev = PrevTok::Open;
            i = next;
            continue;
        }
        if (cp == ')' || cp == 0xff09) {
            if (prev != PrevTok::Comma) strip_trailing_space();
            out.push_back(')');
            prev = PrevTok::Value;
            i = next;
            continue;
        }
        if (cp == '[' || cp == 0xff3b || cp == 0x3010) {
            if (prev == PrevTok::Value || prev == PrevTok::Ident || prev == PrevTok::UnaryKw) ensure_space();
            out.push_back('[');
            prev = PrevTok::Open;
            i = next;
            continue;
        }
        if (cp == ']' || cp == 0xff3d || cp == 0x3011) {
            strip_trailing_space();
            out.push_back(']');
            prev = PrevTok::Value;
            i = next;
            continue;
        }
        if (cp == '{' || cp == 0xff5b) {
            if (prev == PrevTok::Value || prev == PrevTok::Ident || prev == PrevTok::UnaryKw) ensure_space();
            out.push_back('{');
            prev = PrevTok::Open;
            i = next;
            continue;
        }
        if (cp == '}' || cp == 0xff5d) {
            strip_trailing_space();
            out.push_back('}');
            prev = PrevTok::Value;
            i = next;
            continue;
        }
        if (cp == ',' || cp == 0xff0c) {
            if (prev != PrevTok::Comma) strip_trailing_space();
            out += ", ";
            prev = PrevTok::Comma;
            i = next;
            continue;
        }
        if (cp == ':' || cp == 0xff1a) {
            if (size_t after_sep = 0; match_scope_sep(trimmed, start, after_sep)) {
                strip_trailing_space();
                out += "::";
                prev = PrevTok::Dot;
                i = after_sep;
                continue;
            }
            strip_trailing_space();
            out += ": ";
            prev = PrevTok::Op;
            i = next;
            continue;
        }
        if (cp == '.' || cp == 0xff0e) {
            strip_trailing_space();
            out.push_back('.');
            prev = PrevTok::Dot;
            i = next;
            continue;
        }
        // 数字字面量（支持十六进制 0x..、二进制 0b..、下划线分隔符与小数点，不吞随后的汉字如 0且）
        if (cp >= '0' && cp <= '9') {
            size_t j = next;
            if (cp == '0' && j < trimmed.size() && (trimmed[j] == 'x' || trimmed[j] == 'X')) {
                ++j;
                while (j < trimmed.size()) {
                    const char h = trimmed[j];
                    if ((h >= '0' && h <= '9') || (h >= 'a' && h <= 'f') || (h >= 'A' && h <= 'F') || h == '_') ++j;
                    else break;
                }
            } else if (cp == '0' && j < trimmed.size() && (trimmed[j] == 'b' || trimmed[j] == 'B')) {
                ++j;
                while (j < trimmed.size()) {
                    const char bch = trimmed[j];
                    if (bch == '0' || bch == '1' || bch == '_') ++j;
                    else break;
                }
            } else {
                while (j < trimmed.size()) {
                    const char c2 = trimmed[j];
                    if ((c2 >= '0' && c2 <= '9') || c2 == '_' ||
                        (c2 == '.' && j + 1 < trimmed.size() && trimmed[j + 1] >= '0' && trimmed[j + 1] <= '9')) {
                        ++j;
                    } else {
                        break;
                    }
                }
            }
            if (prev == PrevTok::Value || prev == PrevTok::Ident || prev == PrevTok::UnaryKw) ensure_space();
            out.append(trimmed.data() + start, j - start);
            prev = PrevTok::Value;
            i = j;
            continue;
        }
        // 紧跟值（数字/闭合括号/字符串/常量）之后的 且/或 无空格写法，如 0且甲<>9、(a=1)或(b=2)
        if (prev == PrevTok::Value && (cp == 0x4e14 || cp == 0x6216)) {
            emit_binary_op(cp == 0x4e14 ? "且" : "或");
            i = next;
            continue;
        }
        // 标识符 / 关键词
        if (is_easy_ident_cp(cp)) {
            size_t j = next;
            while (j < trimmed.size() && is_easy_ident_cp(decode_codepoint(trimmed, j))) {
                j = next_codepoint(trimmed, j);
            }
            const std::string_view word = trimmed.substr(start, j - start);
            const auto krnln_infix_op = [](std::string_view w) noexcept -> const char* {
                if (w == "且" || w == "并且") return "且";
                if (w == "或" || w == "或者") return "或";
                if (w == "小于")       return "＜";
                if (w == "大于")       return "＞";
                if (w == "等于")       return "＝";
                if (w == "不等于")     return "≠";
                if (w == "小于或等于") return "≤";
                if (w == "大于或等于") return "≥";
                if (w == "近似等于")   return "≈";
                if (w == "相加")       return "＋";
                if (w == "相减")       return "－";
                if (w == "相乘")       return "×";
                if (w == "相除")       return "÷";
                if (w == "整除")       return "\\";
                if (w == "求余数")     return "%";
                return nullptr;
            };
            const char* mapped_op = (prev != PrevTok::Dot) ? krnln_infix_op(word) : nullptr;
            if (!mapped_op && word == "赋值" && (prev == PrevTok::Ident || prev == PrevTok::Value)) {
                mapped_op = "＝";
            }
            if (mapped_op) {
                emit_binary_op(mapped_op);
            } else if (word == "非" || word == "异步" || word == "等待") {
                if (prev == PrevTok::Value || prev == PrevTok::Ident || prev == PrevTok::UnaryKw) ensure_space();
                out.append(word.data(), word.size());
                prev = PrevTok::UnaryKw;
            } else {
                if (prev == PrevTok::Value || prev == PrevTok::Ident || prev == PrevTok::UnaryKw) ensure_space();
                out.append(word.data(), word.size());
                prev = PrevTok::Ident;
            }
            i = j;
            continue;
        }
        // 其它未知符号原样保留
        out.append(trimmed.data() + start, next - start);
        prev = PrevTok::Op;
        i = next;
    }

    strip_trailing_space();
    if (out == "返回" || out == "结束" || out == "跳出循环" || out == "到循环尾") {
        out += " ()";
    }
    if (!comment.empty()) {
        if (!out.empty()) out += "  ";
        out.append(comment.data(), comment.size());
    }
    return out;
}

bool is_empty_parens_only(std::string_view tv) noexcept {
    tv = trim_source(tv);
    if (tv.size() < 2u) return false;
    size_t open_len = 0;
    if (tv.front() == '(') open_len = 1u;
    else if (tv.starts_with("（")) open_len = 3u;
    else return false;
    size_t close_len = 0;
    if (tv.back() == ')') close_len = 1u;
    else if (tv.ends_with("）")) close_len = 3u;
    else return false;
    if (tv.size() < open_len + close_len) return false;
    return trim_source(tv.substr(open_len, tv.size() - open_len - close_len)).empty();
}

} // namespace algui::code_editor
