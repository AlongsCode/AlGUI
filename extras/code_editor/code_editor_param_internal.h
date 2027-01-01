#pragma once

#include "code_editor_internal.h"

namespace algui::code_editor {

bool is_path_prefix(const ParamPath& prefix, const ParamPath& full);
void param_table_headers(const ExpandedParamTable& tbl, std::string& out_hdr0, std::string_view& out_hdr2);
std::string format_simple_param_prefix(ExpandedParamTable::TableKind kind, const std::string& name);
void collect_unexpanded_param_paths(const ExpandedParamTable& node,
                                    const std::set<ParamPath>& expanded,
                                    std::vector<ParamPath>& out);

} // namespace algui::code_editor
