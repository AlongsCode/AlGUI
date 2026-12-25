#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "extras_components.h"
#include "shared/bar_reflection.h"
#include "shared/extras_draw.h"
#include "shared/extras_util.h"
#include "shared/surface_color.h"
#include "shared/utf8.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace {

// 工具栏和状态栏。
constexpr uint32_t kBarMagic = 0x42415221u;   // 'BAR!'
constexpr int32_t  kBarKindToolbar = 0;
constexpr int32_t  kBarKindStatus = 1;

constexpr alg_color kBarBg          {246, 247, 249, 255};
constexpr alg_color kBarLine        {216, 222, 230, 255};
constexpr alg_color kBarHover       {228, 232, 240, 255};
constexpr alg_color kBarChecked     {222, 230, 248, 255};
constexpr alg_color kBarCheckedDark {59, 51, 96, 255};
constexpr alg_color kBarText        {40, 44, 52, 255};
constexpr alg_color kBarSep         {206, 212, 222, 255};

/// 判断工具条当前是否处于深色表面（用于未显式设置 ALGUI_STYLE_BAR_CHECKED 时的兜底选色）。
bool bar_is_dark_surface(alg_widget self) {
    const alg_color bg = alg_widget_style_color(self, ALGUI_STYLE_BAR_BG, kBarBg, ALG_STYLE_ANY_STATE);
    if (bg.a >= 128) {
        return algui::extras::is_dark_surface(bg);
    }
    const alg_color fg = alg_widget_style_color(self, ALGUI_STYLE_BAR_TEXT, kBarText, ALG_STYLE_ANY_STATE);
    return algui::extras::color_luma(fg) > 150;
}

struct BarItem {
    int32_t     kind = ALGUI_TOOL_ITEM_BUTTON;
    std::string text;
    alg_image  icon =  0;
    alg_rect    icon_region{};
    int32_t     command = 0;
    int32_t     flags = 0;
    float       width = 0.0f;      ///< >0 = 固定宽；<=0 = 按内容（SPACER 时 = 弹簧）
    uint32_t    sb_flags = 0u;     ///< 状态栏：ALGUI_SBT_* 标志位
    std::string tip;               ///< 状态栏：独立气泡提示（SB_SETTIPTEXT）
    bool        truncated = false; ///< 内容截断时自动显示提示
    // 布局产物（bar_layout 写；绘制/命中/查询读）
    alg_rect    rect{};            ///< 窗口坐标
    int32_t     shown = 1;         ///< 0 = 放不下（被收进 » 菜单）
    alg_widget menu =  0;    ///< 下拉按钮绑定的 algui.menu（库不拥有）
};

constexpr float kToolDropdownArrowW = 14.0f;

struct BarState {
    uint32_t magic = 0;
    std::unique_ptr<algui::extras::BarReflection> reflection;
    int32_t  kind = kBarKindToolbar;
    std::vector<BarItem> items;
    int32_t  hot = -1;             ///< 工具栏：悬停/键盘当前项；状态栏：悬停面板（-2 = 无）
    int32_t  hot_dropdown = 0;     ///< 工具栏：悬停在分体下拉箭头区
    int32_t  pressed = -1;         ///< 仅在同一项按下并释放才算单击
    int32_t  hidden = 0;           ///< 被收进 » 菜单的项数
    int32_t  overflow_hot = 0;     ///< » 按钮悬停
    alg_rect overflow_rect{};
    alg_widget overflow_menu =  0;   ///< 溢出菜单（懒建，挂在窗口根上）
    algui_toolbar_command_fn on_command = nullptr;
    void*    command_user = nullptr;
    algui_toolbar_dropdown_fn on_dropdown = nullptr;
    void*    dropdown_user = nullptr;
    BarItem  simple_panel;         ///< Simple 单格模式面板（独立于 items[]，索引 ALGUI_SB_SIMPLEID）
    bool     simple_mode = false;  ///< SB_SIMPLE / SB_ISSIMPLE
    alg_rect grip_rect{};          ///< 右下角尺寸握把矩形（最大化或关闭时为空）
    algui_status_bar_click_fn on_sb_click = nullptr;
    void*    sb_click_user = nullptr;
};

struct StatusColumns {
    std::string seg[3];
    bool        has[3] = {false, false, false};
    int32_t     icon_fallback_col = 0;
};

// 除制表符外，将空格以下的控制字符按空格处理。
std::string statusbar_sanitize(std::string_view src) {
    std::string out;
    out.reserve(src.size());
    for (char ch : src) {
        const unsigned char uc = static_cast<unsigned char>(ch);
        out.push_back((uc < 0x20u && ch != '\t') ? ' ' : ch);
    }
    return out;
}

// 制表符依次分隔左、中、右三栏。禁用解析时整段文本靠左排列。
StatusColumns statusbar_split_columns(const BarItem& it) {
    StatusColumns cols;
    const std::string clean = statusbar_sanitize(it.text);
    if (clean.empty()) return cols;
    if ((it.sb_flags & ALGUI_SBT_NOTABPARSING) != 0u) {
        cols.seg[0] = clean;
        cols.has[0] = true;
        return cols;
    }
    size_t pos = 0;
    for (int32_t col = 0; col < 3 && pos < clean.size(); ++col) {
        if (clean[pos] == '\t' && col <= 1) {
            ++pos;
            cols.icon_fallback_col = std::min(2, col + 1);
            continue;
        }
        const size_t tab = clean.find('\t', pos);
        const size_t end = (tab == std::string::npos) ? clean.size() : tab;
        cols.seg[col] = clean.substr(pos, end - pos);
        cols.has[col] = !cols.seg[col].empty();
        if (tab == std::string::npos) break;
        pos = tab + 1;
    }
    return cols;
}

/// 项自己的视觉状态：禁用 > 按下 > 选中 > 悬停 > 正常（与内核裁决同一套顺序）
int32_t bar_item_state(const BarState& s, const BarItem& it, int32_t index) {
    if ((it.flags & ALGUI_TOOL_ITEM_DISABLED) != 0) return ALG_STATE_DISABLED;
    if (s.pressed == index && s.hot == index) return ALG_STATE_PRESSED;
    if ((it.flags & ALGUI_TOOL_ITEM_CHECKED) != 0) return ALG_STATE_CHECKED;
    if (s.hot == index) return ALG_STATE_HOVER;
    return ALG_STATE_NORMAL;
}

// 工具栏根据内容计算自然宽度，状态栏优先使用指定的宽度。
bool bar_item_is_whole_dd(const BarItem& it) {
    return it.kind == ALGUI_TOOL_ITEM_BUTTON && (it.flags & ALGUI_TOOL_ITEM_WHOLEDROPDOWN) != 0;
}

bool bar_item_is_split_dd(const BarItem& it) {
    return it.kind == ALGUI_TOOL_ITEM_BUTTON &&
           (it.flags & ALGUI_TOOL_ITEM_DROPDOWN) != 0 &&
           (it.flags & ALGUI_TOOL_ITEM_WHOLEDROPDOWN) == 0;
}

bool bar_item_has_dd(const BarItem& it) {
    return bar_item_is_split_dd(it) || bar_item_is_whole_dd(it);
}

bool bar_item_dd_rect(const BarItem& it, alg_rect* out) {
    if (!it.shown || it.rect.w <= 0.0f) return false;
    if (bar_item_is_whole_dd(it)) {
        if (out != nullptr) *out = it.rect;
        return true;
    }
    if (bar_item_is_split_dd(it)) {
        const float aw = std::min(kToolDropdownArrowW, it.rect.w);
        if (out != nullptr) {
            *out = alg_rect{it.rect.x + it.rect.w - aw, it.rect.y, aw, it.rect.h};
        }
        return true;
    }
    return false;
}

bool icon_only(alg_widget self, const BarItem& item) {
    return item.icon && style_num(self, ALGUI_STYLE_TOOLBAR_ICON_ONLY, 0) != 0;
}

float bar_measure(alg_widget self, BarState& s, const BarItem& it) {
    const float pad = style_num(self, ALGUI_STYLE_BAR_ITEM_PAD, 10.0f);
    if (s.kind == kBarKindToolbar) {
        if (it.kind == ALGUI_TOOL_ITEM_SEPARATOR) {
            return style_num(self, ALGUI_STYLE_BAR_SEPARATOR, 9.0f);
        }
        if (it.kind == ALGUI_TOOL_ITEM_SPACER) return it.width > 0.0f ? it.width : 0.0f;
    } else if (it.width > 0.0f) {
        return it.width;                       // 状态栏定宽面板
    }
    alg_window win = alg_widget_window(self);
    const float gap = style_num(self, ALGUI_STYLE_BAR_ITEM_GAP, 6.0f);
    float text_w = 0.0f;
    if (win != 0 && !it.text.empty() && !icon_only(self, it)) {
        if (s.kind == kBarKindStatus && (it.sb_flags & ALGUI_SBT_NOTABPARSING) == 0u &&
            it.text.find('\t') != std::string::npos) {
            const StatusColumns cols = statusbar_split_columns(it);
            int32_t non_empty = 0;
            for (int32_t c = 0; c < 3; ++c) {
                if (!cols.has[c]) continue;
                if (non_empty > 0) text_w += gap;
                text_w += alg_window_measure_text(win, self, cols.seg[c].c_str(), 0.0f).w;
                ++non_empty;
            }
        } else {
            const std::string clean =
                (s.kind == kBarKindStatus) ? statusbar_sanitize(it.text) : it.text;
            text_w = alg_window_measure_text(win, self, clean.c_str(), 0.0f).w;
        }
    }
    float icon_w = 0.0f;
    if (it.icon != 0) {
        icon_w = it.icon_region.w > 0 ? it.icon_region.w : alg_image_size(it.icon).w;
        if (icon_w <= 0.0f) icon_w = 16.0f;
    }
    float w = pad * 2.0f + text_w + icon_w;
    if (icon_w > 0.0f && text_w > 0.0f) w += gap;
    if (s.kind == kBarKindToolbar && bar_item_has_dd(it)) w += kToolDropdownArrowW;
    return w;
}

/// 是不是"弹簧"（工具栏的空弹簧 / 状态栏的 spring 面板）
bool bar_item_springs(const BarState& s, const BarItem& it) {
    if (s.kind == kBarKindToolbar) {
        return it.kind == ALGUI_TOOL_ITEM_SPACER && it.width <= 0.0f;
    }
    return it.width <= 0.0f && it.command == -1;   // 状态栏：add_spring 打的标记
}

/// 结算一次布局（几何只算一处：绘制/命中/查询/溢出菜单全读它）。
/// 工具栏：算自然宽 → 放不下就留出 » 的宽度、把放不下的项标记为 hidden → 弹簧吃剩余。
/// 状态栏：定宽/按内容 + 弹簧平分剩余；不隐藏（超宽由控件裁剪兜住）。
void bar_layout(alg_widget self, BarState& s) {
    const alg_rect body = alg_widget_get_bounds(self);
    const int32_t n = static_cast<int32_t>(s.items.size());
    s.hidden = 0;
    s.overflow_rect = alg_rect{};
    s.grip_rect = alg_rect{};

    float avail = body.w;
    if (s.kind == kBarKindStatus) {
        // 仅当窗口未最大化且启用尺寸握把时预留拖动区。
        const bool want_grip = style_num(self, ALGUI_STYLE_STATUSBAR_SIZE_GRIP, 0.0f) != 0.0f;
        alg_window win = alg_widget_window(self);
        const bool maximized = (win != 0 && alg_window_is_maximized(win) != 0);
        if (want_grip && !maximized && body.w > 12.0f && body.h >= 8.0f) {
            const float grip_w = std::clamp(std::floor(body.h * 0.65f), 12.0f, 16.0f);
            s.grip_rect = alg_rect{body.x + body.w - grip_w, body.y, grip_w, body.h};
            avail = std::max(0.0f, body.w - grip_w);
        }
        s.simple_panel.rect = alg_rect{body.x, body.y, avail, body.h};
        s.simple_panel.shown = 1;
    }
    if (n <= 0) return;

    float natural = 0.0f;
    int32_t springs = 0;
    for (int32_t i = 0; i < n; ++i) {
        const BarItem& it = s.items[static_cast<size_t>(i)];
        // 弹性项分配剩余空间，不计入自然宽度。
        if (bar_item_springs(s, it)) {
            ++springs;
            continue;
        }
        natural += bar_measure(self, s, it);
    }

    const float overflow_w = std::clamp(style_num(self, ALGUI_STYLE_BAR_OVERFLOW, 18.0f), 0.f, body.w);
    bool need_overflow = false;
    // 装不下：先看弹簧能不能吸收（剩余为负 = 吸收不了）→ 工具栏就留出 » 的位置收起尾巴。
    // 溢出按钮与弹性间距可以同时出现。
    if (s.kind == kBarKindToolbar && natural > body.w && overflow_w > 0) {
        need_overflow = true;
        avail = body.w - overflow_w;
    }
    float leftover = avail - natural;
    if (leftover < 0.0f) leftover = 0.0f;
    const float each_spring = springs > 0 ? leftover / static_cast<float>(springs) : 0.0f;

    float x = body.x;
    for (int32_t i = 0; i < n; ++i) {
        BarItem& it = s.items[static_cast<size_t>(i)];
        // 弹簧：宽度就是分到的那份（<=0 时是 0，等于没占地方）；其余项按内容量
        float w = bar_item_springs(s, it) ? each_spring : bar_measure(self, s, it);
        it.rect = alg_rect{x, body.y, w, body.h};
        it.shown = 1;
        if (need_overflow && it.kind != ALGUI_TOOL_ITEM_SPACER &&
            x + w > body.x + avail + 0.01f) {
            it.shown = 0;                      // 放不下 → 收进 » 菜单（仍然点得到）
            ++s.hidden;
        }
        x += w;
    }
    if (s.hidden > 0) {
        s.overflow_rect = alg_rect{body.x + body.w - overflow_w, body.y, overflow_w, body.h};
    }
}

// 返回命中的项。溢出按钮为 -2，其他空白为 -1。
int32_t bar_hit(alg_widget self, BarState& s, float lx, float ly) {
    const alg_rect body = alg_widget_get_bounds(self);
    const float wx = lx + body.x;
    const float wy = ly + body.y;
    if (s.overflow_rect.w > 0.0f && wx >= s.overflow_rect.x &&
        wx <= s.overflow_rect.x + s.overflow_rect.w && wy >= body.y && wy <= body.y + body.h) {
        return -2;
    }
    for (int32_t i = 0; i < static_cast<int32_t>(s.items.size()); ++i) {
        const BarItem& it = s.items[static_cast<size_t>(i)];
        if (!it.shown || it.kind == ALGUI_TOOL_ITEM_SPACER) continue;
        if (wx >= it.rect.x && wx <= it.rect.x + it.rect.w) return i;
    }
    return -1;
}

/// 条底 + 一条 1px 线（工具栏画在底边、状态栏画在顶边；两家共用）
void bar_paint_shell(alg_widget self, alg_canvas* canvas, bool line_on_top) {
    const alg_rect body = alg_widget_get_bounds(self);
    const alg_color bg = alg_widget_style_color(self, ALGUI_STYLE_BAR_BG, kBarBg,
                                                ALG_STYLE_ANY_STATE);
    const alg_color line = alg_widget_style_color(self, ALGUI_STYLE_BAR_LINE, kBarLine,
                                                  ALG_STYLE_ANY_STATE);
    if (bg.a > 0) alg_canvas_fill_rect(canvas, &body, bg);
    if (line.a > 0 && body.h > 1.0f && style_num(self, "bar-edge-line", 1) != 0) {
        const alg_rect ln{body.x, line_on_top ? body.y : body.y + body.h - 1.0f, body.w, 1.0f};
        alg_canvas_fill_rect(canvas, &ln, line);
    }
}

/// 触发某一项（点击与键盘都走这里）：可勾选项翻一下，然后报命令 id
void bar_fire(alg_widget self, BarState& s, int32_t index) {
    if (index < 0 || index >= static_cast<int32_t>(s.items.size())) return;
    BarItem& it = s.items[static_cast<size_t>(index)];
    if (it.kind != ALGUI_TOOL_ITEM_BUTTON) return;
    if ((it.flags & ALGUI_TOOL_ITEM_DISABLED) != 0) return;
    if ((it.flags & ALGUI_TOOL_ITEM_CHECKABLE) != 0) it.flags ^= ALGUI_TOOL_ITEM_CHECKED;
    alg_widget_invalidate(self);
    if (s.on_command != nullptr) s.on_command(self, it.command, s.command_user);
}

// 触发下拉菜单或回调。
void bar_fire_dropdown(alg_widget self, BarState& s, int32_t index) {
    if (index < 0 || index >= static_cast<int32_t>(s.items.size())) return;
    BarItem& it = s.items[static_cast<size_t>(index)];
    if (!it.shown || !bar_item_has_dd(it)) return;
    if ((it.flags & ALGUI_TOOL_ITEM_DISABLED) != 0) return;
    alg_widget_invalidate(self);
    if (s.on_dropdown != nullptr) {
        if (s.on_dropdown(self, index, it.command, &it.rect, s.dropdown_user) != 0) return;
    }
    if (it.menu != 0) {
        algui_menu_popup(it.menu, it.rect.x, it.rect.y + it.rect.h);
    }
}

/// 键盘在项之间走一步（跳过分隔符/空白/禁用/被收起来的项；到边界回绕）
int32_t bar_step(BarState& s, int32_t from, int32_t dir) {
    const int32_t n = static_cast<int32_t>(s.items.size());
    if (n <= 0) return -1;
    const int32_t start = (from < 0 || from >= n) ? (dir > 0 ? -1 : n) : from;
    for (int32_t k = 1; k <= n; ++k) {
        int32_t idx = start + dir * k;
        idx %= n;
        if (idx < 0) idx += n;
        const BarItem& it = s.items[static_cast<size_t>(idx)];
        if (it.kind != ALGUI_TOOL_ITEM_BUTTON || !it.shown) continue;
        if ((it.flags & ALGUI_TOOL_ITEM_DISABLED) != 0) continue;
        return idx;
    }
    return -1;
}

void ALG_CALL bar_overflow_pick(alg_widget /*menu*/, int32_t item, void* user);

// 每次打开时按当前不可见项重建溢出菜单。
void bar_popup_overflow(alg_widget self, BarState& s) {
    auto window = alg_widget_window(self);
    auto root = alg_window_root(window);
    if (!root) return;
    if (s.overflow_menu && alg_widget_window(s.overflow_menu) != window) {
        alg_widget_destroy(s.overflow_menu);
        s.overflow_menu = 0;
    }
    if (s.overflow_menu == 0) {
        const alg_rect holder{0.0f, 0.0f, 1.0f, 1.0f};   // 条目容器不显示，弹出才建视图
        s.overflow_menu = alg_widget_create_ex(root, "algui.menu", &holder);
        if (s.overflow_menu == 0) return;
        algui_menu_on_pick(s.overflow_menu, &bar_overflow_pick, alg_widget_to_user(self));
    }
    for (const char* name : {ALGUI_STYLE_MENU_BG, ALGUI_STYLE_MENU_BORDER, ALGUI_STYLE_MENU_TEXT,
                             ALGUI_STYLE_MENU_HOVER, ALGUI_STYLE_MENU_DISABLED}) {
        const alg_color color = alg_widget_style_color(self, name, {0,0,0,0}, ALG_STYLE_ANY_STATE);
        if (color.a) alg_widget_set_style_color_all(s.overflow_menu, name, color);
    }
    algui_menu_clear(s.overflow_menu);
    for (int32_t i = 0; i < static_cast<int32_t>(s.items.size()); ++i) {
        const BarItem& it = s.items[static_cast<size_t>(i)];
        if (it.shown || it.kind != ALGUI_TOOL_ITEM_BUTTON) continue;
        algui_menu_add_item(s.overflow_menu, -1, it.text.c_str(), it.flags & ALGUI_TOOL_ITEM_DISABLED ? ALGUI_MENU_ITEM_DISABLED : 0);
    }
    algui_menu_popup(s.overflow_menu, s.overflow_rect.x,
                     s.overflow_rect.y + s.overflow_rect.h);
}

void ALG_CALL bar_overflow_pick(alg_widget /*menu*/, int32_t item, void* user) {
    auto self = alg_widget_from_user(user);
    auto* s = static_cast<BarState*>(state_of(self, kBarMagic));
    if (s == nullptr) return;
    // 菜单条目是按"被收起来的项的出现顺序"加的，所以要换算回项索引
    int32_t seen = -1;
    for (int32_t i = 0; i < static_cast<int32_t>(s->items.size()); ++i) {
        const BarItem& it = s->items[static_cast<size_t>(i)];
        if (it.shown || it.kind != ALGUI_TOOL_ITEM_BUTTON) continue;
        if (++seen == item) {
            bar_fire(self, *s, i);
            return;
        }
    }
}

/// 工具项的绘制（状态底 + 图标 + 文字；分隔符画一条竖线）
void bar_paint_tool_item(alg_widget self, alg_canvas* canvas, BarState& s, int32_t index) {
    BarItem& it = s.items[static_cast<size_t>(index)];
    if (!it.shown) return;
    const float pad = style_num(self, ALGUI_STYLE_BAR_ITEM_PAD, 10.0f);
    const float gap = style_num(self, ALGUI_STYLE_BAR_ITEM_GAP, 6.0f);
    if (it.kind == ALGUI_TOOL_ITEM_SEPARATOR) {
        const alg_color sep = alg_widget_style_color(self, ALGUI_STYLE_BAR_LINE, kBarSep,
                                                     ALG_STYLE_ANY_STATE);
        if (sep.a > 0) {
            const bool compact = style_num(self, ALGUI_STYLE_TOOLBAR_ICON_ONLY, 0) != 0;
            const float pad_y = compact ? 5.0f : 4.0f;
            const alg_rect ln{std::floor(it.rect.x + it.rect.w * 0.5f), it.rect.y + pad_y,
                              1.f, std::max(0.f, it.rect.h - pad_y * 2.0f)};
            alg_canvas_fill_rect(canvas, &ln, sep);
        }
        return;
    }
    if (it.kind == ALGUI_TOOL_ITEM_SPACER) return;

    const int32_t slot = bar_item_state(s, it, index);
    const bool disabled = (it.flags & ALGUI_TOOL_ITEM_DISABLED) != 0;
    const bool dark_bar = (slot == ALG_STATE_CHECKED) ? bar_is_dark_surface(self) : false;
    alg_color bg{0, 0, 0, 0};
    if (slot == ALG_STATE_PRESSED || slot == ALG_STATE_HOVER) {
        bg = alg_widget_style_color(self, ALGUI_STYLE_BAR_HOVER, kBarHover, slot);
    } else if (slot == ALG_STATE_CHECKED) {
        bg = alg_widget_style_color(self, ALGUI_STYLE_BAR_CHECKED,
                                    dark_bar ? kBarCheckedDark : kBarChecked, slot);
        if (s.hot == index && bg.a > 0) {
            const int delta = dark_bar ? 10 : -8;
            bg.r = static_cast<uint8_t>(std::clamp(static_cast<int>(bg.r) + delta, 0, 255));
            bg.g = static_cast<uint8_t>(std::clamp(static_cast<int>(bg.g) + delta, 0, 255));
            bg.b = static_cast<uint8_t>(std::clamp(static_cast<int>(bg.b) + delta, 0, 255));
        }
    }
    const bool has_dd = bar_item_has_dd(it);
    const bool split_dd = bar_item_is_split_dd(it);
    const float dd_reserve = has_dd ? kToolDropdownArrowW : 0.0f;
    const float radius = style_num(self, ALG_STYLE_BORDER_RADIUS, 4.0f);
    const float pill_inset_y = (it.rect.h >= 16.0f) ? 2.0f : 0.0f;
    const alg_rect pill_box{it.rect.x + 1.0f, it.rect.y + pill_inset_y,
                            std::max(0.0f, it.rect.w - 2.0f),
                            std::max(0.0f, it.rect.h - pill_inset_y * 2.0f)};
    if (bg.a > 0 && pill_box.w > 0.0f && pill_box.h > 0.0f) {
        if (split_dd && (slot == ALG_STATE_HOVER || slot == ALG_STATE_PRESSED) &&
            pill_box.w > kToolDropdownArrowW + 2.0f) {
            // 分体按钮按主区和箭头区分别高亮。
            const alg_color soft{bg.r, bg.g, bg.b, static_cast<uint8_t>((static_cast<int>(bg.a) * 55) / 100)};
            alg_canvas_fill_round_rect(canvas, &pill_box, radius, soft);
            const float split_x = std::floor(it.rect.x + it.rect.w - kToolDropdownArrowW);
            const alg_rect half_box = (s.hot_dropdown != 0)
                ? alg_rect{split_x + 1.0f, pill_box.y,
                           std::max(0.0f, pill_box.x + pill_box.w - (split_x + 1.0f)), pill_box.h}
                : alg_rect{pill_box.x, pill_box.y,
                           std::max(0.0f, split_x - pill_box.x), pill_box.h};
            if (half_box.w > 0.0f) {
                alg_canvas_fill_round_rect(canvas, &half_box, std::min(radius, 3.0f), bg);
            }
        } else if (slot == ALG_STATE_CHECKED && pill_box.w > 2.0f && pill_box.h > 2.0f) {
            const alg_color sep_fallback = alg_widget_style_color(self, ALGUI_STYLE_BAR_LINE, kBarSep,
                                                                  ALG_STYLE_ANY_STATE);
            const alg_color chk_line = alg_widget_style_color(self, "bar-checked-border", sep_fallback,
                                                              ALG_STATE_CHECKED);
            if (chk_line.a > 0) {
                // 填充与 1px 描边共用心线矩形 br 与同心半径 inner_r = eff_r - 0.5，
                // 描边外缘与 pill_box 的圆角重合。
                const alg_rect br{pill_box.x + 0.5f, pill_box.y + 0.5f,
                                  pill_box.w - 1.0f, pill_box.h - 1.0f};
                const float eff_r = std::min(radius, std::min(pill_box.w, pill_box.h) * 0.5f);
                const float inner_r = std::max(0.0f, eff_r - 0.5f);
                alg_canvas_fill_round_rect(canvas, &br, inner_r, bg);
                alg_canvas_stroke_round_rect(canvas, &br, inner_r, chk_line, 1.0f);
            } else {
                alg_canvas_fill_round_rect(canvas, &pill_box, radius, bg);
            }
        } else {
            alg_canvas_fill_round_rect(canvas, &pill_box, radius, bg);
        }
    }
    // 分体按钮单独绘制右侧的下拉区域。
    if (split_dd && it.rect.w > kToolDropdownArrowW + 2.0f) {
        const alg_color sep = alg_widget_style_color(self, ALGUI_STYLE_BAR_LINE, kBarSep,
                                                     ALG_STYLE_ANY_STATE);
        if (sep.a > 0) {
            const float div_x = std::floor(it.rect.x + it.rect.w - kToolDropdownArrowW);
            const alg_rect ln{div_x, it.rect.y + 4.0f, 1.0f, std::max(0.0f, it.rect.h - 8.0f)};
            alg_canvas_fill_rect(canvas, &ln, sep);
        }
    }
    float x = it.rect.x + pad;
    if (it.icon != 0) {
        float side = it.rect.h - 8.0f;
        if (side < 12.0f) side = 12.0f;
        const auto* region = it.icon_region.w > 0 ? &it.icon_region : nullptr;
        if (region) side = std::min(side, region->h);
        const alg_rect ir{x, it.rect.y + (it.rect.h - side) * 0.5f, side, side};
        alg_canvas_draw_image_rect(canvas, it.icon, &ir, region, disabled ? 110 : 255);
        x += side + (it.text.empty() ? 0.0f : gap);
    }
    const alg_color fg = alg_widget_style_color(self, ALGUI_STYLE_BAR_TEXT, kBarText, slot);
    if (!it.text.empty() && !icon_only(self, it)) {
        alg_rect tr{x, it.rect.y, it.rect.x + it.rect.w - dd_reserve - pad - x, it.rect.h};
        if (tr.w > 0.0f) {
            alg_canvas_draw_text(canvas, self, it.text.c_str(), &tr, fg, ALG_ALIGN_LEFT,
                                 ALG_VALIGN_MIDDLE);
        }
    }
    if (has_dd) {
        const float aw = std::min(kToolDropdownArrowW, it.rect.w);
        const float cx = it.rect.x + it.rect.w - aw * 0.5f;
        const float cy = it.rect.y + it.rect.h * 0.5f;
        draw_fluent_chevron(canvas, cx, cy, 3, 3.6f, 1.35f, fg);
    }
}

/// » 按钮：现代 Fluent 折线或图标模式三点
void bar_paint_overflow(alg_widget self, alg_canvas* canvas, BarState& s) {
    if (s.overflow_rect.w <= 0.0f) return;
    const alg_rect& r = s.overflow_rect;
    if (s.overflow_hot) {
        const float inset_y = (r.h >= 16.0f) ? 2.0f : 0.0f;
        alg_rect box{r.x + 1.0f, r.y + inset_y, std::max(0.0f, r.w - 2.0f),
                     std::max(0.0f, r.h - inset_y * 2.0f)};
        alg_canvas_fill_round_rect(canvas, &box,
                                   style_num(self, ALG_STYLE_BORDER_RADIUS, 4.0f),
                                   alg_widget_style_color(self, ALGUI_STYLE_BAR_HOVER, kBarHover,
                                                          ALG_STATE_HOVER));
    }
    const alg_color fg = alg_widget_style_color(self, ALGUI_STYLE_BAR_TEXT, kBarText,
                                                ALG_STYLE_ANY_STATE);
    const float cx = r.x + r.w * 0.5f;
    const float cy = r.y + r.h * 0.5f;
    if (style_num(self, ALGUI_STYLE_TOOLBAR_ICON_ONLY, 0) != 0 && r.w >= 10) {
        for (float offset : {-4.f, 0.f, 4.f}) {
            const alg_rect dot{std::floor(cx + offset - 1), std::floor(cy - 1), 2, 2};
            alg_canvas_fill_round_rect(canvas, &dot, 1, fg);
        }
        return;
    }
    const float arm = std::min(3.8f, r.w * 0.4f);
    draw_fluent_chevron(canvas, cx, cy, 3, arm, 1.35f, fg);
}

int32_t ALG_CALL toolbar_proc(alg_widget self, int32_t event,
                              const alg_widget_event_info* info, void* /*user*/) {
    auto raw = alg_widget_user_data(self);
    if (raw == nullptr) return 0;
    if (event == ALG_WE_INIT) {
        auto* fresh = new (raw) BarState();
        fresh->magic = kBarMagic;
        fresh->kind = kBarKindToolbar;
        return 1;
    }
    auto* s = static_cast<BarState*>(raw);
    if (event == ALG_WE_DESTROY) {
        if (s->magic == kBarMagic) s->~BarState();
        return 0;
    }
    if (s->magic != kBarMagic) return 0;

    switch (event) {
        case ALG_WE_PAINT: {
            alg_canvas* canvas = info->canvas;
            if (canvas == nullptr) return 0;
            bar_layout(self, *s);
            bar_paint_shell(self, canvas, /*line_on_top=*/false);
            for (int32_t i = 0; i < static_cast<int32_t>(s->items.size()); ++i) {
                bar_paint_tool_item(self, canvas, *s, i);
            }
            bar_paint_overflow(self, canvas, *s);
            const auto focus = alg_widget_style_color(self, "bar-focus-outline", {0,0,0,0}, ALG_STYLE_ANY_STATE);
            if (focus.a && alg_window_focused_widget(alg_widget_window(self)) == self) {
                auto box = alg_widget_get_bounds(self);
                if (box.w > 2 && box.h > 2) {
                    box.x += .5f;
                    box.y += .5f;
                    box.w -= 1;
                    box.h -= 1;
                    alg_canvas_stroke_round_rect(canvas, &box,
                        style_num(self, ALG_STYLE_BORDER_RADIUS, 6.f), focus, 1);
                }
            }
            return 1;
        }

        case ALG_WE_FOCUS_IN:
        case ALG_WE_FOCUS_OUT:
            if (event == ALG_WE_FOCUS_OUT) {
                s->hot = -1;
                s->pressed = -1;
                s->overflow_hot = 0;
            }
            alg_widget_invalidate(self);
            return 0;

        case ALG_WE_POINTER_MOVE: {
            bar_layout(self, *s);
            const alg_rect body = alg_widget_get_bounds(self);
            const int32_t hit = bar_hit(self, *s, info->x, info->y);
            const int32_t hot = hit >= 0 ? hit : -1;
            const int32_t ov = (hit == -2) ? 1 : 0;
            int32_t hot_dd = 0;
            if (hot >= 0) {
                alg_rect ddr{};
                const float wx = body.x + info->x;
                if (bar_item_dd_rect(s->items[static_cast<size_t>(hot)], &ddr) &&
                    wx >= ddr.x && wx <= ddr.x + ddr.w) {
                    hot_dd = 1;
                }
            }
            if (hot != s->hot || ov != s->overflow_hot || hot_dd != s->hot_dropdown) {
                if (style_num(self, ALGUI_STYLE_TOOLBAR_ICON_ONLY, 0) != 0) {
                    const char* tip = nullptr;
                    alg_rect anchor{};
                    if (ov) {
                        tip = "更多命令";
                        anchor = s->overflow_rect;
                    } else if (hot >= 0 && !s->items[static_cast<size_t>(hot)].text.empty()) {
                        tip = s->items[static_cast<size_t>(hot)].text.c_str();
                        anchor = s->items[static_cast<size_t>(hot)].rect;
                    }
                    if (tip == nullptr) {
                        algui_tooltip_detach(self);
                    } else {
                        // 提示锚定到当前悬停的按钮（而不是整条工具条），弹出位置才贴着鼠标指向的图标。
                        algui_tooltip_update_part(self, tip, &anchor);
                    }
                }
                s->hot = hot;
                s->hot_dropdown = hot_dd;
                s->overflow_hot = ov;
                alg_widget_invalidate(self);
            }
            return 1;
        }

        case ALG_WE_POINTER_LEAVE:
            if (style_num(self, ALGUI_STYLE_TOOLBAR_ICON_ONLY, 0) != 0) algui_tooltip_detach(self);
            if (s->hot != -1 || s->overflow_hot != 0 || s->hot_dropdown != 0) {
                s->hot = -1;
                s->hot_dropdown = 0;
                s->overflow_hot = 0;
                alg_widget_invalidate(self);
            }
            return 0;

        case ALG_WE_POINTER_DOWN: {
            bar_layout(self, *s);
            const alg_rect body = alg_widget_get_bounds(self);
            const int32_t hit = bar_hit(self, *s, info->x, info->y);
            s->pressed = hit >= 0 ? hit : -1;
            if (hit == -2) {
                bar_popup_overflow(self, *s);      // »：按下即弹（与菜单条同一套手感）
                return 1;
            }
            if (hit >= 0) {
                const BarItem& it = s->items[static_cast<size_t>(hit)];
                alg_rect ddr{};
                const float wx = body.x + info->x;
                // 整体下拉和分体按钮的箭头区域都在按下时打开。
                if ((it.flags & ALGUI_TOOL_ITEM_DISABLED) == 0 &&
                    bar_item_dd_rect(it, &ddr) && wx >= ddr.x && wx <= ddr.x + ddr.w) {
                    s->pressed = -1;
                    bar_fire_dropdown(self, *s, hit);
                    return 1;
                }
                alg_widget_invalidate(self);
                return 1;
            }
            return 0;
        }

        case ALG_WE_POINTER_UP: {
            const int32_t pressed = s->pressed;
            s->pressed = -1;
            if (pressed < 0) return 0;
            bar_layout(self, *s);
            const int32_t hit = bar_hit(self, *s, info->x, info->y);
            alg_widget_invalidate(self);
            // 按下和释放时必须命中同一项。
            if (hit != pressed) return 1;
            bar_fire(self, *s, pressed);
            return 1;
        }

        case ALG_WE_KEY_DOWN: {
            bar_layout(self, *s);
            if (s->items.empty()) return 0;
            if (info->key == ALG_KEY_LEFT || info->key == ALG_KEY_RIGHT) {
                const int32_t dir = info->key == ALG_KEY_RIGHT ? 1 : -1;
                const int32_t next = bar_step(*s, s->hot, dir);
                if (next >= 0 && next != s->hot) {
                    s->hot = next;
                    alg_widget_invalidate(self);
                }
                return 1;
            }
            if (info->key == ALG_KEY_HOME || info->key == ALG_KEY_END) {
                // Home 从头往后找第一个可停的；End 从尾往前找
                const int32_t next = info->key == ALG_KEY_HOME ? bar_step(*s, -1, 1)
                                                               : bar_step(*s, 0, -1);
                if (next >= 0) {
                    s->hot = next;
                    alg_widget_invalidate(self);
                }
                return 1;
            }
            if (info->key == ALG_KEY_DOWN) {
                if (s->hot >= 0 && s->hot < static_cast<int32_t>(s->items.size()) &&
                    bar_item_has_dd(s->items[static_cast<size_t>(s->hot)])) {
                    bar_fire_dropdown(self, *s, s->hot);
                    return 1;
                }
                return 0;
            }
            if (info->key == ALG_KEY_ENTER || info->key == ALG_KEY_SPACE) {
                if (s->hot >= 0 && s->hot < static_cast<int32_t>(s->items.size()) &&
                    bar_item_is_whole_dd(s->items[static_cast<size_t>(s->hot)])) {
                    bar_fire_dropdown(self, *s, s->hot);
                    return 1;
                }
                bar_fire(self, *s, s->hot);       // 键盘触发与点击同一条路
                return 1;
            }
            return 0;
        }

        default:
            return 0;
    }
}

BarItem* statusbar_panel_ptr(BarState& s, int32_t panel_id) {
    if (s.kind != kBarKindStatus) return nullptr;
    if (panel_id == ALGUI_SB_SIMPLEID) return &s.simple_panel;
    if (panel_id >= 0 && panel_id < static_cast<int32_t>(s.items.size())) {
        return &s.items[static_cast<size_t>(panel_id)];
    }
    return nullptr;
}

int32_t statusbar_hit(alg_widget self, BarState& s, float lx, float ly) {
    bar_layout(self, s);
    const alg_rect body = alg_widget_get_bounds(self);
    const float wx = lx + body.x;
    const float wy = ly + body.y;
    if (wx < body.x || wx > body.x + body.w || wy < body.y || wy > body.y + body.h) {
        return ALGUI_SB_HITTEST_NOITEM;
    }
    if (s.grip_rect.w > 0.0f && wx >= s.grip_rect.x) {
        return ALGUI_SB_HITTEST_NOITEM;
    }
    if (s.simple_mode) {
        return s.simple_panel.rect.w > 0.0f ? ALGUI_SB_SIMPLEID : ALGUI_SB_HITTEST_NOITEM;
    }
    const float max_x = s.grip_rect.w > 0.0f ? s.grip_rect.x : (body.x + body.w);
    const int32_t n = static_cast<int32_t>(s.items.size());
    for (int32_t i = 0; i < n; ++i) {
        const BarItem& it = s.items[static_cast<size_t>(i)];
        if (it.rect.w <= 0.0f) continue;
        const float right = std::min(it.rect.x + it.rect.w, max_x);
        if (wx >= it.rect.x && (wx < right || (i + 1 == n && wx <= right))) {
            return i;
        }
    }
    return ALGUI_SB_HITTEST_NOITEM;
}

// 文字被裁剪或只有图标时显示提示。
bool statusbar_compute_truncated(alg_widget self, const BarItem& it) {
    if (it.rect.w <= 0.0f) return false;
    if (it.icon != 0 && it.text.empty()) return true;
    if (it.text.empty()) return false;
    alg_window win = alg_widget_window(self);
    if (win == 0) return false;
    const float pad = style_num(self, ALGUI_STYLE_BAR_ITEM_PAD, 10.0f);
    const float gap = style_num(self, ALGUI_STYLE_BAR_ITEM_GAP, 6.0f);
    const float inner_w = std::max(0.0f, it.rect.w - pad * 2.0f);
    const float icon_side = 16.0f;
    const StatusColumns cols = statusbar_split_columns(it);
    bool icon_used = false;
    for (int32_t col = 0; col < 3; ++col) {
        if (!cols.has[col]) continue;
        const bool attach_icon = (!icon_used && it.icon != 0 && it.rect.h >= icon_side + 4.0f);
        const float reserve = attach_icon ? (icon_side + gap) : 0.0f;
        const float tw = alg_window_measure_text(win, self, cols.seg[col].c_str(), 0.0f).w;
        if (reserve + tw > inner_w + 0.5f) return true;
        if (attach_icon) icon_used = true;
    }
    return false;
}

std::string statusbar_auto_tip_text(const BarItem& it) {
    if ((it.sb_flags & ALGUI_SBT_NOTABPARSING) != 0u) {
        return statusbar_sanitize(it.text);
    }
    const StatusColumns cols = statusbar_split_columns(it);
    std::string joined;
    for (int32_t col = 0; col < 3; ++col) {
        if (!cols.has[col]) continue;
        if (!joined.empty()) joined += "  ";
        joined += cols.seg[col];
    }
    return joined;
}

void statusbar_sync_tooltip(alg_widget self, BarState& s, int32_t panel_id) {
    BarItem* it = statusbar_panel_ptr(s, panel_id);
    if (it == nullptr) {
        algui_tooltip_detach(self);
        return;
    }
    std::string tip = it->tip;
    if (tip.empty() && style_num(self, ALGUI_STYLE_STATUSBAR_AUTO_TIP, 1.0f) != 0.0f) {
        it->truncated = statusbar_compute_truncated(self, *it);
        if (it->truncated) tip = statusbar_auto_tip_text(*it);
    }
    if (tip.empty()) {
        algui_tooltip_detach(self);
        return;
    }
    alg_rect anchor = it->rect;
    if (s.grip_rect.w > 0.0f && anchor.x + anchor.w > s.grip_rect.x) {
        anchor.w = std::max(0.0f, s.grip_rect.x - anchor.x);
    }
    algui_tooltip_update_part(self, tip.c_str(), &anchor);
}

void statusbar_paint_panel(alg_widget self, alg_canvas* canvas, BarState& s, BarItem& it,
                           int32_t panel_id, bool is_last, alg_color panel_bg, alg_color line,
                           alg_color fg) {
    if (it.rect.w <= 0.0f || it.rect.h <= 0.0f) return;
    if (panel_bg.a > 0) {
        alg_canvas_fill_rect(canvas, &it.rect, panel_bg);
    }
    // 仅注册点击回调时显示悬停和按下反馈。
    if (s.on_sb_click != nullptr && s.hot == panel_id) {
        const int32_t slot = (s.pressed == panel_id) ? ALG_STATE_PRESSED : ALG_STATE_HOVER;
        const alg_color hover = alg_widget_style_color(self, ALGUI_STYLE_BAR_HOVER, kBarHover, slot);
        if (hover.a > 0 && it.rect.w > 4.0f && it.rect.h > 4.0f) {
            const alg_rect hbox{it.rect.x + 2.0f, it.rect.y + 2.0f,
                                it.rect.w - 4.0f, it.rect.h - 4.0f};
            alg_canvas_fill_round_rect(canvas, &hbox, 3.0f, hover);
        }
    }
    const bool no_borders = (it.sb_flags & ALGUI_SBT_NOBORDERS) != 0u;
    const bool has_bevel = !no_borders &&
                           ((it.sb_flags & (ALGUI_SBT_SUNKEN | ALGUI_SBT_POPOUT)) != 0u);
    if (has_bevel) {
        const alg_rect b{std::floor(it.rect.x) + 1.0f, std::floor(it.rect.y) + 2.0f,
                         std::max(0.0f, std::floor(it.rect.w) - 2.0f),
                         std::max(0.0f, std::floor(it.rect.h) - 4.0f)};
        if (b.w >= 3.0f && b.h >= 3.0f) {
            const bool popout = (it.sb_flags & ALGUI_SBT_POPOUT) != 0u;
            const alg_color dark_edge{0, 0, 0, 88};
            const alg_color light_edge{255, 255, 255, 130};
            const alg_color tl = popout ? light_edge : dark_edge;
            const alg_color br = popout ? dark_edge : light_edge;
            const alg_rect top_ln{b.x, b.y, b.w, 1.0f};
            const alg_rect left_ln{b.x, b.y, 1.0f, b.h};
            const alg_rect bot_ln{b.x, b.y + b.h - 1.0f, b.w, 1.0f};
            const alg_rect right_ln{b.x + b.w - 1.0f, b.y, 1.0f, b.h};
            alg_canvas_fill_rect(canvas, &top_ln, tl);
            alg_canvas_fill_rect(canvas, &left_ln, tl);
            alg_canvas_fill_rect(canvas, &bot_ln, br);
            alg_canvas_fill_rect(canvas, &right_ln, br);
        }
    }

    const float pad = style_num(self, ALGUI_STYLE_BAR_ITEM_PAD, 10.0f);
    const float gap = style_num(self, ALGUI_STYLE_BAR_ITEM_GAP, 6.0f);
    const float icon_side = 16.0f;
    const float inner_left = it.rect.x + pad;
    const float inner_right = it.rect.x + it.rect.w - pad;
    const float inner_w = std::max(0.0f, inner_right - inner_left);
    alg_window win = alg_widget_window(self);

    it.truncated = false;
    const StatusColumns cols = statusbar_split_columns(it);
    bool icon_drawn = false;
    float clip_left = inner_left;

    for (int32_t col = 0; col < 3; ++col) {
        if (!cols.has[col]) continue;
        const bool attach_icon = (!icon_drawn && it.icon != 0 && it.rect.h >= icon_side + 4.0f);
        const float tw = (win != 0)
                             ? alg_window_measure_text(win, self, cols.seg[col].c_str(), 0.0f).w
                             : 0.0f;
        const float icon_reserve = attach_icon ? (icon_side + gap) : 0.0f;
        const float total_w = icon_reserve + tw;
        const float avail_w = std::max(0.0f, inner_right - clip_left);

        float start_x = clip_left;
        if (col == 0) {
            start_x = clip_left;
        } else if (col == 1) {
            // 以整栏为居中基准，文字左边界避开图标。
            start_x = (total_w <= avail_w)
                          ? std::max(clip_left, it.rect.x + (it.rect.w - total_w) * 0.5f)
                          : clip_left;
        } else {
            start_x = (total_w <= avail_w) ? (inner_right - total_w) : clip_left;
        }

        if (total_w > avail_w + 0.5f || start_x + total_w > inner_right + 0.5f) {
            it.truncated = true;
        }

        float text_x = start_x;
        if (attach_icon && inner_w > 0.0f) {
            const alg_rect pclip{clip_left, it.rect.y, std::max(0.0f, inner_right - clip_left),
                                 it.rect.h};
            if (pclip.w > 0.0f) {
                alg_canvas_push_clip_rect(canvas, &pclip);
                const alg_rect ir{std::floor(start_x), it.rect.y + (it.rect.h - icon_side) * 0.5f,
                                  icon_side, icon_side};
                alg_canvas_draw_image_rect(canvas, it.icon, &ir, nullptr, 255);
                alg_canvas_pop_clip(canvas);
            }
            icon_drawn = true;
            text_x = start_x + icon_side + gap;
            clip_left = std::max(clip_left, text_x);
        }

        const float cl = std::max(clip_left, inner_left);
        const float cw = inner_right - cl;
        if (cw > 0.0f) {
            const alg_rect cr{cl, it.rect.y, cw, it.rect.h};
            const alg_rect tr{text_x, it.rect.y, std::max(tw + 2.0f, inner_right - text_x),
                              it.rect.h};
            alg_canvas_push_clip_rect(canvas, &cr);
            alg_canvas_draw_text(canvas, self, cols.seg[col].c_str(), &tr, fg, ALG_ALIGN_LEFT,
                                 ALG_VALIGN_MIDDLE);
            alg_canvas_pop_clip(canvas);
        }
    }

    // 只有图标时标记为需要显示提示。
    if (!icon_drawn && it.icon != 0 && it.rect.h >= icon_side + 4.0f && inner_w > 0.0f) {
        it.truncated = true;
        float ix = inner_left;
        if (cols.icon_fallback_col == 1) {
            ix = std::max(inner_left, it.rect.x + (it.rect.w - icon_side) * 0.5f);
        } else if (cols.icon_fallback_col == 2) {
            ix = std::max(inner_left, inner_right - icon_side);
        }
        const alg_rect pclip{inner_left, it.rect.y, inner_w, it.rect.h};
        alg_canvas_push_clip_rect(canvas, &pclip);
        const alg_rect ir{std::floor(ix), it.rect.y + (it.rect.h - icon_side) * 0.5f, icon_side,
                          icon_side};
        alg_canvas_draw_image_rect(canvas, it.icon, &ir, nullptr, 255);
        alg_canvas_pop_clip(canvas);
    }

    // 面板之间的竖线（现代默认：画在面板右边界上；最后一块 / NOBORDERS / 3D 边框不画）
    if (line.a > 0 && !is_last && !no_borders && !has_bevel) {
        const alg_rect ln{it.rect.x + it.rect.w - 1.0f, it.rect.y + 3.0f, 1.0f, it.rect.h - 6.0f};
        alg_canvas_fill_rect(canvas, &ln, line);
    }
}

void statusbar_paint_grip(alg_widget self, alg_canvas* canvas, const BarState& s, alg_color fg) {
    if (s.grip_rect.w <= 0.0f || s.grip_rect.h <= 0.0f) return;
    (void)self;
    const uint8_t alpha = static_cast<uint8_t>((static_cast<int>(fg.a) * 145) / 255);
    const alg_color line_c{fg.r, fg.g, fg.b, alpha};
    const float rx = std::floor(s.grip_rect.x + s.grip_rect.w) - 2.5f;
    const float by = std::floor(s.grip_rect.y + s.grip_rect.h) - 2.5f;
    // 绘制三条长度递增的 45° 斜线。
    draw_fluent_segment(canvas, rx - 2.5f, by, rx, by - 2.5f, 1.25f, line_c);
    draw_fluent_segment(canvas, rx - 5.8f, by, rx, by - 5.8f, 1.25f, line_c);
    draw_fluent_segment(canvas, rx - 9.1f, by, rx, by - 9.1f, 1.25f, line_c);
}

int32_t ALG_CALL statusbar_proc(alg_widget self, int32_t event,
                                const alg_widget_event_info* info, void* /*user*/) {
    auto raw = alg_widget_user_data(self);
    if (raw == nullptr) return 0;
    if (event == ALG_WE_INIT) {
        auto* fresh = new (raw) BarState();
        fresh->magic = kBarMagic;
        fresh->kind = kBarKindStatus;
        fresh->hot = ALGUI_SB_HITTEST_NOITEM;
        fresh->pressed = ALGUI_SB_HITTEST_NOITEM;
        alg_widget_set_clip_children(self, 1);      // 面板超宽时裁在自己里面
        return 1;
    }
    auto* s = static_cast<BarState*>(raw);
    if (event == ALG_WE_DESTROY) {
        algui_tooltip_detach(self);
        if (s->magic == kBarMagic) s->~BarState();
        return 0;
    }
    if (s->magic != kBarMagic) return 0;

    switch (event) {
        case ALG_WE_PAINT: {
            alg_canvas* canvas = info->canvas;
            if (canvas == nullptr) return 0;
            bar_layout(self, *s);
            bar_paint_shell(self, canvas, /*line_on_top=*/true);   // 状态栏的线在上面
            const alg_color panel_bg = alg_widget_style_color(
                self, ALGUI_STYLE_BAR_PANEL_BG, alg_color{0, 0, 0, 0}, ALG_STYLE_ANY_STATE);
            const alg_color line = alg_widget_style_color(self, ALGUI_STYLE_BAR_LINE, kBarLine,
                                                          ALG_STYLE_ANY_STATE);
            const alg_color fg = alg_widget_style_color(self, ALGUI_STYLE_BAR_TEXT, kBarText,
                                                        ALG_STYLE_ANY_STATE);
            const alg_rect body = alg_widget_get_bounds(self);
            const bool clip_for_grip = (s->grip_rect.w > 0.0f);
            if (clip_for_grip) {
                const alg_rect panels_clip{body.x, body.y,
                                           std::max(0.0f, body.w - s->grip_rect.w), body.h};
                alg_canvas_push_clip_rect(canvas, &panels_clip);
            }
            if (s->simple_mode) {
                statusbar_paint_panel(self, canvas, *s, s->simple_panel, ALGUI_SB_SIMPLEID,
                                      /*is_last=*/true, panel_bg, line, fg);
            } else {
                const int32_t n = static_cast<int32_t>(s->items.size());
                for (int32_t i = 0; i < n; ++i) {
                    statusbar_paint_panel(self, canvas, *s, s->items[static_cast<size_t>(i)], i,
                                          i + 1 == n, panel_bg, line, fg);
                }
            }
            if (clip_for_grip) {
                alg_canvas_pop_clip(canvas);
                statusbar_paint_grip(self, canvas, *s, fg);
            }
            return 1;
        }

        case ALG_WE_POINTER_MOVE: {
            const int32_t hit = statusbar_hit(self, *s, info->x, info->y);
            if (hit != s->hot) {
                s->hot = hit;
                statusbar_sync_tooltip(self, *s, hit);
                if (s->on_sb_click != nullptr) alg_widget_invalidate(self);
            }
            return 1;
        }

        case ALG_WE_POINTER_LEAVE:
            algui_tooltip_detach(self);
            if (s->hot != ALGUI_SB_HITTEST_NOITEM || s->pressed != ALGUI_SB_HITTEST_NOITEM) {
                s->hot = ALGUI_SB_HITTEST_NOITEM;
                s->pressed = ALGUI_SB_HITTEST_NOITEM;
                if (s->on_sb_click != nullptr) alg_widget_invalidate(self);
            }
            return 0;

        case ALG_WE_POINTER_DOWN: {
            const int32_t hit = statusbar_hit(self, *s, info->x, info->y);
            s->pressed = hit;
            algui_tooltip_hide(self);
            if (s->on_sb_click != nullptr && hit != ALGUI_SB_HITTEST_NOITEM) {
                alg_widget_invalidate(self);
                return 1;
            }
            return 0;
        }

        case ALG_WE_POINTER_UP: {
            const int32_t pressed = s->pressed;
            s->pressed = ALGUI_SB_HITTEST_NOITEM;
            if (pressed == ALGUI_SB_HITTEST_NOITEM) return 0;
            const int32_t hit = statusbar_hit(self, *s, info->x, info->y);
            if (s->on_sb_click != nullptr) {
                alg_widget_invalidate(self);
                if (hit == pressed) {
                    s->on_sb_click(self, hit, ALGUI_SB_CLICK, s->sb_click_user);
                }
                return 1;
            }
            return 0;
        }

        case ALG_WE_DOUBLE_CLICK: {
            const int32_t hit = statusbar_hit(self, *s, info->x, info->y);
            if (s->on_sb_click != nullptr && hit != ALGUI_SB_HITTEST_NOITEM) {
                s->on_sb_click(self, hit, ALGUI_SB_DBLCLK, s->sb_click_user);
                return 1;
            }
            return 0;
        }

        case ALG_WE_POINTER_DOWN_RIGHT: {
            const int32_t hit = statusbar_hit(self, *s, info->x, info->y);
            algui_tooltip_hide(self);
            if (s->on_sb_click != nullptr && hit != ALGUI_SB_HITTEST_NOITEM) {
                s->on_sb_click(self, hit, ALGUI_SB_RCLICK, s->sb_click_user);
                return 1;
            }
            return 0;
        }

        case ALG_WE_CURSOR_QUERY: {
            bar_layout(self, *s);
            const alg_rect body = alg_widget_get_bounds(self);
            const float wx = info->x + body.x;
            const float wy = info->y + body.y;
            if (s->grip_rect.w > 0.0f && wx >= s->grip_rect.x &&
                wx <= s->grip_rect.x + s->grip_rect.w && wy >= body.y &&
                wy <= body.y + body.h) {
                return ALG_CURSOR_SIZE_ALL;
            }
            const int32_t hit = statusbar_hit(self, *s, info->x, info->y);
            if (s->on_sb_click != nullptr && hit != ALGUI_SB_HITTEST_NOITEM) {
                return ALG_CURSOR_HAND;
            }
            return ALG_CURSOR_ARROW;
        }

        case ALG_WE_RESIZE:
        case ALG_WE_TICK:
            bar_layout(self, *s);
            return 0;

        default:
            return 0;
    }
}

namespace {

/// 取条状态 + 选项（越界返回 nullptr；项的写操作统一走这一处，免得每处都判两遍）
BarItem* bar_item_of(alg_widget widget, int32_t index) {
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s == nullptr || index < 0 || index >= static_cast<int32_t>(s->items.size())) {
        return nullptr;
    }
    return &s->items[static_cast<size_t>(index)];
}

/// 取状态栏项（支持普通索引 0..n-1 及 ALGUI_SB_SIMPLEID；非状态栏或越界返回 nullptr）
BarItem* statusbar_item_of(alg_widget widget, int32_t index) {
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s == nullptr || s->kind != kBarKindStatus) return nullptr;
    return statusbar_panel_ptr(*s, index);
}

int32_t bar_add(alg_widget widget, BarItem&& item) {
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s == nullptr) return -1;
    s->items.push_back(std::move(item));
    bar_layout(widget, *s);
    alg_widget_invalidate(widget);
    return static_cast<int32_t>(s->items.size()) - 1;
}

}  // namespace

} // namespace

algui::extras::BarReflection* algui::extras::bar_reflection(alg_widget w) {
    auto* s = static_cast<BarState*>(state_of(w, kBarMagic));
    if (!s) return nullptr;
    if (!s->reflection) s->reflection = std::make_unique<BarReflection>();
    return s->reflection.get();
}

// 工具栏和状态栏

int32_t ALG_CALL algui_toolbar_add_item(alg_widget widget, alg_image icon, const char* text_utf8,
                                        int32_t command) {
    BarItem it;
    it.kind = ALGUI_TOOL_ITEM_BUTTON;
    it.icon = icon;
    it.text = text_utf8 != nullptr ? text_utf8 : "";
    it.command = command;
    return bar_add(widget, std::move(it));
}

int32_t ALG_CALL algui_toolbar_add_separator(alg_widget widget) {
    BarItem it;
    it.kind = ALGUI_TOOL_ITEM_SEPARATOR;
    return bar_add(widget, std::move(it));
}

int32_t ALG_CALL algui_toolbar_add_spacer(alg_widget widget, float width) {
    BarItem it;
    it.kind = ALGUI_TOOL_ITEM_SPACER;
    it.width = width;
    return bar_add(widget, std::move(it));
}

void ALG_CALL algui_toolbar_clear(alg_widget widget) {
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s == nullptr || s->kind != kBarKindToolbar) return;
    s->items.clear();
    s->hot = -1;
    s->hot_dropdown = 0;
    s->pressed = -1;
    s->hidden = 0;
    s->overflow_hot = 0;
    bar_layout(widget, *s);
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_toolbar_count(alg_widget widget) {
    const auto* s = static_cast<const BarState*>(state_of(widget, kBarMagic));
    return s != nullptr ? static_cast<int32_t>(s->items.size()) : 0;
}

int32_t ALG_CALL algui_toolbar_item_kind(alg_widget widget, int32_t index) {
    const BarItem* it = bar_item_of(widget, index);
    return it != nullptr ? it->kind : -1;
}

void ALG_CALL algui_toolbar_set_item_text(alg_widget widget, int32_t index,
                                          const char* text_utf8) {
    BarItem* it = bar_item_of(widget, index);
    if (it == nullptr) return;
    it->text = text_utf8 != nullptr ? text_utf8 : "";
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s != nullptr) bar_layout(widget, *s);        // 文字变了宽度要重算
    alg_widget_invalidate(widget);
}

const char* ALG_CALL algui_toolbar_item_text(alg_widget widget, int32_t index) {
    const BarItem* it = bar_item_of(widget, index);
    return it != nullptr ? it->text.c_str() : "";
}

void ALG_CALL algui_toolbar_set_item_icon(alg_widget widget, int32_t index, alg_image icon) {
    BarItem* it = bar_item_of(widget, index);
    if (it == nullptr) return;
    it->icon = icon;
    it->icon_region = {};
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s != nullptr) bar_layout(widget, *s);
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_toolbar_set_item_icon_region(alg_widget widget, int32_t index, const alg_rect* region) {
    auto* it = bar_item_of(widget, index);
    if (!it) return;
    it->icon_region = {};
    if (region && it->icon) {
        const auto size = alg_image_size(it->icon);
        if (region->x >= 0 && region->y >= 0 && region->w > 0 && region->h > 0 &&
            region->x + region->w <= size.w && region->y + region->h <= size.h) it->icon_region = *region;
    }
    alg_widget_invalidate(widget);
}

alg_image ALG_CALL algui_toolbar_item_icon(alg_widget widget, int32_t index) {
    const BarItem* it = bar_item_of(widget, index);
    return it != 0 ? it->icon : 0;
}

void ALG_CALL algui_toolbar_set_item_command(alg_widget widget, int32_t index, int32_t command) {
    BarItem* it = bar_item_of(widget, index);
    if (it != nullptr) it->command = command;
}

int32_t ALG_CALL algui_toolbar_item_command(alg_widget widget, int32_t index) {
    const BarItem* it = bar_item_of(widget, index);
    return it != nullptr ? it->command : 0;
}

void ALG_CALL algui_toolbar_set_item_flags(alg_widget widget, int32_t index, int32_t flags) {
    BarItem* it = bar_item_of(widget, index);
    if (it == nullptr) return;
    it->flags = flags;
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s != nullptr) bar_layout(widget, *s);        // 下拉标志变化会影响项宽
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_toolbar_item_flags(alg_widget widget, int32_t index) {
    const BarItem* it = bar_item_of(widget, index);
    return it != nullptr ? it->flags : 0;
}

int32_t ALG_CALL algui_toolbar_item_checked(alg_widget widget, int32_t index) {
    const BarItem* it = bar_item_of(widget, index);
    return (it != nullptr && (it->flags & ALGUI_TOOL_ITEM_CHECKED) != 0) ? 1 : 0;
}

void ALG_CALL algui_toolbar_on_command(alg_widget widget, algui_toolbar_command_fn fn,
                                       void* user) {
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s == nullptr) return;
    s->on_command = fn;
    s->command_user = user;
}

int32_t ALG_CALL algui_toolbar_item_rect(alg_widget widget, int32_t index, alg_rect* out_rect) {
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s == nullptr || out_rect == nullptr) return 0;
    bar_layout(widget, *s);                 // 不依赖有没有绘制过
    const BarItem* it = bar_item_of(widget, index);
    if (it == nullptr || !it->shown || it->rect.w <= 0.0f) return 0;
    *out_rect = it->rect;
    return 1;
}

int32_t ALG_CALL algui_toolbar_hidden_count(alg_widget widget) {
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s == nullptr) return 0;
    bar_layout(widget, *s);
    return s->hidden;
}

int32_t ALG_CALL algui_toolbar_hot(alg_widget widget) {
    const auto* s = static_cast<const BarState*>(state_of(widget, kBarMagic));
    return s != nullptr ? s->hot : -1;
}

void ALG_CALL algui_toolbar_on_dropdown(alg_widget widget, algui_toolbar_dropdown_fn fn,
                                        void* user) {
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s == nullptr) return;
    s->on_dropdown = fn;
    s->dropdown_user = user;
}

void ALG_CALL algui_toolbar_set_item_menu(alg_widget widget, int32_t index, alg_widget menu) {
    BarItem* it = bar_item_of(widget, index);
    if (it == nullptr) return;
    it->menu = menu;
}

alg_widget ALG_CALL algui_toolbar_item_menu(alg_widget widget, int32_t index) {
    const BarItem* it = bar_item_of(widget, index);
    return it != 0 ? it->menu : 0;
}

int32_t ALG_CALL algui_toolbar_item_dropdown_rect(alg_widget widget, int32_t index,
                                                  alg_rect* out_rect) {
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s == nullptr || out_rect == nullptr) return 0;
    bar_layout(widget, *s);
    const BarItem* it = bar_item_of(widget, index);
    if (it == nullptr) return 0;
    return bar_item_dd_rect(*it, out_rect) ? 1 : 0;
}

int32_t ALG_CALL algui_status_bar_add_panel(alg_widget widget, const char* text_utf8,
                                            float width) {
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s == nullptr || s->kind != kBarKindStatus) return -1;
    BarItem it;
    it.kind = ALGUI_TOOL_ITEM_BUTTON;
    it.text = text_utf8 != nullptr ? text_utf8 : "";
    it.width = width;
    it.command = 0;
    return bar_add(widget, std::move(it));
}

int32_t ALG_CALL algui_status_bar_add_spring(alg_widget widget, const char* text_utf8) {
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s == nullptr || s->kind != kBarKindStatus) return -1;
    BarItem it;
    it.kind = ALGUI_TOOL_ITEM_BUTTON;
    it.text = text_utf8 != nullptr ? text_utf8 : "";
    it.width = 0.0f;
    it.command = -1;                        // 标记：弹簧（见 bar_item_springs）
    return bar_add(widget, std::move(it));
}

void ALG_CALL algui_status_bar_clear(alg_widget widget) {
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s == nullptr || s->kind != kBarKindStatus) return;
    s->items.clear();
    s->hot = -1;
    s->pressed = -1;
    bar_layout(widget, *s);
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_status_bar_panel_count(alg_widget widget) {
    const auto* s = static_cast<const BarState*>(state_of(widget, kBarMagic));
    return s != nullptr && s->kind == kBarKindStatus ? static_cast<int32_t>(s->items.size()) : 0;
}

void ALG_CALL algui_status_bar_set_panel_text(alg_widget widget, int32_t index,
                                              const char* text_utf8) {
    BarItem* it = statusbar_item_of(widget, index);
    if (it == nullptr) return;
    it->text = text_utf8 != nullptr ? text_utf8 : "";
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s != nullptr) {
        bar_layout(widget, *s);
        if (s->hot == index) statusbar_sync_tooltip(widget, *s, index);
    }
    alg_widget_invalidate(widget);
}

const char* ALG_CALL algui_status_bar_panel_text(alg_widget widget, int32_t index) {
    const BarItem* it = statusbar_item_of(widget, index);
    return it != nullptr ? it->text.c_str() : "";
}

void ALG_CALL algui_status_bar_set_panel_icon(alg_widget widget, int32_t index,
                                              alg_image icon) {
    BarItem* it = statusbar_item_of(widget, index);
    if (it == nullptr) return;
    it->icon = icon;
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s != nullptr) bar_layout(widget, *s);
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_status_bar_set_panel_width(alg_widget widget, int32_t index, float width) {
    if (index == ALGUI_SB_SIMPLEID) return;
    BarItem* it = statusbar_item_of(widget, index);
    if (it == nullptr) return;
    it->width = width;
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s != nullptr) bar_layout(widget, *s);
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_status_bar_panel_rect(alg_widget widget, int32_t index,
                                             alg_rect* out_rect) {
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s == nullptr || out_rect == nullptr || s->kind != kBarKindStatus) return 0;
    bar_layout(widget, *s);
    // 简单模式只返回 ALGUI_SB_SIMPLEID 的矩形。
    if (s->simple_mode) {
        if (index != ALGUI_SB_SIMPLEID || s->simple_panel.rect.w <= 0.0f) return 0;
        *out_rect = s->simple_panel.rect;
        return 1;
    }
    if (index == ALGUI_SB_SIMPLEID) return 0;
    const BarItem* it = statusbar_item_of(widget, index);
    if (it == nullptr || it->rect.w <= 0.0f) return 0;
    *out_rect = it->rect;
    return 1;
}

void ALG_CALL algui_status_bar_set_panel_flags(alg_widget widget, int32_t index, uint32_t flags) {
    BarItem* it = statusbar_item_of(widget, index);
    if (it == nullptr) return;
    it->sb_flags = flags;
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s != nullptr) bar_layout(widget, *s);
    alg_widget_invalidate(widget);
}

uint32_t ALG_CALL algui_status_bar_panel_flags(alg_widget widget, int32_t index) {
    const BarItem* it = statusbar_item_of(widget, index);
    return it != nullptr ? it->sb_flags : 0u;
}

void ALG_CALL algui_status_bar_set_simple(alg_widget widget, int32_t simple) {
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s == nullptr || s->kind != kBarKindStatus) return;
    const bool next = (simple != 0);
    if (s->simple_mode == next) return;
    s->simple_mode = next;
    s->hot = ALGUI_SB_HITTEST_NOITEM;
    s->pressed = ALGUI_SB_HITTEST_NOITEM;
    algui_tooltip_detach(widget);
    bar_layout(widget, *s);
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_status_bar_is_simple(alg_widget widget) {
    const auto* s = static_cast<const BarState*>(state_of(widget, kBarMagic));
    return (s != nullptr && s->kind == kBarKindStatus && s->simple_mode) ? 1 : 0;
}

void ALG_CALL algui_status_bar_set_simple_text(alg_widget widget, const char* text_utf8) {
    algui_status_bar_set_panel_text(widget, ALGUI_SB_SIMPLEID, text_utf8);
}

const char* ALG_CALL algui_status_bar_simple_text(alg_widget widget) {
    return algui_status_bar_panel_text(widget, ALGUI_SB_SIMPLEID);
}

int32_t ALG_CALL algui_status_bar_hit_test(alg_widget widget, float local_x, float local_y) {
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s == nullptr || s->kind != kBarKindStatus) return ALGUI_SB_HITTEST_NOITEM;
    return statusbar_hit(widget, *s, local_x, local_y);
}

void ALG_CALL algui_status_bar_on_click(alg_widget widget, algui_status_bar_click_fn fn,
                                        void* user) {
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s == nullptr || s->kind != kBarKindStatus) return;
    s->on_sb_click = fn;
    s->sb_click_user = user;
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_status_bar_set_panel_tooltip(alg_widget widget, int32_t index,
                                                 const char* tip_utf8) {
    BarItem* it = statusbar_item_of(widget, index);
    if (it == nullptr) return;
    it->tip = tip_utf8 != nullptr ? tip_utf8 : "";
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s != nullptr && s->hot == index) {
        statusbar_sync_tooltip(widget, *s, index);
    }
}

const char* ALG_CALL algui_status_bar_panel_tooltip(alg_widget widget, int32_t index) {
    const BarItem* it = statusbar_item_of(widget, index);
    return it != nullptr ? it->tip.c_str() : "";
}

int32_t ALG_CALL algui_status_bar_grip_rect(alg_widget widget, alg_rect* out_rect) {
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s == nullptr || s->kind != kBarKindStatus || out_rect == nullptr) return 0;
    bar_layout(widget, *s);
    if (s->grip_rect.w <= 0.0f || s->grip_rect.h <= 0.0f) return 0;
    *out_rect = s->grip_rect;
    return 1;
}

void ALG_CALL algui_status_bar_set_min_height(alg_widget widget, float min_height) {
    auto* s = static_cast<BarState*>(state_of(widget, kBarMagic));
    if (s == nullptr || s->kind != kBarKindStatus) return;
    const float h = std::max(0.0f, min_height);
    alg_widget_set_style_number(widget, ALGUI_STYLE_STATUSBAR_MIN_HEIGHT, h, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(widget, ALGUI_STYLE_MIN_HEIGHT, h, ALG_STYLE_ANY_STATE);
    if (h > 0.0f) {
        alg_rect b = alg_widget_get_bounds(widget);
        if (b.h > 0.0f && b.h < h) {
            b.h = h;
            alg_widget_set_bounds(widget, &b);
        }
    }
    bar_layout(widget, *s);
    alg_widget_invalidate(widget);
}

int32_t algui_bar_ctl_register_self_0(alg_engine engine) {
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = ALGUI_CLASS_TOOLBAR;
    cls.user_data_size = static_cast<uint32_t>(sizeof(BarState));
    cls.flags = ALG_WCF_INTERACTIVE | ALG_WCF_FOCUSABLE;
    cls.cursor = ALG_CURSOR_HAND;
    cls.proc = &toolbar_proc;
    cls.user = nullptr;
    return alg_widget_class_register(engine, &cls) ? 1 : 0;
}

int32_t algui_bar_ctl_register_self_1(alg_engine engine) {
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = ALGUI_CLASS_STATUSBAR;
    cls.user_data_size = static_cast<uint32_t>(sizeof(BarState));
    cls.flags = ALG_WCF_INTERACTIVE;
    cls.cursor = ALG_CURSOR_ARROW;
    cls.proc = &statusbar_proc;
    cls.user = nullptr;
    return alg_widget_class_register(engine, &cls) ? 1 : 0;
}
