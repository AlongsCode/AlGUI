// 控制台的文本测量、软折行、行高前缀和、气泡几何、视口布局与字符/链接命中测试。
#include "console_internal.h"
#include "shared/extras_util.h"
#include "shared/utf8.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

namespace algui::console {

namespace {

/// 折行宽度：视口宽 − 左右留白
float console_wrap_w(alg_widget self, const ConsoleState& s) {
    const float pad_x = style_num(self, ALGUI_STYLE_CONSOLE_PAD_X, 6.0f);
    const float gutter = style_num(self, ALGUI_STYLE_CONSOLE_GUTTER_W, 76.0f);
    // 正文从时间栏右侧开始（无时间栏时从左侧留白开始），可用宽度必须扣掉左侧占位与右侧留白，
    // 否则测量折行宽与绘制可用宽不一致，长文本会多折行、行高算少而重叠/被裁切。
    const float left = gutter > 0.0f ? gutter : pad_x;
    const float w = s.vp.view_w - left - pad_x;
    return w > 1.0f ? w : 1.0f;
}

/// 同一发送者的连续消息仅在第一条显示发送者和时间。
/// O(1)：只看前一条（不预计算、不分组表）。
bool console_msg_show_name(const ConsoleState& s, int32_t index) {
    if (index <= 0) return true;
    const ConsoleRow& r = console_row_at(s, index);
    const ConsoleRow& p = console_row_at(s, index - 1);
    if (p.side != r.side) return true;
    return console_sender_view(s, p) != console_sender_view(s, r);
}

// 日志和气泡共用行高测量。
void console_measure_row(alg_canvas* canvas, alg_widget self, ConsoleState& s, int32_t index,
                         const ConsoleMsgStyle& m, float per_line, float wrap_w, bool wrap) {
    ConsoleRow& r = console_row_mut(s, index);
    const std::string_view body = console_text_view(s, r);
    if (r.separator != 0) {
        // 日期分隔条：高 = 单行高 + 上下留白；与气泡形态无关（两种形态同高）
        r.show_name = 0;
        r.height = per_line + m.sep_pad * 2.0f;
        return;
    }
    if (!m.bubble) {
        r.show_name = 0;
        const int32_t lines =
            console_wrapped_lines(canvas, self, body, wrap ? wrap_w : 0.0f, nullptr);
        r.height = per_line * static_cast<float>(lines > 0 ? lines : 1);
        return;
    }
    r.show_name = (m.name_h > 0.0f && console_msg_show_name(s, index)) ? 1 : 0;
    const float box_w = console_msg_box_w(canvas, self, s, r, m);
    float text_w = box_w - m.pad * 2.0f;
    if (text_w < 1.0f) text_w = 1.0f;
    const int32_t lines = console_wrapped_lines(canvas, self, body, text_w, nullptr);
    const float box_h = static_cast<float>(lines > 0 ? lines : 1) * per_line + m.pad * 2.0f;
    r.height = (r.show_name != 0 ? m.name_h : 0.0f) + box_h + m.gap;
}

/// 按需量行高：只在缓存键变化后重算。
void console_measure_rows(alg_canvas* canvas, alg_widget self, ConsoleState& s) {
    const bool wrap = style_num(self, ALGUI_STYLE_CONSOLE_WRAP, 1.0f) > 0.5f;
    const float line_h = console_line_h(canvas, self, s);
    const float wrap_w = console_wrap_w(self, s);
    const float want_w = wrap ? wrap_w : 0.0f;
    const float want_row_h = style_num(self, ALGUI_STYLE_CONSOLE_ROW_H, 0.0f);
    const ConsoleMsgStyle msg = console_msg_style(self, s);
    const int32_t want_mode = msg.bubble ? 1 : 0;
    const bool key_same = s.measure_done && s.cache_wrap == (wrap ? 1 : 0) &&
                          s.cache_w == want_w && s.cache_row_h == want_row_h &&
                          s.cache_line_h == line_h && s.cache_mode == want_mode &&
                          s.cache_bubble_w == msg.max_w && s.cache_bubble_pad == msg.pad &&
                          s.cache_msg_gap == msg.gap && s.cache_msg_name_h == msg.name_h &&
                          s.cache_sep_pad == msg.sep_pad;
    const float per_line = want_row_h > line_h ? want_row_h : line_h;
    if (key_same) {
        // 缓存有效时只测量高度尚未确定的行。
        if (s.ring_cap <= 0) return;
        for (int32_t i = 0; i < s.count; ++i) {
            if (console_row_at(s, i).height > 0.0f) continue;
            console_measure_row(canvas, self, s, i, msg, per_line, want_w, wrap);
        }
        return;
    }
    const int32_t cap = s.ring_cap;
    auto remember_key = [&]() {
        s.cache_wrap = wrap ? 1 : 0;
        s.cache_w = want_w;
        s.cache_line_h = line_h;
        s.cache_row_h = want_row_h;
        s.cache_mode = want_mode;
        s.cache_bubble_w = msg.max_w;
        s.cache_bubble_pad = msg.pad;
        s.cache_msg_gap = msg.gap;
        s.cache_msg_name_h = msg.name_h;
        s.cache_sep_pad = msg.sep_pad;
        s.measure_done = true;
    };
    if (cap <= 0) {
        remember_key();
        return;
    }
    for (int32_t i = 0; i < s.count; ++i) {
        // 单行高包含上下留白。气泡另计容器边距、间距和发送者名称。
        console_measure_row(canvas, self, s, i, msg, per_line, wrap ? want_w : 0.0f, wrap);
    }
    remember_key();
    s.prefix_dirty = true;
}

} // namespace

// 按字符簇折行，保留多字节字符。
alg_size console_measure_once(alg_canvas* canvas, alg_widget self, const char* text, float max_w) {
    if (canvas != nullptr) return alg_canvas_measure_text(canvas, self, text, max_w);
    return alg_window_measure_text(alg_widget_window(self), self, text, max_w);
}

// 按实际绘制宽度查询文本引擎，避免手工折行与排版结果偏离。
int32_t console_wrapped_lines(alg_canvas* canvas, alg_widget self, std::string_view para,
                              float max_w, float* out_line_h) {
    if (para.empty() || max_w <= 0.0f) {
        if (out_line_h != nullptr) *out_line_h = 0.0f;
        return 1;
    }
    // 使用相同字体测量单行字形高度。
    const alg_size one = console_measure_once(canvas, self, "Ag", 1e6f);
    if (out_line_h != nullptr) *out_line_h = one.h;
    const std::string text(para);
    // 优先用排版后端的精确行数，避免按总高除以单行高四舍五入导致行高分配偏差。
    if (canvas != nullptr) {
        int32_t n = 0;
        float widest = 0.0f;
        if (alg_canvas_measure_text_lines(canvas, self, text.c_str(), max_w, &n, &widest) != 0 &&
            n > 0) {
            return n;
        }
    } else if (alg_widget_window(self) != 0) {
        int32_t n = 0;
        float widest = 0.0f;
        if (alg_window_measure_text_lines(alg_widget_window(self), self, text.c_str(), max_w,
                                          &n, &widest) != 0 && n > 0) {
            return n;
        }
    }
    const alg_size sz = console_measure_once(canvas, self, text.c_str(), max_w);
    const float line = one.h > 0.0f ? one.h : sz.h;
    if (sz.h <= 0.0f || line <= 0.0f) return 1;
    int32_t lines = static_cast<int32_t>((sz.h + line * 0.5f) / line);
    if (lines < 1) lines = 1;
    if (lines > 8192) lines = 8192;      // 限制极端长行的最大折行数
    return lines;
}

// 显式行高不得小于字体需要的高度。
float console_line_h(alg_canvas* canvas, alg_widget self, ConsoleState& s) {
    const float fixed = style_num(self, ALGUI_STYLE_CONSOLE_ROW_H, 0.0f);
    const float pad_y = style_num(self, ALGUI_STYLE_CONSOLE_ROW_PAD, 2.0f);
    const float font = style_num(self, ALG_STYLE_FONT_SIZE, 13.0f);
    if (s.cache_font != font || s.cache_row_h != fixed) {
        s.cache_line_h = -1.0f;
        s.cache_font = font;
        s.cache_row_h = fixed;
        s.measure_done = false;
    }
    if (fixed > 0.0f) return fixed;
    if (s.cache_line_h > 0.0f) return s.cache_line_h;
    float measured = 0.0f;
    if (canvas != nullptr) {
        const alg_size sz = alg_canvas_measure_text(canvas, self, "Ag", 1e6f);
        if (sz.h > 0.0f) measured = sz.h;
    } else if (alg_widget_window(self) != 0) {
        const alg_size sz = alg_window_measure_text(alg_widget_window(self), self, "Ag", 1e6f);
        if (sz.h > 0.0f) measured = sz.h;
    }
    if (measured <= 0.0f) measured = 16.0f;             // 无法测得字体高度时使用默认行高
    measured += (pad_y > 0.0f ? pad_y * 2.0f : 0.0f);   // 整行高：字形 + 上下留白
    s.cache_line_h = measured;
    return measured;
}

ConsoleMsgStyle console_msg_style(alg_widget self, const ConsoleState& s) {
    ConsoleMsgStyle m{};
    m.bubble = style_num(self, ALGUI_STYLE_CONSOLE_MODE, 0.0f) > 0.5f;
    m.pad = style_num(self, ALGUI_STYLE_CONSOLE_BUBBLE_PAD, 10.0f);
    m.gap = style_num(self, ALGUI_STYLE_CONSOLE_MSG_GAP, 8.0f);
    m.name_h = style_num(self, ALGUI_STYLE_CONSOLE_MSG_NAME_H, 18.0f);
    m.side_pad = style_num(self, ALGUI_STYLE_CONSOLE_MSG_SIDE_PAD, 12.0f);
    m.radius = style_num(self, ALGUI_STYLE_CONSOLE_BUBBLE_RADIUS, 8.0f);
    m.sep_pad = style_num(self, ALGUI_STYLE_CONSOLE_SEP_PAD, 6.0f);
    if (m.pad < 0.0f) m.pad = 0.0f;
    if (m.gap < 0.0f) m.gap = 0.0f;
    if (m.name_h < 0.0f) m.name_h = 0.0f;
    if (m.side_pad < 0.0f) m.side_pad = 0.0f;
    if (m.radius < 0.0f) m.radius = 0.0f;
    if (m.sep_pad < 0.0f) m.sep_pad = 0.0f;
    m.max_w = style_num(self, ALGUI_STYLE_CONSOLE_BUBBLE_MAX_W, 0.0f);
    if (m.max_w <= 0.0f) {
        // 默认：可用宽（不含滚动条排水沟）扣掉两侧留白后的 3/4
        float avail = s.vp.view_w - m.side_pad * 2.0f;
        if (avail < 1.0f) avail = 1.0f;
        m.max_w = avail * 0.75f;
    }
    if (m.max_w < 1.0f) m.max_w = 1.0f;
    return m;
}

/// 气泡盒宽：按文本收缩，再夹到 max_w
float console_msg_box_w(alg_canvas* canvas, alg_widget self, const ConsoleState& s,
                        const ConsoleRow& r, const ConsoleMsgStyle& m) {
    const std::string_view body = console_text_view(s, r);
    float box_w = m.max_w;
    if (!body.empty()) {
        const std::string text(body);
        const alg_size one = console_measure_once(canvas, self, text.c_str(), 1e6f);
        box_w = one.w + m.pad * 2.0f;
        if (box_w > m.max_w) box_w = m.max_w;
    }
    if (box_w < 1.0f) box_w = 1.0f;
    return box_w;
}

/// 气泡矩形采用窗口坐标，同时用于绘制和折行。
alg_rect console_msg_box_rect(const alg_rect& row_rect, const ConsoleRow& r, const ConsoleMsgStyle& m,
                              float box_w, float name_h) {
    const float top = row_rect.y + name_h;
    float x = row_rect.x + m.side_pad;
    if (r.side == ALG_CONSOLE_SIDE_RIGHT) {
        x = row_rect.x + row_rect.w - m.side_pad - box_w;
        if (x < row_rect.x) x = row_rect.x;
    }
    return alg_rect{x, top, box_w, row_rect.h - name_h - m.gap};
}

// 悬停复制按钮的窗口矩形，供绘制和命中使用。
alg_rect console_copy_rect(alg_widget self, const ConsoleRow& r, const alg_rect& row_rect,
                           float content_w) {
    const float w = style_num(self, ALGUI_STYLE_CONSOLE_COPY_W, 42.0f);
    const float h = style_num(self, ALGUI_STYLE_CONSOLE_COPY_H, 18.0f);
    const float margin = style_num(self, ALGUI_STYLE_CONSOLE_COPY_M, 6.0f);
    const float right = row_rect.x + (content_w > 1.0f ? content_w : row_rect.w);
    const bool to_left = (r.side == ALG_CONSOLE_SIDE_RIGHT);   // 右气泡时按钮放左侧
    float x = to_left ? row_rect.x + margin : right - margin - (w > 1.0f ? w : 1.0f);
    if (x < row_rect.x) x = row_rect.x;
    return alg_rect{x, row_rect.y + (margin > 0.0f ? margin : 0.0f), w > 1.0f ? w : 1.0f,
                    h > 1.0f ? h : 1.0f};
}

// 前缀和的第 i 项是前 i 行总高，用于二分定位首个可见行。
void console_prefix_sync(alg_canvas* canvas, alg_widget self, ConsoleState& s) {
    console_measure_rows(canvas, self, s);
    const size_t want = static_cast<size_t>(s.count) + 1;
    if (!s.prefix_dirty && s.prefix.size() + 1 == want) {
        if (s.prefix.empty()) s.prefix.push_back(0.0f);          // count == 0 时 prefix = [0]
        s.prefix.push_back(s.prefix.back() + console_row_at(s, s.count - 1).height);
        return;
    }
    if (s.prefix.size() != want) {
        s.prefix.assign(want, 0.0f);
        s.prefix_dirty = true;
    }
    if (!s.prefix_dirty) return;
    float acc = 0.0f;
    if (!s.prefix.empty()) s.prefix[0] = 0.0f;
    for (int32_t i = 0; i < s.count; ++i) {
        acc += console_row_at(s, i).height;
        s.prefix[static_cast<size_t>(i) + 1] = acc;
    }
    s.prefix_dirty = false;
}

/// 内容坐标 y → 行号（前缀和上二分；>= 内容高时返回 count）
int32_t console_index_at_y(const ConsoleState& s, float y) {
    if (s.prefix.empty() || y < 0.0f) return 0;
    const int32_t n = s.count;
    if (n <= 0) return 0;
    if (y >= s.prefix[static_cast<size_t>(n)]) return n;
    int32_t lo = 0;
    int32_t hi = n;      // 不变式：prefix[lo] <= y < prefix[hi]
    while (hi - lo > 1) {
        const int32_t mid = lo + (hi - lo) / 2;
        if (s.prefix[static_cast<size_t>(mid)] <= y) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return lo;
}

void console_layout(alg_canvas* canvas, alg_widget self, ConsoleState& s, const alg_rect& body,
                    ConsoleLayout* out) {
    // 样式更新可能减小最大行数，布局时重新检查。
    console_trim(self, s);
    const float pad_x = style_num(self, ALGUI_STYLE_CONSOLE_PAD_X, 6.0f);
    float input_h = style_num(self, ALGUI_STYLE_CONSOLE_INPUT, 0.0f) > 0.5f
                        ? style_num(self, ALGUI_STYLE_CONSOLE_INPUT_H, 28.0f)
                        : 0.0f;
    if (input_h < 0.0f) input_h = 0.0f;
    if (input_h > body.h) input_h = body.h;
    const float log_h = body.h - input_h > 0.0f ? body.h - input_h : 0.0f;

    // 滚动条占位会改变折行宽度。始终按基准宽度预留，避免悬停时重新折行。
    vp_style(self, s.vp);
    float content_w = body.w - s.vp.gutter(true);
    if (content_w < 1.0f) content_w = 1.0f;
    s.vp.set_view(content_w, log_h);
    console_prefix_sync(canvas, self, s);
    s.vp.content_h = console_content_h(s);
    if (!s.vp.needs_v()) {          // 未超出时回收滚动条排水沟
        content_w = body.w;
        s.vp.set_view(content_w, log_h);
        s.vp.content_h = console_content_h(s);
    }
    s.vp.clamp();

    if (out != nullptr) {
        out->log = alg_rect{body.x, body.y, body.w, log_h};
        out->input = alg_rect{body.x, body.y + log_h, body.w, input_h};
        const float gutter = style_num(self, ALGUI_STYLE_CONSOLE_GUTTER_W, 76.0f);
        const float left = gutter > 0.0f ? gutter : pad_x;
        const float w = content_w - left - pad_x;
        out->wrap_w = w > 1.0f ? w : 1.0f;
        out->line_h = console_line_h(canvas, self, s);
    }
}

/// 判断视图是否已滚动到底部。
bool console_is_bottom(alg_widget self, const ConsoleState& s) {
    const float eps = style_num(self, ALGUI_STYLE_CONSOLE_STICK_EPS, 2.0f);
    return s.vp.y >= s.vp.max_y() - (eps > 0.0f ? eps : 0.0f);
}

/// 仅在贴底状态改变时通知。
void console_sync_stick(alg_widget self, ConsoleState& s) {
    const int32_t v = console_is_bottom(self, s) ? 1 : 0;
    if (v == s.stick) return;
    s.stick = v;
    if (s.on_stick != nullptr) s.on_stick(self, v, s.stick_user);
}

/// 把某一行滚进视野（最小移动；键盘 ↑↓/Home/End 走它）
void console_scroll_to_row(alg_widget self, ConsoleState& s, int32_t index) {
    (void)self;
    if (index < 0 || index >= s.count) return;
    s.vp.scroll_into_view(0.0f, console_row_top(s, index), 0.0f, console_row_at(s, index).height);
}

/// 单段文本按自身字体实际宽度测量。
float console_part_w(alg_canvas* canvas, alg_widget self, std::string_view part) {
    if (part.empty()) return 0.0f;
    const std::string tmp(part);
    return console_measure_once(canvas, self, tmp.c_str(), 1e6f).w;
}

/// 按与 DirectWrite 排队规则接近的贪心方式求每行折行的字节范围（字符簇不拆开，英文尽量在
/// 空白处断行）。只用于命中/高亮/复制，不参与行高缓存；与绘制用同一套文本引擎测宽。
std::vector<ConsoleTextLine> console_text_lines(alg_canvas* canvas, alg_widget self,
                                                std::string_view body, float wrap_w) {
    std::vector<ConsoleTextLine> out;
    const int32_t total = static_cast<int32_t>(body.size());
    if (total <= 0) {
        out.push_back(ConsoleTextLine{0, 0});
        return out;
    }
    if (wrap_w <= 1.0f) {
        out.push_back(ConsoleTextLine{0, total});
        return out;
    }
    // 有画布时直接采用排版后端的真实行首位置，确保选区底色/链接分段与文字完全一致。
    if (canvas != nullptr) {
        std::vector<int32_t> starts(8192);
        const std::string text(body);
        const int32_t n = alg_canvas_text_line_starts(canvas, self, text.c_str(), wrap_w,
                                                      starts.data(), static_cast<int32_t>(starts.size()));
        if (n > 0) {
            const int32_t m =
                n < static_cast<int32_t>(starts.size()) ? n : static_cast<int32_t>(starts.size());
            for (int32_t i = 0; i < m; ++i) {
                int32_t a = starts[static_cast<size_t>(i)];
                int32_t b = (i + 1 < m) ? starts[static_cast<size_t>(i + 1)] : total;
                if (a < 0) a = 0;
                if (b > total) b = total;
                while (b > a && (body[static_cast<size_t>(b - 1)] == '\n' ||
                                 body[static_cast<size_t>(b - 1)] == '\r')) {
                    --b;
                }
                if (b < a) b = a;
                out.push_back(ConsoleTextLine{a, b});
            }
            if (!out.empty()) return out;
        }
    }
    std::vector<int32_t> bounds;
    bounds.push_back(0);
    size_t p = 0;
    while (p < body.size()) {
        const size_t nxt = cluster_next(body, p);
        if (nxt <= p) break;
        p = nxt;
        bounds.push_back(static_cast<int32_t>(p));
    }
    int32_t start = 0;
    while (start < total) {
        const int32_t first =
            static_cast<int32_t>(std::upper_bound(bounds.begin(), bounds.end(), start) - bounds.begin());
        int32_t l = first;
        int32_t r = static_cast<int32_t>(bounds.size()) - 1;
        int32_t best = -1;
        while (l <= r) {
            const int32_t m = (l + r) / 2;
            const int32_t len = bounds[static_cast<size_t>(m)] - start;
            if (console_part_w(canvas, self, body.substr(static_cast<size_t>(start),
                                                         static_cast<size_t>(len))) <= wrap_w) {
                best = m;
                l = m + 1;
            } else {
                r = m - 1;
            }
        }
        int32_t end = total;
        if (best < 0) {
            end = first < static_cast<int32_t>(bounds.size()) ? bounds[static_cast<size_t>(first)] : total;
        } else {
            end = bounds[static_cast<size_t>(best)];
            if (end < total) {
                // 英文单词尽量不拆：在已放下的内容里找最后一个空白，到空白后断开。
                int32_t ws = -1;
                for (int32_t i = end; i > start; --i) {
                    const char c = body[static_cast<size_t>(i - 1)];
                    if (c == ' ' || c == '\t') {
                        ws = i;
                        break;
                    }
                }
                if (ws > start && ws < end) {
                    bool has_content = false;
                    for (int32_t i = start; i < ws; ++i) {
                        const char c = body[static_cast<size_t>(i)];
                        if (c != ' ' && c != '\t') {
                            has_content = true;
                            break;
                        }
                    }
                    if (has_content) {
                        int32_t e2 = ws;
                        while (e2 < total &&
                               (body[static_cast<size_t>(e2)] == ' ' ||
                                body[static_cast<size_t>(e2)] == '\t')) {
                            ++e2;
                        }
                        end = e2;
                    }
                }
            }
        }
        if (end <= start) end = total;
        out.push_back(ConsoleTextLine{start, end});
        start = end;
        if (out.size() >= 8192) {
            out.push_back(ConsoleTextLine{start, total});
            break;
        }
    }
    return out;
}

/// 窗口坐标 → 行号 + 行内 UTF-8 字节偏移（字符簇边界）。用于单击和拖选。
bool console_hit_char(alg_widget self, const ConsoleState& s, const ConsoleLayout& geo, float wx,
                      float wy, int32_t* out_row, int32_t* out_off) {
    if (s.count <= 0 || geo.log.w <= 0.0f || geo.log.h <= 0.0f) return false;
    const float cx = std::clamp(wx, geo.log.x, geo.log.x + geo.log.w - 0.5f);
    const float cy = std::clamp(wy, geo.log.y, geo.log.y + geo.log.h - 0.5f);
    int32_t row = console_index_at_y(s, s.vp.y + (cy - geo.log.y));
    if (row < 0) row = 0;
    if (row >= s.count) row = s.count - 1;
    const ConsoleRow& r = console_row_at(s, row);
    const std::string_view body = console_text_view(s, r);
    const float pad_x = style_num(self, ALGUI_STYLE_CONSOLE_PAD_X, 6.0f);
    const float gutter = style_num(self, ALGUI_STYLE_CONSOLE_GUTTER_W, 76.0f);
    const float row_top = geo.log.y + console_row_top(s, row) - s.vp.y;
    const float row_h = r.height > 0.0f ? r.height : geo.line_h;
    const std::vector<ConsoleTextLine> lines = console_text_lines(nullptr, self, body, geo.wrap_w);
    const int32_t n = lines.empty() ? 1 : static_cast<int32_t>(lines.size());
    const float per = n > 0 && row_h > 0.0f ? row_h / static_cast<float>(n) : geo.line_h;
    int32_t k = 0;
    if (per > 0.0f) {
        k = static_cast<int32_t>(std::floor((cy - row_top) / per));
        if (k < 0) k = 0;
        if (k >= n) k = n - 1;
    }
    const ConsoleTextLine ln = lines.empty() ? ConsoleTextLine{0, static_cast<int32_t>(body.size())}
                                             : lines[static_cast<size_t>(k)];
    const float text_x = geo.log.x + (gutter > 0.0f ? gutter : pad_x);
    const float dx = cx - text_x;
    int32_t off = ln.start;
    if (dx <= 0.0f) {
        off = ln.start;
    } else {
        std::string_view part = body.substr(static_cast<size_t>(ln.start),
                                            static_cast<size_t>(ln.end - ln.start));
        const float total_w = console_part_w(nullptr, self, part);
        if (dx >= total_w) {
            off = ln.end;
        } else {
            std::vector<int32_t> bounds;
            bounds.push_back(0);
            size_t p = 0;
            while (p < part.size()) {
                const size_t nxt = cluster_next(part, p);
                if (nxt <= p) break;
                p = nxt;
                bounds.push_back(static_cast<int32_t>(p));
            }
            int32_t lo = 0;
            int32_t hi = static_cast<int32_t>(bounds.size()) - 1;
            int32_t best = 0;
            while (lo <= hi) {
                const int32_t m = (lo + hi) / 2;
                const float w = console_part_w(nullptr, self,
                                               part.substr(0, static_cast<size_t>(bounds[static_cast<size_t>(m)])));
                if (w <= dx) {
                    best = m;
                    lo = m + 1;
                } else {
                    hi = m - 1;
                }
            }
            off = ln.start + bounds[static_cast<size_t>(best)];
        }
    }
    if (out_row != nullptr) *out_row = row;
    if (out_off != nullptr) *out_off = off;
    return true;
}

/// 窗口坐标命中链接：返回行号 / 种类 / 目标文本（及精确字节起止范围）。
bool console_link_at(alg_widget self, const ConsoleState& s, const ConsoleLayout& geo, float wx,
                     float wy, int32_t* out_row, int32_t* out_kind, std::string* out_target,
                     int32_t* out_start, int32_t* out_end) {
    if (console_msg_style(self, s).bubble) return false;
    int32_t row = -1;
    int32_t off = 0;
    if (!console_hit_char(self, s, geo, wx, wy, &row, &off)) return false;
    if (row < 0 || row >= s.count) return false;
    const ConsoleRow& r = console_row_at(s, row);
    if (r.separator != 0) return false;
    const std::string_view body = console_text_view(s, r);
    const std::vector<ConsoleLinkSpan> links = console_scan_links(body);
    for (const auto& l : links) {
        if (off >= l.start && off < l.end) {
            if (out_row != nullptr) *out_row = row;
            if (out_kind != nullptr) *out_kind = l.kind;
            if (out_start != nullptr) *out_start = l.start;
            if (out_end != nullptr) *out_end = l.end;
            if (out_target != nullptr) {
                *out_target = std::string(body.substr(static_cast<size_t>(l.start),
                                                      static_cast<size_t>(l.end - l.start)));
            }
            return true;
        }
    }
    return false;
}

} // namespace algui::console
