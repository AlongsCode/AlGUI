#include "code_editor_param_internal.h"

#include "../base/edit_line.h"

namespace algui::code_editor {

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

} // namespace algui::code_editor
