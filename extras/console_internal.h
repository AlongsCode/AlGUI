// 控制台日志与气泡消息列表控件的内部状态结构、轻量访问器与跨编译单元声明。
#pragma once

#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "shared/viewport.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace algui::console {

inline constexpr uint32_t kConsoleMagic = 0x434F4E53u;   // 'CONS'
inline constexpr int32_t kConsoleTextCap = 32768;
inline constexpr int32_t kConsoleTimeCap = 128;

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

/// 实例私有状态。带容器时必须在 ALG_WE_INIT 里 placement new，
/// 内核提供零初始化的存储，ALG_WE_DESTROY 时需显式析构。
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
    // 缓存键（变化时整表失效）
    float   cache_w = -1.0f;        ///< 算行高时用的折行宽度
    float   cache_line_h = -1.0f;   ///< 单行高（按字体量出来；<= 0 = 还没量到）
    float   cache_font = -1.0f;     ///< 量行高时的字号（改字号时行高缓存失效）
    float   cache_row_h = -1.0f;    ///< 量行高时的 console-row-height 值
    int32_t cache_wrap = -1;        ///< 量行高时的折行开关（0/1）
    // 气泡形态的缓存键（console-mode = 1 时才用；任一变化时整表重测）
    int32_t cache_mode = -1;        ///< 量行高时的形态（0 日志 / 1 气泡）
    float   cache_bubble_w = -1.0f; ///< 量行高时的气泡最大宽（已算好的值）
    float   cache_bubble_pad = -1.0f;   ///< 内边距
    float   cache_msg_gap = -1.0f;      ///< 条间距
    float   cache_msg_name_h = -1.0f;   ///< 发送者行高
    float   cache_sep_pad = -1.0f;      ///< 分隔条上下留白
    // 视口（滚动条/滚轮/拖动/淡出）
    algui::extras::Viewport vp;
    // 交互状态
    int32_t hover = -1;
    int32_t sel_anchor = -1;        ///< 字符级选区：锚点行（-1 = 没选中）
    int32_t sel_focus = -1;         ///< 字符级选区：焦点行（selected() 报它）
    int32_t sel_anchor_off = 0;     ///< 选区锚点在行正文里的 UTF-8 字节偏移
    int32_t sel_focus_off = 0;      ///< 选区焦点在行正文里的 UTF-8 字节偏移
    bool    sel_drag = false;       ///< 按住左键拖选中
    bool    sel_dragged = false;    ///< 本次按下后是否真的拖动过（没拖 = 单击整行选中）
    float   sel_ptr_x = 0.0f;       ///< 拖选时最近一次指针局部坐标（用于自动滚动）
    float   sel_ptr_y = 0.0f;
    int32_t sel_scroll_dir = 0;     ///< 拖选自动滚动方向：-1 上，+1 下，0 不动
    bool    sel_shift = false;      ///< 本次按下时是否带 Shift
    int32_t stick = 1;              ///< 缓存的是否贴底状态（变化时触发回调）
    // 链接（URL / 绝对路径）悬停与点击状态
    bool    hover_link = false;     ///< 指针是否停在链接上
    int32_t hover_link_row = -1;
    int32_t hover_link_start = 0;
    int32_t hover_link_end = 0;
    int32_t hover_link_kind = 0;
    float   hover_wx = 0.0f;        ///< 指针窗口坐标（提示框定位用）
    float   hover_wy = 0.0f;
    bool    press_link = false;     ///< 左键按在链接上，松开时复制/打开
    int32_t press_link_kind = 0;
    int32_t press_link_ctrl = 0;
    std::string press_link_target;
    // 输入行（内嵌 algui.edit_box 子控件）
    alg_widget input = 0;
    int32_t input_tried = 0;        ///< 只尝试建一次（关掉再打开时复位）
    float   font_size = 13.0f;      ///< 控件字号（PAINT 里从排版样式读；编辑框子控件跟随它）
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
    algui_console_link_fn on_link = nullptr;
    void* link_user = nullptr;
};

/// 行内链接片段：正文里的 [start, end) 字节范围 + 种类（URL / 绝对路径）。
struct ConsoleLinkSpan {
    int32_t start = 0;
    int32_t end = 0;
    int32_t kind = 0;
};

/// 气泡形态的样式参数（一次读齐；max_w 已解析默认值）。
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

/// 几何统一计算结果：日志区 / 输入行 + 折行宽 + 单行高。
/// log 与 input 均使用窗口坐标。
struct ConsoleLayout {
    alg_rect log{};
    alg_rect input{};
    float    wrap_w = 1.0f;
    float    line_h = 16.0f;
};

struct ConsoleTextLine {
    int32_t start = 0;
    int32_t end = 0;
};

// ---------------------------------------------------------------- 内联轻量访问器

inline ConsoleState* console_of(alg_widget widget) {
    void* data = alg_widget_user_data(widget);
    if (data == nullptr) return nullptr;
    if (*static_cast<uint32_t*>(data) != kConsoleMagic) return nullptr;
    return static_cast<ConsoleState*>(data);
}

inline const ConsoleState* console_const_of(alg_widget widget) {
    return console_of(widget);
}

inline int32_t console_clamp_level(int32_t level) {
    return (level < ALG_CONSOLE_NORMAL || level > ALG_CONSOLE_ERROR) ? ALG_CONSOLE_NORMAL : level;
}

// 空环形缓冲区没有可用下标。
inline const ConsoleRow& console_row_at(const ConsoleState& s, int32_t index) {
    static const ConsoleRow kEmpty{};
    const int32_t cap = s.ring_cap;      // 环形索引按容量取模
    if (cap <= 0 || index < 0 || index >= s.count) return kEmpty;
    int32_t slot = (s.head + index) % cap;
    if (slot < 0) slot += cap;
    return s.rows[static_cast<size_t>(slot)];
}

/// 可变访问（console_row_at 是 const 版；量高要写回 height/show_name）
inline ConsoleRow& console_row_mut(ConsoleState& s, int32_t index) {
    int32_t slot = (s.head + index) % s.ring_cap;
    if (slot < 0) slot += s.ring_cap;
    return s.rows[static_cast<size_t>(slot)];
}

/// 一行的正文（指向 arena 里的活字节）
inline std::string_view console_text_view(const ConsoleState& s, const ConsoleRow& r) {
    const size_t off = static_cast<size_t>(r.text_off);
    if (off >= s.arena.size() || r.text_len <= 0) return std::string_view();
    const size_t room = s.arena.size() - off;
    const size_t n = static_cast<size_t>(r.text_len);
    return std::string_view(s.arena.data() + off, n < room ? n : room);
}

/// 一行的时间戳（指向 arena 里的活字节）
inline std::string_view console_time_view(const ConsoleState& s, const ConsoleRow& r) {
    if (r.time_len <= 0) return std::string_view();
    const size_t off = static_cast<size_t>(r.time_off);
    if (off >= s.arena.size()) return std::string_view();
    const size_t room = s.arena.size() - off;
    const size_t n = static_cast<size_t>(r.time_len);
    return std::string_view(s.arena.data() + off, n < room ? n : room);
}

/// 一行的发送者名（气泡形态；指向 arena 里的活字节）
inline std::string_view console_sender_view(const ConsoleState& s, const ConsoleRow& r) {
    if (r.name_len <= 0) return std::string_view();
    const size_t off = static_cast<size_t>(r.name_off);
    if (off >= s.arena.size()) return std::string_view();
    const size_t room = s.arena.size() - off;
    const size_t n = static_cast<size_t>(r.name_len);
    return std::string_view(s.arena.data() + off, n < room ? n : room);
}

/// 内容总高
inline float console_content_h(const ConsoleState& s) {
    return s.prefix.empty() ? 0.0f : s.prefix.back();
}

/// 第 index 行顶部的内容坐标。
inline float console_row_top(const ConsoleState& s, int32_t index) {
    if (index <= 0) return 0.0f;
    if (index >= static_cast<int32_t>(s.prefix.size())) return console_content_h(s);
    return s.prefix[static_cast<size_t>(index)];
}

/// 将窗口矩形减去控件原点，转换为命中和拖动所需的局部坐标。
inline alg_rect console_bar_local(const alg_rect& body, const ConsoleLayout& geo) {
    return alg_rect{0.0f, 0.0f, body.w, geo.log.h};
}

// ---------------------------------------------------------------- 数据、链接扫描、选区与输入行（console_ctl_model.cpp）

std::vector<ConsoleLinkSpan> console_scan_links(std::string_view body);
int32_t copy_console_field(std::string_view v, char* buf, int32_t cap);
std::string console_clamp_clusters(const char* utf8, int32_t cap);
int32_t console_clamp_off(std::string_view body, int32_t off);
bool console_sel_get(const ConsoleState& s, int32_t* lo_row, int32_t* lo_off, int32_t* hi_row,
                     int32_t* hi_off);
bool console_sel_range(const ConsoleState& s, int32_t* lo, int32_t* hi);
int32_t console_build_sel_text(const ConsoleState& s, char* buf, int32_t cap, int32_t* out_rows);
void console_trim(alg_widget self, ConsoleState& s);
void console_input_ensure(alg_widget self, ConsoleState& s);
int32_t console_do_submit(alg_widget self, ConsoleState& s);
int32_t console_add_row(alg_widget self, ConsoleState& s, int32_t level, const char* time_utf8,
                        const char* text_utf8, int32_t side = ALG_CONSOLE_SIDE_LEFT,
                        const char* sender_utf8 = nullptr, bool separator = false);

// ---------------------------------------------------------------- 测量、折行、布局与命中（console_ctl_layout.cpp）

alg_size console_measure_once(alg_canvas* canvas, alg_widget self, const char* text, float max_w);
int32_t console_wrapped_lines(alg_canvas* canvas, alg_widget self, std::string_view para,
                              float max_w, float* out_line_h);
float console_line_h(alg_canvas* canvas, alg_widget self, ConsoleState& s);
ConsoleMsgStyle console_msg_style(alg_widget self, const ConsoleState& s);
float console_msg_box_w(alg_canvas* canvas, alg_widget self, const ConsoleState& s,
                        const ConsoleRow& r, const ConsoleMsgStyle& m);
alg_rect console_msg_box_rect(const alg_rect& row_rect, const ConsoleRow& r, const ConsoleMsgStyle& m,
                              float box_w, float name_h);
alg_rect console_copy_rect(alg_widget self, const ConsoleRow& r, const alg_rect& row_rect,
                           float content_w);
void console_prefix_sync(alg_canvas* canvas, alg_widget self, ConsoleState& s);
int32_t console_index_at_y(const ConsoleState& s, float y);
void console_layout(alg_canvas* canvas, alg_widget self, ConsoleState& s, const alg_rect& body,
                    ConsoleLayout* out);
bool console_is_bottom(alg_widget self, const ConsoleState& s);
void console_sync_stick(alg_widget self, ConsoleState& s);
void console_scroll_to_row(alg_widget self, ConsoleState& s, int32_t index);
float console_part_w(alg_canvas* canvas, alg_widget self, std::string_view part);
std::vector<ConsoleTextLine> console_text_lines(alg_canvas* canvas, alg_widget self,
                                                std::string_view body, float wrap_w);
bool console_hit_char(alg_widget self, const ConsoleState& s, const ConsoleLayout& geo, float wx,
                      float wy, int32_t* out_row, int32_t* out_off);
bool console_link_at(alg_widget self, const ConsoleState& s, const ConsoleLayout& geo, float wx,
                     float wy, int32_t* out_row, int32_t* out_kind, std::string* out_target,
                     int32_t* out_start = nullptr, int32_t* out_end = nullptr);

// ---------------------------------------------------------------- 绘制（console_ctl_paint.cpp）

int32_t console_paint(alg_widget self, ConsoleState& state, alg_canvas* canvas);

} // namespace algui::console
