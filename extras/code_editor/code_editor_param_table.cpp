#include "code_editor_param_internal.h"

#include "../base/edit_line.h"

#include <cmath>
#include <cstring>

namespace algui::code_editor {

bool validate_param_meta(algui_code_param_meta& meta) {
    if (meta.struct_size != sizeof(meta)) return false;
    meta.name_utf8[sizeof(meta.name_utf8) - 1] = '\0';
    meta.type_utf8[sizeof(meta.type_utf8) - 1] = '\0';
    meta.flags_utf8[sizeof(meta.flags_utf8) - 1] = '\0';
    meta.remark_utf8[sizeof(meta.remark_utf8) - 1] = '\0';
    const int32_t ac = (meta.attr_count < 0) ? 0 : meta.attr_count;
    meta.attr_count = (ac > ALGUI_CODE_PARAM_ATTR_MAX) ? ALGUI_CODE_PARAM_ATTR_MAX : ac;
    for (int32_t ai = 0; ai < meta.attr_count; ++ai) {
        meta.attrs[ai].name_utf8[sizeof(meta.attrs[ai].name_utf8) - 1] = '\0';
        meta.attrs[ai].value_utf8[sizeof(meta.attrs[ai].value_utf8) - 1] = '\0';
    }
    return true;
}

std::string format_param_type_flags(const ParamMetaEntry& m) {
    std::string out = m.type;
    if (!m.flags.empty()) {
        if (!out.empty()) out += " / ";
        out += m.flags;
    } else if (m.optional) {
        if (!out.empty()) out += " / ";
        out += "可空";
    }
    return out;
}

namespace {

bool is_non_expandable_zero_arg_keyword(std::string_view callee) noexcept {
    return callee == "返回" || callee == "结束" || callee == "跳出循环" || callee == "到循环尾" ||
           callee == "计次循环尾" || callee == "判断循环尾" || callee == "变量循环尾" ||
           callee == "循环判断首" || callee == "如果" || callee == "如果真" ||
           callee == "判断开始" || callee == "判断" || callee == "否则" || callee == "默认" ||
           callee == "条件判断开始" || callee == "条件判断" ||
           callee == "尝试" || callee == "出错" || callee == "并发";
}

std::string infer_json_value_type_label(std::string_view raw) {
    const std::string_view s = trim_source(raw);
    if (s.empty() || s == "空" || s == "null" || s == "NULL") return "空 (null)";
    if ((s.front() == '"' && s.size() >= 2 && s.back() == '"') ||
        (s.starts_with("“") && s.size() >= 6 && s.ends_with("”"))) return "文本型";
    if (s == "真" || s == "假") return "逻辑型";
    if (s.front() == '{' || s.starts_with("｛")) return "JSON对象";
    if (s.front() == '[' || s.starts_with("［")) return "JSON数组";
    size_t idx = (s.front() == '-' || s.front() == '+') ? 1u : 0u;
    if (idx < s.size() && s[idx] >= '0' && s[idx] <= '9') {
        bool has_dot = false;
        bool all_num = true;
        for (size_t i = idx; i < s.size(); ++i) {
            if (s[i] == '.' && !has_dot) { has_dot = true; continue; }
            if (s[i] < '0' || s[i] > '9') { all_num = false; break; }
        }
        if (all_num) return has_dot ? "小数型" : "整数型";
    }
    return "表达式";
}

bool resolve_param_table_expr(alg_widget self, const CodeEditor& editor, int row,
                              std::string_view expr, const ParamPath& path, int depth,
                              float left_x, float top_y, ExpandedParamTable& out) {
    out = {};
    if (depth > kMaxParamExpandDepth) return false;
    ParsedCall call;
    if (!parse_statement_call(expr, call, depth == 0)) return false;

    out.parent_row = row;
    out.depth = depth;
    out.path = path;
    out.callee = call.callee;
    out.is_infix = (call.kind == ParsedCall::Kind::Infix);
    out.kind = (call.kind == ParsedCall::Kind::JsonObject) ? ExpandedParamTable::TableKind::JsonObject
             : (call.kind == ParsedCall::Kind::JsonArray)  ? ExpandedParamTable::TableKind::JsonArray
             : (call.kind == ParsedCall::Kind::Infix)      ? ExpandedParamTable::TableKind::Infix
                                                           : ExpandedParamTable::TableKind::Call;
    out.open_paren_byte = static_cast<int32_t>(call.open_paren_byte);

    int meta_count = 0;
    int32_t variadic = 0;
    constexpr int kMaxParams = 64;
    std::array<algui_code_param_meta, kMaxParams> raw_meta{};
    for (auto& m : raw_meta) m.struct_size = sizeof(algui_code_param_meta);
    const bool is_json_tbl = (out.kind == ExpandedParamTable::TableKind::JsonObject ||
                              out.kind == ExpandedParamTable::TableKind::JsonArray);
    if (!is_json_tbl && editor.param_provider) {
        const std::string expr_s(expr);
        const int32_t total = editor.param_provider(
            self, row, expr_s.c_str(), call.callee.c_str(), out.open_paren_byte,
            raw_meta.data(), kMaxParams, &variadic, editor.param_provider_user);
        if (total > 0) meta_count = std::min<int>(total, kMaxParams);
        for (int i = 0; i < meta_count; ++i) {
            if (!validate_param_meta(raw_meta[static_cast<size_t>(i)])) return false;
        }
    }
    out.base_meta_count = is_json_tbl ? 1 : meta_count;
    out.variadic = is_json_tbl ? true : (out.is_infix ? call.variadic_op : (variadic != 0));

    const int total_params = std::max<int>(meta_count, static_cast<int>(call.args.size()));
    if (total_params <= 0) return false;

    out.meta.resize(static_cast<size_t>(total_params));
    out.values.resize(static_cast<size_t>(total_params));
    out.can_expand.assign(static_cast<size_t>(total_params), 0u);
    out.children.resize(static_cast<size_t>(total_params));
    out.param_row_offsets.assign(static_cast<size_t>(total_params), 0.0f);
    out.param_value_offsets.assign(static_cast<size_t>(total_params), 0.0f);
    out.simple_mode =
        (alg_widget_style_number(self, ALGUI_CODE_PARAM_EXPAND_STYLE, 0.0f, ALG_STYLE_ANY_STATE) < 0.5f);
    out.show_arg_names =
        (alg_widget_style_number(self, "code-show-argument-names", 1.0f, ALG_STYLE_ANY_STATE) != 0.0f);
    auto sanitize_single_line_remark = [](std::string_view raw) -> std::string {
        std::string s;
        s.reserve(raw.size());
        bool prev_space = true;
        for (char ch : raw) {
            if (ch == '\r' || ch == '\n' || ch == '\t' || ch == ' ') {
                if (!prev_space) {
                    s.push_back(' ');
                    prev_space = true;
                }
            } else {
                s.push_back(ch);
                prev_space = false;
            }
        }
        while (!s.empty() && s.back() == ' ') s.pop_back();
        return s;
    };

    for (int i = 0; i < total_params; ++i) {
        auto& dst = out.meta[static_cast<size_t>(i)];
        if (static_cast<size_t>(i) < call.args.size()) {
            out.values[static_cast<size_t>(i)] = call.args[static_cast<size_t>(i)].text;
        }
        if (out.kind == ExpandedParamTable::TableKind::JsonObject) {
            dst.name = (static_cast<size_t>(i) < call.keys.size())
                ? call.keys[static_cast<size_t>(i)]
                : ("键" + std::to_string(i + 1));
            dst.type = infer_json_value_type_label(out.values[static_cast<size_t>(i)]);
            dst.remark = "点击键名/键值可直接编辑";
            dst.optional = false;
        } else if (out.kind == ExpandedParamTable::TableKind::JsonArray) {
            dst.name = "[" + std::to_string(i) + "]";
            dst.type = infer_json_value_type_label(out.values[static_cast<size_t>(i)]);
            dst.remark = "基础类型或嵌套 JSON";
            dst.optional = false;
        } else if (i < meta_count) {
            const auto& src = raw_meta[static_cast<size_t>(i)];
            dst.name = src.name_utf8[0] ? src.name_utf8 : ("参数" + std::to_string(i + 1));
            dst.type = src.type_utf8;
            dst.flags = src.flags_utf8;
            dst.remark = sanitize_single_line_remark(src.remark_utf8);
            dst.optional = (src.optional != 0);
            for (int32_t ai = 0; ai < src.attr_count && ai < ALGUI_CODE_PARAM_ATTR_MAX; ++ai) {
                dst.attrs.emplace_back(sanitize_single_line_remark(src.attrs[ai].name_utf8),
                                       sanitize_single_line_remark(src.attrs[ai].value_utf8));
            }
        } else if (out.variadic && meta_count > 0) {
            const auto& tmpl = out.meta[static_cast<size_t>(meta_count - 1)];
            dst.name = tmpl.name + " " + std::to_string(i - meta_count + 2);
            dst.type = tmpl.type;
            dst.flags = tmpl.flags.empty() ? "可空" : tmpl.flags;
            dst.remark = tmpl.remark;
            dst.optional = true;
        } else {
            dst.name = "参数" + std::to_string(i + 1);
            dst.optional = false;
        }
    }

    std::string live_param_buf;
    int live_param_idx = -1;
    const bool live_is_key = editor.editing_param && editor.editing_param_key;
    if (editor.editing_param && editor.active_param_row == row && editor.input.widget &&
        editor.active_param_path.size() == path.size() + 1 &&
        is_path_prefix(path, editor.active_param_path)) {
        live_param_idx = editor.active_param_path.back();
        live_param_buf = read_live_edit_with_preedit(editor.input.widget);
    }

    for (int i = 0; i < total_params; ++i) {
        const std::string& val = out.values[static_cast<size_t>(i)];
        if (depth < kMaxParamExpandDepth && !val.empty() &&
            can_expand_call_expr(self, editor, row, val, true, false)) {
            out.can_expand[static_cast<size_t>(i)] = 1u;
        }
    }

    if (out.simple_mode) {
        const float toggle_w = 0.0f;
        const bool show_prefix = out.show_arg_names || (out.kind == ExpandedParamTable::TableKind::JsonObject);
        float max_pfx_w = 0.0f;
        float max_val_w = 150.0f;
        float max_row_w = 160.0f;
        for (int i = 0; i < total_params; ++i) {
            float pfx_w = 0.0f;
            if (show_prefix) {
                const std::string& key_for_w = (i == live_param_idx && live_is_key)
                    ? live_param_buf : out.meta[static_cast<size_t>(i)].name;
                if (!key_for_w.empty()) {
                    pfx_w = table_text_width(self, format_simple_param_prefix(out.kind, key_for_w));
                }
            }
            out.param_value_offsets[static_cast<size_t>(i)] = toggle_w + pfx_w;
            const std::string& val_for_w = (i == live_param_idx && !live_is_key)
                ? live_param_buf : out.values[static_cast<size_t>(i)];
            const float val_w = std::max(150.0f, table_text_width(self, val_for_w) + 34.0f);
            max_pfx_w = std::max(max_pfx_w, pfx_w);
            max_val_w = std::max(max_val_w, val_w);
            max_row_w = std::max(max_row_w, out.param_value_offsets[static_cast<size_t>(i)] + val_w);
        }
        out.col_widths = {toggle_w, max_pfx_w, std::min(max_val_w, 640.0f), 0.0f};
        out.total_w = max_row_w;
        out.header_h = 0.0f;
        out.row_h = std::max(16.0f, editor.metrics.stmt_row_h + 2.0f);
    } else {
        std::string hdr0;
        std::string_view hdr2;
        param_table_headers(out, hdr0, hdr2);
        float w0 = std::max(out.kind == ExpandedParamTable::TableKind::JsonObject ? 128.0f : 96.0f,
                            table_text_width(self, hdr0) + 28.0f);
        float w1 = std::max(96.0f, table_text_width(self, "类型") + 20.0f);
        float w2 = std::max(168.0f, table_text_width(self, hdr2) + 28.0f);
        float w3 = std::max(out.variadic ? 164.0f : 150.0f, table_text_width(self, "备注") + 24.0f);
        for (int i = 0; i < total_params; ++i) {
            const std::string& key_for_w = (i == live_param_idx && live_is_key) ? live_param_buf : out.meta[static_cast<size_t>(i)].name;
            w0 = std::max(w0, table_text_width(self, key_for_w) + 38.0f);
            w1 = std::max(w1, table_text_width(self, format_param_type_flags(out.meta[static_cast<size_t>(i)])) + 18.0f);
            const std::string& val_for_w = (i == live_param_idx && !live_is_key) ? live_param_buf : out.values[static_cast<size_t>(i)];
            w2 = std::max(w2, table_text_width(self, val_for_w) + 34.0f);
            w3 = std::max(w3, table_text_width(self, out.meta[static_cast<size_t>(i)].remark) + 22.0f);
        }
        out.col_widths = {
            std::min(w0, 220.0f),
            std::min(w1, 220.0f),
            std::min(w2, 460.0f),
            std::min(w3, 560.0f)
        };
        out.total_w = out.col_widths[0] + out.col_widths[1] + out.col_widths[2] + out.col_widths[3];
        out.param_value_offsets.assign(static_cast<size_t>(total_params), out.col_widths[0] + out.col_widths[1]);
        out.header_h = std::max(20.0f, editor.metrics.table_row_h);
        out.row_h = std::max(22.0f, editor.metrics.table_row_h + 2.0f);
    }
    out.left_x = left_x;
    out.top_y = top_y;

    float cur_rel_y = out.header_h;
    float max_right = left_x + out.total_w;
    const float nested_indent = out.simple_mode ? kIndent : 20.0f;
    const float nested_top_gap = out.simple_mode ? 2.0f : 4.0f;
    const float nested_bottom_gap = out.simple_mode ? 0.0f : 6.0f;

    for (int i = 0; i < total_params; ++i) {
        out.param_row_offsets[static_cast<size_t>(i)] = cur_rel_y;
        cur_rel_y += out.row_h;
        if (out.can_expand[static_cast<size_t>(i)] != 0) {
            const std::string& val = out.values[static_cast<size_t>(i)];
            ParamPath child_path = path;
            child_path.push_back(i);
            if (is_param_path_expanded(editor, row, child_path)) {
                auto child = std::make_unique<ExpandedParamTable>();
                if (resolve_param_table_expr(self, editor, row, val, child_path, depth + 1,
                                             left_x + nested_indent,
                                             top_y + cur_rel_y + nested_top_gap, *child)) {
                    cur_rel_y += nested_top_gap + child->total_h + nested_bottom_gap;
                    max_right = std::max(max_right, child->subtree_right_x + (out.simple_mode ? 0.0f : 10.0f));
                    out.children[static_cast<size_t>(i)] = std::move(child);
                }
            }
        }
    }
    out.total_h = cur_rel_y;
    out.subtree_right_x = max_right;
    return true;
}

} // namespace

bool is_path_prefix(const ParamPath& prefix, const ParamPath& full) {
    if (prefix.size() > full.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (prefix[i] != full[i]) return false;
    }
    return true;
}

void param_table_headers(const ExpandedParamTable& tbl, std::string& out_hdr0, std::string_view& out_hdr2) {
    const bool is_json_obj = (tbl.kind == ExpandedParamTable::TableKind::JsonObject);
    const bool is_json_arr = (tbl.kind == ExpandedParamTable::TableKind::JsonArray);
    out_hdr0 = is_json_obj ? "键名 · JSON对象" :
               is_json_arr ? "索引 · JSON数组" :
               (((tbl.depth > 0 || tbl.is_infix) && !tbl.callee.empty()) ? ("参数名 · " + tbl.callee) : "参数名");
    out_hdr2 = is_json_obj ? "键值" : (is_json_arr ? "元素值" : "参数值");
}

std::string format_simple_param_prefix(ExpandedParamTable::TableKind kind, const std::string& name) {
    if (name.empty()) return {};
    if (kind == ExpandedParamTable::TableKind::JsonObject) return name + ": ";
    return "※" + name + "： ";
}

void collect_unexpanded_param_paths(const ExpandedParamTable& node,
                                    const std::set<ParamPath>& expanded,
                                    std::vector<ParamPath>& out) {
    if (static_cast<int>(node.path.size()) >= kMaxParamExpandDepth) return;
    for (size_t i = 0; i < node.can_expand.size(); ++i) {
        ParamPath child = node.path;
        child.push_back(static_cast<int>(i));
        if (node.can_expand[i] != 0 && expanded.find(child) == expanded.end()) {
            out.push_back(child);
        }
        if (i < node.children.size() && node.children[i]) {
            collect_unexpanded_param_paths(*node.children[i], expanded, out);
        }
    }
}

bool is_param_root_expanded(const CodeEditor& editor, int row) {
    const auto it = editor.expanded_param_paths.find(row);
    return it != editor.expanded_param_paths.end() && it->second.count(ParamPath{}) != 0;
}

bool is_param_path_expanded(const CodeEditor& editor, int row, const ParamPath& path) {
    const auto it = editor.expanded_param_paths.find(row);
    return it != editor.expanded_param_paths.end() && it->second.count(path) != 0;
}

bool can_expand_call_expr(alg_widget self, const CodeEditor& editor, int row,
                          std::string_view expr, bool allow_zero_arg_flow_kw,
                          bool top_level_stmt) {
    ParsedCall call;
    if (!parse_statement_call(expr, call, top_level_stmt)) return false;
    if (!call.args.empty()) return true;
    if (!allow_zero_arg_flow_kw && is_non_expandable_zero_arg_keyword(call.callee)) return false;
    if (self && editor.param_provider) {
        const std::string expr_s(expr);
        const int32_t total = editor.param_provider(
            self, row, expr_s.c_str(), call.callee.c_str(),
            static_cast<int32_t>(call.open_paren_byte), nullptr, 0, nullptr,
            editor.param_provider_user);
        return total > 0;
    }
    return false;
}

bool can_expand_call_live(alg_widget self, const CodeEditor& editor, int row) {
    if (!editor.source_mode || row < 0 || row >= static_cast<int>(editor.rows.size())) return false;
    if (static_cast<size_t>(row) >= editor.declarations.size() ||
        editor.declarations[static_cast<size_t>(row)].kind != Declaration::None) {
        return false;
    }
    if (editor.rows[static_cast<size_t>(row)].empty() ||
        !editor.rows[static_cast<size_t>(row)][0].editable) {
        return false;
    }
    return can_expand_call_expr(self, editor, row, editor.rows[static_cast<size_t>(row)][0].text, false);
}

bool can_expand_call(const CodeEditor& editor, int row) {
    if (!editor.source_mode || row < 0 || row >= static_cast<int>(editor.rows.size())) return false;
    if (static_cast<size_t>(row) >= editor.declarations.size() ||
        editor.declarations[static_cast<size_t>(row)].kind != Declaration::None) {
        return false;
    }
    if (editor.rows[static_cast<size_t>(row)].empty() ||
        !editor.rows[static_cast<size_t>(row)][0].editable) {
        return false;
    }
    if (!editor.layout_dirty && static_cast<size_t>(row) < editor.row_can_expand.size()) {
        uint8_t& cached = editor.row_can_expand[static_cast<size_t>(row)];
        if (cached == 2u) {
            cached = can_expand_call_expr(editor.self_widget, editor, row,
                                          editor.rows[static_cast<size_t>(row)][0].text, false) ? 1u : 0u;
        }
        return cached != 0;
    }
    ParsedCall call;
    return parse_statement_call(editor.rows[static_cast<size_t>(row)][0].text, call) && !call.args.empty();
}

ExpandedParamTable* find_param_table_node(ExpandedParamTable& root, const ParamPath& table_path) {
    ExpandedParamTable* cur = &root;
    for (int idx : table_path) {
        if (idx < 0 || static_cast<size_t>(idx) >= cur->children.size() ||
            !cur->children[static_cast<size_t>(idx)]) {
            return nullptr;
        }
        cur = cur->children[static_cast<size_t>(idx)].get();
    }
    return cur;
}

const ExpandedParamTable* find_param_table_node(const ExpandedParamTable& root, const ParamPath& table_path) {
    const ExpandedParamTable* cur = &root;
    for (int idx : table_path) {
        if (idx < 0 || static_cast<size_t>(idx) >= cur->children.size() ||
            !cur->children[static_cast<size_t>(idx)]) {
            return nullptr;
        }
        cur = cur->children[static_cast<size_t>(idx)].get();
    }
    return cur;
}

bool find_param_table_and_index(ExpandedParamTable& root, const ParamPath& full_path,
                                ExpandedParamTable*& out_tbl, int& out_idx) {
    if (full_path.empty()) return false;
    ExpandedParamTable* cur = &root;
    for (size_t i = 0; i + 1 < full_path.size(); ++i) {
        const int idx = full_path[i];
        if (idx < 0 || static_cast<size_t>(idx) >= cur->children.size() ||
            !cur->children[static_cast<size_t>(idx)]) {
            return false;
        }
        cur = cur->children[static_cast<size_t>(idx)].get();
    }
    const int leaf = full_path.back();
    if (leaf < 0 || static_cast<size_t>(leaf) >= cur->values.size()) return false;
    out_tbl = cur;
    out_idx = leaf;
    return true;
}

bool find_param_table_and_index(const ExpandedParamTable& root, const ParamPath& full_path,
                                const ExpandedParamTable*& out_tbl, int& out_idx) {
    if (full_path.empty()) return false;
    const ExpandedParamTable* cur = &root;
    for (size_t i = 0; i + 1 < full_path.size(); ++i) {
        const int idx = full_path[i];
        if (idx < 0 || static_cast<size_t>(idx) >= cur->children.size() ||
            !cur->children[static_cast<size_t>(idx)]) {
            return false;
        }
        cur = cur->children[static_cast<size_t>(idx)].get();
    }
    const int leaf = full_path.back();
    if (leaf < 0 || static_cast<size_t>(leaf) >= cur->values.size()) return false;
    out_tbl = cur;
    out_idx = leaf;
    return true;
}

int32_t count_param_table_visible_rows(const ExpandedParamTable& tbl) {
    int32_t total = (tbl.simple_mode ? 0 : 1) + static_cast<int32_t>(tbl.values.size());
    for (const auto& ch : tbl.children) {
        if (ch) total += count_param_table_visible_rows(*ch);
    }
    return total;
}

void collect_visible_param_paths(const ExpandedParamTable& tbl, std::vector<ParamPath>& out) {
    for (size_t k = 0; k < tbl.values.size(); ++k) {
        ParamPath p = tbl.path;
        p.push_back(static_cast<int>(k));
        out.push_back(p);
        if (k < tbl.children.size() && tbl.children[k]) {
            collect_visible_param_paths(*tbl.children[k], out);
        }
    }
}

void collect_valid_expanded_paths(const ExpandedParamTable& tbl, std::set<ParamPath>& valid) {
    valid.insert(tbl.path);
    for (const auto& ch : tbl.children) {
        if (ch) collect_valid_expanded_paths(*ch, valid);
    }
}

bool resolve_param_table(alg_widget self, const CodeEditor& editor, int row, ExpandedParamTable& out,
                         float left_x, float top_y) {
    out = {};
    if (!can_expand_call_live(self, editor, row)) return false;
    const std::string& stmt = editor.rows[static_cast<size_t>(row)][0].text;
    return resolve_param_table_expr(self, editor, row, stmt, ParamPath{}, 0, left_x, top_y, out);
}

float param_gutter_strip_x(const CodeEditor& editor, const alg_rect& body) {
    return body.x + 22.0f + editor.number_gutter;
}

float param_gutter_strip_w(const CodeEditor& editor) {
    return editor.fold_gutter > 0.0f ? editor.fold_gutter : 16.0f;
}

int param_toggle_caret_row(const CodeEditor& editor) {
    if (editor.editing_param && editor.active_param_row >= 0) return editor.active_param_row;
    if (editor.row >= 0) return editor.row;
    return editor.active_row;
}

bool is_param_toggle_visible(const CodeEditor& editor, int row) {
    if (is_param_root_expanded(editor, row)) return true;
    return row >= 0 && row == param_toggle_caret_row(editor);
}

bool param_toggle_rect_of(CodeEditor& editor, const alg_rect& body, int row, alg_rect& out_rect) {
    if (!editor.source_mode || row < 0 || row >= static_cast<int>(editor.slots.size())) return false;
    const int slot = editor.slots[static_cast<size_t>(row)];
    if (slot < 0) return false;
    // 先检查可见性，避免对隐藏行触发 IDE 回调。
    if (!is_param_toggle_visible(editor, row)) return false;
    if (is_foldable_row(editor, row) || !can_expand_call(editor, row)) return false;
    const alg_rect bounds = row_rect(editor, body, slot);
    const float fx = param_gutter_strip_x(editor, body);
    const float fw = param_gutter_strip_w(editor);
    constexpr float kBox = 11.0f;
    out_rect = {
        std::floor(fx + (fw - kBox) * 0.5f),
        std::floor(bounds.y + (bounds.h - kBox) * 0.5f),
        kBox,
        kBox
    };
    return true;
}

float param_table_card_width(const ExpandedParamTable& tbl) {
    return std::max(tbl.total_w, tbl.subtree_right_x - tbl.left_x);
}

alg_rect param_table_rect_of(const CodeEditor& editor, const alg_rect& body,
                             const ExpandedParamTable& tbl) {
    const float lead = source_code_lead(editor, body);
    return {
        body.x + lead + tbl.left_x - editor.viewport.x,
        body.y + tbl.top_y - editor.viewport.y,
        param_table_card_width(tbl),
        tbl.total_h
    };
}

float param_row_offset_of(const ExpandedParamTable& tbl, int param_index) {
    if (param_index >= 0 && static_cast<size_t>(param_index) < tbl.param_row_offsets.size()) {
        return tbl.param_row_offsets[static_cast<size_t>(param_index)];
    }
    return tbl.header_h + static_cast<float>(param_index) * tbl.row_h;
}

alg_rect param_child_toggle_rect(const CodeEditor& editor, const alg_rect& body,
                                 const ExpandedParamTable& tbl, int param_index) {
    const alg_rect tr = param_table_rect_of(editor, body, tbl);
    const float ry = tr.y + param_row_offset_of(tbl, param_index);
    constexpr float kBox = 11.0f;
    if (tbl.simple_mode) {
        const float fx = param_gutter_strip_x(editor, body);
        const float fw = param_gutter_strip_w(editor);
        return {
            std::floor(fx + (fw - kBox) * 0.5f),
            std::floor(ry + (tbl.row_h - kBox) * 0.5f),
            kBox,
            kBox
        };
    }
    return {
        std::floor(tr.x + 7.0f),
        std::floor(ry + (tbl.row_h - kBox) * 0.5f),
        kBox,
        kBox
    };
}

alg_rect param_key_cell_rect(const CodeEditor& editor, const alg_rect& body,
                             const ExpandedParamTable& tbl, int param_index) {
    const alg_rect tr = param_table_rect_of(editor, body, tbl);
    const float y = tr.y + param_row_offset_of(tbl, param_index);
    if (tbl.simple_mode) {
        const float off = (param_index >= 0 && static_cast<size_t>(param_index) < tbl.param_value_offsets.size())
            ? tbl.param_value_offsets[static_cast<size_t>(param_index)]
            : tbl.col_widths[0];
        const float kx = tr.x + tbl.col_widths[0] + 2.0f;
        return {
            kx,
            y,
            std::max(16.0f, off - tbl.col_widths[0] + 2.0f),
            std::max(12.0f, tbl.row_h)
        };
    }
    return {
        tr.x + 21.0f,
        y + 1.0f,
        std::max(16.0f, tbl.col_widths[0] - 24.0f),
        std::max(12.0f, tbl.row_h - 2.0f)
    };
}

alg_rect param_value_cell_rect(const CodeEditor& editor, const alg_rect& body,
                               const ExpandedParamTable& tbl, int param_index) {
    const alg_rect tr = param_table_rect_of(editor, body, tbl);
    const float y = tr.y + param_row_offset_of(tbl, param_index);
    if (tbl.simple_mode) {
        const float off = (param_index >= 0 && static_cast<size_t>(param_index) < tbl.param_value_offsets.size())
            ? tbl.param_value_offsets[static_cast<size_t>(param_index)]
            : tbl.col_widths[0];
        const float vx = tr.x + off;
        return {
            vx,
            y + 1.0f,
            std::max(120.0f, tr.x + tbl.total_w - vx),
            std::max(12.0f, tbl.row_h - 2.0f)
        };
    }
    const float x = tr.x + tbl.col_widths[0] + tbl.col_widths[1];
    return {
        x + 2.0f,
        y + 1.0f,
        std::max(8.0f, tbl.col_widths[2] - 4.0f),
        std::max(12.0f, tbl.row_h - 2.0f)
    };
}

ParamHitResult hit_test_param_table(const CodeEditor& editor, const alg_rect& body,
                                    const ExpandedParamTable& tbl, float px, float py) {
    const alg_rect tr = param_table_rect_of(editor, body, tbl);
    if (py < tr.y || py >= tr.y + tr.h) return {};
    if (tbl.simple_mode) {
        for (size_t k = 0; k < tbl.values.size(); ++k) {
            if (k < tbl.children.size() && tbl.children[k]) {
                const ParamHitResult sub = hit_test_param_table(editor, body, *tbl.children[k], px, py);
                if (sub.kind != ParamHitResult::Kind::None) return sub;
            }
            const float ry = tr.y + param_row_offset_of(tbl, static_cast<int>(k));
            if (py >= ry && py < ry + tbl.row_h) {
                ParamPath item_path = tbl.path;
                item_path.push_back(static_cast<int>(k));
                if (k < tbl.can_expand.size() && tbl.can_expand[k] != 0) {
                    const alg_rect tbox = param_child_toggle_rect(editor, body, tbl, static_cast<int>(k));
                    if (px >= tbox.x - 4.0f && px <= tbox.x + tbox.w + 5.0f) {
                        return {ParamHitResult::Kind::Toggle, std::move(item_path), 0.0f};
                    }
                }
                if (px < tr.x) return {};
                const float pad = 2.0f;
                if (tbl.kind == ExpandedParamTable::TableKind::JsonObject) {
                    const alg_rect kr = param_key_cell_rect(editor, body, tbl, static_cast<int>(k));
                    if (px >= kr.x && px <= kr.x + kr.w) {
                        return {ParamHitResult::Kind::KeyCell, std::move(item_path), px - kr.x - pad};
                    }
                }
                const alg_rect vr = param_value_cell_rect(editor, body, tbl, static_cast<int>(k));
                if (px < vr.x) {
                    // 经典简单展开：点击“※参数名：”前缀区域只选中参数名（供提示页显示当前参数注释），不进入值编辑。
                    return {ParamHitResult::Kind::ParamLabelCell, std::move(item_path), 0.0f};
                }
                const float lx = (px >= vr.x && px <= vr.x + vr.w) ? (px - vr.x - pad) : 1e6f;
                return {ParamHitResult::Kind::ValueCell, std::move(item_path), lx};
            }
        }
        return {};
    }
    if (px < tr.x || px >= tr.x + tr.w) {
        return {};
    }
    for (size_t k = 0; k < tbl.values.size(); ++k) {
        if (k < tbl.children.size() && tbl.children[k]) {
            const ParamHitResult sub = hit_test_param_table(editor, body, *tbl.children[k], px, py);
            if (sub.kind != ParamHitResult::Kind::None) return sub;
        }
        const float ry = tr.y + param_row_offset_of(tbl, static_cast<int>(k));
        if (py >= ry && py < ry + tbl.row_h) {
            ParamPath item_path = tbl.path;
            item_path.push_back(static_cast<int>(k));
            if (k < tbl.can_expand.size() && tbl.can_expand[k] != 0) {
                const alg_rect tbox = param_child_toggle_rect(editor, body, tbl, static_cast<int>(k));
                if (px >= tbox.x - 4.0f && px <= tbox.x + tbox.w + 5.0f) {
                    return {ParamHitResult::Kind::Toggle, std::move(item_path), 0.0f};
                }
            }
            const float pad = tbl.simple_mode ? 2.0f : 5.0f;
            if (tbl.kind == ExpandedParamTable::TableKind::JsonObject) {
                const alg_rect kr = param_key_cell_rect(editor, body, tbl, static_cast<int>(k));
                if (px >= kr.x && px <= kr.x + kr.w) {
                    return {ParamHitResult::Kind::KeyCell, std::move(item_path), px - kr.x - pad};
                }
            }
            const alg_rect vr = param_value_cell_rect(editor, body, tbl, static_cast<int>(k));
            if (px < vr.x) {
                // 智能参数表：参数名/类型列（值列左侧）点击显示当前参数注释。
                return {ParamHitResult::Kind::ParamLabelCell, std::move(item_path), 0.0f};
            }
            const float lx = (px >= vr.x && px <= vr.x + vr.w) ? (px - vr.x - pad) : 1e6f;
            return {ParamHitResult::Kind::ValueCell, std::move(item_path), lx};
        }
    }
    return {};
}

bool hit_test_param_hover_node(const CodeEditor& editor, const alg_rect& body,
                               const ExpandedParamTable& tbl, float px, float py,
                               std::string& out_callee, int& out_param_idx,
                               int& out_param_col, alg_rect& out_rect) {
    const alg_rect tr = param_table_rect_of(editor, body, tbl);
    if (px < tr.x || px >= tr.x + tr.w || py < tr.y || py >= tr.y + tr.h) return false;
    for (size_t k = 0; k < tbl.values.size(); ++k) {
        if (k < tbl.children.size() && tbl.children[k]) {
            if (hit_test_param_hover_node(editor, body, *tbl.children[k], px, py,
                                          out_callee, out_param_idx, out_param_col, out_rect)) {
                return true;
            }
        }
        const float ry = tr.y + param_row_offset_of(tbl, static_cast<int>(k));
        if (py >= ry && py < ry + tbl.row_h) {
            if (tbl.simple_mode) {
                out_callee = tbl.callee;
                out_param_idx = static_cast<int>(k);
                out_param_col = 0;
                out_rect = {tr.x, ry, tr.w, tbl.row_h};
                return true;
            }
            float x = tr.x;
            for (int c = 0; c < 4; ++c) {
                const float cw = (c == 3)
                    ? std::max(tbl.col_widths[3], tr.w - (x - tr.x))
                    : tbl.col_widths[static_cast<size_t>(c)];
                if (px >= x && px < x + cw) {
                    out_callee = tbl.callee;
                    out_param_idx = static_cast<int>(k);
                    out_param_col = c;
                    out_rect = {x, ry, cw, tbl.row_h};
                    return true;
                }
                x += cw;
            }
            out_callee = tbl.callee;
            out_param_idx = static_cast<int>(k);
            out_param_col = 3;
            out_rect = {tr.x, ry, tr.w, tbl.row_h};
            return true;
        }
    }
    return false;
}

} // namespace algui::code_editor
