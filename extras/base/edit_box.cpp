// 编辑框的内部状态、事件处理和公共接口。
#include <algui/algui.h>
#include <algui/algui.hpp>
#include <algui/algui_extras.h>

#include "edit_line.h"
#include "../shared/extras_util.h"
#include "../shared/scroll_motion.h"
#include "../shared/surface_color.h"
#include "../shared/utf8.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <new>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct EditLine {
    int32_t start = 0;      ///< 该行第一个簇的字节偏移
    int32_t end = 0;        ///< 该行末尾（下一个簇的起始偏移）
    bool    wrapped = false;///< true = 这一行是软折行折出来的（不是 \n 产生的）
};

// 实例存储由控件分配，状态中的容器需要显式构造和析构。
constexpr int32_t kEditUndoCap = 256;        ///< 记录条数上限（样式属性可调小，但不会调大）
constexpr int32_t kEditUndoTextCap = 4096;   ///< 单条记录里 before/after 各自的字节上限
constexpr int32_t kEditLineCap = 4096;       ///< 视觉行数上限（超出就不再往下折，见 edit_lines）
// 组字缓冲区按 UTF-8 字节计，截断时保留完整字符簇。
constexpr int32_t kEditPreeditCap = 512;

struct EditUndoEntry {
    int32_t     at = 0;                     ///< 区间起点（UTF-8 字节，簇边界）
    std::string before;                     ///< 原内容
    std::string after;                      ///< 新内容
};

// 布局使用的簇边界，包括末尾哨兵。只持有字节偏移，不保存调用方的字符串视图。
struct EditClusters {
    std::vector<uint32_t> offsets;

    void build(std::string_view text) {
        offsets.clear();
        // 纯 ASCII 是导入大文本的常见情况：每个字节就是一个簇，直接填表避免
        // push_back 反复扩容/搬移（64MB 文本可省一次 256MB 级 realloc）。
        bool ascii = true;
        for (size_t i = 0; i < text.size(); ++i) {
            if (static_cast<unsigned char>(text[i]) >= 0x80u) {
                ascii = false;
                break;
            }
        }
        if (ascii) {
            offsets.resize(text.size() + 1);
            for (size_t i = 0; i <= text.size(); ++i) {
                offsets[i] = static_cast<uint32_t>(i);
            }
            return;
        }
        offsets.reserve(text.size() / 2 + 1);
        for (size_t i = 0; i < text.size(); i = cluster_next(text, i)) {
            offsets.push_back(static_cast<uint32_t>(i));
        }
        offsets.push_back(static_cast<uint32_t>(text.size()));
    }

    int32_t count() const { return static_cast<int32_t>(offsets.size() - 1); }
    int32_t before(size_t bytes) const {
        return static_cast<int32_t>(std::lower_bound(offsets.begin(), offsets.end() - 1, bytes) -
                                    offsets.begin());
    }
    int32_t caret_index(size_t bytes) const {
        // A completed index always includes zero, even when the text is empty.
        const auto next = std::upper_bound(offsets.begin(), offsets.end(), bytes);
        return static_cast<int32_t>(next - offsets.begin() - 1);
    }
    size_t clamp(size_t bytes) const {
        return offsets[static_cast<size_t>(caret_index(bytes))];
    }
    int32_t byte(int32_t index) const {
        return static_cast<int32_t>(offsets[static_cast<size_t>(std::clamp(index, 0, count()))]);
    }
};

struct EditFontKey {
    std::string family;
    float size, weight, italic, probe_w, probe_h, pad;
    bool operator==(const EditFontKey&) const = default;
};

struct EditBoxState {
    uint32_t magic = 0;
    int32_t  caret_bytes = 0;     ///< 光标的 UTF-8 字节偏移，始终位于字符簇边界
    int32_t  anchor_bytes = 0;    ///< 锚点字节偏移，与 caret 相等时选区为空
    int32_t  dragging = 0;        ///< 鼠标拖选中（1 = 左键按下期间）。不拖时 POINTER_MOVE 一律忽略
    float    caret_phase_ms = 0.0f; ///< 闪烁相位（毫秒，0..2*半周期；用浮点避免短 dt 舍入归零）
    int32_t  caret_on = 1;
    float    scroll_x = 0.0f;     ///< 单行横向滚动偏移（光标跑出可视区时用）
    int32_t  focused = 0;         ///< 由 ALG_WE_FOCUS_IN/OUT 维护（绘制与闪烁都看它）
    int32_t  edits = 0;           ///< 文本修改次数

    // 撤销与重做。
    std::vector<EditUndoEntry> undo;
    std::vector<EditUndoEntry> redo;
    /// 上次看到的文本（用于发现外部改文本）；text_seen_init == false 表示尚未同步。
    bool        text_seen_init = false;
    std::string text_seen;

    // 视觉行表按需增长，最多 kEditLineCap 行。
    int32_t               line_count = 0;
    std::vector<EditLine> lines;
    int32_t lines_wrap = -1;       ///< 建这张表时 wrap 是开是关
    // 布局缓存：显示串/宽度/折行/字体都没变时复用簇宽表与行表
    // 绘制、命中、光标每次都要 edit_layout；大段多行文本（如底部「提示」面板的窗口组件说明）
    // 若每帧重新整形全部行并做 O(n²) 簇定位，一帧就要几十到上千毫秒。
    EditClusters text_clusters;
    EditClusters mask_clusters;
    const EditClusters& display_clusters() const {
        return mask_clusters.offsets.empty() ? text_clusters : mask_clusters;
    }
    std::string        layout_cache_display;
    float              layout_cache_w = -1.0f;
    EditFontKey        layout_cache_font{};
    int32_t            layout_cache_flags = -1;
    // 大文本缓存键：文本 revision 由 AlGUI 文本对象维护，改文本才递增。
    // 宽度变化时只需重算折行，不必重建簇表/簇宽表/复制整段显示串。
    uint64_t           layout_cache_text_rev = 0;
    bool               layout_cache_text_rev_valid = false;
    uint64_t           clusters_text_rev = 0;
    bool               clusters_text_rev_valid = false;
    std::vector<float> layout_cache_widths;
    bool single_line_sorted = false;
    float   scroll_y = 0.0f;       ///< 垂直滚动以行为单位
    /// 纵向滚动跟随的脏标志：edit_touch 置 1，绘制里做一次跟随就清 0。
    /// 为什么要它：光标跟随只能"光标动了才跟"，不能每帧都跟 ——
    /// 若滚轮或拖动刚改变视口，不应在下一帧将视口移回光标位置。
    int32_t caret_follow = 1;      ///< 1 = 本帧需要把光标滚进可视区（初始 1：首帧要摆正）
    // 上下移动时保留相对于视觉行起点的水平位置。
    float   goal_x = -1.0f;
    /// 记录设置 goal_x 时的光标偏移。
    /// 光标只要被任何别的路挪过（打字/鼠标/公共 API/撤销），这个值就对不上，
    /// 目标列自动作废。这样"清目标列"不依赖每个入口都记得写一句 goal_x = -1。
    int32_t goal_caret = -1;

    // 软折行边界可归属上一行末尾（0）或下一行开头（1）。
    int32_t caret_affinity = 0;

    // 把右键点击的窗口坐标传给应用。
    algui_edit_box_context_menu_fn context_menu = nullptr;
    void*                          context_user = nullptr;
    alg_click_fn change = nullptr;
    void* change_user = nullptr;
    algui_edit_box_text_filter_fn text_filter = nullptr;
    void*                         text_filter_user = nullptr;
    algui_edit_box_key_code_fn    key_code_filter = nullptr;
    void*                         key_code_filter_user = nullptr;
    alg_click_fn                  caret_change = nullptr;
    void*                         caret_change_user = nullptr;
    algui_edit_box_drag_fn        drag_hook = nullptr;
    void*                         drag_hook_user = nullptr;

    // 输入法组字状态。
    char    preedit[kEditPreeditCap + 1];
    int32_t preedit_len = 0;           ///< 有效字节数
    int32_t preedit_caret = 0;         ///< 串内光标（字节偏移，落在簇边界上）
    int32_t preedit_active = 0;        ///< 1 = 正在组字
    /// 1 = 平台自己的组字窗在画（Win32 的 IME 窗就是这样，ALG_IME_SYSTEM_DRAWN）——
    /// 这时控件只用组字串算光标/滚动，不能自己再画一遍（会叠出双份字）。
    int32_t preedit_system_drawn = 0;

    // 多行编辑框的滚动条状态与触屏惯性滚动。
    algui::extras::Viewport     vp;
    algui::extras::ScrollMotion motion;

    // 搜索框模式 & 拒绝抖动微交互（全部收敛后零空闲 CPU）
    alg_spring focus_spring{};     ///< 聚焦动画进度，范围 0 到 1
    alg_spring clear_spring{};     ///< 0..1 右侧圆形 × 清除按钮弹性缩放淡入
    alg_spring shake_spring{};     ///< 0 中心 ±4px 欠阻尼水平抖动位移
    alg_spring shake_flash{};      ///< 边框闪烁进度，持续约 320ms
    int32_t    clear_hovered = 0;  ///< 鼠标悬停在右侧 × 按钮上
    int32_t    clear_pressed = 0;  ///< 鼠标按下在右侧 × 按钮上
    int32_t    painted_once = 0;   ///< 首次绘制标记（预填充搜索框首帧即刻就位，交互输入仍平滑弹入）
};
static_assert(sizeof(EditBoxState) < 2048, "EditBoxState must not embed multi-MB static buffers");

constexpr uint32_t kEditMagic = 0x45444954u;  // 'EDIT'

/// 密码掩码使用 U+2022。
constexpr const char* kMaskGlyph = "\xE2\x80\xA2";

/// 多行编辑框的垂直滚动条默认颜色。
constexpr alg_color kEditScrollBar = {140, 148, 164, 190};

// 优先使用系统剪贴板，不可用时回退到进程内缓冲区。
std::string g_edit_clipboard;

// 未排版时的单次查询（如外部赋值后立即读光标），不依赖上次布局的索引。
/// 文本里有多少个字符簇
int32_t cluster_count(std::string_view s) {
    int32_t count = 0;
    for (size_t i = 0; i < s.size();) {
        i = cluster_next(s, i);
        ++count;
    }
    return count;
}

/// bytes 之前有多少个字符簇（= 光标在第几个簇）
int32_t clusters_before(std::string_view s, size_t bytes) {
    if (bytes > s.size()) bytes = s.size();
    int32_t count = 0;
    for (size_t i = 0; i < bytes;) {
        i = cluster_next(s, i);
        ++count;
    }
    return count;
}

/// 第 index 个簇的字节偏移（越界时夹到两端）
size_t bytes_of_cluster(std::string_view s, int32_t index) {
    if (index <= 0) return 0;
    size_t i = 0;
    for (int32_t n = 0; n < index && i < s.size(); ++n) i = cluster_next(s, i);
    return i;
}

// 选区两端使用落在字符簇边界上的字节偏移。

int32_t edit_byte_position(std::string_view text, int32_t offset) {
    return static_cast<int32_t>(clamp_caret(text, static_cast<size_t>(offset < 0 ? 0 : offset)));
}

/// 两个端点按从小到大排好（复制/删除/绘制都要这个顺序，而 anchor 在 caret 右边是常态）
void edit_range(std::string_view s, int32_t caret_bytes, int32_t anchor_bytes, size_t& lo,
                size_t& hi) {
    const size_t a = edit_byte_position(s, anchor_bytes);
    const size_t c = edit_byte_position(s, caret_bytes);
    lo = a < c ? a : c;
    hi = a < c ? c : a;
}

bool edit_has_selection(std::string_view s, const EditBoxState* state) {
    size_t lo = 0, hi = 0;
    edit_range(s, state->caret_bytes, state->anchor_bytes, lo, hi);
    return lo != hi;
}

// 按字符簇确定词边界。

// 词内字符包括 ASCII 字母、数字、下划线和非 ASCII 码点。

float edit_pad_x(alg_widget widget) {
    return alg_widget_style_number(widget, ALG_STYLE_PADDING_X, 10.0f, ALG_STYLE_ANY_STATE);
}

float edit_pad_y(alg_widget widget) {
    return alg_widget_style_number(widget, ALG_STYLE_PADDING_Y, 6.0f, ALG_STYLE_ANY_STATE);
}

bool edit_is_search_mode(alg_widget widget) {
    return alg_widget_style_number(widget, ALGUI_STYLE_SEARCH_MODE, 0.0f,
                                   ALG_STYLE_ANY_STATE) > 0.5f &&
           alg_widget_style_number(widget, ALGUI_STYLE_MULTILINE, 0.0f,
                                   ALG_STYLE_ANY_STATE) == 0.0f;
}

bool edit_clear_available(alg_widget widget) {
    if (!edit_is_search_mode(widget)) return false;
    if (alg_widget_style_number(widget, ALGUI_STYLE_READONLY, 0.0f,
                                ALG_STYLE_ANY_STATE) != 0.0f) {
        return false;
    }
    if (alg_widget_get_state(widget) == ALG_STATE_DISABLED) return false;
    const char* t = alg_widget_get_text(widget);
    return t != nullptr && t[0] != '\0';
}

alg_rect edit_clear_button_rect(alg_widget widget) {
    const alg_rect body = alg_widget_get_bounds(widget);
    const float pad_x = edit_pad_x(widget);
    const float sz = clamp_float(body.h - 6.0f, 14.0f, 16.0f);
    const float right_margin = clamp_float(pad_x * 0.55f, 3.0f, 6.0f);
    const float x = body.w - right_margin - sz;
    const float y = (body.h - sz) * 0.5f;
    return alg_rect{x, y, sz, sz};
}

bool edit_hit_clear_button(alg_widget widget, float x, float y) {
    if (!edit_clear_available(widget)) return false;
    const alg_rect r = edit_clear_button_rect(widget);
    return x >= r.x - 2.0f && x <= r.x + r.w + 2.0f &&
           y >= r.y - 2.0f && y <= r.y + r.h + 2.0f;
}

void edit_sync_clear_target(alg_widget widget, EditBoxState* state) {
    const float want = edit_clear_available(widget) ? 1.0f : 0.0f;
    if (state->clear_spring.target != want) {
        alg_spring_set_target(&state->clear_spring, want);
        alg_widget_request_frame(widget, 16.0f);
    }
}

void edit_invalidate_halo(alg_widget widget, float margin_x, float margin_y) {
    const alg_rect b = alg_widget_get_bounds(widget);
    const alg_rect expanded{-margin_x, -margin_y, b.w + margin_x * 2.0f, b.h + margin_y * 2.0f};
    alg_widget_invalidate_rect(widget, &expanded);
}

float edit_line_height(alg_widget widget);

// 返回扣除内边距后的控件局部矩形。
alg_rect edit_inner_rect(alg_widget widget) {
    const alg_rect body = alg_widget_get_bounds(widget);
    const float pad_x = edit_pad_x(widget);
    float pad_y = edit_pad_y(widget);
    const bool multiline =
        alg_widget_style_number(widget, ALGUI_STYLE_MULTILINE, 0.0f, ALG_STYLE_ANY_STATE) != 0.0f;
    if (!multiline && body.h > 2.0f) {
        // 单行文字垂直居中，避免内边距挤占字体需要的高度。
        const float border_w =
            alg_widget_style_number(widget, ALG_STYLE_BORDER_WIDTH, 1.0f, ALG_STYLE_ANY_STATE);
        const float min_pad_y = std::max(1.0f, border_w);
        const float need_h = edit_line_height(widget) + 2.0f;
        const float max_pad_y = std::max(min_pad_y, (body.h - need_h) * 0.5f);
        if (pad_y > max_pad_y) pad_y = max_pad_y;
    }
    float left_inset = pad_x;
    float right_inset = pad_x;
    if (edit_is_search_mode(widget)) {
        left_inset = pad_x + 16.0f;
        const auto* st = static_cast<const EditBoxState*>(state_of(widget, kEditMagic));
        const bool reserve_clear =
            edit_clear_available(widget) || (st != nullptr && st->clear_spring.value > 0.05f);
        if (reserve_clear) {
            right_inset = pad_x + 18.0f;
        }
    }
    alg_rect inner{left_inset, pad_y, body.w - left_inset - right_inset, body.h - pad_y * 2.0f};
    if (inner.w < 1.0f) inner.w = 1.0f;
    if (inner.h < 1.0f) inner.h = 1.0f;
    return inner;
}

// 多行文本框右侧给滚动条留出固定沟槽，文字换行/绘制都不进入条的区域。
constexpr float kEditVScrollGutter = 16.0f;

alg_rect edit_text_inner_rect(alg_widget widget) {
    alg_rect inner = edit_inner_rect(widget);
    const bool multiline =
        alg_widget_style_number(widget, ALGUI_STYLE_MULTILINE, 0.0f, ALG_STYLE_ANY_STATE) != 0.0f;
    if (multiline) inner.w = std::max(1.0f, inner.w - kEditVScrollGutter);
    return inner;
}

// 密码模式下每个字符簇显示一个掩码符号。
// 测量和命中使用显示串，编辑使用原文，两者共享字符簇下标。
std::string edit_display_text(alg_widget widget, std::string_view text);

// A hard line is shaped in isolation. Keep only complete matching lines on either
// side of an edit. Soft wraps may change kerning and passwords have a different
// byte index, so neither uses this shortcut.
struct EditUnchangedRows {
    size_t first = 0, last = std::string_view::npos; // changed slice, in new bytes
    size_t head = 0, tail = 0;                     // reusable widths, in clusters
};

EditUnchangedRows edit_unchanged_rows(const EditBoxState& state, std::string_view next) {
    const std::string_view old = state.layout_cache_display;
    if (old.empty() || next.empty() || state.layout_cache_widths.size() !=
        state.text_clusters.offsets.size()) return {};
    EditUnchangedRows keep;
    const size_t n = std::min(old.size(), next.size());
    size_t match = 0;
    while (match < n && old[match] == next[match]) ++match;
    const size_t newline = match ? next.rfind('\n', match - 1) : std::string_view::npos;
    if (newline != std::string_view::npos) {
        keep.first = newline + 1;
        keep.head = state.text_clusters.before(keep.first);
    }
    size_t suffix = 0;
    while (suffix < n - keep.first && old[old.size() - 1 - suffix] == next[next.size() - 1 - suffix])
        ++suffix;
    keep.last = next.find('\n', next.size() - suffix);
    if (keep.last != std::string_view::npos) {
        const size_t start = old.size() - (next.size() - keep.last) + 1;
        keep.tail = state.layout_cache_widths.size() - state.text_clusters.before(start);
    }
    return keep;
}

std::vector<float> edit_cluster_widths(alg_widget widget, const EditBoxState& state,
                                       std::string_view display, EditUnchangedRows keep) {
    const size_t total = state.display_clusters().offsets.size();
    std::vector<float> widths;
    widths.reserve(total);
    const auto& old = state.layout_cache_widths;
    const size_t head_take = std::min(keep.head, old.size());
    widths.insert(widths.end(), old.begin(), old.begin() + head_take);
    const float pad = edit_inner_rect(widget).x;
    const auto changed = display.substr(keep.first, keep.last - keep.first);
    // The editor keeps at most kEditLineCap visual rows, so shaping megabytes of
    // invisible tail is wasted work. Shape a bounded prefix, then pad the remaining
    // cluster widths with the last value (cheap resize, no per-char shaping).
    constexpr size_t kShapeByteBudget = 2u * 1024u * 1024u;
    constexpr size_t kShapeLineBytes = 1024u * 1024u;
    size_t start = 0;
    size_t shaped_bytes = 0;
    int32_t lines_done = 0;
    while (lines_done < kEditLineCap) {
        if (shaped_bytes >= kShapeByteBudget && lines_done > 0) break;
        const size_t nl = changed.find('\n', start);
        const size_t line_len = (nl == std::string_view::npos ? changed.size() : nl) - start;
        size_t take = line_len;
        if (take > kShapeLineBytes) take = kShapeLineBytes;
        if (shaped_bytes < kShapeByteBudget && take > kShapeByteBudget - shaped_bytes) {
            take = kShapeByteBudget - shaped_bytes;
        }
        if (take < line_len) {
            while (take > 0 &&
                   (static_cast<unsigned char>(changed[start + take]) & 0xC0u) == 0x80u) {
                --take;
            }
        }
        const bool trim_cr = (take > 0 && changed[start + take - 1] == '\r');
        const auto line = edit_shape_line(widget, changed.substr(start, trim_cr ? (take - 1) : take));
        for (float x : line) widths.push_back(pad + x);
        if (trim_cr) widths.push_back(widths.back());
        shaped_bytes += take;
        ++lines_done;
        if (take < line_len || nl == std::string_view::npos) break;
        start = nl + 1;
    }
    const size_t tail_take = std::min(keep.tail, old.size());
    if (widths.size() + tail_take < total) {
        const float dummy = widths.empty() ? pad : widths.back();
        widths.resize(total - tail_take, dummy);
    }
    if (tail_take > 0) {
        widths.insert(widths.end(), old.end() - tail_take, old.end());
    }
    if (widths.size() > total) widths.resize(total);
    return widths;
}

// 将控件内的横坐标映射到原文的字符簇边界，结果为字节偏移。
size_t edit_bytes_at_x(const EditClusters& clusters, float x, float scroll_x,
                       const std::vector<float>& widths, int32_t c_begin, int32_t c_end,
                       bool sorted = false) {
    if (widths.empty()) return 0;
    const float target = x + scroll_x;      // 换算到"未滚动时"的控件局部坐标
    // 只搜索当前视觉行内的字符簇，以免命中相邻折行。
    if (c_end <= c_begin) return clusters.byte(c_begin);
    if (target <= widths[static_cast<size_t>(c_begin)]) return clusters.byte(c_begin);
    if (target >= widths[static_cast<size_t>(c_end)]) return clusters.byte(c_end);
    // 双向文字的坐标可能回退。只有确认排好序的单行才能用二分查找。
    const auto first = widths.begin() + c_begin + 1;
    const auto last = widths.begin() + c_end + 1;
    const auto right = sorted ? std::upper_bound(first, last, target)
                              : std::find_if(first, last, [target](float x) { return target < x; });
    if (right == last) return clusters.byte(c_end);
    const int32_t c = static_cast<int32_t>(right - widths.begin());
    // 取最近的簇边界，正中时优先左侧。
    return target - right[-1] <= *right - target ? clusters.byte(c - 1) : clusters.byte(c);
}

// 软换行将空格和制表符视为空白断点。
bool cluster_is_space(std::string_view s, size_t pos) {
    if (pos >= s.size()) return false;
    return s[pos] == ' ' || s[pos] == '\t';
}

// 中日韩文字与全角标点允许在字边界直接折行，避免中英混排时整段退回早前的西文空格。
bool cluster_is_cjk_breakable(std::string_view s, size_t pos) {
    if (pos >= s.size()) return false;
    const uint32_t cp = decode_codepoint(s, pos);
    return (cp >= 0x2E80u && cp <= 0x9FFFu) ||
           (cp >= 0xAC00u && cp <= 0xD7AFu) ||
           (cp >= 0xF900u && cp <= 0xFAFFu) ||
           (cp >= 0xFF00u && cp <= 0xFFEFu) ||
           (cp >= 0x20000u && cp <= 0x2FA1Fu);
}

/// 前置声明：编辑框的样式属性读取在整个文件里被多处用到，而行模型/命中那几段
/// 排在 style_flag 的定义之前（它们要读 multiline/word-wrap）。
int32_t style_flag(alg_widget widget, const char* name);

int32_t edit_line_of(const EditBoxState* state, int32_t at);
int32_t edit_caret_line(const EditBoxState* state, int32_t at);
float edit_caret_rel_x(EditBoxState* state, const std::vector<float>& widths, size_t caret);

// 行高取字体度量值，单位为像素。
float edit_line_height(alg_widget widget) {
    const alg_size size =
        alg_window_measure_text(alg_widget_window(widget), widget, "\xE6\xB1\x86", 1.0e6f);
    float h = size.h;
    if (!(h > 0.0f)) {
        // 兜底：字号 × 1.4 是大多数字体的经验行距（量不出来时别把行高算成 0，
        // 否则所有按行算的 y 都会叠在同一个位置）
        const float font_size = alg_widget_style_number(widget, ALG_STYLE_FONT_SIZE, 13.0f,
                                                        ALG_STYLE_ANY_STATE);
        h = font_size * 1.4f;
    }
    return h > 1.0f ? h : 1.0f;
}
// 把局部坐标映射到原文中的字符簇边界。
size_t edit_bytes_at_xy(alg_widget widget, EditBoxState* state, float x,
                        float y, float scroll_x, const std::vector<float>& widths) {
    // 单行文本无需查找视觉行，起点和基础横坐标均为零。
    if (style_flag(widget, ALGUI_STYLE_MULTILINE) == 0) {
        return edit_bytes_at_x(state->text_clusters, x, scroll_x, widths, 0,
                               state->text_clusters.count(), state->single_line_sorted);
    }
    if (state->line_count <= 0) return 0;
    const alg_rect inner = edit_inner_rect(widget);
    const float line_h = edit_line_height(widget);
    // ① y → 视觉行（再加垂直滚动；支持触屏滑动后的小数行偏移）。负 y 自然落到第 0 行。
    const float local_y = y - inner.y;
    int32_t line = static_cast<int32_t>(std::floor(local_y / line_h + state->scroll_y));
    if (line < 0) line = 0;
    if (line >= state->line_count) line = state->line_count - 1;
    const int32_t row_start = state->lines[line].start;
    const int32_t row_end = state->lines[line].end;
    // 把行表中的起止字节偏移换算为簇下标。
    const int32_t base_c = state->text_clusters.before(static_cast<size_t>(row_start));
    const int32_t end_c = state->text_clusters.before(static_cast<size_t>(row_end));
    // 宽度表只在硬换行处归零，软折行需要扣除行首的累计宽度。
    const float origin = widths[static_cast<size_t>(base_c)];
    return edit_bytes_at_x(state->text_clusters, x + origin - inner.x, scroll_x, widths, base_c, end_c);
}

// 只调整水平滚动偏移，使插入符可见。
void edit_ensure_caret_visible(alg_widget widget, EditBoxState* state, std::string_view text,
                               std::string_view /*display*/, const std::vector<float>& widths) {
    // 折行与横向滚动互斥（edit_rebuild_lines 里同一条规则）：开了 word-wrap 之后
    // 每一行都不会超过可用宽度，横向滚动必须恒为 0。不早点返回的话，下面那句
    // "上界 = 整串宽度"会用到最后一行的右边界（表现在是逐硬行的，见
    // edit_cluster_widths）而算出一个假的 overflow，把整段文字推离左边。
    if (style_flag(widget, ALGUI_STYLE_MULTILINE) != 0 &&
        style_flag(widget, ALGUI_STYLE_WORD_WRAP) != 0) {
        state->scroll_x = 0.0f;
        return;
    }
    const alg_rect inner = edit_text_inner_rect(widget);
    const size_t caret = clamp_caret(text, static_cast<size_t>(state->caret_bytes));
    const int32_t caret_cluster = state->text_clusters.before(caret);
    const float caret_x = widths[static_cast<size_t>(caret_cluster)] - state->scroll_x;
    const float right_limit = inner.x + inner.w - 1.5f;
    if (caret_x > right_limit) state->scroll_x += caret_x - right_limit;
    if (caret_x < inner.x) state->scroll_x -= inner.x - caret_x;
    // 文本较短时靠左，滚动时不越过行尾。
    float text_w = widths.empty() ? 0.0f : widths.back();
    if (state->line_count > 0) {
        float widest = 0.0f;
        for (int32_t i = 0; i < state->line_count; ++i) {
            const int32_t a = state->text_clusters.before(static_cast<size_t>(state->lines[i].start));
            const int32_t b =
                state->text_clusters.before(static_cast<size_t>(state->lines[i].end));
            const float row_w = widths[static_cast<size_t>(b)] - widths[static_cast<size_t>(a)];
            if (row_w > widest) widest = row_w;
        }
        text_w = inner.x + widest;
    }
    const float overflow = text_w + 1.5f - inner.w;
    if (state->scroll_x > overflow) state->scroll_x = overflow;
    if (state->scroll_x < 0.0f) state->scroll_x = 0.0f;
}

// 样式属性读取

// Borrow only for synchronous reads. Edits and callbacks need an owning copy.
std::string_view widget_text_view(alg_widget widget) {
    const char* text = alg_widget_get_text(widget);
    return text ? text : "";
}

std::string widget_text(alg_widget widget) {
    return std::string(widget_text_view(widget));
}

int32_t style_flag(alg_widget widget, const char* name) {
    return alg_widget_style_number(widget, name, 0.0f, ALG_STYLE_ANY_STATE) != 0.0f ? 1 : 0;
}

/// 见前面那句前置声明：放在这里是因为它要读 password 样式属性（style_flag）。
std::string edit_display_text(alg_widget widget, std::string_view text) {
    if (style_flag(widget, ALGUI_STYLE_PASSWORD) == 0) return std::string(text);
    std::string masked;
    masked.reserve(text.size());
    for (size_t pos = 0; pos < text.size(); pos = cluster_next(text, pos)) {
        masked += text[pos] == '\n' ? "\n" : kMaskGlyph;
    }
    return masked;
}

// 默认编辑框配色。
constexpr alg_color kEditBg[ALG_STATE_COUNT] = {
    {247, 248, 250, 255}, {255, 255, 255, 255}, {247, 248, 250, 255},
    {247, 248, 250, 255}, {243, 245, 248, 255}, {255, 255, 255, 255},
};
constexpr alg_color kEditBorder[ALG_STATE_COUNT] = {
    {0, 0, 0, 255}, {0, 0, 0, 255}, {0, 0, 0, 255},
    {207, 214, 224, 255}, {222, 227, 233, 255}, {0, 0, 0, 255},
};
constexpr alg_color kEditFg[ALG_STATE_COUNT] = {
    {34, 38, 43, 255}, {34, 38, 43, 255}, {48, 53, 60, 255},
    {48, 53, 60, 255}, {70, 76, 86, 255}, {34, 38, 43, 255},
};
constexpr alg_color kPlaceholderFg = {107, 114, 128, 255};

// 选中背景使用不透明颜色，避免叠加后改变对比度。
constexpr alg_color kEditSelFocused[ALG_STATE_COUNT] = {
    {49, 106, 197, 255},   {49, 106, 197, 255},   {49, 106, 197, 255},
    {49, 106, 197, 255},   {226, 232, 241, 255},  {49, 106, 197, 255},
};
constexpr alg_color kEditSelBlurred = {212, 208, 200, 255};   // 失焦选区底色

int32_t edit_blink_ms(alg_widget widget) {
    const float ms = alg_widget_style_number(widget, ALGUI_STYLE_CARET_BLINK, 500.0f,
                                             ALG_STYLE_ANY_STATE);
    if (ms <= 1.0f) return 0;                 // 0 = 常亮（也就不用帧调度）
    return static_cast<int32_t>(ms + 0.5f);
}

int32_t style_flag(alg_widget widget, const char* name);

// 视觉行布局。

// 按可用像素宽度确定视觉行末尾。返回下一行起点的字节偏移，断点必须位于字符簇边界。
int32_t edit_wrap_row(std::string_view text, const EditClusters& clusters,
                      const std::vector<float>& widths, int32_t line_start,
                      float avail_w, int32_t hard_end) {
    if (line_start >= hard_end) return hard_end;
    const int32_t base_cluster = clusters.before(static_cast<size_t>(line_start));
    const float base_x = widths[static_cast<size_t>(base_cluster)];
    const int32_t hard_cluster = clusters.before(static_cast<size_t>(hard_end));
    // ① 按宽度贪心：能放下就继续放。last_fit = 最后一个"放得下"的簇边界。
    int32_t last_fit = line_start;
    int32_t last_break = -1;          ///< 最后经过的"可断点"位置（空白或 CJK 字符之后）
    int32_t c = base_cluster;
    while (c < hard_cluster) {
        const float x = widths[static_cast<size_t>(c) + 1] - base_x;
        if (x > avail_w && c > base_cluster) break;    // 放不下了（② 至少放一个，见下）
        const int32_t cur_byte = clusters.byte(c);
        last_fit = clusters.byte(c + 1);
        // 记录可断点：空白或 CJK 字符之后（折行时保留在当前行尾）
        if (cluster_is_space(text, static_cast<size_t>(cur_byte)) ||
            cluster_is_cjk_breakable(text, static_cast<size_t>(cur_byte))) {
            last_break = last_fit;
        }
        ++c;
    }
    if (last_fit >= hard_end) return hard_end;         // 整个硬行都放得下：不用折
    // ② 一个都放不下（超长的第一个簇）→ 至少要放一个，否则死循环
    if (last_fit <= line_start) {
        const int32_t one = clusters.byte(base_cluster + 1);
        return one < hard_end ? one : hard_end;
    }
    // ③ 断点两侧都不是空白/CJK 时才回退到词边界（"不在西文词中间断行"）
    const bool break_right = cluster_is_space(text, static_cast<size_t>(last_fit)) ||
                             cluster_is_cjk_breakable(text, static_cast<size_t>(last_fit));
    const size_t before = cluster_prev(text, static_cast<size_t>(last_fit));
    const bool break_left = cluster_is_space(text, before) ||
                            cluster_is_cjk_breakable(text, before);
    if (!break_right && !break_left) {
        if (last_break > line_start && last_break < last_fit) return last_break;
        // 只找本行内的词头。长单词硬切时不必回扫前面已经排好的行。
        const auto row = text.substr(line_start, last_fit - line_start);
        const int32_t word = line_start + static_cast<int32_t>(word_prev_start(row, row.size()));
        // ④ 找不到词边界（一个词比一整行还宽）→ 保持①的宽度位置硬切
        if (word > line_start && word < last_fit) return word;
    }
    return last_fit;
}

int32_t style_flag(alg_widget widget, const char* name);

// 根据原文和可用宽度重建视觉行表。
void edit_rebuild_lines(alg_widget widget, EditBoxState* state, std::string_view text,
                        const std::vector<float>& widths) {
    const alg_rect inner = edit_text_inner_rect(widget);
    const bool multiline = style_flag(widget, ALGUI_STYLE_MULTILINE) != 0;
    // 仅在启用折行的多行模式下执行软折行。
    const bool wrap = multiline && style_flag(widget, ALGUI_STYLE_WORD_WRAP) != 0;
    const float avail_w = inner.w;

    state->lines.clear();
    state->line_count = 0;
    state->lines_wrap = wrap ? 1 : 0;

    // 先按换行符分段，再分别执行软折行。
    const int32_t total_bytes = static_cast<int32_t>(text.size());
    int32_t hard_start = 0;
    bool overflow = false;
    for (;;) {
        int32_t hard_end = hard_start;
        while (hard_end < total_bytes && text[static_cast<size_t>(hard_end)] != '\n') ++hard_end;
        const bool has_newline = hard_end < total_bytes;
        const int32_t vis_end =
            (hard_end > hard_start && text[static_cast<size_t>(hard_end - 1)] == '\r')
                ? (hard_end - 1)
                : hard_end;
        int32_t row_start = hard_start;
        for (;;) {
            const int32_t row_end =
                wrap ? edit_wrap_row(text, state->text_clusters, widths, row_start, avail_w, vis_end) : vis_end;
            EditLine line;
            line.start = row_start;
            line.end = row_end;
            line.wrapped = wrap && row_end < vis_end;
            if (static_cast<int32_t>(state->lines.size()) < kEditLineCap) {
                state->lines.push_back(line);
            } else {
                overflow = true;                 // 行数超上限：只保留前 kEditLineCap 行
                break;
            }
            if (row_end >= vis_end) break;
            row_start = row_end;
        }
        if (overflow || !has_newline) break;
        hard_start = hard_end + 1;               // 跳过 \n
        if (hard_start >= total_bytes) {
            // 末尾的换行符会产生一个可编辑空行。
            if (static_cast<int32_t>(state->lines.size()) < kEditLineCap) {
                EditLine tail;
                tail.start = hard_start;
                tail.end = hard_start;
                state->lines.push_back(tail);
            }
            break;
        }
    }
    if (state->lines.empty()) {                  // 兜底：永远至少一行
        state->lines.push_back(EditLine{});
    }
    state->line_count = static_cast<int32_t>(state->lines.size());
}

std::vector<float> edit_layout_uncached(alg_widget widget, EditBoxState* state, std::string_view text,
                                        std::string_view display, EditUnchangedRows keep) {
    auto widths = edit_cluster_widths(widget, *state, display, keep);
    edit_rebuild_lines(widget, state, text, widths);
    if (!state->lines_wrap) return widths;

    // 视觉行可能在字形段内部换行。按实际切片重新排版，使字距和连字边界与绘制一致。
    // 大文本最多会产生 kEditLineCap(4096) 个软折行，逐行 DirectWrite 整形要数秒；
    // 超过阈值直接沿用硬行宽度表（绘制仍按实际切片出字形），避免打开时卡顿。
    constexpr size_t kSkipRowReshapeBytes = 256u * 1024u;
    if (text.size() > kSkipRowReshapeBytes) return widths;
    for (int32_t i = 0; i < state->line_count; ++i) {
        const EditLine& row = state->lines[i];
        // 未被软折行切开的整条硬行：簇宽表本来就是按整行整形的，无需二次整形
        const bool starts_hard = row.start == 0 ||
            (row.start > 0 && static_cast<size_t>(row.start) <= text.size() &&
             text[static_cast<size_t>(row.start) - 1] == '\n');
        if (starts_hard && !row.wrapped) continue;
        const int32_t first = state->text_clusters.before(static_cast<size_t>(row.start));
        const int32_t last = state->text_clusters.before(static_cast<size_t>(row.end));
        const size_t start = state->display_clusters().byte(first);
        const size_t end = state->display_clusters().byte(last);
        const auto shaped = edit_shape_line(widget, display.substr(start, end - start));
        const float base = widths[static_cast<size_t>(first)];
        for (size_t n = 0; n < shaped.size(); ++n) {
            widths[static_cast<size_t>(first) + n] = base + shaped[n];
        }
    }
    return widths;
}

const std::vector<float>& edit_layout(alg_widget widget, EditBoxState* state, std::string_view text,
                               std::string_view display) {
    const alg_rect inner = edit_inner_rect(widget);
    const int32_t flags = (style_flag(widget, ALGUI_STYLE_MULTILINE) ? 1 : 0) |
                          (style_flag(widget, ALGUI_STYLE_WORD_WRAP) ? 2 : 0) |
                          (style_flag(widget, ALGUI_STYLE_PASSWORD) ? 4 : 0) |
                          (edit_is_search_mode(widget) ? 8 : 0);
    // 测量固定字符串的宽高以识别字体变化。
    const alg_size probe = alg_window_measure_text(alg_widget_window(widget), widget, "\xE6\xB1\x86W", 1.0e6f);
    const auto number = [widget](const char* key) {
        return alg_widget_style_number(widget, key, 0, ALG_STYLE_ANY_STATE);
    };
    const char* family = alg_widget_style_string(widget, ALG_STYLE_FONT_FAMILY, "", ALG_STYLE_ANY_STATE);
    EditFontKey font_key{family ? family : "", number(ALG_STYLE_FONT_SIZE), number(ALG_STYLE_FONT_WEIGHT),
                         number(ALG_STYLE_FONT_ITALIC), probe.w, probe.h, inner.x};
    // 相同的掩码可能对应不同的 UTF-8 边界。只比较偏移，不在布局里留存明文。
    // 掩码折行还取决于原文的空格、制表符，不能只按圆点串命中。
    const bool password = (flags & 4) != 0;
    const uint64_t text_rev = alg_widget_text_revision(widget);
    const bool large_text = text.size() > 256u * 1024u;
    const float layout_w = edit_text_inner_rect(widget).w;
    EditClusters raw;
    if (password) raw.build(text);
    const bool reusable = !password ||
                          ((flags & 3) != 3 && raw.offsets == state->text_clusters.offsets);
    const bool compatible = reusable && state->layout_cache_flags == flags &&
                            state->layout_cache_w == layout_w && state->layout_cache_font == font_key;

    // 大文本拖动窗口改宽度：只重算折行表，簇表/簇宽表/显示串缓存全部复用。
    const bool large_shape_ok = large_text && reusable &&
                                state->layout_cache_flags == flags &&
                                state->layout_cache_font == font_key &&
                                state->layout_cache_text_rev_valid &&
                                state->layout_cache_text_rev == text_rev &&
                                !state->layout_cache_widths.empty();
    if (large_shape_ok) {
        if (state->layout_cache_w != layout_w) {
            edit_rebuild_lines(widget, state, text, state->layout_cache_widths);
            state->layout_cache_w = layout_w;
        }
        return state->layout_cache_widths;
    }

    const bool cache_hit = compatible &&
        (large_text ? (state->layout_cache_text_rev_valid &&
                       state->layout_cache_text_rev == text_rev)
                    : (state->layout_cache_display == display));
    if (cache_hit) {
        return state->layout_cache_widths;
    }
    const auto keep = (!large_text && compatible && (flags & 7) == 1)
                    ? edit_unchanged_rows(*state, display) : EditUnchangedRows{};
    // Publish the key only after the entire layout has been replaced.
    state->layout_cache_flags = -1;
    if (password) {
        state->text_clusters = std::move(raw);
        state->mask_clusters.build(display);
        state->clusters_text_rev_valid = false;
    } else if (!state->clusters_text_rev_valid || state->clusters_text_rev != text_rev) {
        state->text_clusters.build(text);
        state->mask_clusters.offsets.clear();
        state->clusters_text_rev = text_rev;
        state->clusters_text_rev_valid = true;
    } else {
        state->mask_clusters.offsets.clear();
    }
    state->layout_cache_widths = edit_layout_uncached(widget, state, text, display, keep);
    if (large_text) {
        std::string().swap(state->layout_cache_display);
    } else {
        state->layout_cache_display.assign(display.data(), display.size());
    }
    state->layout_cache_w = layout_w;
    state->layout_cache_font = std::move(font_key);
    state->layout_cache_text_rev = text_rev;
    state->layout_cache_text_rev_valid = true;
    state->single_line_sorted = !(flags & 1) &&
        std::is_sorted(state->layout_cache_widths.begin(), state->layout_cache_widths.end());
    state->layout_cache_flags = flags;
    return state->layout_cache_widths;
}

// No display-string copy for unmasked text. Only the layout owns a snapshot.
const std::vector<float>& edit_layout(alg_widget widget, EditBoxState* state, std::string_view text) {
    if (style_flag(widget, ALGUI_STYLE_PASSWORD))
        return edit_layout(widget, state, text, edit_display_text(widget, text));
    return edit_layout(widget, state, text, text);
}

// 视觉行按起始字节排序，可以二分查找。
int32_t edit_line_of(const EditBoxState* state, int32_t at) {
    if (state->line_count <= 0) return 0;
    int32_t lo = 0, hi = state->line_count - 1, best = 0;
    while (lo <= hi) {
        const int32_t mid = lo + (hi - lo) / 2;
        if (state->lines[mid].start <= at) {
            best = mid;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return best;
}

// 软折行边界处根据插入符归属选择视觉行。
int32_t edit_caret_line(const EditBoxState* state, int32_t at) {
    const int32_t line = edit_line_of(state, at);
    if (line > 0 && state->lines[line].start == at && state->lines[line - 1].wrapped != 0 &&
        state->lines[line - 1].end == at) {
        // 同一个字节、两种画法：按 caret_affinity（由动作盖章）选一个
        return state->caret_affinity != 0 ? line : line - 1;
    }
    return line;
}

void edit_touch(alg_widget widget, EditBoxState* state) {
    // 文本变化后立即显示插入符，重置闪烁周期。
    state->caret_phase_ms = 0.0f;
    state->caret_on = 1;
    // 光标或文本改变后只跟随一次，避免用户滚动时视口被拉回。
    state->caret_follow = 1;
    if (edit_is_search_mode(widget)) {
        edit_sync_clear_target(widget, state);
    }
    if (state->focused) {
        const int32_t half = edit_blink_ms(widget);
        if (half > 0) {
            alg_widget_request_frame(widget, std::clamp(static_cast<float>(half), 16.0f, 80.0f));
        }
    }
    alg_widget_invalidate(widget);
}

void edit_set_selection_bytes(alg_widget widget, EditBoxState* state, int32_t anchor, int32_t caret) {
    state->anchor_bytes = anchor;
    state->caret_bytes = caret;
    state->goal_x = -1.0f;
    state->goal_caret = -1;
    state->caret_affinity = 0;
    edit_touch(widget, state);
}

void edit_complete_change(alg_widget widget, EditBoxState* state, bool changed) {
    edit_touch(widget, state);
    if (changed && state->change) state->change(widget, state->change_user);
}

/// 有没有选区（两端按当前文本夹过之后）
bool edit_selected(alg_widget widget, const EditBoxState* state) {
    return edit_has_selection(widget_text(widget), state);
}

// 编辑历史。
constexpr int32_t kEditUndoLimitDefault = 200;

int32_t style_flag(alg_widget widget, const char* name);

/// 见下面 edit_sync_external_edit 的定义。前置声明是因为 edit_undo_record 要用它，
/// 而它的定义依赖 edit_undo_apply（两者互相引用，只能有一个先声明）。
void edit_sync_external_edit(alg_widget widget, EditBoxState* state);
/// 撤销容量：undo-limit 样式属性。0 或负数 = 不限（但受 kEditUndoCap 的硬上限约束）。
/// 撤销栈满时淘汰最旧记录。
int32_t edit_undo_limit(alg_widget widget) {
    const float raw =
        alg_widget_style_number(widget, ALGUI_STYLE_UNDO_LIMIT,
                                static_cast<float>(kEditUndoLimitDefault), ALG_STYLE_ANY_STATE);
    int32_t limit = (raw > 0.0f) ? static_cast<int32_t>(raw + 0.5f) : kEditUndoCap;
    if (limit > kEditUndoCap) limit = kEditUndoCap;
    if (limit < 1) limit = 1;
    return limit;
}

/// 记录里那两段文本的视图。
std::string_view undo_before(const EditUndoEntry& e) { return e.before; }
std::string_view undo_after(const EditUndoEntry& e) { return e.after; }

bool edit_undo_mergeable(const EditUndoEntry& top, int32_t at, std::string_view before,
                         std::string_view after) {
    if (top.before.empty() && top.after.empty()) return false;
    const int32_t top_end = top.at + static_cast<int32_t>(top.after.size());
    // 正向延长：接在旧记录后面写（且新改动本身必须是纯插入，否则会把替换合并歪）
    if (before.empty() && !after.empty() && at == top_end) return true;
    // 反向延长：接在旧记录前面删
    if (after.empty() && !before.empty()) {
        const int32_t at_end = at + static_cast<int32_t>(before.size());
        if (at_end == top.at) return true;
    }
    return false;
}

/// 记一次文本改动（所有改文本的地方都要走这里，否则那段改动就撤不回来）。
/// at 是改动前的字节偏移，before 是原内容，after 是新内容。
void edit_undo_record(alg_widget widget, EditBoxState* state, int32_t at, std::string_view before,
                      std::string_view after) {
    if (before == after) return;          // 没变就不记（值没变的回调也不该发）
    // 先排除"外部刚改过文本"（那种情况下旧栈已经失效，不能拿来合并）
    edit_sync_external_edit(widget, state);

    if (state->text_seen_init) {
        const size_t seen = state->text_seen.size();
        if (at >= 0 && static_cast<size_t>(at) <= seen &&
            static_cast<size_t>(at) + before.size() <= seen) {
            state->text_seen.replace(static_cast<size_t>(at), before.size(), after);
        }
    } else {
        std::string cur = widget_text(widget);
        if (at >= 0 && static_cast<size_t>(at) + before.size() <= cur.size()) {
            cur.replace(static_cast<size_t>(at), before.size(), after);
            state->text_seen = std::move(cur);
            state->text_seen_init = true;
        }
    }

    state->redo.clear();                  // 新的编辑 = 分叉：重做历史丢弃
    if (!state->undo.empty() &&
        edit_undo_mergeable(state->undo.back(), at, before, after)) {
        EditUndoEntry& top = state->undo.back();
        if (before.empty() && at == top.at + static_cast<int32_t>(top.after.size())) {
            if (top.after.size() + after.size() <= static_cast<size_t>(kEditUndoTextCap)) {
                top.after.append(after);
                return;
            }
        } else {
            if (before.size() + top.before.size() <= static_cast<size_t>(kEditUndoTextCap)) {
                top.at = at;
                top.before.insert(0, before.data(), before.size());
                return;
            }
        }
    }
    const int32_t limit = edit_undo_limit(widget);
    if (static_cast<int32_t>(state->undo.size()) >= kEditUndoCap) {
        state->undo.erase(state->undo.begin());
    }
    EditUndoEntry slot;
    slot.at = at;
    slot.before.assign(before.data(), before.size());
    slot.after.assign(after.data(), after.size());
    state->undo.push_back(std::move(slot));

    while (static_cast<int32_t>(state->undo.size()) > limit) {
        state->undo.erase(state->undo.begin());
    }
}

void edit_sync_external_edit(alg_widget widget, EditBoxState* state) {
    const std::string now = widget_text(widget);
    if (state->text_seen_init && state->text_seen == now) {
        return;
    }
    state->text_seen = now;
    state->text_seen_init = true;
    state->undo.clear();
    state->redo.clear();
    state->goal_x = -1.0f;
    state->goal_caret = -1;
    state->caret_follow = 1;
}

void edit_undo_apply(alg_widget widget, EditBoxState* state, int32_t at, std::string_view before,
                     std::string_view after) {
    std::string text = widget_text(widget);
    size_t pos = static_cast<size_t>(at < 0 ? 0 : at);
    if (pos > text.size()) pos = text.size();
    size_t len = before.size();
    if (pos + len > text.size()) len = text.size() - pos;
    std::string next = text.substr(0, pos) + std::string(after) + text.substr(pos + len);
    alg_widget_set_text(widget, next.c_str());
    state->text_seen = next;
    state->text_seen_init = true;
    state->anchor_bytes = static_cast<int32_t>(pos);
    state->caret_bytes = static_cast<int32_t>(pos + after.size());
    state->goal_x = -1.0f;
    state->goal_caret = -1;
    edit_complete_change(widget, state, std::string_view(text).substr(pos, len) != after);
}

int32_t edit_undo(alg_widget widget, EditBoxState* state) {
    if (state->undo.empty()) return 0;
    if (style_flag(widget, ALGUI_STYLE_READONLY)) return 0;   // 只读时禁止撤销
    EditUndoEntry entry = std::move(state->undo.back());
    state->undo.pop_back();
    const int32_t at = entry.at;
    const std::string before = entry.before;
    const std::string after = entry.after;
    if (static_cast<int32_t>(state->redo.size()) < kEditUndoCap) {
        state->redo.push_back(std::move(entry));
    }
    edit_undo_apply(widget, state, at, after, before);        // 反向
    return 1;
}

int32_t edit_redo(alg_widget widget, EditBoxState* state) {
    if (state->redo.empty()) return 0;
    if (style_flag(widget, ALGUI_STYLE_READONLY)) return 0;
    EditUndoEntry entry = std::move(state->redo.back());
    state->redo.pop_back();
    const int32_t at = entry.at;
    const std::string before = entry.before;
    const std::string after = entry.after;
    if (static_cast<int32_t>(state->undo.size()) < kEditUndoCap) {
        state->undo.push_back(std::move(entry));
    }
    edit_undo_apply(widget, state, at, before, after);        // 正向
    return 1;
}

// 剪贴板访问。
bool g_edit_clipboard_ours = false;

void clipboard_put(alg_widget widget, std::string_view text) {
    g_edit_clipboard.assign(text);
    g_edit_clipboard_ours = false;                      // 先当"没写进去"，下面成功才置真
    if (alg_window win = alg_widget_window(widget)) {
        const std::string copy(text);
        g_edit_clipboard_ours = alg_clipboard_set_text(win, copy.c_str()) == 1;
    }
}

std::string clipboard_get(alg_widget widget) {
    if (alg_window win = alg_widget_window(widget)) {
        const int32_t need = alg_clipboard_get_text(win, nullptr, 0);
        if (need > 0) {
            std::string buf(static_cast<size_t>(need) + 1, '\0');
            const int32_t got = alg_clipboard_get_text(win, buf.data(), need + 1);
            if (got > 0) {
                // 系统剪贴板写入失败时优先使用进程内副本。
                // 其余情况一律以系统剪贴板为准（这样才能粘到别的程序复制的东西）。
                if (!g_edit_clipboard_ours && !g_edit_clipboard.empty()) return g_edit_clipboard;
                buf.resize(static_cast<size_t>(got));
                return buf;
            }
        }
    }
    return g_edit_clipboard;                            // 退回进程内缓冲（老行为）
}

// 复制和剪切共用选区提取逻辑。
bool edit_copy_selection(alg_widget widget, const EditBoxState* state) {
    // 密码框不向剪贴板写入选区。
    if (style_flag(widget, ALGUI_STYLE_PASSWORD)) return false;
    const std::string text = widget_text(widget);
    size_t lo = 0, hi = 0;
    edit_range(text, state->caret_bytes, state->anchor_bytes, lo, hi);
    if (lo == hi) return false;                  // 没有选区：不碰剪贴板内容（与 Windows 一致）
    clipboard_put(widget, std::string_view(text).substr(lo, hi - lo));
    return true;
}

/// 对键入和粘贴使用同一上限，并把将被替换的选区计回余量。
void edit_limit_insertion(alg_widget widget, std::string_view text, size_t lo, size_t hi,
                          std::string& insert) {
    const float limit = alg_widget_style_number(widget, ALGUI_STYLE_MAX_LENGTH, 0.0f,
                                                ALG_STYLE_ANY_STATE);
    if (!(limit >= 1.0f)) return;
    const int32_t selected = clusters_before(text, hi) - clusters_before(text, lo);
    const double room = std::floor(static_cast<double>(limit) + 0.5) -
                        (cluster_count(text) - selected);
    size_t cut = 0;
    for (int32_t taken = 0; cut < insert.size() && taken < room; ++taken) {
        cut = cluster_next(insert, cut);
    }
    insert.resize(cut);
}

/// 粘贴：替换选区，单行只接收剪贴板的首行。
/// 返回插入的字节数（0 = 什么都没插，比如只读或剪贴板为空）。
/// 注意不用 edit_insert —— 它会再走一遍"有选区就先删"的逻辑，
/// 而那时光标已经挪到删除点上、选区也已塌陷，等于白算一遍（而且删的是同一段）。
size_t edit_paste(alg_widget widget, EditBoxState* state, std::string_view text) {
    std::string pasted = clipboard_get(widget);
    if (pasted.empty()) return 0;

    size_t lo = 0, hi = 0;
    edit_range(text, state->caret_bytes, state->anchor_bytes, lo, hi);
    const bool multiline = style_flag(widget, ALGUI_STYLE_MULTILINE) != 0;
    std::string cleaned;
    for (size_t i = 0; i < pasted.size();) {
        const size_t next = next_codepoint(pasted, i);
        const uint32_t cp = decode_codepoint(pasted, i);
        if (!multiline && (cp == '\r' || cp == '\n')) break;
        if (cp == '\r') {
            cleaned.push_back('\n');
            if (next < pasted.size() && pasted[next] == '\n') i = next + 1;
            else i = next;
            continue;
        }
        if (cp == '\n') {
            if (multiline) cleaned.push_back('\n');
        } else if ((multiline && cp == '\t') || (cp >= 0x20u && cp != 0x7Fu)) {
            cleaned.append(pasted, i, next - i);
        }
        i = next;
    }
    if (cleaned.empty()) return 0;
    edit_limit_insertion(widget, text, lo, hi, cleaned);
    if (cleaned.empty()) return 0;

    std::string next_text(text);
    next_text.erase(lo, hi - lo);
    next_text.insert(lo, cleaned);
    // 撤销时恢复被替换区间的原文。
    edit_undo_record(widget, state, static_cast<int32_t>(lo),
                     std::string_view(text).substr(lo, hi - lo), cleaned);
    const bool changed = text.substr(lo, hi - lo) != cleaned;
    alg_widget_set_text(widget, next_text.c_str());
    state->caret_bytes = static_cast<int32_t>(lo + cleaned.size());
    state->anchor_bytes = state->caret_bytes;    // 粘完选区塌陷到插入点之后
    ++state->edits;
    edit_complete_change(widget, state, changed);
    return cleaned.size();
}

/// 删除选区并将光标移至删除点。返回是否删除了文本。
bool edit_delete_selection(alg_widget widget, EditBoxState* state, std::string& text) {
    size_t lo = 0, hi = 0;
    edit_range(text, state->caret_bytes, state->anchor_bytes, lo, hi);
    if (lo == hi) return false;
    // 撤销记录：纯删除（after 为空）。连续退格/Delete 会按位置相邻合并成一条。
    edit_undo_record(widget, state, static_cast<int32_t>(lo),
                     std::string_view(text).substr(lo, hi - lo), std::string_view{});
    text.erase(lo, hi - lo);
    state->caret_bytes = static_cast<int32_t>(lo);
    state->anchor_bytes = state->caret_bytes;
    alg_widget_set_text(widget, text.c_str());
    ++state->edits;
    edit_complete_change(widget, state, true);
    return true;
}

/// 输入普通字符时提交组字。
void edit_clear_preedit(alg_widget widget, EditBoxState* state);

int32_t edit_insert(alg_widget widget, EditBoxState* state, const char* utf8) {
    if (utf8 == nullptr || utf8[0] == '\0') return 0;
    if (style_flag(widget, ALGUI_STYLE_READONLY)) return 1;   // 认领但不动：字符不该跑到别处
    const bool multiline = style_flag(widget, ALGUI_STYLE_MULTILINE) != 0;
    // 数字模式只接受 ASCII 数字。
    const bool digits_only =
        alg_widget_style_number(widget, ALGUI_STYLE_EDIT_DIGITS_ONLY, 0.0f, ALG_STYLE_ANY_STATE) !=
        0.0f;

    // 单行模式过滤控制字符。
    const std::string_view incoming(utf8);
    std::string insert;
    for (size_t i = 0; i < incoming.size();) {
        const size_t next = next_codepoint(incoming, i);
        const uint32_t cp = decode_codepoint(incoming, i);
        if (cp == '\r') {
            // 将 CRLF 和独立的 CR 都规范为 LF。
            if (multiline) insert.push_back('\n');
            if (next < incoming.size() && incoming[next] == '\n') i = next + 1;
            else i = next;
            continue;
        }
        if (cp == '\n') {
            if (multiline) insert.push_back('\n');
        } else if (cp == '\t') {
            // 只有多行模式保留制表符。
            if (multiline) insert.push_back('\t');
        } else if (cp >= 0x20u && cp != 0x7Fu) {
            // 数字模式只接受 ASCII 数字。
            if (digits_only && (cp < '0' || cp > '9')) {
                i = next;
                continue;
            }
            insert.append(incoming.substr(i, next - i));
        }
        i = next;
    }
    if (insert.empty()) return 1;

    // 有一批字符进来了：组字结束（提交就是"那段未提交的变成已提交"）。
    // 放在这里而不是只靠 ALG_WE_IME_CANCEL：Win32 的提交是 WM_IME_CHAR→WM_CHAR
    // （晚于 WM_IME_COMPOSITION），中间隔着几帧，组字串会与刚插入的字重叠显示。
    edit_clear_preedit(widget, state);

    std::string text = widget_text(widget);
    size_t lo = 0, hi = 0;
    edit_range(text, state->caret_bytes, state->anchor_bytes, lo, hi);

    edit_limit_insertion(widget, text, lo, hi, insert);
    if (insert.empty()) return 1;

    // 替换选区只更新一次文档。
    std::string merged = text.substr(0, lo) + insert + text.substr(hi);
    const int32_t caret_clusters = clusters_before(merged, lo + insert.size());
    // 写入前保存被替换区间的偏移和内容，替换选区只产生一条撤销记录。
    edit_undo_record(widget, state, static_cast<int32_t>(lo),
                     std::string_view(text).substr(lo, hi - lo), insert);
    alg_widget_set_text(widget, merged.c_str());
    state->caret_bytes = static_cast<int32_t>(bytes_of_cluster(merged, caret_clusters));
    state->anchor_bytes = state->caret_bytes;   // 插完选区塌陷
    // 打字不是"上下键行程"：目标列作废（否则"↓ 到短行再打字，再 ↓"会跳到旧列）
    state->goal_x = -1.0f;
    state->goal_caret = -1;
    // 在折行边界输入后，光标停在上一行末尾。
    state->caret_affinity = 0;
    ++state->edits;
    edit_complete_change(widget, state, std::string_view(text).substr(lo, hi - lo) != insert);
    return 1;
}

// 视觉行导航。Home 和 End 定位行首、行末，按住 Ctrl 时定位整篇文本的首尾。

/// 某个"该行内的相对 x"对应的簇边界（吸附到最近的边界）。
///
/// 行表和返回值用原文字节坐标。掩码与原文按簇一一对应，宽度表按簇号读取。
/// 候选是含行尾在内的 n+1 个边界，保证竖向移动能落在短行末尾。
size_t edit_cluster_at_rel_x(const EditClusters& clusters, const std::vector<float>& widths,
                             int32_t row_start, int32_t row_end, float rel_x) {
    if (row_end <= row_start) return static_cast<size_t>(row_start);
    const int32_t base_c = clusters.before(static_cast<size_t>(row_start));
    // 行尾是开区间端点。查找最近边界时也要比较这个端点。
    const int32_t end_c = clusters.before(static_cast<size_t>(row_end));
    if (base_c >= end_c || base_c >= static_cast<int32_t>(widths.size())) {
        return static_cast<size_t>(row_end);
    }
    const float origin = widths[static_cast<size_t>(base_c)];
    const int32_t last = end_c < static_cast<int32_t>(widths.size()) ? end_c
                                                                    : static_cast<int32_t>(widths.size()) - 1;
    float best_d = -1.0f;
    size_t best = static_cast<size_t>(row_start);
    for (int32_t c = base_c; c <= last; ++c) {
        const float x = widths[static_cast<size_t>(c)] - origin;   // 行内相对 x
        const float d = x >= rel_x ? x - rel_x : rel_x - x;
        if (best_d < 0.0f || d < best_d) {
            best_d = d;
            // c 是簇号；要返回的是真文本上的字节偏移
            best = (c >= end_c) ? static_cast<size_t>(row_end) : clusters.byte(c);
        }
    }
    return best;
}

/// 光标当前的"行内相对 x"（相对该视觉行的行首，可为 0 = 贴行首）。
///
/// caret 和行首都要通过原文的簇号查显示串宽度，密码模式下两者字节偏移不同。
float edit_caret_rel_x(EditBoxState* state, const std::vector<float>& widths, size_t caret) {
    const int32_t line = edit_caret_line(state, static_cast<int32_t>(caret));
    const int32_t first = state->text_clusters.before(static_cast<size_t>(state->lines[line].start));
    const int32_t at = state->text_clusters.before(caret);
    return widths[static_cast<size_t>(at)] - widths[static_cast<size_t>(first)];
}

/// 垂直移动 delta 个视觉行，按 goal_x 吸附到目标行的最近簇边界。
/// 返回新的光标偏移。
size_t edit_move_vertical(EditBoxState* state,
                          const std::vector<float>& widths, size_t caret, int32_t delta) {
    // 软折行边界处按当前插入符的归属定位。
    const int32_t line = edit_caret_line(state, static_cast<int32_t>(caret));
    int32_t target = line + delta;
    if (target < 0) target = 0;
    if (target >= state->line_count) target = state->line_count - 1;
    // 连续上下移动时沿用最初的目标列。
    if (state->goal_x < 0.0f || state->goal_caret != static_cast<int32_t>(caret)) {
        state->goal_x = edit_caret_rel_x(state, widths, caret);   // 记下当前列
        state->goal_caret = static_cast<int32_t>(caret);
    }
    // 到首行或末行后不再越界。
    if (target == line) return caret;
    const size_t moved = edit_cluster_at_rel_x(state->text_clusters, widths, state->lines[target].start,
                                               state->lines[target].end, state->goal_x);
    // 目标列跟着新的光标走：下一次垂直移动仍然属于同一次上下键行程
    state->goal_caret = static_cast<int32_t>(moved);
    return moved;
}

/// Ctrl+Home / Ctrl+End 之外的 Home/End：多行下是本视觉行的行首/行尾；
/// 单行下退化成整串首/尾（单行只有一行，两者等价）。
size_t edit_line_boundary(alg_widget widget, EditBoxState* state, std::string_view text,
                          std::string_view display, size_t caret, bool end) {
    edit_layout(widget, state, text, display);
    const EditLine& row = state->lines[edit_caret_line(state, static_cast<int32_t>(caret))];
    return static_cast<size_t>(end ? row.end : row.start);
}

// 输入法组字状态。

/// 缓存组字文本，截断和光标定位都以字符簇为单位。
void edit_set_preedit(alg_widget widget, EditBoxState* state, const char* text_utf8,
                      int32_t caret_bytes, int32_t flags) {
    const std::string_view in(text_utf8 != nullptr ? text_utf8 : "");
    size_t n = 0;
    while (n < in.size()) {
        const size_t next = cluster_next(in, n);
        if (next > static_cast<size_t>(kEditPreeditCap)) break;   // 再加一个簇就超上限
        n = next;
    }
    std::memcpy(state->preedit, in.data(), n);
    state->preedit[n] = '\0';
    // 某些输入法在组字串删空时只发送空串。
    if (n == 0) {
        edit_clear_preedit(widget, state);
        return;
    }
    state->preedit_len = static_cast<int32_t>(n);
    const int32_t clamped =
        caret_bytes < 0 ? 0 : (caret_bytes > static_cast<int32_t>(n) ? static_cast<int32_t>(n)
                                                                    : caret_bytes);
    state->preedit_caret =
        static_cast<int32_t>(clamp_caret(std::string_view(state->preedit, n),
                                        static_cast<size_t>(clamped)));
    state->preedit_active = 1;
    state->preedit_system_drawn = (flags & ALG_IME_SYSTEM_DRAWN) != 0 ? 1 : 0;
    edit_touch(widget, state);
}

/// 清组字状态（幂等：本来就没在组字时不重绘，免得每次 ENDCOMPOSITION 都白刷一帧）
void edit_clear_preedit(alg_widget widget, EditBoxState* state) {
    if (state->preedit_active == 0 && state->preedit_len == 0) return;
    state->preedit_active = 0;
    state->preedit_system_drawn = 0;
    state->preedit_len = 0;
    state->preedit_caret = 0;
    state->preedit[0] = '\0';
    edit_touch(widget, state);
}

/// 组字期间按退格：删掉串内光标前的一个簇（返回 1 = 认领）。
/// 删空了就等于"组字结束"（与各输入法的行为一致）。
int32_t edit_preedit_backspace(alg_widget widget, EditBoxState* state) {
    if (state->preedit_active == 0) return 0;
    if (state->preedit_caret <= 0) return 1;      // 处理该键并保留正文
    const std::string_view s(state->preedit, static_cast<size_t>(state->preedit_len));
    const size_t caret = static_cast<size_t>(state->preedit_caret);
    const size_t from = cluster_prev(s, caret);
    std::memmove(state->preedit + from, state->preedit + caret,
                 static_cast<size_t>(state->preedit_len) - caret);
    state->preedit_len -= static_cast<int32_t>(caret - from);
    state->preedit[state->preedit_len] = '\0';
    state->preedit_caret = static_cast<int32_t>(from);
    if (state->preedit_len == 0) {
        state->preedit_active = 0;
        state->preedit_system_drawn = 0;
    }
    edit_touch(widget, state);
    return 1;
}

enum class EditMove { Start, End, Back, Forward, Up, Down, PageUp, PageDown };
void edit_move(alg_widget widget, EditBoxState* state, EditMove how, bool word, bool extend) {
    std::string text = widget_text(widget);
    size_t caret = clamp_caret(text, static_cast<size_t>(state->caret_bytes));
    const bool multiline = style_flag(widget, ALGUI_STYLE_MULTILINE) != 0;
    // 垂直移动要宽度表（吸附目标列）—— 只有真用到那些分支时才量，避免每次左右键都白算。
    const std::string display = edit_display_text(widget, text);
    auto widths_now = [&]() -> const auto& { return edit_layout(widget, state, text, display); };
    // 任何非垂直移动都清掉目标列（标准的 goal-column 语义：只有上下键保留它）
    const bool vertical = (how == EditMove::Up || how == EditMove::Down ||
                           how == EditMove::PageUp || how == EditMove::PageDown);
    // 按移动方向确定折行边界的归属。
    if (!vertical) state->goal_x = -1.0f;
    switch (how) {
        case EditMove::Start:
            // 按住 Ctrl 时 Home 和 End 作用于整篇文本。
            caret = word ? 0 : edit_line_boundary(widget, state, text, display, caret, false);
            break;
        case EditMove::End:
            caret = word ? text.size()
                         : edit_line_boundary(widget, state, text, display, caret, true);
            break;
        case EditMove::Up:
        case EditMove::Down: {
            if (!multiline) break;                       // 单行模式忽略上下键
            const int32_t d = (how == EditMove::Up) ? -1 : 1;
            caret = edit_move_vertical(state, widths_now(), caret, d);
            break;
        }
        case EditMove::PageUp:
        case EditMove::PageDown: {
            if (!multiline) break;
            // 翻页时保留一行作为上下文。
            const alg_rect inner = edit_inner_rect(widget);
            const float lh = edit_line_height(widget);
            int32_t page = 1;
            if (lh > 0.0f) page = static_cast<int32_t>(inner.h / lh) - 1;
            if (page < 1) page = 1;
            const int32_t d = (how == EditMove::PageUp) ? -page : page;
            caret = edit_move_vertical(state, widths_now(), caret, d);
            break;
        }
        case EditMove::Back:
            if (caret == 0) break;
            if (word) {
                caret = word_prev_start(text, caret);
            } else if (edit_selected(widget, state) && !extend) {
                // 没按 Shift 时按 ← ：光标跳到选区左端而不是左移一格（Windows/浏览器都这样，
                // 否则"选了 5 个字再按左"会变成"从左端再往左一格"，选区塌陷后跳一格，很反直觉）
                size_t lo = 0, hi = 0;
                edit_range(text, state->caret_bytes, state->anchor_bytes, lo, hi);
                caret = lo;
            } else {
                caret = cluster_prev(text, caret);
            }
            break;
        case EditMove::Forward:
            if (caret >= text.size()) break;
            if (word) {
                caret = word_next_start(text, caret);
            } else if (edit_selected(widget, state) && !extend) {
                size_t lo = 0, hi = 0;
                edit_range(text, state->caret_bytes, state->anchor_bytes, lo, hi);
                caret = hi;                      // 按 → ：跳到选区右端
            } else {
                caret = cluster_next(text, caret);
            }
            break;
    }
    state->caret_bytes = static_cast<int32_t>(caret);
    if (!extend) state->anchor_bytes = state->caret_bytes;
    // 按移动方向确定折行边界的归属。
    state->caret_affinity = (how == EditMove::Down || how == EditMove::PageDown ||
                             how == EditMove::Start) ? 1 : 0;
    edit_touch(widget, state);
    if (state->caret_change) state->caret_change(widget, state->caret_change_user);
}

int32_t edit_key(alg_widget widget, EditBoxState* state, const alg_widget_event_info* info) {
    // 组字期间优先处理退格和 Esc。
    if (state->preedit_active) {
        if (info->key == ALG_KEY_BACKSPACE) return edit_preedit_backspace(widget, state);
        if (info->key == ALG_KEY_ESCAPE) {
            // 清空控件内的组字状态，同时通知输入法取消组字。
            edit_clear_preedit(widget, state);
            if (alg_window win = alg_widget_window(widget)) alg_window_ime_notify(win, 0);
            return 1;
        }
    }
    const bool readonly = style_flag(widget, ALGUI_STYLE_READONLY) != 0;
    const bool multiline = style_flag(widget, ALGUI_STYLE_MULTILINE) != 0;
    std::string text = widget_text(widget);

    // 通过键盘打开上下文菜单。
    {
        // ALG_KEY_MENU 对应 Alt，VK_APPS 才是菜单键。
        // 只响应 VK_APPS、XK_Menu 或 Shift+F10，避免 AltGr 触发菜单。
        const bool apps_key = (info->key == ALG_KEY_NONE) &&
                              (info->key_code == 0x5D /*VK_APPS*/ || info->key_code == 0xFF67 /*XK_Menu*/) &&
                              info->shift == 0 && info->ctrl == 0 && info->alt == 0;
        const bool shift_f10 = (info->key == ALG_KEY_NONE) && (info->shift != 0) &&
                               info->ctrl == 0 && info->alt == 0 &&
                               (info->key_code == 0x79 /*VK_F10*/ || info->key_code == 0xFFC7 /*XK_F10*/);
        if ((apps_key || shift_f10) && state->context_menu != nullptr) {
            state->context_menu(widget, -1.0f, -1.0f, state->context_user);
            return 1;                       // 认领：别让它继续当普通键走
        }
    }

    // Insert 通过现有原生键码到达，保持平台键码及公共 alg_key 枚举原样。
#if defined(_WIN32)
    const bool insert_key = info->key_code == 0x2D;  // VK_INSERT
#else
    const bool insert_key = info->key_code == 0xFF63 || info->key_code == 0xFF9E;  // X11 Insert
#endif
    if (info->key == ALG_KEY_NONE && insert_key && info->alt == 0 &&
        (info->ctrl != 0) != (info->shift != 0)) {
        if (info->ctrl != 0) edit_copy_selection(widget, state);
        else if (!readonly) edit_paste(widget, state, text);
        return 1;
    }

    switch (info->key) {
        case ALG_KEY_LEFT:
            edit_move(widget, state, EditMove::Back, info->ctrl != 0, info->shift != 0);
            return 1;
        case ALG_KEY_RIGHT:
            edit_move(widget, state, EditMove::Forward, info->ctrl != 0, info->shift != 0);
            return 1;
        case ALG_KEY_HOME:
            // 按住 Ctrl 时移动到文档边界，否则移动到行边界。
            edit_move(widget, state, EditMove::Start, info->ctrl != 0, info->shift != 0);
            return 1;
        case ALG_KEY_END:
            edit_move(widget, state, EditMove::End, info->ctrl != 0, info->shift != 0);
            return 1;
        case ALG_KEY_UP:
            edit_move(widget, state, EditMove::Up, false, info->shift != 0);
            return 1;
        case ALG_KEY_DOWN:
            edit_move(widget, state, EditMove::Down, false, info->shift != 0);
            return 1;
        case ALG_KEY_PAGE_UP:
            edit_move(widget, state, EditMove::PageUp, false, info->shift != 0);
            return 1;
        case ALG_KEY_PAGE_DOWN:
            edit_move(widget, state, EditMove::PageDown, false, info->shift != 0);
            return 1;
        case ALG_KEY_BACKSPACE:
        case ALG_KEY_DELETE: {
            if (readonly) return 1;
            const bool del = info->key == ALG_KEY_DELETE;
            if (del && (info->alt != 0 || (info->ctrl != 0 && info->shift != 0))) return 0;
            // Shift+Delete 在有选区时执行剪切。
            if (del && info->shift != 0 && state->anchor_bytes != state->caret_bytes) {
                algui_edit_box_cut(widget);
                return 1;
            }
            if (edit_delete_selection(widget, state, text)) return 1;
            const size_t caret = clamp_caret(text, static_cast<size_t>(state->caret_bytes));
            size_t from = caret;
            size_t to = caret;
            if (!del || info->shift != 0) {
                if (!del && info->ctrl != 0 && info->alt == 0) {
                    from = word_prev_start(text, caret);
                } else {
                    from = cluster_prev(text, caret);
                }
            } else if (info->ctrl == 0) {
                to = cluster_next(text, caret);
            } else if (multiline) {
                to = edit_line_boundary(widget, state, text, edit_display_text(widget, text), caret, true);
            } else {
                to = text.size();
            }
            if (to <= from) return 1;
            edit_undo_record(widget, state, static_cast<int32_t>(from),
                             std::string_view(text).substr(from, to - from), std::string_view{});
            text.erase(from, to - from);
            state->caret_bytes = static_cast<int32_t>(from);
            state->anchor_bytes = state->caret_bytes;
            alg_widget_set_text(widget, text.c_str());
            ++state->edits;
            edit_complete_change(widget, state, true);
            return 1;
        }
        // 消费空格和回车，避免触发窗口的默认按钮。
        case ALG_KEY_ENTER:
            return multiline ? edit_insert(widget, state, "\n") : 1;
        case ALG_KEY_TAB:
            // 多行模式允许插入制表符。
            if (!multiline) return 0;
            return edit_insert(widget, state, "\t");     // 只读时 edit_insert 自己认领不动
        case ALG_KEY_SPACE:
            return 1;
        // 放行 Escape，由窗口清除焦点。
        default:
            return 0;                       // 含 Tab：放行 → 走焦点导航
    }
}

// 字符输入事件中的控制字符对应编辑快捷键。
int32_t edit_control_char(alg_widget widget, EditBoxState* state,
                          const alg_widget_event_info* info) {
    if (info->ctrl == 0 || info->alt != 0) return 0;
    const unsigned char lead = static_cast<unsigned char>(info->text_utf8[0]);
    // 一次输入可能包含多个码点。只检查首字节即可区分 ASCII 控制字符和多字节输入。
    if (lead >= 0x20u) return 0;
    const bool readonly = style_flag(widget, ALGUI_STYLE_READONLY) != 0;

    switch (lead) {
        case 0x01:                                   // Ctrl+A：全选（只读也能全选，便于复制）
            state->anchor_bytes = 0;
            state->caret_bytes = static_cast<int32_t>(widget_text(widget).size());
            edit_touch(widget, state);
            if (state->caret_change) state->caret_change(widget, state->caret_change_user);
            return 1;

        case 0x03:                                   // Ctrl+C：复制选中（没选区 = 空操作）
            edit_copy_selection(widget, state);
            return 1;

        case 0x18: {                                 // Ctrl+X：剪切 = 复制 + 删掉
            if (readonly) return 1;                  // 只读：认领但不改值（Ctrl+C 仍可用）
            if (!edit_copy_selection(widget, state)) return 1;
            std::string text = widget_text(widget);
            edit_delete_selection(widget, state, text);
            return 1;
        }

        case 0x16: {                                 // Ctrl+V：粘贴
            if (readonly) return 1;
            std::string text = widget_text(widget);
            edit_paste(widget, state, text);
            return 1;
        }

        case 0x1A: {                                 // Ctrl+Z（Ctrl+Shift+Z 同码 → 重做）
            if (info->shift != 0) {
                edit_redo(widget, state);
            } else {
                edit_undo(widget, state);
            }
            return 1;                                // 认领：即使没得撤也不能当普通字符插进去
        }
        case 0x19: {                                 // Ctrl+Y：重做
            edit_redo(widget, state);
            return 1;
        }

        default:
            return 0;                                // 其余控制字符（Ctrl+K 之类）不认领
    }
}

/// 从控件样式读取滚动条宽度和显示策略。
/// 一条约定：布局永远用基准粗细 bar_w，不能用悬停放大后的 thickness()
/// （否则鼠标划过时文字换行会跳一下）。
void vp_style(alg_widget widget, algui::extras::Viewport& vp);

alg_color edit_selection_background(alg_widget widget, int32_t slot, bool focused) {
    if (focused) {
        return alg_widget_style_color(widget, ALGUI_STYLE_SELECTION_COLOR, kEditSelFocused[slot], slot);
    }
    // 未指定失焦色时优先继承普通选区色，再退回内置灰色。
    const auto fallback = alg_widget_style_color(widget, ALGUI_STYLE_SELECTION_COLOR,
                                                  kEditSelBlurred, ALG_STYLE_ANY_STATE);
    return alg_widget_style_color(widget, ALGUI_STYLE_SELECTION_BLURRED_COLOR,
                                  fallback, ALG_STYLE_ANY_STATE);
}

// 按选区边界分段绘制文本。
void edit_draw_row_runs(alg_widget widget, alg_canvas* canvas, std::string_view display,
                        const EditClusters& clusters,
                        const std::vector<float>& widths, int32_t first, int32_t last,
                        int32_t selection_start, int32_t selection_end, float x, float y,
                        float height, alg_color normal, alg_color selected) {
    const size_t from = clusters.byte(first);
    const size_t to = clusters.byte(last);
    std::string_view row = display.substr(from, to - from);
    while (!row.empty() && row.back() == '\r') row.remove_suffix(1);
    const float base = widths[static_cast<size_t>(first)];
    const alg_rect rect{x, y, widths[static_cast<size_t>(last)] - base, height};
    algui_draw_edit_line(canvas, widget, row, rect, normal);

    const int32_t lo = std::max(first, selection_start);
    const int32_t hi = std::min(last, selection_end);
    if (lo >= hi) return;
    const float left = widths[static_cast<size_t>(lo)] - base;
    const float right = widths[static_cast<size_t>(hi)] - base;
    const alg_rect clip{x + left, y, right - left, height};
    // Color the selected span without changing the shape or the origin of the row.
    alg_canvas_push_clip_rect(canvas, &clip);
    algui_draw_edit_line(canvas, widget, row, rect, selected);
    alg_canvas_pop_clip(canvas);
}

void edit_prepare_springs(alg_widget widget, EditBoxState* state, bool search_mode) {
    if (search_mode) {
        const float want_clear = edit_clear_available(widget) ? 1.0f : 0.0f;
        const float want_focus = state->focused ? 1.0f : 0.0f;
        if (state->painted_once == 0) {
            // 首帧按当前预填/预聚焦态一步就位（例如 Ctrl+F 查找框带预填词首帧即显示 × 按钮与聚焦态）
            alg_spring_snap(&state->clear_spring, want_clear);
            alg_spring_snap(&state->focus_spring, want_focus);
        } else {
            // 若在 edit_touch 之外发生程序化预填（target/value 均为 0 而已有内容），直接就位；
            // 交互式键入已由 edit_touch 先行把 target 置 1，走平滑弹性缩放淡入。
            if (want_clear > 0.5f && state->clear_spring.target == 0.0f &&
                state->clear_spring.value == 0.0f) {
                alg_spring_snap(&state->clear_spring, 1.0f);
            } else {
                edit_sync_clear_target(widget, state);
            }
            if (state->focus_spring.target != want_focus) {
                alg_spring_set_target(&state->focus_spring, want_focus);
                alg_widget_request_frame(widget, 16.0f);
            }
        }
    }
    state->painted_once = 1;
}

// One paint pass owns its strings and borrows the current layout until the clip closes.
struct EditPaint {
    alg_widget widget;
    EditBoxState* state;
    alg_canvas* canvas;
    bool search_mode;
    const float shake_dx = clamp_float(state->shake_spring.value, -4.5f, 4.5f);
    const bool has_shake = std::fabs(shake_dx) > 0.01f;
    const float flash_t = clamp_float(state->shake_flash.value, 0.0f, 1.0f);
    const float focus_t = search_mode ? clamp_float(state->focus_spring.value, 0.0f, 1.0f) : 0.0f;
    const int32_t slot = edit_slot(widget);
    const alg_rect body = alg_widget_get_bounds(widget);
    const alg_color bg = alg_widget_style_color(widget, ALG_STYLE_BACKGROUND, kEditBg[slot], slot);
    const alg_color fg = alg_widget_style_color(widget, ALG_STYLE_TEXT_COLOR, kEditFg[slot], slot);
    const alg_color focus_border_col =
        alg_widget_style_color(widget, ALG_STYLE_BORDER_COLOR, kAccent, ALG_STATE_FOCUSED);
    const float radius =
        alg_widget_style_number(widget, ALG_STYLE_BORDER_RADIUS, 0.0f, ALG_STYLE_ANY_STATE);
    const alg_rect inner = edit_inner_rect(widget);
    const float inner_y = body.y + inner.y;
    const float inner_w = inner.w;
    const float inner_h = inner.h;
    const float text_w = style_flag(widget, ALGUI_STYLE_MULTILINE) != 0
        ? std::max(1.0f, inner_w - kEditVScrollGutter) : inner_w;

    const std::string text = widget_text(widget);
    const bool password = style_flag(widget, ALGUI_STYLE_PASSWORD) != 0;
    const bool multiline = style_flag(widget, ALGUI_STYLE_MULTILINE) != 0;
    const char* placeholder =
        alg_widget_style_string(widget, ALGUI_STYLE_PLACEHOLDER, "", ALG_STYLE_ANY_STATE);
    const std::string display = edit_display_text(widget, text);
    const std::vector<float>& widths = edit_layout(widget, state, text, display);
    const size_t caret = state->text_clusters.clamp(static_cast<size_t>(state->caret_bytes));
    const float line_h = edit_line_height(widget);
    const int32_t caret_line = edit_caret_line(state, static_cast<int32_t>(caret));
    const bool has_preedit = (state->preedit_active != 0 && state->preedit_len > 0);
    const bool inline_preedit = (has_preedit && state->preedit_system_drawn == 0);
    const bool show_placeholder =
        !password && text.empty() && !has_preedit && placeholder != nullptr && placeholder[0] != '\0';
    const bool keep_sel_on_blur =
        alg_widget_style_number(widget, ALGUI_STYLE_SELECTION_KEEP_ON_BLUR, 0.0f,
                                ALG_STYLE_ANY_STATE) >= 0.5f;

    int32_t first_line = 0, last_line = 0;
    float caret_x = 0, caret_y = 0;
    size_t sel_lo = 0, sel_hi = 0;
    std::vector<float> preedit_positions{};
    float preedit_width = 0;

    void prepare_rows();
    void background() const;
    void selection() const;
    void text_rows() const;
    float composition() const;
    void draw_caret(float advance) const;
    void scrollbar() const;
    void search_icons() const;
    void draw();
};

void EditPaint::prepare_rows() {
    state->caret_bytes = static_cast<int32_t>(caret);
    const int32_t rows_visible =
        line_h > 0.0f ? static_cast<int32_t>(inner_h / line_h) : 1;
    // Follow only after caret movement. A wheel or thumb move may deliberately hide it.
    if (!multiline) {
        state->scroll_y = 0.0f;
        state->caret_follow = 0;
    } else if (state->caret_follow) {
        if (static_cast<float>(caret_line) < state->scroll_y) {
            state->scroll_y = static_cast<float>(caret_line);
        } else if (rows_visible > 0 &&
                   static_cast<float>(caret_line) >= state->scroll_y + static_cast<float>(rows_visible)) {
            state->scroll_y = static_cast<float>(caret_line - rows_visible + 1);
        }
        const float max_scroll = static_cast<float>(state->line_count - rows_visible);
        if (state->scroll_y > max_scroll) state->scroll_y = max_scroll > 0.0f ? max_scroll : 0.0f;
        if (state->scroll_y < 0.0f) state->scroll_y = 0.0f;
        state->caret_follow = 0;      // 本帧跟随完毕；下次 edit_touch 再置 1
    }

    edit_ensure_caret_visible(widget, state, text, display, widths);
    caret_x = body.x + inner.x +
                          edit_caret_rel_x(state, widths, caret) - state->scroll_x;
    caret_y =
        multiline ? inner_y + (static_cast<float>(caret_line) - state->scroll_y) * line_h
                  : inner_y + (inner_h - line_h) * 0.5f;
    edit_range(text, state->caret_bytes, state->anchor_bytes, sel_lo, sel_hi);
    if (inline_preedit) {
        const std::string_view pre(state->preedit, static_cast<size_t>(state->preedit_len));
        preedit_positions = edit_shape_line(widget, pre);
        preedit_width = preedit_positions.back();
    }

    // Include partially clipped rows and the exact lower edge, as in row hit testing.
    if (multiline && line_h > 0) {
        first_line = std::max(0, static_cast<int32_t>(state->scroll_y) - 1);
        const float bottom = std::min(static_cast<float>(state->line_count), state->scroll_y + inner_h / line_h);
        last_line = std::min(state->line_count, static_cast<int32_t>(bottom) + 1);
    } else {
        first_line = multiline ? 0 : caret_line;
        last_line = multiline ? state->line_count : std::min(state->line_count, first_line + 1);
    }
}

void EditPaint::background() const {
    alg_color border =
        alg_widget_style_color(widget, ALG_STYLE_BORDER_COLOR, kEditBorder[slot], slot);
    const float border_w =
        alg_widget_style_number(widget, ALG_STYLE_BORDER_WIDTH, 1.0f, ALG_STYLE_ANY_STATE);

    if (search_mode && slot != ALG_STATE_DISABLED) {
        const int32_t base_slot = (slot == ALG_STATE_HOVER) ? ALG_STATE_HOVER : ALG_STATE_NORMAL;
        const alg_color base_border =
            alg_widget_style_color(widget, ALG_STYLE_BORDER_COLOR, kEditBorder[base_slot], base_slot);
        border = blend_color(base_border, focus_border_col, focus_t);
    }

    constexpr alg_color kShakeCrimson{235, 82, 98, 255};
    if (flash_t > 0.01f) {
        border = blend_color(border, kShakeCrimson, flash_t * 0.92f);
    }

    // 先绘制外环和错误指示，再用底板覆盖内侧。
    if ((search_mode && focus_t > 0.01f) || flash_t > 0.01f) {
        const alg_rect halo{body.x - 1.0f, body.y - 1.0f, body.w + 2.0f, body.h + 2.0f};
        const float halo_r = radius > 0.0f ? (radius + 1.0f) : 2.0f;
        if (search_mode && focus_t > 0.01f && flash_t < 0.95f) {
            const float a_mul = focus_t * (1.0f - flash_t * 0.8f);
            const alg_color halo_col{
                focus_border_col.r, focus_border_col.g, focus_border_col.b,
                static_cast<uint8_t>(56.0f * a_mul + 0.5f)};
            if (halo_col.a > 0) {
                alg_canvas_stroke_round_rect(canvas, &halo, halo_r, halo_col, 2.2f);
            }
        }
        if (flash_t > 0.01f) {
            const alg_color red_halo{
                kShakeCrimson.r, kShakeCrimson.g, kShakeCrimson.b,
                static_cast<uint8_t>(74.0f * flash_t + 0.5f)};
            if (red_halo.a > 0) {
                alg_canvas_stroke_round_rect(canvas, &halo, halo_r, red_halo, 2.4f);
            }
        }
    }

    if (radius > 0.0f) {
        alg_canvas_fill_round_rect(canvas, &body, radius, bg);
        if (border_w > 0.0f && border.a > 0) {
            alg_canvas_stroke_round_rect(canvas, &body, radius, border, border_w);
        }
    } else {
        alg_canvas_fill_rect(canvas, &body, bg);
        if (border_w > 0.0f && border.a > 0) {
            // 描边以路径为中心，向内缩进半个线宽以保持边框在控件内。
            const float inset = border_w * 0.5f;
            const alg_rect frame{body.x + inset, body.y + inset,
                                 body.w - border_w, body.h - border_w};
            if (frame.w > 0.0f && frame.h > 0.0f) {
                alg_canvas_stroke_rect(canvas, &frame, border, border_w);
            } else {
                alg_canvas_fill_rect(canvas, &body, border);
            }
        }
    }
}

void EditPaint::selection() const {
    if (sel_lo != sel_hi && !show_placeholder && (state->focused || keep_sel_on_blur)) {
        const alg_color sel = edit_selection_background(widget, slot, state->focused != 0);
        if (sel.a > 0) {
            const int32_t lo_line = edit_line_of(state, static_cast<int32_t>(sel_lo));
            const int32_t hi_line = edit_line_of(state, static_cast<int32_t>(sel_hi));
            for (int32_t li = lo_line; li <= hi_line && li < state->line_count; ++li) {
                const float row_y = multiline
                                        ? inner_y + (static_cast<float>(li) - state->scroll_y) * line_h
                                        : inner_y;
                const float row_h = multiline ? line_h : inner_h;
                // 这一行上被选中的区间 [a, b)：首行从 sel_lo 起、末行到 sel_hi 止、中间整行
                const int32_t row_start = state->lines[li].start;
                const int32_t row_end = state->lines[li].end;
                const int32_t a = (static_cast<int32_t>(sel_lo) > row_start)
                                      ? static_cast<int32_t>(sel_lo)
                                      : row_start;
                const int32_t b = (static_cast<int32_t>(sel_hi) < row_end)
                                      ? static_cast<int32_t>(sel_hi)
                                      : row_end;
                const float origin = widths[static_cast<size_t>(state->text_clusters.before(
                    static_cast<size_t>(row_start)))];
                const float origin_x = body.x + inner.x;
                const float x0 = origin_x + widths[static_cast<size_t>(state->text_clusters.before(
                                     static_cast<size_t>(a)))] - origin - state->scroll_x;
                float x1 = origin_x + widths[static_cast<size_t>(state->text_clusters.before(
                                      static_cast<size_t>(b)))] - origin - state->scroll_x;
                if (b == row_end && li < hi_line) x1 += line_h * 0.5f;
                if (x1 > x0) {
                    const alg_rect sel_rect{x0, row_y, x1 - x0, row_h};
                    alg_canvas_fill_rect(canvas, &sel_rect, sel);
                }
            }
        }
    }
}

void EditPaint::text_rows() const {
    const char* drawing = show_placeholder ? placeholder : display.c_str();
    if (show_placeholder) {
        const alg_color color =
            alg_widget_style_color(widget, ALGUI_STYLE_PLACEHOLDER_COLOR, kPlaceholderFg, slot);
        if (multiline) {
            const bool wrap = style_flag(widget, ALGUI_STYLE_WORD_WRAP) != 0;
            const std::string_view ph(drawing);
            EditClusters ph_clusters;
            std::vector<float> ph_widths;
            if (wrap) {
                ph_clusters.build(ph);
                ph_widths.reserve(ph_clusters.offsets.size());
                const float pad = inner.x;
                size_t s0 = 0;
                for (;;) {
                    const size_t nl = ph.find('\n', s0);
                    const auto seg = edit_shape_line(widget, ph.substr(s0, nl - s0));
                    for (float x : seg) ph_widths.push_back(pad + x);
                    if (nl == std::string_view::npos) break;
                    s0 = nl + 1;
                }
            }
            const int32_t total = static_cast<int32_t>(ph.size());
            int32_t hard_start = 0;
            float row_y = inner_y;
            const alg_rect clip_r{body.x + inner.x, inner_y, text_w, inner_h};
            alg_canvas_push_clip_rect(canvas, &clip_r);
            for (;;) {
                int32_t hard_end = hard_start;
                while (hard_end < total && ph[static_cast<size_t>(hard_end)] != '\n') ++hard_end;
                const bool has_nl = hard_end < total;
                int32_t row_start = hard_start;
                for (;;) {
                    const int32_t row_end = wrap
                        ? edit_wrap_row(ph, ph_clusters, ph_widths, row_start, text_w, hard_end)
                        : hard_end;
                    if (row_y >= inner_y + inner_h) break;
                    if (row_end > row_start) {
                        const std::string line(ph.substr(static_cast<size_t>(row_start),
                                                         static_cast<size_t>(row_end - row_start)));
                        const alg_rect lr{body.x + inner.x, row_y, text_w, line_h};
                        alg_canvas_draw_text(canvas, widget, line.c_str(), &lr, color,
                                             ALG_ALIGN_LEFT, ALG_VALIGN_TOP);
                    }
                    row_y += line_h;
                    if (row_end >= hard_end) break;
                    row_start = row_end;
                }
                if (!has_nl || row_y >= inner_y + inner_h) break;
                hard_start = hard_end + 1;
            }
            alg_canvas_pop_clip(canvas);
        } else {
            const float hint_y = body.y + 1.0f;
            const float hint_h = std::max(1.0f, body.h - 2.0f);
            const alg_rect hint{body.x + inner.x, hint_y, inner_w, hint_h};
            alg_canvas_draw_text(canvas, widget, drawing, &hint, color, ALG_ALIGN_LEFT,
                                 ALG_VALIGN_MIDDLE);
        }
    } else if (drawing[0] != '\0') {
        const alg_color color = fg;
        const alg_color sel_text =
            state->focused
                ? alg_widget_style_color(widget, ALGUI_STYLE_SELECTION_TEXT_COLOR, color, slot)
                : alg_widget_style_color(
                      widget, ALGUI_STYLE_SELECTION_BLURRED_TEXT_COLOR,
                      alg_widget_style_color(widget, ALGUI_STYLE_SELECTION_TEXT_COLOR, color, slot),
                      ALG_STYLE_ANY_STATE);
        const bool repaint_sel =
            sel_lo != sel_hi && (state->focused || keep_sel_on_blur) &&
            (sel_text.r != color.r || sel_text.g != color.g || sel_text.b != color.b ||
             sel_text.a != color.a);
        const float origin_x = body.x + inner.x - state->scroll_x;
        // 选区边界换算成簇号一次（display 与真文本的字节空间不同 ⇒ 不能用字节）：
        // sel_lo / sel_hi 是真文本的字节偏移，widths / display 是显示串的簇。
        const int32_t sel_c0 = state->text_clusters.before(sel_lo);
        const int32_t sel_c1 = state->text_clusters.before(sel_hi);
        for (int32_t li = first_line; li < last_line; ++li) {
            const int32_t row_start = state->lines[li].start;
            const int32_t row_end = state->lines[li].end;
            if (row_end <= row_start) continue;                  // 空行：没有要画的字形
            const float row_y =
                multiline ? inner_y + (static_cast<float>(li) - state->scroll_y) * line_h
                          : inner_y;
            const float row_h = multiline ? line_h : inner_h;
            // 跳过视口外的行。
            if (multiline && (row_y + line_h < inner_y || row_y > inner_y + inner_h)) continue;
            // 每段文字只绘制一次，避免重复叠色。
            const int32_t row_c0 = state->text_clusters.before(row_start);
            const int32_t row_c1 = state->text_clusters.before(row_end);
            const alg_color sel_draw = repaint_sel ? sel_text : color;
            const int32_t sel_end_c = repaint_sel ? sel_c1 : sel_c0;
            if (inline_preedit && preedit_width > 0.0f && li == caret_line) {
                const int32_t cc = std::clamp(
                    state->text_clusters.before(caret), row_c0, row_c1);
                if (cc > row_c0) {
                    edit_draw_row_runs(widget, canvas, display, state->display_clusters(),
                                       widths, row_c0, cc, sel_c0,
                                       sel_end_c, origin_x, row_y, row_h, color, sel_draw);
                }
                if (row_c1 > cc) {
                    const float suffix_x =
                        origin_x + (widths[static_cast<size_t>(cc)] - widths[static_cast<size_t>(row_c0)]) +
                        preedit_width;
                    edit_draw_row_runs(widget, canvas, display, state->display_clusters(),
                                       widths, cc, row_c1, sel_c0,
                                       sel_end_c, suffix_x, row_y, row_h, color, sel_draw);
                }
            } else {
                edit_draw_row_runs(widget, canvas, display, state->display_clusters(),
                                   widths, row_c0, row_c1, sel_c0,
                                   sel_end_c, origin_x, row_y, row_h, color, sel_draw);
            }
        }
    }
}

float EditPaint::composition() const {
    float preedit_advance = 0.0f;      // 文本光标 → 组字串内光标 的像素宽
    if (inline_preedit) {
        const std::string_view pre(state->preedit, static_cast<size_t>(state->preedit_len));
        const alg_rect pre_rect{caret_x, caret_y, preedit_width, line_h};
        algui_draw_edit_line(canvas, widget, pre, pre_rect, fg);
        const alg_rect underline{caret_x, caret_y + line_h - 1.0f, preedit_width, 1.0f};
        alg_canvas_fill_rect(canvas, &underline, fg);
        const int32_t at = clusters_before(pre, static_cast<size_t>(state->preedit_caret));
        preedit_advance = preedit_positions[static_cast<size_t>(at)];
    }
    return preedit_advance;
}

void EditPaint::draw_caret(float preedit_advance) const {
    const bool win_active = alg_window_is_active(alg_widget_window(widget)) != 0;
    if (state->focused && win_active && state->caret_on && sel_lo == sel_hi) {
        const alg_color caret_color =
            alg_widget_style_color(widget, ALGUI_STYLE_CARET_COLOR, fg, slot);
        const alg_rect caret_rect{caret_x + preedit_advance, caret_y, 1.5f, line_h};
        alg_canvas_fill_rect(canvas, &caret_rect, caret_color);
    }
}

void EditPaint::scrollbar() const {
    if (multiline) {
        const float content_h = static_cast<float>(state->line_count) * line_h;
        vp_style(widget, state->vp);
        state->vp.set_view(inner_w, inner_h);
        state->vp.set_content(inner_w, content_h);
        state->vp.y = state->scroll_y * line_h;
        state->vp.clamp();
        if (state->vp.needs_v()) {
            // 将控件内的滚动条坐标转换为窗口坐标。
            const alg_rect bar_body{body.x + inner.x, body.y + inner.y, inner_w, inner_h};
            alg_color bar = alg_widget_style_color(widget, ALGUI_STYLE_SCROLLBAR_COLOR,
                                                   kEditScrollBar, ALG_STYLE_ANY_STATE);
            if (state->vp.hot) {
                bar = blend_color(bar, alg_color{255, 255, 255, 255}, 0.20f);
            }
            state->vp.paint_bar(canvas, true, bar_body, bar);
        }
    }
}

void EditPaint::search_icons() const {
    {
        const alg_color muted_icon =
            alg_widget_style_color(widget, ALGUI_STYLE_PLACEHOLDER_COLOR, kPlaceholderFg, slot);
        const alg_color icon_col = (slot == ALG_STATE_DISABLED)
                                       ? muted_icon
                                       : blend_color(muted_icon, focus_border_col, focus_t);
        const float pad_x = edit_pad_x(widget);
        const float r = clamp_float(body.h * 0.19f, 3.6f, 5.0f);
        const float lx = body.x + pad_x + r + 0.8f;
        const float ly = body.y + body.h * 0.5f - 0.8f - 0.5f * focus_t;
        const float k = 0.55228475f * r;
        const float diag = 0.70710678f;
        const float handle_len = r * 0.88f;

        algui::PathBuilder glass;
        glass.move_to(lx + r, ly)
            .cubic_to(lx + r, ly + k, lx + k, ly + r, lx, ly + r)
            .cubic_to(lx - k, ly + r, lx - r, ly + k, lx - r, ly)
            .cubic_to(lx - r, ly - k, lx - k, ly - r, lx, ly - r)
            .cubic_to(lx + k, ly - r, lx + r, ly - k, lx + r, ly)
            .close()
            .move_to(lx + r * diag, ly + r * diag)
            .line_to(lx + (r + handle_len) * diag, ly + (r + handle_len) * diag);

        alg_path_stroke_desc sd{};
        sd.struct_size = sizeof(sd);
        sd.width = 1.45f;
        sd.cap = ALG_CAP_ROUND;
        sd.join = ALG_JOIN_ROUND;
        glass.stroke(canvas, icon_col, &sd);
    }

    // 2) 右侧圆形 × 清除按钮（非空时弹性 0.6 -> 1.0 缩放淡入，悬停高亮）
    const float clear_v = state->clear_spring.value;
    if (clear_v > 0.02f) {
        const float alpha = clamp_float(clear_v, 0.0f, 1.0f);
        const float scale = clamp_float(0.6f + 0.4f * clear_v, 0.5f, 1.15f);
        const alg_rect cb_local = edit_clear_button_rect(widget);
        const alg_rect cb{body.x + cb_local.x, body.y + cb_local.y, cb_local.w, cb_local.h};
        const float cx = cb.x + cb.w * 0.5f;
        const float cy = cb.y + cb.h * 0.5f;

        const bool dark_bg = algui::extras::is_dark_surface(bg);
        const float tint_t = state->clear_pressed != 0
                                 ? (dark_bg ? 0.14f : 0.18f)
                                 : (state->clear_hovered != 0
                                        ? (dark_bg ? 0.22f : 0.14f)
                                        : (dark_bg ? 0.11f : 0.08f));
        const alg_color pill_base = blend_color(
            bg, dark_bg ? alg_color{255, 255, 255, 255} : alg_color{0, 0, 0, 255}, tint_t);
        const alg_color pill_col{
            pill_base.r, pill_base.g, pill_base.b,
            static_cast<uint8_t>(static_cast<float>(pill_base.a) * alpha + 0.5f)};

        const alg_color x_base = (state->clear_hovered != 0 || state->clear_pressed != 0)
                                     ? fg
                                     : blend_color(fg, bg, 0.32f);
        const alg_color x_col{
            x_base.r, x_base.g, x_base.b,
            static_cast<uint8_t>(static_cast<float>(x_base.a) * alpha + 0.5f)};

        alg_canvas_push_scale(canvas, scale, scale, cx, cy);
        alg_canvas_fill_ellipse(canvas, &cb, pill_col);

        const float arm = cb.w * 0.21f;
        algui::PathBuilder cross;
        cross.move_to(cx - arm, cy - arm)
            .line_to(cx + arm, cy + arm)
            .move_to(cx + arm, cy - arm)
            .line_to(cx - arm, cy + arm);
        alg_path_stroke_desc xsd{};
        xsd.struct_size = sizeof(xsd);
        xsd.width = 1.4f;
        xsd.cap = ALG_CAP_ROUND;
        xsd.join = ALG_JOIN_ROUND;
        cross.stroke(canvas, x_col, &xsd);
        alg_canvas_pop_scale(canvas);
    }
}

void EditPaint::draw() {
    prepare_rows();
    if (has_shake) alg_canvas_push_translation(canvas, shake_dx, 0.0f);
    background();
    alg_canvas_push_clip_round_rect(canvas, &body, radius);
    if (search_mode) {
        // 搜索框在放大镜和清除按钮之间裁剪文本、选区和光标。
        const alg_rect text_clip{body.x + inner.x - 1.0f, body.y + 1.0f,
                                 std::max(1.0f, inner_w + 2.0f), std::max(1.0f, body.h - 2.0f)};
        alg_canvas_push_clip_rect(canvas, &text_clip);
    }
    if (multiline) {
        // 文字、选区、光标都裁在滚动条沟槽左侧，避免压到滑块条。
        const alg_rect text_clip{body.x + inner.x, inner_y, text_w, inner_h};
        alg_canvas_push_clip_rect(canvas, &text_clip);
    }
    selection();
    text_rows();
    draw_caret(composition());
    if (multiline) alg_canvas_pop_clip(canvas);
    scrollbar();
    if (search_mode) {
        alg_canvas_pop_clip(canvas);
        search_icons();
    }
    alg_canvas_pop_clip(canvas);
    if (has_shake) alg_canvas_pop_translation(canvas);
}

int32_t edit_paint(alg_widget widget, EditBoxState* state, alg_canvas* canvas) {
    if (!canvas) return 0;
    const bool search_mode = edit_is_search_mode(widget);
    edit_prepare_springs(widget, state, search_mode);
    EditPaint{widget, state, canvas, search_mode}.draw();
    return 1;
}

/// 视口 ← 滚动真值（每次动条之前调一次）。scroll_y 是唯一的真值，vp 只是它的像 ——
/// 每次从 scroll_y 换算 vp.y，避免维护两份滚动状态。
void edit_bar_sync(alg_widget widget, EditBoxState* state, const alg_rect& inner) {
    const float lh = edit_line_height(widget);
    vp_style(widget, state->vp);
    state->vp.set_view(inner.w, inner.h);
    state->vp.set_content(inner.w, static_cast<float>(state->line_count) * lh);
    state->vp.y = state->scroll_y * lh;
    state->vp.clamp();
}

/// 视口 → 滚动真值（拖条 / 翻页 / 箭头之后写回；夹在 [0, line_count - rows_visible]）。
void edit_bar_to_scroll(alg_widget widget, EditBoxState* state) {
    const float lh = edit_line_height(widget);
    if (lh <= 0.0f) return;
    int32_t line = static_cast<int32_t>(state->vp.y / lh + 0.5f);
    const alg_rect inner = edit_inner_rect(widget);
    const int32_t rows = static_cast<int32_t>(inner.h / lh);
    const int32_t max_line = state->line_count - (rows > 0 ? rows : 1);
    if (line < 0 || max_line < 0) line = 0;
    else if (line > max_line) line = max_line;
    if (static_cast<float>(line) != state->scroll_y) {
        state->scroll_y = static_cast<float>(line);
        alg_widget_invalidate(widget);
    }
}

/// 视口 → 滚动真值（触屏平移/惯性滚动保留小数行偏移，确保低速慢滑逐像素平滑）。
void edit_pan_to_scroll(alg_widget widget, EditBoxState* state) {
    const float lh = edit_line_height(widget);
    if (lh <= 0.0f) return;
    const float max_scroll = state->vp.max_y() / lh;
    float next = state->vp.y / lh;
    if (next < 0.0f || max_scroll <= 0.0f) next = 0.0f;
    else if (next > max_scroll) next = max_scroll;
    state->caret_follow = 0;
    if (next != state->scroll_y) {
        state->scroll_y = next;
        alg_widget_invalidate(widget);
    }
}

// 滚动条命中优先于文本选择。
int32_t edit_bar_press(alg_widget widget, EditBoxState* state, float x, float y) {
    if (style_flag(widget, ALGUI_STYLE_MULTILINE) == 0) return 0;
    const alg_rect inner = edit_inner_rect(widget);
    edit_bar_sync(widget, state, inner);
    if (!state->vp.needs_v()) return 0;
    alg_rect thumb{};
    const int32_t hit = state->vp.hit_bar(true, inner, x, y, &thumb);
    if (hit == algui::extras::kVpHitThumb) {
        state->vp.begin_drag(1, y);
        return 1;
    }
    if (hit == algui::extras::kVpHitTrack) {
        state->vp.press_track(true, y > thumb.y ? 1 : -1);
        edit_bar_to_scroll(widget, state);
        return 1;
    }
    if (hit == algui::extras::kVpHitArrowBack || hit == algui::extras::kVpHitArrowFwd) {
        state->vp.press_arrow(true, hit == algui::extras::kVpHitArrowFwd ? 1 : -1);
        state->vp.set_hot(true);
        state->vp.poke();
        edit_bar_to_scroll(widget, state);
        alg_widget_request_frame(widget, 8.0f);   // 箭头的"按住重复"靠帧时钟（不新开定时器）
        return 1;
    }
    return 0;
}

int32_t ALG_CALL edit_box_proc(alg_widget self, int32_t event,
                               const alg_widget_event_info* info, void* /*user*/) {
    auto* state = static_cast<EditBoxState*>(alg_widget_user_data(self));
    if (state == nullptr) return 0;

    if (info != nullptr && event != ALG_WE_INIT && event != ALG_WE_DESTROY &&
        state->magic == kEditMagic) {
        if (style_flag(self, ALGUI_STYLE_MULTILINE) != 0) {
            if (event == ALG_WE_PAN_BEGIN || event == ALG_WE_PAN_UPDATE || event == ALG_WE_PAN_END) {
                edit_layout(self, state, widget_text_view(self));
            }
            edit_bar_sync(self, state, edit_inner_rect(self));
            state->motion.observe(self, state->vp, event, *info);
        } else if (event == ALG_WE_PAN_BEGIN || event == ALG_WE_PAN_CANCEL || event == ALG_WE_PAN_END) {
            state->motion.cancel();
        }
    }

    switch (event) {
        case ALG_WE_INIT:
            // 在内核清零的裸内存上 placement new，由 ALG_WE_DESTROY 显式析构。
            // 注意 INIT 里不读 widget_text(self)，text_seen_init 保持 false，待首次编辑同步。
            new (state) EditBoxState{};
            state->magic = kEditMagic;
            state->preedit[0] = '\0';
            alg_spring_init(&state->focus_spring, 0.0f, 0.18f, 0.95f);
            alg_spring_init(&state->clear_spring, 0.0f, 0.22f, 0.78f);
            alg_spring_init(&state->shake_spring, 0.0f, 0.20f, 0.28f);
            alg_spring_init(&state->shake_flash, 0.0f, 0.32f, 0.95f);
            // 光标形状：编辑框里是文本光标（I 型），不是手型
            alg_widget_set_cursor(self, ALG_CURSOR_TEXT);
            return 1;

        case ALG_WE_DESTROY:
            if (state->magic == kEditMagic) {
                state->magic = 0;
                state->~EditBoxState();
            }
            return 1;

        case ALG_WE_FOCUS_IN:
            state->focused = 1;
            state->caret_phase_ms = 0.0f;        // 一聚焦就先把光标点亮
            state->caret_on = 1;
            if (edit_is_search_mode(self)) {
                alg_spring_set_target(&state->focus_spring, 1.0f);
                alg_widget_request_frame(self, 16.0f);
                edit_invalidate_halo(self, 4.0f, 4.0f);
            } else {
                alg_spring_snap(&state->focus_spring, 1.0f);
                alg_widget_invalidate(self);
            }
            {
                const int32_t half = edit_blink_ms(self);
                if (half > 0) {
                    alg_widget_request_frame(self, std::clamp(static_cast<float>(half), 16.0f, 80.0f));
                }
            }
            return 1;

        case ALG_WE_FOCUS_OUT:
            state->focused = 0;
            state->caret_on = 1;                 // 下次聚焦时从"亮"开始
            state->dragging = 0;                 // 拖着的时候被拿走焦点：拖动态也得收掉
            state->clear_pressed = 0;
            if (edit_is_search_mode(self)) {
                alg_spring_set_target(&state->focus_spring, 0.0f);
                alg_widget_request_frame(self, 16.0f);
                edit_invalidate_halo(self, 4.0f, 4.0f);
            } else {
                alg_spring_snap(&state->focus_spring, 0.0f);
                alg_widget_invalidate(self);
            }
            // 失焦时结束组字。
            if (state->preedit_active) {
                edit_clear_preedit(self, state);
                if (alg_window win = alg_widget_window(self)) alg_window_ime_notify(win, 0);
            }
            return 1;                            // 下次 tick 返回 0，停止帧时钟。

        case ALG_WE_CURSOR_QUERY:
            if (info != nullptr && edit_hit_clear_button(self, info->x, info->y)) {
                return ALG_CURSOR_HAND;
            }
            if (info != nullptr && style_flag(self, ALGUI_STYLE_MULTILINE) != 0) {
                const alg_rect inner = edit_inner_rect(self);
                edit_bar_sync(self, state, inner);
                if (state->vp.needs_v() &&
                    state->vp.hit_bar(true, inner, info->x, info->y) != algui::extras::kVpHitNone) {
                    return ALG_CURSOR_HAND;
                }
            }
            return 0;

        case ALG_WE_POINTER_LEAVE:
            if (state->clear_hovered != 0 || state->clear_pressed != 0) {
                state->clear_hovered = 0;
                state->clear_pressed = 0;
                alg_widget_invalidate(self);
            }
            if (state->vp.set_hot(false)) {
                alg_widget_request_frame(self, 8.0f);
                alg_widget_invalidate(self);
            }
            return 0;

        case ALG_WE_KEY_DOWN:
            if (state->preedit_active == 0 && state->key_code_filter &&
                state->key_code_filter(self, info->key, info->key_code,
                                       info->shift, info->ctrl, info->alt,
                                       state->key_code_filter_user)) {
                return 1;
            }
            return edit_key(self, state, info);

        case ALG_WE_TEXT_INPUT:
            if (state->text_filter &&
                state->text_filter(self, info->text_utf8 ? info->text_utf8 : "",
                                   info->shift, info->ctrl, info->alt, state->text_filter_user)) {
                return 1;
            }
            // 先问"这是不是一个 Ctrl 组合键"（Ctrl+A/C/X/V 没有对应的 alg_key，
            // 平台层是当控制字符送进来的）；不是控制字符才当普通插入。
            if (edit_control_char(self, state, info)) return 1;
            // 过滤 Ctrl 组合键附带的字符，保留 AltGr 输入。
            if (info->ctrl != 0 && info->alt == 0) return 0;
            return edit_insert(self, state, info->text_utf8);

        // 输入法组字事件。
        case ALG_WE_IME_START:
            // 插入符位置由 ALG_WE_CARET_RECT 提供。
            return 1;

        case ALG_WE_IME_COMPOSITION:
            edit_set_preedit(self, state, info->text_utf8, info->caret, info->ime_flags);
            return 1;

        case ALG_WE_IME_CANCEL:
            edit_clear_preedit(self, state);
            return 1;

        case ALG_WE_CARET_RECT: {
            // 问"插入符在哪"：填控件局部矩形（x/y = 左上角，h = 行高）。
            // 返回非 0 = 有意见；结构指针为空或这里不是编辑框就返回 0（父链上还有别人）。
            if (info->rect == nullptr) return 0;
            alg_rect r{};
            if (algui_edit_box_caret_rect(self, &r) != 1) return 0;
            info->rect->x = r.x;
            info->rect->y = r.y;
            info->rect->w = r.w;
            info->rect->h = r.h;
            return 1;
        }

        case ALG_WE_PAN_UPDATE: {
            if (info == nullptr || style_flag(self, ALGUI_STYLE_MULTILINE) == 0) return 0;
            edit_layout(self, state, widget_text_view(self));
            edit_bar_sync(self, state, edit_inner_rect(self));
            if (state->vp.max_y() <= 0.0f) return 0;
            const float prev_y = state->vp.y;
            const bool consumed = state->motion.update(self, state->vp, *info);
            if (state->vp.y != prev_y) {
                edit_pan_to_scroll(self, state);
            }
            return consumed ? 1 : 0;
        }

        case ALG_WE_WHEEL: {
            if (style_flag(self, ALGUI_STYLE_MULTILINE) == 0) return 0;
            edit_layout(self, state, widget_text_view(self));
            const alg_rect inner = edit_inner_rect(self);
            const float lh = edit_line_height(self);
            const int32_t rows = lh > 0.0f ? static_cast<int32_t>(inner.h / lh) : 1;
            const int32_t max_line = state->line_count - rows;
            if (max_line <= 0) return 0;                       // 内容没超过视口：没得滚
            const float want = state->scroll_y - algui::extras::wheel_delta(info->delta, info->alt, info->ctrl);
            float clamped = want < 0.0f ? 0.0f : want;
            if (clamped > static_cast<float>(max_line)) clamped = static_cast<float>(max_line);
            if (clamped == state->scroll_y) return 0;           // 已在两端：交给父级
            state->scroll_y = clamped;
            // AUTO 模式（scrollbar-mode: auto）下：滚一下就"唤醒"条（列表/滚动区同一套手感）
            state->vp.poke();
            alg_widget_invalidate(self);
            return 1;
        }

        case ALG_WE_POINTER_DOWN: {
            // 搜索模式右侧圆形 × 清除按钮优先命中：清空文本、触发变更回调、保持焦点
            if (info != nullptr && edit_hit_clear_button(self, info->x, info->y)) {
                state->clear_pressed = 1;
                state->clear_hovered = 0;
                state->dragging = 0;
                const std::string prev = widget_text(self);
                if (!prev.empty()) {
                    edit_undo_record(self, state, 0, prev, std::string_view{});
                    alg_widget_set_text(self, "");
                    state->caret_bytes = 0;
                    state->anchor_bytes = 0;
                    state->scroll_x = 0.0f;
                    state->scroll_y = 0.0f;
                    state->goal_x = -1.0f;
                    state->goal_caret = -1;
                    state->caret_affinity = 0;
                    ++state->edits;
                    alg_widget_set_focus(self);
                    edit_complete_change(self, state, true);
                    if (state->caret_change) state->caret_change(self, state->caret_change_user);
                }
                alg_spring_set_target(&state->clear_spring, 0.0f);
                alg_widget_request_frame(self, 16.0f);
                alg_widget_invalidate(self);
                return 1;
            }
            // 按下时定位插入符，按住 Shift 时保留原锚点。
            state->dragging = 1;
            state->goal_x = -1.0f;               // 鼠标挪光标不是"上下键行程"：目标列作废
            state->goal_caret = -1;
            // 点击折行边界时让光标留在指针所在行。
            // （否则"点第 2 行行首"看起来像没点动 —— 光标留在第 1 行行尾）
            state->caret_affinity = 1;
            const auto text = widget_text_view(self);
            // 密码模式按掩码宽度命中，再换算为原文偏移。
            const auto& widths = edit_layout(self, state, text);
            // 点击滚动条时保持文本选区。
            if (edit_bar_press(self, state, info->x, info->y) != 0) {
                state->dragging = 0;      // 上面已经置过"拖选"标志：这是拖条，不是拖选
                alg_widget_invalidate(self);
                return 1;
            }
            const size_t at = edit_bytes_at_xy(self, state, info->x, info->y, state->scroll_x,
                                               widths);
            state->caret_bytes = static_cast<int32_t>(at);
            if (info->shift == 0) state->anchor_bytes = state->caret_bytes;   // Shift+点击：锚点不动
            if (state->drag_hook) {
                state->drag_hook(self, 0, info->x, info->y, info->shift, info->ctrl, state->drag_hook_user);
            }
            edit_touch(self, state);
            if (state->caret_change) state->caret_change(self, state->caret_change_user);
            return 1;
        }

        case ALG_WE_POINTER_MOVE: {
            if (info != nullptr && style_flag(self, ALGUI_STYLE_MULTILINE) != 0) {
                const alg_rect bar_inner = edit_inner_rect(self);
                edit_bar_sync(self, state, bar_inner);
                const bool on_bar = state->vp.needs_v() &&
                    state->vp.hit_bar(true, bar_inner, info->x, info->y) != algui::extras::kVpHitNone;
                if (state->vp.set_hot(on_bar)) {
                    alg_widget_request_frame(self, 8.0f);
                    alg_widget_invalidate(self);
                }
            } else if (state->vp.hot) {
                state->vp.set_hot(false);
            }
            // 拖动期间即使指针离开控件也继续更新选区。
            if (state->vp.dragging != 0) {
                const alg_rect inner = edit_inner_rect(self);
                state->vp.drag_to(true, inner, info->y);
                edit_bar_to_scroll(self, state);
                return 1;
            }
            if (!state->dragging) {
                if (info != nullptr) {
                    const int32_t hov = edit_hit_clear_button(self, info->x, info->y) ? 1 : 0;
                    if (hov != state->clear_hovered) {
                        state->clear_hovered = hov;
                        alg_widget_invalidate(self);
                    }
                }
                if (state->drag_hook) {
                    state->drag_hook(self, 3, info->x, info->y, info->shift, info->ctrl, state->drag_hook_user);
                }
                return 0;      // 没按下：这是悬停，不是拖选
            }
            if (state->drag_hook &&
                state->drag_hook(self, 1, info->x, info->y, info->shift, info->ctrl, state->drag_hook_user) != 0) {
                return 1;
            }
            const auto text = widget_text_view(self);
            const auto& widths = edit_layout(self, state, text);
            const size_t at = edit_bytes_at_xy(self, state, info->x, info->y, state->scroll_x,
                                               widths);
            if (static_cast<int32_t>(at) == state->caret_bytes) return 0;   // 位置没变：不重绘
            state->caret_bytes = static_cast<int32_t>(at);   // 移动光标，保持锚点不变。
            edit_touch(self, state);
            if (state->caret_change) state->caret_change(self, state->caret_change_user);
            return 1;
        }

        case ALG_WE_POINTER_UP: {
            const uint8_t was_dragging = state->dragging;
            const int32_t was_clear_pressed = state->clear_pressed;
            state->dragging = 0;                 // 结束拖动但保留选区
            state->clear_pressed = 0;
            state->vp.dragging = 0;              // 拖条也要收尾（否则 move 继续把条拖着走）
            state->vp.release_bar_press();           // 两端箭头的"按住重复"到此为止
            if (was_clear_pressed != 0) {
                alg_widget_invalidate(self);
                return 1;
            }
            if (was_dragging && state->drag_hook) {
                state->drag_hook(self, 2, info->x, info->y, info->shift, info->ctrl, state->drag_hook_user);
            }
            return 1;
        }

        case ALG_WE_DOUBLE_CLICK: {
            if (info != nullptr && edit_hit_clear_button(self, info->x, info->y)) {
                return 1;
            }
            // 双击按词选择，选区边界始终落在字符簇之间；phase=4 允许宿主先拦截处理。
            state->dragging = 0;
            if (state->drag_hook && info != nullptr &&
                state->drag_hook(self, 4, info->x, info->y, info->shift, info->ctrl, state->drag_hook_user) != 0) {
                return 1;
            }
            state->goal_x = -1.0f;               // 双击选词：同上，目标列作废
            state->goal_caret = -1;
            state->caret_affinity = 1;           // 双击后将光标留在指针所在行。
            const auto text = widget_text_view(self);
            size_t lo = 0, hi = 0;
            const auto& widths = edit_layout(self, state, text);
            const size_t at = edit_bytes_at_xy(self, state, info->x, info->y, state->scroll_x,
                                               widths);
            word_range_at(text, at, lo, hi);
            if (info->shift != 0) {
                state->caret_bytes = static_cast<int32_t>(hi);
            } else {
                state->anchor_bytes = static_cast<int32_t>(lo);
                state->caret_bytes = static_cast<int32_t>(hi);
            }
            edit_touch(self, state);
            if (state->caret_change) state->caret_change(self, state->caret_change_user);
            return 1;
        }

        case ALG_WE_TICK: {
            const float dt = std::max(0.0f, info->delta);
            // 更新触屏惯性滚动、滚动条动画和箭头长按重复。
            bool pan_animating = false;
            if (style_flag(self, ALGUI_STYLE_MULTILINE) != 0) {
                edit_bar_sync(self, state, edit_inner_rect(self));
                if (state->motion.tick(state->vp, dt)) {
                    pan_animating = true;
                    edit_pan_to_scroll(self, state);
                    alg_widget_request_frame(self, 8.0f);
                    alg_widget_invalidate(self);
                }
            }
            const bool bar_animating = state->vp.tick(dt) || pan_animating;
            if (bar_animating) {
                alg_widget_request_frame(self, 8.0f);
                alg_widget_invalidate(self);
            }

            const bool search_mode = edit_is_search_mode(self);
            bool spring_animating = false;
            bool need_halo_inv = false;
            bool need_shake_inv = false;
            if (search_mode) {
                const float want_focus = state->focused ? 1.0f : 0.0f;
                if (state->focus_spring.target != want_focus) {
                    alg_spring_set_target(&state->focus_spring, want_focus);
                }
                if (alg_spring_is_active(&state->focus_spring) != 0) {
                    if (alg_spring_step(&state->focus_spring, dt) != 0) spring_animating = true;
                    need_halo_inv = true;
                }
                const float want_clear = edit_clear_available(self) ? 1.0f : 0.0f;
                if (state->clear_spring.target != want_clear) {
                    alg_spring_set_target(&state->clear_spring, want_clear);
                }
                if (alg_spring_is_active(&state->clear_spring) != 0) {
                    if (alg_spring_step(&state->clear_spring, dt) != 0) spring_animating = true;
                    alg_widget_invalidate(self);
                }
            }
            if (alg_spring_is_active(&state->shake_spring) != 0) {
                if (alg_spring_step(&state->shake_spring, dt) != 0) spring_animating = true;
                need_shake_inv = true;
            }
            if (alg_spring_is_active(&state->shake_flash) != 0) {
                if (alg_spring_step(&state->shake_flash, dt) != 0) spring_animating = true;
                need_shake_inv = true;
            }
            if (need_shake_inv) {
                edit_invalidate_halo(self, 8.0f, 4.0f);
            } else if (need_halo_inv) {
                edit_invalidate_halo(self, 4.0f, 4.0f);
            }
            if (spring_animating) {
                alg_widget_request_frame(self, 16.0f);
            }

            const bool any_anim = bar_animating || spring_animating;
            if (!state->focused) return any_anim ? 1 : 0;   // 不聚焦且弹簧收敛 = 零空闲 CPU
            const int32_t half = edit_blink_ms(self);
            if (half <= 0) return any_anim ? 1 : 0;         // caret-blink: 0 → 常亮
            const int32_t prev_on = state->caret_on;
            state->caret_phase_ms += dt;
            const float half_f = static_cast<float>(half);
            const float period = half_f * 2.0f;
            if (state->caret_phase_ms >= period) {
                state->caret_phase_ms = std::fmod(state->caret_phase_ms, period);
            }
            state->caret_on = state->caret_phase_ms < half_f ? 1 : 0;
            // 仅在光标明暗状态实际翻转时才触发重绘，避免 125fps 空转重绘整份代码编辑器并饿死 WM_PAINT
            if (state->caret_on != prev_on) {
                alg_widget_invalidate(self);
            }
            const float next_edge = (state->caret_phase_ms < half_f)
                                        ? (half_f - state->caret_phase_ms)
                                        : (period - state->caret_phase_ms);
            const float want_delay = spring_animating ? 16.0f : std::clamp(next_edge, 16.0f, 80.0f);
            alg_widget_request_frame(self, want_delay);
            return any_anim ? 1 : 0;
        }

        case ALG_WE_POINTER_DOWN_RIGHT: {
            // 右键：只报给应用（就地弹菜单），库自己什么都不改 ——
            // 保留光标和选区，不触发激活。
            // 坐标给的是窗口坐标（应用拿它直接 algui_menu_popup）。
            // 没挂钩子 ⇒ 返回 0，让别的层（窗口级右键）接手。
            if (state->context_menu == nullptr) return 0;
            // 显示菜单前先获取焦点。
            if (!state->focused) algui_edit_box_focus(self);
            const alg_rect body = alg_widget_get_bounds(self);
            state->context_menu(self, info->x + body.x, info->y + body.y, state->context_user);
            return 1;      // 无论应用回调结果如何，控件均已处理右键事件。
        }

        case ALG_WE_PAINT:
            return edit_paint(self, state, info->canvas);

        default:
            return 0;
    }
}

} // namespace   // ← 公共 ABI 包装必须在文件作用域（进匿名命名空间会变成内部链接 ⇒ 链接不到）

// 编辑框
// 读光标/长度这类查询都从当前文本算，不信任控件里存着的字节偏移：
// 外部随时可能用 alg_widget_set_text（或 JSON 的 text）换掉整段文本。
int32_t ALG_CALL algui_edit_box_caret(alg_widget widget) {
    const auto* state = static_cast<const EditBoxState*>(state_of(widget, kEditMagic));
    if (state == nullptr) return 0;
    const auto text = widget_text_view(widget);
    const auto caret = static_cast<size_t>(state->caret_bytes);
    // External replacement may leave the old byte position inside a new cluster.
    // Match the selection and the painted caret on both layout paths.
    if (state->layout_cache_flags >= 0 && !(state->layout_cache_flags & 4) &&
        text == state->layout_cache_display) return state->text_clusters.caret_index(caret);
    return clusters_before(text, clamp_caret(text, caret));
}

void ALG_CALL algui_edit_box_set_caret(alg_widget widget, int32_t cluster_index) {
    algui_edit_box_set_selection(widget, cluster_index, cluster_index);
}

int32_t ALG_CALL algui_edit_box_selection_utf8(alg_widget widget, int32_t* anchor, int32_t* caret) {
    const auto* state = static_cast<const EditBoxState*>(state_of(widget, kEditMagic));
    const auto text = state ? widget_text_view(widget) : std::string_view{};
    if (anchor) *anchor = state ? edit_byte_position(text, state->anchor_bytes) : 0;
    if (caret) *caret = state ? edit_byte_position(text, state->caret_bytes) : 0;
    return state != nullptr;
}

int32_t ALG_CALL algui_edit_box_set_selection_utf8(alg_widget widget, int32_t anchor, int32_t caret) {
    auto* state = static_cast<EditBoxState*>(state_of(widget, kEditMagic));
    if (!state) return 0;
    const auto text = widget_text_view(widget);
    const auto a = edit_byte_position(text, anchor);
    edit_set_selection_bytes(widget, state, a, anchor == caret ? a : edit_byte_position(text, caret));
    return 1;
}

void ALG_CALL algui_edit_box_selection(alg_widget widget, int32_t* start, int32_t* end) {
    int32_t anchor = 0, caret = 0;
    const bool valid = algui_edit_box_selection_utf8(widget, &anchor, &caret) != 0;
    const auto text = valid ? widget_text_view(widget) : std::string_view{};
    if (start) *start = clusters_before(text, anchor);
    if (end) *end = clusters_before(text, caret);
}

void ALG_CALL algui_edit_box_set_selection(alg_widget widget, int32_t start, int32_t end) {
    auto* state = static_cast<EditBoxState*>(state_of(widget, kEditMagic));
    if (state == nullptr) return;
    const auto text = widget_text_view(widget);
    const auto a = static_cast<int32_t>(bytes_of_cluster(text, start));
    const auto c = start == end ? a : static_cast<int32_t>(bytes_of_cluster(text, end));
    edit_set_selection_bytes(widget, state, a, c);
}

void ALG_CALL algui_edit_box_clear_selection(alg_widget widget) {
    auto* state = static_cast<EditBoxState*>(state_of(widget, kEditMagic));
    if (state == nullptr) return;
    const std::string text = widget_text(widget);
    state->caret_bytes = static_cast<int32_t>(clamp_caret(text, static_cast<size_t>(state->caret_bytes)));
    state->anchor_bytes = state->caret_bytes;
    edit_touch(widget, state);
}

int32_t ALG_CALL algui_edit_box_selection_start(alg_widget widget) {
    const auto* state = static_cast<const EditBoxState*>(state_of(widget, kEditMagic));
    if (state == nullptr) return 0;
    const std::string text = widget_text(widget);
    size_t lo = 0, hi = 0;
    edit_range(text, state->caret_bytes, state->anchor_bytes, lo, hi);
    return clusters_before(text, lo);
}

int32_t ALG_CALL algui_edit_box_length(alg_widget widget) {
    if (state_of(widget, kEditMagic) == nullptr) return 0;
    return cluster_count(widget_text(widget));
}

// 输入法候选窗使用控件局部坐标。插入符位置要与绘制时的行号和滚动偏移一致。
void ALG_CALL algui_edit_box_on_change(alg_widget widget, alg_click_fn fn, void* user) {
    auto* state = static_cast<EditBoxState*>(state_of(widget, kEditMagic));
    if (!state) return;
    state->change = fn;
    state->change_user = user;
}

// 上下文菜单回调使用窗口坐标。
void ALG_CALL algui_edit_box_on_context_menu(alg_widget widget,
                                             algui_edit_box_context_menu_fn fn, void* user) {
    auto* state = static_cast<EditBoxState*>(state_of(widget, kEditMagic));
    if (state == nullptr) return;
    state->context_menu = fn;
    state->context_user = user;
}

/// 无选区时保留剪贴板内容。
int32_t ALG_CALL algui_edit_box_copy(alg_widget widget) {
    auto* state = static_cast<EditBoxState*>(state_of(widget, kEditMagic));
    if (state == nullptr) return 0;
    return edit_copy_selection(widget, state) ? 1 : 0;
}

// 复制成功后才删除选区。
int32_t ALG_CALL algui_edit_box_cut(alg_widget widget) {
    auto* state = static_cast<EditBoxState*>(state_of(widget, kEditMagic));
    if (state == nullptr) return 0;
    if (style_flag(widget, ALGUI_STYLE_READONLY) != 0) return 0;
    if (!edit_copy_selection(widget, state)) return 0;
    std::string text = widget_text(widget);
    return edit_delete_selection(widget, state, text) ? 1 : 0;
}

/// 粘贴（只读框返回 0；剪贴板为空返回 0）。与 Ctrl+V 共用 edit_paste。
int32_t ALG_CALL algui_edit_box_paste(alg_widget widget) {
    auto* state = static_cast<EditBoxState*>(state_of(widget, kEditMagic));
    if (state == nullptr) return 0;
    if (style_flag(widget, ALGUI_STYLE_READONLY) != 0) return 0;
    std::string text = widget_text(widget);
    return edit_paste(widget, state, text) > 0 ? 1 : 0;
}

/// 删除选区（只读或无选区返回 0；保留撤销记录且不改写剪贴板）。
int32_t ALG_CALL algui_edit_box_delete(alg_widget widget) {
    auto* state = static_cast<EditBoxState*>(state_of(widget, kEditMagic));
    if (state == nullptr) return 0;
    if (style_flag(widget, ALGUI_STYLE_READONLY) != 0) return 0;
    std::string text = widget_text(widget);
    return edit_delete_selection(widget, state, text) ? 1 : 0;
}

/// 全选（与 Ctrl+A 同一套：锚点 0、光标到末尾；只读也能全选，便于复制）。
int32_t ALG_CALL algui_edit_box_select_all(alg_widget widget) {
    auto* state = static_cast<EditBoxState*>(state_of(widget, kEditMagic));
    if (state == nullptr) return 0;
    state->anchor_bytes = 0;
    state->caret_bytes = static_cast<int32_t>(widget_text(widget).size());
    state->goal_x = -1.0f;                 // 同 Ctrl+A：程序化改选区 ⇒ 目标列作废
    state->goal_caret = -1;
    edit_touch(widget, state);
    return 1;
}

int32_t ALG_CALL algui_edit_box_caret_rect(alg_widget widget, alg_rect* out) {    auto* state = static_cast<EditBoxState*>(state_of(widget, kEditMagic));
    if (state == nullptr || out == nullptr) return 0;
    const auto& widths = edit_layout(widget, state, widget_text_view(widget));
    const alg_rect inner = edit_inner_rect(widget);
    const float line_h = edit_line_height(widget);
    const size_t caret = state->text_clusters.clamp(static_cast<size_t>(state->caret_bytes));
    // 与绘制使用相同的折行归属。
    const int32_t line = edit_caret_line(state, static_cast<int32_t>(caret));
    // 返回控件局部坐标，不叠加窗口偏移。
    out->x = inner.x + edit_caret_rel_x(state, widths, caret) - state->scroll_x;
    // 单行模式垂直居中，多行模式计入滚动偏移。
    const bool multi = alg_widget_style_number(widget, ALGUI_STYLE_MULTILINE, 0.0f,
                                               ALG_STYLE_ANY_STATE) > 0.5f;
    out->y = multi ? inner.y + (static_cast<float>(line) - state->scroll_y) * line_h
                   : inner.y + (inner.h - line_h) * 0.5f;
    out->w = 1.5f;
    out->h = line_h;
    return 1;
}

/// 当前未提交的组字串（见头文件里的说明）。out == NULL 时返回所需容量（含 NUL）。
int32_t ALG_CALL algui_edit_box_preedit(alg_widget widget, char* out, int32_t capacity) {
    const auto* state = static_cast<const EditBoxState*>(state_of(widget, kEditMagic));
    if (state == nullptr || state->preedit_active == 0) return 0;
    const int32_t len = state->preedit_len;
    if (out == nullptr) return len + 1;                    // 问容量
    if (capacity <= 0) return 0;
    const int32_t copy = (len < capacity - 1) ? len : capacity - 1;
    if (copy > 0) std::memcpy(out, state->preedit, static_cast<size_t>(copy));
    out[copy] = '\0';
    return copy;
}

int32_t ALG_CALL algui_edit_box_edit_count(alg_widget widget) {    const auto* state = static_cast<const EditBoxState*>(state_of(widget, kEditMagic));
    return state != nullptr ? state->edits : 0;
}

int32_t ALG_CALL algui_edit_box_caret_visible(alg_widget widget) {
    const auto* state = static_cast<const EditBoxState*>(state_of(widget, kEditMagic));
    return state != nullptr ? state->caret_on : 0;
}

// 编辑历史接口。
int32_t ALG_CALL algui_edit_box_can_undo(alg_widget widget) {
    auto* state = static_cast<EditBoxState*>(state_of(widget, kEditMagic));
    if (state == nullptr) return 0;
    edit_sync_external_edit(widget, state);   // 外部刚 set_text 的话，栈此刻就该是空的
    // 只读时不谎报"能撤销"：与 edit_undo 的拒绝保持一致，否则 UI 会把菜单项点亮却点不动。
    if (style_flag(widget, ALGUI_STYLE_READONLY)) return 0;
    return !state->undo.empty() ? 1 : 0;
}

int32_t ALG_CALL algui_edit_box_can_redo(alg_widget widget) {
    auto* state = static_cast<EditBoxState*>(state_of(widget, kEditMagic));
    if (state == nullptr) return 0;
    edit_sync_external_edit(widget, state);
    if (style_flag(widget, ALGUI_STYLE_READONLY)) return 0;
    return !state->redo.empty() ? 1 : 0;
}

int32_t ALG_CALL algui_edit_box_undo(alg_widget widget) {
    auto* state = static_cast<EditBoxState*>(state_of(widget, kEditMagic));
    if (state == nullptr) return 0;
    edit_sync_external_edit(widget, state);   // 先排除外部改文本（否则会搬一条失效的记录）
    return edit_undo(widget, state);
}

int32_t ALG_CALL algui_edit_box_redo(alg_widget widget) {
    auto* state = static_cast<EditBoxState*>(state_of(widget, kEditMagic));
    if (state == nullptr) return 0;
    edit_sync_external_edit(widget, state);
    return edit_redo(widget, state);
}

void ALG_CALL algui_edit_box_empty_undo(alg_widget widget) {
    auto* state = static_cast<EditBoxState*>(state_of(widget, kEditMagic));
    if (state == nullptr) return;
    state->undo.clear();
    state->redo.clear();
    state->text_seen.clear();
    state->text_seen_init = false;  // 下次进编辑路径时重新同步（不把"清栈"本身当成外部改动）
}

void ALG_CALL algui_edit_box_set_readonly(alg_widget widget, int32_t readonly) {
    if (state_of(widget, kEditMagic) == nullptr) return;
    alg_widget_set_style_number(widget, ALGUI_STYLE_READONLY, readonly ? 1.0f : 0.0f,
                                ALG_STYLE_ANY_STATE);
}

void ALG_CALL algui_edit_box_set_password(alg_widget widget, int32_t password) {
    if (state_of(widget, kEditMagic) == nullptr) return;
    alg_widget_set_style_number(widget, ALGUI_STYLE_PASSWORD, password ? 1.0f : 0.0f,
                                ALG_STYLE_ANY_STATE);
}

void ALG_CALL algui_edit_box_set_max_length(alg_widget widget, int32_t clusters) {
    if (state_of(widget, kEditMagic) == nullptr) return;
    alg_widget_set_style_number(widget, ALGUI_STYLE_MAX_LENGTH,
                                clusters > 0 ? static_cast<float>(clusters) : 0.0f,
                                ALG_STYLE_ANY_STATE);
}

void ALG_CALL algui_edit_box_set_multiline(alg_widget widget, int32_t multiline) {
    if (state_of(widget, kEditMagic) == nullptr) return;
    alg_widget_set_style_number(widget, ALGUI_STYLE_MULTILINE, multiline ? 1.0f : 0.0f,
                                ALG_STYLE_ANY_STATE);
}

void ALG_CALL algui_edit_box_set_placeholder(alg_widget widget, const char* text_utf8) {
    if (state_of(widget, kEditMagic) == nullptr) return;
    alg_widget_set_style_string(widget, ALGUI_STYLE_PLACEHOLDER,
                                text_utf8 != nullptr ? text_utf8 : "", ALG_STYLE_ANY_STATE);
}

void ALG_CALL algui_edit_box_focus(alg_widget widget) {
    if (state_of(widget, kEditMagic) == nullptr) return;
    alg_widget_set_focus(widget);      // 聚焦事件 → 光标开始闪（不需要在这里碰私有状态）
}

void ALG_CALL algui_edit_box_shake(alg_widget widget) {
    auto* state = static_cast<EditBoxState*>(state_of(widget, kEditMagic));
    if (state == nullptr) return;
    alg_spring_snap(&state->shake_spring, 0.0f);
    alg_spring_set_target(&state->shake_spring, 0.0f);
    alg_spring_impulse(&state->shake_spring, 220.0f);
    alg_spring_snap(&state->shake_flash, 1.0f);
    alg_spring_set_target(&state->shake_flash, 0.0f);
    alg_widget_request_frame(widget, 16.0f);
    edit_invalidate_halo(widget, 8.0f, 4.0f);
}

// 编辑框在引擎创建时注册，类名与公共宏保持一致。
const char* algui_edit_box_class_name() {
    static_assert(sizeof(ALGUI_CLASS_EDIT_BOX) == sizeof("algui.edit_box"),
                  "公共宏 ALGUI_CLASS_EDIT_BOX 的值变了 —— 内核的 kind 标签映射要跟着改");
    return ALGUI_CLASS_EDIT_BOX;
}

int32_t algui_edit_box_register_builtin(alg_engine engine) {
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = ALGUI_CLASS_EDIT_BOX;
    cls.user_data_size = static_cast<uint32_t>(sizeof(EditBoxState));
    cls.flags = ALG_WCF_INTERACTIVE | ALG_WCF_FOCUSABLE;
    cls.cursor = ALG_CURSOR_TEXT;          // 文本光标（I 型）
    cls.proc = &edit_box_proc;
    cls.user = nullptr;
    return algui_register_scroll_host(engine, &cls, &make_edit_bar);
}

alg_widget make_edit_bar(alg_widget host, bool vertical) {
    auto* state = static_cast<EditBoxState*>(state_of(host, kEditMagic));
    return state && vertical ? algui::extras::bind_scrollbar(host, state->vp, vertical) : 0;
}

void algui_edit_box_on_text_filter(alg_widget widget, algui_edit_box_text_filter_fn fn, void* user) {
    auto* state = static_cast<EditBoxState*>(state_of(widget, kEditMagic));
    if (!state) return;
    state->text_filter = fn;
    state->text_filter_user = user;
}

void algui_edit_box_on_key_code(alg_widget widget, algui_edit_box_key_code_fn fn, void* user) {
    auto* state = static_cast<EditBoxState*>(state_of(widget, kEditMagic));
    if (!state) return;
    state->key_code_filter = fn;
    state->key_code_filter_user = user;
}

void algui_edit_box_on_drag(alg_widget widget, algui_edit_box_drag_fn fn, void* user) {
    auto* state = static_cast<EditBoxState*>(state_of(widget, kEditMagic));
    if (!state) return;
    state->drag_hook = fn;
    state->drag_hook_user = user;
}

void algui_edit_box_on_caret_change(alg_widget widget, alg_click_fn fn, void* user) {
    auto* state = static_cast<EditBoxState*>(state_of(widget, kEditMagic));
    if (!state) return;
    state->caret_change = fn;
    state->caret_change_user = user;
}

int32_t algui_edit_box_insert_text(alg_widget widget, const char* text_utf8) {
    auto* state = static_cast<EditBoxState*>(state_of(widget, kEditMagic));
    if (!state || !text_utf8) return 0;
    return edit_insert(widget, state, text_utf8);
}

std::string algui_edit_box_clipboard_get(alg_widget widget) {
    return clipboard_get(widget);
}

void algui_edit_box_clipboard_put(alg_widget widget, std::string_view text) {
    clipboard_put(widget, text);
}
