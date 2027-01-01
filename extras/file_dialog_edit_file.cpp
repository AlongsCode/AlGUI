// 路径选择编辑框（algui.edit_file）控件实现与公开 C 接口。
#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "file_dialog_internal.h"
#include "shared/surface_color.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <new>
#include <string>

namespace algui::file_dialog {

namespace fs = std::filesystem;

namespace {

alg_rect ef_btn_rect(const alg_rect& b) {
    const float bw = std::min(kEditFileBtnW, std::max(16.0f, b.w * 0.35f));
    return alg_rect{b.x + b.w - bw - 1.0f, b.y + 1.0f, bw, std::max(0.0f, b.h - 2.0f)};
}

void ef_layout(alg_widget self, EditFileState& s) {
    const alg_rect b = alg_widget_get_bounds(self);
    s.laid_x = b.x; s.laid_y = b.y; s.laid_w = b.w; s.laid_h = b.h;
    if (s.edit == 0 || b.w <= 2.0f || b.h <= 2.0f) return;
    const alg_rect br = ef_btn_rect(b);
    const alg_rect er{b.x + 1.0f, b.y + 1.0f, std::max(4.0f, br.x - (b.x + 1.0f)),
                      std::max(4.0f, b.h - 2.0f)};
    alg_widget_set_bounds(s.edit, &er);
    alg_widget_set_visible(s.edit, s.editable != 0 ? 1 : 0);
}

void ef_sync_edit_theme(alg_widget self, EditFileState& s) {
    if (s.edit == 0) return;
    const alg_color bg = alg_widget_style_color(self, ALG_STYLE_BACKGROUND,
                                                alg_color{255, 255, 255, 255}, ALG_STATE_NORMAL);
    const alg_color fg = alg_widget_style_color(self, ALG_STYLE_TEXT_COLOR,
                                                alg_color{24, 28, 36, 255}, ALG_STATE_NORMAL);
    alg_widget_set_style_color_all(s.edit, ALG_STYLE_BACKGROUND, bg);
    alg_widget_set_style_color_all(s.edit, ALG_STYLE_TEXT_COLOR, fg);
    alg_widget_set_style_number(s.edit, ALG_STYLE_BORDER_WIDTH, 0.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(s.edit, ALG_STYLE_BORDER_RADIUS, 0.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_font_size(s.edit, kDlgFontSize);
}

void ef_apply_chosen_path(alg_widget self, EditFileState& s, const std::string& chosen) {
    std::string final_str = chosen;
    if (!s.relative_dir.empty() && !chosen.empty()) {
        const fs::path base = path_from_utf8(s.relative_dir).lexically_normal();
        const fs::path target = path_from_utf8(chosen).lexically_normal();
        const fs::path rel = target.lexically_relative(base);
        if (!rel.empty()) {
            final_str = path_to_utf8(rel);
        }
    }
    s.path_value = final_str;
    if (s.edit != 0) alg_widget_set_text(s.edit, final_str.c_str());
    alg_widget_invalidate(self);
    if (s.on_change != nullptr) s.on_change(self, final_str.c_str(), s.change_user);
}

void ALG_CALL ef_on_dialog_done(alg_widget dlg, const alg_file_dialog_result* res, void* user) {
    (void)dlg;
    alg_widget self = alg_widget_from_user(user);
    EditFileState* s = ef_of(self);
    if (s == nullptr || res == nullptr || res->accepted == 0) return;
    ef_apply_chosen_path(self, *s, res->path_utf8);
}

int32_t ALG_CALL ef_on_edit_key(alg_widget w, int32_t key, int32_t shift,
                                int32_t ctrl, int32_t alt, void* user) {
    (void)shift; (void)ctrl; (void)alt;
    alg_widget self = alg_widget_from_user(user);
    EditFileState* s = ef_of(self);
    if (s == nullptr) return 0;
    if (key == ALG_KEY_ENTER) {
        const char* txt = alg_widget_get_text(w);
        s->path_value = txt != nullptr ? txt : "";
        if (s->on_change != nullptr) s->on_change(self, s->path_value.c_str(), s->change_user);
        return 1;
    }
    return 0;
}

void ef_open_browse(alg_widget self, EditFileState& s) {
    alg_widget root = self;
    while (alg_widget p = alg_widget_parent(root)) root = p;
    const alg_rect rb = alg_widget_get_bounds(root);

    int32_t dw = kFileDlgDefW;
    int32_t dh = kFileDlgDefH;
    uint32_t flags = (s.mode == ALGUI_FILE_DLG_OPEN) ? ALG_OFN_FILEMUSTEXIST
                   : (s.mode == ALGUI_FILE_DLG_SAVE) ? ALG_OFN_OVERWRITEPROMPT
                                                     : ALG_OFN_PATHMUSTEXIST;
    algui_file_dialog_measure(flags, &dw, &dh);
    const float w = std::min(static_cast<float>(dw), std::max(360.0f, rb.w - 32.0f));
    const float h = std::min(static_cast<float>(dh), std::max(260.0f, rb.h - 32.0f));

    alg_popup_desc pd{};
    pd.struct_size = sizeof(pd);
    pd.owner = self;
    pd.x = rb.x + std::max(8.0f, (rb.w - w) * 0.5f);
    pd.y = rb.y + std::max(8.0f, (rb.h - h) * 0.5f);
    pd.w = w;
    pd.h = h;
    pd.close_on_outside = 0; // 模拟模态
    alg_widget panel = algui_popup_open(&pd);
    if (panel == 0) return;
    alg_widget_set_style_color_all(panel, ALGUI_STYLE_POPUP_BG, alg_color{0, 0, 0, 0});
    alg_widget_set_style_color_all(panel, ALGUI_STYLE_POPUP_BORDER, alg_color{0, 0, 0, 0});

    alg_file_dialog_desc fdd{};
    fdd.struct_size = sizeof(fdd);
    fdd.mode = s.mode;
    fdd.flags = flags;
    fdd.filters_utf8 = s.filters.empty() ? nullptr : s.filters.c_str();
    fdd.filter_index = s.filter_index;

    std::string init_dir = s.default_dir;
    std::string cur_txt = (s.edit != 0 && s.editable != 0)
                              ? std::string(alg_widget_get_text(s.edit))
                              : s.path_value;
    std::error_code ec;
    if (init_dir.empty() && !cur_txt.empty()) {
        fs::path cp = path_from_utf8(cur_txt);
        if (cp.is_relative() && !s.relative_dir.empty()) {
            cp = path_from_utf8(s.relative_dir) / cp;
        }
        if (fs::is_directory(cp, ec)) init_dir = normalize_dir_utf8(cp);
        else if (fs::is_directory(cp.parent_path(), ec)) init_dir = normalize_dir_utf8(cp.parent_path());
    }
    if (init_dir.empty() && !s.relative_dir.empty()) init_dir = s.relative_dir;
    if (!init_dir.empty()) fdd.initial_dir_utf8 = init_dir.c_str();

    alg_widget dlg = algui_file_dialog_create(panel, &fdd, &ef_on_dialog_done, alg_widget_to_user(self));
    if (dlg == 0) {
        algui_popup_close(panel);
        return;
    }
    const alg_rect pb = alg_widget_get_bounds(panel);
    alg_widget_set_bounds(dlg, &pb);

    // 自动继承深/浅色主题
    const alg_color ef_bg = alg_widget_style_color(self, ALG_STYLE_BACKGROUND,
                                                   alg_color{255, 255, 255, 255}, ALG_STATE_NORMAL);
    if (algui::extras::is_dark_surface(ef_bg)) {
        alg_widget_set_style_color_all(dlg, ALG_STYLE_BACKGROUND, alg_color{34, 34, 42, 255});
        alg_widget_set_style_color_all(dlg, ALG_STYLE_TEXT_COLOR, alg_color{236, 238, 246, 255});
        alg_widget_set_style_color_all(dlg, ALG_STYLE_BORDER_COLOR, alg_color{68, 70, 86, 255});
        alg_widget_set_style_color_all(dlg, ALGUI_STYLE_FILD_SURFACE, alg_color{24, 24, 30, 255});
        alg_widget_set_style_color_all(dlg, ALGUI_STYLE_FILD_BUTTON_BG, alg_color{48, 48, 60, 255});
        alg_widget_set_style_color_all(dlg, ALGUI_STYLE_FILD_ACCENT, alg_color{124, 104, 236, 255});
    } else {
        alg_widget_set_style_color_all(dlg, ALG_STYLE_BACKGROUND, alg_color{245, 246, 249, 255});
        alg_widget_set_style_color_all(dlg, ALG_STYLE_TEXT_COLOR, alg_color{26, 30, 38, 255});
        alg_widget_set_style_color_all(dlg, ALG_STYLE_BORDER_COLOR, alg_color{198, 204, 216, 255});
    }
}

} // namespace

int32_t ALG_CALL edit_file_proc(alg_widget self, int32_t event,
                                const alg_widget_event_info* info, void* user) {
    (void)user;
    void* raw = alg_widget_user_data(self);
    if (event == ALG_WE_INIT) {
        if (raw == nullptr) return 0;
        auto* s = new (raw) EditFileState();
        const alg_rect z{0, 0, 10, 10};
        s->edit = alg_widget_create_ex(self, ALGUI_CLASS_EDIT_BOX, &z);
        alg_widget_on_key(s->edit, &ef_on_edit_key, alg_widget_to_user(self));
        return 1;
    }
    auto* s = static_cast<EditFileState*>(raw);
    if (event == ALG_WE_DESTROY) {
        if (s != nullptr && s->magic == kEditFileMagic) {
            s->magic = 0;
            s->~EditFileState();
        }
        return 0;
    }
    if (s == nullptr || s->magic != kEditFileMagic) return 0;

    const alg_rect b = alg_widget_get_bounds(self);
    const alg_rect br = ef_btn_rect(b);

    switch (event) {
        case ALG_WE_PAINT: {
            alg_canvas* canvas = info != nullptr ? info->canvas : nullptr;
            if (canvas == nullptr) return 0;
            if (b.x != s->laid_x || b.y != s->laid_y || b.w != s->laid_w || b.h != s->laid_h) {
                ef_layout(self, *s);
            }
            ef_sync_edit_theme(self, *s);

            const alg_color bg = alg_widget_style_color(self, ALG_STYLE_BACKGROUND,
                                                        alg_color{255, 255, 255, 255}, ALG_STATE_NORMAL);
            const alg_color fg = alg_widget_style_color(self, ALG_STYLE_TEXT_COLOR,
                                                        alg_color{24, 28, 36, 255}, ALG_STATE_NORMAL);
            const bool dark = algui::extras::is_dark_surface(bg);
            const alg_color def_bd = dark ? alg_color{72, 74, 92, 255} : alg_color{188, 194, 206, 255};
            const alg_color bd = alg_widget_style_color(self, ALGUI_STYLE_EDIT_FILE_BORDER,
                                                        alg_widget_style_color(self, ALG_STYLE_BORDER_COLOR,
                                                                               def_bd, ALG_STATE_NORMAL),
                                                        ALG_STATE_NORMAL);
            const alg_color def_btn = dark ? alg_color{50, 52, 66, 255} : alg_color{236, 239, 245, 255};
            alg_color btn_c = alg_widget_style_color(self, ALGUI_STYLE_EDIT_FILE_BTN_BG, def_btn, ALG_STATE_NORMAL);
            if (s->btn_pressed != 0) btn_c = color_mix(btn_c, alg_color{0, 0, 0, 255}, 0.14f);
            else if (s->btn_hover != 0) btn_c = color_mix(btn_c, dark ? alg_color{255, 255, 255, 255} : alg_color{0, 0, 0, 255}, 0.10f);

            const float radius = alg_widget_style_number(self, ALG_STYLE_BORDER_RADIUS, 4.0f, ALG_STATE_NORMAL);
            alg_canvas_fill_round_rect(canvas, &b, radius, bg);
            alg_canvas_fill_round_rect(canvas, &br, std::max(0.0f, radius - 1.0f), btn_c);

            // 分隔线
            const alg_rect sep{br.x, b.y + 2.0f, 1.0f, std::max(0.0f, b.h - 4.0f)};
            alg_canvas_fill_rect(canvas, &sep, bd);

            // 只读模式直接绘制路径。
            if (s->editable == 0 && !s->path_value.empty()) {
                const alg_rect tr{b.x + 8.0f, b.y, std::max(0.0f, br.x - (b.x + 12.0f)), b.h};
                alg_canvas_push_clip_rect(canvas, &tr);
                alg_canvas_draw_text(canvas, self, s->path_value.c_str(), &tr, fg,
                                     ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
                alg_canvas_pop_clip(canvas);
            }

            // 右侧 "..." 文字
            alg_canvas_draw_text(canvas, self, "...", &br, fg, ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE);
            alg_canvas_stroke_round_rect(canvas, &b, radius, bd, 1.0f);
            return 1;
        }
        case ALG_WE_POINTER_MOVE: {
            const float wx = b.x + info->x;
            const int32_t on_btn = (s->editable == 0 || wx >= br.x) ? 1 : 0;
            if (on_btn != s->btn_hover) {
                s->btn_hover = on_btn;
                alg_widget_invalidate(self);
            }
            return 1;
        }
        case ALG_WE_POINTER_LEAVE: {
            if (s->btn_hover != 0 || s->btn_pressed != 0) {
                s->btn_hover = 0;
                s->btn_pressed = 0;
                alg_widget_invalidate(self);
            }
            return 0;
        }
        case ALG_WE_POINTER_DOWN: {
            const float wx = b.x + info->x;
            if (s->editable == 0 || wx >= br.x) {
                s->btn_pressed = 1;
                alg_widget_invalidate(self);
                ef_open_browse(self, *s);
                s->btn_pressed = 0;
                return 1;
            }
            return 0;
        }
        case ALG_WE_POINTER_UP: {
            if (s->btn_pressed != 0) {
                s->btn_pressed = 0;
                alg_widget_invalidate(self);
            }
            return 0;
        }
        case ALG_WE_CURSOR_QUERY: {
            const float wx = b.x + info->x;
            return (s->editable == 0 || wx >= br.x) ? ALG_CURSOR_HAND : ALG_CURSOR_TEXT;
        }
        default:
            return 0;
    }
}

} // namespace algui::file_dialog

using namespace algui::file_dialog;

extern "C" {

// ALGUI_CLASS_EDIT_FILE 公开 API

alg_widget ALG_CALL algui_edit_file_create(alg_widget parent, const alg_rect* bounds) {
    if (parent == 0) return 0;
    const alg_rect def{0.0f, 0.0f, 260.0f, 28.0f};
    alg_widget w = alg_widget_create_ex(parent, ALGUI_CLASS_EDIT_FILE,
                                         bounds != nullptr ? bounds : &def);
    if (EditFileState* s = ef_of(w)) {
        ef_layout(w, *s);
        ef_sync_edit_theme(w, *s);
    }
    return w;
}

void ALG_CALL algui_edit_file_set_mode(alg_widget widget, int32_t mode) {
    if (EditFileState* s = ef_of(widget)) {
        s->mode = (mode >= ALGUI_FILE_DLG_OPEN && mode <= ALGUI_FILE_DLG_FOLDER)
                      ? mode
                      : ALGUI_FILE_DLG_OPEN;
    }
}

void ALG_CALL algui_edit_file_set_filters(alg_widget widget, const char* filters_utf8,
                                          int32_t filter_index) {
    if (EditFileState* s = ef_of(widget)) {
        s->filters = filters_utf8 != nullptr ? filters_utf8 : "";
        s->filter_index = filter_index >= 0 ? filter_index : 0;
    }
}

void ALG_CALL algui_edit_file_set_default_dir(alg_widget widget, const char* dir_utf8) {
    if (EditFileState* s = ef_of(widget)) {
        s->default_dir = dir_utf8 != nullptr ? dir_utf8 : "";
    }
}

void ALG_CALL algui_edit_file_set_relative_dir(alg_widget widget, const char* base_dir_utf8) {
    if (EditFileState* s = ef_of(widget)) {
        s->relative_dir = base_dir_utf8 != nullptr ? base_dir_utf8 : "";
    }
}

void ALG_CALL algui_edit_file_set_editable(alg_widget widget, int32_t editable) {
    if (EditFileState* s = ef_of(widget)) {
        s->editable = editable != 0 ? 1 : 0;
        if (s->edit != 0) {
            if (s->editable == 0) {
                const char* cur = alg_widget_get_text(s->edit);
                if (cur != nullptr && cur[0] != '\0') s->path_value = cur;
            } else {
                alg_widget_set_text(s->edit, s->path_value.c_str());
            }
        }
        ef_layout(widget, *s);
        alg_widget_invalidate(widget);
    }
}

int32_t ALG_CALL algui_edit_file_editable(alg_widget widget) {
    const EditFileState* s = ef_of(widget);
    return s != nullptr ? s->editable : 0;
}

void ALG_CALL algui_edit_file_set_path(alg_widget widget, const char* path_utf8) {
    if (EditFileState* s = ef_of(widget)) {
        s->path_value = path_utf8 != nullptr ? path_utf8 : "";
        if (s->edit != 0) alg_widget_set_text(s->edit, s->path_value.c_str());
        alg_widget_invalidate(widget);
    }
}

int32_t ALG_CALL algui_edit_file_path(alg_widget widget, char* buf, int32_t cap) {
    const EditFileState* s = ef_of(widget);
    if (s == nullptr) return 0;
    std::string cur = s->path_value;
    if (s->editable != 0 && s->edit != 0) {
        const char* t = alg_widget_get_text(s->edit);
        if (t != nullptr) cur = t;
    }
    return copy_str_out(cur, buf, cap);
}

void ALG_CALL algui_edit_file_browse(alg_widget widget) {
    if (EditFileState* s = ef_of(widget)) ef_open_browse(widget, *s);
}

void ALG_CALL algui_edit_file_on_change(alg_widget widget, algui_edit_file_change_fn fn,
                                        void* user) {
    if (EditFileState* s = ef_of(widget)) {
        s->on_change = fn;
        s->change_user = user;
    }
}

alg_widget ALG_CALL algui_edit_file_edit_part(alg_widget widget) {
    EditFileState* s = ef_of(widget);
    return s != 0 ? s->edit : 0;
}

} // extern "C"
