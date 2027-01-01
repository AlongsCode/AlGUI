// AlGUI 内置标准组件反射注册表的跨编译单元共享辅助与适配器声明。
#pragma once

#include <algui/algui_extras.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace algui::reflect_detail {

struct PropSpan {
    const alg_prop_meta* data = nullptr;
    int32_t count = 0;
};

inline int32_t copy_str(std::string_view s, char* buf, int32_t cap) {
    const int32_t len = static_cast<int32_t>(s.size());
    if (buf && cap > 0) {
        const int32_t n = std::min(len, cap - 1);
        if (n > 0) std::memcpy(buf, s.data(), static_cast<size_t>(n));
        buf[n] = '\0';
    }
    return len;
}

inline std::string fmt_num(double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.10g", v);
    return buf;
}

inline bool to_bool(const char* s, bool fallback = false) {
    if (!s || !*s) return fallback;
    const std::string_view sv(s);
    if (sv == "1" || sv == "true" || sv == "TRUE" || sv == "真" || sv == "yes") return true;
    if (sv == "0" || sv == "false" || sv == "FALSE" || sv == "假" || sv == "no") return false;
    return std::strtod(s, nullptr) != 0.0;
}

inline double to_double(const char* s, double fallback = 0.0) {
    if (!s || !*s) return fallback;
    char* end = nullptr;
    const double d = std::strtod(s, &end);
    return (end != s && std::isfinite(d)) ? d : fallback;
}

inline int32_t to_int(const char* s, int32_t fallback = 0) {
    return static_cast<int32_t>(std::llround(to_double(s, static_cast<double>(fallback))));
}

inline std::string_view trim_sv(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

inline std::vector<std::string> split_list(std::string_view s, char sep1 = '|', char sep2 = '\n') {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t end = s.size();
        for (size_t i = pos; i < s.size(); ++i) {
            if (s[i] == sep1 || (sep2 != '\0' && s[i] == sep2)) { end = i; break; }
        }
        std::string_view seg = s.substr(pos, end - pos);
        while (!seg.empty() && (seg.front() == ' ' || seg.front() == '\t' || seg.front() == '\r')) seg.remove_prefix(1);
        while (!seg.empty() && (seg.back() == ' ' || seg.back() == '\t' || seg.back() == '\r')) seg.remove_suffix(1);
        if (!seg.empty()) out.emplace_back(seg);
        if (end == s.size()) break;
        pos = end + 1;
    }
    return out;
}

inline std::vector<float> parse_floats(std::string_view s) {
    std::vector<float> out;
    for (const auto& tok : split_list(s, ',', '|')) {
        char* end = nullptr;
        const float v = std::strtof(tok.c_str(), &end);
        if (end != tok.c_str() && std::isfinite(v)) out.push_back(v);
    }
    return out;
}

inline bool parse_ymd(const char* s, int32_t& y, int32_t& m, int32_t& d) {
    if (!s || !*s) return false;
    int yy = 0, mm = 0, dd = 0;
    if (std::sscanf(s, "%d-%d-%d", &yy, &mm, &dd) == 3 ||
        std::sscanf(s, "%d/%d/%d", &yy, &mm, &dd) == 3 ||
        std::sscanf(s, "%d年%d月%d日", &yy, &mm, &dd) == 3) {
        if (yy >= 1 && mm >= 1 && mm <= 12 && dd >= 1 && dd <= 31) {
            y = yy; m = mm; d = dd;
            return true;
        }
    }
    return false;
}

inline bool parse_color_simple(const char* s, alg_color& out) {
    if (!s || !*s) return false;
    if (algui_color_parse(s, &out)) return true;
    char* end = nullptr;
    const long long iv = std::strtoll(s, &end, 10);
    if (end != s && *end == '\0') {
        const uint32_t u = static_cast<uint32_t>(iv);
        out = {static_cast<uint8_t>(u & 0xFFu), static_cast<uint8_t>((u >> 8) & 0xFFu),
               static_cast<uint8_t>((u >> 16) & 0xFFu), 255};
        return true;
    }
    return false;
}

// --- 事件派发器（定义在 extras_reflect.cpp） ---
void ALG_CALL fire_void(alg_widget w, void* slot);
void ALG_CALL fire_i32(alg_widget w, int32_t n, void* slot);
void ALG_CALL fire_bool(alg_widget w, int32_t b, void* slot);
void ALG_CALL fire_checked(alg_widget w, void* slot);
void ALG_CALL fire_switch(alg_widget w, void* slot);
void ALG_CALL fire_f32(alg_widget w, float n, void* slot);
void ALG_CALL fire_i32_i32(alg_widget w, int32_t a, int32_t b, void* slot);
void ALG_CALL fire_expand(alg_widget w, int32_t index, int32_t expanded, void* slot);
void ALG_CALL fire_link(alg_widget w, int32_t index, const char* url, void* slot);
void ALG_CALL fire_date(alg_widget w, int32_t y, int32_t m, int32_t d, void* slot);
void ALG_CALL fire_color(alg_widget w, alg_color c, void* slot);
void ALG_CALL fire_ip(alg_widget w, const int32_t* parts, void* slot);
void ALG_CALL fire_cell_edit(alg_widget w, int32_t row, int32_t col, const char* value, void* slot);
void ALG_CALL fire_i32_f32(alg_widget w, int32_t id, float x, void* slot);
int32_t ALG_CALL fire_tree_act(alg_widget w, int32_t id, void* slot);
int32_t ALG_CALL fire_number_delta(alg_widget w, int32_t* delta, void* slot);

// --- 基础与输入类控件适配器（extras_reflect_adapters_basic.cpp） ---
int32_t ALG_CALL button_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL edit_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL check_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL check_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL check_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL switch_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL switch_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL switch_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL radio_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL radio_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL radio_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL progress_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL progress_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL slider_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL slider_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL slider_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL combo_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL combo_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL combo_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL number_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL number_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL number_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL hyperlink_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL hyperlink_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL hyperlink_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL image_view_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL image_view_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL image_view_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL icon_btn_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL icon_btn_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL split_btn_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL split_btn_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL tab_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL tab_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL tab_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL segmented_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL segmented_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL segmented_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL splitter_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL splitter_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL accordion_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL accordion_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL accordion_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL roll_menu_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL roll_menu_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL roll_menu_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL circle_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL circle_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL date_box_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL date_box_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL date_box_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL calendar_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL calendar_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL calendar_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL hotkey_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL hotkey_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL ip_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL ip_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL ip_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL color_picker_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL color_picker_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL color_picker_bind(alg_widget w, const char* ev, void* slot, void*);

// --- 数据/图表/办公/导航栏控件适配器（extras_reflect_adapters_data.cpp） ---
int32_t ALG_CALL list_view_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL list_view_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL list_view_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL tree_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL tree_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL tree_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL rich_text_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL rich_text_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL line_chart_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL line_chart_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL bar_chart_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL bar_chart_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL pie_chart_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL art_text_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL seal_stamp_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL slash_table_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL slash_table_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL vector_canvas_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL vector_canvas_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL vector_canvas_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL sheet_tabs_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL sheet_tabs_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL sheet_tabs_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL ruler_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL ruler_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL ruler_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL scrollbar_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL scrollbar_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL scrollbar_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL matrix_picker_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL matrix_picker_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL matrix_picker_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL paint_box_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL paint_box_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL paint_box_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL menu_bar_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL menu_bar_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL menu_bar_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL toolbar_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL toolbar_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL toolbar_bind(alg_widget w, const char* ev, void* slot, void*);
int32_t ALG_CALL status_bar_set(alg_widget w, const char* k, const char* v, void*);
int32_t ALG_CALL status_bar_get(alg_widget w, const char* k, char* buf, int32_t cap, void*);
int32_t ALG_CALL status_bar_bind(alg_widget w, const char* ev, void* slot, void*);

// --- 各内置组件属性元数据表访问器（extras_reflect_props.cpp） ---
PropSpan props_container() noexcept;
PropSpan props_label() noexcept;
PropSpan props_button() noexcept;
PropSpan props_edit() noexcept;
PropSpan props_check() noexcept;
PropSpan props_switch() noexcept;
PropSpan props_radio() noexcept;
PropSpan props_progress() noexcept;
PropSpan props_slider() noexcept;
PropSpan props_combo() noexcept;
PropSpan props_number() noexcept;
PropSpan props_group() noexcept;
PropSpan props_hyperlink() noexcept;
PropSpan props_image_view() noexcept;
PropSpan props_icon_btn() noexcept;
PropSpan props_split_btn() noexcept;
PropSpan props_page_host() noexcept;
PropSpan props_scroll_view() noexcept;
PropSpan props_tab() noexcept;
PropSpan props_segmented() noexcept;
PropSpan props_splitter() noexcept;
PropSpan props_accordion() noexcept;
PropSpan props_roll_menu() noexcept;
PropSpan props_circle_progress() noexcept;
PropSpan props_spinner() noexcept;
PropSpan props_date_box() noexcept;
PropSpan props_calendar() noexcept;
PropSpan props_lunar_date_box() noexcept;
PropSpan props_lunar_calendar() noexcept;
PropSpan props_hotkey() noexcept;
PropSpan props_ip_address() noexcept;
PropSpan props_color_picker() noexcept;
PropSpan props_list_view() noexcept;
PropSpan props_tree() noexcept;
PropSpan props_rich_text() noexcept;
PropSpan props_line_chart() noexcept;
PropSpan props_bar_chart() noexcept;
PropSpan props_pie_chart() noexcept;
PropSpan props_art_text() noexcept;
PropSpan props_seal_stamp() noexcept;
PropSpan props_slash_table() noexcept;
PropSpan props_vector_canvas() noexcept;
PropSpan props_sheet_tabs() noexcept;
PropSpan props_ruler() noexcept;
PropSpan props_scrollbar() noexcept;
PropSpan props_matrix_picker() noexcept;
PropSpan props_paint_box() noexcept;
PropSpan props_menu_bar() noexcept;
PropSpan props_toolbar() noexcept;
PropSpan props_status_bar() noexcept;

} // namespace algui::reflect_detail
