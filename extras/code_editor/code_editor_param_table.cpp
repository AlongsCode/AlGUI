#include "code_editor_internal.h"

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

std::vector<std::string_view> split_balanced_top_level(std::string_view inner, bool drop_trailing_empty) {
    std::vector<std::string_view> segs;
    size_t seg_start = 0;
    int pd = 0, bd = 0, cd = 0;
    for (size_t k = 0; k < inner.size();) {
        const size_t ks = k;
        const uint32_t c = decode_codepoint(inner, k);
        const size_t kn = next_codepoint(inner, k);
        if (c == '"' || c == 0x201c) {
            k = skip_easy_string(inner, kn, c, inner.size());
            continue;
        }
        if (c == '(' || c == 0xff08) ++pd;
        else if (c == ')' || c == 0xff09) pd = std::max(0, pd - 1);
        else if (c == '[' || c == 0xff3b) ++bd;
        else if (c == ']' || c == 0xff3d) bd = std::max(0, bd - 1);
        else if (c == '{' || c == 0xff5b) ++cd;
        else if (c == '}' || c == 0xff5d) cd = std::max(0, cd - 1);
        else if ((c == ',' || c == 0xff0c) && pd == 0 && bd == 0 && cd == 0) {
            segs.push_back(trim_source(inner.substr(seg_start, ks - seg_start)));
            seg_start = kn;
        }
        k = kn;
    }
    const std::string_view tail_seg = trim_source(inner.substr(seg_start));
    if (!drop_trailing_empty || !tail_seg.empty() || segs.empty()) {
        segs.push_back(tail_seg);
    }
    return segs;
}

std::string format_json_key_token(std::string_view key) {
    const std::string_view k = trim_source(key);
    if (k.find('"') != std::string_view::npos) {
        return "“" + std::string(k) + "”";
    }
    return "\"" + std::string(k) + "\"";
}

std::string rebuild_call_with_args(std::string_view stmt, const ParsedCall& call,
                                   const std::vector<std::string>& args,
                                   const std::vector<std::string>* keys_override = nullptr) {
    std::string rebuilt;
    rebuilt.reserve(stmt.size() + 32);
    if (call.kind == ParsedCall::Kind::JsonObject) {
        const auto& ks = keys_override ? *keys_override : call.keys;
        rebuilt.append(stmt.data(), call.expr_start_byte);
        if (args.empty()) {
            rebuilt += "{}";
        } else {
            rebuilt += "{ ";
            for (size_t i = 0; i < args.size(); ++i) {
                if (i > 0) rebuilt += ", ";
                const std::string k = (i < ks.size()) ? ks[i] : ("key" + std::to_string(i + 1));
                rebuilt += format_json_key_token(k);
                rebuilt += ": ";
                rebuilt += args[i].empty() ? std::string("空") : args[i];
            }
            rebuilt += " }";
        }
        if (call.expr_end_byte < stmt.size()) {
            rebuilt.append(stmt.data() + call.expr_end_byte, stmt.size() - call.expr_end_byte);
        }
        return rebuilt;
    }
    if (call.kind == ParsedCall::Kind::JsonArray) {
        rebuilt.append(stmt.data(), call.expr_start_byte);
        rebuilt.push_back('[');
        for (size_t i = 0; i < args.size(); ++i) {
            if (i > 0) rebuilt += ", ";
            rebuilt += args[i].empty() ? std::string("空") : args[i];
        }
        rebuilt.push_back(']');
        if (call.expr_end_byte < stmt.size()) {
            rebuilt.append(stmt.data() + call.expr_end_byte, stmt.size() - call.expr_end_byte);
        }
        return rebuilt;
    }
    if (call.kind == ParsedCall::Kind::Infix) {
        rebuilt.append(stmt.data(), call.expr_start_byte);
        for (size_t i = 0; i < args.size(); ++i) {
            if (i > 0) rebuilt += call.op_separator;
            rebuilt += args[i];
        }
        if (call.expr_end_byte < stmt.size()) {
            rebuilt.append(stmt.data() + call.expr_end_byte, stmt.size() - call.expr_end_byte);
        }
        return rebuilt;
    }
    rebuilt.append(stmt.data(), call.open_paren_byte);
    rebuilt.push_back('(');
    for (size_t i = 0; i < args.size(); ++i) {
        if (i > 0) rebuilt += ", ";
        rebuilt += args[i];
    }
    rebuilt.push_back(')');
    const size_t after_close = call.close_paren_byte + call.close_paren_len;
    if (after_close < stmt.size()) rebuilt.append(stmt.data() + after_close, stmt.size() - after_close);
    return rebuilt;
}

bool rewrite_statement_json_key(std::string_view stmt, int param_index,
                                std::string_view new_key, std::string& out_stmt,
                                bool top_level_stmt = true) {
    if (param_index < 0) return false;
    ParsedCall call;
    if (!parse_statement_call(stmt, call, top_level_stmt) ||
        call.kind != ParsedCall::Kind::JsonObject ||
        static_cast<size_t>(param_index) >= call.keys.size()) {
        return false;
    }
    std::vector<std::string> keys = call.keys;
    std::vector<std::string> args;
    args.reserve(call.args.size());
    for (const auto& a : call.args) args.push_back(a.text);
    const std::string k_clean(trim_source(new_key));
    if (k_clean.empty()) return false;
    keys[static_cast<size_t>(param_index)] = k_clean;
    out_stmt = rebuild_call_with_args(stmt, call, args, &keys);
    return true;
}

bool append_statement_call_arg(std::string_view stmt, int min_slots, std::string& out_stmt,
                               bool top_level_stmt = true) {
    if (min_slots <= 0) return false;
    ParsedCall call;
    if (!parse_statement_call(stmt, call, top_level_stmt)) return false;
    std::vector<std::string> args;
    args.reserve(std::max<size_t>(call.args.size() + 1, static_cast<size_t>(min_slots)));
    for (const auto& a : call.args) args.push_back(a.text);
    const size_t target = std::max<size_t>(args.size() + 1, static_cast<size_t>(min_slots));
    args.resize(target);
    if (call.kind == ParsedCall::Kind::JsonObject) {
        std::vector<std::string> keys = call.keys;
        while (keys.size() < target) keys.push_back("键" + std::to_string(keys.size() + 1));
        for (size_t i = call.args.size(); i < target; ++i) {
            if (args[i].empty()) args[i] = "空";
        }
        out_stmt = rebuild_call_with_args(stmt, call, args, &keys);
        return true;
    }
    if (call.kind == ParsedCall::Kind::JsonArray) {
        for (size_t i = call.args.size(); i < target; ++i) {
            if (args[i].empty()) args[i] = "空";
        }
    }
    out_stmt = rebuild_call_with_args(stmt, call, args);
    return true;
}

bool remove_statement_call_arg(std::string_view stmt, int param_index, std::string& out_stmt,
                               bool top_level_stmt = true) {
    if (param_index < 0) return false;
    ParsedCall call;
    if (!parse_statement_call(stmt, call, top_level_stmt)) return false;
    if (static_cast<size_t>(param_index) >= call.args.size()) return false;
    std::vector<std::string> args;
    args.reserve(call.args.size());
    for (const auto& a : call.args) args.push_back(a.text);
    args.erase(args.begin() + param_index);
    if (call.kind == ParsedCall::Kind::JsonObject) {
        std::vector<std::string> keys = call.keys;
        if (static_cast<size_t>(param_index) < keys.size()) keys.erase(keys.begin() + param_index);
        out_stmt = rebuild_call_with_args(stmt, call, args, &keys);
        return true;
    }
    out_stmt = rebuild_call_with_args(stmt, call, args);
    return true;
}

template <typename LeafFn>
bool descend_call_path(std::string_view expr, const ParamPath& path, size_t pos,
                       bool stop_at_end, LeafFn&& on_leaf, std::string& out_expr) {
    const bool is_root = (pos == 0);
    if (stop_at_end) {
        if (pos >= path.size()) return on_leaf(expr, -1, is_root, out_expr);
    } else {
        if (pos >= path.size()) return false;
        const int idx = path[pos];
        if (idx < 0) return false;
        if (pos + 1 == path.size()) return on_leaf(expr, idx, is_root, out_expr);
    }
    const int idx = path[pos];
    if (idx < 0) return false;
    ParsedCall call;
    if (!parse_statement_call(expr, call, is_root)) return false;
    if (static_cast<size_t>(idx) >= call.args.size()) return false;
    std::string child_rewritten;
    if (!descend_call_path(call.args[static_cast<size_t>(idx)].text, path, pos + 1,
                           stop_at_end, on_leaf, child_rewritten)) {
        return false;
    }
    std::vector<std::string> args;
    args.reserve(call.args.size());
    for (const auto& a : call.args) args.push_back(a.text);
    args[static_cast<size_t>(idx)] = std::string(trim_source(child_rewritten));
    out_expr = rebuild_call_with_args(expr, call, args);
    return true;
}

bool is_path_prefix(const ParamPath& prefix, const ParamPath& full) {
    if (prefix.size() > full.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (prefix[i] != full[i]) return false;
    }
    return true;
}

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

void param_table_headers(const ExpandedParamTable& tbl, std::string& out_hdr0, std::string_view& out_hdr2) {
    const bool is_json_obj = (tbl.kind == ExpandedParamTable::TableKind::JsonObject);
    const bool is_json_arr = (tbl.kind == ExpandedParamTable::TableKind::JsonArray);
    out_hdr0 = is_json_obj ? "键名 · JSON对象" :
               is_json_arr ? "索引 · JSON数组" :
               (((tbl.depth > 0 || tbl.is_infix) && !tbl.callee.empty()) ? ("参数名 · " + tbl.callee) : "参数名");
    out_hdr2 = is_json_obj ? "键值" : (is_json_arr ? "元素值" : "参数值");
}

void paint_l_connector(alg_canvas* canvas, float lx, float ly0, float ly1, float rx, alg_color color) {
    if (lx < rx && ly1 > ly0) {
        const alg_rect vseg{lx, ly0, 1.0f, ly1 - ly0 + 1.0f};
        const alg_rect hseg{lx, ly1, rx - lx, 1.0f};
        alg_canvas_fill_rect(canvas, &vseg, color);
        alg_canvas_fill_rect(canvas, &hseg, color);
    }
}

std::string format_simple_param_prefix(ExpandedParamTable::TableKind kind, const std::string& name) {
    if (name.empty()) return {};
    if (kind == ExpandedParamTable::TableKind::JsonObject) return name + ": ";
    return "※" + name + "： ";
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

void paint_param_table_node(alg_widget self, CodeEditor& editor, alg_canvas* canvas,
                            const alg_rect& body, int row, const ExpandedParamTable& tbl,
                            const ResolvedEditorTheme& theme) {
    const alg_rect tr = param_table_rect_of(editor, body, tbl);
    if (tr.y >= body.y + editor.viewport.view_h || tr.y + tr.h <= body.y) return;

    const bool dark = theme.dark;
    const bool odd_depth = (tbl.depth % 2) != 0;
    const alg_color card_bg = dark
        ? (odd_depth ? alg_color{30, 31, 36, 255} : alg_color{34, 34, 38, 255})
        : (odd_depth ? alg_color{245, 247, 252, 255} : alg_color{250, 251, 254, 255});
    const alg_color header_bg = theme.header_override.a ? theme.header_override : dark
        ? (odd_depth ? alg_color{40, 43, 50, 255} : alg_color{44, 44, 50, 255})
        : (odd_depth ? alg_color{228, 234, 246, 255} : alg_color{236, 240, 248, 255});
    const alg_color border_col   = dark ? alg_color{68, 68, 76, 255}  : alg_color{196, 206, 224, 255};
    const alg_color grid_col     = dark ? alg_color{52, 52, 58, 255}  : alg_color{218, 224, 236, 255};
    const alg_color accent_col   = odd_depth
        ? (dark ? alg_color{78, 196, 180, 255} : alg_color{26, 132, 128, 255})
        : (dark ? alg_color{138, 126, 224, 255} : alg_color{86, 73, 176, 255});
    const alg_color header_ink   = theme.param_header_ink;
    const alg_color name_ink     = theme.param_name_ink;
    const alg_color type_ink     = theme.param_type_ink;
    const alg_color remark_ink   = theme.param_remark_ink;
    const alg_color input_bg     = dark ? alg_color{28, 28, 31, 255}  : alg_color{255, 255, 255, 255};
    const alg_color input_border = dark ? alg_color{62, 62, 70, 255}  : alg_color{200, 210, 226, 255};
    const alg_color empty_ink    = dark ? alg_color{114, 116, 126, 255} : alg_color{154, 162, 176, 255};
    const alg_color active_row_bg = theme.active_row_color;
    const alg_color sel_col      = theme.selection_color;
    const alg_color conn_col     = odd_depth
        ? (dark ? alg_color{74, 148, 142, 210} : alg_color{106, 168, 164, 210})
        : (dark ? alg_color{92, 86, 138, 210} : alg_color{148, 142, 198, 210});

    // 卡片底色与表头底色
    alg_canvas_fill_round_rect(canvas, &tr, 4.0f, card_bg);
    const alg_rect hdr_band{tr.x + 1.0f, tr.y + 1.0f, std::max(0.0f, tr.w - 2.0f), tbl.header_h - 1.0f};
    alg_canvas_fill_rect(canvas, &hdr_band, header_bg);

    // 表头文字与表头列分隔线
    const bool is_json_obj = (tbl.kind == ExpandedParamTable::TableKind::JsonObject);
    const bool is_json_arr = (tbl.kind == ExpandedParamTable::TableKind::JsonArray);
    std::string hdr0;
    std::string_view hdr2;
    param_table_headers(tbl, hdr0, hdr2);
    const std::string_view headers[4] = {hdr0, "类型", hdr2, "备注"};
    const char* vhint_text = is_json_obj ? "末行回车追加键值"
                           : is_json_arr ? "末行回车追加元素"
                                         : "末行回车追加参数";
    const bool show_arg_lines = theme.show_argument_lines;
    float cx = tr.x;
    for (int c = 0; c < 4; ++c) {
        const float cw = (c == 3) ? std::max(tbl.col_widths[3], tr.w - (cx - tr.x)) : tbl.col_widths[static_cast<size_t>(c)];
        const alg_rect hlabel{cx + 8.0f, tr.y, std::max(0.0f, cw - 12.0f), tbl.header_h};
        alg_canvas_push_clip_rect(canvas, &hlabel);
        algui_draw_edit_line(canvas, self, headers[c], hlabel, header_ink);
        if (c == 3 && tbl.variadic && cw >= 132.0f) {
            const alg_rect vhint{cx + 44.0f, tr.y, std::max(0.0f, cw - 52.0f), tbl.header_h};
            alg_canvas_draw_text_sized(canvas, self, vhint_text, &vhint, empty_ink,
                                       ALG_ALIGN_RIGHT, ALG_VALIGN_MIDDLE, 10.5f);
        }
        alg_canvas_pop_clip(canvas);
        if (c > 0 && show_arg_lines) {
            const alg_rect vline{std::floor(cx), tr.y + 1.0f, 1.0f, std::max(0.0f, tbl.header_h - 1.0f)};
            alg_canvas_fill_rect(canvas, &vline, grid_col);
        }
        cx += tbl.col_widths[static_cast<size_t>(c)];
    }
    const alg_rect hdr_rule{tr.x + 1.0f, std::floor(tr.y + tbl.header_h), std::max(0.0f, tr.w - 2.0f), 1.0f};
    alg_canvas_fill_rect(canvas, &hdr_rule, border_col);

    // 逐行绘制参数条目（并在展开嵌套调用时于其下方缩进递归绘制子表）
    for (size_t k = 0; k < tbl.values.size(); ++k) {
        const float ry = tr.y + param_row_offset_of(tbl, static_cast<int>(k));
        ParamPath item_path = tbl.path;
        item_path.push_back(static_cast<int>(k));
        const bool is_active_p = (editor.active_param_row == row && editor.active_param_path == item_path);
        const bool has_child = (k < tbl.children.size() && tbl.children[k] != nullptr);
        const bool expandable = (k < tbl.can_expand.size() && tbl.can_expand[k] != 0);

        if (is_active_p) {
            const alg_rect rband{tr.x + 1.0f, ry, std::max(0.0f, tr.w - 2.0f), tbl.row_h};
            alg_canvas_fill_rect(canvas, &rband, active_row_bg);
        }
        if (show_arg_lines) {
            float vx = tr.x;
            for (int c = 1; c < 4; ++c) {
                vx += tbl.col_widths[static_cast<size_t>(c - 1)];
                const alg_rect vline{std::floor(vx), ry, 1.0f, tbl.row_h};
                alg_canvas_fill_rect(canvas, &vline, grid_col);
            }
        }

        const auto& meta = tbl.meta[k];
        float x = tr.x;

        // Col 0: 参数名 / JSON 键名
        {
            const float cw = tbl.col_widths[0];
            if (expandable) {
                const alg_rect tbox = param_child_toggle_rect(editor, body, tbl, static_cast<int>(k));
                const bool hovered = (editor.hover_param_toggle_row == row &&
                                      editor.hover_param_toggle_path == item_path);
                paint_param_toggle_box(canvas, tbox, has_child, hovered, dark);
            } else {
                const float dcx = x + 12.0f;
                const float dcy = std::floor(ry + tbl.row_h * 0.5f) + 0.5f;
                const alg_point diamond[] = {
                    {dcx, dcy - 2.8f}, {dcx + 2.8f, dcy}, {dcx, dcy + 2.8f}, {dcx - 2.8f, dcy}
                };
                alg_canvas_fill_polygon(canvas, diamond, 4, meta.optional ? empty_ink : accent_col);
            }
            if (is_json_obj) {
                const alg_rect kr = param_key_cell_rect(editor, body, tbl, static_cast<int>(k));
                alg_canvas_fill_round_rect(canvas, &kr, 2.5f, input_bg);
                const bool editing_key = (editor.editing_param && editor.editing_param_key && is_active_p && editor.input.widget != 0);
                alg_canvas_stroke_round_rect(canvas, &kr, 2.5f,
                    editing_key ? accent_col : (is_active_p ? border_col : input_border), 1.0f);
                constexpr float kKeyPad = 5.0f;
                if (editing_key) {
                    paint_live_input_overlay(self, editor, canvas, theme, row, Declaration::None, 0, kKeyPad, sel_col);
                } else {
                    const alg_rect r0{kr.x + kKeyPad, kr.y, std::max(0.0f, kr.w - kKeyPad * 2.0f), kr.h};
                    alg_canvas_push_clip_rect(canvas, &r0);
                    algui_draw_edit_line(canvas, self, meta.name, r0, name_ink);
                    alg_canvas_pop_clip(canvas);
                }
            } else {
                const alg_rect r0{x + 22.0f, ry, std::max(0.0f, cw - 26.0f), tbl.row_h};
                alg_canvas_push_clip_rect(canvas, &r0);
                algui_draw_edit_line(canvas, self, meta.name, r0, name_ink);
                alg_canvas_pop_clip(canvas);
            }
            x += cw;
        }
        // Col 1: 类型 / 修饰符
        {
            const float cw = tbl.col_widths[1];
            const std::string tf = format_param_type_flags(meta);
            if (!tf.empty()) {
                const alg_rect r1{x + 8.0f, ry, std::max(0.0f, cw - 12.0f), tbl.row_h};
                alg_canvas_push_clip_rect(canvas, &r1);
                algui_draw_edit_line(canvas, self, tf, r1, type_ink);
                alg_canvas_pop_clip(canvas);
            }
            x += cw;
        }
        // Col 2: 可编辑参数值
        {
            const float cw = tbl.col_widths[2];
            const alg_rect vr = param_value_cell_rect(editor, body, tbl, static_cast<int>(k));
            alg_canvas_fill_round_rect(canvas, &vr, 2.5f, input_bg);
            const bool editing_val = (editor.editing_param && !editor.editing_param_key && is_active_p && editor.input.widget != 0);
            alg_canvas_stroke_round_rect(canvas, &vr, 2.5f,
                editing_val ? accent_col : (is_active_p ? border_col : input_border), 1.0f);
            constexpr float kValPad = 5.0f;
            if (editing_val) {
                paint_live_input_overlay(self, editor, canvas, theme, row, Declaration::None, 0, kValPad, sel_col);
            } else {
                const alg_rect vclip{vr.x + kValPad, vr.y, std::max(0.0f, vr.w - kValPad * 2.0f), vr.h};
                if (!tbl.values[k].empty()) {
                    paint_syntax_line(self, editor, canvas, theme, row, Declaration::None, 0,
                                      tbl.values[k], vclip, {}, 0.0f, 0, 0, sel_col);
                } else {
                    alg_canvas_push_clip_rect(canvas, &vclip);
                    algui_draw_edit_line(canvas, self, meta.optional ? "〈省略〉" : "", vclip, empty_ink);
                    alg_canvas_pop_clip(canvas);
                }
            }
            x += cw;
        }
        // Col 3: 备注说明
        {
            const float cw = std::max(tbl.col_widths[3], tr.w - (x - tr.x));
            if (!meta.remark.empty()) {
                const float avail_w = std::max(0.0f, cw - 12.0f);
                const alg_rect r3{x + 8.0f, ry, avail_w, tbl.row_h};
                std::string disp = meta.remark;
                if (avail_w > 18.0f && table_text_width(self, disp) > avail_w) {
                    const float ell_w = table_text_width(self, "…");
                    const float limit = std::max(0.0f, avail_w - ell_w - 2.0f);
                    const auto bks = edit_offsets(disp);
                    size_t best = 0;
                    size_t lo = 0, hi = bks.size() > 1 ? (bks.size() - 1) : 0;
                    while (lo < hi) {
                        const size_t mid = lo + (hi - lo + 1) / 2;
                        const std::string_view sub(disp.data(), bks[mid]);
                        if (table_text_width(self, sub) <= limit) {
                            best = mid;
                            lo = mid;
                        } else {
                            hi = mid - 1;
                        }
                    }
                    disp.resize(bks[best]);
                    while (!disp.empty() && disp.back() == ' ') disp.pop_back();
                    disp += "…";
                }
                alg_canvas_push_clip_rect(canvas, &r3);
                algui_draw_edit_line(canvas, self, disp, r3, remark_ink);
                alg_canvas_pop_clip(canvas);
            }
        }

        if (has_child) {
            const ExpandedParamTable& child = *tbl.children[k];
            const alg_rect ctr = param_table_rect_of(editor, body, child);
            const alg_rect tbox = param_child_toggle_rect(editor, body, tbl, static_cast<int>(k));
            if (show_arg_lines) {
                paint_l_connector(canvas,
                                  std::floor(tbox.x + tbox.w * 0.5f),
                                  std::floor(tbox.y + tbox.h),
                                  std::floor(ctr.y + child.header_h * 0.5f),
                                  ctr.x, conn_col);
            }
            paint_param_table_node(self, editor, canvas, body, row, child, theme);
            if (show_arg_lines && k + 1 < tbl.values.size()) {
                const alg_rect hrule{tr.x + 1.0f, std::floor(ctr.y + ctr.h + 5.0f),
                                     std::max(0.0f, tr.w - 2.0f), 1.0f};
                alg_canvas_fill_rect(canvas, &hrule, grid_col);
            }
        } else if (show_arg_lines && k + 1 < tbl.values.size()) {
            const alg_rect hrule{tr.x + 1.0f, std::floor(ry + tbl.row_h), std::max(0.0f, tr.w - 2.0f), 1.0f};
            alg_canvas_fill_rect(canvas, &hrule, grid_col);
        }
    }

    // 外描边和左侧标记。
    alg_canvas_stroke_round_rect(canvas, &tr, 4.0f, border_col, 1.0f);
    const alg_rect stripe{tr.x + 1.0f, tr.y + 3.0f, 2.5f, std::max(0.0f, tr.h - 6.0f)};
    alg_canvas_fill_round_rect(canvas, &stripe, 1.0f, accent_col);
}

// 经典简单展开（逐像素对齐原版易语言 5.9 / MFC）：
// 无 4 列表格卡片，按原版 indent*(depth+1) 缩进、带 ※参数名： 前缀及顶部 7×4 实心向上箭头参数流程线。
void paint_param_table_simple_node(alg_widget self, CodeEditor& editor, alg_canvas* canvas,
                                   const alg_rect& body, int row, const ExpandedParamTable& tbl,
                                   float parent_bottom_y, const ResolvedEditorTheme& theme) {
    const alg_rect tr = param_table_rect_of(editor, body, tbl);
    if (tr.y >= body.y + editor.viewport.view_h || tr.y + tr.h <= body.y) return;
    if (tbl.values.empty()) return;

    const bool dark = theme.dark;
    const alg_color active_row_bg = theme.active_row_color;
    const alg_color active_border = theme.active_row_border;
    const alg_color name_ink      = theme.param_name_ink;
    const alg_color empty_ink     = dark ? alg_color{110, 114, 128, 255} : alg_color{150, 158, 174, 255};
    const alg_color sel_col       = theme.selection_color;
    const alg_color flow_col      = editor.palette.flow_colors.empty()
                                        ? alg_color{128, 128, 128, 255}
                                        : editor.palette.flow_colors[0];

    const bool is_json_obj = (tbl.kind == ExpandedParamTable::TableKind::JsonObject);
    const bool show_prefix = tbl.show_arg_names || is_json_obj;

    // 1) 先画活跃参数行底色，避免后续遮挡参数流程线与 7×4 向上箭头
    for (size_t k = 0; k < tbl.values.size(); ++k) {
        ParamPath item_path = tbl.path;
        item_path.push_back(static_cast<int>(k));
        if (editor.active_param_row == row && editor.active_param_path == item_path) {
            const float ry = tr.y + param_row_offset_of(tbl, static_cast<int>(k));
            const alg_rect rband{body.x, ry, editor.viewport.view_w, tbl.row_h};
            alg_canvas_fill_rect(canvas, &rband, active_row_bg);
            if (active_border.a > 0) {
                const alg_rect top_ln{body.x, ry, editor.viewport.view_w, 1.0f};
                const alg_rect bot_ln{body.x, ry + tbl.row_h - 1.0f, editor.viewport.view_w, 1.0f};
                alg_canvas_fill_rect(canvas, &top_ln, active_border);
                alg_canvas_fill_rect(canvas, &bot_ln, active_border);
            }
        }
    }

    // 2) 参数流程连接线（逐像素对齐原版 ECode_BuildArgumentFlow：
    //    rail = r.left - indent/2，首参带 7×4 实心向上箭头指向父行底边，每参支线至 r.left - 3）
    if (theme.show_argument_lines) {
        const float rail = std::floor(tr.x - kIndent * 0.5f);
        const float stub_right = std::floor(tr.x - 3.0f);
        const float first_ry = tr.y + param_row_offset_of(tbl, 0);
        const float first_mid_y = std::floor(first_ry + tbl.row_h * 0.5f);
        const float top_target_y = std::floor(parent_bottom_y);
        const bool dotted = theme.dotted_branch_lines;
        if (first_mid_y > top_target_y) {
            flow_segment(canvas, body, rail, first_mid_y, rail, top_target_y,
                         flow_col, dotted, /*arrow=*/true, editor.source_mode);
        }
        float prev_mid_y = first_mid_y;
        for (size_t k = 0; k < tbl.values.size(); ++k) {
            const float ry = tr.y + param_row_offset_of(tbl, static_cast<int>(k));
            const float mid_y = std::floor(ry + tbl.row_h * 0.5f);
            if (k > 0) {
                flow_segment(canvas, body, rail, prev_mid_y, rail, mid_y,
                             flow_col, dotted, /*arrow=*/false, editor.source_mode);
                prev_mid_y = mid_y;
            }
            if (stub_right > rail) {
                flow_segment(canvas, body, stub_right, mid_y, rail, mid_y,
                             flow_col, dotted, /*arrow=*/false, editor.source_mode);
            }
        }
    }

    // 3) 逐行绘制 ※参数名： 前缀、实参表达式与嵌套子调用
    for (size_t k = 0; k < tbl.values.size(); ++k) {
        const float ry = tr.y + param_row_offset_of(tbl, static_cast<int>(k));
        ParamPath item_path = tbl.path;
        item_path.push_back(static_cast<int>(k));
        const bool is_active_p = (editor.active_param_row == row && editor.active_param_path == item_path);
        const bool has_child = (k < tbl.children.size() && tbl.children[k] != nullptr);

        const auto& meta = tbl.meta[k];
        if (show_prefix && !meta.name.empty()) {
            const alg_rect kr = param_key_cell_rect(editor, body, tbl, static_cast<int>(k));
            const bool editing_key = (is_json_obj && editor.editing_param && editor.editing_param_key &&
                                      is_active_p && editor.input.widget != 0);
            if (editing_key) {
                paint_live_input_overlay(self, editor, canvas, theme, row, Declaration::None, 0, 2.0f, sel_col);
            } else {
                const std::string pfx = format_simple_param_prefix(tbl.kind, meta.name);
                alg_canvas_push_clip_rect(canvas, &kr);
                algui_draw_edit_line(canvas, self, pfx, kr, name_ink);
                alg_canvas_pop_clip(canvas);
            }
        }

        const alg_rect vr = param_value_cell_rect(editor, body, tbl, static_cast<int>(k));
        const bool editing_val = (editor.editing_param && !editor.editing_param_key &&
                                  is_active_p && editor.input.widget != 0);
        constexpr float kValPad = 2.0f;
        if (editing_val) {
            paint_live_input_overlay(self, editor, canvas, theme, row, Declaration::None, 0, kValPad, sel_col);
        } else {
            const alg_rect vclip{vr.x + kValPad, vr.y, std::max(0.0f, vr.w - kValPad * 2.0f), vr.h};
            if (!tbl.values[k].empty()) {
                paint_syntax_line(self, editor, canvas, theme, row, Declaration::None, 0,
                                  tbl.values[k], vclip, {}, 0.0f, 0, 0, sel_col);
            } else if (!show_prefix && meta.optional) {
                alg_canvas_push_clip_rect(canvas, &vclip);
                algui_draw_edit_line(canvas, self, "〈省略〉", vclip, empty_ink);
                alg_canvas_pop_clip(canvas);
            }
        }

        if (has_child) {
            paint_param_table_simple_node(self, editor, canvas, body, row, *tbl.children[k],
                                          ry + tbl.row_h, theme);
        }
    }
}

} // namespace

bool parse_statement_call(std::string_view stmt, ParsedCall& out, bool top_level_stmt) {
    out = {};
    // 1) 剥离行尾注释（保护字符串与日期时间常量；易语言字符串不使用 \ 转义）
    size_t code_end = stmt.size();
    bool after_val = false;
    for (size_t i = 0; i < stmt.size();) {
        const size_t start = i;
        const uint32_t cp = decode_codepoint(stmt, i);
        const size_t next = next_codepoint(stmt, i);
        if (cp == ' ' || cp == '\t' || cp == 0x3000) {
            i = next;
            continue;
        }
        if (is_comment_start(stmt, start, cp)) {
            code_end = start;
            break;
        }
        if (cp == '"' || cp == 0x201c) {
            i = skip_easy_string(stmt, next, cp, stmt.size());
            after_val = true;
            continue;
        }
        if (cp == '[' && !after_val) {
            const size_t close = stmt.find(']', next);
            if (close != std::string_view::npos && is_date_literal_inner(stmt.substr(next, close - next))) {
                i = close + 1;
                after_val = true;
                continue;
            }
        }
        after_val = is_easy_ident_cp(cp) || cp == ')' || cp == 0xff09 || cp == ']';
        i = next;
    }
    const std::string_view code = stmt.substr(0, code_end);

    const auto is_ws_at = [&](size_t pos) -> bool {
        if (pos >= code.size()) return false;
        const uint32_t c = decode_codepoint(code, pos);
        return c == ' ' || c == '\t' || c == 0x3000;
    };
    const auto trim_range = [&](size_t& lo, size_t& hi) {
        while (lo < hi && is_ws_at(lo)) lo = next_codepoint(code, lo);
        while (hi > lo) {
            size_t prev = hi - 1;
            while (prev > lo && (static_cast<unsigned char>(code[prev]) & 0xC0u) == 0x80u) --prev;
            if (!is_ws_at(prev)) break;
            hi = prev;
        }
    };
    const auto find_matching_close = [&](size_t from, size_t limit, uint32_t open_cp,
                                         size_t& close_pos, size_t& close_len) -> bool {
        int depth = 1;
        const bool is_paren = (open_cp == '(' || open_cp == 0xff08);
        const bool is_brace = (open_cp == '{' || open_cp == 0xff5b);
        for (size_t k = from; k < limit;) {
            const size_t ks = k;
            const uint32_t c = decode_codepoint(code, k);
            const size_t kn = next_codepoint(code, k);
            if (c == '"' || c == 0x201c) {
                k = skip_easy_string(code, kn, c, limit);
                continue;
            }
            if (is_paren) {
                if (c == '(' || c == 0xff08) ++depth;
                else if (c == ')' || c == 0xff09) {
                    if (--depth == 0) { close_pos = ks; close_len = kn - ks; return true; }
                }
            } else if (is_brace) {
                if (c == '{' || c == 0xff5b) ++depth;
                else if (c == '}' || c == 0xff5d) {
                    if (--depth == 0) { close_pos = ks; close_len = kn - ks; return true; }
                }
            } else {
                if (c == '[' || c == 0xff3b) ++depth;
                else if (c == ']' || c == 0xff3d) {
                    if (--depth == 0) { close_pos = ks; close_len = kn - ks; return true; }
                }
            }
            k = kn;
        }
        return false;
    };

    size_t lo = 0, hi = code.size();
    trim_range(lo, hi);
    if (lo >= hi) return false;

    // 2) 顶层赋值语句：跳过左侧赋值目标，聚焦右值表达式
    if (top_level_stmt) {
        for (;;) {
            bool found_assign = false;
            bool saw_other_op = false;
            size_t assign_end = lo;
            bool expect_opnd = true;
            for (size_t i = lo; i < hi;) {
                const size_t s = i;
                const uint32_t cp = decode_codepoint(code, i);
                const size_t nx = next_codepoint(code, i);
                if (cp == ' ' || cp == '\t' || cp == 0x3000) { i = nx; continue; }
                if (cp == '"' || cp == 0x201c) { i = skip_easy_string(code, nx, cp, hi); expect_opnd = false; continue; }
                if (cp == '(' || cp == 0xff08 || cp == '[' || cp == 0xff3b || cp == '{' || cp == 0xff5b) {
                    size_t cpos = 0, clen = 0;
                    if (!find_matching_close(nx, hi, cp, cpos, clen)) break;
                    i = cpos + clen;
                    expect_opnd = false;
                    continue;
                }
                if (cp == '.' || cp == 0xff0e) { expect_opnd = true; i = nx; continue; }
                if (cp == '#' || cp == '&') { expect_opnd = true; i = nx; continue; }
                if ((cp == ':' || cp == 0xff1a) && nx < hi) {
                    const uint32_t next_cp = decode_codepoint(code, nx);
                    if (next_cp == ':' || next_cp == 0xff1a) {
                        expect_opnd = true;
                        i = next_codepoint(code, nx);
                        continue;
                    }
                }
                if (is_easy_ident_cp(cp)) {
                    size_t j = nx;
                    while (j < hi && is_easy_ident_cp(decode_codepoint(code, j))) j = next_codepoint(code, j);
                    const std::string_view w = code.substr(s, j - s);
                    if (!expect_opnd && (w == "且" || w == "或")) { saw_other_op = true; break; }
                    expect_opnd = (expect_opnd && (w == "非" || w == "异步" || w == "等待"));
                    i = j;
                    continue;
                }
                if (!expect_opnd) {
                    const std::string_view rem = code.substr(s, hi - s);
                    if (rem.starts_with("==") || rem.starts_with("!=") || rem.starts_with("<>") ||
                        rem.starts_with("<=") || rem.starts_with(">=") || rem.starts_with("?=")) {
                        saw_other_op = true;
                        break;
                    }
                    if (cp == 0xff1d || cp == '=') {
                        found_assign = true;
                        assign_end = nx;
                        break;
                    }
                    saw_other_op = true;
                    break;
                }
                i = nx;
            }
            if (found_assign && !saw_other_op) {
                lo = assign_end;
                trim_range(lo, hi);
                if (lo >= hi) return false;
                continue;
            }
            break;
        }
    }

    // 3) 剥离包裹整段表达式的冗余外层括号 (...) / （...）
    while (lo < hi) {
        const uint32_t cp = decode_codepoint(code, lo);
        if (cp != '(' && cp != 0xff08) break;
        const size_t nx = next_codepoint(code, lo);
        size_t cpos = 0, clen = 0;
        if (!find_matching_close(nx, hi, cp, cpos, clen)) break;
        size_t after = cpos + clen;
        while (after < hi && is_ws_at(after)) after = next_codepoint(code, after);
        if (after != hi) break;
        lo = nx;
        hi = cpos;
        trim_range(lo, hi);
    }
    if (lo >= hi) return false;

    // 4) 扫描顶层中缀运算符
    struct FoundOp {
        size_t start = 0;
        size_t len = 0;
        int prec = 0;
        const char* callee = nullptr;
        const char* sep = nullptr;
        bool chainable = false;
    };
    std::vector<FoundOp> ops;
    {
        bool expect_opnd = true;
        for (size_t i = lo; i < hi;) {
            const size_t s = i;
            const uint32_t cp = decode_codepoint(code, i);
            const size_t nx = next_codepoint(code, i);
            if (cp == ' ' || cp == '\t' || cp == 0x3000) { i = nx; continue; }
            if (cp == '"' || cp == 0x201c) {
                i = skip_easy_string(code, nx, cp, hi);
                expect_opnd = false;
                continue;
            }
            if (cp == '[' && expect_opnd) {
                const size_t close = code.find(']', nx);
                if (close != std::string_view::npos && close < hi) {
                    i = close + 1;
                    expect_opnd = false;
                    continue;
                }
            }
            if (cp == '(' || cp == 0xff08 || cp == '[' || cp == 0xff3b || cp == '{' || cp == 0xff5b) {
                size_t cpos = 0, clen = 0;
                if (!find_matching_close(nx, hi, cp, cpos, clen)) return false;
                i = cpos + clen;
                expect_opnd = false;
                continue;
            }
            if (cp == '.' || cp == 0xff0e || cp == '#' || cp == '&') {
                expect_opnd = true;
                i = nx;
                continue;
            }
            if ((cp == ':' || cp == 0xff1a) && nx < hi) {
                const uint32_t next_cp = decode_codepoint(code, nx);
                if (next_cp == ':' || next_cp == 0xff1a) {
                    expect_opnd = true;
                    i = next_codepoint(code, nx);
                    continue;
                }
            }
            if (is_easy_ident_cp(cp)) {
                size_t j = nx;
                while (j < hi && is_easy_ident_cp(decode_codepoint(code, j))) j = next_codepoint(code, j);
                const std::string_view w = code.substr(s, j - s);
                if (!expect_opnd && w == "或") {
                    ops.push_back({s, j - s, 1, "或者", " 或 ", true});
                    expect_opnd = true;
                } else if (!expect_opnd && w == "且") {
                    ops.push_back({s, j - s, 2, "并且", " 且 ", true});
                    expect_opnd = true;
                } else if (expect_opnd && (w == "非" || w == "异步" || w == "等待")) {
                    expect_opnd = true;
                } else {
                    expect_opnd = false;
                }
                i = j;
                continue;
            }
            if (!expect_opnd) {
                const std::string_view rem = code.substr(s, hi - s);
                FoundOp f{};
                f.start = s;
                if (rem.starts_with("!="))      { f.len = 2; f.prec = 3; f.callee = "不等于";     f.sep = " ≠ "; }
                else if (rem.starts_with("<>")) { f.len = 2; f.prec = 3; f.callee = "不等于";     f.sep = " ≠ "; }
                else if (rem.starts_with("<=")) { f.len = 2; f.prec = 3; f.callee = "小于或等于"; f.sep = " ≤ "; }
                else if (rem.starts_with(">=")) { f.len = 2; f.prec = 3; f.callee = "大于或等于"; f.sep = " ≥ "; }
                else if (rem.starts_with("==")) { f.len = 2; f.prec = 3; f.callee = "等于";       f.sep = " ＝ "; }
                else if (rem.starts_with("?=")) { f.len = 2; f.prec = 3; f.callee = "近似等于";   f.sep = " ≈ "; }
                else if (cp == 0x2260)          { f.len = nx - s; f.prec = 3; f.callee = "不等于";     f.sep = " ≠ "; }
                else if (cp == 0x2264)          { f.len = nx - s; f.prec = 3; f.callee = "小于或等于"; f.sep = " ≤ "; }
                else if (cp == 0x2265)          { f.len = nx - s; f.prec = 3; f.callee = "大于或等于"; f.sep = " ≥ "; }
                else if (cp == 0x2248)          { f.len = nx - s; f.prec = 3; f.callee = "近似等于";   f.sep = " ≈ "; }
                else if (cp == 0xff1d || cp == '=') { f.len = nx - s; f.prec = 3; f.callee = "等于";   f.sep = " ＝ "; }
                else if (cp == 0xff1c || cp == '<') { f.len = nx - s; f.prec = 3; f.callee = "小于";   f.sep = " ＜ "; }
                else if (cp == 0xff1e || cp == '>') { f.len = nx - s; f.prec = 3; f.callee = "大于";   f.sep = " ＞ "; }
                else if (cp == 0xff0b || cp == '+') { f.len = nx - s; f.prec = 4; f.callee = "相加";   f.sep = " ＋ "; f.chainable = true; }
                else if (cp == 0xff0d || cp == '-') { f.len = nx - s; f.prec = 4; f.callee = "相减";   f.sep = " － "; f.chainable = true; }
                else if (cp == 0x00d7 || cp == '*') { f.len = nx - s; f.prec = 5; f.callee = "相乘";   f.sep = " × "; f.chainable = true; }
                else if (cp == 0x00f7 || cp == '/') { f.len = nx - s; f.prec = 5; f.callee = "相除";   f.sep = " ÷ "; f.chainable = true; }
                else if (cp == '\\')                { f.len = nx - s; f.prec = 5; f.callee = "整除";   f.sep = " \\ "; f.chainable = true; }
                else if (cp == '%')                 { f.len = nx - s; f.prec = 5; f.callee = "求余数"; f.sep = " % "; f.chainable = true; }
                if (f.callee) {
                    ops.push_back(f);
                    expect_opnd = true;
                    i = s + f.len;
                    continue;
                }
            }
            i = nx;
        }
    }

    if (!ops.empty()) {
        int min_prec = ops.front().prec;
        for (const auto& op : ops) min_prec = std::min(min_prec, op.prec);
        std::vector<FoundOp> min_ops;
        for (const auto& op : ops) {
            if (op.prec == min_prec) min_ops.push_back(op);
        }
        bool all_same_chain = min_ops.front().chainable;
        for (size_t k = 1; k < min_ops.size() && all_same_chain; ++k) {
            if (std::strcmp(min_ops[k].callee, min_ops[0].callee) != 0) all_same_chain = false;
        }
        out.kind = ParsedCall::Kind::Infix;
        out.expr_start_byte = lo;
        out.expr_end_byte = hi;
        out.open_paren_byte = lo;
        out.open_paren_len = 0;
        out.close_paren_byte = hi;
        out.close_paren_len = 0;
        if (all_same_chain) {
            out.callee = min_ops.front().callee;
            out.op_separator = min_ops.front().sep;
            out.variadic_op = true;
            size_t seg = lo;
            for (const auto& op : min_ops) {
                out.args.push_back({std::string(trim_source(code.substr(seg, op.start - seg)))});
                seg = op.start + op.len;
            }
            out.args.push_back({std::string(trim_source(code.substr(seg, hi - seg)))});
        } else {
            const auto& split_op = min_ops.back();
            out.callee = split_op.callee;
            out.op_separator = split_op.sep;
            out.variadic_op = split_op.chainable;
            out.args.push_back({std::string(trim_source(code.substr(lo, split_op.start - lo)))});
            const size_t rhs_start = split_op.start + split_op.len;
            out.args.push_back({std::string(trim_source(code.substr(rhs_start, hi - rhs_start)))});
        }
        return out.args.size() >= 2;
    }

    // 4b) 匹配覆盖整段表达式的 JSON 对象 { "k": v, ... } 与 JSON 数组 [v1, v2, ...]
    {
        const uint32_t first_cp = decode_codepoint(code, lo);
        const size_t first_nx = next_codepoint(code, lo);
        if (first_cp == '{' || first_cp == 0xff5b || first_cp == '[' || first_cp == 0xff3b) {
            size_t cpos = 0, clen = 0;
            if (find_matching_close(first_nx, hi, first_cp, cpos, clen)) {
                size_t after = cpos + clen;
                while (after < hi && is_ws_at(after)) after = next_codepoint(code, after);
                if (after == hi) {
                    const std::string_view inner = trim_source(code.substr(first_nx, cpos - first_nx));
                    const bool is_brace = (first_cp == '{' || first_cp == 0xff5b);
                    const bool looks_like_date = !is_brace && is_date_literal_inner(inner);
                    if (!looks_like_date && !inner.empty()) {
                        const auto segs = split_balanced_top_level(inner, true);
                        if (is_brace) {
                            auto find_top_colon = [](std::string_view item, size_t& colon_pos, size_t& colon_len) -> bool {
                                int p = 0, b = 0, c = 0;
                                for (size_t k = 0; k < item.size();) {
                                    const size_t ks = k;
                                    const uint32_t cp2 = decode_codepoint(item, k);
                                    const size_t kn = next_codepoint(item, k);
                                    if (cp2 == '"' || cp2 == 0x201c) {
                                        k = skip_easy_string(item, kn, cp2, item.size());
                                        continue;
                                    }
                                    if (cp2 == '(' || cp2 == 0xff08) ++p;
                                    else if (cp2 == ')' || cp2 == 0xff09) p = std::max(0, p - 1);
                                    else if (cp2 == '[' || cp2 == 0xff3b) ++b;
                                    else if (cp2 == ']' || cp2 == 0xff3d) b = std::max(0, b - 1);
                                    else if (cp2 == '{' || cp2 == 0xff5b) ++c;
                                    else if (cp2 == '}' || cp2 == 0xff5d) c = std::max(0, c - 1);
                                    else if ((cp2 == ':' || cp2 == 0xff1a) && p == 0 && b == 0 && c == 0) {
                                        if (kn < item.size()) {
                                            const uint32_t nc = decode_codepoint(item, kn);
                                            if (nc == ':' || nc == 0xff1a) {
                                                k = next_codepoint(item, kn);
                                                continue;
                                            }
                                        }
                                        colon_pos = ks;
                                        colon_len = kn - ks;
                                        return true;
                                    }
                                    k = kn;
                                }
                                return false;
                            };
                            bool all_kv = !segs.empty();
                            std::vector<std::string> parsed_keys;
                            std::vector<ParsedCallArg> parsed_vals;
                            for (const auto& seg : segs) {
                                size_t cpos2 = 0, clen2 = 0;
                                if (!find_top_colon(seg, cpos2, clen2)) { all_kv = false; break; }
                                parsed_keys.push_back(unquote_easy_literal(seg.substr(0, cpos2)));
                                parsed_vals.push_back({std::string(trim_source(seg.substr(cpos2 + clen2)))});
                            }
                            if (all_kv && !parsed_vals.empty()) {
                                out.kind = ParsedCall::Kind::JsonObject;
                                out.callee = "JSON对象";
                                out.variadic_op = true;
                                out.expr_start_byte = lo;
                                out.expr_end_byte = hi;
                                out.open_paren_byte = lo;
                                out.open_paren_len = first_nx - lo;
                                out.close_paren_byte = cpos;
                                out.close_paren_len = clen;
                                out.keys = std::move(parsed_keys);
                                out.args = std::move(parsed_vals);
                                return true;
                            }
                        } else if (!segs.empty()) {
                            out.kind = ParsedCall::Kind::JsonArray;
                            out.callee = "JSON数组";
                            out.variadic_op = true;
                            out.expr_start_byte = lo;
                            out.expr_end_byte = hi;
                            out.open_paren_byte = lo;
                            out.open_paren_len = first_nx - lo;
                            out.close_paren_byte = cpos;
                            out.close_paren_len = clen;
                            for (const auto& seg : segs) out.args.push_back({std::string(seg)});
                            return true;
                        }
                    }
                }
            }
        }
    }

    // 5) 无顶层中缀运算符：剥离前导一元前缀关键字再匹配调用 callee (...)
    while (lo < hi) {
        const uint32_t cp = decode_codepoint(code, lo);
        if (!is_easy_ident_cp(cp)) break;
        size_t j = next_codepoint(code, lo);
        while (j < hi && is_easy_ident_cp(decode_codepoint(code, j))) j = next_codepoint(code, j);
        const std::string_view w = code.substr(lo, j - lo);
        if (w == "异步" || w == "等待" || w == "非") {
            size_t after = j;
            while (after < hi && is_ws_at(after)) after = next_codepoint(code, after);
            if (after < hi && after > j) {
                lo = after;
                continue;
            }
        }
        break;
    }

    size_t call_open = std::string_view::npos;
    size_t call_open_len = 0;
    size_t call_close = 0;
    size_t call_close_len = 0;
    std::string call_callee;
    bool has_chain = false;
    bool expect_member = false;
    for (size_t i = lo; i < hi;) {
        const size_t start = i;
        const uint32_t cp = decode_codepoint(code, i);
        const size_t next = next_codepoint(code, i);
        if (cp == ' ' || cp == '\t' || cp == 0x3000) { i = next; continue; }
        if (cp == '"' || cp == 0x201c) {
            i = skip_easy_string(code, next, cp, hi);
            has_chain = false;
            expect_member = false;
            continue;
        }
        if ((cp == '.' || cp == 0xff0e) && has_chain && !expect_member) {
            expect_member = true;
            i = next;
            continue;
        }
        if ((cp == ':' || cp == 0xff1a) && has_chain && !expect_member && next < hi) {
            const uint32_t next_cp = decode_codepoint(code, next);
            if (next_cp == ':' || next_cp == 0xff1a) {
                expect_member = true;
                i = next_codepoint(code, next);
                continue;
            }
        }
        if ((cp == '[' || cp == 0xff3b) && has_chain && !expect_member) {
            size_t cp_pos = 0, cp_len = 0;
            if (!find_matching_close(next, hi, cp, cp_pos, cp_len)) return false;
            i = cp_pos + cp_len;
            continue;
        }
        if (cp == '(' || cp == 0xff08) {
            size_t close_pos = 0, close_len = 0;
            if (!find_matching_close(next, hi, cp, close_pos, close_len)) return false;
            if (has_chain && !expect_member) {
                size_t after = close_pos + close_len;
                while (after < hi && is_ws_at(after)) after = next_codepoint(code, after);
                if (after == hi) {
                    call_callee = std::string(trim_source(code.substr(lo, start - lo)));
                    call_open = start;
                    call_open_len = next - start;
                    call_close = close_pos;
                    call_close_len = close_len;
                    break;
                }
                has_chain = true;
                expect_member = false;
                i = close_pos + close_len;
                continue;
            }
            return false;
        }
        if (is_easy_ident_cp(cp)) {
            size_t j = next;
            while (j < hi && is_easy_ident_cp(decode_codepoint(code, j))) j = next_codepoint(code, j);
            const std::string_view word = code.substr(start, j - start);
            const bool is_num = (cp >= '0' && cp <= '9');
            const bool is_logic_kw = (word == "且" || word == "或" || word == "非" ||
                                      word == "真" || word == "假");
            if (is_num || (!expect_member && is_logic_kw)) return false;
            has_chain = true;
            expect_member = false;
            i = j;
            continue;
        }
        return false;
    }

    if (call_open == std::string_view::npos || call_callee.empty()) return false;
    out.kind = ParsedCall::Kind::Call;
    out.callee = std::move(call_callee);
    out.expr_start_byte = lo;
    out.expr_end_byte = hi;
    out.open_paren_byte = call_open;
    out.open_paren_len = call_open_len;
    out.close_paren_byte = call_close;
    out.close_paren_len = call_close_len;
    const std::string_view inner = code.substr(call_open + call_open_len, call_close - (call_open + call_open_len));
    if (!trim_source(inner).empty()) {
        for (const auto& seg : split_balanced_top_level(inner, false)) {
            out.args.push_back({std::string(seg)});
        }
    }
    return true;
}

bool rewrite_statement_json_key_path(std::string_view expr, const ParamPath& path, size_t pos,
                                     std::string_view new_key, std::string& out_expr) {
    return descend_call_path(
        expr, path, pos, false,
        [&](std::string_view leaf, int idx, bool is_root, std::string& out) {
            return rewrite_statement_json_key(leaf, idx, new_key, out, is_root);
        },
        out_expr);
}

bool rewrite_statement_call_arg(std::string_view stmt, int param_index,
                                std::string_view new_value, std::string& out_stmt,
                                bool trim_trailing_empty, bool top_level_stmt) {
    if (param_index < 0) return false;
    ParsedCall call;
    if (!parse_statement_call(stmt, call, top_level_stmt)) return false;
    std::vector<std::string> args;
    args.reserve(std::max<size_t>(call.args.size(), static_cast<size_t>(param_index) + 1));
    for (const auto& a : call.args) args.push_back(a.text);
    const std::string val(trim_source(new_value));
    if (static_cast<size_t>(param_index) >= args.size()) {
        if (val.empty() && trim_trailing_empty) {
            out_stmt.assign(stmt.data(), stmt.size());
            return true;
        }
        args.resize(static_cast<size_t>(param_index) + 1);
    }
    args[static_cast<size_t>(param_index)] = val;
    if (trim_trailing_empty) {
        const size_t min_keep = (call.kind == ParsedCall::Kind::Infix) ? 2u : 0u;
        while (args.size() > min_keep && args.back().empty()) args.pop_back();
    }
    out_stmt = rebuild_call_with_args(stmt, call, args);
    return true;
}

bool rewrite_statement_call_arg_path(std::string_view expr, const ParamPath& path, size_t pos,
                                     std::string_view new_value, std::string& out_expr,
                                     bool trim_trailing_empty) {
    return descend_call_path(
        expr, path, pos, false,
        [&](std::string_view leaf, int idx, bool is_root, std::string& out) {
            return rewrite_statement_call_arg(leaf, idx, new_value, out, trim_trailing_empty, is_root);
        },
        out_expr);
}

bool append_statement_call_arg_path(std::string_view expr, const ParamPath& table_path, size_t pos,
                                    int min_slots, std::string& out_expr) {
    return descend_call_path(
        expr, table_path, pos, true,
        [&](std::string_view leaf, int, bool is_root, std::string& out) {
            return append_statement_call_arg(leaf, min_slots, out, is_root);
        },
        out_expr);
}

bool remove_statement_call_arg_path(std::string_view expr, const ParamPath& full_path, size_t pos,
                                    std::string& out_expr) {
    return descend_call_path(
        expr, full_path, pos, false,
        [&](std::string_view leaf, int idx, bool is_root, std::string& out) {
            return remove_statement_call_arg(leaf, idx, out, is_root);
        },
        out_expr);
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

void finish_param_edit(alg_widget self, CodeEditor& editor, bool commit, bool focus, bool notify) {
    if (!editor.editing_param) return;
    if (editor.readonly) commit = false;
    const int prow = editor.active_param_row;
    const ParamPath ppath = editor.active_param_path;
    const bool was_key = editor.editing_param_key;
    bool owner_variadic = false;
    if (const auto it = editor.param_tables.find(prow); it != editor.param_tables.end()) {
        const ExpandedParamTable* node = nullptr;
        int leaf_idx = -1;
        if (find_param_table_and_index(it->second, ppath, node, leaf_idx) && node) {
            owner_variadic = node->variadic;
        }
    }
    const char* raw = editor.input.widget ? alg_widget_get_text(editor.input.widget) : nullptr;
    std::string val = raw ? raw : "";
    editor.suppress_next_space = false;
    if (commit && !was_key && prow >= 0) {
        run_before_commit(self, editor, prow, 0, val);
    }
    editor.editing_param = false;
    editor.editing_param_key = false;
    if (focus) alg_widget_set_focus(self);
    if (editor.input.widget) alg_widget_set_visible(editor.input.widget, 0);

    bool changed = false;
    std::string final_stmt;
    if (commit && prow >= 0 && !ppath.empty()) {
        if (auto* parent = cell_at(editor, prow, 0)) {
            std::string rewritten;
            const bool ok_rewrite = was_key
                ? rewrite_statement_json_key_path(parent->text, ppath, 0, val, rewritten)
                : rewrite_statement_call_arg_path(parent->text, ppath, 0, val, rewritten, !owner_variadic);
            if (ok_rewrite) {
                const bool auto_fmt =
                    alg_widget_style_number(self, "code-auto-format", 1.0f, ALG_STYLE_ANY_STATE) != 0.0f;
                if (commit_rewritten_statement(self, editor, prow, rewritten, auto_fmt, false, false)) {
                    changed = true;
                    final_stmt = parent->text;
                }
            }
        }
    }
    editor.layout_dirty = true;
    alg_widget_invalidate(self);
    if (changed && editor.change) {
        editor.change(self, prow, 0, final_stmt.c_str(), editor.change_user);
    }
    if (notify) {
        notify_source_preview(self, editor, 0);
    }
    if (notify && editor.edit_end) editor.edit_end(self, editor.edit_end_user);
}

int32_t parameter_key(alg_widget owner, CodeEditor* code, int32_t key, int32_t key_code,
                      int32_t shift, int32_t ctrl, int32_t alt) {
    if (handle_editor_shortcuts(owner, *code, key, key_code, shift, ctrl, alt, true)) {
        return 1;
    }
    const int prow = code->active_param_row;
    const ParamPath ppath = code->active_param_path;
    std::vector<ParamPath> order;
    if (const auto it = code->param_tables.find(prow); it != code->param_tables.end()) {
        collect_visible_param_paths(it->second, order);
    }
    int cur_pos = -1;
    for (int i = 0; i < static_cast<int>(order.size()); ++i) {
        if (order[static_cast<size_t>(i)] == ppath) { cur_pos = i; break; }
    }
    if (key == ALG_KEY_ESCAPE) {
        finish_param_edit(owner, *code, false, true);
        focus_cell(owner, *code, prow, 0, false);
        return 1;
    }
    // 可变参数多追加出的空参数位：按 Backspace 或 F10 便捷移除并回到上一参
    {
        const int32_t norm_kc = normalize_key_code(key_code);
        const bool want_remove_extra =
            (!shift && !ctrl && !alt &&
             ((key == ALG_KEY_BACKSPACE && code->input.widget && algui_edit_box_length(code->input.widget) == 0) ||
              norm_kc == 0x79));
        if (want_remove_extra && !ppath.empty()) {
            bool can_remove = false;
            ParamPath prev_path;
            if (const auto it = code->param_tables.find(prow); it != code->param_tables.end()) {
                const ExpandedParamTable* node = nullptr;
                int leaf_idx = -1;
                if (find_param_table_and_index(it->second, ppath, node, leaf_idx) && node &&
                    node->variadic && leaf_idx >= std::max(1, node->base_meta_count)) {
                    can_remove = true;
                    prev_path = node->path;
                    prev_path.push_back(leaf_idx - 1);
                }
            }
            if (can_remove) {
                finish_param_edit(owner, *code, false, true, false);
                if (auto* parent = cell_at(*code, prow, 0)) {
                    std::string rewritten;
                    if (remove_statement_call_arg_path(parent->text, ppath, 0, rewritten)) {
                        commit_rewritten_statement(owner, *code, prow, rewritten, true, true, true);
                    }
                }
                if (!begin_param_edit_path(owner, *code, prow, prev_path, 1e6f)) {
                    focus_cell(owner, *code, prow, 0, false);
                }
                return 1;
            }
        }
    }
    if (key == ALG_KEY_ENTER) {
        const bool was_key = code->editing_param_key;
        if (was_key && !shift && !ctrl && !alt) {
            finish_param_edit(owner, *code, true, true);
            if (!begin_param_edit_path(owner, *code, prow, ppath, 1e6f, false)) {
                focus_cell(owner, *code, prow, 0, false);
            }
            return 1;
        }
        bool should_append_variadic = false;
        bool appended_is_json_obj = false;
        ParamPath variadic_table_path;
        int next_slot_idx = -1;
        if (!shift && !ctrl && !alt && !ppath.empty()) {
            if (const auto it = code->param_tables.find(prow); it != code->param_tables.end()) {
                const ExpandedParamTable* node = nullptr;
                int leaf_idx = -1;
                if (find_param_table_and_index(it->second, ppath, node, leaf_idx) && node) {
                    const bool has_child = (static_cast<size_t>(leaf_idx) < node->children.size() &&
                                            node->children[static_cast<size_t>(leaf_idx)] != nullptr);
                    if (node->variadic && !has_child &&
                        leaf_idx + 1 == static_cast<int>(node->values.size())) {
                        should_append_variadic = true;
                        appended_is_json_obj = (node->kind == ExpandedParamTable::TableKind::JsonObject);
                        variadic_table_path = node->path;
                        next_slot_idx = leaf_idx + 1;
                    }
                }
            }
        }
        finish_param_edit(owner, *code, true, true);
        if (should_append_variadic && next_slot_idx > 0) {
            bool appended = false;
            if (auto* parent = cell_at(*code, prow, 0)) {
                std::string rewritten;
                if (append_statement_call_arg_path(parent->text, variadic_table_path, 0,
                                                   next_slot_idx + 1, rewritten)) {
                    appended = commit_rewritten_statement(owner, *code, prow, rewritten, true, true, true);
                }
            }
            if (appended) {
                ParamPath next_path = variadic_table_path;
                next_path.push_back(next_slot_idx);
                if (begin_param_edit_path(owner, *code, prow, next_path, 0.0f, appended_is_json_obj)) {
                    return 1;
                }
            }
        }
        if (cur_pos >= 0 && cur_pos + 1 < static_cast<int>(order.size())) {
            begin_param_edit_path(owner, *code, prow, order[static_cast<size_t>(cur_pos + 1)], 1e6f, false);
        } else {
            focus_cell(owner, *code, prow, 0, false);
        }
        return 1;
    }
    if (key == ALG_KEY_TAB) {
        const bool was_key = code->editing_param_key;
        bool cur_is_json_obj = false;
        if (const auto it = code->param_tables.find(prow); it != code->param_tables.end()) {
            const ExpandedParamTable* node = nullptr;
            int leaf_idx = -1;
            if (find_param_table_and_index(it->second, ppath, node, leaf_idx) && node) {
                cur_is_json_obj = (node->kind == ExpandedParamTable::TableKind::JsonObject);
            }
        }
        finish_param_edit(owner, *code, true, true);
        if (cur_is_json_obj && was_key && !shift) {
            begin_param_edit_path(owner, *code, prow, ppath, 1e6f, false);
            return 1;
        }
        if (cur_is_json_obj && !was_key && shift) {
            begin_param_edit_path(owner, *code, prow, ppath, 1e6f, true);
            return 1;
        }
        const int next_pos = cur_pos + (shift ? -1 : 1);
        if (cur_pos >= 0 && next_pos >= 0 && next_pos < static_cast<int>(order.size())) {
            const ParamPath& np = order[static_cast<size_t>(next_pos)];
            bool next_is_json_obj = false;
            if (const auto it = code->param_tables.find(prow); it != code->param_tables.end()) {
                const ExpandedParamTable* nnode = nullptr;
                int nleaf = -1;
                if (find_param_table_and_index(it->second, np, nnode, nleaf) && nnode) {
                    next_is_json_obj = (nnode->kind == ExpandedParamTable::TableKind::JsonObject);
                }
            }
            begin_param_edit_path(owner, *code, prow, np, 1e6f, next_is_json_obj && !shift);
        } else {
            focus_cell(owner, *code, prow, 0, false);
        }
        return 1;
    }
    if (!ctrl && !alt && (key == ALG_KEY_UP || key == ALG_KEY_DOWN)) {
        finish_param_edit(owner, *code, true, true);
        if (key == ALG_KEY_UP) {
            if (cur_pos > 0) begin_param_edit_path(owner, *code, prow, order[static_cast<size_t>(cur_pos - 1)], 1e6f);
            else focus_cell(owner, *code, prow, 0, true, 1e6f);
        } else {
            if (cur_pos >= 0 && cur_pos + 1 < static_cast<int>(order.size())) {
                begin_param_edit_path(owner, *code, prow, order[static_cast<size_t>(cur_pos + 1)], 1e6f);
            } else {
                const int next_r = step_visible_row(*code, prow, 1);
                if (next_r >= 0) focus_cell(owner, *code, next_r, 0, true, 0.0f);
            }
        }
        return 1;
    }
    return 0;
}

bool set_param_path_expanded_impl(alg_widget self, CodeEditor& editor, int row,
                                  const ParamPath& path, bool expanded) {
    if (!editor.source_mode || row < 0 || row >= static_cast<int>(editor.rows.size())) return false;
    if (static_cast<int>(path.size()) > kMaxParamExpandDepth) return false;
    if (expanded) {
        if (editor.row == row) finish(self, editor, true, false, false, false);
        else if (editor.editing_param && editor.active_param_row == row) {
            finish_param_edit(self, editor, true, false, false);
        }
        if (!can_expand_call_live(self, editor, row)) return false;
        auto& set = editor.expanded_param_paths[row];
        ParamPath prefix;
        set.insert(prefix);
        for (int idx : path) {
            if (idx < 0) return false;
            prefix.push_back(idx);
            set.insert(prefix);
        }
        editor.layout_dirty = true;
        rebuild(self, editor);
        alg_widget_invalidate(self);
        const auto pt = editor.param_tables.find(row);
        return pt != editor.param_tables.end() && find_param_table_node(pt->second, path) != nullptr;
    }
    if (editor.editing_param && editor.active_param_row == row &&
        is_path_prefix(path, editor.active_param_path)) {
        finish_param_edit(self, editor, true, true);
    }
    if (editor.active_param_row == row && is_path_prefix(path, editor.active_param_path)) {
        if (path.empty()) {
            editor.active_param_row = -1;
            editor.active_param_path.clear();
        } else {
            editor.active_param_path = path;
        }
    }
    if (auto it = editor.expanded_param_paths.find(row); it != editor.expanded_param_paths.end()) {
        for (auto pit = it->second.begin(); pit != it->second.end(); ) {
            if (is_path_prefix(path, *pit)) pit = it->second.erase(pit);
            else ++pit;
        }
        if (it->second.empty()) editor.expanded_param_paths.erase(it);
    }
    editor.layout_dirty = true;
    rebuild(self, editor);
    alg_widget_invalidate(self);
    return true;
}

bool toggle_param_path_expand_impl(alg_widget self, CodeEditor& editor, int row, const ParamPath& path) {
    if (!editor.source_mode || row < 0 || row >= static_cast<int>(editor.rows.size())) return false;
    const bool currently = is_param_path_expanded(editor, row, path);
    return set_param_path_expanded_impl(self, editor, row, path, !currently);
}

bool select_param_label_path(alg_widget self, CodeEditor& editor, int row, const ParamPath& path) {
    if (!editor.source_mode || row < 0 || row >= static_cast<int>(editor.rows.size()) || path.empty()) {
        return false;
    }
    if (editor.row >= 0 || editor.editing_param) finish(self, editor, true, false, false, false);
    const ParamPath table_path(path.begin(), path.end() - 1);
    if (!is_param_path_expanded(editor, row, table_path)) return false;
    const alg_rect body = alg_widget_get_bounds(self);
    sync_view(self, editor, body);
    const auto it = editor.param_tables.find(row);
    const ExpandedParamTable* node = nullptr;
    int leaf_idx = -1;
    if (it == editor.param_tables.end() || !find_param_table_and_index(it->second, path, node, leaf_idx)) {
        return false;
    }
    if (!node || leaf_idx < 0) return false;
    editor.row = -1;
    editor.column = -1;
    editor.active_row = row;
    editor.active_col = 0;
    editor.active_param_row = row;
    editor.active_param_path = path;
    editor.editing_param = false;
    editor.editing_param_key = false;
    editor.active_param_label = true;
    clear_row_selection(editor);
    if (editor.input.widget) alg_widget_set_visible(editor.input.widget, 0);
    alg_widget_set_focus(self);
    if (editor.caret_change) editor.caret_change(self, row, 0, 0, "", editor.caret_change_user);
    alg_widget_invalidate(self);
    return true;
}

bool begin_param_edit_path(alg_widget self, CodeEditor& editor, int row,
                           const ParamPath& path, float local_x, bool edit_key) {
    if (editor.readonly || !editor.source_mode || row < 0 || row >= static_cast<int>(editor.rows.size()) || path.empty()) {
        return false;
    }
    if (editor.row >= 0 || editor.editing_param) finish(self, editor, true, false, false, false);
    ParamPath table_path(path.begin(), path.end() - 1);
    if (!is_param_path_expanded(editor, row, table_path)) {
        if (!set_param_path_expanded_impl(self, editor, row, table_path, true)) return false;
    }
    const alg_rect body = alg_widget_get_bounds(self);
    sync_view(self, editor, body);
    const auto it = editor.param_tables.find(row);
    const ExpandedParamTable* node = nullptr;
    int leaf_idx = -1;
    if (it == editor.param_tables.end() ||
        !find_param_table_and_index(it->second, path, node, leaf_idx)) {
        return false;
    }
    const bool do_key = edit_key && (node->kind == ExpandedParamTable::TableKind::JsonObject);
    alg_rect vr = do_key
        ? param_key_cell_rect(editor, body, *node, leaf_idx)
        : param_value_cell_rect(editor, body, *node, leaf_idx);
    if (vr.y < body.y) {
        editor.viewport.y += vr.y - body.y - 4.0f;
        editor.viewport.clamp();
        vr = do_key
            ? param_key_cell_rect(editor, body, *node, leaf_idx)
            : param_value_cell_rect(editor, body, *node, leaf_idx);
    } else if (vr.y + vr.h > body.y + editor.viewport.view_h) {
        editor.viewport.y += (vr.y + vr.h) - (body.y + editor.viewport.view_h) + 4.0f;
        editor.viewport.clamp();
        vr = do_key
            ? param_key_cell_rect(editor, body, *node, leaf_idx)
            : param_value_cell_rect(editor, body, *node, leaf_idx);
    }
    if (!ensure_input_widget(self, editor, vr)) return false;
    sync_input_style(self, editor, true);
    alg_widget_set_style_number(editor.input.widget, ALG_STYLE_PADDING_X,
                                node->simple_mode ? 2.0f : 5.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(editor.input.widget, ALG_STYLE_PADDING_Y, 0.0f, ALG_STYLE_ANY_STATE);

    const std::string val = do_key
        ? node->meta[static_cast<size_t>(leaf_idx)].name
        : node->values[static_cast<size_t>(leaf_idx)];
    editor.row = -1;
    editor.column = -1;
    editor.active_row = row;
    editor.active_col = 0;
    editor.active_param_row = row;
    editor.active_param_path = path;
    editor.editing_param = true;
    editor.editing_param_key = do_key;
    editor.active_param_label = false;
    clear_row_selection(editor);
    editor.goal_x = -1.0f;

    alg_widget_set_bounds(editor.input.widget, &vr);
    alg_widget_set_text(editor.input.widget, val.c_str());
    editor.layout_dirty = true;
    sync_view(self, editor, body);
    sync_input(self, editor, body);
    algui_edit_box_empty_undo(editor.input.widget);
    alg_widget_set_visible(editor.input.widget, 1);
    alg_widget_set_focus(editor.input.widget);
    algui_edit_box_set_caret(editor.input.widget, edit_caret_at_x(self, val, local_x));
    notify_caret_change(self, editor);
    alg_widget_invalidate(self);
    return true;
}

bool begin_param_edit(alg_widget self, CodeEditor& editor, int row, int param_index, float local_x) {
    if (param_index < 0) return false;
    return begin_param_edit_path(self, editor, row, ParamPath{param_index}, local_x);
}

bool expand_all_param_paths_recursive(alg_widget self, CodeEditor& editor, int row) {
    if (!editor.source_mode || row < 0 || row >= static_cast<int>(editor.rows.size())) return false;
    if (editor.declarations[static_cast<size_t>(row)].kind != Declaration::None) return false;
    if (editor.row == row) finish(self, editor, true, false, false, false);
    else if (editor.editing_param && editor.active_param_row == row) {
        finish_param_edit(self, editor, true, false, false);
    }
    if (!can_expand_call_live(self, editor, row)) return false;

    auto& set = editor.expanded_param_paths[row];
    set.insert(ParamPath{});
    editor.layout_dirty = true;
    rebuild(self, editor);

    for (int depth = 0; depth < kMaxParamExpandDepth; ++depth) {
        const auto pt = editor.param_tables.find(row);
        if (pt == editor.param_tables.end()) break;
        std::vector<ParamPath> to_expand;
        collect_unexpanded_param_paths(pt->second, set, to_expand);
        if (to_expand.empty()) break;
        for (const auto& p : to_expand) {
            set.insert(p);
        }
        editor.layout_dirty = true;
        rebuild(self, editor);
    }
    alg_widget_invalidate(self);
    return editor.param_tables.find(row) != editor.param_tables.end();
}

void paint_param_toggle_box(alg_canvas* canvas, const alg_rect& tr, bool expanded, bool hovered,
                            bool dark, bool classic_simple) {
    if (classic_simple) {
        // 对齐原版易语言 kGlyphPlus9 / kGlyphMinus9：9×9 纯净 + / - 符号（亮色藏青 #000080，无外框）
        if (hovered) {
            const alg_color hbg = dark ? alg_color{60, 66, 80, 185} : alg_color{220, 230, 246, 200};
            alg_canvas_fill_round_rect(canvas, &tr, 2.5f, hbg);
        }
        const alg_color ink = hovered
            ? (dark ? alg_color{204, 228, 255, 255} : alg_color{0, 0, 196, 255})
            : (dark ? alg_color{138, 180, 242, 255} : alg_color{0, 0, 128, 255});
        const float cx = std::floor(tr.x + tr.w * 0.5f);
        const float cy = std::floor(tr.y + tr.h * 0.5f);
        const alg_rect hbar{cx - 4.0f, cy, 9.0f, 1.0f};
        alg_canvas_fill_rect(canvas, &hbar, ink);
        if (!expanded) {
            const alg_rect vbar{cx, cy - 4.0f, 1.0f, 9.0f};
            alg_canvas_fill_rect(canvas, &vbar, ink);
        }
        return;
    }
    const alg_color box_bg = hovered
        ? (dark ? alg_color{58, 58, 66, 255} : alg_color{224, 232, 248, 255})
        : (expanded ? (dark ? alg_color{46, 44, 66, 255} : alg_color{234, 230, 252, 255})
                    : (dark ? alg_color{38, 38, 42, 255} : alg_color{244, 247, 252, 255}));
    const alg_color box_border = hovered
        ? (dark ? alg_color{158, 146, 238, 255} : alg_color{86, 73, 176, 255})
        : (expanded ? (dark ? alg_color{138, 126, 224, 255} : alg_color{112, 72, 232, 255})
                    : (dark ? alg_color{86, 88, 98, 255} : alg_color{164, 178, 202, 255}));
    const alg_color sign_ink = hovered
        ? (dark ? alg_color{246, 246, 255, 255} : alg_color{42, 36, 120, 255})
        : (expanded ? (dark ? alg_color{210, 200, 255, 255} : alg_color{86, 73, 176, 255})
                    : (dark ? alg_color{156, 220, 254, 255} : alg_color{36, 92, 178, 255}));
    alg_canvas_fill_round_rect(canvas, &tr, 2.0f, box_bg);
    alg_canvas_stroke_round_rect(canvas, &tr, 2.0f, box_border, 1.0f);
    const alg_rect hbar{tr.x + 3.0f, std::floor(tr.y + tr.h * 0.5f), tr.w - 6.0f, 1.0f};
    alg_canvas_fill_rect(canvas, &hbar, sign_ink);
    if (!expanded) {
        const alg_rect vbar{std::floor(tr.x + tr.w * 0.5f), tr.y + 3.0f, 1.0f, tr.h - 6.0f};
        alg_canvas_fill_rect(canvas, &vbar, sign_ink);
    }
}

void paint_param_simple_gutter_toggles(CodeEditor& editor, alg_canvas* canvas,
                                       const alg_rect& body, int row,
                                       const ExpandedParamTable& tbl,
                                       const ResolvedEditorTheme& theme) {
    if (!tbl.simple_mode) return;
    for (size_t k = 0; k < tbl.values.size(); ++k) {
        const bool has_child = (k < tbl.children.size() && tbl.children[k] != nullptr);
        const bool expandable = (k < tbl.can_expand.size() && tbl.can_expand[k] != 0);
        if (expandable) {
            ParamPath item_path = tbl.path;
            item_path.push_back(static_cast<int>(k));
            const alg_rect tbox = param_child_toggle_rect(editor, body, tbl, static_cast<int>(k));
            if (tbox.y + tbox.h > body.y && tbox.y < body.y + editor.viewport.view_h) {
                const bool hovered = (editor.hover_param_toggle_row == row &&
                                      editor.hover_param_toggle_path == item_path);
                alg_canvas_fill_rect(canvas, &tbox, theme.bg);
                paint_param_toggle_box(canvas, tbox, has_child, hovered, theme.dark, true);
            }
        }
        if (has_child) {
            paint_param_simple_gutter_toggles(editor, canvas, body, row, *tbl.children[k], theme);
        }
    }
}

void paint_param_table(alg_widget self, CodeEditor& editor, alg_canvas* canvas,
                       const alg_rect& body, int row, const alg_rect& parent_bounds,
                       const ResolvedEditorTheme& theme) {
    const auto it = editor.param_tables.find(row);
    if (it == editor.param_tables.end()) return;
    const ExpandedParamTable& tbl = it->second;
    const alg_rect tr = param_table_rect_of(editor, body, tbl);
    if (tr.y >= body.y + editor.viewport.view_h || tr.y + tr.h <= body.y) return;

    if (tbl.simple_mode) {
        paint_param_table_simple_node(self, editor, canvas, body, row, tbl,
                                      parent_bounds.y + parent_bounds.h, theme);
        return;
    }

    if (theme.show_argument_lines) {
        const alg_color conn_col = theme.dark ? alg_color{92, 86, 138, 210} : alg_color{148, 142, 198, 210};
        const alg_rect parent_cell = cell_rect(editor, body, row, 0);
        paint_l_connector(canvas,
                          std::floor(parent_cell.x + 6.0f),
                          std::floor(parent_bounds.y + parent_bounds.h),
                          std::floor(tr.y + tbl.header_h * 0.5f),
                          tr.x, conn_col);
    }
    paint_param_table_node(self, editor, canvas, body, row, tbl, theme);
}

void paint_inline_argument_names(alg_widget self, CodeEditor& editor, alg_canvas* canvas,
                                 const alg_rect& body, int row, const alg_rect& bounds,
                                 const ResolvedEditorTheme& theme) {
    if (!editor.source_mode || !editor.param_provider) return;
    if (row < 0 || static_cast<size_t>(row) >= editor.rows.size()) return;
    if (editor.row == row || editor.param_tables.count(row) != 0) return;
    if (editor.rows[static_cast<size_t>(row)].empty()) return;
    const std::string& stmt = editor.rows[static_cast<size_t>(row)][0].text;
    if (stmt.empty()) return;

    ParsedCall call;
    if (!parse_statement_call(stmt, call, true)) return;
    if (call.kind != ParsedCall::Kind::Call || call.callee.empty() || call.args.empty()) return;

    constexpr int kMaxHintParams = 16;
    std::array<algui_code_param_meta, kMaxHintParams> raw_meta{};
    for (auto& m : raw_meta) m.struct_size = sizeof(algui_code_param_meta);
    int32_t variadic = 0;
    const int32_t total = editor.param_provider(
        self, row, stmt.c_str(), call.callee.c_str(), static_cast<int32_t>(call.open_paren_byte),
        raw_meta.data(), kMaxHintParams, &variadic, editor.param_provider_user);
    if (total <= 0) return;

    const int n_show = std::min<int>(std::min<int>(total, kMaxHintParams),
                                     std::min<int>(static_cast<int>(call.args.size()), 6));
    if (n_show <= 0) return;
    std::string hint = "参数: ";
    int added = 0;
    for (int i = 0; i < n_show; ++i) {
        if (!validate_param_meta(raw_meta[static_cast<size_t>(i)])) return;
        if (!raw_meta[static_cast<size_t>(i)].name_utf8[0]) continue;
        if (added > 0) hint += ", ";
        hint += raw_meta[static_cast<size_t>(i)].name_utf8;
        ++added;
    }
    if (added == 0) return;
    if (static_cast<int>(call.args.size()) > n_show || total > n_show) hint += " …";

    const alg_rect cr = cell_rect(editor, body, row, 0);
    const float stmt_w = table_text_width(self, stmt);
    const float badge_x = std::floor(cr.x + cell_padding(editor, row) + stmt_w + 14.0f);
    const float max_right = body.x + editor.viewport.view_w - 6.0f;
    if (badge_x + 36.0f >= max_right) return;
    const float hint_w = table_text_width(self, hint);
    const float badge_w = std::min(hint_w + 12.0f, max_right - badge_x);
    const float badge_h = std::max(14.0f, bounds.h - 4.0f);
    const alg_rect pill{badge_x, bounds.y + (bounds.h - badge_h) * 0.5f, badge_w, badge_h};
    const alg_color pill_bg = theme.dark ? alg_color{46, 46, 56, 175} : alg_color{236, 238, 248, 210};
    const alg_color pill_fg = theme.dark ? alg_color{158, 166, 198, 235} : alg_color{92, 98, 134, 235};
    alg_canvas_fill_round_rect(canvas, &pill, 3.0f, pill_bg);
    const alg_rect txt_r{pill.x + 6.0f, pill.y, std::max(1.0f, pill.w - 12.0f), pill.h};
    alg_canvas_push_clip_rect(canvas, &txt_r);
    alg_canvas_draw_text_sized(canvas, self, hint.c_str(), &txt_r, pill_fg,
                               ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 10.5f);
    alg_canvas_pop_clip(canvas);
}

} // namespace algui::code_editor
