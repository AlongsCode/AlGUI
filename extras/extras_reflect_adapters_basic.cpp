// 基础、导航与输入类内置组件的反射属性读写与事件绑定适配器。
#include "extras_reflect_internal.h"

namespace algui::reflect_detail {
namespace {

bool lunar_read_solar(bool is_box, alg_widget w, int32_t& y, int32_t& m, int32_t& d) {
    const int32_t ok = is_box ? algui_date_box_date(w, &y, &m, &d) : algui_calendar_date(w, &y, &m, &d);
    if (ok) return true;
    return algui_date_today(&y, &m, &d) != 0;
}

void lunar_write_solar(bool is_box, alg_widget w, int32_t y, int32_t m, int32_t d) {
    if (is_box) {
        algui_date_box_set_date(w, y, m, d);
    } else {
        algui_calendar_set_view(w, y, m);
        algui_calendar_set_date(w, y, m, d);
    }
}

int32_t lunar_common_set(bool is_box, alg_widget w, const char* k, const char* v) {
    if (std::strcmp(k, "format-text") == 0) {
        if (is_box) algui_date_box_set_format_text(w, v ? v : "");
        else algui_calendar_set_format_text(w, v ? v : "");
        return 1;
    }
    const bool is_ly   = std::strcmp(k, "lunar-year") == 0;
    const bool is_lm   = std::strcmp(k, "lunar-month") == 0;
    const bool is_ld   = std::strcmp(k, "lunar-day") == 0;
    const bool is_leap = std::strcmp(k, "lunar-leap") == 0;
    if (!is_ly && !is_lm && !is_ld && !is_leap) return 0;

    int32_t sy = 2026, sm = 1, sd = 1;
    lunar_read_solar(is_box, w, sy, sm, sd);
    alg_lunar_date ld{};
    if (!algui_date_to_lunar(sy, sm, sd, &ld)) {
        ld.lunar_year = 2026;
        ld.lunar_month = 1;
        ld.lunar_day = 1;
        ld.is_leap = 0;
    }
    int32_t ly = ld.lunar_year;
    int32_t lm = ld.lunar_month;
    int32_t day = ld.lunar_day;
    int32_t leap = ld.is_leap;
    if (is_ly) {
        ly = std::clamp(to_int(v, ly), 1900, 2100);
        if (leap && algui_lunar_leap_month(ly) != lm) leap = 0;
    } else if (is_lm) {
        lm = std::clamp(to_int(v, lm), 1, 12);
        if (leap && algui_lunar_leap_month(ly) != lm) leap = 0;
    } else if (is_ld) {
        day = std::clamp(to_int(v, day), 1, 30);
    } else if (is_leap) {
        const int32_t want = to_bool(v) ? 1 : 0;
        leap = (want && algui_lunar_leap_month(ly) == lm) ? 1 : 0;
    }
    const int32_t max_d = algui_lunar_month_days(ly, lm, leap);
    if (max_d > 0) day = std::clamp(day, 1, max_d);
    int32_t oy = 0, om = 0, od = 0;
    if (algui_lunar_to_date(ly, lm, day, leap, &oy, &om, &od)) {
        lunar_write_solar(is_box, w, oy, om, od);
    }
    return 1;
}

int32_t lunar_common_get(bool is_box, alg_widget w, const char* k, char* buf, int32_t cap) {
    if (std::strcmp(k, "format-text") == 0) {
        char tmp[128] = {};
        const int32_t n = is_box
            ? algui_date_box_format_text(w, tmp, static_cast<int32_t>(sizeof(tmp)))
            : algui_calendar_format_text(w, tmp, static_cast<int32_t>(sizeof(tmp)));
        return copy_str(n > 0 ? std::string_view(tmp, static_cast<size_t>(std::min<int32_t>(n, 127))) : std::string_view{}, buf, cap);
    }
    int32_t sy = 0, sm = 0, sd = 0;
    const bool has = lunar_read_solar(is_box, w, sy, sm, sd);
    alg_lunar_date ld{};
    const bool ok = has && (algui_date_to_lunar(sy, sm, sd, &ld) != 0);
    if (std::strcmp(k, "lunar-year") == 0)       return copy_str(ok ? std::to_string(ld.lunar_year) : "0", buf, cap);
    if (std::strcmp(k, "lunar-month") == 0)      return copy_str(ok ? std::to_string(ld.lunar_month) : "0", buf, cap);
    if (std::strcmp(k, "lunar-day") == 0)        return copy_str(ok ? std::to_string(ld.lunar_day) : "0", buf, cap);
    if (std::strcmp(k, "lunar-leap") == 0)       return copy_str((ok && ld.is_leap) ? "1" : "0", buf, cap);
    if (std::strcmp(k, "lunar-year-text") == 0)  return copy_str(ok ? ld.ganzhi_utf8 : "", buf, cap);
    if (std::strcmp(k, "lunar-month-text") == 0) return copy_str(ok ? ld.month_label_utf8 : "", buf, cap);
    if (std::strcmp(k, "lunar-day-text") == 0)   return copy_str(ok ? ld.lunar_day_utf8 : "", buf, cap);
    if (std::strcmp(k, "zodiac") == 0)           return copy_str(ok ? ld.zodiac_utf8 : "", buf, cap);
    if (std::strcmp(k, "solar-term") == 0)       return copy_str(ok ? ld.solar_term_utf8 : "", buf, cap);
    if (std::strcmp(k, "festival") == 0)         return copy_str(ok ? ld.festival_utf8 : "", buf, cap);
    if (std::strcmp(k, "weekday") == 0)          return copy_str(ok ? std::to_string(ld.weekday) : "0", buf, cap);
    if (std::strcmp(k, "lunar-month-days") == 0) return copy_str(ok ? std::to_string(ld.month_days) : "0", buf, cap);
    if (std::strcmp(k, "lunar-year-days") == 0)  return copy_str(ok ? std::to_string(ld.year_days) : "0", buf, cap);
    if (std::strcmp(k, "lunar-text") == 0)       return copy_str(ok ? ld.full_label_utf8 : "", buf, cap);
    return -1;
}

} // namespace

// --- button ---
int32_t ALG_CALL button_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "click") == 0) { alg_widget_on_click(w, &fire_void, slot); return 1; }
    return 0;
}

// --- edit_box ---
int32_t ALG_CALL edit_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "change") == 0) { algui_edit_box_on_change(w, &fire_void, slot); return 1; }
    return 0;
}

// --- check_box ---
int32_t ALG_CALL check_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "checked") == 0) { algui_check_box_set_checked(w, to_bool(v) ? 1 : 0); return 1; }
    return 0;
}
int32_t ALG_CALL check_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "checked") == 0) return copy_str(algui_check_box_is_checked(w) ? "1" : "0", buf, cap);
    return -1;
}
int32_t ALG_CALL check_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "change") == 0 || std::strcmp(ev, "click") == 0) {
        alg_widget_on_click(w, &fire_checked, slot);
        return 1;
    }
    return 0;
}

// --- switch ---
int32_t ALG_CALL switch_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "change") && std::strcmp(ev, "click")) return 0;
    alg_widget_on_click(w, &fire_switch, slot);
    return 1;
}
int32_t ALG_CALL switch_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "checked") == 0) { algui_switch_set_on(w, to_bool(v) ? 1 : 0); return 1; }
    if (std::strcmp(k, "style.switch-variant") == 0) {
        algui_switch_set_variant(w, to_int(v, 0));
        return 1;
    }
    return 0;
}
int32_t ALG_CALL switch_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "checked") == 0) return copy_str(algui_switch_is_on(w) ? "1" : "0", buf, cap);
    if (std::strcmp(k, "style.switch-variant") == 0) {
        return copy_str(std::to_string(algui_switch_variant_of(w)), buf, cap);
    }
    return -1;
}

// --- radio ---
int32_t ALG_CALL radio_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "checked") == 0) { algui_radio_set_checked(w, to_bool(v) ? 1 : 0); return 1; }
    if (std::strcmp(k, "group") == 0) { algui_radio_set_group(w, to_int(v, 0)); return 1; }
    return 0;
}
int32_t ALG_CALL radio_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "checked") == 0) return copy_str(algui_radio_checked(w) ? "1" : "0", buf, cap);
    if (std::strcmp(k, "group") == 0) return copy_str(std::to_string(algui_radio_group(w)), buf, cap);
    return -1;
}
int32_t ALG_CALL radio_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "change") == 0) { algui_radio_on_change(w, &fire_bool, slot); return 1; }
    return 0;
}

// --- progress_bar ---
int32_t ALG_CALL progress_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "value") == 0) { algui_progress_bar_set_progress(w, static_cast<float>(to_double(v, 0.0))); return 1; }
    return 0;
}
int32_t ALG_CALL progress_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "value") == 0) return copy_str(fmt_num(algui_progress_bar_progress(w)), buf, cap);
    return -1;
}

// --- slider ---
int32_t ALG_CALL slider_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "value") == 0) { algui_slider_set_value(w, static_cast<float>(to_double(v, 0.0))); return 1; }
    if (std::strcmp(k, "min") == 0) {
        const float hi = alg_widget_style_number(w, ALGUI_STYLE_SLIDER_MAX, 100.0f, ALG_STATE_NORMAL);
        algui_slider_set_range(w, static_cast<float>(to_double(v, 0.0)), hi);
        return 1;
    }
    if (std::strcmp(k, "max") == 0) {
        const float lo = alg_widget_style_number(w, ALGUI_STYLE_SLIDER_MIN, 0.0f, ALG_STATE_NORMAL);
        algui_slider_set_range(w, lo, static_cast<float>(to_double(v, 100.0)));
        return 1;
    }
    return 0;
}
int32_t ALG_CALL slider_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "value") == 0) return copy_str(fmt_num(algui_slider_value(w)), buf, cap);
    if (std::strcmp(k, "min") == 0) return copy_str(fmt_num(alg_widget_style_number(w, ALGUI_STYLE_SLIDER_MIN, 0.0f, ALG_STATE_NORMAL)), buf, cap);
    if (std::strcmp(k, "max") == 0) return copy_str(fmt_num(alg_widget_style_number(w, ALGUI_STYLE_SLIDER_MAX, 100.0f, ALG_STATE_NORMAL)), buf, cap);
    return -1;
}
int32_t ALG_CALL slider_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "change") == 0) { algui_slider_on_change(w, &fire_f32, slot); return 1; }
    return 0;
}

// --- combo_box ---
int32_t ALG_CALL combo_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "selected") == 0) { algui_combo_box_set_selected(w, to_int(v, -1)); return 1; }
    if (std::strcmp(k, "editable") == 0) { algui_combo_box_set_editable(w, to_bool(v) ? 1 : 0); return 1; }
    if (std::strcmp(k, "text") == 0) { algui_combo_box_set_text(w, v ? v : ""); return 1; }
    if (std::strcmp(k, "items") == 0) {
        algui_combo_box_set_model(w, nullptr);
        if (v) {
            for (const auto& item : split_list(v)) algui_combo_box_add_item(w, item.c_str());
        }
        return 1;
    }
    return 0;
}
int32_t ALG_CALL combo_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "selected") == 0) return copy_str(std::to_string(algui_combo_box_selected(w)), buf, cap);
    if (std::strcmp(k, "editable") == 0) return copy_str(algui_combo_box_editable(w) ? "1" : "0", buf, cap);
    if (std::strcmp(k, "text") == 0) {
        char tmp[512] = {};
        const int32_t n = algui_combo_box_text(w, tmp, static_cast<int32_t>(sizeof(tmp)));
        return copy_str(n > 0 ? std::string_view(tmp, static_cast<size_t>(std::min<int32_t>(n, 511))) : std::string_view{}, buf, cap);
    }
    return -1;
}
int32_t ALG_CALL combo_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "change") == 0) { algui_combo_box_on_change(w, &fire_i32, slot); return 1; }
    return 0;
}

// --- number_box ---
int32_t ALG_CALL number_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "value") == 0) { algui_number_box_set(w, to_int(v, 0)); return 1; }
    if (std::strcmp(k, "min") == 0) { algui_number_box_set_range(w, to_int(v, 0), algui_number_box_max(w)); return 1; }
    if (std::strcmp(k, "max") == 0) { algui_number_box_set_range(w, algui_number_box_min(w), to_int(v, 100)); return 1; }
    if (std::strcmp(k, "step") == 0) { algui_number_box_set_step(w, to_int(v, 1)); return 1; }
    if (std::strcmp(k, "wrap") == 0) { algui_number_box_set_wrap(w, to_bool(v) ? 1 : 0); return 1; }
    return 0;
}
int32_t ALG_CALL number_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "value") == 0) return copy_str(std::to_string(algui_number_box_get(w)), buf, cap);
    if (std::strcmp(k, "min") == 0) return copy_str(std::to_string(algui_number_box_min(w)), buf, cap);
    if (std::strcmp(k, "max") == 0) return copy_str(std::to_string(algui_number_box_max(w)), buf, cap);
    if (std::strcmp(k, "step") == 0) return copy_str(std::to_string(algui_number_box_step(w)), buf, cap);
    if (std::strcmp(k, "wrap") == 0) return copy_str(algui_number_box_wrap(w) ? "1" : "0", buf, cap);
    return -1;
}
int32_t ALG_CALL number_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "change") == 0) { algui_number_box_on_change(w, &fire_i32, slot); return 1; }
    if (std::strcmp(ev, "delta") == 0) { algui_number_box_on_delta(w, &fire_number_delta, slot); return 1; }
    return 0;
}

// --- hyperlink ---
int32_t ALG_CALL hyperlink_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "text") == 0) { algui_hyperlink_set_text(w, v ? v : ""); return 1; }
    return 0;
}
int32_t ALG_CALL hyperlink_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "text") == 0) {
        const char* t = algui_hyperlink_text(w);
        return copy_str(t ? t : "", buf, cap);
    }
    return -1;
}
int32_t ALG_CALL hyperlink_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "activate") == 0 || std::strcmp(ev, "click") == 0) {
        algui_hyperlink_on_activate(w, &fire_link, slot);
        return 1;
    }
    return 0;
}

// --- image_view ---
int32_t ALG_CALL image_view_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "src") == 0) {
        alg_widget_set_style_string(w, "image-src", v ? v : "", ALG_STYLE_ANY_STATE);
        if (!v || !*v) { algui_image_view_set(w, 0); return 1; }
        alg_engine eng = alg_widget_engine(w);
        if (eng) {
            alg_image img = alg_image_load(eng, v);
            if (img) algui_image_view_set(w, img);
        }
        return 1;
    }
    if (std::strcmp(k, "index") == 0) { algui_image_view_set_index(w, to_int(v, 0)); return 1; }
    return 0;
}
int32_t ALG_CALL image_view_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "src") == 0) {
        const char* s = alg_widget_style_string(w, "image-src", "", ALG_STATE_NORMAL);
        return copy_str(s ? s : "", buf, cap);
    }
    if (std::strcmp(k, "index") == 0) return copy_str(std::to_string(algui_image_view_index(w)), buf, cap);
    return -1;
}
int32_t ALG_CALL image_view_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "change") == 0) { algui_image_view_on_change(w, &fire_i32, slot); return 1; }
    return 0;
}

// --- icon_button ---
int32_t ALG_CALL icon_btn_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "icon-align") == 0) { algui_icon_button_set_icon_align(w, to_int(v, 0)); return 1; }
    if (std::strcmp(k, "icon-size") == 0) { algui_icon_button_set_icon_size(w, static_cast<float>(to_double(v, 16.0))); return 1; }
    if (std::strcmp(k, "icon-gap") == 0) { algui_icon_button_set_gap(w, static_cast<float>(to_double(v, 6.0))); return 1; }
    if (std::strcmp(k, "src") == 0) {
        alg_widget_set_style_string(w, "icon-src", v ? v : "", ALG_STYLE_ANY_STATE);
        if (v && *v) {
            if (alg_engine eng = alg_widget_engine(w)) {
                if (alg_image img = alg_image_load(eng, v)) algui_icon_button_set_icon(w, img);
            }
        } else {
            algui_icon_button_set_icon(w, 0);
        }
        return 1;
    }
    return 0;
}
int32_t ALG_CALL icon_btn_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "src") == 0) {
        const char* s = alg_widget_style_string(w, "icon-src", "", ALG_STATE_NORMAL);
        return copy_str(s ? s : "", buf, cap);
    }
    return -1;
}

// --- split_button ---
int32_t ALG_CALL split_btn_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "text") == 0) { algui_split_button_set_text(w, v ? v : ""); return 1; }
    if (std::strcmp(k, "indicator-color") == 0) {
        alg_color c{59, 130, 246, 255};
        if (parse_color_simple(v, c)) algui_split_button_set_indicator(w, c, 0);
        return 1;
    }
    return 0;
}
int32_t ALG_CALL split_btn_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "click") == 0) { algui_split_button_on_click(w, &fire_void, slot); return 1; }
    if (std::strcmp(ev, "dropdown") == 0) { algui_split_button_on_dropdown(w, &fire_void, slot); return 1; }
    return 0;
}

// --- tab ---
int32_t ALG_CALL tab_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "selected") == 0) { algui_tab_set_selected(w, to_int(v, 0)); return 1; }
    if (std::strcmp(k, "page-titles") == 0) {
        while (algui_tab_count(w) > 0) algui_tab_close_page(w, algui_tab_count(w) - 1);
        if (v) {
            for (const auto& t : split_list(v)) algui_tab_add_page(w, t.c_str());
        }
        return 1;
    }
    return 0;
}
int32_t ALG_CALL tab_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "selected") == 0) return copy_str(std::to_string(algui_tab_selected(w)), buf, cap);
    if (std::strcmp(k, "page-titles") == 0) {
        std::string all;
        const int32_t n = algui_tab_count(w);
        for (int32_t i = 0; i < n; ++i) {
            if (i > 0) all.push_back('|');
            const char* t = algui_tab_page_title(w, i);
            if (t) all += t;
        }
        return copy_str(all, buf, cap);
    }
    return -1;
}
int32_t ALG_CALL tab_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "change") == 0) { algui_tab_on_change(w, &fire_i32, slot); return 1; }
    return 0;
}

// --- segmented ---
int32_t ALG_CALL segmented_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "selected") == 0) { algui_segmented_set_selected(w, to_int(v, 0)); return 1; }
    if (std::strcmp(k, "items") == 0) {
        if (v && algui_segmented_count(w) == 0) {
            for (const auto& it : split_list(v)) algui_segmented_add(w, it.c_str());
        }
        return 1;
    }
    return 0;
}
int32_t ALG_CALL segmented_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "selected") == 0) return copy_str(std::to_string(algui_segmented_selected(w)), buf, cap);
    return -1;
}
int32_t ALG_CALL segmented_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "change") == 0) { algui_segmented_on_change(w, &fire_i32, slot); return 1; }
    return 0;
}

// --- splitter ---
int32_t ALG_CALL splitter_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "orientation") == 0) { algui_splitter_set_orientation(w, to_int(v, 0)); return 1; }
    return 0;
}
int32_t ALG_CALL splitter_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "orientation") == 0) return copy_str(std::to_string(algui_splitter_orientation(w)), buf, cap);
    return -1;
}

// --- accordion ---
int32_t ALG_CALL accordion_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "items") == 0) {
        algui_accordion_clear(w);
        if (v) {
            for (const auto& it : split_list(v)) algui_accordion_add_group(w, it.c_str(), 0);
        }
        return 1;
    }
    if (std::strcmp(k, "selected") == 0) { algui_accordion_set_selected(w, to_int(v, 0)); return 1; }
    return 0;
}
int32_t ALG_CALL accordion_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "selected") == 0) return copy_str(std::to_string(algui_accordion_selected(w)), buf, cap);
    if (std::strcmp(k, "items") == 0) {
        std::string all;
        const int32_t n = algui_accordion_group_count(w);
        for (int32_t i = 0; i < n; ++i) {
            if (i > 0) all.push_back('|');
            if (const char* t = algui_accordion_title(w, i)) all += t;
        }
        return copy_str(all, buf, cap);
    }
    return -1;
}
int32_t ALG_CALL accordion_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "change") == 0) { algui_accordion_on_change(w, &fire_expand, slot); return 1; }
    return 0;
}

// --- roll_menu ---
int32_t ALG_CALL roll_menu_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "items") == 0) {
        algui_roll_menu_clear(w);
        if (v) {
            // 格式："分组1:项A,项B|分组2:项C,项D"
            for (const auto& grp : split_list(v, '|', '\n')) {
                const size_t colon = grp.find(':');
                const std::string title = (colon == std::string::npos) ? grp : grp.substr(0, colon);
                const int32_t gid = algui_roll_menu_add_group(w, title.c_str(), 1);
                if (gid > 0 && colon != std::string::npos) {
                    for (const auto& item : split_list(std::string_view(grp).substr(colon + 1), ',', '\0')) {
                        algui_roll_menu_add_item(w, gid, item.c_str());
                    }
                }
            }
        }
        return 1;
    }
    if (std::strcmp(k, "single-expand") == 0) { algui_roll_menu_set_single_expand(w, to_bool(v) ? 1 : 0); return 1; }
    if (std::strcmp(k, "layout-mode") == 0) { algui_roll_menu_set_layout_mode(w, to_int(v, 0)); return 1; }
    return 0;
}
int32_t ALG_CALL roll_menu_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "single-expand") == 0) return copy_str(algui_roll_menu_single_expand(w) ? "1" : "0", buf, cap);
    if (std::strcmp(k, "layout-mode") == 0) return copy_str(std::to_string(algui_roll_menu_layout_mode(w)), buf, cap);
    if (std::strcmp(k, "selected") == 0) return copy_str(std::to_string(algui_roll_menu_selected_item(w)), buf, cap);
    return -1;
}
int32_t ALG_CALL roll_menu_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "select") == 0 || std::strcmp(ev, "change") == 0) {
        algui_roll_menu_on_item_select(w, &fire_i32_i32, slot);
        return 1;
    }
    if (std::strcmp(ev, "click") == 0) {
        algui_roll_menu_on_item_click(w, &fire_i32_i32, slot);
        return 1;
    }
    return 0;
}

// --- circle_progress ---
int32_t ALG_CALL circle_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "value") == 0) { algui_circle_progress_set(w, static_cast<float>(to_double(v, 0.0))); return 1; }
    if (std::strcmp(k, "range") == 0) { algui_circle_progress_set_range(w, static_cast<float>(to_double(v, 100.0))); return 1; }
    return 0;
}
int32_t ALG_CALL circle_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "value") == 0) return copy_str(fmt_num(algui_circle_progress_value(w)), buf, cap);
    if (std::strcmp(k, "range") == 0) return copy_str(fmt_num(algui_circle_progress_range(w)), buf, cap);
    return -1;
}

// --- date_box / lunar_date_box ---
int32_t ALG_CALL date_box_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "date") == 0) {
        int32_t y = 2026, m = 1, d = 1;
        if (parse_ymd(v, y, m, d)) algui_date_box_set_date(w, y, m, d);
        return 1;
    }
    if (std::strcmp(k, "format") == 0) { algui_date_box_set_format(w, to_int(v, 0)); return 1; }
    if (std::strcmp(k, "show-lunar") == 0) { algui_date_box_set_show_lunar(w, to_bool(v) ? 1 : 0); return 1; }
    return lunar_common_set(true, w, k, v);
}
int32_t ALG_CALL date_box_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "date") == 0) {
        int32_t y = 0, m = 0, d = 0;
        if (!algui_date_box_date(w, &y, &m, &d)) return copy_str("", buf, cap);
        char tmp[32];
        std::snprintf(tmp, sizeof(tmp), "%04d-%02d-%02d", y, m, d);
        return copy_str(tmp, buf, cap);
    }
    if (std::strcmp(k, "format") == 0) return copy_str(std::to_string(algui_date_box_format(w)), buf, cap);
    if (std::strcmp(k, "show-lunar") == 0) return copy_str(algui_date_box_show_lunar(w) ? "1" : "0", buf, cap);
    if (std::strcmp(k, "text") == 0) {
        char tmp[128] = {};
        const int32_t n = algui_date_box_text(w, tmp, static_cast<int32_t>(sizeof(tmp)));
        return copy_str(n > 0 ? std::string_view(tmp, static_cast<size_t>(std::min<int32_t>(n, 127))) : std::string_view{}, buf, cap);
    }
    return lunar_common_get(true, w, k, buf, cap);
}
int32_t ALG_CALL date_box_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "change") == 0) { algui_date_box_on_change(w, &fire_date, slot); return 1; }
    return 0;
}

// --- calendar / lunar_calendar ---
int32_t ALG_CALL calendar_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "date") == 0) {
        int32_t y = 2026, m = 1, d = 1;
        if (parse_ymd(v, y, m, d)) {
            algui_calendar_set_view(w, y, m);
            algui_calendar_set_date(w, y, m, d);
        }
        return 1;
    }
    if (std::strcmp(k, "show-lunar") == 0) { algui_calendar_set_show_lunar(w, to_bool(v) ? 1 : 0); return 1; }
    return lunar_common_set(false, w, k, v);
}
int32_t ALG_CALL calendar_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "date") == 0) {
        int32_t y = 0, m = 0, d = 0;
        if (!algui_calendar_date(w, &y, &m, &d)) return copy_str("", buf, cap);
        char tmp[32];
        std::snprintf(tmp, sizeof(tmp), "%04d-%02d-%02d", y, m, d);
        return copy_str(tmp, buf, cap);
    }
    if (std::strcmp(k, "show-lunar") == 0) return copy_str(algui_calendar_show_lunar(w) ? "1" : "0", buf, cap);
    if (std::strcmp(k, "text") == 0) {
        int32_t y = 0, m = 0, d = 0;
        if (!lunar_read_solar(false, w, y, m, d)) return copy_str("", buf, cap);
        char fmt[128] = {};
        algui_calendar_format_text(w, fmt, static_cast<int32_t>(sizeof(fmt)));
        char tmp[160] = {};
        const int32_t n = algui_date_format_lunar(y, m, d, fmt, tmp, static_cast<int32_t>(sizeof(tmp)));
        return copy_str(n > 0 ? std::string_view(tmp, static_cast<size_t>(std::min<int32_t>(n, 159))) : std::string_view{}, buf, cap);
    }
    return lunar_common_get(false, w, k, buf, cap);
}
int32_t ALG_CALL calendar_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "change") == 0) { algui_calendar_on_change(w, &fire_date, slot); return 1; }
    if (std::strcmp(ev, "activate") == 0) { algui_calendar_on_pick(w, &fire_date, slot); return 1; }
    return 0;
}

// --- hotkey_box ---
int32_t ALG_CALL hotkey_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "text") == 0) {
        char tmp[64] = {};
        const int32_t n = algui_hotkey_box_text(w, tmp, static_cast<int32_t>(sizeof(tmp)));
        return copy_str(n > 0 ? std::string_view(tmp, static_cast<size_t>(std::min<int32_t>(n, 63))) : std::string_view{}, buf, cap);
    }
    if (std::strcmp(k, "hotkey") == 0) return copy_str(std::to_string(algui_hotkey_box_hotkey(w)), buf, cap);
    return -1;
}
int32_t ALG_CALL hotkey_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "change") == 0) { algui_hotkey_box_on_change(w, &fire_i32_i32, slot); return 1; }
    return 0;
}

// --- ip_address ---
int32_t ALG_CALL ip_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "ip") == 0 || std::strcmp(k, "text") == 0) {
        if (!v || !*v) { algui_ip_address_clear(w); return 1; }
        int a = 0, b = 0, c = 0, d = 0;
        if (std::sscanf(v, "%d.%d.%d.%d", &a, &b, &c, &d) == 4) {
            int32_t arr[4] = {a, b, c, d};
            algui_ip_address_set(w, arr);
        }
        return 1;
    }
    return 0;
}
int32_t ALG_CALL ip_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "ip") == 0 || std::strcmp(k, "text") == 0) {
        int32_t arr[4] = {-1, -1, -1, -1};
        algui_ip_address_get(w, arr);
        if (algui_ip_address_is_blank(w)) return copy_str("", buf, cap);
        char tmp[32];
        std::snprintf(tmp, sizeof(tmp), "%d.%d.%d.%d", arr[0], arr[1], arr[2], arr[3]);
        return copy_str(tmp, buf, cap);
    }
    return -1;
}
int32_t ALG_CALL ip_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "change") == 0) { algui_ip_address_on_change(w, &fire_ip, slot); return 1; }
    return 0;
}

// --- color_picker ---
int32_t ALG_CALL color_picker_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "color") == 0) {
        alg_color c{};
        if (parse_color_simple(v, c)) algui_color_picker_set_color(w, c);
        return 1;
    }
    if (std::strcmp(k, "allow-none") == 0) { algui_color_picker_set_allow_none(w, to_bool(v) ? 1 : 0); return 1; }
    return 0;
}
int32_t ALG_CALL color_picker_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "color") == 0) {
        const alg_color c = algui_color_picker_color(w);
        char tmp[16];
        std::snprintf(tmp, sizeof(tmp), "#%02X%02X%02X", unsigned(c.r), unsigned(c.g), unsigned(c.b));
        return copy_str(tmp, buf, cap);
    }
    return -1;
}
int32_t ALG_CALL color_picker_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "change") == 0) { algui_color_picker_on_change(w, &fire_color, slot); return 1; }
    if (std::strcmp(ev, "commit") == 0) { algui_color_picker_on_commit(w, &fire_color, slot); return 1; }
    return 0;
}

} // namespace algui::reflect_detail
