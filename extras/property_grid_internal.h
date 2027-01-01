// 属性表（algui.property_grid）共享状态、配色常量、几何结构与跨编译单元声明。
#pragma once

#include <algui/algui.h>
#include <algui/algui_extras.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace algui::property_grid {

inline constexpr uint32_t kPropGridMagic   = 0x50524744u; // 'PRGD'
inline constexpr uint32_t kColorPopupMagic = 0x50434C50u; // 'PCLP'
inline constexpr const char* kColorPopupClass = "algui.property_grid.color_popup";

// 默认调色板。
inline constexpr alg_color kClassicBg          {208, 222, 227, 255}; // #D0DEE3 palette[50]
inline constexpr alg_color kClassicCellBg      {255, 255, 255, 255}; // #FFFFFF palette[52]
inline constexpr alg_color kClassicLine        {158, 162, 180, 255}; // #9EA2B4 palette[48]
inline constexpr alg_color kClassicText        {  0,   0, 128, 255}; // #000080 palette[49]
inline constexpr alg_color kClassicValue       {  0,   0,   0, 255}; // #000000 palette[51]
inline constexpr alg_color kClassicSelBg       {  0,  96, 192, 255}; // #0060C0 palette[54]
inline constexpr alg_color kClassicSelText     {255, 255, 255, 255}; // #FFFFFF palette[53]
inline constexpr alg_color kClassicDisabled    { 96,  96,  96, 255}; // #606060 disabledSub
inline constexpr alg_color kClassicScrollBg    {240, 240, 240, 255}; // #F0F0F0
inline constexpr alg_color kClassicScrollThumb {120, 120, 120, 255}; // #787878
inline constexpr alg_color kClassicBtnBg       {192, 192, 192, 255}; // #C0C0C0
inline constexpr alg_color kClassicBtnFg       {  0,   0,   0, 255}; // #000000
inline constexpr alg_color kModernAccentDef    {156, 114, 255, 255}; // #9C72FF

inline constexpr float   kScrollBarW = 16.0f;
inline constexpr float   kGutterW    = 16.0f;
inline constexpr float   kSwatchW    = 30.0f;
inline constexpr int32_t kPageRows   = 8;

struct ClassicColorEntry {
    uint32_t    rgb;   // 0x00RRGGBB
    const char* name;
};

inline constexpr ClassicColorEntry kClassicColors[32] = {
    {0x000000u, "黑色"}, {0x000080u, "藏青"}, {0x008000u, "墨绿"}, {0x008080u, "深青"},
    {0x800000u, "红褐"}, {0x800080u, "紫红"}, {0x808000u, "褐绿"}, {0xC0C0C0u, "浅灰"},
    {0x808080u, "灰色"}, {0x0000FFu, "蓝色"}, {0x00FF00u, "绿色"}, {0x00FFFFu, "艳青"},
    {0xFF0000u, "红色"}, {0xFF00FFu, "品红"}, {0xFFFF00u, "黄色"}, {0xFFFFFFu, "白色"},
    {0x8080FFu, "蓝灰"}, {0x5830E0u, "藏蓝"}, {0x80E000u, "嫩绿"}, {0x00E080u, "青绿"},
    {0xC06000u, "黄褐"}, {0xFFA8FFu, "粉红"}, {0xD8D800u, "嫩黄"}, {0xECECECu, "银白"},
    {0x9000FFu, "紫色"}, {0x0088FFu, "天蓝"}, {0x80A080u, "灰绿"}, {0x0060C0u, "青蓝"},
    {0xFF8000u, "橙黄"}, {0xFF5080u, "桃红"}, {0xFF80C0u, "芙红"}, {0x606060u, "深灰"},
};

inline constexpr const char* kColorOther       = "其它颜色";
inline constexpr const char* kColorOtherDots   = "其它颜色...";
inline constexpr const char* kColorUnset       = "未设定";
inline constexpr const char* kColorDefault     = "默认底色";
inline constexpr const char* kColorTransparent = "透明色";

struct PropRow {
    std::string name;
    std::string value;
    std::vector<std::string> options;
    std::string description;
    int32_t     kind       = ALGUI_PROP_TEXT;
    uint32_t    flags      = 0u;
    uint32_t    color_argb = 0u;
    int32_t     indent     = 0;
    void*       user_data  = nullptr;
};

struct PropGridState {
    uint32_t magic = 0;
    std::vector<PropRow> rows;
    std::string empty_text = "无对应的窗口";

    int32_t selected   = -1; // 逻辑行下标（rows 下标）
    int32_t hover_row  = -1; // 悬停行下标
    int32_t scroll_row = 0;  // 视觉可见行下标（visible 列表下标）
    float   auto_name_w = 88.0f;
    bool    name_w_dirty = true;

    // 滚动条交互状态
    bool    sb_hover    = false;
    bool    sb_dragging = false;
    float   sb_drag_start_y = 0.0f;
    int32_t sb_drag_start_row = 0;

    // 复用单个行内 edit_box
    alg_widget  edit = 0;
    int32_t     edit_row = -1;
    int32_t     edit_entering = 0;
    std::string edit_original;

    // 活动弹层
    alg_widget popup_panel = 0;
    alg_widget popup_child = 0;
    int32_t    popup_row   = -1;
    int32_t    popup_kind  = 0;

    // 回调
    algui_prop_grid_select_fn       on_select = nullptr;
    void*                           select_user = nullptr;
    algui_prop_grid_change_fn       on_change = nullptr;
    void*                           change_user = nullptr;
    algui_prop_grid_action_fn       on_action = nullptr;
    void*                           action_user = nullptr;
    algui_prop_grid_context_menu_fn on_context_menu = nullptr;
    void*                           context_menu_user = nullptr;
    bool                            opening_context_menu = false;
};

// 几何计算（绘制、命中、查询与滚动条共用同一份结果）
struct PropGeo {
    alg_rect body{};
    alg_rect inner{};
    alg_rect grid{};
    alg_rect sb_track{};
    alg_rect sb_thumb{};
    float    border_inset = 3.0f;
    float    pitch        = 17.0f;
    float    gutter_w     = 0.0f; // 含分组时为 16px，纯平列表时为 0px
    float    name_col     = 88.0f;
    int32_t  visible_rows = 0;
    int32_t  max_scroll   = 0;
    bool     has_sb       = false;
    std::vector<int32_t> vis;
};

// ---------------------------------------------------------------- 内联样式与颜色辅助
inline float pg_clamp(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline alg_color pg_blend(alg_color a, alg_color b, float t) {
    const float k = pg_clamp(t, 0.0f, 1.0f);
    auto mix = [k](uint8_t x, uint8_t y) {
        return static_cast<uint8_t>(
            static_cast<float>(x) + (static_cast<float>(y) - static_cast<float>(x)) * k + 0.5f);
    };
    return alg_color{mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), mix(a.a, b.a)};
}

inline float pg_style_num(alg_widget w, const char* name, float fallback) {
    return alg_widget_style_number(w, name, fallback, ALG_STYLE_ANY_STATE);
}

inline alg_color style_color(alg_widget w, const char* name, alg_color fallback) {
    return alg_widget_style_color(w, name, fallback, ALG_STYLE_ANY_STATE);
}

inline PropGridState* prop_of(alg_widget w) {
    void* data = alg_widget_user_data(w);
    if (data == nullptr || *static_cast<uint32_t*>(data) != kPropGridMagic) return nullptr;
    return static_cast<PropGridState*>(data);
}

inline float prop_pitch(alg_widget self) {
    const float h = pg_style_num(self, ALGUI_STYLE_PROP_ROW_HEIGHT, 17.0f);
    return h >= 12.0f ? std::floor(h + 0.5f) : 12.0f;
}

inline int32_t prop_border_style(alg_widget self) {
    return static_cast<int32_t>(pg_style_num(self, ALGUI_STYLE_PROP_BORDER_STYLE, 0.0f) + 0.5f);
}

inline alg_color rgb_to_alg_color(uint32_t rgb) {
    return alg_color{
        static_cast<uint8_t>((rgb >> 16) & 0xFFu),
        static_cast<uint8_t>((rgb >> 8) & 0xFFu),
        static_cast<uint8_t>(rgb & 0xFFu),
        255
    };
}

inline float swatch_luma(alg_color c) {
    return 0.299f * static_cast<float>(c.r)
         + 0.587f * static_cast<float>(c.g)
         + 0.114f * static_cast<float>(c.b);
}

inline alg_color color_with_alpha(alg_color c, float a01) {
    const float k = pg_clamp(a01, 0.0f, 1.0f);
    return alg_color{c.r, c.g, c.b, static_cast<uint8_t>(k * 255.0f + 0.5f)};
}

inline alg_color swatch_center_dot_color(alg_color sw) {
    return swatch_luma(sw) >= 172.0f
        ? alg_color{24, 26, 36, 238}
        : alg_color{255, 255, 255, 248};
}

inline alg_color swatch_ring_color(alg_color sw, alg_color accent, bool dark_bg) {
    const float lum = swatch_luma(sw);
    if (dark_bg && lum < 54.0f) {
        return pg_blend(sw, accent, lum < 18.0f ? 0.90f : 0.62f);
    }
    if (!dark_bg && lum > 218.0f) {
        return pg_blend(sw, accent, lum > 238.0f ? 0.85f : 0.55f);
    }
    return sw;
}

inline alg_color swatch_pill_tint_color(alg_color sw, alg_color muted, bool dark_bg) {
    const float lum = swatch_luma(sw);
    if (dark_bg && lum < 40.0f) {
        return pg_blend(sw, muted, 0.55f);
    }
    if (!dark_bg && lum > 228.0f) {
        return pg_blend(sw, muted, 0.45f);
    }
    return sw;
}

inline alg_color swatch_pill_text_color(alg_color sw, bool dark_bg) {
    const float lum = swatch_luma(sw);
    if (dark_bg) {
        if (lum >= 136.0f) return sw;
        const float need = pg_clamp((148.0f - lum) / std::max(1.0f, 246.0f - lum), 0.0f, 0.82f);
        return pg_blend(sw, alg_color{244, 246, 255, 255}, need);
    }
    if (lum <= 118.0f) return sw;
    const float need = pg_clamp((lum - 106.0f) / std::max(1.0f, lum - 28.0f), 0.0f, 0.80f);
    return pg_blend(sw, alg_color{26, 30, 42, 255}, need);
}

inline void draw_swatch_contrast_rim(alg_canvas* canvas, const alg_rect& r, float radius,
                                     alg_color sw, bool dark_bg) {
    const float lum = swatch_luma(sw);
    const alg_color rim = dark_bg
        ? alg_color{255, 255, 255, static_cast<uint8_t>(lum < 50.0f ? 78 : 34)}
        : alg_color{0, 0, 0, static_cast<uint8_t>(lum > 210.0f ? 62 : 30)};
    alg_canvas_stroke_round_rect(canvas, &r, radius, rim, 1.0f);
}

inline const char* classic_color_name(uint32_t color_argb, bool transparent_default) {
    if (color_argb == ALGUI_PROP_COLOR_DEFAULT) {
        return transparent_default ? kColorTransparent : kColorDefault;
    }
    if (color_argb == ALGUI_PROP_COLOR_UNSET) {
        return kColorUnset;
    }
    const uint32_t rgb = color_argb & 0x00FFFFFFu;
    for (const auto& entry : kClassicColors) {
        if (entry.rgb == rgb) return entry.name;
    }
    return kColorOther;
}

inline int32_t prop_button_kind(int32_t kind) {
    switch (kind) {
        case ALGUI_PROP_BOOL:
        case ALGUI_PROP_ENUM:
        case ALGUI_PROP_COLOR:
            return 1; // 下拉箭头
        case ALGUI_PROP_ELLIPSIS:
        case ALGUI_PROP_TEXT_ELLIPSIS:
            return 2; // 省略号 ...
        default:
            return 0;
    }
}

inline bool prop_is_inline_editable(int32_t kind) {
    return kind == ALGUI_PROP_TEXT || kind == ALGUI_PROP_INT || kind == ALGUI_PROP_TEXT_ELLIPSIS;
}

inline void draw_3d_rect(alg_canvas* canvas, const alg_rect& r, alg_color tl, alg_color br) {
    const alg_rect top{r.x, r.y, r.w, 1.0f};
    const alg_rect left{r.x, r.y, 1.0f, r.h};
    const alg_rect bot{r.x, r.y + r.h - 1.0f, r.w, 1.0f};
    const alg_rect right{r.x + r.w - 1.0f, r.y, 1.0f, r.h};
    alg_canvas_fill_rect(canvas, &top, tl);
    alg_canvas_fill_rect(canvas, &left, tl);
    alg_canvas_fill_rect(canvas, &bot, br);
    alg_canvas_fill_rect(canvas, &right, br);
}

inline void draw_1px_box(alg_canvas* canvas, const alg_rect& r, alg_color c) {
    draw_3d_rect(canvas, r, c, c);
}

// ---------------------------------------------------------------- 布局、选择与内联编辑（property_grid_edit.cpp）
std::vector<std::string> split_options(const char* s);
bool                     prop_has_categories(const PropGridState& s);
std::vector<int32_t>     prop_visible_rows(const PropGridState& s);
int32_t                  prop_find_visible_pos(const std::vector<int32_t>& vis, int32_t logical_row);
void                     prop_close_popup(PropGridState& s);
std::string              prop_display_name(const PropRow& row);
PropGeo                  prop_layout(alg_widget self, PropGridState& s);
bool                     prop_row_rect_window(alg_widget self, PropGridState& s, int32_t row, alg_rect& out);
bool                     prop_button_rect_window(alg_widget self, PropGridState& s, int32_t row, alg_rect& out);
void                     prop_hide_edit(PropGridState& s);
void                     prop_reposition_edit(alg_widget self, PropGridState& s);
void                     prop_commit_edit_internal(alg_widget self, PropGridState& s, bool return_focus);
void                     prop_cancel_edit_internal(alg_widget self, PropGridState& s);
void                     prop_select_row(alg_widget self, PropGridState& s, int32_t row, bool scroll);
void                     prop_toggle_category(alg_widget self, PropGridState& s, int32_t row);
int32_t                  prop_begin_edit_internal(alg_widget self, PropGridState& s, int32_t row);

// ---------------------------------------------------------------- 颜色/下拉弹层（property_grid_popup.cpp）
int32_t prop_open_popup_internal(alg_widget self, PropGridState& s, int32_t row);

// ---------------------------------------------------------------- 绘制（property_grid_paint.cpp）
int32_t prop_grid_paint(alg_widget self, PropGridState* s, const alg_widget_event_info* info);

} // namespace algui::property_grid
