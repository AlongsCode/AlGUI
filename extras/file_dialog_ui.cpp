// 文件对话框（algui.file_dialog）模型回调、控件交互、布局主题与消息过程。
#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "file_dialog_internal.h"
#include "shared/surface_color.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <new>
#include <string>
#include <vector>

namespace algui::file_dialog {

namespace fs = std::filesystem;

namespace {

// 模型回调（零副本对接 ComboBox / ListView）

int32_t ALG_CALL fd_loc_row_count(void* user) {
    auto* s = static_cast<FileDialogState*>(user);
    return s != nullptr ? static_cast<int32_t>(s->locations.size()) : 0;
}
int32_t ALG_CALL fd_loc_cell_text(void* user, int32_t row, int32_t col, char* buf, int32_t cap) {
    (void)col;
    auto* s = static_cast<FileDialogState*>(user);
    if (s == nullptr || row < 0 || row >= static_cast<int32_t>(s->locations.size())) return 0;
    return copy_str_out(s->locations[static_cast<size_t>(row)].display, buf, cap);
}

int32_t ALG_CALL fd_filter_row_count(void* user) {
    auto* s = static_cast<FileDialogState*>(user);
    return s != nullptr ? static_cast<int32_t>(s->filters.size()) : 0;
}
int32_t ALG_CALL fd_filter_cell_text(void* user, int32_t row, int32_t col, char* buf, int32_t cap) {
    (void)col;
    auto* s = static_cast<FileDialogState*>(user);
    if (s == nullptr || row < 0 || row >= static_cast<int32_t>(s->filters.size())) return 0;
    return copy_str_out(s->filters[static_cast<size_t>(row)].label, buf, cap);
}

int32_t ALG_CALL fd_list_row_count(void* user) {
    auto* s = static_cast<FileDialogState*>(user);
    return s != nullptr ? static_cast<int32_t>(s->entries.size()) : 0;
}
int32_t ALG_CALL fd_list_cell_text(void* user, int32_t row, int32_t col, char* buf, int32_t cap) {
    auto* s = static_cast<FileDialogState*>(user);
    if (s == nullptr || row < 0 || row >= static_cast<int32_t>(s->entries.size())) return 0;
    const DirItem& it = s->entries[static_cast<size_t>(row)];
    switch (col) {
        case 0: return copy_str_out(it.name, buf, cap);
        case 1: return copy_str_out(it.mtime_str, buf, cap);
        case 2: return copy_str_out(it.type_str, buf, cap);
        case 3: return copy_str_out(it.size_str, buf, cap);
        default: return 0;
    }
}
alg_image ALG_CALL fd_list_cell_icon(void* user, int32_t row, int32_t col) {
    auto* s = static_cast<FileDialogState*>(user);
    if (s == nullptr || col != 0 || row < 0 || row >= static_cast<int32_t>(s->entries.size())) {
        return 0;
    }
    const int k = static_cast<int>(s->entries[static_cast<size_t>(row)].icon_kind);
    return (k >= 0 && k < static_cast<int>(FileIconKind::Count)) ? s->icons[k] : 0;
}

// 控件事件回调

void ALG_CALL fd_on_location_change(alg_widget cmb, int32_t id, void* user) {
    (void)cmb;
    alg_widget self = alg_widget_from_user(user);
    FileDialogState* s = fd_of(self);
    if (s == nullptr || s->suppress != 0) return;
    if (id < 0 || id >= static_cast<int32_t>(s->locations.size())) return;
    fd_navigate(self, *s, s->locations[static_cast<size_t>(id)].path_utf8, true);
}

void ALG_CALL fd_on_back_click(alg_widget btn, void* user) {
    (void)btn;
    algui_file_dialog_go_back(alg_widget_from_user(user));
}

void ALG_CALL fd_on_up_click(alg_widget btn, void* user) {
    (void)btn;
    algui_file_dialog_go_up(alg_widget_from_user(user));
}

void ALG_CALL fd_on_new_folder_click(alg_widget btn, void* user) {
    (void)btn;
    alg_widget self = alg_widget_from_user(user);
    FileDialogState* s = fd_of(self);
    if (s == nullptr || s->current_dir.empty()) return;
    const fs::path base = path_from_utf8(s->current_dir);
    std::error_code ec;
    std::string chosen_name;
    fs::path chosen_path;
    for (int i = 1; i < 1000; ++i) {
        chosen_name = (i == 1) ? "新建文件夹" : ("新建文件夹 (" + std::to_string(i) + ")");
        chosen_path = base / path_from_utf8(chosen_name);
        if (!fs::exists(chosen_path, ec)) break;
    }
    if (fs::create_directory(chosen_path, ec)) {
        fd_refresh_entries(self, *s);
        for (int32_t i = 0; i < static_cast<int32_t>(s->entries.size()); ++i) {
            if (s->entries[static_cast<size_t>(i)].name == chosen_name) {
                algui_list_view_set_selected(s->list_view, i);
                algui_list_view_scroll_to_row(s->list_view, i);
                break;
            }
        }
    }
}

void ALG_CALL fd_on_view_mode_click(alg_widget btn, void* user) {
    (void)btn;
    alg_widget self = alg_widget_from_user(user);
    FileDialogState* s = fd_of(self);
    if (s == nullptr) return;
    const int32_t next = (s->view_mode + 1) % 4;
    fd_apply_view_mode(self, *s, next);
}

void ALG_CALL fd_on_place_click(alg_widget btn, void* user) {
    alg_widget self = alg_widget_from_user(user);
    FileDialogState* s = fd_of(self);
    if (s == nullptr) return;
    for (size_t i = 0; i < s->place_btns.size() && i < s->places.size(); ++i) {
        if (s->place_btns[i] == btn) {
            fd_navigate(self, *s, s->places[i].path_utf8, true);
            break;
        }
    }
}

void ALG_CALL fd_on_list_select(alg_widget lv, int32_t row, void* user) {
    alg_widget self = alg_widget_from_user(user);
    FileDialogState* s = fd_of(self);
    if (s == nullptr || s->suppress != 0) return;
    fd_clear_confirm(self, *s);
    fd_sync_ok_label(*s);

    if (row < 0 || row >= static_cast<int32_t>(s->entries.size())) return;

    if (s->mode == ALGUI_FILE_DLG_FOLDER) {
        const DirItem& it = s->entries[static_cast<size_t>(row)];
        if (it.is_dir && s->edit_filename != 0) {
            alg_widget_set_text(s->edit_filename, it.name.c_str());
        }
        return;
    }

    // 多选时用引号分别包裹各文件名。
    if (s->mode == ALGUI_FILE_DLG_OPEN && (s->flags & ALG_OFN_ALLOWMULTISELECT) != 0) {
        const int32_t sel_n = algui_list_view_selected_count(lv);
        if (sel_n > 1) {
            std::string joined;
            int32_t file_count = 0;
            for (int32_t i = 0; i < static_cast<int32_t>(s->entries.size()); ++i) {
                if (algui_list_view_is_selected(lv, i) != 0 &&
                    !s->entries[static_cast<size_t>(i)].is_dir) {
                    if (!joined.empty()) joined.push_back(' ');
                    joined.push_back('"');
                    joined += s->entries[static_cast<size_t>(i)].name;
                    joined.push_back('"');
                    ++file_count;
                }
            }
            if (file_count > 1 && s->edit_filename != 0) {
                alg_widget_set_text(s->edit_filename, joined.c_str());
                return;
            }
        }
    }

    // 单选文件回填文件名框；选中文件夹时不覆盖已有文件名（保存模式便捷）
    const DirItem& it = s->entries[static_cast<size_t>(row)];
    if (!it.is_dir && s->edit_filename != 0) {
        alg_widget_set_text(s->edit_filename, it.name.c_str());
    }
}

void ALG_CALL fd_on_list_activate(alg_widget lv, int32_t row, void* user) {
    (void)lv;
    alg_widget self = alg_widget_from_user(user);
    FileDialogState* s = fd_of(self);
    if (s == nullptr || row < 0 || row >= static_cast<int32_t>(s->entries.size())) return;
    const DirItem it = s->entries[static_cast<size_t>(row)];
    if (it.is_dir) {
        if (s->mode == ALGUI_FILE_DLG_FOLDER && s->edit_filename != 0) {
            alg_widget_set_text(s->edit_filename, "");
        }
        fd_navigate(self, *s, it.full_path, true);
        return;
    }
    if (s->edit_filename != 0) {
        alg_widget_set_text(s->edit_filename, it.name.c_str());
    }
    fd_accept_impl(self, *s);
}

void ALG_CALL fd_on_filter_change(alg_widget cmb, int32_t id, void* user) {
    (void)cmb;
    alg_widget self = alg_widget_from_user(user);
    FileDialogState* s = fd_of(self);
    if (s == nullptr || s->suppress != 0) return;
    if (id < 0 || id >= static_cast<int32_t>(s->filters.size())) return;
    s->filter_index = id;
    s->custom_wildcard.clear();
    fd_refresh_entries(self, *s);
}

void ALG_CALL fd_on_ok_click(alg_widget btn, void* user) {
    (void)btn;
    alg_widget self = alg_widget_from_user(user);
    FileDialogState* s = fd_of(self);
    if (s == nullptr) return;
    // 在保存模式下也允许直接打开选中的目录。
    if (s->mode == ALGUI_FILE_DLG_SAVE && s->list_view != 0) {
        const int32_t row = algui_list_view_selected(s->list_view);
        if (row >= 0 && row < static_cast<int32_t>(s->entries.size()) &&
            s->entries[static_cast<size_t>(row)].is_dir) {
            const std::string next_dir = s->entries[static_cast<size_t>(row)].full_path;
            fd_navigate(self, *s, next_dir, true);
            return;
        }
    }
    fd_accept_impl(self, *s);
}

void ALG_CALL fd_on_cancel_click(alg_widget btn, void* user) {
    (void)btn;
    alg_widget self = alg_widget_from_user(user);
    FileDialogState* s = fd_of(self);
    if (s != nullptr) fd_cancel_impl(self, *s);
}

void ALG_CALL fd_on_confirm_yes(alg_widget btn, void* user) {
    (void)btn;
    alg_widget self = alg_widget_from_user(user);
    FileDialogState* s = fd_of(self);
    if (s == nullptr) return;
    if (s->confirm_kind == ConfirmKind::Overwrite || s->confirm_kind == ConfirmKind::Create) {
        const std::string p = s->pending_path;
        const uint32_t fl = s->pending_flags;
        fd_clear_confirm(self, *s);
        fd_commit_accept(self, *s, {p}, fl);
    }
}

void ALG_CALL fd_on_confirm_no(alg_widget btn, void* user) {
    (void)btn;
    alg_widget self = alg_widget_from_user(user);
    FileDialogState* s = fd_of(self);
    if (s != nullptr) {
        fd_clear_confirm(self, *s);
        if (s->edit_filename != 0) alg_widget_set_focus(s->edit_filename);
    }
}

int32_t ALG_CALL fd_on_child_key(alg_widget w, int32_t key, int32_t shift,
                                 int32_t ctrl, int32_t alt, void* user) {
    (void)shift; (void)alt;
    alg_widget self = alg_widget_from_user(user);
    FileDialogState* s = fd_of(self);
    if (s == nullptr) return 0;
    if (key == ALG_KEY_ESCAPE) {
        if (s->confirm_kind != ConfirmKind::None) {
            fd_clear_confirm(self, *s);
        } else {
            fd_cancel_impl(self, *s);
        }
        return 1;
    }
    if (w == s->edit_filename && key == ALG_KEY_ENTER) {
        fd_accept_impl(self, *s);
        return 1;
    }
    // 列表获得焦点时按退格键返回上级目录。
    if (w == s->list_view && key == ALG_KEY_BACKSPACE) {
        if (ctrl != 0) algui_file_dialog_go_back(self);
        else algui_file_dialog_go_up(self);
        return 1;
    }
    return 0;
}

} // namespace

// 布局与主题

void fd_layout(alg_widget self, FileDialogState& s) {
    const alg_rect b = alg_widget_get_bounds(self);
    s.laid_x = b.x; s.laid_y = b.y; s.laid_w = b.w; s.laid_h = b.h;
    if (b.w <= 1.0f || b.h <= 1.0f) return;

    auto place = [](alg_widget w, float x, float y, float ww, float hh) {
        if (w == 0) return;
        const alg_rect r{std::floor(x), std::floor(y), std::max(0.0f, std::floor(ww)),
                         std::max(0.0f, std::floor(hh))};
        alg_widget_set_bounds(w, &r);
    };

    const float pad = 12.0f;
    const float gap = 6.0f;
    float y = b.y + 10.0f;

    // 标题行
    place(s.lbl_title, b.x + pad, y, b.w - pad * 2.0f, 20.0f);
    y += 24.0f;

    // 顶栏：位置标签 + 路径下拉 + 4 工具按钮
    const float top_h = 26.0f;
    const float lbl_loc_w = 52.0f;
    const float btn_sq = 28.0f;
    const float btn_view_w = 48.0f;
    const float tools_w = btn_sq * 3.0f + btn_view_w + gap * 3.0f;
    const float cmb_x = b.x + pad + lbl_loc_w + 4.0f;
    const float cmb_w = std::max(80.0f, b.w - pad * 2.0f - lbl_loc_w - 4.0f - tools_w - 8.0f);

    place(s.lbl_look_in, b.x + pad, y, lbl_loc_w, top_h);
    place(s.cmb_location, cmb_x, y, cmb_w, top_h);
    float tx = cmb_x + cmb_w + 8.0f;
    place(s.btn_back, tx, y, btn_sq, top_h); tx += btn_sq + gap;
    place(s.btn_up, tx, y, btn_sq, top_h); tx += btn_sq + gap;
    place(s.btn_new_folder, tx, y, btn_sq, top_h); tx += btn_sq + gap;
    place(s.btn_view_mode, tx, y, btn_view_w, top_h);
    y += top_h + 10.0f;

    // 底栏高度估算
    const bool show_filter = (s.mode != ALGUI_FILE_DLG_FOLDER);
    const bool show_ro = (s.mode == ALGUI_FILE_DLG_OPEN && (s.flags & ALG_OFN_HIDEREADONLY) == 0);
    const bool has_confirm = (s.confirm_kind != ConfirmKind::None);

    const float row_h = 26.0f;
    const float bottom_rows_h = show_filter ? (row_h * 2.0f + 8.0f) : row_h;
    const float ro_extra_h = show_ro ? 24.0f : 0.0f;
    const float confirm_h = has_confirm ? 36.0f : 0.0f;
    const float bottom_total_h = bottom_rows_h + ro_extra_h + confirm_h + 10.0f + pad;
    const float mid_h = std::max(80.0f, (b.y + b.h) - y - bottom_total_h);

    // 左侧 Places 栏（ALG_OFN_NOPLACESBAR 时隐藏并把宽度还给列表）
    const bool show_places = ((s.flags & ALG_OFN_NOPLACESBAR) == 0) && !s.place_btns.empty();
    const float places_w = show_places ? 98.0f : 0.0f;
    float py = y + 4.0f;
    for (size_t i = 0; i < s.place_btns.size(); ++i) {
        alg_widget_set_visible(s.place_btns[i], show_places ? 1 : 0);
        if (show_places) {
            place(s.place_btns[i], b.x + pad + 4.0f, py, places_w - 8.0f, 30.0f);
            py += 34.0f;
        }
    }

    // 中央 ListView
    const float list_x = b.x + pad + (show_places ? (places_w + 8.0f) : 0.0f);
    const float list_w = std::max(120.0f, b.x + b.w - pad - list_x);
    place(s.list_view, list_x, y, list_w, mid_h);

    float by = y + mid_h + 10.0f;

    // 可选内联非阻塞确认条
    if (has_confirm) {
        const bool is_ask = (s.confirm_kind == ConfirmKind::Overwrite ||
                             s.confirm_kind == ConfirmKind::Create);
        const float no_w = 64.0f;
        const float yes_w = is_ask ? 64.0f : 0.0f;
        const float btns_w = no_w + (is_ask ? (yes_w + 6.0f) : 0.0f);
        place(s.lbl_confirm, b.x + pad + 10.0f, by + 4.0f,
              std::max(60.0f, b.w - pad * 2.0f - btns_w - 24.0f), 24.0f);
        float cbx = b.x + b.w - pad - 8.0f - no_w;
        place(s.btn_confirm_no, cbx, by + 4.0f, no_w, 24.0f);
        if (is_ask) {
            place(s.btn_confirm_yes, cbx - 6.0f - yes_w, by + 4.0f, yes_w, 24.0f);
        }
        by += confirm_h;
    }

    // 底栏：文件名 + 文件类型 + 确定/取消 + 只读复选框
    const float bot_lbl_w = 64.0f;
    const float action_w = 92.0f;
    const float edit_x = b.x + pad + bot_lbl_w + 4.0f;
    const float action_x = b.x + b.w - pad - action_w;
    const float edit_w = std::max(80.0f, action_x - 10.0f - edit_x);

    place(s.lbl_filename, b.x + pad, by, bot_lbl_w, row_h);
    place(s.edit_filename, edit_x, by, edit_w, row_h);
    place(s.btn_ok, action_x, by, action_w, row_h);

    if (show_filter) {
        const float row2_y = by + row_h + 8.0f;
        alg_widget_set_visible(s.lbl_filter, 1);
        alg_widget_set_visible(s.cmb_filter, 1);
        place(s.lbl_filter, b.x + pad, row2_y, bot_lbl_w, row_h);
        place(s.cmb_filter, edit_x, row2_y, edit_w, row_h);
        place(s.btn_cancel, action_x, row2_y, action_w, row_h);
        by = row2_y + row_h + 4.0f;
    } else {
        alg_widget_set_visible(s.lbl_filter, 0);
        alg_widget_set_visible(s.cmb_filter, 0);
        // 文件夹模式：取消按钮紧靠确定按钮左侧，单行整齐
        place(s.btn_cancel, action_x - 8.0f - action_w, by, action_w, row_h);
        place(s.edit_filename, edit_x, by, std::max(80.0f, action_x - 8.0f - action_w - 10.0f - edit_x), row_h);
        by += row_h + 4.0f;
    }

    if (s.chk_readonly != 0) {
        alg_widget_set_visible(s.chk_readonly, show_ro ? 1 : 0);
        if (show_ro) {
            place(s.chk_readonly, edit_x, by, 180.0f, 22.0f);
        }
    }
}

void fd_apply_theme(alg_widget self, FileDialogState& s) {
    const alg_color bg = alg_widget_style_color(self, ALG_STYLE_BACKGROUND, kClassicFace, ALG_STATE_NORMAL);
    const alg_color text = alg_widget_style_color(self, ALG_STYLE_TEXT_COLOR, kClassicText, ALG_STATE_NORMAL);
    const alg_color border = alg_widget_style_color(self, ALG_STYLE_BORDER_COLOR, kClassicBorder, ALG_STATE_NORMAL);
    const bool dark = algui::extras::is_dark_surface(bg);

    const alg_color def_surface = dark ? color_mix(bg, alg_color{0, 0, 0, 255}, 0.24f)
                                       : alg_color{255, 255, 255, 255};
    const alg_color def_btn_bg  = dark ? color_mix(bg, alg_color{255, 255, 255, 255}, 0.08f)
                                       : alg_color{244, 245, 248, 255};
    const alg_color def_accent  = dark ? alg_color{122, 102, 232, 255}
                                       : alg_color{58, 123, 213, 255};

    const alg_color surface = alg_widget_style_color(self, ALGUI_STYLE_FILD_SURFACE, def_surface, ALG_STATE_NORMAL);
    const alg_color btn_bg  = alg_widget_style_color(self, ALGUI_STYLE_FILD_BUTTON_BG, def_btn_bg, ALG_STATE_NORMAL);
    const alg_color accent  = alg_widget_style_color(self, ALGUI_STYLE_FILD_ACCENT, def_accent, ALG_STATE_NORMAL);

    if (s.themed != 0 && color_eq(bg, s.th_bg) && color_eq(text, s.th_text) &&
        color_eq(border, s.th_border) && color_eq(accent, s.th_accent) &&
        color_eq(surface, s.th_surface) && color_eq(btn_bg, s.th_btn_bg)) {
        return;
    }
    s.themed = 1;
    s.th_bg = bg; s.th_text = text; s.th_border = border;
    s.th_accent = accent; s.th_surface = surface; s.th_btn_bg = btn_bg;

    const alg_color muted = color_mix(text, bg, 0.35f);
    const alg_color hover_bg = dark ? color_mix(btn_bg, alg_color{255, 255, 255, 255}, 0.12f)
                                    : color_mix(btn_bg, alg_color{0, 0, 0, 255}, 0.06f);
    const alg_color sel_bg = dark ? color_mix(accent, surface, 0.55f)
                                  : color_mix(accent, alg_color{255, 255, 255, 255}, 0.78f);

    auto dress_lbl = [&](alg_widget w, bool bold_title = false) {
        if (w == 0) return;
        alg_widget_set_style_color_all(w, ALG_STYLE_TEXT_COLOR, text);
        alg_widget_set_font_size(w, bold_title ? 13.0f : kDlgFontSize);
    };
    dress_lbl(s.lbl_title, true);
    dress_lbl(s.lbl_look_in);
    dress_lbl(s.lbl_filename);
    dress_lbl(s.lbl_filter);
    if (s.lbl_confirm != 0) {
        alg_widget_set_style_color_all(s.lbl_confirm, ALG_STYLE_TEXT_COLOR,
                                       dark ? alg_color{252, 224, 152, 255} : alg_color{128, 66, 12, 255});
        alg_widget_set_font_size(s.lbl_confirm, kDlgFontSize);
    }

    auto dress_btn = [&](alg_widget w, bool primary) {
        if (w == 0) return;
        alg_button_theme bt{};
        alg_button_get_default_theme(&bt);
        bt.radius = 5.0f;
        bt.border_width = 1.0f;
        const alg_color base = primary ? accent : btn_bg;
        const alg_color fg = primary ? alg_color{255, 255, 255, 255} : text;
        const alg_color hov = primary ? color_mix(accent, alg_color{255, 255, 255, 255}, 0.14f) : hover_bg;
        const alg_color prs = primary ? color_mix(accent, alg_color{0, 0, 0, 255}, 0.14f)
                                      : color_mix(btn_bg, alg_color{0, 0, 0, 255}, 0.08f);
        const alg_color dis = color_mix(base, bg, 0.55f);
        const alg_color dis_fg = color_mix(fg, bg, 0.55f);
        const alg_color bd = primary ? accent : border;
        bt.bg[ALG_STATE_NORMAL] = base;
        bt.bg[ALG_STATE_HOVER] = hov;
        bt.bg[ALG_STATE_PRESSED] = prs;
        bt.bg[ALG_STATE_FOCUSED] = base;
        bt.bg[ALG_STATE_CHECKED] = color_mix(accent, surface, dark ? 0.52f : 0.72f);
        bt.bg[ALG_STATE_DISABLED] = dis;
        bt.border[ALG_STATE_NORMAL] = bd;
        bt.border[ALG_STATE_HOVER] = primary ? hov : accent;
        bt.border[ALG_STATE_PRESSED] = accent;
        bt.border[ALG_STATE_FOCUSED] = accent;
        bt.border[ALG_STATE_CHECKED] = accent;
        bt.border[ALG_STATE_DISABLED] = color_mix(bd, bg, 0.50f);
        bt.text[ALG_STATE_NORMAL] = fg;
        bt.text[ALG_STATE_HOVER] = fg;
        bt.text[ALG_STATE_PRESSED] = fg;
        bt.text[ALG_STATE_FOCUSED] = fg;
        bt.text[ALG_STATE_CHECKED] = dark ? alg_color{248, 246, 255, 255} : alg_color{24, 48, 108, 255};
        bt.text[ALG_STATE_DISABLED] = dis_fg;
        alg_button_set_theme(w, &bt);
        alg_widget_set_font_size(w, kDlgFontSize);
    };
    dress_btn(s.btn_back, false);
    dress_btn(s.btn_up, false);
    dress_btn(s.btn_new_folder, false);
    dress_btn(s.btn_view_mode, false);
    dress_btn(s.btn_ok, true);
    dress_btn(s.btn_cancel, false);
    dress_btn(s.btn_confirm_yes, true);
    dress_btn(s.btn_confirm_no, false);
    for (alg_widget pb : s.place_btns) dress_btn(pb, false);

    auto dress_combo = [&](alg_widget w) {
        if (w == 0) return;
        alg_widget_set_style_color_all(w, ALG_STYLE_BACKGROUND, surface);
        alg_widget_set_style_color_all(w, ALG_STYLE_TEXT_COLOR, text);
        alg_widget_set_style_color_all(w, ALG_STYLE_BORDER_COLOR, border);
        alg_widget_set_style_color_all(w, ALGUI_STYLE_COMBO_TEXT, text);
        alg_widget_set_style_color_all(w, ALGUI_STYLE_COMBO_POPUP_BG, surface);
        alg_widget_set_style_color_all(w, ALGUI_STYLE_COMBO_POPUP_BORDER, border);
        alg_widget_set_style_color_all(w, ALGUI_STYLE_COMBO_HOVER_BG, hover_bg);
        alg_widget_set_style_color_all(w, ALGUI_STYLE_COMBO_SELECT_BG, sel_bg);
        alg_widget_set_style_number(w, ALG_STYLE_BORDER_RADIUS, 4.0f, ALG_STYLE_ANY_STATE);
        alg_widget_set_font_size(w, kDlgFontSize);
    };
    dress_combo(s.cmb_location);
    dress_combo(s.cmb_filter);

    if (s.edit_filename != 0) {
        alg_widget_set_style_color_all(s.edit_filename, ALG_STYLE_BACKGROUND, surface);
        alg_widget_set_style_color_all(s.edit_filename, ALG_STYLE_TEXT_COLOR, text);
        alg_widget_set_style_color_all(s.edit_filename, ALG_STYLE_BORDER_COLOR, border);
        alg_widget_set_style_color(s.edit_filename, ALG_STYLE_BORDER_COLOR, accent, ALG_STATE_FOCUSED);
        alg_widget_set_style_number(s.edit_filename, ALG_STYLE_BORDER_RADIUS, 4.0f, ALG_STYLE_ANY_STATE);
        alg_widget_set_font_size(s.edit_filename, kDlgFontSize);
    }

    if (s.chk_readonly != 0) {
        alg_widget_set_style_color_all(s.chk_readonly, ALG_STYLE_TEXT_COLOR, text);
        alg_widget_set_style_color(s.chk_readonly, ALG_STYLE_TEXT_COLOR, muted, ALG_STATE_DISABLED);
        alg_widget_set_style_color_all(s.chk_readonly, ALG_STYLE_BACKGROUND, surface);
        alg_widget_set_style_color(s.chk_readonly, ALG_STYLE_BACKGROUND, hover_bg, ALG_STATE_HOVER);
        alg_widget_set_style_color(s.chk_readonly, ALG_STYLE_BACKGROUND, accent, ALG_STATE_CHECKED);
        alg_widget_set_style_color_all(s.chk_readonly, ALG_STYLE_BORDER_COLOR, border);
        alg_widget_set_style_color(s.chk_readonly, ALG_STYLE_BORDER_COLOR, accent, ALG_STATE_HOVER);
        alg_widget_set_style_color(s.chk_readonly, ALG_STYLE_BORDER_COLOR, accent, ALG_STATE_FOCUSED);
        alg_widget_set_style_color(s.chk_readonly, ALG_STYLE_BORDER_COLOR, accent, ALG_STATE_PRESSED);
        alg_widget_set_style_color(s.chk_readonly, ALG_STYLE_BORDER_COLOR, accent, ALG_STATE_CHECKED);
        alg_widget_set_style_color_all(s.chk_readonly, ALGUI_STYLE_CHECK_COLOR, {255, 255, 255, 255});
        alg_widget_set_font_size(s.chk_readonly, kDlgFontSize);
    }

    if (s.list_view != 0) {
        const alg_color hdr_bg = dark ? color_mix(surface, alg_color{255, 255, 255, 255}, 0.05f)
                                      : alg_color{244, 246, 250, 255};
        const alg_color stripe = dark ? color_mix(surface, alg_color{255, 255, 255, 255}, 0.025f)
                                      : alg_color{249, 250, 253, 255};
        const alg_color grid_ln = color_mix(border, surface, 0.55f);
        alg_widget_set_style_color_all(s.list_view, ALG_STYLE_BACKGROUND, surface);
        alg_widget_set_style_color_all(s.list_view, ALG_STYLE_BORDER_COLOR, border);
        alg_widget_set_style_color_all(s.list_view, ALGUI_STYLE_LIST_TEXT_COLOR, text);
        alg_widget_set_style_color_all(s.list_view, ALGUI_STYLE_LIST_HEADER_COLOR, hdr_bg);
        alg_widget_set_style_color_all(s.list_view, ALGUI_STYLE_LIST_HEADER_TEXT_COLOR, muted);
        alg_widget_set_style_color_all(s.list_view, ALGUI_STYLE_LIST_STRIPE, stripe);
        alg_widget_set_style_color_all(s.list_view, ALGUI_STYLE_LIST_HOVER_COLOR, hover_bg);
        alg_widget_set_style_color_all(s.list_view, ALGUI_STYLE_LIST_SELECT_COLOR, sel_bg);
        alg_widget_set_style_color_all(s.list_view, ALGUI_STYLE_LIST_LINE_COLOR, grid_ln);
        alg_widget_set_style_number(s.list_view, ALG_STYLE_BORDER_WIDTH, 1.0f, ALG_STYLE_ANY_STATE);
        alg_widget_set_style_number(s.list_view, ALG_STYLE_BORDER_RADIUS, 4.0f, ALG_STYLE_ANY_STATE);
        alg_widget_set_font_size(s.list_view, kDlgFontSize);
    }
}

void fd_init_children(alg_widget self, FileDialogState& s) {
    const alg_rect z{0, 0, 10, 10};
    alg_engine engine = alg_widget_engine(self);
    for (int i = 0; i < static_cast<int>(FileIconKind::Count); ++i) {
        s.icons[i] = make_file_icon(engine, static_cast<FileIconKind>(i));
    }

    s.loc_model.struct_size = sizeof(alg_item_model);
    s.loc_model.user = &s;
    s.loc_model.row_count = &fd_loc_row_count;
    s.loc_model.cell_text = &fd_loc_cell_text;

    s.filter_model.struct_size = sizeof(alg_item_model);
    s.filter_model.user = &s;
    s.filter_model.row_count = &fd_filter_row_count;
    s.filter_model.cell_text = &fd_filter_cell_text;

    s.list_model.struct_size = sizeof(alg_item_model);
    s.list_model.user = &s;
    s.list_model.row_count = &fd_list_row_count;
    s.list_model.cell_text = &fd_list_cell_text;
    s.list_model.cell_icon = &fd_list_cell_icon;

    s.lbl_title = alg_label_create(self, &z, "");
    s.lbl_look_in = alg_label_create(self, &z, s.mode == ALGUI_FILE_DLG_SAVE ? "保存至:" : "位置:");

    s.cmb_location = alg_widget_create_ex(self, ALGUI_CLASS_COMBO_BOX, &z);
    algui_combo_box_on_change(s.cmb_location, &fd_on_location_change, alg_widget_to_user(self));

    s.btn_back = alg_button_create(self, &z, "←");
    alg_widget_on_click(s.btn_back, &fd_on_back_click, alg_widget_to_user(self));

    s.btn_up = alg_button_create(self, &z, "↑");
    alg_widget_on_click(s.btn_up, &fd_on_up_click, alg_widget_to_user(self));

    s.btn_new_folder = alg_button_create(self, &z, "+");
    alg_widget_on_click(s.btn_new_folder, &fd_on_new_folder_click, alg_widget_to_user(self));

    s.btn_view_mode = alg_button_create(self, &z, fd_view_label(s.view_mode));
    alg_widget_on_click(s.btn_view_mode, &fd_on_view_mode_click, alg_widget_to_user(self));

    fd_build_places(s);
    for (const PlaceEntry& pe : s.places) {
        alg_widget pb = alg_button_create(self, &z, pe.label.c_str());
        alg_button_set_checkable(pb, 1);
        alg_widget_on_click(pb, &fd_on_place_click, alg_widget_to_user(self));
        s.place_btns.push_back(pb);
    }

    s.list_view = alg_widget_create_ex(self, ALGUI_CLASS_LIST_VIEW, &z);
    alg_list_column cols[4]{};
    cols[0].title_utf8 = "名称";
    cols[0].width = 0.0f; // 弹性列吃掉剩余宽度
    cols[0].min_width = 140.0f;
    cols[0].align = ALG_ALIGN_LEFT;
    cols[0].flags = ALG_LIST_COL_SORTABLE | ALG_LIST_COL_RESIZABLE;
    cols[0].kind = ALG_LIST_CELL_ICON;

    cols[1].title_utf8 = "修改日期";
    cols[1].width = 126.0f;
    cols[1].min_width = 90.0f;
    cols[1].align = ALG_ALIGN_LEFT;
    cols[1].flags = ALG_LIST_COL_SORTABLE | ALG_LIST_COL_RESIZABLE;
    cols[1].kind = ALG_LIST_CELL_TEXT;

    cols[2].title_utf8 = "类型";
    cols[2].width = 82.0f;
    cols[2].min_width = 60.0f;
    cols[2].align = ALG_ALIGN_LEFT;
    cols[2].flags = ALG_LIST_COL_SORTABLE | ALG_LIST_COL_RESIZABLE;
    cols[2].kind = ALG_LIST_CELL_TEXT;

    cols[3].title_utf8 = "大小";
    cols[3].width = 76.0f;
    cols[3].min_width = 56.0f;
    cols[3].align = ALG_ALIGN_RIGHT;
    cols[3].flags = ALG_LIST_COL_SORTABLE | ALG_LIST_COL_RESIZABLE;
    cols[3].kind = ALG_LIST_CELL_TEXT;

    algui_list_view_set_column_defs(s.list_view, cols, 4);
    if (s.mode == ALGUI_FILE_DLG_OPEN && (s.flags & ALG_OFN_ALLOWMULTISELECT) != 0) {
        algui_list_view_set_selection_mode(s.list_view, ALG_LIST_SEL_EXTENDED);
    }
    algui_list_view_on_select(s.list_view, &fd_on_list_select, alg_widget_to_user(self));
    algui_list_view_on_activate(s.list_view, &fd_on_list_activate, alg_widget_to_user(self));
    alg_widget_on_key(s.list_view, &fd_on_child_key, alg_widget_to_user(self));

    // 内联非阻塞确认条（默认隐藏）
    s.lbl_confirm = alg_label_create(self, &z, "");
    s.btn_confirm_yes = alg_button_create(self, &z, "确定");
    s.btn_confirm_no = alg_button_create(self, &z, "否");
    alg_widget_on_click(s.btn_confirm_yes, &fd_on_confirm_yes, alg_widget_to_user(self));
    alg_widget_on_click(s.btn_confirm_no, &fd_on_confirm_no, alg_widget_to_user(self));
    alg_widget_on_key(s.btn_confirm_yes, &fd_on_child_key, alg_widget_to_user(self));
    alg_widget_on_key(s.btn_confirm_no, &fd_on_child_key, alg_widget_to_user(self));
    alg_widget_set_visible(s.lbl_confirm, 0);
    alg_widget_set_visible(s.btn_confirm_yes, 0);
    alg_widget_set_visible(s.btn_confirm_no, 0);

    s.lbl_filename = alg_label_create(self, &z, s.mode == ALGUI_FILE_DLG_FOLDER ? "文件夹:" : "文件名:");

    s.edit_filename = alg_widget_create_ex(self, ALGUI_CLASS_EDIT_BOX, &z);
    alg_widget_on_key(s.edit_filename, &fd_on_child_key, alg_widget_to_user(self));

    s.lbl_filter = alg_label_create(self, &z, s.mode == ALGUI_FILE_DLG_SAVE ? "保存类型:" : "文件类型:");

    s.cmb_filter = alg_widget_create_ex(self, ALGUI_CLASS_COMBO_BOX, &z);
    algui_combo_box_on_change(s.cmb_filter, &fd_on_filter_change, alg_widget_to_user(self));

    s.chk_readonly = alg_widget_create_ex(self, ALGUI_CLASS_CHECK_BOX, &z);
    alg_widget_set_text(s.chk_readonly, "以只读方式打开");
    algui_check_box_set_checked(s.chk_readonly, (s.flags & ALG_OFN_READONLY) != 0 ? 1 : 0);

    s.btn_ok = alg_button_create(self, &z, "打开");
    alg_widget_on_click(s.btn_ok, &fd_on_ok_click, alg_widget_to_user(self));
    alg_widget_on_key(s.btn_ok, &fd_on_child_key, alg_widget_to_user(self));

    s.btn_cancel = alg_button_create(self, &z, "取消");
    alg_widget_on_click(s.btn_cancel, &fd_on_cancel_click, alg_widget_to_user(self));
    alg_widget_on_key(s.btn_cancel, &fd_on_child_key, alg_widget_to_user(self));
}

int32_t ALG_CALL file_dialog_proc(alg_widget self, int32_t event,
                                  const alg_widget_event_info* info, void* user) {
    (void)user;
    void* raw = alg_widget_user_data(self);
    if (event == ALG_WE_INIT) {
        if (raw == nullptr) return 0;
        new (raw) FileDialogState();
        return 1;
    }
    auto* s = static_cast<FileDialogState*>(raw);
    if (event == ALG_WE_DESTROY) {
        if (s != nullptr && s->magic == kFileDlgMagic) {
            for (int i = 0; i < static_cast<int>(FileIconKind::Count); ++i) {
                if (s->icons[i] != 0) {
                    alg_image_destroy(s->icons[i]);
                    s->icons[i] = 0;
                }
            }
            s->magic = 0;
            s->~FileDialogState();
        }
        return 0;
    }
    if (s == nullptr || s->magic != kFileDlgMagic) return 0;

    switch (event) {
        case ALG_WE_PAINT: {
            alg_canvas* canvas = info != nullptr ? info->canvas : nullptr;
            if (canvas == nullptr) return 0;
            const alg_rect b = alg_widget_get_bounds(self);
            if (b.x != s->laid_x || b.y != s->laid_y || b.w != s->laid_w || b.h != s->laid_h) {
                fd_layout(self, *s);
            }
            fd_apply_theme(self, *s);

            const float radius = alg_widget_style_number(self, ALG_STYLE_BORDER_RADIUS, 8.0f, ALG_STATE_NORMAL);
            alg_canvas_fill_round_rect(canvas, &b, radius, s->th_bg);
            if (s->th_border.a > 0) {
                alg_canvas_stroke_round_rect(canvas, &b, radius, s->th_border, 1.0f);
            }

            // Places 栏容器背景卡
            const bool show_places = ((s->flags & ALG_OFN_NOPLACESBAR) == 0) && !s->place_btns.empty();
            if (show_places && s->list_view != 0) {
                const alg_rect lr = alg_widget_get_bounds(s->list_view);
                const alg_rect pr{b.x + 12.0f, lr.y, 98.0f, lr.h};
                const alg_color pbg = algui::extras::is_dark_surface(s->th_bg)
                                          ? color_mix(s->th_bg, s->th_surface, 0.55f)
                                          : color_mix(s->th_bg, s->th_surface, 0.50f);
                alg_canvas_fill_round_rect(canvas, &pr, 5.0f, pbg);
                alg_canvas_stroke_round_rect(canvas, &pr, 5.0f, s->th_border, 1.0f);
            }

            // 内联确认 / 提示条背景卡
            if (s->confirm_kind != ConfirmKind::None && s->lbl_confirm != 0) {
                const alg_rect cr = alg_widget_get_bounds(s->lbl_confirm);
                const alg_rect strip{b.x + 12.0f, cr.y - 4.0f, b.w - 24.0f, 32.0f};
                const bool dark = algui::extras::is_dark_surface(s->th_bg);
                const alg_color cbg = (s->confirm_kind == ConfirmKind::Notice)
                                          ? (dark ? alg_color{74, 34, 38, 255} : alg_color{254, 236, 236, 255})
                                          : (dark ? alg_color{68, 52, 26, 255} : alg_color{255, 246, 224, 255});
                const alg_color cbd = (s->confirm_kind == ConfirmKind::Notice)
                                          ? alg_color{218, 92, 96, 255}
                                          : alg_color{224, 162, 56, 255};
                alg_canvas_fill_round_rect(canvas, &strip, 5.0f, cbg);
                alg_canvas_stroke_round_rect(canvas, &strip, 5.0f, cbd, 1.0f);
            }
            return 1;
        }
        case ALG_WE_KEY_DOWN: {
            if (info != nullptr && info->key == ALG_KEY_ESCAPE) {
                if (s->confirm_kind != ConfirmKind::None) fd_clear_confirm(self, *s);
                else fd_cancel_impl(self, *s);
                return 1;
            }
            return 0;
        }
        default:
            return 0;
    }
}

} // namespace algui::file_dialog
