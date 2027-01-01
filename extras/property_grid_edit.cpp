// 属性表（algui.property_grid）行可见性、几何布局、选择与内联编辑实现。
#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "property_grid_internal.h"
#include "shared/extras_util.h"
#include "shared/popup_layer.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace algui::property_grid {
namespace {

void prop_measure_name_col(alg_widget self, PropGridState& s) {
    if (!s.name_w_dirty) return;
    s.name_w_dirty = false;
    alg_window win = alg_widget_window(self);
    float best = 0.0f;
    for (const PropRow& r : s.rows) {
        if (r.kind == ALGUI_PROP_CATEGORY) continue;
        const std::string disp = prop_display_name(r);
        const alg_size sz = win != 0
            ? alg_window_measure_text(win, self, disp.c_str(), 0.0f)
            : alg_size{static_cast<float>(disp.size()) * 6.0f, 12.0f};
        if (sz.w > best) best = sz.w;
    }
    s.auto_name_w = best > 0.0f ? std::ceil(best) + 4.0f : 88.0f;
}

alg_widget prop_ensure_edit(alg_widget self, PropGridState& s) {
    if (s.edit != 0) return s.edit;
    const alg_rect r{0.0f, 0.0f, 10.0f, 10.0f};
    alg_widget e = alg_widget_create_ex(self, ALGUI_CLASS_EDIT_BOX, &r);
    if (e == 0) return 0;
    alg_widget_set_visible(e, 0);
    alg_widget_set_style_number(e, ALG_STYLE_BORDER_WIDTH, 0.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(e, ALG_STYLE_BORDER_RADIUS, 0.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(e, ALG_STYLE_PADDING_X, 4.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(e, ALG_STYLE_PADDING_Y, 0.0f, ALG_STYLE_ANY_STATE);

    alg_widget_on_key(e, [](alg_widget /*w*/, int32_t key, int32_t, int32_t, int32_t, void* user) -> int32_t {
        auto grid = alg_widget_from_user(user);
        auto* st = prop_of(grid);
        if (st == nullptr || st->edit_row < 0) return 0;
        if (key == ALG_KEY_ENTER) {
            prop_commit_edit_internal(grid, *st, true);
            return 1;
        }
        if (key == ALG_KEY_ESCAPE) {
            prop_cancel_edit_internal(grid, *st);
            return 1;
        }
        return 0;
    }, alg_widget_to_user(self));

    alg_widget_on_focus(e, [](alg_widget w, int32_t focused, void* user) {
        if (focused != 0) return;
        auto grid = alg_widget_from_user(user);
        auto* st = prop_of(grid);
        if (st == nullptr || st->edit_entering != 0) return;
        if (st->opening_context_menu || algui_popup_top() != 0) return;
        if (st->edit_row < 0 || st->edit != w) return;
        prop_commit_edit_internal(grid, *st, false);
    }, alg_widget_to_user(self));

    algui_edit_box_on_context_menu(e, [](alg_widget /*w*/, float wx, float wy, void* user) -> int32_t {
        auto grid = alg_widget_from_user(user);
        auto* st = prop_of(grid);
        if (st == nullptr || st->on_context_menu == nullptr) return 0;
        const int32_t row = st->edit_row >= 0 ? st->edit_row : st->selected;
        st->opening_context_menu = true;
        const int32_t handled = st->on_context_menu(grid, row, wx, wy, st->context_menu_user);
        st->opening_context_menu = false;
        return handled != 0 ? 1 : 0;
    }, alg_widget_to_user(self));

    s.edit = e;
    return e;
}

void prop_sync_edit_style(alg_widget self, alg_widget e) {
    const alg_color cell_bg = style_color(self, ALGUI_STYLE_PROP_CELL_BG, kClassicCellBg);
    const alg_color val_fg  = style_color(self, ALGUI_STYLE_PROP_VALUE_COLOR, kClassicValue);
    const alg_color acc_c   = style_color(self, ALGUI_STYLE_PROP_ACCENT, kModernAccentDef);
    const bool modern       = prop_border_style(self) != 0;
    const alg_color sel_c   = modern ? alg_color{acc_c.r, acc_c.g, acc_c.b, 120}
                                     : alg_color{0, 96, 192, 160};
    alg_widget_set_style_color_all(e, ALG_STYLE_BACKGROUND, cell_bg);
    alg_widget_set_style_color_all(e, ALG_STYLE_TEXT_COLOR, val_fg);
    alg_widget_set_style_color_all(e, ALGUI_STYLE_CARET_COLOR, modern ? acc_c : val_fg);
    alg_widget_set_style_color_all(e, ALGUI_STYLE_SELECTION_COLOR, sel_c);
    alg_widget_set_style_number(e, ALGUI_STYLE_SELECTION_KEEP_ON_BLUR, 1.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color_all(e, ALGUI_STYLE_SELECTION_BLURRED_COLOR,
                                   alg_color{sel_c.r, sel_c.g, sel_c.b,
                                             static_cast<uint8_t>(sel_c.a * 2 / 3)});
    alg_widget_set_font_size(e, style_num(self, ALG_STYLE_FONT_SIZE, 12.0f));
    const char* fam = alg_widget_style_string(self, ALG_STYLE_FONT_FAMILY, "", ALG_STYLE_ANY_STATE);
    if (fam != nullptr && fam[0] != '\0') alg_widget_set_font_family(e, fam);
}

void prop_scroll_into_view(alg_widget self, PropGridState& s, int32_t row) {
    if (row < 0 || row >= static_cast<int32_t>(s.rows.size())) return;
    const PropGeo g = prop_layout(self, s);
    const int32_t vpos = prop_find_visible_pos(g.vis, row);
    if (vpos < 0) return;
    if (vpos < s.scroll_row) {
        s.scroll_row = vpos;
    } else if (vpos >= s.scroll_row + g.visible_rows) {
        s.scroll_row = vpos - g.visible_rows + 1;
    }
    if (s.scroll_row > g.max_scroll) s.scroll_row = g.max_scroll;
    if (s.scroll_row < 0) s.scroll_row = 0;
}

} // namespace

std::vector<std::string> split_options(const char* s) {
    std::vector<std::string> out;
    if (s == nullptr || s[0] == '\0') return out;
    const char* p = s;
    while (*p != '\0') {
        const char* sep = std::strchr(p, '\n');
        if (sep == nullptr) {
            out.emplace_back(p);
            break;
        }
        out.emplace_back(p, static_cast<size_t>(sep - p));
        p = sep + 1;
    }
    return out;
}

bool prop_has_categories(const PropGridState& s) {
    for (const PropRow& r : s.rows) {
        if (r.kind == ALGUI_PROP_CATEGORY) return true;
    }
    return false;
}

std::vector<int32_t> prop_visible_rows(const PropGridState& s) {
    std::vector<int32_t> out;
    out.reserve(s.rows.size());
    bool collapsed = false;
    for (int32_t i = 0; i < static_cast<int32_t>(s.rows.size()); ++i) {
        const PropRow& r = s.rows[static_cast<size_t>(i)];
        if (r.kind == ALGUI_PROP_CATEGORY) {
            out.push_back(i);
            collapsed = (r.flags & ALGUI_PROP_FLAG_COLLAPSED) != 0u;
        } else if (!collapsed) {
            out.push_back(i);
        }
    }
    return out;
}

int32_t prop_find_visible_pos(const std::vector<int32_t>& vis, int32_t logical_row) {
    for (int32_t i = 0; i < static_cast<int32_t>(vis.size()); ++i) {
        if (vis[static_cast<size_t>(i)] == logical_row) return i;
    }
    return -1;
}

void prop_close_popup(PropGridState& s) {
    if (s.popup_panel != 0 && popup_state(s.popup_panel) != 0) {
        algui_popup_close(s.popup_panel);
    }
    s.popup_panel = 0;
    s.popup_child = 0;
    s.popup_row   = -1;
    s.popup_kind  = 0;
}

// 缩进只影响显示名称，每层增加两个空格，逻辑名称保持不变。
std::string prop_display_name(const PropRow& row) {
    if (row.indent <= 0) return row.name;
    std::string out(static_cast<size_t>(row.indent) * 2u, ' ');
    out += row.name;
    return out;
}

PropGeo prop_layout(alg_widget self, PropGridState& s) {
    PropGeo g{};
    g.body = alg_widget_get_bounds(self);
    g.border_inset = prop_border_style(self) == 0 ? 3.0f : 1.0f;
    g.inner = alg_rect{
        g.body.x + g.border_inset,
        g.body.y + g.border_inset,
        std::max(0.0f, g.body.w - g.border_inset * 2.0f),
        std::max(0.0f, g.body.h - g.border_inset * 2.0f)
    };
    g.pitch = prop_pitch(self);
    g.vis = prop_visible_rows(s);
    g.gutter_w = prop_has_categories(s) ? kGutterW : 0.0f;
    g.visible_rows = g.inner.h >= g.pitch ? static_cast<int32_t>(std::floor(g.inner.h / g.pitch)) : 1;
    const int32_t total = static_cast<int32_t>(g.vis.size());
    g.max_scroll = total > g.visible_rows ? (total - g.visible_rows) : 0;
    if (s.scroll_row > g.max_scroll) s.scroll_row = g.max_scroll;
    if (s.scroll_row < 0) s.scroll_row = 0;

    g.has_sb = (g.max_scroll > 0) && (g.inner.w > kScrollBarW + 40.0f);
    const float sb_w = g.has_sb ? kScrollBarW : 0.0f;
    g.grid = alg_rect{g.inner.x, g.inner.y, std::max(0.0f, g.inner.w - sb_w), g.inner.h};

    if (g.has_sb) {
        g.sb_track = alg_rect{g.grid.x + g.grid.w, g.inner.y, sb_w, g.inner.h};
        const float ratio = static_cast<float>(g.visible_rows) / static_cast<float>(std::max(1, total));
        const float min_thumb = 24.0f;
        const float track_pad = 4.0f;
        const float usable = std::max(0.0f, g.sb_track.h - track_pad * 2.0f);
        const float thumb_h = clamp_float(usable * ratio, std::min(min_thumb, usable), usable);
        const float t = g.max_scroll > 0 ? static_cast<float>(s.scroll_row) / static_cast<float>(g.max_scroll) : 0.0f;
        const float thumb_y = g.sb_track.y + track_pad + (usable - thumb_h) * t;
        const float thumb_w = (s.sb_hover || s.sb_dragging) ? 6.0f : 3.0f;
        g.sb_thumb = alg_rect{
            g.sb_track.x + std::floor((sb_w - thumb_w) * 0.5f),
            thumb_y,
            thumb_w,
            thumb_h
        };
    }

    const float content_w = std::max(0.0f, g.grid.w - g.gutter_w);
    const float fixed_col = style_num(self, ALGUI_STYLE_PROP_NAME_WIDTH, 0.0f);
    const float half = std::floor(content_w * 0.5f);
    if (fixed_col > 0.5f) {
        g.name_col = clamp_float(std::floor(fixed_col + 0.5f), 24.0f, std::max(24.0f, content_w - 32.0f));
    } else {
        prop_measure_name_col(self, s);
        g.name_col = clamp_float(s.auto_name_w, 24.0f, std::max(24.0f, half));
    }
    return g;
}

bool prop_row_rect_window(alg_widget self, PropGridState& s, int32_t row, alg_rect& out) {
    if (row < 0 || row >= static_cast<int32_t>(s.rows.size())) return false;
    const PropGeo g = prop_layout(self, s);
    const int32_t vpos = prop_find_visible_pos(g.vis, row);
    if (vpos < 0) return false;
    const float top = g.grid.y + static_cast<float>(vpos - s.scroll_row) * g.pitch;
    out = alg_rect{g.grid.x, top, g.grid.w, g.pitch};
    return true;
}

bool prop_button_rect_window(alg_widget self, PropGridState& s, int32_t row, alg_rect& out) {
    if (row < 0 || row >= static_cast<int32_t>(s.rows.size())) return false;
    const PropRow& r = s.rows[static_cast<size_t>(row)];
    if (r.kind == ALGUI_PROP_CATEGORY) return false;
    if ((r.flags & ALGUI_PROP_FLAG_READ_ONLY) != 0u) return false;
    if (prop_button_kind(r.kind) == 0) return false;
    const PropGeo g = prop_layout(self, s);
    const int32_t vpos = prop_find_visible_pos(g.vis, row);
    if (vpos < 0) return false;
    const float top = g.grid.y + static_cast<float>(vpos - s.scroll_row) * g.pitch;
    if (top + g.pitch <= g.grid.y || top >= g.grid.y + g.grid.h) return false;
    const float btn_w = g.pitch;
    const float btn_h = g.pitch - 1.0f;
    if (g.grid.w <= g.gutter_w + g.name_col + btn_w + 4.0f) return false;
    out = alg_rect{g.grid.x + g.grid.w - btn_w, top, btn_w, btn_h};
    return true;
}

// 内联编辑框与提交/取消
void prop_hide_edit(PropGridState& s) {
    s.edit_row = -1;
    if (s.edit != 0) alg_widget_set_visible(s.edit, 0);
}

void prop_reposition_edit(alg_widget self, PropGridState& s) {
    if (s.edit == 0 || s.edit_row < 0 || s.edit_row >= static_cast<int32_t>(s.rows.size())) return;
    const PropGeo g = prop_layout(self, s);
    const int32_t vpos = prop_find_visible_pos(g.vis, s.edit_row);
    if (vpos < 0) {
        alg_widget_set_visible(s.edit, 0);
        return;
    }
    const float top = g.grid.y + static_cast<float>(vpos - s.scroll_row) * g.pitch;
    if (top < g.grid.y || top + g.pitch > g.grid.y + g.grid.h + 1.0f) {
        alg_widget_set_visible(s.edit, 0);
        return;
    }
    const PropRow& r = s.rows[static_cast<size_t>(s.edit_row)];
    const float right_cut = (r.kind == ALGUI_PROP_TEXT_ELLIPSIS) ? g.pitch : 0.0f;
    const float ex = g.grid.x + g.gutter_w + g.name_col + 1.0f;
    const float ew = std::max(12.0f, g.grid.w - g.gutter_w - g.name_col - 1.0f - right_cut);
    const alg_rect er{ex, top, ew, std::max(10.0f, g.pitch - 1.0f)};
    alg_widget_set_bounds(s.edit, &er);
}

void prop_commit_edit_internal(alg_widget self, PropGridState& s, bool return_focus) {
    if (s.edit_row < 0 || s.edit == 0) return;
    const int32_t row = s.edit_row;
    const char* txt = alg_widget_get_text(s.edit);
    std::string next = txt != nullptr ? txt : "";
    const std::string orig = s.edit_original;
    prop_hide_edit(s);
    if (return_focus) alg_widget_set_focus(self);
    if (row >= 0 && row < static_cast<int32_t>(s.rows.size())) {
        PropRow& r = s.rows[static_cast<size_t>(row)];
        if (next != orig) {
            r.value = next;
            if (s.on_change != nullptr) {
                s.on_change(self, row, r.value.c_str(), r.color_argb, s.change_user);
            }
        }
    }
    alg_widget_invalidate(self);
}

void prop_cancel_edit_internal(alg_widget self, PropGridState& s) {
    if (s.edit_row < 0) return;
    prop_hide_edit(s);
    alg_widget_set_focus(self);
    alg_widget_invalidate(self);
}

void prop_select_row(alg_widget self, PropGridState& s, int32_t row, bool scroll) {
    const int32_t total = static_cast<int32_t>(s.rows.size());
    if (row < -1) row = -1;
    if (row >= total) row = total - 1;
    if (s.edit_row >= 0 && s.edit_row != row) {
        prop_commit_edit_internal(self, s, false);
    }
    prop_close_popup(s);
    const bool changed = (s.selected != row);
    s.selected = row;
    if (scroll && row >= 0) prop_scroll_into_view(self, s, row);
    alg_widget_invalidate(self);
    if (changed && s.on_select != nullptr) {
        s.on_select(self, row, s.select_user);
    }
}

void prop_toggle_category(alg_widget self, PropGridState& s, int32_t row) {
    if (row < 0 || row >= static_cast<int32_t>(s.rows.size())) return;
    PropRow& r = s.rows[static_cast<size_t>(row)];
    if (r.kind != ALGUI_PROP_CATEGORY) return;
    if (s.edit_row >= 0) prop_commit_edit_internal(self, s, false);
    prop_close_popup(s);
    r.flags ^= ALGUI_PROP_FLAG_COLLAPSED;
    // 若当前选中行被折叠隐藏了，把选中回收到这个分组头
    const std::vector<int32_t> vis = prop_visible_rows(s);
    if (s.selected >= 0 && prop_find_visible_pos(vis, s.selected) < 0) {
        s.selected = row;
        if (s.on_select != nullptr) s.on_select(self, row, s.select_user);
    }
    alg_widget_invalidate(self);
}

int32_t prop_begin_edit_internal(alg_widget self, PropGridState& s, int32_t row) {
    if (row < 0 || row >= static_cast<int32_t>(s.rows.size())) return 0;
    const PropRow& r = s.rows[static_cast<size_t>(row)];
    if (r.kind == ALGUI_PROP_CATEGORY) return 0;
    if ((r.flags & ALGUI_PROP_FLAG_READ_ONLY) != 0u) return 0;
    if (!prop_is_inline_editable(r.kind)) return 0;
    prop_close_popup(s);
    if (s.selected != row) {
        prop_select_row(self, s, row, true);
    } else {
        prop_scroll_into_view(self, s, row);
    }
    alg_widget e = prop_ensure_edit(self, s);
    if (e == 0) return 0;
    prop_sync_edit_style(self, e);
    s.edit_entering = 1;
    s.edit_row = row;
    s.edit_original = r.value;
    prop_reposition_edit(self, s);
    alg_widget_set_text(e, r.value.c_str());
    alg_widget_set_visible(e, 1);
    algui_edit_box_focus(e);
    algui_edit_box_select_all(e);
    s.edit_entering = 0;
    alg_widget_invalidate(self);
    return 1;
}

} // namespace algui::property_grid
