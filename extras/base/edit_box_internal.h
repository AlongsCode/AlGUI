// 编辑框的内部状态结构、常量、轻量辅助函数与跨编译单元声明。
#pragma once

#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "edit_box_builtin.h"
#include "../shared/scroll_motion.h"
#include "../shared/utf8.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace algui::edit_box {

struct EditLine {
    int32_t start = 0;      ///< 该行第一个簇的字节偏移
    int32_t end = 0;        ///< 该行末尾（下一个簇的起始偏移）
    bool    wrapped = false;///< true = 这一行是软折行折出来的（不是 \n 产生的）
};

// 实例存储由控件分配，状态中的容器需要显式构造和析构。
inline constexpr int32_t kEditUndoCap = 256;          ///< 记录条数上限（样式属性可调小，但不会调大）
inline constexpr int32_t kEditUndoTextCap = 4096;     ///< 单条记录里 before/after 各自的字节上限
inline constexpr int32_t kEditLineCap = 4096;         ///< 视觉行数上限（超出就不再往下折）
// 组字缓冲区按 UTF-8 字节计，截断时保留完整字符簇。
inline constexpr int32_t kEditPreeditCap = 512;
inline constexpr int32_t kEditUndoLimitDefault = 200;

inline constexpr uint32_t kEditMagic = 0x45444954u;   // 'EDIT'

/// 密码掩码使用 U+2022。
inline constexpr const char* kMaskGlyph = "\xE2\x80\xA2";

/// 多行编辑框的垂直滚动条默认颜色。
inline constexpr alg_color kEditScrollBar = {140, 148, 164, 190};

// 多行文本框右侧给滚动条留出固定沟槽，文字换行/绘制都不进入条的区域。
inline constexpr float kEditVScrollGutter = 16.0f;

// 默认编辑框配色。
inline constexpr alg_color kEditBg[ALG_STATE_COUNT] = {
    {247, 248, 250, 255}, {255, 255, 255, 255}, {247, 248, 250, 255},
    {247, 248, 250, 255}, {243, 245, 248, 255}, {255, 255, 255, 255},
};
inline constexpr alg_color kEditBorder[ALG_STATE_COUNT] = {
    {0, 0, 0, 255}, {0, 0, 0, 255}, {0, 0, 0, 255},
    {207, 214, 224, 255}, {222, 227, 233, 255}, {0, 0, 0, 255},
};
inline constexpr alg_color kEditFg[ALG_STATE_COUNT] = {
    {34, 38, 43, 255}, {34, 38, 43, 255}, {48, 53, 60, 255},
    {48, 53, 60, 255}, {70, 76, 86, 255}, {34, 38, 43, 255},
};
inline constexpr alg_color kPlaceholderFg = {107, 114, 128, 255};

// 选中背景使用不透明颜色，避免叠加后改变对比度。
inline constexpr alg_color kEditSelFocused[ALG_STATE_COUNT] = {
    {49, 106, 197, 255},   {49, 106, 197, 255},   {49, 106, 197, 255},
    {49, 106, 197, 255},   {226, 232, 241, 255},  {49, 106, 197, 255},
};
inline constexpr alg_color kEditSelBlurred = {212, 208, 200, 255};   // 失焦选区底色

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
    // 布局缓存：显示串/宽度/折行/字体都没变时复用簇宽表与行表。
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
    /// 若滚轮或拖动刚改变视口，不应在下一帧将视口移回光标位置。
    int32_t caret_follow = 1;      ///< 1 = 本帧需要把光标滚进可视区（初始 1：首帧要摆正）
    // 上下移动时保留相对于视觉行起点的水平位置。
    float   goal_x = -1.0f;
    /// 记录设置 goal_x 时的光标偏移。
    /// 光标被其他路径移动后，该值失配并自动作废目标列。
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

enum class EditMove { Start, End, Back, Forward, Up, Down, PageUp, PageDown };

// ---------------------------------------------------------------- 内联轻量辅助

inline EditBoxState* edit_state_of(alg_widget widget) {
    void* data = alg_widget_user_data(widget);
    if (data == nullptr) return nullptr;
    if (*static_cast<uint32_t*>(data) != kEditMagic) return nullptr;
    return static_cast<EditBoxState*>(data);
}

inline const EditBoxState* edit_state_const_of(alg_widget widget) {
    return edit_state_of(widget);
}

// 未排版时的单次查询（如外部赋值后立即读光标），不依赖上次布局的索引。
/// 文本里有多少个字符簇
inline int32_t cluster_count(std::string_view s) {
    int32_t count = 0;
    for (size_t i = 0; i < s.size();) {
        i = cluster_next(s, i);
        ++count;
    }
    return count;
}

/// bytes 之前有多少个字符簇（= 光标在第几个簇）
inline int32_t clusters_before(std::string_view s, size_t bytes) {
    if (bytes > s.size()) bytes = s.size();
    int32_t count = 0;
    for (size_t i = 0; i < bytes;) {
        i = cluster_next(s, i);
        ++count;
    }
    return count;
}

/// 第 index 个簇的字节偏移（越界时夹到两端）
inline size_t bytes_of_cluster(std::string_view s, int32_t index) {
    if (index <= 0) return 0;
    size_t i = 0;
    for (int32_t n = 0; n < index && i < s.size(); ++n) i = cluster_next(s, i);
    return i;
}

// 选区两端使用落在字符簇边界上的字节偏移。
inline int32_t edit_byte_position(std::string_view text, int32_t offset) {
    return static_cast<int32_t>(clamp_caret(text, static_cast<size_t>(offset < 0 ? 0 : offset)));
}

/// 两个端点按从小到大排好（复制/删除/绘制都要这个顺序，而 anchor 在 caret 右边是常态）
inline void edit_range(std::string_view s, int32_t caret_bytes, int32_t anchor_bytes, size_t& lo,
                       size_t& hi) {
    const size_t a = edit_byte_position(s, anchor_bytes);
    const size_t c = edit_byte_position(s, caret_bytes);
    lo = a < c ? a : c;
    hi = a < c ? c : a;
}

inline bool edit_has_selection(std::string_view s, const EditBoxState* state) {
    size_t lo = 0, hi = 0;
    edit_range(s, state->caret_bytes, state->anchor_bytes, lo, hi);
    return lo != hi;
}

// Borrow only for synchronous reads. Edits and callbacks need an owning copy.
inline std::string_view widget_text_view(alg_widget widget) {
    const char* text = alg_widget_get_text(widget);
    return text ? text : "";
}

inline std::string widget_text(alg_widget widget) {
    return std::string(widget_text_view(widget));
}

inline int32_t style_flag(alg_widget widget, const char* name) {
    return alg_widget_style_number(widget, name, 0.0f, ALG_STYLE_ANY_STATE) != 0.0f ? 1 : 0;
}

inline float edit_pad_x(alg_widget widget) {
    return alg_widget_style_number(widget, ALG_STYLE_PADDING_X, 10.0f, ALG_STYLE_ANY_STATE);
}

inline float edit_pad_y(alg_widget widget) {
    return alg_widget_style_number(widget, ALG_STYLE_PADDING_Y, 6.0f, ALG_STYLE_ANY_STATE);
}

inline int32_t edit_blink_ms(alg_widget widget) {
    const float ms = alg_widget_style_number(widget, ALGUI_STYLE_CARET_BLINK, 500.0f,
                                             ALG_STYLE_ANY_STATE);
    if (ms <= 1.0f) return 0;                 // 0 = 常亮（也就不用帧调度）
    return static_cast<int32_t>(ms + 0.5f);
}

// ---------------------------------------------------------------- 布局与几何（edit_box_layout.cpp）

bool edit_is_search_mode(alg_widget widget);
bool edit_clear_available(alg_widget widget);
alg_rect edit_clear_button_rect(alg_widget widget);
bool edit_hit_clear_button(alg_widget widget, float x, float y);
void edit_sync_clear_target(alg_widget widget, EditBoxState* state);
void edit_invalidate_halo(alg_widget widget, float margin_x, float margin_y);
float edit_line_height(alg_widget widget);
alg_rect edit_inner_rect(alg_widget widget);
alg_rect edit_text_inner_rect(alg_widget widget);
std::string edit_display_text(alg_widget widget, std::string_view text);

int32_t edit_wrap_row(std::string_view text, const EditClusters& clusters,
                      const std::vector<float>& widths, int32_t line_start,
                      float avail_w, int32_t hard_end);
const std::vector<float>& edit_layout(alg_widget widget, EditBoxState* state, std::string_view text,
                                      std::string_view display);
const std::vector<float>& edit_layout(alg_widget widget, EditBoxState* state, std::string_view text);
int32_t edit_line_of(const EditBoxState* state, int32_t at);
int32_t edit_caret_line(const EditBoxState* state, int32_t at);
float edit_caret_rel_x(EditBoxState* state, const std::vector<float>& widths, size_t caret);
size_t edit_bytes_at_xy(alg_widget widget, EditBoxState* state, float x,
                        float y, float scroll_x, const std::vector<float>& widths);
void edit_ensure_caret_visible(alg_widget widget, EditBoxState* state, std::string_view text,
                               std::string_view display, const std::vector<float>& widths);
size_t edit_move_vertical(EditBoxState* state, const std::vector<float>& widths,
                          size_t caret, int32_t delta);
size_t edit_line_boundary(alg_widget widget, EditBoxState* state, std::string_view text,
                          std::string_view display, size_t caret, bool end);
void edit_bar_sync(alg_widget widget, EditBoxState* state, const alg_rect& inner);
void edit_bar_to_scroll(alg_widget widget, EditBoxState* state);
void edit_pan_to_scroll(alg_widget widget, EditBoxState* state);
int32_t edit_bar_press(alg_widget widget, EditBoxState* state, float x, float y);

// ---------------------------------------------------------------- 编辑、历史、输入与剪贴板（edit_box_edit.cpp）

void edit_touch(alg_widget widget, EditBoxState* state);
void edit_set_selection_bytes(alg_widget widget, EditBoxState* state, int32_t anchor, int32_t caret);
void edit_complete_change(alg_widget widget, EditBoxState* state, bool changed);
bool edit_selected(alg_widget widget, const EditBoxState* state);
void edit_undo_record(alg_widget widget, EditBoxState* state, int32_t at, std::string_view before,
                      std::string_view after);
void edit_sync_external_edit(alg_widget widget, EditBoxState* state);
int32_t edit_undo(alg_widget widget, EditBoxState* state);
int32_t edit_redo(alg_widget widget, EditBoxState* state);
void clipboard_put(alg_widget widget, std::string_view text);
std::string clipboard_get(alg_widget widget);
bool edit_copy_selection(alg_widget widget, const EditBoxState* state);
size_t edit_paste(alg_widget widget, EditBoxState* state, std::string_view text);
bool edit_delete_selection(alg_widget widget, EditBoxState* state, std::string& text);
int32_t edit_insert(alg_widget widget, EditBoxState* state, const char* utf8);
void edit_set_preedit(alg_widget widget, EditBoxState* state, const char* text_utf8,
                      int32_t caret_bytes, int32_t flags);
void edit_clear_preedit(alg_widget widget, EditBoxState* state);
int32_t edit_preedit_backspace(alg_widget widget, EditBoxState* state);
void edit_move(alg_widget widget, EditBoxState* state, EditMove how, bool word, bool extend);
int32_t edit_key(alg_widget widget, EditBoxState* state, const alg_widget_event_info* info);
int32_t edit_control_char(alg_widget widget, EditBoxState* state,
                          const alg_widget_event_info* info);

// ---------------------------------------------------------------- 绘制（edit_box_paint.cpp）

int32_t edit_paint(alg_widget widget, EditBoxState* state, alg_canvas* canvas);

} // namespace algui::edit_box
