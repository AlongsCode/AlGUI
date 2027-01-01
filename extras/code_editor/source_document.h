#pragma once

#include <algui/algui_extras.h>

#include "easy_source_text.h"

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace algui::code_editor {

struct Span {
    size_t first, last;
    alg_color color;
};
struct Cell {
    std::string text;
    float weight;
    alg_color background;
    bool editable;
    std::vector<Span> spans;
    int group = -1; // Group ID is stored in column zero of each member row.
    // The anchor holds its extent. Covered cells hold offsets back to the anchor.
    int span_rows = 1, span_cols = 1;
    float cached_width = 0.0f;
    uint32_t width_gen = 0;
};
struct SourceBlock {
    int kind;
    std::string start, end, branch, fallback;
};
enum class SourceRole { Plain, Start, End, Branch, Fallback };
enum class FlowKind { Path, Loop, IfElse, Switch };
inline FlowKind flow_kind_for_block(const SourceBlock& b) {
    if (b.kind == ALGUI_CODE_BLOCK_LOOP) return FlowKind::Loop;
    if (b.kind == ALGUI_CODE_BLOCK_SWITCH) return FlowKind::Switch;
    if (!b.fallback.empty()) return FlowKind::IfElse;
    return FlowKind::Path;
}
struct Flow {
    int first, last, depth;
    bool dashed;
    bool folded = false;
    FlowKind kind = FlowKind::Path;
    int true_last = -1, otherwise = -1, continuation = -1;
    bool else_folded = false;
    int32_t arrival = ALGUI_CODE_ARRIVAL_AUTO;
    float start_y_offset = 0, end_y_offset = 0;
    float otherwise_y_offset = 0;
    uint8_t accent = 0; // 0=默认流程线色, 1=暖橙(.尝试/.出错), 2=粉紫(.并发)
    std::vector<int> branches{}; // Additional switch conditions and the default body entry.
};
struct SourceLine {
    std::string original;
    std::string prefix;
    std::vector<std::string> fields;
    int row;
    size_t original_field_count = 0;
    bool legacy_assembly = false;
    bool legacy_sub = false;
    bool legacy_sub_package = false;
    bool quote_aware = false;
    // 第一条 .属性 折叠进宿主声明行的“属性名/属性值”内联列，避免打断统一声明表
    int inline_attr_source_line = -1;
    bool folded_inline_attr = false;
    std::string inline_attr_orig_name;
    std::string inline_attr_orig_val;
    // “.判断开始”在编辑器中显示为“判断”。
    std::string source_directive_word;
    std::string display_directive_word;
};
enum class Declaration {
    None,
    Assembly,
    Class,
    AssemblyVar,
    Sub,
    Param,
    Local,
    Global,
    DataType,
    Member,
    DllCmd,
    DllLib,
    DllApi,
    DllParam,
    Constant,
    Resource,
    Attribute,
};

// 具名声明表列枚举（对应编辑器表格列下标，替代裸数字索引）
enum class AssemblyCol : int {
    Name = 0,
    Reserved1 = 1,
    Reserved2 = 2,
    AttrName = 3,
    AttrValue = 4,
    Remark = 5,
};
enum class ClassCol : int {
    Name = 0,
    BaseClass = 1,
    Public = 2,
    AttrName = 3,
    AttrValue = 4,
    Remark = 5,
};
enum class AssemblyVarCol : int {
    Name = 0,
    Type = 1,
    Public = 2,
    ArraySpec = 3,
    AttrName = 4,
    AttrValue = 5,
    Remark = 6,
};
enum class SubCol : int {
    Name = 0,
    ReturnType = 1,
    Public = 2,
    AttrName = 3,
    AttrValue = 4,
    Remark = 5,
};
enum class ParamCol : int {
    Name = 0,
    Type = 1,
    Flags = 2,
    AttrName = 3,
    AttrValue = 4,
    Remark = 5,
};
enum class ParamFlagSub : int {
    ByRef = 0,
    Optional = 1,
    Array = 2,
    Count = 3,
};
enum class LocalCol : int {
    Name = 0,
    Type = 1,
    Static = 2,
    ArraySpec = 3,
    AttrName = 4,
    AttrValue = 5,
    Remark = 6,
};
enum class GlobalCol : int {
    Name = 0,
    Type = 1,
    Public = 2,
    ArraySpec = 3,
    AttrName = 4,
    AttrValue = 5,
    Remark = 6,
};
enum class DataTypeCol : int {
    Name = 0,
    Public = 1,
    AttrName = 2,
    AttrValue = 3,
    Remark = 4,
};
enum class MemberCol : int {
    Name = 0,
    Type = 1,
    ByRef = 2,
    ArraySpec = 3,
    AttrName = 4,
    AttrValue = 5,
    Remark = 6,
};
enum class DllCmdCol : int {
    Name = 0,
    ReturnType = 1,
    Public = 2,
    AttrName = 3,
    AttrValue = 4,
    Remark = 5,
};
enum class DllParamCol : int {
    Name = 0,
    Type = 1,
    ByRef = 2,
    Array = 3,
    AttrName = 4,
    AttrValue = 5,
    Remark = 6,
};
enum class ConstantCol : int {
    Name = 0,
    Value = 1,
    Public = 2,
    Remark = 3,
};
enum class ResourceCol : int {
    Name = 0,
    Content = 1,
    Public = 2,
    Remark = 3,
};
enum class AttributeCol : int {
    Name = 0,
    Value = 1,
};

template <typename ColEnum>
constexpr int col_index(ColEnum col) noexcept {
    return static_cast<int>(col);
}

inline constexpr int kDeclNameCol = 0;
inline constexpr size_t kLegacyAssemblyRemarkField = 2;
inline constexpr size_t kAssemblyRemarkField = 3;
inline constexpr size_t kSubRemarkField = 3;
inline constexpr size_t kSubLegacyPackageField = 3;
inline constexpr size_t kSubLegacyRemarkField = 4;
inline constexpr size_t kVarRemarkField = 4;
inline constexpr size_t kParamRemarkField = 3;

inline std::string_view source_line_field(const SourceLine& line, size_t index) noexcept {
    return index < line.fields.size() ? std::string_view(line.fields[index]) : std::string_view{};
}

struct AssemblyHeaderFields {
    std::string_view name;
    std::string_view base_or_reserved;
    std::string_view public_flag;
    std::string_view remark;
};

struct ClassHeaderFields {
    std::string_view name;
    std::string_view base_class;
    bool is_public = false;
    std::string_view remark;
};

struct SubHeaderFields {
    std::string_view name;
    std::string_view return_type;
    std::string_view public_flag;
    std::string_view legacy_package;
    std::string_view remark;
};

struct VarDeclFields {
    std::string_view name;
    std::string_view type;
    std::string_view flag;
    std::string_view array_spec;
    std::string_view remark;
};

struct ParamDeclFields {
    std::string_view name;
    std::string_view type;
    std::string_view flags;
    std::string_view remark;
};

struct AttributeDeclFields {
    std::string_view name;
    std::string_view value;
};

inline AssemblyHeaderFields assembly_header_fields(const SourceLine& line) noexcept {
    if (line.legacy_assembly) {
        return {
            source_line_field(line, static_cast<size_t>(col_index(AssemblyCol::Name))),
            source_line_field(line, static_cast<size_t>(col_index(AssemblyCol::Reserved1))),
            {},
            source_line_field(line, kLegacyAssemblyRemarkField),
        };
    }
    return {
        source_line_field(line, static_cast<size_t>(col_index(AssemblyCol::Name))),
        source_line_field(line, static_cast<size_t>(col_index(AssemblyCol::Reserved1))),
        source_line_field(line, static_cast<size_t>(col_index(AssemblyCol::Reserved2))),
        source_line_field(line, kAssemblyRemarkField),
    };
}

inline ClassHeaderFields class_header_fields(const SourceLine& line) noexcept {
    const auto hdr = assembly_header_fields(line);
    return {
        hdr.name,
        hdr.base_or_reserved,
        hdr.public_flag == "公开",
        hdr.remark,
    };
}

inline SubHeaderFields sub_header_fields(const SourceLine& line) noexcept {
    if (line.legacy_sub) {
        return {
            source_line_field(line, static_cast<size_t>(col_index(SubCol::Name))),
            source_line_field(line, static_cast<size_t>(col_index(SubCol::ReturnType))),
            source_line_field(line, static_cast<size_t>(col_index(SubCol::Public))),
            {},
            source_line_field(line, kSubRemarkField),
        };
    }
    return {
        source_line_field(line, static_cast<size_t>(col_index(SubCol::Name))),
        source_line_field(line, static_cast<size_t>(col_index(SubCol::ReturnType))),
        source_line_field(line, static_cast<size_t>(col_index(SubCol::Public))),
        source_line_field(line, kSubLegacyPackageField),
        source_line_field(line, kSubLegacyRemarkField),
    };
}

inline VarDeclFields var_decl_fields(const SourceLine& line) noexcept {
    return {
        source_line_field(line, static_cast<size_t>(col_index(AssemblyVarCol::Name))),
        source_line_field(line, static_cast<size_t>(col_index(AssemblyVarCol::Type))),
        source_line_field(line, static_cast<size_t>(col_index(AssemblyVarCol::Public))),
        source_line_field(line, static_cast<size_t>(col_index(AssemblyVarCol::ArraySpec))),
        source_line_field(line, kVarRemarkField),
    };
}

inline ParamDeclFields param_decl_fields(const SourceLine& line) noexcept {
    return {
        source_line_field(line, static_cast<size_t>(col_index(ParamCol::Name))),
        source_line_field(line, static_cast<size_t>(col_index(ParamCol::Type))),
        source_line_field(line, static_cast<size_t>(col_index(ParamCol::Flags))),
        source_line_field(line, kParamRemarkField),
    };
}

inline AttributeDeclFields attribute_decl_fields(const SourceLine& line) noexcept {
    return {
        source_line_field(line, static_cast<size_t>(col_index(AttributeCol::Name))),
        source_line_field(line, static_cast<size_t>(col_index(AttributeCol::Value))),
    };
}

inline bool assembly_row(Declaration kind) {
    return kind == Declaration::Assembly || kind == Declaration::Class;
}
inline bool dll_row(Declaration kind) {
    return kind == Declaration::DllCmd || kind == Declaration::DllLib ||
           kind == Declaration::DllApi || kind == Declaration::DllParam;
}
inline bool dll_span_row(Declaration kind) {
    return kind == Declaration::DllLib || kind == Declaration::DllApi;
}
inline bool decl_supports_inline_attr(Declaration kind) {
    switch (kind) {
        case Declaration::Assembly:
        case Declaration::Class:
        case Declaration::AssemblyVar:
        case Declaration::Sub:
        case Declaration::Param:
        case Declaration::Local:
        case Declaration::Global:
        case Declaration::DataType:
        case Declaration::Member:
        case Declaration::DllCmd:
        case Declaration::DllParam:
            return true;
        default:
            return false;
    }
}
inline Declaration decl_effective_kind(Declaration kind, Declaration host_kind) {
    return (kind == Declaration::Attribute && host_kind != Declaration::None) ? host_kind : kind;
}
inline int decl_attr_name_cell(Declaration eff_kind) {
    switch (eff_kind) {
        case Declaration::DataType:    return col_index(DataTypeCol::AttrName);
        case Declaration::Assembly:    return col_index(AssemblyCol::AttrName);
        case Declaration::Class:       return col_index(ClassCol::AttrName);
        case Declaration::Sub:         return col_index(SubCol::AttrName);
        case Declaration::Param:       return col_index(ParamCol::AttrName);
        case Declaration::DllCmd:      return col_index(DllCmdCol::AttrName);
        case Declaration::AssemblyVar: return col_index(AssemblyVarCol::AttrName);
        case Declaration::Local:       return col_index(LocalCol::AttrName);
        case Declaration::Global:      return col_index(GlobalCol::AttrName);
        case Declaration::Member:      return col_index(MemberCol::AttrName);
        case Declaration::DllParam:    return col_index(DllParamCol::AttrName);
        case Declaration::Attribute:   return col_index(AttributeCol::Name);
        default:                       return -1;
    }
}
inline int decl_attr_value_cell(Declaration eff_kind) {
    const int n = decl_attr_name_cell(eff_kind);
    return n >= 0 ? (n + 1) : -1;
}
inline int decl_remark_cell(Declaration eff_kind) {
    switch (eff_kind) {
        case Declaration::Constant:    return col_index(ConstantCol::Remark);
        case Declaration::Resource:    return col_index(ResourceCol::Remark);
        case Declaration::DataType:    return col_index(DataTypeCol::Remark);
        case Declaration::Assembly:    return col_index(AssemblyCol::Remark);
        case Declaration::Class:       return col_index(ClassCol::Remark);
        case Declaration::Sub:         return col_index(SubCol::Remark);
        case Declaration::Param:       return col_index(ParamCol::Remark);
        case Declaration::DllCmd:      return col_index(DllCmdCol::Remark);
        case Declaration::AssemblyVar: return col_index(AssemblyVarCol::Remark);
        case Declaration::Local:       return col_index(LocalCol::Remark);
        case Declaration::Global:      return col_index(GlobalCol::Remark);
        case Declaration::Member:      return col_index(MemberCol::Remark);
        case Declaration::DllParam:    return col_index(DllParamCol::Remark);
        default:                       return -1;
    }
}
inline int decl_array_spec_cell(Declaration kind) noexcept {
    switch (kind) {
        case Declaration::Local:       return col_index(LocalCol::ArraySpec);
        case Declaration::AssemblyVar: return col_index(AssemblyVarCol::ArraySpec);
        case Declaration::Global:      return col_index(GlobalCol::ArraySpec);
        case Declaration::Member:      return col_index(MemberCol::ArraySpec);
        default:                       return -1;
    }
}
inline bool is_array_spec_column(Declaration kind, int col) noexcept {
    const int arr_col = decl_array_spec_cell(kind);
    return arr_col >= 0 && col == arr_col;
}
inline bool is_decl_name_column(Declaration kind, int col) noexcept {
    return col == kDeclNameCol && kind != Declaration::None && kind != Declaration::Attribute && !dll_span_row(kind);
}
inline bool is_decl_type_column(Declaration kind, int col) noexcept {
    switch (kind) {
        case Declaration::Class:       return col == col_index(ClassCol::BaseClass);
        case Declaration::AssemblyVar: return col == col_index(AssemblyVarCol::Type);
        case Declaration::Sub:         return col == col_index(SubCol::ReturnType);
        case Declaration::Param:       return col == col_index(ParamCol::Type);
        case Declaration::Local:       return col == col_index(LocalCol::Type);
        case Declaration::Global:      return col == col_index(GlobalCol::Type);
        case Declaration::Member:      return col == col_index(MemberCol::Type);
        case Declaration::DllCmd:      return col == col_index(DllCmdCol::ReturnType);
        case Declaration::DllParam:    return col == col_index(DllParamCol::Type);
        default:                       return false;
    }
}
inline bool is_decl_value_column(Declaration kind, int col) noexcept {
    return (kind == Declaration::Constant && col == col_index(ConstantCol::Value)) ||
           (kind == Declaration::Resource && col == col_index(ResourceCol::Content));
}
struct DeclarationRow {
    Declaration kind = Declaration::None;
    Declaration host_kind = Declaration::None;
    int table = -1;
    bool heading = false;
    bool starts_page = false;
    bool in_class = false;
    int number = 0;
    bool directive = false;
    bool sub_folded = false;
    // 合成空落点行（blank_landing，editable == false）在 source_lines 中的精确物化插入点与缩进层级
    size_t synthetic_insert_line = std::string::npos;
    int    synthetic_indent_level = -1;
};
using ColumnWidths = std::array<float, 8>;
struct SourceDocument {
    bool source_bom = false;
    std::vector<SourceLine> source_lines;
    std::vector<DeclarationRow> declarations;
    std::vector<ColumnWidths> table_widths;
    std::vector<std::vector<Cell>> rows;
    std::vector<Flow> flows;
    std::vector<int> indents;
    std::vector<uint32_t> row_flags;
};

bool is_decl_ident_codepoint(uint32_t cp);
std::string normalize_array_spec_input(std::string_view input, bool strip_outer_quotes = false);
bool is_valid_array_spec(std::string_view value);
bool is_valid_decl_name(std::string_view value);
const SourceBlock* source_marker(const std::vector<SourceBlock>& grammar, std::string_view text,
                                 SourceRole& role);
bool parse_code_source(std::string_view text, SourceDocument& document, int32_t& line_number,
                       const std::vector<SourceBlock>& grammar);
int32_t invalid_source_cell(const SourceDocument& document, const std::vector<SourceBlock>& grammar,
                            int row, int col, std::string_view value);
std::string serialize_source(const SourceDocument& document, int row = -1, int col = -1,
                             std::string_view draft = {});

} // namespace algui::code_editor
