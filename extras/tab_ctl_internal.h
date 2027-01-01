// 选项卡（algui.tab）共享状态结构、配色常量、样式辅助与跨编译单元声明。
#pragma once

#include <algui/algui.h>
#include <algui/algui_extras.h>

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace algui::tab {

inline constexpr alg_color kTabTrack     {238, 240, 245, 255};
inline constexpr alg_color kTabPill      {255, 255, 255, 255};
inline constexpr alg_color kTabHover     {228, 231, 238, 255};
inline constexpr alg_color kTabText      {110, 118, 133, 255};
inline constexpr alg_color kTabTextOn    { 23,  26,  33, 255};
inline constexpr alg_color kTabPageBg    {255, 255, 255, 255};
inline constexpr alg_color kTabLine      {216, 222, 230, 255};
inline constexpr alg_color kTabAccent    {154, 114, 255, 255}; // 活动标签强调色
inline constexpr alg_color kTabUnfocused { 96, 102, 116, 255};
inline constexpr alg_color kTabDisabled  {154, 160, 172, 255};

struct TabState {
    uint32_t magic = 0;
    std::vector<std::string> titles;
    std::vector<alg_widget>  pages;
    std::vector<alg_image>   icons;
    std::vector<uint32_t>    item_flags;
    std::vector<void*>       item_data;
    int32_t  selected = -1;
    int32_t  hover = -1;
    int32_t  hover_close = -1;
    int32_t  hover_arrow = -1;     ///< 0 = prev 箭头，1 = next 箭头，-1 = 无
    int32_t  changes = 0;
    algui_tab_change_fn   on_change = nullptr;
    void*                 change_user = nullptr;
    algui_tab_changing_fn on_changing = nullptr;
    void*                 changing_user = nullptr;
    algui_tab_closing_fn  on_closing = nullptr;
    void*                 closing_user = nullptr;
    algui_tab_context_fn  on_context = nullptr;
    void*                 context_user = nullptr;
    algui_tab_reorder_fn  on_reorder = nullptr;
    void*                 reorder_user = nullptr;
    int32_t  drag_index = -1;         ///< 拖拽重排按下时的源索引（-1 = 未拖）
    bool     dragging = false;        ///< 超过 6px 阈值后进入真拖拽态
    float    drag_start_x = 0.0f;
    float    drag_start_y = 0.0f;
    // 布局结算的产物（tab_layout 写；绘制/命中/查询读）
    std::vector<alg_rect> rects;      ///< 每个标签的矩形（窗口坐标；隐藏或滚出视野为 0）
    std::vector<int32_t>  item_rows;  ///< 标签所在行号，从 0 开始
    alg_rect strip{};                 ///< 标签条矩形（窗口坐标）
    alg_rect content{};               ///< 页区矩形（窗口坐标；所有页共用这一块）
    alg_rect tab_clip_rect{};         ///< 标签可见裁剪区（窗口坐标；单行滚动时扣掉箭头宽度）
    alg_rect scroll_prev_rect{};      ///< 上一项滚动箭头矩形（窗口坐标）
    alg_rect scroll_next_rect{};      ///< 下一项滚动箭头矩形（窗口坐标）
    bool     has_scroll_arrows = false;
    int32_t  first_visible = 0;
    int32_t  max_first_visible = 0;
    int32_t  rows = 0;                ///< 换行后排了几行
    int32_t  last_placement = ALGUI_TAB_TOP;
    int32_t  last_overflow = ALGUI_TAB_OVERFLOW_COMPRESS_WRAP;
    // 平板滑动（像素插值 + 缓动）
    float    pill_x = 0.0f, pill_y = 0.0f, pill_w = 0.0f, pill_h = 0.0f;
    float    from_x = 0.0f, from_y = 0.0f, from_w = 0.0f, from_h = 0.0f;
    float    to_x = 0.0f, to_y = 0.0f, to_w = 0.0f, to_h = 0.0f;
    float    anim = 1.0f;
    int32_t  animating = 0;
    float    anim_ms = 180.0f;
};

// ---------------------------------------------------------------- 内联样式与项状态查询
inline float tab_style_num(alg_widget widget, const char* name, float fallback) {
    return alg_widget_style_number(widget, name, fallback, ALG_STYLE_ANY_STATE);
}

inline int32_t tab_placement_of(alg_widget self) {
    const int32_t v = static_cast<int32_t>(std::lround(tab_style_num(self, ALGUI_STYLE_TAB_PLACEMENT, 0.0f)));
    if (v < ALGUI_TAB_TOP || v > ALGUI_TAB_RIGHT) return ALGUI_TAB_TOP;
    return v;
}

inline int32_t tab_overflow_of(alg_widget self) {
    const int32_t v = static_cast<int32_t>(std::lround(tab_style_num(self, ALGUI_STYLE_TAB_OVERFLOW, 0.0f)));
    if (v < ALGUI_TAB_OVERFLOW_COMPRESS_WRAP || v > ALGUI_TAB_OVERFLOW_MULTILINE_JUSTIFY) {
        return ALGUI_TAB_OVERFLOW_COMPRESS_WRAP;
    }
    return v;
}

inline int32_t tab_variant_of(alg_widget self) {
    const int32_t v = static_cast<int32_t>(std::lround(tab_style_num(self, ALGUI_STYLE_TAB_VARIANT, 0.0f)));
    if (v < ALGUI_TAB_VARIANT_PILL || v > ALGUI_TAB_VARIANT_FLAT_BUTTONS) {
        return ALGUI_TAB_VARIANT_PILL;
    }
    return v;
}

inline int32_t tab_close_mode_of(alg_widget self) {
    const int32_t v = static_cast<int32_t>(std::lround(tab_style_num(self, ALGUI_STYLE_TAB_CLOSE_MODE, 0.0f)));
    if (v < 0) return 0;
    if (v > 2) return 2;
    return v;
}

inline float tab_frame_border_of(alg_widget self, int32_t variant) {
    const float raw = tab_style_num(self, ALGUI_STYLE_TAB_FRAME_BORDER, -1.0f);
    if (raw >= 0.0f) return raw;
    return variant == ALGUI_TAB_VARIANT_CARD ? 1.0f : 0.0f;
}

inline bool tab_is_vertical_placement(int32_t placement) {
    return placement == ALGUI_TAB_LEFT || placement == ALGUI_TAB_RIGHT;
}

inline bool tab_item_hidden(const TabState& s, int32_t i) {
    if (i < 0 || i >= static_cast<int32_t>(s.item_flags.size())) return true;
    return (s.item_flags[static_cast<size_t>(i)] & ALGUI_TAB_ITEM_HIDDEN) != 0u;
}

inline bool tab_item_disabled(const TabState& s, int32_t i) {
    if (i < 0 || i >= static_cast<int32_t>(s.item_flags.size())) return true;
    return (s.item_flags[static_cast<size_t>(i)] & ALGUI_TAB_ITEM_DISABLED) != 0u;
}

inline bool tab_item_modified(const TabState& s, int32_t i) {
    if (i < 0 || i >= static_cast<int32_t>(s.item_flags.size())) return false;
    return (s.item_flags[static_cast<size_t>(i)] & ALGUI_TAB_ITEM_MODIFIED) != 0u;
}

inline bool tab_is_selectable(const TabState& s, int32_t i) {
    const int32_t n = static_cast<int32_t>(s.titles.size());
    if (i < 0 || i >= n) return false;
    return !tab_item_hidden(s, i) && !tab_item_disabled(s, i);
}

inline int32_t tab_first_selectable(const TabState& s) {
    const int32_t n = static_cast<int32_t>(s.titles.size());
    for (int32_t i = 0; i < n; ++i) {
        if (tab_is_selectable(s, i)) return i;
    }
    return -1;
}

inline int32_t tab_last_selectable(const TabState& s) {
    const int32_t n = static_cast<int32_t>(s.titles.size());
    for (int32_t i = n - 1; i >= 0; --i) {
        if (tab_is_selectable(s, i)) return i;
    }
    return -1;
}

inline int32_t tab_step_selectable(const TabState& s, int32_t start, int32_t delta) {
    const int32_t n = static_cast<int32_t>(s.titles.size());
    if (n <= 0) return -1;
    int32_t cur = (start >= 0 && start < n) ? start : 0;
    for (int32_t step = 0; step < n; ++step) {
        cur = (cur + delta + n) % n;
        if (tab_is_selectable(s, cur)) return cur;
    }
    return -1;
}

/// 矩形包含判定（两边都含）。
inline bool tab_hit(float x, float y, const alg_rect& r) {
    return r.w > 0.0f && r.h > 0.0f && x >= r.x && x <= r.x + r.w && y >= r.y && y <= r.y + r.h;
}

// ---------------------------------------------------------------- 布局、滚动、选择与命中（tab_ctl_layout.cpp）
bool    tab_icon_rect_win(alg_widget self, const TabState& s, int32_t index, alg_rect* out);
int32_t tab_close_rect_local(alg_widget self, const TabState& s, int32_t index, alg_rect* out);
bool    tab_close_slot_win(alg_widget self, const TabState& s, int32_t index, alg_rect* out);
void    tab_layout(alg_widget self, TabState& s);
void    tab_ensure_visible(alg_widget self, TabState& s, int32_t index);
void    tab_step_scroll(alg_widget self, TabState& s, int32_t delta);
int32_t tab_find_adjacent_row(const TabState& s, int32_t cur, int32_t dir);
void    tab_pill_goal(TabState& s, int32_t index, float& x, float& y, float& w, float& h);
void    tab_apply_pages(alg_widget self, TabState& s);
void    tab_settle(alg_widget self, TabState& s);
void    tab_select(alg_widget self, TabState& s, int32_t index, bool fire_callback = true);
int32_t tab_move_page_internal(alg_widget self, TabState& s, int32_t from_index,
                               int32_t to_index, bool fire_cb);
int32_t tab_arrow_at(alg_widget self, const TabState& s, float x, float y);
int32_t tab_index_at(alg_widget self, const TabState& s, float x, float y);

// ---------------------------------------------------------------- 绘制（tab_ctl_paint.cpp）
int32_t tab_paint(alg_widget self, TabState* s, const alg_widget_event_info* info);

} // namespace algui::tab
