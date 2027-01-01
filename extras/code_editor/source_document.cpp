#include "source_document.h"

#include <algorithm>
#include <utility>

namespace algui::code_editor {

static uint32_t decode_utf8_cp(std::string_view s, size_t i, size_t& next) {
    if (i >= s.size()) {
        next = s.size();
        return 0;
    }
    const unsigned char b0 = static_cast<unsigned char>(s[i]);
    size_t n = 1;
    if ((b0 & 0xE0u) == 0xC0u) n = 2;
    else if ((b0 & 0xF0u) == 0xE0u) n = 3;
    else if ((b0 & 0xF8u) == 0xF0u) n = 4;
    if (i + n > s.size()) n = 1;
    next = i + n;
    if (n == 1) return b0;
    static constexpr uint32_t kLeadMask[5] = {0u, 0x7Fu, 0x1Fu, 0x0Fu, 0x07u};
    uint32_t cp = b0 & kLeadMask[n];
    for (size_t k = 1; k < n; ++k) {
        const unsigned char b = static_cast<unsigned char>(s[i + k]);
        if ((b & 0xC0u) != 0x80u) return 0xFFFDu;
        cp = (cp << 6) | (b & 0x3Fu);
    }
    return cp;
}

bool is_decl_ident_codepoint(uint32_t cp) {
    if ((cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') ||
        (cp >= 'a' && cp <= 'z') || cp == '_') {
        return true;
    }
    if (cp < 0x80u) return false;
    if (cp == 0x3000u || (cp >= 0x3001u && cp <= 0x303Fu)) return false;
    if (cp >= 0xFF00u && cp <= 0xFF65u) return false;
    if (cp == 0x2018u || cp == 0x2019u || cp == 0x201Cu || cp == 0x201Du) return false;
    return true;
}

std::string normalize_array_spec_input(std::string_view input, bool strip_outer_quotes) {
    if (strip_outer_quotes) {
        input = trim_source(input);
        if (input.size() >= 2 && input.front() == '"' && input.back() == '"') {
            input = input.substr(1, input.size() - 2);
        } else if (input.starts_with("“") && input.ends_with("”") &&
                   input.size() >= std::string_view("“").size() + std::string_view("”").size()) {
            input.remove_prefix(std::string_view("“").size());
            input.remove_suffix(std::string_view("”").size());
        }
    }
    std::string out;
    out.reserve(input.size());
    for (size_t i = 0; i < input.size();) {
        size_t next = i;
        const uint32_t cp = decode_utf8_cp(input, i, next);
        if (cp >= '0' && cp <= '9') {
            out.push_back(static_cast<char>(cp));
        } else if (cp == ',') {
            out.push_back(',');
        } else if (cp >= 0xFF10u && cp <= 0xFF19u) {
            out.push_back(static_cast<char>('0' + (cp - 0xFF10u)));
        } else if (cp == 0xFF0Cu) {
            out.push_back(',');
        }
        i = next;
    }
    return out;
}

bool is_valid_array_spec(std::string_view value) {
    value = trim_source(value);
    if (value.empty()) return true;
    std::string norm;
    norm.reserve(value.size());
    for (size_t i = 0; i < value.size();) {
        size_t next = i;
        const uint32_t cp = decode_utf8_cp(value, i, next);
        if (cp >= '0' && cp <= '9') {
            norm.push_back(static_cast<char>(cp));
        } else if (cp == ',') {
            norm.push_back(',');
        } else if (cp >= 0xFF10u && cp <= 0xFF19u) {
            norm.push_back(static_cast<char>('0' + (cp - 0xFF10u)));
        } else if (cp == 0xFF0Cu) {
            norm.push_back(',');
        } else {
            return false;
        }
        i = next;
    }
    std::vector<int32_t> dims;
    size_t pos = 0;
    for (;;) {
        const size_t sep = norm.find(',', pos);
        const std::string_view seg = (sep == std::string::npos)
            ? std::string_view(norm).substr(pos)
            : std::string_view(norm).substr(pos, sep - pos);
        if (seg.empty()) return false;
        int64_t val = 0;
        for (char ch : seg) {
            if (ch < '0' || ch > '9') return false;
            val = val * 10 + (ch - '0');
            if (val > 2147483647LL) return false;
        }
        dims.push_back(static_cast<int32_t>(val));
        if (dims.size() > 127) return false;
        if (sep == std::string::npos) break;
        pos = sep + 1;
    }
    if (dims.size() == 1) {
        return dims[0] > 0 || norm == "0";
    }
    for (int32_t d : dims) {
        if (d <= 0) return false;
    }
    return true;
}

bool is_valid_decl_name(std::string_view value) {
    value = trim_source(value);
    if (value.empty()) return false;
    size_t next0 = 0;
    const uint32_t first = decode_utf8_cp(value, 0, next0);
    if ((first >= '0' && first <= '9') || (first >= 0xFF10u && first <= 0xFF19u) || first == '.') {
        return false;
    }
    for (size_t i = 0; i < value.size();) {
        size_t next = i;
        const uint32_t cp = decode_utf8_cp(value, i, next);
        if (!is_decl_ident_codepoint(cp)) return false;
        i = next;
    }
    return true;
}

static std::string encode_array_spec_for_source(std::string_view value) {
    std::string out;
    out.reserve(value.size() + 8);
    for (char ch : value) {
        if (ch == ',') out += "，";
        else out.push_back(ch);
    }
    return out;
}

static bool has_unquoted_comma(std::string_view text) {
    return find_field_comma(text, 0, text.size(), true) < text.size();
}

static SourceRole source_role(const SourceBlock& block, std::string_view text) {
    if (starts_with_directive(text, block.start)) return SourceRole::Start;
    if (starts_with_directive(text, block.end)) return SourceRole::End;
    if (!block.branch.empty() && starts_with_directive(text, block.branch)) return SourceRole::Branch;
    if (!block.fallback.empty() && starts_with_directive(text, block.fallback)) return SourceRole::Fallback;
    return SourceRole::Plain;
}

const SourceBlock* source_marker(const std::vector<SourceBlock>& blocks, std::string_view text,
                                 SourceRole& role) {
    for (const auto& block : blocks) {
        role = source_role(block, text);
        if (role != SourceRole::Plain) return &block;
    }
    role = SourceRole::Plain;
    return nullptr;
}

bool parse_code_source(std::string_view text, SourceDocument& document, int32_t& line_number,
                       const std::vector<SourceBlock>& grammar) {
    if (text.starts_with("\xef\xbb\xbf")) {
        document.source_bom = true;
        text.remove_prefix(3);
    }
    struct OpenBlock : Flow { const SourceBlock* rule; };
    std::vector<OpenBlock> stack;
    int pending_exit = -1;
    const auto row_count = [&] { return static_cast<int>(document.rows.size()); };
    const auto resolve_exit = [&] {
        if (pending_exit >= 0) document.flows[pending_exit].continuation = row_count();
        pending_exit = -1;
    };
    // 相邻结构分隔符之间的空语句占用一行，源文本由两侧的指令持有。
    const auto blank_landing = [&] {
        resolve_exit();
        document.rows.push_back({{"", 1, {}, false, {}}});
        document.indents.push_back(static_cast<int>(stack.size()));
        document.row_flags.push_back(0);
        DeclarationRow dr;
        dr.synthetic_insert_line = document.source_lines.size();
        dr.synthetic_indent_level = static_cast<int>(stack.size());
        document.declarations.push_back(dr);
    };
    bool in_body = false;
    bool in_subprogram = false;
    bool in_class_module = false;
    bool version_two = false;
    int attr_host_row = -1;
    int attr_host_sline = -1;
    bool attr_host_inline_used = false;
    const auto clear_attr_host = [&] {
        attr_host_row = -1;
        attr_host_sline = -1;
        attr_host_inline_used = false;
    };
    while (!text.empty()) {
        ++line_number;
        const auto newline = text.find('\n');
        auto raw = text.substr(0, newline);
        text = newline == std::string_view::npos ? std::string_view{} : text.substr(newline + 1);
        const bool crlf = newline != std::string_view::npos && raw.ends_with('\r');
        if (crlf) raw.remove_suffix(1);
        const auto body = trim_source(raw);
        SourceLine line{std::string(raw), {}, {}, row_count()};
        if (newline != std::string_view::npos) line.original += crlf ? "\r\n" : "\n";
        const auto add_cells = [&](int depth, bool editable, Declaration kind = Declaration::None) {
            std::vector<Cell> cells;
            if (kind == Declaration::Sub && !line.legacy_sub) {
                // 5 字段 .子程序（子程序名, 返回值类型, 公开, 易包, 备注）-> 统一映射为 6 列（..., 属性名, 属性值, 备注）
                const auto sub = sub_header_fields(line);
                cells.push_back({std::string(sub.name), 1, {}, editable, {}});
                cells.push_back({std::string(sub.return_type), 1, {}, editable, {}});
                cells.push_back({std::string(sub.public_flag), 1, {}, editable, {}});
                if (!sub.legacy_package.empty()) {
                    line.legacy_sub_package = true;
                    line.inline_attr_orig_name = "易包";
                    line.inline_attr_orig_val = std::string(sub.legacy_package);
                    cells.push_back({"易包", 1, {}, editable, {}});
                    cells.push_back({std::string(sub.legacy_package), 1, {}, editable, {}});
                } else {
                    cells.push_back({"", 1, {}, editable, {}});
                    cells.push_back({"", 1, {}, editable, {}});
                }
                cells.push_back({std::string(sub.remark), 1, {}, editable, {}});
            } else {
                for (const auto& field : line.fields) cells.push_back({field, 1, {}, editable, {}});
                if (assembly_row(kind)) {
                    // Source v1 has no public flag. Base grid has four columns before inserting inline attr columns.
                    if (line.legacy_assembly) {
                        cells.insert(cells.begin() + col_index(AssemblyCol::Reserved2), {"", 1, {}, false, {}});
                    }
                    if (kind == Declaration::Assembly) {
                        cells[static_cast<size_t>(col_index(AssemblyCol::Reserved1))].editable = false;
                        cells[static_cast<size_t>(col_index(AssemblyCol::Reserved2))].editable = false;
                    }
                }
                if (kind == Declaration::AssemblyVar && in_class_module &&
                    static_cast<size_t>(col_index(AssemblyVarCol::Public)) < cells.size()) {
                    // 类模块成员变量为类私有语义，保留列不可勾选“公开”。
                    cells[static_cast<size_t>(col_index(AssemblyVarCol::Public))].editable = false;
                }
                if (decl_supports_inline_attr(kind)) {
                    const int attr_col = decl_attr_name_cell(kind);
                    if (attr_col >= 0 && static_cast<size_t>(attr_col) <= cells.size()) {
                        cells.insert(cells.begin() + attr_col, 2, Cell{"", 1, {}, editable, {}});
                    }
                }
            }
            if (kind == Declaration::None && cells.size() > 1 && cells.size() < 4)
                cells.back().weight = 5.0f - static_cast<float>(cells.size());
            document.rows.push_back(std::move(cells));
            document.indents.push_back(depth);
            document.row_flags.push_back(0);
            DeclarationRow layout;
            layout.kind = kind;
            layout.in_class = in_class_module;
            if (kind != Declaration::None) {
                const auto previous = document.declarations.empty() ? DeclarationRow{} : document.declarations.back();
                const Declaration prev_eff = decl_effective_kind(previous.kind, previous.host_kind);
                const bool share_assembly =
                    (kind == Declaration::AssemblyVar &&
                     (assembly_row(prev_eff) || prev_eff == Declaration::AssemblyVar));
                const bool share_dll =
                    (kind == Declaration::DllLib && prev_eff == Declaration::DllCmd) ||
                    (kind == Declaration::DllApi &&
                     (prev_eff == Declaration::DllLib || prev_eff == Declaration::DllCmd)) ||
                    (kind == Declaration::DllParam && dll_row(prev_eff));
                const bool share_datatype =
                    (kind == Declaration::Member &&
                     (prev_eff == Declaration::DataType || prev_eff == Declaration::Member));
                layout.heading = assembly_row(kind) || kind == Declaration::Sub ||
                                 kind == Declaration::DataType || kind == Declaration::DllCmd ||
                                 kind == Declaration::DllLib || kind == Declaration::DllApi ||
                                 prev_eff != kind;
                if ((kind == Declaration::Param && prev_eff == Declaration::Sub) ||
                    share_assembly || share_dll || share_datatype || (!layout.heading && previous.table >= 0)) {
                    layout.table = previous.table;
                } else {
                    layout.table = static_cast<int>(document.table_widths.size());
                    document.table_widths.push_back({60, 72, 36, 36, 36, 42, 42, 42});
                }
            }
            document.declarations.push_back(layout);
        };
        SourceRole role = SourceRole::Plain;
        const auto* rule = body.starts_with('.') ? source_marker(grammar, body.substr(1), role) : nullptr;
        const auto add_directive = [&] {
            line.row = row_count();
            line.prefix = raw.substr(0, body.data() - raw.data() + 1);
            const std::string_view dir_body = body.substr(1);
            if (rule && rule->kind == ALGUI_CODE_BLOCK_SWITCH && role == SourceRole::Start &&
                (rule->start == "判断开始" || rule->start == "条件判断开始") &&
                !rule->branch.empty() && starts_with_directive(dir_body, rule->start)) {
                line.source_directive_word = rule->start;
                line.display_directive_word = rule->branch;
                std::string displayed;
                displayed.reserve(rule->branch.size() + (dir_body.size() - rule->start.size()));
                displayed.append(rule->branch);
                displayed.append(dir_body.substr(rule->start.size()));
                line.fields.push_back(std::move(displayed));
            } else {
                line.fields.emplace_back(dir_body);
            }
            add_cells(static_cast<int>(stack.size()), true);
            document.declarations.back().directive = true;
        };
        const auto is_decl_kw = [&](std::string_view& matched_kw, Declaration& matched_kind,
                                    size_t& matched_fields, bool& needs_sub, bool& allow_empty_first,
                                    bool& quote_aware) -> bool {
            struct DeclSpec {
                std::string_view kw;
                Declaration kind;
                size_t fields;
                bool needs_sub;
                bool allow_empty;
                bool quote_aware;
            };
            static constexpr DeclSpec kSpecs[] = {
                {".程序集变量", Declaration::AssemblyVar, 5, false, true,  true },
                {".程序集",     Declaration::Assembly,    4, false, false, false},
                {".类",         Declaration::Class,       4, false, false, false},
                {".子程序",     Declaration::Sub,         4, false, false, false},
                {".参数",       Declaration::Param,       4, true,  true,  false},
                {".局部变量",   Declaration::Local,       5, true,  true,  true },
                {".全局变量",   Declaration::Global,      5, false, true,  true },
                {".数据类型",   Declaration::DataType,    3, false, false, false},
                {".成员",       Declaration::Member,      5, false, true,  true },
                {".DLL命令",    Declaration::DllCmd,      4, false, false, false},
                {".DLL库",      Declaration::DllLib,      1, false, true,  false},
                {".DLL入口",    Declaration::DllApi,      1, false, true,  false},
                {".DLL参数",    Declaration::DllParam,    5, false, true,  false},
                {".常量",       Declaration::Constant,    4, false, true,  true },
                {".图片资源",   Declaration::Resource,    4, false, false, true },
                {".声音资源",   Declaration::Resource,    4, false, false, true },
                {".属性",       Declaration::Attribute,   2, false, false, true },
            };
            for (const auto& s : kSpecs) {
                if (starts_with_directive(body, s.kw)) {
                    matched_kw = s.kw;
                    matched_kind = s.kind;
                    matched_fields = s.fields;
                    needs_sub = s.needs_sub;
                    allow_empty_first = s.allow_empty;
                    quote_aware = s.quote_aware;
                    return true;
                }
            }
            return false;
        };
        std::string_view decl_kw;
        Declaration decl_kind = Declaration::None;
        size_t decl_field_count = 0;
        bool decl_needs_sub = false;
        bool decl_allow_empty = false;
        bool decl_quote_aware = false;
        if (starts_with_directive(body, ".版本")) {
            const auto version = trim_source(body.substr(std::string_view(".版本").size()));
            if (!stack.empty() || (version != "1" && version != "2")) return false;
            version_two = version == "2";
            line.row = -1;
            clear_attr_host();
        } else if (starts_with_directive(body, ".支持库")) {
            if (!stack.empty()) return false;
            line.row = -1;
            clear_attr_host();
        } else if (is_decl_kw(decl_kw, decl_kind, decl_field_count, decl_needs_sub,
                              decl_allow_empty, decl_quote_aware)) {
            if (!stack.empty() || (decl_needs_sub && !in_subprogram)) return false;
            const auto split = body.find_first_of(" \t");
            if (split == std::string_view::npos) {
                if (!decl_allow_empty) return false;
                line.prefix = std::string(raw);
                if (!dll_span_row(decl_kind) &&
                    (line.prefix.empty() || (line.prefix.back() != ' ' && line.prefix.back() != '\t'))) {
                    line.prefix.push_back(' ');
                }
                line.fields.assign(decl_field_count, std::string{});
                line.original_field_count = 1;
            } else {
                const size_t value_start = raw.find_first_not_of(" \t", (body.data() - raw.data()) + split);
                line.prefix = value_start == std::string_view::npos
                                  ? std::string(raw)
                                  : std::string(raw.substr(0, value_start));
                const bool assembly = decl_kind == Declaration::Assembly;
                line.legacy_assembly = assembly && !version_two;
                const size_t field_count = line.legacy_assembly ? 3 : decl_field_count;
                if (decl_kind == Declaration::Sub) {
                    // .子程序 固定 4 列（名称, 返回值, 公开, 备注），易包统一由 .属性 易包 表达，备注中任意逗号不拆列。
                    line.fields = split_quote_aware_fields(body.substr(split), 4, false);
                    if (!decl_allow_empty && line.fields.front().empty()) return false;
                    line.legacy_sub = true;
                    line.original_field_count = line.fields.size();
                    line.fields.resize(4);
                } else {
                    line.fields = split_quote_aware_fields(body.substr(split), field_count, decl_quote_aware);
                    if (!decl_allow_empty && line.fields.front().empty()) return false;
                    line.original_field_count = line.fields.size();
                    line.fields.resize(field_count);
                }
            }
            line.quote_aware = decl_quote_aware;
            std::string raw_arr_field;
            bool arr_needs_rewrite = false;
            const int arr_field_col = decl_array_spec_cell(decl_kind);
            if (arr_field_col >= 0 && static_cast<size_t>(arr_field_col) < line.fields.size()) {
                auto& arr_slot = line.fields[static_cast<size_t>(arr_field_col)];
                if (!arr_slot.empty()) {
                    const std::string normalized = normalize_array_spec_input(arr_slot, true);
                    if (!normalized.empty()) {
                        if (arr_slot.find(',') != std::string::npos ||
                            arr_slot.find('"') != std::string::npos ||
                            arr_slot.find("“") != std::string::npos) {
                            raw_arr_field = arr_slot;
                            arr_needs_rewrite = true;
                        }
                        arr_slot = normalized;
                    }
                }
            }
            if (decl_kind == Declaration::Attribute) {
                in_body = false;
                if (pending_exit >= 0) blank_landing();
                const auto attr = attribute_decl_fields(line);
                if (attr_host_row >= 0 && !attr_host_inline_used) {
                    // 第 1 条 .属性 直接折叠进宿主声明行的“属性名 | 属性值”列，保持统一块表不拆行
                    const Declaration hk = document.declarations[static_cast<size_t>(attr_host_row)].kind;
                    const int nc = decl_attr_name_cell(hk);
                    const int vc = decl_attr_value_cell(hk);
                    if (nc >= 0 && vc >= 0 &&
                        static_cast<size_t>(vc) < document.rows[static_cast<size_t>(attr_host_row)].size()) {
                        document.rows[static_cast<size_t>(attr_host_row)][static_cast<size_t>(nc)].text = std::string(attr.name);
                        document.rows[static_cast<size_t>(attr_host_row)][static_cast<size_t>(vc)].text = std::string(attr.value);
                    }
                    line.row = -1;
                    line.folded_inline_attr = true;
                    auto& hs = document.source_lines[static_cast<size_t>(attr_host_sline)];
                    hs.inline_attr_source_line = static_cast<int>(document.source_lines.size());
                    hs.inline_attr_orig_name = std::string(attr.name);
                    hs.inline_attr_orig_val = std::string(attr.value);
                    attr_host_inline_used = true;
                } else if (attr_host_row >= 0 && attr_host_inline_used) {
                    // 第 2+ 条 .属性 作为同表续行（与宿主声明共享表 ID 和列宽，左/右列视觉合并）
                    const auto& hdecl = document.declarations[static_cast<size_t>(attr_host_row)];
                    const Declaration hk = hdecl.kind;
                    const size_t ncols = document.rows[static_cast<size_t>(attr_host_row)].size();
                    const int nc = decl_attr_name_cell(hk);
                    const int vc = decl_attr_value_cell(hk);
                    std::vector<Cell> cells(ncols, Cell{"", 1, {}, false, {}});
                    if (nc >= 0 && vc >= 0 && static_cast<size_t>(vc) < ncols) {
                        cells[static_cast<size_t>(nc)] = {std::string(attr.name), 1, {}, true, {}};
                        cells[static_cast<size_t>(vc)] = {std::string(attr.value), 1, {}, true, {}};
                    }
                    line.row = row_count();
                    document.rows.push_back(std::move(cells));
                    document.indents.push_back(0);
                    document.row_flags.push_back(0);
                    DeclarationRow layout;
                    layout.kind = Declaration::Attribute;
                    layout.host_kind = hk;
                    layout.table = hdecl.table;
                    layout.heading = false;
                    layout.in_class = hdecl.in_class;
                    document.declarations.push_back(layout);
                } else {
                    // 无宿主孤立 .属性 默认按 2 列显示
                    line.row = row_count();
                    add_cells(0, true, Declaration::Attribute);
                }
            } else {
                in_subprogram = (decl_kind == Declaration::Sub || decl_kind == Declaration::Param ||
                                 decl_kind == Declaration::Local);
                in_body = false;
                if (pending_exit >= 0) blank_landing();
                line.row = row_count();
                Declaration kind = decl_kind;
                if (decl_kind == Declaration::Assembly) {
                    // 向后兼容旧 .程序集 类名, 基类, 公开 写法；显式 .类 指令则始终解析为 Declaration::Class。
                    const auto cls = class_header_fields(line);
                    const bool is_class = !cls.base_class.empty() || (version_two && cls.is_public);
                    kind = is_class ? Declaration::Class : Declaration::Assembly;
                }
                if (kind == Declaration::Class) {
                    in_class_module = true;
                } else if (kind == Declaration::Assembly || kind == Declaration::Global ||
                           kind == Declaration::DataType || kind == Declaration::DllCmd ||
                           kind == Declaration::Constant || kind == Declaration::Resource) {
                    in_class_module = false;
                }
                add_cells(0, true, kind);
                if (arr_needs_rewrite && arr_field_col >= 0 &&
                    static_cast<size_t>(arr_field_col) < line.fields.size()) {
                    line.fields[static_cast<size_t>(arr_field_col)] = std::move(raw_arr_field);
                }
                if (assembly_row(kind)) document.declarations.back().starts_page = true;
                if (decl_supports_inline_attr(kind)) {
                    attr_host_row = line.row;
                    attr_host_sline = static_cast<int>(document.source_lines.size());
                    attr_host_inline_used = line.legacy_sub_package;
                } else {
                    clear_attr_host();
                }
            }
        } else if (role == SourceRole::Fallback || role == SourceRole::Branch) {
            clear_attr_host();
            if (stack.empty() || stack.back().rule != rule || stack.back().otherwise >= 0)
                return false;
            auto& block = stack.back();
            const int previous = block.branches.empty() ? block.first : block.branches.back();
            if (pending_exit >= 0 || row_count() == previous + 1) blank_landing();
            // 为外层条件或分支的出口连线留出间隔，循环底边上移 5 像素。
            const int arm_tail = row_count() - 1;
            if (!document.flows.empty() && document.flows.back().kind == FlowKind::Loop &&
                document.flows.back().last == arm_tail) {
                document.flows.back().end_y_offset = -5;
            }
            if (block.kind == FlowKind::Switch) block.branches.push_back(row_count());
            if (role == SourceRole::Fallback) {
                if (body.substr(1) != rule->fallback) return false;
                block.otherwise = row_count();
                block.true_last = row_count() - 1;
                line.row = -1;
            } else {
                add_directive();
            }
        } else if (role == SourceRole::End) {
            clear_attr_host();
            if (stack.empty() || stack.back().rule != rule) return false;
            auto& block = stack.back();
            if (block.kind == FlowKind::Loop) {
                resolve_exit();
                add_directive();
            } else {
                if (body.substr(1) != rule->end) return false;
                if (pending_exit >= 0) blank_landing();
                line.row = -1;
            }
            if (block.kind == FlowKind::IfElse && block.otherwise < 0) {
                if (row_count() == block.first + 1) blank_landing();
                const int arm_tail = row_count() - 1;
                if (!document.flows.empty() && document.flows.back().kind == FlowKind::Loop &&
                    document.flows.back().last == arm_tail) {
                    document.flows.back().end_y_offset = -5;
                }
                block.otherwise = row_count();
                block.true_last = row_count() - 1;
            }
            if (block.otherwise == row_count()) blank_landing();
            block.last = row_count() - 1;
            if (block.kind != FlowKind::Loop) pending_exit = static_cast<int>(document.flows.size());
            document.flows.push_back(std::move(block));
            stack.pop_back();
        } else if (body.empty() && !in_body) {
            clear_attr_host();
            line.row = -1;
            in_body = in_subprogram; // Hide the declaration separator; further blanks are editable.
        } else {
            clear_attr_host();
            if (body.starts_with('.') && !rule) return false;
            const int row = row_count();
            const bool after_block = pending_exit >= 0;
            resolve_exit();
            in_body = true;
            const int depth = static_cast<int>(stack.size());
            if (rule) {
                if (!in_subprogram) return false;
                OpenBlock flow{Flow{row, -1, depth, true}, rule};
                flow.kind = flow_kind_for_block(*rule);
                if (rule->start == "尝试") flow.accent = 1;
                else if (rule->start == "并发") flow.accent = 2;
                else if (rule->start == "条件判断开始") flow.accent = 3;
                const bool after_else = !stack.empty() && stack.back().otherwise == row;
                if (after_else) stack.back().otherwise_y_offset = -5;
                if (after_block || after_else) flow.start_y_offset = 5;
                stack.push_back(std::move(flow));
                add_directive();
            } else {
                const size_t indent = raw.find_first_not_of(" \t");
                line.prefix = raw.substr(0, indent);
                line.fields.emplace_back(body);
                add_cells(depth, true);
            }
        }
        document.source_lines.push_back(std::move(line));
    }
    if (pending_exit >= 0) blank_landing();
    // 空声明页（仅含 .版本 / .支持库 与空行）默认提供第一行可聚焦空行，点击即可获焦、回车新建或粘贴，序列化保持原样。
    if (document.rows.empty() && !document.source_lines.empty()) {
        size_t blank_idx = std::string::npos;
        for (size_t i = document.source_lines.size(); i > 0; --i) {
            const auto& sl = document.source_lines[i - 1];
            if (sl.row < 0) {
                std::string_view orig(sl.original);
                while (!orig.empty() && (orig.back() == '\n' || orig.back() == '\r')) orig.remove_suffix(1);
                if (trim_source(orig).empty()) {
                    blank_idx = i - 1;
                    break;
                }
            }
        }
        if (blank_idx != std::string::npos) {
            auto& sl = document.source_lines[blank_idx];
            sl.row = 0;
            sl.prefix.clear();
            sl.fields.clear();
            sl.fields.emplace_back();
            document.rows.push_back({{"", 1, {}, true, {}}});
            document.indents.push_back(0);
            document.row_flags.push_back(0);
            document.declarations.push_back(DeclarationRow{});
        } else {
            blank_landing();
        }
    }
    return stack.empty();
}

int32_t invalid_source_cell(const SourceDocument& editor, const std::vector<SourceBlock>& grammar,
                            int row, int col, std::string_view value) {
    value = trim_source(value);
    const DeclarationRow decl = (row >= 0 && static_cast<size_t>(row) < editor.declarations.size())
        ? editor.declarations[static_cast<size_t>(row)] : DeclarationRow{};
    const Declaration kind = decl.kind;
    const Declaration eff_kind = decl_effective_kind(decl.kind, decl.host_kind);
    const int attr_name_col = decl_attr_name_cell(eff_kind);
    const int attr_val_col = decl_attr_value_cell(eff_kind);
    const int rem_col = decl_remark_cell(eff_kind);
    for (size_t i = 0; i < editor.source_lines.size(); ++i) {
        const auto& line = editor.source_lines[i];
        if (line.row != row) continue;
        const int32_t error = static_cast<int32_t>(i + 1);
        if (value.find_first_of("\n\r") != value.npos) return error;
        if (line.original_field_count) {
            if (dll_span_row(kind)) return 0;
            if (col == attr_name_col) {
                // 允许留空（清空属性名即移除该条 .属性）；非空时不允许含英文逗号
                if (value.find(',') != value.npos) return error;
                return 0;
            }
            if (col == attr_val_col) {
                // 属性值为 .属性 的尾字段，允许逗号（如范围、文本字面量）
                return 0;
            }
            if (col == rem_col) {
                return 0;
            }
            if (is_decl_name_column(kind, col)) {
                const bool allow_blank_draft =
                    (kind == Declaration::Local || kind == Declaration::Param ||
                     kind == Declaration::AssemblyVar || kind == Declaration::Global ||
                     kind == Declaration::Member || kind == Declaration::Constant ||
                     kind == Declaration::DllParam);
                if (value.empty()) {
                    if (!allow_blank_draft) return error;
                } else if (!is_valid_decl_name(value)) {
                    return error;
                }
            } else if (is_array_spec_column(kind, col)) {
                if (!is_valid_array_spec(value)) return error;
            } else if (is_decl_value_column(kind, col)) {
                if (has_unquoted_comma(value)) return error;
            } else if (value.find(',') != value.npos) {
                return error;
            }
        } else if (line.prefix.ends_with('.')) {
            SourceRole role;
            if (!line.source_directive_word.empty()) {
                const auto* block = source_marker(grammar, line.source_directive_word, role);
                const SourceRole got = block ? source_role(*block, value) : SourceRole::Plain;
                if (!block || (got != SourceRole::Start && got != SourceRole::Branch)) return error;
            } else {
                const auto* block = source_marker(grammar, source_line_field(line, 0), role);
                if (!block || source_role(*block, value) != role) return error;
            }
        } else if (value.starts_with('.')) {
            return error;
        }
        return 0;
    }
    return 0;
}

std::string serialize_source(const SourceDocument& editor, int row, int col, std::string_view draft) {
    std::string text;
    size_t reserve_bytes = editor.source_bom ? 3 : 0;
    for (const auto& sl : editor.source_lines) reserve_bytes += sl.original.size() + 2;
    text.reserve(reserve_bytes + draft.size() + 64);
    if (editor.source_bom) text.append("\xef\xbb\xbf", 3);
    std::string_view default_eol = "\n";
    for (const auto& sl : editor.source_lines) {
        if (sl.original.find("\r\n") != std::string::npos) {
            default_eol = "\r\n";
            break;
        }
    }
    const auto emit_attr_directive = [&](std::string_view indent_prefix,
                                         std::string_view name_sv,
                                         std::string_view val_sv,
                                         std::string_view eol_sv) {
        const std::string_view clean_n = trim_source(name_sv);
        const std::string_view clean_v = trim_source(val_sv);
        text += indent_prefix;
        text += clean_n;
        if (!clean_v.empty()) {
            text += ", ";
            text += clean_v;
        }
        text += eol_sv;
    };
    for (const auto& line : editor.source_lines) {
        if (line.folded_inline_attr) {
            continue; // 由宿主声明行统一输出
        }
        if (line.row < 0) {
            text += line.original;
            continue;
        }
        const auto& cells = editor.rows[static_cast<size_t>(line.row)];
        const DeclarationRow decl = static_cast<size_t>(line.row) < editor.declarations.size()
            ? editor.declarations[static_cast<size_t>(line.row)] : DeclarationRow{};
        const Declaration row_kind = decl.kind;
        const Declaration eff_kind = decl_effective_kind(decl.kind, decl.host_kind);
        const auto cell_val = [&](size_t column) -> std::string_view {
            if (line.row == row && static_cast<int>(column) == col) return draft;
            return column < cells.size() ? std::string_view(cells[column].text) : std::string_view{};
        };

        if (row_kind == Declaration::Attribute) {
            const int nc = decl_attr_name_cell(eff_kind);
            const int vc = decl_attr_value_cell(eff_kind);
            const std::string_view cur_n = nc >= 0 ? cell_val(static_cast<size_t>(nc)) : std::string_view{};
            const std::string_view cur_v = vc >= 0 ? cell_val(static_cast<size_t>(vc)) : std::string_view{};
            const auto orig_attr = attribute_decl_fields(line);
            if (cur_n == orig_attr.name && cur_v == orig_attr.value) {
                text += line.original;
            } else if (!trim_source(cur_n).empty()) {
                const std::string_view original(line.original);
                const size_t eol = std::min(original.find_first_of("\r\n"), original.size());
                emit_attr_directive(line.prefix, cur_n, cur_v, original.substr(eol));
            }
            continue;
        }

        const bool has_inline_attr = decl_supports_inline_attr(row_kind);
        const int attr_nc = has_inline_attr ? decl_attr_name_cell(row_kind) : -1;
        const int attr_vc = has_inline_attr ? decl_attr_value_cell(row_kind) : -1;
        const std::string_view cur_an = attr_nc >= 0 ? cell_val(static_cast<size_t>(attr_nc)) : std::string_view{};
        const std::string_view cur_av = attr_vc >= 0 ? cell_val(static_cast<size_t>(attr_vc)) : std::string_view{};
        const std::string_view trimmed_an = trim_source(cur_an);
        const bool keeps_legacy_sub_pkg =
            (row_kind == Declaration::Sub && line.legacy_sub_package &&
             (trimmed_an == "易包" || trimmed_an == "@易包"));

        const auto field_to_col = [&](size_t i) -> size_t {
            if (row_kind == Declaration::Sub && !line.legacy_sub) {
                if (i == kSubLegacyRemarkField) return static_cast<size_t>(col_index(SubCol::Remark));
                return i;
            }
            if (line.legacy_assembly && i == kLegacyAssemblyRemarkField) {
                return static_cast<size_t>(col_index(AssemblyCol::Remark));
            }
            if (has_inline_attr && attr_nc >= 0 && static_cast<int>(i) >= attr_nc) {
                return i + 2; // 跳过内联 (属性名, 属性值) 两列落到备注列
            }
            return i;
        };
        const auto value = [&](size_t i) -> std::string_view {
            if (row_kind == Declaration::Sub && !line.legacy_sub && i == kSubLegacyPackageField) {
                return keeps_legacy_sub_pkg ? cur_av : std::string_view{};
            }
            return cell_val(field_to_col(i));
        };
        size_t count = std::max<size_t>(1, line.original_field_count);
        bool changed = false;
        for (size_t i = 0; i < line.fields.size(); ++i) {
            changed |= value(i) != line.fields[i];
            if (!value(i).empty()) count = std::max(count, i + 1);
        }
        if (row_kind == Declaration::Sub && !line.legacy_sub &&
            line.fields.size() > kSubLegacyRemarkField && !value(kSubLegacyPackageField).empty()) {
            // 5 字段旧易包非空时固定输出 5 段，避免重载时第 4 段被误判为备注。
            count = kSubLegacyRemarkField + 1;
        }
        const std::string_view original(line.original);
        const size_t eol = std::min(original.find_first_of("\r\n"), original.size());
        const std::string_view line_eol = original.substr(eol);
        if (!changed) {
            text += line.original;
        } else {
            // Keep the spelling, separators, whitespace and line ending outside the edited field.
            text += line.prefix;
            size_t start = std::min(line.prefix.size(), eol);
            for (size_t i = 0; i < count; ++i) {
                const size_t column = field_to_col(i);
                const std::string_view raw_v = value(i);
                const bool arr_col = is_array_spec_column(row_kind, static_cast<int>(column));
                std::string encoded_v;
                if (arr_col) {
                    encoded_v = encode_array_spec_for_source(raw_v);
                } else if (i == 0 && !line.source_directive_word.empty() && !line.display_directive_word.empty()) {
                    const std::string_view trimmed = trim_source(raw_v);
                    if (starts_with_directive(trimmed, line.display_directive_word) &&
                        !starts_with_directive(trimmed, line.source_directive_word)) {
                        encoded_v.reserve(line.source_directive_word.size() +
                                          (trimmed.size() - line.display_directive_word.size()));
                        encoded_v.append(line.source_directive_word);
                        encoded_v.append(trimmed.substr(line.display_directive_word.size()));
                    }
                }
                const std::string_view out_v = !encoded_v.empty() ? std::string_view(encoded_v) : raw_v;
                if (i > 0 && i >= line.original_field_count) {
                    text += ", ";
                    text += out_v;
                    continue;
                }
                const size_t end = i + 1 < line.original_field_count
                    ? find_field_comma(original, start, eol, line.quote_aware) : eol;
                const auto field = original.substr(start, end - start);
                const auto leading = std::min(field.size(), field.find_first_not_of(" \t"));
                text += field.substr(0, leading);
                text += out_v;
                if (leading < field.size()) text += field.substr(field.find_last_not_of(" \t") + 1);
                if (i + 1 < line.original_field_count) text += ',';
                start = end < eol ? end + 1 : eol;
            }
            text += line_eol;
        }

        // 输出折叠在宿主声明行内的第 1 条 .属性
        if (has_inline_attr && !keeps_legacy_sub_pkg) {
            if (line.inline_attr_source_line >= 0 &&
                static_cast<size_t>(line.inline_attr_source_line) < editor.source_lines.size()) {
                const auto& attr_line = editor.source_lines[static_cast<size_t>(line.inline_attr_source_line)];
                if (cur_an == line.inline_attr_orig_name && cur_av == line.inline_attr_orig_val) {
                    text += attr_line.original;
                } else if (!trimmed_an.empty()) {
                    const std::string_view aorig(attr_line.original);
                    const size_t aeol = std::min(aorig.find_first_of("\r\n"), aorig.size());
                    emit_attr_directive(attr_line.prefix, cur_an, cur_av, aorig.substr(aeol));
                }
            } else if (!trimmed_an.empty()) {
                const size_t lead_ws = std::min(line.prefix.size(), line.prefix.find_first_not_of(" \t"));
                std::string new_prefix = line.prefix.substr(0, lead_ws);
                new_prefix += "    .属性 ";
                const std::string_view out_eol = line_eol.empty() ? default_eol : line_eol;
                if (line_eol.empty()) text += out_eol;
                emit_attr_directive(new_prefix, cur_an, cur_av, out_eol);
            }
        }
    }
    return text;
}

} // namespace algui::code_editor
