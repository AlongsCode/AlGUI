// 控制台的数据模型：环形行缓冲、链接扫描、字符级选区导出与内嵌输入行。
#include "console_internal.h"
#include "shared/extras_util.h"
#include "shared/utf8.h"
#include "shared/widget_access.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace algui::console {

namespace {

bool console_ascii_ci_at(std::string_view s, size_t pos, const char* lit) {
    const size_t n = std::strlen(lit);
    if (pos + n > s.size()) return false;
    for (size_t i = 0; i < n; ++i) {
        unsigned char a = static_cast<unsigned char>(s[pos + i]);
        unsigned char b = static_cast<unsigned char>(lit[i]);
        if (a >= 'A' && a <= 'Z') a = static_cast<unsigned char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = static_cast<unsigned char>(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

bool console_utf8_punct_at(std::string_view s, size_t i) {
    static const char* const kPuncts[] = {"，", "。", "；", "：", "、", "）", "】",
                                          "》", "」", "”", "’", "！", "？"};
    for (const char* p : kPuncts) {
        const size_t n = std::strlen(p);
        if (i + n <= s.size() && s.compare(i, n, p) == 0) return true;
    }
    return false;
}

/// 常见顶级域名（仅用于识别裸域名，如 baidu.com）。
bool console_known_tld(std::string_view tld) {
    static const char* const kTlds[] = {
        "com", "net", "org", "cn", "io", "dev", "app", "ai", "co", "me", "tv", "cc", "info", "biz",
        "top", "xyz", "site", "online", "tech", "cloud", "gov", "edu", "mil", "int", "hk", "tw", "jp",
        "kr", "uk", "de", "fr", "ru", "us", "ca", "au", "sg", "my", "vn", "th", "in", "br", "nl", "se",
        "no", "ch", "it", "es", "pl", "eu", "asia", "mobi", "pro", "name", "vip", "win", "club", "shop",
        "store", "live", "news", "blog", "wiki", "link", "la", "gg", "sh", "fm", "im", "one", "work"};
    for (const char* t : kTlds) {
        if (tld.size() == std::strlen(t) && console_ascii_ci_at(tld, 0, t)) return true;
    }
    return false;
}

bool console_ascii_alpha(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

bool console_ascii_digit(unsigned char c) {
    return c >= '0' && c <= '9';
}

// 移动环形队首，使行数不超过上限。
void console_trim_to(alg_widget self, ConsoleState& s, int32_t max_lines) {
    (void)self;
    if (max_lines < 1) max_lines = 1;
    if (s.ring_cap <= 0 || s.count <= max_lines) return;
    while (s.count > max_lines && s.count > 0) {
        const ConsoleRow& old = console_row_at(s, 0);
        s.dead_bytes += old.text_len + old.time_len;
        s.head = (s.head + 1) % s.ring_cap;
        --s.count;
        ++s.trimmed;
    }
    for (int32_t i = 0; i < s.count; ++i) {
        s.rows[static_cast<size_t>(i)] = console_row_at(s, i);
    }
    s.head = 0;
}

} // namespace

/// 扫描一行正文里的 URL（带协议 / www. / 裸域名 / IPv4）与 Windows 绝对路径（盘符 / UNC）。
std::vector<ConsoleLinkSpan> console_scan_links(std::string_view body) {
    std::vector<ConsoleLinkSpan> out;
    const size_t n = body.size();
    auto add = [&](size_t a, size_t b, int32_t kind) {
        while (b > a) {
            const char c = body[b - 1];
            if (c == '.' || c == ',' || c == ';' || c == ':' || c == '!' || c == '?' || c == ')' ||
                c == ']' || c == '}' || c == '"' || c == '\'') {
                --b;
            } else {
                break;
            }
        }
        if (kind == ALGUI_CONSOLE_LINK_URL && b - a < 4) return;
        if (kind == ALGUI_CONSOLE_LINK_PATH && b - a < 3) return;
        out.push_back(ConsoleLinkSpan{static_cast<int32_t>(a), static_cast<int32_t>(b), kind});
    };
    auto is_path_start = [&](size_t i) -> bool {
        if (i + 2 < n && std::isalpha(static_cast<unsigned char>(body[i])) && body[i + 1] == ':' &&
            (body[i + 2] == '\\' || body[i + 2] == '/')) {
            return true;
        }
        return i + 1 < n && body[i] == '\\' && body[i + 1] == '\\';
    };
    auto prev_url_ok = [&](size_t i) -> bool {
        if (i == 0) return true;
        const unsigned char p = static_cast<unsigned char>(body[i - 1]);
        return !(std::isalnum(p) || p == '_' || p == '.' || p == '/' || p == '\\' || p == '@' || p == '-');
    };
    // 扩展 URL 尾部：可选的 :port 与 /path?query#frag，直到空白/引号/中文标点。
    auto extend_url_tail = [&](size_t j) -> size_t {
        while (j < n) {
            const unsigned char d = static_cast<unsigned char>(body[j]);
            if (d <= 0x20 || d == '"' || d == '\'' || d == '<' || d == '>' || d == '`' || d == '\\' ||
                d == '|' || d == '^' || d == '{' || d == '}') {
                break;
            }
            if (d >= 0x80) {
                if (console_utf8_punct_at(body, j)) break;
            }
            ++j;
        }
        return j;
    };
    auto valid_domain_at = [&](size_t pos, size_t* out_end) -> bool {
        size_t j = pos;
        while (j < n) {
            const unsigned char d = static_cast<unsigned char>(body[j]);
            if (std::isalnum(d) || d == '-' || d == '.') {
                ++j;
            } else {
                break;
            }
        }
        while (j > pos && body[j - 1] == '.') --j;
        const std::string_view host = body.substr(pos, j - pos);
        if (host.size() < 4 || host.empty() || host.front() == '-' || host.front() == '.' ||
            host.back() == '.' || host.back() == '-') {
            return false;
        }
        const size_t dot = host.rfind('.');
        if (dot == std::string_view::npos || dot == 0 || dot + 1 >= host.size()) return false;
        if (!console_known_tld(host.substr(dot + 1))) return false;
        // 每段标签非空且不以 '-' 开头/结尾
        size_t label_start = 0;
        for (size_t k = 0; k <= host.size(); ++k) {
            if (k == host.size() || host[k] == '.') {
                const size_t len = k - label_start;
                if (len == 0 || host[label_start] == '-' || host[k - 1] == '-') return false;
                label_start = k + 1;
            }
        }
        *out_end = j;
        return true;
    };
    auto valid_ipv4_at = [&](size_t pos, size_t* out_end, int* out_first, int* out_second) -> bool {
        size_t j = pos;
        int octets[4] = {0, 0, 0, 0};
        for (int part = 0; part < 4; ++part) {
            size_t digits = 0;
            int val = 0;
            while (j < n && console_ascii_digit(static_cast<unsigned char>(body[j])) && digits < 3) {
                val = val * 10 + (body[j] - '0');
                ++digits;
                ++j;
            }
            if (digits == 0 || val > 255) return false;
            octets[part] = val;
            if (part < 3) {
                if (j >= n || body[j] != '.') return false;
                ++j;
            }
        }
        if (j < n && (console_ascii_digit(static_cast<unsigned char>(body[j])) || body[j] == '.')) return false;
        *out_end = j;
        if (out_first) *out_first = octets[0];
        if (out_second) *out_second = octets[1];
        return true;
    };
    auto try_link_at = [&](size_t i, int32_t* kind, size_t* out_end) -> bool {
        // 显式协议（长写在前）
        static const char* const kSchemes[] = {"https://", "http://", "ftps://", "ftp://",
                                               "wss://",   "ws://",   "file://", "mailto:"};
        for (const char* sch : kSchemes) {
            if (console_ascii_ci_at(body, i, sch)) {
                const size_t s_end = i + std::strlen(sch);
                if (s_end >= n) return false;
                const unsigned char first = static_cast<unsigned char>(body[s_end]);
                if (first <= 0x20 || first == '"' || first == '\'' || first == '<' || first == '>' ||
                    first == '`') {
                    return false;
                }
                *kind = ALGUI_CONSOLE_LINK_URL;
                *out_end = extend_url_tail(s_end);
                return *out_end > s_end;
            }
        }
        // www. 开头
        if (console_ascii_ci_at(body, i, "www.") && i + 4 < n &&
            std::isalnum(static_cast<unsigned char>(body[i + 4]))) {
            size_t e = i;
            if (valid_domain_at(i, &e)) {
                *kind = ALGUI_CONSOLE_LINK_URL;
                *out_end = extend_url_tail(e);
                return *out_end > i;
            }
        }
        // IPv4（避免把裸版本号误判为链接，仅放行带 :端口 / 路径或常见内网/回环段）
        if (console_ascii_digit(static_cast<unsigned char>(body[i]))) {
            size_t e = i;
            int o0 = 0, o1 = 0;
            if (valid_ipv4_at(i, &e, &o0, &o1) && o0 > 0) {
                const bool has_tail = (e < n && (body[e] == ':' || body[e] == '/'));
                const bool local_ip = (o0 == 127 || o0 == 10 || (o0 == 192 && o1 == 168) ||
                                       (o0 == 172 && o1 >= 16 && o1 <= 31));
                if (has_tail || local_ip) {
                    *kind = ALGUI_CONSOLE_LINK_URL;
                    *out_end = extend_url_tail(e);
                    return *out_end > i;
                }
            }
        }
        // 裸域名（常见 TLD）
        if (console_ascii_alpha(static_cast<unsigned char>(body[i]))) {
            size_t e = i;
            if (valid_domain_at(i, &e)) {
                // 后面必须结束或接 :port / 路径分隔符，避免把普通单词当域名
                if (e == n || body[e] == ':' || body[e] == '/' || body[e] == '?' || body[e] == '#') {
                    *kind = ALGUI_CONSOLE_LINK_URL;
                    *out_end = extend_url_tail(e);
                    return *out_end > i;
                }
            }
        }
        return false;
    };
    size_t i = 0;
    while (i < n) {
        const unsigned char c = static_cast<unsigned char>(body[i]);
        if (c == '"' || c == '\'') {
            const size_t close = body.find(static_cast<char>(c), i + 1);
            if (close != std::string_view::npos && close > i + 1) {
                const std::string_view inner = body.substr(i + 1, close - i - 1);
                const std::vector<ConsoleLinkSpan> inner_links = console_scan_links(inner);
                if (!inner_links.empty() && inner_links.front().start == 0 &&
                    inner_links.front().end == static_cast<int32_t>(inner.size())) {
                    out.push_back(ConsoleLinkSpan{static_cast<int32_t>(i + 1), static_cast<int32_t>(close),
                                                  inner_links.front().kind});
                    i = close + 1;
                    continue;
                }
            }
        }
        if (prev_url_ok(i)) {
            int32_t kind = 0;
            size_t e = 0;
            if (try_link_at(i, &kind, &e)) {
                const size_t before = out.size();
                add(i, e, kind);
                if (out.size() > before) {
                    i = e;
                    continue;
                }
            }
        }
        if (prev_url_ok(i) && is_path_start(i)) {
            size_t j = i;
            while (j < n) {
                const unsigned char d = static_cast<unsigned char>(body[j]);
                if (d <= 0x20 || d == '"' || d == '\'' || d == '<' || d == '>' || d == '|' || d == '*' ||
                    d == '?') {
                    break;
                }
                if (d >= 0x80 && console_utf8_punct_at(body, j)) break;
                ++j;
            }
            const size_t before = out.size();
            add(i, j, ALGUI_CONSOLE_LINK_PATH);
            if (out.size() > before) {
                i = j;
                continue;
            }
        }
        ++i;
    }
    return out;
}

int32_t copy_console_field(std::string_view v, char* buf, int32_t cap) {
    const int32_t n = static_cast<int32_t>(v.size());
    if (buf == nullptr || cap < n + 1) {
        return n;      // 缓冲不够：返回所需长度且不写半截
    }
    if (!v.empty()) std::memcpy(buf, v.data(), v.size());
    buf[v.size()] = '\0';
    return n;
}

/// UTF-8 截断到字符簇边界（不劈半个字）。cap <= 0 = 不截。
std::string console_clamp_clusters(const char* utf8, int32_t cap) {
    if (utf8 == nullptr) return std::string();
    const std::string_view all(utf8);
    if (cap <= 0 || static_cast<int32_t>(all.size()) <= cap) return std::string(all);
    size_t fit = 0;
    size_t pos = 0;
    while (pos < all.size()) {
        const size_t nxt = cluster_next(all, pos);
        if (nxt <= pos || static_cast<int32_t>(nxt) > cap) break;
        fit = nxt;
        pos = nxt;
    }
    return std::string(all.substr(0, fit));
}

/// 把字节偏移夹到行正文边界并对齐到 UTF-8 字符簇边界，避免选区落在半个汉字里。
int32_t console_clamp_off(std::string_view body, int32_t off) {
    if (off <= 0) return 0;
    if (off >= static_cast<int32_t>(body.size())) return static_cast<int32_t>(body.size());
    size_t pos = 0;
    int32_t best = 0;
    while (pos < body.size()) {
        const size_t nxt = cluster_next(body, pos);
        if (nxt <= pos) break;
        if (static_cast<int32_t>(nxt) > off) break;
        best = static_cast<int32_t>(nxt);
        pos = nxt;
    }
    return best;
}

/// 归一化字符级选区。返回 false 表示没选中或只是单击落点（零宽）。
bool console_sel_get(const ConsoleState& s, int32_t* lo_row, int32_t* lo_off, int32_t* hi_row,
                     int32_t* hi_off) {
    if (s.sel_anchor < 0 || s.sel_focus < 0 || s.count <= 0) return false;
    int32_t ar = std::clamp(s.sel_anchor, 0, s.count - 1);
    int32_t fr = std::clamp(s.sel_focus, 0, s.count - 1);
    int32_t ao = console_clamp_off(console_text_view(s, console_row_at(s, ar)), s.sel_anchor_off);
    int32_t fo = console_clamp_off(console_text_view(s, console_row_at(s, fr)), s.sel_focus_off);
    if (ar == fr && ao == fo) return false;
    if (ar > fr || (ar == fr && ao > fo)) {
        std::swap(ar, fr);
        std::swap(ao, fo);
    }
    *lo_row = ar;
    *lo_off = ao;
    *hi_row = fr;
    *hi_off = fo;
    return true;
}

/// 兼容旧接口：选区覆盖的显示行闭区间（非空字符选区才有）。
bool console_sel_range(const ConsoleState& s, int32_t* lo, int32_t* hi) {
    int32_t a = 0, ao = 0, b = 0, bo = 0;
    if (!console_sel_get(s, &a, &ao, &b, &bo)) {
        *lo = 1;
        *hi = 0;
        return false;
    }
    *lo = a;
    *hi = b;
    return true;
}

/// 字符级选区转换成导出文本（按字符片段复制，跨行时行间补 '\n'）。
int32_t console_build_sel_text(const ConsoleState& s, char* buf, int32_t cap, int32_t* out_rows) {
    if (out_rows != nullptr) *out_rows = 0;
    int32_t lo = 0, lo_off = 0, hi = 0, hi_off = 0;
    if (!console_sel_get(s, &lo, &lo_off, &hi, &hi_off)) {
        if (buf != nullptr && cap > 0) buf[0] = '\0';
        return 0;
    }
    int32_t need = 0;
    for (int32_t i = lo; i <= hi; ++i) {
        const ConsoleRow& r = console_row_at(s, i);
        const std::string_view stamp = console_time_view(s, r);
        const std::string_view body = console_text_view(s, r);
        int32_t begin = i == lo ? lo_off : 0;
        int32_t end = i == hi ? hi_off : static_cast<int32_t>(body.size());
        begin = console_clamp_off(body, begin);
        end = console_clamp_off(body, end);
        if (end < begin) end = begin;
        // 整行从头选中时保留时间戳前缀，和旧的行选择复制格式兼容。
        if (begin == 0 && !stamp.empty()) need += static_cast<int32_t>(stamp.size()) + 1;
        need += end - begin;
        if (i < hi) need += 1;
    }
    if (out_rows != nullptr) *out_rows = hi - lo + 1;
    if (buf == nullptr) return need;
    if (cap < need + 1) return need;
    char* p = buf;
    for (int32_t i = lo; i <= hi; ++i) {
        const ConsoleRow& r = console_row_at(s, i);
        const std::string_view stamp = console_time_view(s, r);
        const std::string_view body = console_text_view(s, r);
        int32_t begin = i == lo ? lo_off : 0;
        int32_t end = i == hi ? hi_off : static_cast<int32_t>(body.size());
        begin = console_clamp_off(body, begin);
        end = console_clamp_off(body, end);
        if (end < begin) end = begin;
        if (begin == 0 && !stamp.empty()) {
            std::memcpy(p, stamp.data(), stamp.size());
            p += stamp.size();
            *p++ = ' ';
        }
        if (end > begin) {
            std::memcpy(p, body.data() + begin, static_cast<size_t>(end - begin));
            p += end - begin;
        }
        if (i < hi) *p++ = '\n';
    }
    *p = '\0';
    return need;
}

// 样式可能随时调低行数上限，布局时也要检查。超限后分批移除旧行，减少重复调整。
void console_trim(alg_widget self, ConsoleState& s) {
    int32_t max_lines =
        static_cast<int32_t>(style_num(self, ALGUI_STYLE_CONSOLE_MAX_LINES, 2000.0f));
    if (max_lines < 1) max_lines = 1;
    if (s.count <= max_lines) return;
    const int32_t before = s.count;
    int32_t target = max_lines - max_lines / 4;      // 按批：丢到 3/4 上限
    if (target < 1) target = 1;
    if (target > max_lines) target = max_lines;
    console_trim_to(self, s, target);
    const int32_t dropped = before - s.count;
    const size_t want = static_cast<size_t>(s.count) + 1;
    if (dropped > 0 && !s.prefix_dirty && s.prefix.size() == static_cast<size_t>(before) + 1) {
        // 前缀平移：new[i] = old[i + dropped] - old[dropped]（都是 float 搬运，不测量）
        const float base = s.prefix[static_cast<size_t>(dropped)];
        for (size_t i = 0; i < want; ++i) {
            s.prefix[i] = s.prefix[i + static_cast<size_t>(dropped)] - base;
        }
        s.prefix.resize(want);
    } else {
        s.prefix_dirty = true;
        if (s.prefix.size() != want) s.prefix.assign(want, 0.0f);
    }
    // 选中/悬停夹回合法区间（丢头之后旧行号可能已经不存在了）
    if (s.sel_anchor >= s.count) s.sel_anchor = s.count > 0 ? s.count - 1 : -1;
    if (s.sel_focus >= s.count) s.sel_focus = s.count > 0 ? s.count - 1 : -1;
    if (s.sel_anchor >= 0 && s.sel_anchor < s.count) {
        s.sel_anchor_off = console_clamp_off(console_text_view(s, console_row_at(s, s.sel_anchor)),
                                             s.sel_anchor_off);
    } else {
        s.sel_anchor_off = 0;
    }
    if (s.sel_focus >= 0 && s.sel_focus < s.count) {
        s.sel_focus_off = console_clamp_off(console_text_view(s, console_row_at(s, s.sel_focus)),
                                            s.sel_focus_off);
    } else {
        s.sel_focus_off = 0;
    }
    if (s.hover >= s.count) s.hover = -1;
}

// 启用输入行后按需创建编辑框。
void console_input_ensure(alg_widget self, ConsoleState& s) {
    if (style_num(self, ALGUI_STYLE_CONSOLE_INPUT, 0.0f) <= 0.5f) {
        s.input_tried = 0;      // 关掉再打开时允许重建
        // 关闭输入时同步隐藏子控件，避免遮挡日志区。
        if (s.input != 0) alg_widget_set_visible(s.input, 0);
        return;
    }
    if (s.input != 0) {
        alg_widget_set_visible(s.input, 1);     // 重新打开
        return;
    }
    if (s.input_tried != 0) return;
    s.input_tried = 1;
    const alg_rect body = alg_widget_get_bounds(self);
    // 输入行按样式高度初始化，绘制时按 geo.input 布局。
    float ih = style_num(self, ALGUI_STYLE_CONSOLE_INPUT_H, 28.0f);
    if (ih <= 0.0f) ih = 28.0f;
    if (ih > body.h) ih = body.h;
    const alg_rect r{body.x, body.y + body.h - ih, body.w, ih};
    alg_widget e = alg_widget_create_ex(self, ALGUI_CLASS_EDIT_BOX, &r);
    if (e == 0) return;
    alg_widget_set_font_size(e, s.font_size);
    alg_widget_set_style_color_all(e, ALG_STYLE_BACKGROUND, alg_color{255, 255, 255, 255});
    alg_widget_set_style_color_all(e, ALG_STYLE_TEXT_COLOR, alg_color{23, 26, 33, 255});
    algui_edit_box_set_placeholder(e, "输入… 回车提交");
    // Enter 提交：走键盘钩子（内核先沿焦点控件的父链问钩子，没人认领才给控件过程）。
    // 拦截回车，避免编辑框重复处理。
    alg_widget_on_key(e, [](alg_widget w, int32_t key, int32_t, int32_t, int32_t, void* user) {
        (void)w;
        if (key != ALG_KEY_ENTER) return 0;
        auto console = alg_widget_from_user(user);
        ConsoleState* cs = console_of(console);
        if (cs == 0 || cs->input == 0) return 0;
        const char* text = alg_widget_get_text(cs->input);
        if (text == nullptr) return 1;
        cs->submit_text.assign(text);            // 回调期间有效：控件自身持有一份副本
        alg_widget_set_text(cs->input, "");      // 先清空，再发回调（应用可在回调里回显一行）
        if (cs->on_submit != nullptr) {
            cs->on_submit(console, cs->submit_text.c_str(), cs->submit_user);
        }
        return 1;
    }, alg_widget_to_user(self));
    s.input = e;
}

/// 程序化提交 / 回车提交共用的一条路（清空输入框 + 发回调）
int32_t console_do_submit(alg_widget self, ConsoleState& s) {
    if (s.input == 0) return 0;
    const char* text = alg_widget_get_text(s.input);
    if (text == nullptr || text[0] == '\0') return 0;
    s.submit_text.assign(text);
    alg_widget_set_text(s.input, "");
    if (s.on_submit != nullptr) s.on_submit(self, s.submit_text.c_str(), s.submit_user);
    return 1;
}

/// 追加一行（一次调用 = 一行）。返回逻辑行号（失败 -1）。
int32_t console_add_row(alg_widget self, ConsoleState& s, int32_t level, const char* time_utf8,
                        const char* text_utf8, int32_t side, const char* sender_utf8,
                        bool separator) {
    int32_t max_lines =
        static_cast<int32_t>(style_num(self, ALGUI_STYLE_CONSOLE_MAX_LINES, 2000.0f));
    if (max_lines < 1) max_lines = 1;
    // 追加前记录是否已经滚到底部。
    const bool was_bottom = console_is_bottom(self, s);

    const std::string body = console_clamp_clusters(text_utf8, kConsoleTextCap);
    const std::string stamp = console_clamp_clusters(time_utf8, kConsoleTimeCap);
    const std::string who = console_clamp_clusters(sender_utf8, kConsoleTimeCap);

    ConsoleRow r;
    r.level = console_clamp_level(level);
    r.separator = separator ? 1 : 0;
    r.side = (side == ALG_CONSOLE_SIDE_RIGHT) ? ALG_CONSOLE_SIDE_RIGHT : ALG_CONSOLE_SIDE_LEFT;
    r.name_off = static_cast<int32_t>(s.arena.size());
    r.name_len = static_cast<int32_t>(who.size());
    s.arena.append(who);
    r.time_off = static_cast<int32_t>(s.arena.size());
    r.time_len = static_cast<int32_t>(stamp.size());
    s.arena.append(stamp);
    r.text_off = static_cast<int32_t>(s.arena.size());
    r.text_len = static_cast<int32_t>(body.size());
    s.arena.append(body);

    // 向环形缓冲区写入一行。
    if ((s.count + 1 > s.ring_cap)) {
        const int32_t old_cap = s.ring_cap;
        const int32_t new_cap = old_cap > 0 ? old_cap * 2 : 4;
        std::vector<ConsoleRow> fresh(static_cast<size_t>(new_cap));
        for (int32_t i = 0; i < s.count; ++i) fresh[static_cast<size_t>(i)] = console_row_at(s, i);
        fresh[static_cast<size_t>(s.count)] = r;
        s.rows.swap(fresh);
        s.ring_cap = new_cap;
        s.head = 0;
        ++s.count;
    } else if (s.count < s.ring_cap) {
        s.rows[static_cast<size_t>(s.count)] = r;   // 还没满：head 一定是 0（只有首次长大时才回零）
        ++s.count;
    } else {
        s.rows[static_cast<size_t>(s.head)] = r;    // 缓冲区已满时覆盖最旧的记录。
        s.head = (s.head + 1) % s.ring_cap;
        ++s.trimmed;
        s.prefix_dirty = true;   // 行整体前移了一格（count 没变），前缀必须重算
    }
    // 插入之后统一丢一次头：只在这里判上限（按批丢 + 前缀便宜平移，见 console_trim）
    const int32_t before_trim = s.count;
    console_trim(self, s);
    if (console_msg_style(self, s).bubble && s.count > 0 && before_trim != s.count) {
        // 移除队首后，新的首条气泡可能需要显示发送者名称。
        console_row_mut(s, 0).height = 0.0f;
    }
    // 保留已测行高和前缀和，追加时只计算新增行，避免每行都遍历整个日志。

    // 已弃用空间超过有效数据大小时重建 arena。
    if (s.dead_bytes > 0 && s.dead_bytes > static_cast<int32_t>(s.arena.size()) / 2 &&
        !s.rows.empty()) {
        std::string fresh;
        fresh.reserve(s.arena.size() - static_cast<size_t>(s.dead_bytes));
        for (int32_t i = 0; i < s.count; ++i) {
            const ConsoleRow src = console_row_at(s, i);
            ConsoleRow dst = src;
            dst.time_off = static_cast<int32_t>(fresh.size());
            if (src.time_len > 0) {
                fresh.append(s.arena, static_cast<size_t>(src.time_off),
                             static_cast<size_t>(src.time_len));
            }
            dst.text_off = static_cast<int32_t>(fresh.size());
            if (src.text_len > 0) {
                fresh.append(s.arena, static_cast<size_t>(src.text_off),
                             static_cast<size_t>(src.text_len));
            }
            s.rows[static_cast<size_t>((s.head + i) % s.ring_cap)] = dst;
        }
        s.arena.swap(fresh);
        s.dead_bytes = 0;
    }

    // 用户正在阅读历史记录时保留当前位置，否则跟随新增行。
    console_prefix_sync(nullptr, self, s);
    s.vp.content_h = console_content_h(s);
    if (was_bottom && style_num(self, ALGUI_STYLE_CONSOLE_AUTOSCROLL, 1.0f) > 0.5f) {
        s.vp.y = s.vp.max_y();
    } else if (s.vp.y > s.vp.max_y()) {
        s.vp.y = s.vp.max_y();
    }
    console_sync_stick(self, s);
    return s.count - 1;
}

} // namespace algui::console
