#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace algui::code_editor {

inline std::string_view trim_source(std::string_view text) {
    const auto first = text.find_first_not_of(" \t");
    if (first == std::string_view::npos) return {};
    return text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

inline bool starts_with_decl_kw(std::string_view t, std::string_view kw) {
    if (kw.empty() || !t.starts_with(kw)) return false;
    if (t.size() == kw.size()) return true;
    const char c = t[kw.size()];
    return c == ' ' || c == '\t' || c == ',';
}

inline bool starts_with_directive(std::string_view t, std::string_view kw) {
    if (kw.empty() || !t.starts_with(kw)) return false;
    t.remove_prefix(kw.size());
    return t.empty() || t.front() == ' ' || t.front() == '\t' ||
           t.front() == '(' || t.starts_with("（");
}

inline bool is_doc_header_directive(std::string_view line) {
    const auto t = trim_source(line);
    return t.starts_with(".版本") || t.starts_with(".支持库");
}

inline bool is_single_decl_directive(std::string_view line) {
    const auto t = trim_source(line);
    static constexpr std::string_view kDeclPrefixes[] = {
        ".程序集变量", ".程序集", ".类", ".局部变量", ".全局变量", ".数据类型",
        ".子程序", ".参数", ".成员", ".DLL命令", ".DLL库",
        ".DLL入口", ".DLL参数", ".常量", ".图片资源", ".声音资源"
    };
    for (std::string_view kw : kDeclPrefixes) {
        if (starts_with_decl_kw(t, kw)) return true;
    }
    return false;
}

inline size_t find_field_comma(std::string_view text, size_t start, size_t end, bool quote_aware) {
    if (start >= end) return end;
    if (!quote_aware) {
        const size_t pos = text.find(',', start);
        return (pos == std::string_view::npos || pos > end) ? end : pos;
    }
    bool in_ascii_quote = false;
    int cn_quote_depth = 0;
    for (size_t i = start; i < end; ++i) {
        if (text[i] == '"' && cn_quote_depth == 0) {
            in_ascii_quote = !in_ascii_quote;
        } else if (!in_ascii_quote && text.substr(i, end - i).starts_with("“")) {
            ++cn_quote_depth;
            i += std::string_view("“").size() - 1;
        } else if (!in_ascii_quote && cn_quote_depth > 0 && text.substr(i, end - i).starts_with("”")) {
            --cn_quote_depth;
            i += std::string_view("”").size() - 1;
        } else if (!in_ascii_quote && cn_quote_depth == 0 && text[i] == ',') {
            return i;
        }
    }
    return end;
}

inline std::vector<std::string> split_quote_aware_fields(
    std::string_view text, size_t max_fields, bool quote_aware = true) {
    std::vector<std::string> fields;
    while (max_fields == 0 || fields.size() + 1 < max_fields) {
        const size_t comma = find_field_comma(text, 0, text.size(), quote_aware);
        if (comma >= text.size()) break;
        fields.emplace_back(trim_source(text.substr(0, comma)));
        text.remove_prefix(comma + 1);
    }
    fields.emplace_back(trim_source(text));
    return fields;
}

inline std::string unquote_easy_literal(std::string_view v) {
    v = trim_source(v);
    if (v.size() >= 2 && v.front() == '"' && v.back() == '"') {
        return std::string(v.substr(1, v.size() - 2));
    }
    constexpr std::string_view kLQ = "“";
    constexpr std::string_view kRQ = "”";
    if (v.size() >= kLQ.size() + kRQ.size() && v.starts_with(kLQ) && v.ends_with(kRQ)) {
        return std::string(v.substr(kLQ.size(), v.size() - kLQ.size() - kRQ.size()));
    }
    return std::string(v);
}

inline std::vector<std::string> split_lines_crlf(std::string_view text, bool strip_bom = true) {
    if (strip_bom && text.starts_with("\xef\xbb\xbf")) {
        text.remove_prefix(3);
    }
    std::vector<std::string> lines;
    size_t p = 0;
    while (p <= text.size()) {
        const size_t nl = text.find('\n', p);
        std::string_view ln = (nl == std::string_view::npos)
            ? text.substr(p) : text.substr(p, nl - p);
        if (!ln.empty() && ln.back() == '\r') ln.remove_suffix(1);
        lines.emplace_back(ln);
        if (nl == std::string_view::npos) break;
        p = nl + 1;
    }
    return lines;
}

// 规范化原版 e.exe 剪贴板文本：按需剥离 .版本/.支持库，
// 并将原版 6 段式 .DLL命令 + .参数 转为 .DLL命令/.DLL库/.DLL入口/.DLL参数。
inline void normalize_easy_clipboard_lines(
    std::vector<std::string>& lines, bool strip_doc_headers, bool trim_trailing_blanks = true) {
    if (!lines.empty() && lines[0].starts_with("\xef\xbb\xbf")) {
        lines[0].erase(0, 3);
    }
    std::vector<std::string> out;
    out.reserve(lines.size() + 8);
    size_t i = 0;
    if (strip_doc_headers) {
        while (i < lines.size()) {
            const auto t = trim_source(lines[i]);
            if (t.empty() || is_doc_header_directive(t)) {
                ++i;
                continue;
            }
            break;
        }
    }
    while (i < lines.size()) {
        const auto t = trim_source(lines[i]);
        if (strip_doc_headers && is_doc_header_directive(t)) {
            ++i;
            continue;
        }
        if (starts_with_decl_kw(t, ".DLL命令")) {
            bool already_native = false;
            bool has_following_legacy_param = false;
            for (size_t k = i + 1; k < lines.size(); ++k) {
                const auto tk = trim_source(lines[k]);
                if (tk.empty() || starts_with_decl_kw(tk, ".属性")) continue;
                if (starts_with_decl_kw(tk, ".DLL库") ||
                    starts_with_decl_kw(tk, ".DLL入口") ||
                    starts_with_decl_kw(tk, ".DLL参数")) {
                    already_native = true;
                } else if (starts_with_decl_kw(tk, ".参数")) {
                    has_following_legacy_param = true;
                }
                break;
            }
            if (!already_native) {
                const std::string_view rest = t.substr(std::string_view(".DLL命令").size());
                const auto f = split_quote_aware_fields(rest, 6);
                const std::string name = f.size() > 0 ? f[0] : std::string{};
                const std::string ret  = f.size() > 1 ? f[1] : std::string{};
                const bool f2_quoted = f.size() > 2 && !f[2].empty() &&
                    (f[2].front() == '"' || std::string_view(f[2]).starts_with("“"));
                const bool compact_4_field = !has_following_legacy_param && f.size() <= 4 &&
                    f.size() >= 3 && !f2_quoted && f[2] == "公开";
                std::string lib, api, pub, remark;
                if (compact_4_field) {
                    pub = "公开";
                    if (f.size() > 3) remark = f[3];
                } else {
                    if (f.size() > 2) lib = unquote_easy_literal(f[2]);
                    if (f.size() > 3) api = unquote_easy_literal(f[3]);
                    if (f.size() > 4 && f[4].find("公开") != std::string::npos) pub = "公开";
                    if (f.size() > 5) remark = f[5];
                }
                std::string hdr = ".DLL命令 " + name + ", " + ret + ", " + pub;
                if (!remark.empty()) hdr += ", " + remark;
                out.push_back(std::move(hdr));
                ++i;
                while (i < lines.size() && starts_with_decl_kw(trim_source(lines[i]), ".属性")) {
                    out.push_back(lines[i++]);
                }
                out.push_back(".DLL库 " + lib);
                out.push_back(".DLL入口 " + api);
                while (i < lines.size()) {
                    const auto tk = trim_source(lines[i]);
                    if (starts_with_decl_kw(tk, ".参数")) {
                        const auto pf = split_quote_aware_fields(tk.substr(std::string_view(".参数").size()), 4);
                        const std::string pname = pf.size() > 0 ? pf[0] : std::string{};
                        const std::string ptype = pf.size() > 1 ? pf[1] : std::string{};
                        const std::string pflags = pf.size() > 2 ? pf[2] : std::string{};
                        const std::string premark = pf.size() > 3 ? pf[3] : std::string{};
                        const bool byref = pflags.find("传址") != std::string::npos ||
                                           pflags.find("参考") != std::string::npos;
                        const bool is_arr = pflags.find("数组") != std::string::npos;
                        std::string dp = ".DLL参数 " + pname + ", " + ptype + ", " +
                                         (byref ? "传址" : "") + ", " + (is_arr ? "数组" : "");
                        if (!premark.empty()) dp += ", " + premark;
                        out.push_back(std::move(dp));
                        ++i;
                        while (i < lines.size() && starts_with_decl_kw(trim_source(lines[i]), ".属性")) {
                            out.push_back(lines[i++]);
                        }
                        continue;
                    }
                    break;
                }
                continue;
            }
        }
        out.push_back(lines[i++]);
    }
    if (trim_trailing_blanks) {
        while (out.size() > 1 && trim_source(out.back()).empty()) out.pop_back();
    }
    lines = std::move(out);
}

} // namespace algui::code_editor
