#pragma once

#include "code_editor_internal.h"

namespace algui::code_editor {

bool condition_matches(std::string_view text, std::string_view word);
std::string build_flow_block_insertion(const SourceBlock& rule, std::string_view eol,
                                       std::string_view indent, std::string_view body_indent,
                                       bool is_do_while, std::string_view do_while_cond,
                                       bool add_trailing_eof_indent);
bool insert_switch_case_before_fallback(alg_widget self, CodeEditor& editor,
                                        const Flow& enclosing, int row, size_t index,
                                        const std::string& branch_stmt,
                                        bool start_edit, bool bare_added_parens,
                                        bool focus_widget);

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

std::vector<SourceFlowBlock> collect_source_flow_blocks(const std::vector<std::string>& lines,
                                                        const std::vector<SourceBlock>& grammar);
std::vector<std::string> repair_source_boundaries(const std::vector<std::string>& input,
                                                  const std::vector<SourceBlock>& grammar);

} // namespace source_delete

} // namespace algui::code_editor
