// 控制台日志与气泡消息列表控件。
#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "extras_components.h"
#include "shared/extras_util.h"
#include "shared/utf8.h"
#include "shared/viewport.h"
#include "shared/widget_access.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr uint32_t kConsoleMagic = 0x434F4E53u;   // 'CONS'
constexpr int32_t kConsoleTextCap = 2048;
constexpr int32_t kConsoleTimeCap = 128;

// 日志文本保存在共享缓冲区，行记录只保存偏移和长度。
struct ConsoleRow {
    int32_t text_off = 0;   ///< 正文在 arena 里的偏移
    int32_t text_len = 0;   ///< 正文字节数（UTF-8）
    int32_t time_off = 0;   ///< 时间戳在 arena 里的偏移
    int32_t time_len = 0;   ///< 时间戳字节数（0 = 这一行没有时间戳）
    int32_t level = ALG_CONSOLE_NORMAL;
    float   height = 0.0f;  ///< 折行后的行高（0 = 还没算）
    // 气泡形态才用（console-mode = 1；日志形态恒为 0/空）
    int32_t side = ALG_CONSOLE_SIDE_LEFT;   ///< 侧别（左 = 对端 / 右 = 自己）
    int32_t name_off = 0;                   ///< 发送者名在 arena 里的偏移
    int32_t name_len = 0;                   ///< 发送者名字节数（0 = 没有名字）
    int32_t show_name = 0;                  ///< 量高时定下：这一条要不要画"名字 · 时间"那行（分组结果）
    int32_t separator = 0;                  ///< 1 = 日期分隔条（第三种行形态：整行居中标签，无气泡）
};

/// 实例私有状态。带容器 ⇒ 必须在 ALG_WE_INIT 里 placement new、
/// 内核提供零初始化的存储。ALG_WE_DESTROY 时需显式析构。
struct ConsoleState {
    uint32_t magic = 0;
    // 数据（环形 + 追加式文本池）
    std::vector<ConsoleRow> rows;   ///< 定长环形缓冲：逻辑第 i 行 = rows[(head + i) % ring_cap]
    int32_t ring_cap = 0;           ///< 环形容量（= rows.size()；0 = 还没有行）
    std::string arena;
    int32_t head = 0;
    int32_t count = 0;              ///< 有效行数（<= rows.size()）
    int32_t trimmed = 0;            ///< 累计已丢行数
    int32_t dead_bytes = 0;         ///< 已丢弃行占用的空间，超过有效数据大小时压实
    // 行高前缀和（懒重建；绘制/命中/几何全读它）
    std::vector<float> prefix;      ///< prefix[i] = 前 i 行总高（size = count + 1）
    bool    prefix_dirty = true;
    bool    measure_done = false;   ///< 当前 cache_w 下是否已计算所有行高
    // 缓存键（变了 ⇒ 整表失效）
    float   cache_w = -1.0f;        ///< 算行高时用的折行宽度
    float   cache_line_h = -1.0f;   ///< 单行高（按字体量出来；<= 0 = 还没量到）
    float   cache_font = -1.0f;     ///< 量行高时的字号（改字号 ⇒ 行高缓存失效）
    float   cache_row_h = -1.0f;    ///< 量行高时的 console-row-height 值
    int32_t cache_wrap = -1;         ///< 量行高时的折行开关（0/1）
    // 气泡形态的缓存键（console-mode = 1 时才用；任一变化 ⇒ 整表重量）
    int32_t cache_mode = -1;         ///< 量行高时的形态（0 日志 / 1 气泡）
    float   cache_bubble_w = -1.0f;  ///< 量行高时的气泡最大宽（已算好的那个值）
    float   cache_bubble_pad = -1.0f;   ///< 内边距
    float   cache_msg_gap = -1.0f;      ///< 条间距
    float   cache_msg_name_h = -1.0f;   ///< 发送者行高
    float   cache_sep_pad = -1.0f;      ///< 分隔条上下留白
    // 视口（滚动条/滚轮/拖动/淡出全交给它）
    algui::extras::Viewport vp;
    // 交互状态
    int32_t hover = -1;
    int32_t sel_anchor = -1;        ///< 字符级选区：锚点行（-1 = 没选中）
    int32_t sel_focus = -1;         ///< 字符级选区：焦点行（selected() 报它）
    int32_t sel_anchor_off = 0;     ///< 选区锚点在行正文里的 UTF-8 字节偏移
    int32_t sel_focus_off = 0;      ///< 选区焦点在行正文里的 UTF-8 字节偏移
    bool    sel_drag = false;       ///< 按住左键拖选中
    int32_t stick = 1;              ///< 缓存的"是否贴底"（用来判变化时发回调）
    // 输入行（内嵌 algui.edit_box 孩子 —— "控件即部件"）
    alg_widget input =  0;
    int32_t input_tried = 0;        ///< 只尝试建一次（关掉再打开时复位）
    float   font_size = 13.0f;      ///< 控件字号（PAINT 里从排版样式读；编辑框孩子要跟着它）
    std::string submit_text;        ///< 提交回调期间保存原文
    // 回调
    algui_console_submit_fn on_submit = nullptr;
    void* submit_user = nullptr;
    algui_console_activate_fn on_activate = nullptr;
    void* activate_user = nullptr;
    algui_console_context_menu_fn context_menu = nullptr;
    void* context_user = nullptr;
    algui_console_stick_fn on_stick = nullptr;
    void* stick_user = nullptr;
};

ConsoleState* console_of(alg_widget widget) {
    return static_cast<ConsoleState*>(state_of(widget, kConsoleMagic));
}

int32_t console_clamp_level(int32_t level) {
    return (level < ALG_CONSOLE_NORMAL || level > ALG_CONSOLE_ERROR) ? ALG_CONSOLE_NORMAL : level;
}

// 空环形缓冲区没有可用下标。
const ConsoleRow& console_row_at(const ConsoleState& s, int32_t index) {
    static const ConsoleRow kEmpty{};
    const int32_t cap = s.ring_cap;      // 环形索引按容量取模
    if (cap <= 0 || index < 0 || index >= s.count) return kEmpty;
    int32_t slot = (s.head + index) % cap;
    if (slot < 0) slot += cap;
    return s.rows[static_cast<size_t>(slot)];
}

/// 一行的正文（指向 arena 里的活字节）
std::string_view console_text_view(const ConsoleState& s, const ConsoleRow& r) {
    const size_t off = static_cast<size_t>(r.text_off);
    if (off >= s.arena.size() || r.text_len <= 0) return std::string_view();
    const size_t room = s.arena.size() - off;
    const size_t n = static_cast<size_t>(r.text_len);
    return std::string_view(s.arena.data() + off, n < room ? n : room);
}

/// 一行的时间戳（指向 arena 里的活字节）
std::string_view console_time_view(const ConsoleState& s, const ConsoleRow& r) {
    if (r.time_len <= 0) return std::string_view();
    const size_t off = static_cast<size_t>(r.time_off);
    if (off >= s.arena.size()) return std::string_view();
    const size_t room = s.arena.size() - off;
    const size_t n = static_cast<size_t>(r.time_len);
    return std::string_view(s.arena.data() + off, n < room ? n : room);
}

/// 一行的发送者名（气泡形态；指向 arena 里的活字节）
std::string_view console_sender_view(const ConsoleState& s, const ConsoleRow& r) {
    if (r.name_len <= 0) return std::string_view();
    const size_t off = static_cast<size_t>(r.name_off);
    if (off >= s.arena.size()) return std::string_view();
    const size_t room = s.arena.size() - off;
    const size_t n = static_cast<size_t>(r.name_len);
    return std::string_view(s.arena.data() + off, n < room ? n : room);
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
    const alg_size sz = console_measure_once(canvas, self, text.c_str(), max_w);
    const float line = one.h > 0.0f ? one.h : sz.h;
    if (sz.h <= 0.0f || line <= 0.0f) return 1;
    int32_t lines = static_cast<int32_t>((sz.h + line * 0.5f) / line);
    if (lines < 1) lines = 1;
    if (lines > 8192) lines = 8192;      // 疯长的兜底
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
    if (measured <= 0.0f) measured = 16.0f;             // 兜底（量不到字体高时）
    measured += (pad_y > 0.0f ? pad_y * 2.0f : 0.0f);   // 整行高：字形 + 上下留白
    s.cache_line_h = measured;
    return measured;
}

/// 折行宽度：视口宽 − 左右留白
float console_wrap_w(alg_widget self, const ConsoleState& s) {
    const float pad_x = style_num(self, ALGUI_STYLE_CONSOLE_PAD_X, 6.0f);
    const float w = s.vp.view_w - pad_x * 2.0f;
    return w > 1.0f ? w : 1.0f;
}

// 气泡的测量与绘制共用一份几何信息。

/// 气泡形态的样式参数（一次读齐；max_w 已经把"默认 = 可用宽 × 3/4"解析完）
struct ConsoleMsgStyle {
    bool  bubble = false;
    float pad = 10.0f;      ///< 盒内边距
    float max_w = 1.0f;     ///< 盒最大宽
    float gap = 8.0f;       ///< 条间距
    float name_h = 18.0f;   ///< 发送者和时间的行高，0 表示隐藏
    float side_pad = 12.0f; ///< 盒离行左右缘的留白
    float radius = 8.0f;    ///< 盒圆角半径
    float sep_pad = 6.0f;   ///< 分隔条的上下留白（高 = 单行高 + 2×它）
};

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

/// 可变访问（console_row_at 是 const 版；量高要写回 height/show_name）
ConsoleRow& console_row_mut(ConsoleState& s, int32_t index) {
    int32_t slot = (s.head + index) % s.ring_cap;
    if (slot < 0) slot += s.ring_cap;
    return s.rows[static_cast<size_t>(slot)];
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

/// 气泡盒宽：按文本收缩，再夹到 max_w（这就是"气泡形态"与"整行满宽"的唯一区别）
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
    const bool to_left = (r.side == ALG_CONSOLE_SIDE_RIGHT);   // 右气泡 ⇒ 小片放左边
    float x = to_left ? row_rect.x + margin : right - margin - (w > 1.0f ? w : 1.0f);
    if (x < row_rect.x) x = row_rect.x;
    return alg_rect{x, row_rect.y + (margin > 0.0f ? margin : 0.0f), w > 1.0f ? w : 1.0f,
                    h > 1.0f ? h : 1.0f};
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

/// 按需量行高：只在缓存键变了之后做一次。
/// 缓存键 = （折行开关, 折行宽度, 固定行高, 单行高）+ 气泡形态的（模式, 盒最大宽, 内边距, 条间距, 名字行高）——
/// 四项都是"量出来的结果依赖的原始输入"，少一项就会出现"改了属性而行高不变"。
/// 量的代价只在数据版本/样式变了时付，绘制与命中本身只碰可见段。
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

// 前缀和的第 i 项是前 i 行总高，用于二分定位首个可见行。
void console_prefix_sync(alg_canvas* canvas, alg_widget self, ConsoleState& s) {
    console_measure_rows(canvas, self, s);
    const size_t want = static_cast<size_t>(s.count) + 1;
    if (!s.prefix_dirty && s.prefix.size() + 1 == want) {
        if (s.prefix.empty()) s.prefix.push_back(0.0f);          // count == 0 ⇒ prefix = [0]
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

/// 内容总高
float console_content_h(const ConsoleState& s) {
    return s.prefix.empty() ? 0.0f : s.prefix.back();
}

int32_t console_clamp_off(std::string_view body, int32_t off);

/// 第 index 行顶部的内容坐标。
float console_row_top(const ConsoleState& s, int32_t index) {
    if (index <= 0) return 0.0f;
    if (index >= static_cast<int32_t>(s.prefix.size())) return console_content_h(s);
    return s.prefix[static_cast<size_t>(index)];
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

/// 内容坐标 y → 行号（前缀和上二分；>= 内容高 ⇒ count = "空白"）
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

/// 几何只算一处：区段（日志区 / 输入行）+ 排水沟 + 视口尺寸 + 滚动位置夹取。
/// body 是窗口坐标的控件矩形；log 与 input 也是窗口坐标（绘制直接落笔）。
struct ConsoleLayout {
    alg_rect log{};
    alg_rect input{};
    float    wrap_w = 1.0f;
    float    line_h = 16.0f;
};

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
    if (!s.vp.needs_v()) {          // 没超出 ⇒ 排水沟还回去（只算一次就定死）
        content_w = body.w;
        s.vp.set_view(content_w, log_h);
        s.vp.content_h = console_content_h(s);
    }
    s.vp.clamp();

    if (out != nullptr) {
        out->log = alg_rect{body.x, body.y, body.w, log_h};
        out->input = alg_rect{body.x, body.y + log_h, body.w, input_h};
        const float w = content_w - pad_x * 2.0f;
        out->wrap_w = w > 1.0f ? w : 1.0f;
        out->line_h = console_line_h(canvas, self, s);
    }
}

/// 将窗口矩形减去控件原点，转换为命中和拖动所需的局部坐标。
alg_rect console_bar_local(const alg_rect& body, const ConsoleLayout& geo) {
    return alg_rect{0.0f, 0.0f, body.w, geo.log.h};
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

/// 归一化字符级选区。返回 false ⇒ 没选中或只是单击落点（零宽）。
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

struct ConsoleTextLine {
    int32_t start = 0;
    int32_t end = 0;
};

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
                               (body[static_cast<size_t>(e2)] == ' ' || body[static_cast<size_t>(e2)] == '\t')) {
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

// 启用输入行后按需创建编辑框。
void console_input_ensure(alg_widget self, ConsoleState& s) {
    if (style_num(self, ALGUI_STYLE_CONSOLE_INPUT, 0.0f) <= 0.5f) {
        s.input_tried = 0;      // 关掉再打开 ⇒ 允许重建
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
        cs->submit_text.assign(text);            // 回调期间有效 ⇒ 库自己先持有一份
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
                        const char* text_utf8, int32_t side = ALG_CONSOLE_SIDE_LEFT,
                        const char* sender_utf8 = nullptr, bool separator = false) {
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
        s.prefix_dirty = true;   // 行整体前移了一格（count 没变）⇒ 前缀必须重算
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

/// 级别 → 正文色（NORMAL 用控件的 text-color）
alg_color console_level_color(alg_widget self, int32_t level, int32_t state) {
    const alg_color base =
        alg_widget_style_color(self, ALG_STYLE_TEXT_COLOR, alg_color{220, 224, 232, 255}, state);
    switch (level) {
        case ALG_CONSOLE_INFO:
            return alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_INFO_FG,
                                          alg_color{110, 155, 255, 255}, state);
        case ALG_CONSOLE_WARN:
            return alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_WARN_FG,
                                          alg_color{224, 163, 60, 255}, state);
        case ALG_CONSOLE_ERROR:
            return alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_ERROR_FG,
                                          alg_color{229, 72, 77, 255}, state);
        default:
            return base;
    }
}

/// 日志行字符级选区的背景高亮（先铺底再画文字）。只覆盖被选中的字符范围。
void console_paint_char_selection(alg_canvas* canvas, alg_widget self, const ConsoleState& s,
                                  int32_t index, const alg_rect& row_rect, float wrap_w, float text_x,
                                  std::string_view body, alg_color sc) {
    if (sc.a == 0) return;
    int32_t lo_row = 0, lo_off = 0, hi_row = 0, hi_off = 0;
    if (!console_sel_get(s, &lo_row, &lo_off, &hi_row, &hi_off)) return;
    if (index < lo_row || index > hi_row) return;
    int32_t begin = index == lo_row ? lo_off : 0;
    int32_t end = index == hi_row ? hi_off : static_cast<int32_t>(body.size());
    begin = console_clamp_off(body, begin);
    end = console_clamp_off(body, end);
    if (begin >= end) return;
    const std::vector<ConsoleTextLine> lines = console_text_lines(canvas, self, body, wrap_w);
    if (lines.empty()) return;
    const int32_t engine_lines = console_wrapped_lines(canvas, self, body, wrap_w, nullptr);
    const float per = row_rect.h / static_cast<float>(engine_lines > 0 ? engine_lines : 1);
    if (per <= 0.0f) return;
    for (size_t k = 0; k < lines.size(); ++k) {
        const ConsoleTextLine& ln = lines[k];
        const int32_t a = std::max(begin, ln.start);
        const int32_t b = std::min(end, ln.end);
        if (a >= b) continue;
        const std::string_view pre = body.substr(static_cast<size_t>(ln.start),
                                                 static_cast<size_t>(a - ln.start));
        const std::string_view sel = body.substr(static_cast<size_t>(ln.start),
                                                 static_cast<size_t>(b - ln.start));
        const float x0 = text_x + console_part_w(canvas, self, pre);
        const float x1 = text_x + console_part_w(canvas, self, sel);
        if (x1 <= x0 + 0.5f) continue;
        const float y = row_rect.y + static_cast<float>(k) * per;
        const alg_rect sr{x0, y, x1 - x0, per};
        alg_canvas_fill_rect(canvas, &sr, sc);
    }
}

/// 一行的绘制：底色（选中 > 悬停）→ 时间戳（右对齐到 gutter 右缘）→ 正文（级别色）。
/// alg_canvas_draw_text 一次一色、字体只认控件自己 ⇒ 一行最多两次 draw_text。
void console_paint_row(alg_canvas* canvas, alg_widget self, ConsoleState& s, int32_t index,
                       const alg_rect& row_rect, float wrap_w, int32_t state) {
    const ConsoleRow& r = console_row_at(s, index);
    const float pad_x = style_num(self, ALGUI_STYLE_CONSOLE_PAD_X, 6.0f);
    const float gutter = style_num(self, ALGUI_STYLE_CONSOLE_GUTTER_W, 76.0f);
    const ConsoleMsgStyle msg = console_msg_style(self, s);
    int32_t lo = 0;
    int32_t hi = -1;
    const bool selected = console_sel_range(s, &lo, &hi) && index >= lo && index <= hi;
    // 气泡模式保持整行高亮；日志模式在下面按字符范围分段高亮。
    if (selected && msg.bubble) {
        const alg_color sc = alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_SELECT_BG,
                                                    alg_color{42, 53, 80, 255}, state);
        if (sc.a > 0) alg_canvas_fill_rect(canvas, &row_rect, sc);
    } else if (!selected && index == s.hover) {
        const alg_color hc = alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_HOVER_BG,
                                                    alg_color{0, 0, 0, 0}, state);
        if (hc.a > 0) alg_canvas_fill_rect(canvas, &row_rect, hc);
    }

    // 日期分隔条：整行居中标签（无气泡/无名字/无时间戳）
    if (r.separator != 0) {
        const std::string_view body = console_text_view(s, r);
        if (body.empty()) return;
        const float content_w = wrap_w > 0.0f ? wrap_w + pad_x * 2.0f : row_rect.w;
        const alg_color sc = alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_SEP_FG,
                                                    alg_color{107, 114, 128, 255}, state);
        const alg_rect sr{row_rect.x, row_rect.y, content_w, row_rect.h};
        if (sr.w <= 1.0f) return;
        const std::string tmp(body);
        alg_canvas_push_clip_rect(canvas, &sr);
        alg_canvas_draw_text(canvas, self, tmp.c_str(), &sr, sc, ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE);
        alg_canvas_pop_clip(canvas);
        return;
    }

    // 悬停复制按钮。
    if (r.separator == 0 && style_num(self, ALGUI_STYLE_CONSOLE_COPY_BTN, 0.0f) > 0.5f &&
        index == s.hover) {
        const float content_w = wrap_w > 0.0f ? wrap_w + pad_x * 2.0f : row_rect.w;
        const alg_rect cr = console_copy_rect(self, r, row_rect, content_w);
        if (cr.w > 1.0f && cr.h > 1.0f) {
            const alg_color cb = alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_COPY_BG,
                                                        alg_color{58, 65, 80, 255}, state);
            const alg_color cf = alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_COPY_FG,
                                                        alg_color{230, 233, 239, 255}, state);
            const float rad = style_num(self, ALGUI_STYLE_CONSOLE_COPY_R, 4.0f);
            if (cb.a > 0) alg_canvas_fill_round_rect(canvas, &cr, rad > 0.0f ? rad : 0.0f, cb);
            alg_canvas_push_clip_rect(canvas, &cr);
            alg_canvas_draw_text(canvas, self, "复制", &cr, cf, ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE);
            alg_canvas_pop_clip(canvas);
        }
    }

    if (msg.bubble) {
        const std::string_view body = console_text_view(s, r);
        const float name_h = r.show_name != 0 ? msg.name_h : 0.0f;
        const float box_w = console_msg_box_w(canvas, self, s, r, msg);
        const alg_rect box = console_msg_box_rect(row_rect, r, msg, box_w, name_h);
        if (name_h > 0.0f) {
            // 发送者和时间与正文同字号，仅颜色不同。
            const std::string_view sender = console_sender_view(s, r);
            const std::string_view stamp = console_time_view(s, r);
            std::string label(sender);
            if (!sender.empty() && !stamp.empty()) label += " · ";
            label.append(stamp);
            if (!label.empty()) {
                const alg_color nc = alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_MSG_NAME_FG,
                                                            alg_color{138, 147, 163, 255}, state);
                const alg_rect nr{box.x, row_rect.y, row_rect.x + row_rect.w - box.x, name_h};
                if (nr.w > 1.0f) {
                    alg_canvas_push_clip_rect(canvas, &nr);
                    alg_canvas_draw_text(canvas, self, label.c_str(), &nr, nc, ALG_ALIGN_LEFT,
                                         ALG_VALIGN_TOP);
                    alg_canvas_pop_clip(canvas);
                }
            }
        }
        if (body.empty() || box.w <= 1.0f || box.h <= 1.0f) return;
        const bool right = r.side == ALG_CONSOLE_SIDE_RIGHT;
        const alg_color bg = alg_widget_style_color(
            self, right ? ALGUI_STYLE_CONSOLE_BUBBLE_R_BG : ALGUI_STYLE_CONSOLE_BUBBLE_L_BG,
            right ? alg_color{46, 110, 78, 255} : alg_color{42, 48, 56, 255}, state);
        const alg_color fg = alg_widget_style_color(
            self, right ? ALGUI_STYLE_CONSOLE_BUBBLE_R_FG : ALGUI_STYLE_CONSOLE_BUBBLE_L_FG,
            right ? alg_color{255, 255, 255, 255} : alg_color{230, 233, 239, 255}, state);
        if (bg.a > 0) alg_canvas_fill_round_rect(canvas, &box, msg.radius, bg);
        const alg_rect tr{box.x + msg.pad, box.y + msg.pad, box.w - msg.pad * 2.0f,
                          box.h - msg.pad * 2.0f};
        if (tr.w > 1.0f && tr.h > 1.0f) {
            const std::string tmp(body);
            alg_canvas_push_clip_rect(canvas, &tr);
            alg_canvas_draw_text(canvas, self, tmp.c_str(), &tr, fg, ALG_ALIGN_LEFT, ALG_VALIGN_TOP);
            alg_canvas_pop_clip(canvas);
        }
        return;
    }

    float text_x = row_rect.x + pad_x;
    if (gutter > 0.0f) {
        const std::string_view stamp = console_time_view(s, r);
        if (!stamp.empty()) {
            const alg_rect tr{row_rect.x + pad_x, row_rect.y, gutter - pad_x, row_rect.h};
            if (tr.w > 1.0f) {
                const alg_color tc = alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_TIME_FG,
                                                            alg_color{107, 114, 128, 255}, state);
                const std::string tmp(stamp);
                alg_canvas_push_clip_rect(canvas, &tr);
                // 文字顶端与气泡正文区域对齐。
                alg_canvas_draw_text(canvas, self, tmp.c_str(), &tr, tc, ALG_ALIGN_RIGHT,
                                     ALG_VALIGN_TOP);
                alg_canvas_pop_clip(canvas);
            }
        }
        text_x = row_rect.x + gutter;
    }
    const std::string_view body = console_text_view(s, r);
    if (body.empty()) return;
    // 正文宽度必须与行高测量时使用的宽度一致。
    float text_w = wrap_w > 0.0f ? wrap_w : (row_rect.x + row_rect.w - text_x);
    if (text_x + text_w > row_rect.x + row_rect.w) text_w = row_rect.x + row_rect.w - text_x;
    const alg_rect br{text_x, row_rect.y, text_w, row_rect.h};
    if (br.w <= 1.0f) return;
    if (!msg.bubble) {
        const alg_color sc = alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_SELECT_BG,
                                                    alg_color{42, 53, 80, 255}, state);
        console_paint_char_selection(canvas, self, s, index, row_rect, text_w, text_x, body, sc);
    }
    const alg_color bc = console_level_color(self, r.level, state);
    const std::string tmp(body);
    alg_canvas_push_clip_rect(canvas, &br);
    alg_canvas_draw_text(canvas, self, tmp.c_str(), &br, bc, ALG_ALIGN_LEFT, ALG_VALIGN_TOP);
    alg_canvas_pop_clip(canvas);
}

int32_t ALG_CALL console_proc(alg_widget self, int32_t event,
                              const alg_widget_event_info* info, void* /*user*/) {
    auto raw = alg_widget_user_data(self);
    if (raw == nullptr) return 0;

    if (event == ALG_WE_INIT) {
        // user_data 是零初始化原始内存：带 vector/string 的状态必须 placement new
        auto* fresh = new (raw) ConsoleState();
        fresh->magic = kConsoleMagic;
        fresh->head = 0;
        fresh->ring_cap = 0;
        fresh->count = 0;
        fresh->trimmed = 0;
        fresh->dead_bytes = 0;
        fresh->prefix_dirty = true;
        fresh->measure_done = false;
        fresh->cache_w = -1.0f;
        fresh->cache_line_h = -1.0f;
        fresh->cache_font = -1.0f;
        fresh->cache_row_h = -1.0f;
        fresh->cache_wrap = -1;
        // 使用负责实际绘制的控件样式决定折行。
        alg_widget_set_text_wrap(self, 1);
        fresh->hover = -1;
        fresh->sel_anchor = -1;
        fresh->sel_focus = -1;
        fresh->stick = 1;
        fresh->input = 0;
        fresh->input_tried = 0;
        fresh->font_size = 13.0f;
        fresh->on_submit = nullptr;
        fresh->submit_user = nullptr;
        fresh->on_activate = nullptr;
        fresh->activate_user = nullptr;
        fresh->on_stick = nullptr;
        fresh->stick_user = nullptr;
        return 1;
    }

    auto* state = static_cast<ConsoleState*>(raw);
    if (event == ALG_WE_DESTROY) {
        if (state->magic == kConsoleMagic) state->~ConsoleState();
        return 0;
    }
    if (state->magic != kConsoleMagic) return 0;

    switch (event) {
        // 只读面板失焦时保留选区颜色。Tab 聚焦后将焦点转给内嵌输入框。
        case ALG_WE_FOCUS_IN:
            if (state->input != 0 && style_num(self, ALGUI_STYLE_CONSOLE_INPUT, 0.0f) > 0.5f) {
                alg_widget_set_focus(state->input);
            }
            alg_widget_invalidate(self);
            return 1;
        case ALG_WE_FOCUS_OUT:
            alg_widget_invalidate(self);
            return 1;

        case ALG_WE_PAINT: {
            alg_canvas* canvas = info->canvas;
            if (canvas == nullptr) return 0;
            const alg_rect body = alg_widget_get_bounds(self);
            // 输入行孩子：懒建 + 每帧把几何摆回去（窗口坐标；先摆再画）
            console_input_ensure(self, *state);
            ConsoleLayout geo{};
            console_layout(canvas, self, *state, body, &geo);
            if (state->input != 0) {
                alg_widget_set_bounds(state->input, &geo.input);
            }

            const int32_t slot = alg_widget_get_state(self);
            const int32_t widx = (slot >= 0 && slot < ALG_STATE_COUNT) ? slot : ALG_STATE_NORMAL;
            // 缓存字号供输入框布局使用。
            // 绘制期是唯一"一定拿得到当前排版"的时机（与 alg_canvas_draw_text 同源）。
            const float want_font = style_num(self, ALG_STYLE_FONT_SIZE, 13.0f);
            if (want_font > 0.0f) state->font_size = want_font;
            const alg_color bg = alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_BG,
                                                        alg_color{30, 30, 30, 255}, widx);
            if (bg.a > 0) alg_canvas_fill_rect(canvas, &body, bg);

            if (geo.log.h > 0.0f && state->count > 0) {
                alg_canvas_push_clip_rect(canvas, &geo.log);
                const float top_y = geo.log.y - state->vp.y;
                int32_t i = console_index_at_y(*state, state->vp.y);
                if (i < 0) i = 0;
                for (; i < state->count; ++i) {
                    const ConsoleRow& r = console_row_at(*state, i);
                    const float ry = top_y + console_row_top(*state, i);
                    if (ry > geo.log.y + geo.log.h) break;   // 到底了：只画可见行的全部代价
                    if (ry + r.height < geo.log.y) continue;
                    const alg_rect rr{geo.log.x, ry, geo.log.w, r.height};
                    console_paint_row(canvas, self, *state, i, rr, geo.wrap_w, widx);
                }
                alg_canvas_pop_clip(canvas);
            }

            // 滚动条限制在日志区内，避免覆盖输入行。布局按基准宽度预留空间，悬停时只改变绘制宽度。
            const alg_color bar_c = alg_widget_style_color(self, ALGUI_STYLE_SCROLLBAR_COLOR,
                                                           alg_color{255, 255, 255, 90}, widx);
            state->vp.paint_bar(canvas, true, geo.log, bar_c);

            // 输入行上方的分隔线。
            if (geo.input.h > 0.0f) {
                const alg_color lc = alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_INPUT_LINE,
                                                            alg_color{58, 62, 74, 255}, widx);
                if (lc.a > 0) {
                    const alg_rect sep{body.x, body.y + geo.log.h, body.w, 1.0f};
                    alg_canvas_fill_rect(canvas, &sep, lc);
                }
            }
            return 1;
        }

        case ALG_WE_TICK: {
            // 帧回调可能连续执行，输入框按需在布局阶段创建。
            const bool busy = state->vp.tick(info->delta);
            if (state->vp.arrow_dir != 0) {
                alg_widget_invalidate(self);
                console_sync_stick(self, *state);
            }
            if (!busy) return 0;
            alg_widget_invalidate(self);
            return 1;
        }

        case ALG_WE_POINTER_MOVE: {
            if (state->vp.bar(true) || state->vp.bar(false)) alg_widget_invalidate(self);
            const alg_rect body = alg_widget_get_bounds(self);
            // 滚动条命中使用控件局部坐标。
            ConsoleLayout geo{};
            console_layout(nullptr, self, *state, body, &geo);
            const alg_rect bar_local = console_bar_local(body, geo);
            if (state->vp.dragging != 0) {
                const bool vertical = state->vp.dragging == 1;
                state->vp.drag_to(vertical, bar_local, vertical ? info->y : info->x);
                console_sync_stick(self, *state);
                alg_widget_invalidate(self);
                return 1;
            }
            if (state->sel_drag) {
                int32_t hit_row = -1;
                int32_t hit_off = 0;
                if (console_hit_char(self, *state, geo, info->x + body.x, info->y + body.y, &hit_row,
                                     &hit_off)) {
                    if (hit_row != state->sel_focus || hit_off != state->sel_focus_off) {
                        state->sel_focus = hit_row;
                        state->sel_focus_off = hit_off;
                        alg_widget_invalidate(self);
                    }
                }
                return 1;
            }
            bool redraw = false;
            const bool on_bar =
                state->vp.visible() && state->vp.in_bar_zone(true, bar_local, info->x, info->y);
            if (state->vp.set_hot(on_bar)) {
                alg_widget_request_frame(self, 8.0f);
                redraw = true;
            }
            state->vp.poke();          // AUTO：有交互就别淡出
            // 悬停行（局部量算数：指针是控件局部坐标，行矩形是窗口坐标，差一个控件原点）
            int32_t h = -1;
            const float lx = info->x + body.x;
            const float ly = info->y + body.y;
            if (geo.log.w > 0.0f && geo.log.h > 0.0f && lx >= geo.log.x &&
                lx <= geo.log.x + geo.log.w && ly >= geo.log.y && ly <= geo.log.y + geo.log.h) {
                const int32_t idx = console_index_at_y(*state, state->vp.y + (ly - geo.log.y));
                if (idx >= 0 && idx < state->count) h = idx;
            }
            if (h != state->hover) {
                state->hover = h;
                redraw = true;
            }
            if (redraw) alg_widget_invalidate(self);
            return 1;
        }

        case ALG_WE_POINTER_LEAVE:
            // 指针跑出窗口收不到 PointerUp：按住的箭头必须在这里松掉，否则会一直滚
            state->vp.release_bar_press();
            if (state->vp.set_hot(false)) {
                alg_widget_request_frame(self, 8.0f);
                alg_widget_invalidate(self);
            }
            if (state->hover != -1) {
                state->hover = -1;
                alg_widget_invalidate(self);
            }
            return 0;

        case ALG_WE_POINTER_DOWN_RIGHT: {
            // 右键：只报鼠标窗口坐标给应用弹菜单，不改选区、不触发激活。
            if (state->context_menu == nullptr) return 0;
            alg_widget_set_focus(self);
            const alg_rect body = alg_widget_get_bounds(self);
            state->context_menu(self, info->x + body.x, info->y + body.y, state->context_user);
            return 1;
        }

        case ALG_WE_POINTER_DOWN: {
            state->sel_drag = false;
            const alg_rect body = alg_widget_get_bounds(self);
            ConsoleLayout geo{};
            console_layout(nullptr, self, *state, body, &geo);
            // 滚动条命中：滑块 = 拖、轨道 = 翻一页、两端箭头 = 走一步（按住会重复，见 TICK）
            alg_rect thumb{};
            const alg_rect bar_local = console_bar_local(body, geo);
            const int32_t hit = state->vp.hit_bar(true, bar_local, info->x, info->y, &thumb);
            if (hit == algui::extras::kVpHitThumb) {
                state->vp.begin_drag(1, info->y);
                return 1;
            }
            if (hit == algui::extras::kVpHitTrack) {
                state->vp.press_track(true, info->y > thumb.y ? 1 : -1);
                console_sync_stick(self, *state);
                alg_widget_invalidate(self);
                return 1;
            }
            if (hit == algui::extras::kVpHitArrowBack || hit == algui::extras::kVpHitArrowFwd) {
                state->vp.press_arrow(true, hit == algui::extras::kVpHitArrowFwd ? 1 : -1);
                state->vp.set_hot(true);
                console_sync_stick(self, *state);
                alg_widget_request_frame(self, 8.0f);
                alg_widget_invalidate(self);
                return 1;
            }
            // 行选中（整行级）：点 = 锚定并设焦点；Shift+点 = 从锚点扩到焦点端
            const float lx = info->x + body.x;
            const float ly = info->y + body.y;
            // 复制按钮优先于整行选择。
            {
                const bool on = style_num(self, ALGUI_STYLE_CONSOLE_COPY_BTN, 0.0f) > 0.5f;
                if (on && state->hover >= 0 && state->hover < state->count) {
                    const ConsoleRow& hr = console_row_at(*state, state->hover);
                    if (hr.separator == 0 && geo.log.w > 0.0f) {
                        const float top = geo.log.y + console_row_top(*state, state->hover) -
                                          state->vp.y;
                        const alg_rect hrow{geo.log.x, top < geo.log.y ? geo.log.y : top,
                                            geo.log.w, hr.height};
                        // 内容宽与绘制同一个算法（geo.wrap_w + 2×pad_x）
                        const float pad_x_hit = style_num(self, ALGUI_STYLE_CONSOLE_PAD_X, 6.0f);
                        const float content_w = geo.wrap_w > 0.0f ? geo.wrap_w + pad_x_hit * 2.0f
                                                                  : hrow.w;
                        const alg_rect cr = console_copy_rect(self, hr, hrow, content_w);
                        if (lx >= cr.x && lx <= cr.x + cr.w && ly >= cr.y && ly <= cr.y + cr.h) {
                            // 复制这一条（与"全选复制"同一份导出格式：临时借用选中区间）
                            const int32_t saved_a = state->sel_anchor;
                            const int32_t saved_f = state->sel_focus;
                            const int32_t saved_ao = state->sel_anchor_off;
                            const int32_t saved_fo = state->sel_focus_off;
                            state->sel_anchor = state->hover;
                            state->sel_focus = state->hover;
                            state->sel_anchor_off = 0;
                            state->sel_focus_off =
                                static_cast<int32_t>(console_text_view(*state, hr).size());
                            int32_t rows = 0;
                            const int32_t need =
                                console_build_sel_text(*state, nullptr, 0, &rows);
                            bool copied = false;
                            if (need > 0 && rows > 0) {
                                std::string out(static_cast<size_t>(need), '\0');
                                console_build_sel_text(*state, &out[0], need + 1, nullptr);
                                if (alg_window w = alg_widget_window(self)) {
                                    copied = alg_clipboard_set_text(w, out.c_str()) != 0;
                                }
                            }
                            state->sel_anchor = saved_a;      // 复制时保留选区。
                            state->sel_focus = saved_f;
                            state->sel_anchor_off = saved_ao;
                            state->sel_focus_off = saved_fo;
                            // 剪贴板不可用时仍消费点击事件。
                            return copied ? 1 : 0;
                        }
                    }
                }
            }
            if (geo.log.w > 0.0f && geo.log.h > 0.0f && lx >= geo.log.x &&
                lx <= geo.log.x + geo.log.w && ly >= geo.log.y && ly <= geo.log.y + geo.log.h) {
                int32_t hit_row = -1;
                int32_t hit_off = 0;
                if (console_hit_char(self, *state, geo, lx, ly, &hit_row, &hit_off)) {
                    if (console_msg_style(self, *state).bubble) {
                        // 气泡行沿用整行选中，避免气泡内边距/头像偏移下的字符命中不准。
                        const int32_t len = static_cast<int32_t>(
                            console_text_view(*state, console_row_at(*state, hit_row)).size());
                        if (info->shift != 0 && state->sel_anchor >= 0) {
                            state->sel_focus = hit_row;
                            state->sel_focus_off = len;
                        } else {
                            state->sel_anchor = hit_row;
                            state->sel_focus = hit_row;
                            state->sel_anchor_off = 0;
                            state->sel_focus_off = len;
                        }
                    } else if (info->shift != 0 && state->sel_anchor >= 0) {
                        state->sel_focus = hit_row;
                        state->sel_focus_off = hit_off;
                    } else {
                        state->sel_anchor = hit_row;
                        state->sel_focus = hit_row;
                        state->sel_anchor_off = hit_off;
                        state->sel_focus_off = hit_off;
                    }
                    state->sel_drag = true;
                    alg_widget_invalidate(self);
                    return 1;
                }
            }
            return 0;
        }

        case ALG_WE_POINTER_UP:
            if (state->sel_drag) {
                state->sel_drag = false;
                return 1;
            }
            state->vp.release_bar_press();
            if (state->vp.dragging != 0) {
                state->vp.dragging = 0;
                return 1;
            }
            return 0;

        case ALG_WE_DOUBLE_CLICK: {
            const alg_rect body = alg_widget_get_bounds(self);
            const int32_t idx = algui_console_line_at(self, info->x + body.x, info->y + body.y);
            if (idx < 0) return 0;
            if (state->on_activate != nullptr) state->on_activate(self, idx, state->activate_user);
            return 1;
        }

        case ALG_WE_WHEEL: {
            const alg_rect body = alg_widget_get_bounds(self);
            console_layout(nullptr, self, *state, body, nullptr);   // 先结算（顺带夹取滚动位置）
            state->vp.poke();                                       // AUTO：滚一下就让它露出来
            const bool horizontal = info->shift != 0 && state->vp.max_x() > 0.0f;
            if ((horizontal ? state->vp.max_x() : state->vp.max_y()) <= 0.0f) return 0;
            const float step = style_num(self, ALGUI_STYLE_SCROLL_STEP, 48.0f);
            const float before_x = state->vp.x;
            const float before_y = state->vp.y;
            state->vp.wheel(algui::extras::wheel_delta(info->delta, info->alt, info->ctrl), step, horizontal);
            if (state->vp.x == before_x && state->vp.y == before_y) return 0;   // 到头了就不吞事件
            console_sync_stick(self, *state);
            alg_widget_request_frame(self, 8.0f);      // AUTO 模式下要让滚动条重新露出来
            alg_widget_invalidate(self);
            return 1;
        }

        case ALG_WE_TEXT_INPUT: {
            // Ctrl+A 和 Ctrl+C 由字符输入事件处理。
            if (info->ctrl == 0 || info->alt != 0 || info->text_utf8 == nullptr) return 0;
            const unsigned char lead = static_cast<unsigned char>(info->text_utf8[0]);
            if (lead == 0x01) {                     // Ctrl+A：全选
                algui_console_select_all(self);
                return 1;
            }
            if (lead == 0x03) {                     // Ctrl+C：复制选中行
                algui_console_copy(self);
                return 1;
            }
            return 0;
        }

        case ALG_WE_KEY_DOWN: {
            const int32_t k = info->key;
            if (k == ALG_KEY_ESCAPE) {          // Esc 清空选中
                if (state->sel_anchor < 0 && state->sel_focus < 0) return 0;
                state->sel_anchor = -1;
                state->sel_focus = -1;
                state->sel_anchor_off = 0;
                state->sel_focus_off = 0;
                state->sel_drag = false;
                alg_widget_invalidate(self);
                return 1;
            }
            const alg_rect body = alg_widget_get_bounds(self);
            console_layout(nullptr, self, *state, body, nullptr);   // 先结算几何（滚动/可见段）
            if (state->count <= 0) return 0;
            // 翻页步长为可见行数减去 console-page-overlap，部分可见的行也计入总数。
            int32_t page = algui_console_visible_count(self);
            page -= static_cast<int32_t>(style_num(self, ALGUI_STYLE_CONSOLE_PAGE_OVERLAP, 1.0f));
            if (page < 1) page = 1;
            const int32_t cur = state->sel_focus >= 0
                                    ? state->sel_focus
                                    : (state->sel_anchor >= 0 ? state->sel_anchor : -1);
            int32_t want = cur;
            switch (k) {
                case ALG_KEY_DOWN:
                    want = cur < 0 ? 0 : (cur + 1 < state->count ? cur + 1 : state->count - 1);
                    break;
                case ALG_KEY_UP:
                    want = cur <= 0 ? 0 : cur - 1;
                    break;
                case ALG_KEY_HOME:
                    want = 0;
                    break;
                case ALG_KEY_END:
                    want = state->count - 1;
                    break;
                case ALG_KEY_PAGE_DOWN:
                    want = cur < 0 ? 0 : cur + page;
                    if (want > state->count - 1) want = state->count - 1;
                    break;
                case ALG_KEY_PAGE_UP:
                    want = cur < 0 ? 0 : cur - page;
                    if (want < 0) want = 0;
                    break;
                case ALG_KEY_ENTER:
                    // 回车 = 激活当前选中行（与双击同一条回调）
                    if (cur < 0) return 0;
                    if (state->on_activate != nullptr) {
                        state->on_activate(self, cur, state->activate_user);
                    }
                    return 1;
                default:
                    return 0;
            }
            if (want == cur && cur >= 0) return 1;      // 已在边界：吃掉按键（不冒泡）
            if (state->sel_anchor < 0) {
                state->sel_anchor = want;
                state->sel_anchor_off = 0;
            }
            state->sel_focus = want;
            state->sel_focus_off = static_cast<int32_t>(
                console_text_view(*state, console_row_at(*state, want)).size());
            console_scroll_to_row(self, *state, want);
            alg_widget_invalidate(self);
            return 1;
        }

        default:
            return 0;
    }
}

} // namespace

extern "C" {

int32_t ALG_CALL algui_console_add(alg_widget widget, int32_t level, const char* time_utf8,
                                   const char* text_utf8) {
    auto* s = console_of(widget);
    if (s == nullptr) return -1;
    return console_add_row(widget, *s, level, time_utf8, text_utf8);
}

void ALG_CALL algui_console_clear(alg_widget widget) {
    auto* s = console_of(widget);
    if (s == nullptr) return;
    s->rows.clear();
    s->ring_cap = 0;
    s->arena.clear();
    s->prefix.clear();
    s->head = 0;
    s->count = 0;
    s->trimmed = 0;      // 清空后恢复初始状态。
    s->dead_bytes = 0;
    s->prefix_dirty = true;
    s->measure_done = false;
    s->cache_w = -1.0f;
    s->cache_line_h = -1.0f;
    s->cache_font = -1.0f;
    s->cache_row_h = -1.0f;
    s->cache_wrap = -1;
    s->hover = -1;
    s->sel_anchor = -1;
    s->sel_focus = -1;
    s->sel_anchor_off = 0;
    s->sel_focus_off = 0;
    s->sel_drag = false;
    s->vp.y = 0.0f;
    s->vp.content_h = 0.0f;
    console_sync_stick(widget, *s);
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_console_line_count(alg_widget widget) {
    const auto* s = static_cast<const ConsoleState*>(state_of(widget, kConsoleMagic));
    return s != nullptr ? s->count : 0;
}

int32_t ALG_CALL algui_console_trimmed(alg_widget widget) {
    const auto* s = static_cast<const ConsoleState*>(state_of(widget, kConsoleMagic));
    return s != nullptr ? s->trimmed : 0;
}

int32_t ALG_CALL algui_console_line_text(alg_widget widget, int32_t index, char* buf,
                                         int32_t cap) {
    auto* s = console_of(widget);
    if (s == nullptr || index < 0 || index >= s->count) return -1;
    return copy_console_field(console_text_view(*s, console_row_at(*s, index)), buf, cap);
}

int32_t ALG_CALL algui_console_add_ex(alg_widget widget, int32_t side, const char* sender_utf8,
                                      const char* time_utf8, const char* text_utf8) {
    auto* s = console_of(widget);
    if (s == nullptr) return -1;
    if (text_utf8 == nullptr) return -1;          // 正文必需；名字/时间可空
    // 日志模式也保留发送者名称。
    return console_add_row(widget, *s, ALG_CONSOLE_NORMAL, time_utf8, text_utf8, side, sender_utf8);
}

int32_t ALG_CALL algui_console_add_separator(alg_widget widget, const char* text_utf8) {
    auto* s = console_of(widget);
    if (s == nullptr) return -1;
    if (text_utf8 == nullptr) return -1;
    // 分隔条只导出标签文字。
    return console_add_row(widget, *s, ALG_CONSOLE_NORMAL, nullptr, text_utf8,
                           ALG_CONSOLE_SIDE_LEFT, nullptr, true);
}

int32_t ALG_CALL algui_console_copy_rect(alg_widget widget, int32_t index, alg_rect* out_rect) {
    auto* s = console_of(widget);
    if (s == nullptr || out_rect == nullptr) return 0;
    if (index < 0 || index >= s->count) return 0;
    if (style_num(widget, ALGUI_STYLE_CONSOLE_COPY_BTN, 0.0f) <= 0.5f) return 0;
    const ConsoleRow& r = console_row_at(*s, index);
    if (r.separator != 0) return 0;      // 分隔条没有可复制的正文。
    const alg_rect body = alg_widget_get_bounds(widget);
    ConsoleLayout geo{};
    console_layout(nullptr, widget, *s, body, &geo);
    const float top = geo.log.y + console_row_top(*s, index) - s->vp.y;
    const alg_rect row{geo.log.x, top < geo.log.y ? geo.log.y : top, geo.log.w, r.height};
    const float pad_x = style_num(widget, ALGUI_STYLE_CONSOLE_PAD_X, 6.0f);
    const float content_w = geo.wrap_w > 0.0f ? geo.wrap_w + pad_x * 2.0f : row.w;
    *out_rect = console_copy_rect(widget, r, row, content_w);
    return 1;
}

int32_t ALG_CALL algui_console_line_side(alg_widget widget, int32_t index) {
    auto* s = console_of(widget);
    if (s == nullptr) return -1;
    if (index < 0 || index >= s->count) return -1;
    return console_row_at(*s, index).side;
}

int32_t ALG_CALL algui_console_line_sender(alg_widget widget, int32_t index, char* buf,
                                           int32_t cap) {
    auto* s = console_of(widget);
    if (s == nullptr || index < 0 || index >= s->count) return 0;
    return copy_console_field(console_sender_view(*s, console_row_at(*s, index)), buf, cap);
}

int32_t ALG_CALL algui_console_line_time(alg_widget widget, int32_t index, char* buf,
                                         int32_t cap) {
    auto* s = console_of(widget);
    if (s == nullptr || index < 0 || index >= s->count) return -1;
    return copy_console_field(console_time_view(*s, console_row_at(*s, index)), buf, cap);
}

int32_t ALG_CALL algui_console_text(alg_widget widget, char* buf, int32_t cap) {
    auto* s = console_of(widget);
    if (s == nullptr) return -1;
    if (s->count <= 0) {
        if (buf != nullptr && cap > 0) buf[0] = '\0';
        return 0;
    }
    // 整块导出 = 与"全选复制"同一份文本（少一处格式分叉）
    const int32_t saved_a = s->sel_anchor;
    const int32_t saved_f = s->sel_focus;
    const int32_t saved_ao = s->sel_anchor_off;
    const int32_t saved_fo = s->sel_focus_off;
    s->sel_anchor = 0;
    s->sel_focus = s->count - 1;
    s->sel_anchor_off = 0;
    s->sel_focus_off = static_cast<int32_t>(
        console_text_view(*s, console_row_at(*s, s->count - 1)).size());
    const int32_t need = console_build_sel_text(*s, buf, cap, nullptr);
    s->sel_anchor = saved_a;
    s->sel_focus = saved_f;
    s->sel_anchor_off = saved_ao;
    s->sel_focus_off = saved_fo;
    return need;
}

int32_t ALG_CALL algui_console_line_rect(alg_widget widget, int32_t index, alg_rect* out_rect) {
    auto* s = console_of(widget);
    if (s == nullptr || out_rect == nullptr) return 0;
    if (index < 0 || index >= s->count) return 0;
    const alg_rect body = alg_widget_get_bounds(widget);
    ConsoleLayout geo{};
    console_layout(nullptr, widget, *s, body, &geo);
    const float top = geo.log.y + console_row_top(*s, index) - s->vp.y;
    const float h = console_row_at(*s, index).height;
    // 为命中检测保留视口外的行矩形，裁剪范围限制在日志区。
    *out_rect = alg_rect{geo.log.x, top < geo.log.y ? geo.log.y : top, geo.log.w, h};
    return 1;
}

int32_t ALG_CALL algui_console_msg_rect(alg_widget widget, int32_t index, alg_rect* out_rect) {
    auto* s = console_of(widget);
    if (s == nullptr || out_rect == nullptr) return 0;
    if (index < 0 || index >= s->count) return 0;
    const alg_rect body = alg_widget_get_bounds(widget);
    ConsoleLayout geo{};
    console_layout(nullptr, widget, *s, body, &geo);
    const ConsoleMsgStyle msg = console_msg_style(widget, *s);
    if (!msg.bubble) return 0;
    const ConsoleRow& r = console_row_at(*s, index);
    if (r.separator != 0) return 0;      // 分隔条不参与气泡命中
    const float top = geo.log.y + console_row_top(*s, index) - s->vp.y;
    const float h = r.height;
    const alg_rect row{geo.log.x, top < geo.log.y ? geo.log.y : top, geo.log.w, h};
    // 用气泡绘制的几何信息计算命中范围。
    const float box_w = console_msg_box_w(nullptr, widget, *s, r, msg);
    const float name_h = r.show_name != 0 ? msg.name_h : 0.0f;
    *out_rect = console_msg_box_rect(row, r, msg, box_w, name_h);
    return 1;
}

int32_t ALG_CALL algui_console_line_at(alg_widget widget, float x, float y) {
    auto* s = console_of(widget);
    if (s == nullptr || s->count <= 0) return -1;
    const alg_rect body = alg_widget_get_bounds(widget);
    ConsoleLayout geo{};
    console_layout(nullptr, widget, *s, body, &geo);
    if (geo.log.w <= 0.0f || geo.log.h <= 0.0f) return -1;
    if (x < geo.log.x || x > geo.log.x + geo.log.w) return -1;
    if (y < geo.log.y || y > geo.log.y + geo.log.h) return -1;
    const int32_t idx = console_index_at_y(*s, s->vp.y + (y - geo.log.y));
    return (idx >= 0 && idx < s->count) ? idx : -1;
}

int32_t ALG_CALL algui_console_visible_first(alg_widget widget) {
    auto* s = console_of(widget);
    if (s == nullptr || s->count <= 0) return 0;
    const alg_rect body = alg_widget_get_bounds(widget);
    ConsoleLayout geo{};
    console_layout(nullptr, widget, *s, body, &geo);
    int32_t i = console_index_at_y(*s, s->vp.y);
    if (i >= s->count) i = s->count - 1;
    return i < 0 ? 0 : i;
}

int32_t ALG_CALL algui_console_visible_count(alg_widget widget) {
    auto* s = console_of(widget);
    if (s == nullptr || s->count <= 0) return 0;
    const alg_rect body = alg_widget_get_bounds(widget);
    ConsoleLayout geo{};
    console_layout(nullptr, widget, *s, body, &geo);
    if (geo.log.h <= 0.0f) return 0;
    int32_t first = console_index_at_y(*s, s->vp.y);
    if (first < 0) first = 0;
    const float end = s->vp.y + geo.log.h;
    int32_t n = 0;
    for (int32_t i = first; i < s->count; ++i) {
        if (console_row_top(*s, i) >= end) break;
        ++n;
    }
    return n;
}

float ALG_CALL algui_console_scroll(alg_widget widget) {
    const auto* s = static_cast<const ConsoleState*>(state_of(widget, kConsoleMagic));
    return s != nullptr ? s->vp.y : 0.0f;
}

void ALG_CALL algui_console_set_scroll(alg_widget widget, float offset) {
    auto* s = console_of(widget);
    if (s == nullptr) return;
    const alg_rect body = alg_widget_get_bounds(widget);
    console_layout(nullptr, widget, *s, body, nullptr);
    s->vp.y = offset;
    s->vp.clamp();
    console_sync_stick(widget, *s);
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_console_scroll_to_bottom(alg_widget widget) {
    auto* s = console_of(widget);
    if (s == nullptr) return;
    const alg_rect body = alg_widget_get_bounds(widget);
    console_layout(nullptr, widget, *s, body, nullptr);
    s->vp.y = s->vp.max_y();
    console_sync_stick(widget, *s);
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_console_at_bottom(alg_widget widget) {
    auto* s = console_of(widget);
    if (s == nullptr) return 0;
    const alg_rect body = alg_widget_get_bounds(widget);
    console_layout(nullptr, widget, *s, body, nullptr);
    return console_is_bottom(widget, *s) ? 1 : 0;
}

int32_t ALG_CALL algui_console_selected(alg_widget widget) {
    const auto* s = static_cast<const ConsoleState*>(state_of(widget, kConsoleMagic));
    return s != nullptr ? s->sel_focus : -1;
}

void ALG_CALL algui_console_selection(alg_widget widget, int32_t* lo, int32_t* hi) {
    if (lo == nullptr || hi == nullptr) return;
    const auto* s = static_cast<const ConsoleState*>(state_of(widget, kConsoleMagic));
    if (s == nullptr) {
        *lo = -1;
        *hi = -1;
        return;
    }
    int32_t a = 0;
    int32_t b = -1;
    if (!console_sel_range(*s, &a, &b)) {      // 未选中时两端均为 -1。
        *lo = -1;
        *hi = -1;
        return;
    }
    if (a < 0) a = 0;
    if (b >= s->count) b = s->count - 1;
    if (b < a) {
        *lo = -1;
        *hi = -1;
        return;
    }
    *lo = a;
    *hi = b;
}

void ALG_CALL algui_console_set_selected(alg_widget widget, int32_t index) {
    auto* s = console_of(widget);
    if (s == nullptr) return;
    if (index < -1 || index >= s->count) return;      // 越界索引被拒
    s->sel_anchor = index;
    s->sel_focus = index;
    s->sel_anchor_off = 0;
    s->sel_focus_off = index >= 0
                           ? static_cast<int32_t>(
                                 console_text_view(*s, console_row_at(*s, index)).size())
                           : 0;
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_console_select_all(alg_widget widget) {
    auto* s = console_of(widget);
    if (s == nullptr) return;
    if (s->count <= 0) {
        s->sel_anchor = -1;
        s->sel_focus = -1;
        s->sel_anchor_off = 0;
        s->sel_focus_off = 0;
    } else {
        s->sel_anchor = 0;
        s->sel_focus = s->count - 1;
        s->sel_anchor_off = 0;
        s->sel_focus_off = static_cast<int32_t>(
            console_text_view(*s, console_row_at(*s, s->count - 1)).size());
    }
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_console_copy(alg_widget widget) {
    auto* s = console_of(widget);
    if (s == nullptr) return 0;
    int32_t rows = 0;
    const int32_t need = console_build_sel_text(*s, nullptr, 0, &rows);
    if (need <= 0 || rows <= 0) return 0;             // 没选中 / 选到空行 ⇒ 0 行
    std::string out(static_cast<size_t>(need), '\0');
    console_build_sel_text(*s, &out[0], need + 1, nullptr);
    alg_window win = alg_widget_window(widget);
    if (win == 0) return 0;
    return alg_clipboard_set_text(win, out.c_str()) != 0 ? rows : 0;
}

alg_widget ALG_CALL algui_console_input(alg_widget widget) {
    auto* s = console_of(widget);
    if (s == 0) return 0;
    // 输入行未启用或尚未创建时返回 NULL。
    if (style_num(widget, ALGUI_STYLE_CONSOLE_INPUT, 0.0f) <= 0.5f) return 0;
    // 允许首次绘制前查询输入框。
    console_input_ensure(widget, *s);
    return s->input;
}

int32_t ALG_CALL algui_console_submit(alg_widget widget) {
    auto* s = console_of(widget);
    if (s == nullptr) return 0;
    // 同上：没画过也要能提交（输入行先建出来）
    console_input_ensure(widget, *s);
    return console_do_submit(widget, *s);
}

void ALG_CALL algui_console_on_submit(alg_widget widget, algui_console_submit_fn fn, void* user) {
    auto* s = console_of(widget);
    if (s == nullptr) return;
    s->on_submit = fn;
    s->submit_user = user;
}

void ALG_CALL algui_console_on_activate(alg_widget widget, algui_console_activate_fn fn,
                                        void* user) {
    auto* s = console_of(widget);
    if (s == nullptr) return;
    s->on_activate = fn;
    s->activate_user = user;
}

void ALG_CALL algui_console_on_context_menu(alg_widget widget,
                                            algui_console_context_menu_fn fn, void* user) {
    auto* s = console_of(widget);
    if (s == nullptr) return;
    s->context_menu = fn;
    s->context_user = user;
}

void ALG_CALL algui_console_on_stick_change(alg_widget widget, algui_console_stick_fn fn,
                                            void* user) {
    auto* s = console_of(widget);
    if (s == nullptr) return;
    s->on_stick = fn;
    s->stick_user = user;
}

} // extern "C"

int32_t algui_console_ctl_register_self(alg_engine engine) {
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = ALGUI_CLASS_CONSOLE;
    cls.user_data_size = static_cast<uint32_t>(sizeof(ConsoleState));
    cls.flags = ALG_WCF_INTERACTIVE | ALG_WCF_FOCUSABLE;
    cls.cursor = ALG_CURSOR_ARROW;
    cls.proc = &console_proc;
    cls.user = nullptr;
    return algui_register_scroll_host(engine, &cls, &make_console_bar) != 0 ? 1 : 0;
}

alg_widget make_console_bar(alg_widget host, bool vertical) {
    auto* state = static_cast<ConsoleState*>(state_of(host, kConsoleMagic));
    return state && vertical ? algui::extras::bind_scrollbar(host, state->vp, vertical) : 0;
}
