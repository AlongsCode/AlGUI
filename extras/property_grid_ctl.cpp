// 属性表（algui.property_grid）事件分发、控件注册与公开 C 接口。
#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "extras_components.h"
#include "property_grid_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <new>
#include <string>
#include <utility>
#include <vector>

namespace algui::property_grid {
namespace {

// 控件过程
int32_t ALG_CALL prop_grid_proc(alg_widget self, int32_t event, const alg_widget_event_info* info,
                       void* /*user*/) {
    if (event == ALG_WE_INIT) {
        void* raw = alg_widget_user_data(self);
        if (raw == nullptr) return 0;
        auto* s = new (raw) PropGridState();
        s->magic = kPropGridMagic;
        alg_widget_set_font_size(self, 12.0f);
        return 1;
    }
    PropGridState* s = prop_of(self);
    if (s == nullptr) return 0;

    switch (event) {
        case ALG_WE_DESTROY:
            prop_close_popup(*s);
            s->~PropGridState();
            return 1;

        case ALG_WE_PAINT:
            return prop_grid_paint(self, s, info);

        case ALG_WE_POINTER_DOWN: {
            if (info == nullptr) return 0;
            const PropGeo g = prop_layout(self, *s);
            const float wx = g.body.x + info->x;
            const float wy = g.body.y + info->y;
            alg_widget_set_focus(self);

            // 命中右侧滚动条
            if (g.has_sb && wx >= g.sb_track.x && wx <= g.sb_track.x + g.sb_track.w
                && wy >= g.sb_track.y && wy <= g.sb_track.y + g.sb_track.h) {
                if (wy >= g.sb_thumb.y && wy <= g.sb_thumb.y + g.sb_thumb.h) {
                    s->sb_dragging = true;
                    s->sb_drag_start_y = wy;
                    s->sb_drag_start_row = s->scroll_row;
                } else if (wy < g.sb_thumb.y) {
                    s->scroll_row = std::max(0, s->scroll_row - kPageRows);
                } else {
                    s->scroll_row = std::min(g.max_scroll, s->scroll_row + kPageRows);
                }
                prop_reposition_edit(self, *s);
                alg_widget_invalidate(self);
                return 1;
            }

            if (g.vis.empty()) return 1;
            const int32_t total = static_cast<int32_t>(g.vis.size());
            int32_t vpos = s->scroll_row + static_cast<int32_t>(std::floor((wy - g.grid.y) / g.pitch));
            if (vpos < 0) vpos = 0;
            if (vpos >= total) vpos = total - 1;
            const int32_t row = g.vis[static_cast<size_t>(vpos)];

            // 分组标题行：点左侧折叠盒立即展开/折叠，点标题选中
            if (s->rows[static_cast<size_t>(row)].kind == ALGUI_PROP_CATEGORY) {
                if (wx < g.grid.x + g.gutter_w + 4.0f) {
                    prop_toggle_category(self, *s, row);
                } else {
                    prop_select_row(self, *s, row, false);
                }
                return 1;
            }

            const bool was_selected = (row == s->selected);
            const bool in_value_col = (wx > g.grid.x + g.gutter_w + g.name_col);
            if (!was_selected) {
                prop_select_row(self, *s, row, false);
                // 点击名称列仅选中行方便浏览说明；直接点击值列则一步展开弹层或进入内联编辑。
                if (!in_value_col || row < 0 || row >= static_cast<int32_t>(s->rows.size())) {
                    return 1;
                }
            }

            alg_rect btn{};
            const bool hit_btn = prop_button_rect_window(self, *s, row, btn)
                                 && wx >= btn.x && wx <= btn.x + btn.w
                                 && wy >= btn.y && wy <= btn.y + btn.h;
            if (in_value_col) {
                const PropRow& r = s->rows[static_cast<size_t>(row)];
                if (hit_btn) {
                    (void)prop_open_popup_internal(self, *s, row);
                } else if (prop_is_inline_editable(r.kind)) {
                    (void)prop_begin_edit_internal(self, *s, row);
                } else if (r.kind == ALGUI_PROP_BOOL || r.kind == ALGUI_PROP_ENUM
                           || r.kind == ALGUI_PROP_COLOR || r.kind == ALGUI_PROP_ELLIPSIS) {
                    (void)prop_open_popup_internal(self, *s, row);
                }
            }
            return 1;
        }

        case ALG_WE_POINTER_DOWN_RIGHT: {
            if (info == nullptr) return 0;
            const PropGeo g = prop_layout(self, *s);
            const float wx = g.body.x + info->x;
            const float wy = g.body.y + info->y;
            int32_t row = -1;
            if (!g.vis.empty() && wx >= g.grid.x && wx <= g.grid.x + g.grid.w
                && wy >= g.grid.y && wy < g.grid.y + g.grid.h) {
                const int32_t total = static_cast<int32_t>(g.vis.size());
                const int32_t vpos = s->scroll_row + static_cast<int32_t>(std::floor((wy - g.grid.y) / g.pitch));
                if (vpos >= 0 && vpos < total) {
                    row = g.vis[static_cast<size_t>(vpos)];
                }
            }
            if (row >= 0 && row != s->selected) {
                prop_select_row(self, *s, row, false);
            }
            alg_widget_set_focus(self);
            if (s->on_context_menu != nullptr) {
                s->opening_context_menu = true;
                const int32_t handled = s->on_context_menu(self, row, wx, wy, s->context_menu_user);
                s->opening_context_menu = false;
                return handled != 0 ? 1 : 0;
            }
            return 0;
        }

        case ALG_WE_POINTER_MOVE: {
            if (info == nullptr) return 0;
            const PropGeo g = prop_layout(self, *s);
            const float wx = g.body.x + info->x;
            const float wy = g.body.y + info->y;
            if (s->sb_dragging && g.has_sb && g.max_scroll > 0) {
                const float usable = std::max(1.0f, g.sb_track.h - 8.0f - g.sb_thumb.h);
                const float dy = wy - s->sb_drag_start_y;
                const int32_t next = s->sb_drag_start_row
                    + static_cast<int32_t>(std::round((dy / usable) * static_cast<float>(g.max_scroll)));
                const int32_t clamped = std::max(0, std::min(g.max_scroll, next));
                if (clamped != s->scroll_row) {
                    s->scroll_row = clamped;
                    prop_reposition_edit(self, *s);
                    alg_widget_invalidate(self);
                }
                return 1;
            }
            const bool over_sb = g.has_sb && wx >= g.sb_track.x && wx <= g.sb_track.x + g.sb_track.w;
            int32_t next_hover = -1;
            if (!over_sb && !g.vis.empty() && wx >= g.grid.x && wx <= g.grid.x + g.grid.w
                && wy >= g.grid.y && wy < g.grid.y + g.grid.h) {
                const int32_t total = static_cast<int32_t>(g.vis.size());
                const int32_t vpos = s->scroll_row + static_cast<int32_t>(std::floor((wy - g.grid.y) / g.pitch));
                if (vpos >= 0 && vpos < total) {
                    next_hover = g.vis[static_cast<size_t>(vpos)];
                }
            }
            if (over_sb != s->sb_hover || next_hover != s->hover_row) {
                s->sb_hover = over_sb;
                s->hover_row = next_hover;
                alg_widget_invalidate(self);
            }
            return 0;
        }

        case ALG_WE_POINTER_UP:
            if (s->sb_dragging) {
                s->sb_dragging = false;
                alg_widget_invalidate(self);
                return 1;
            }
            return 0;

        case ALG_WE_POINTER_LEAVE: {
            bool dirty = false;
            if (s->sb_hover && !s->sb_dragging) {
                s->sb_hover = false;
                dirty = true;
            }
            if (s->hover_row != -1) {
                s->hover_row = -1;
                dirty = true;
            }
            if (dirty) alg_widget_invalidate(self);
            return 0;
        }

        case ALG_WE_DOUBLE_CLICK: {
            if (info == nullptr) return 0;
            const PropGeo g = prop_layout(self, *s);
            if (g.vis.empty()) return 0;
            const float wx = g.body.x + info->x;
            const float wy = g.body.y + info->y;
            const int32_t total = static_cast<int32_t>(g.vis.size());
            const int32_t vpos = s->scroll_row + static_cast<int32_t>(std::floor((wy - g.grid.y) / g.pitch));
            if (vpos < 0 || vpos >= total) return 0;
            const int32_t row = g.vis[static_cast<size_t>(vpos)];
            if (s->rows[static_cast<size_t>(row)].kind == ALGUI_PROP_CATEGORY) {
                prop_toggle_category(self, *s, row);
                return 1;
            }
            prop_select_row(self, *s, row, false);
            PropRow& r = s->rows[static_cast<size_t>(row)];
            if ((r.flags & ALGUI_PROP_FLAG_READ_ONLY) != 0u) return 1;
            if (r.kind == ALGUI_PROP_BOOL && wx > g.grid.x + g.gutter_w + g.name_col) {
                r.value = (r.value == "真") ? "假" : "真";
                if (s->on_change != nullptr) {
                    s->on_change(self, row, r.value.c_str(), r.color_argb, s->change_user);
                }
                alg_widget_invalidate(self);
                return 1;
            }
            if (prop_is_inline_editable(r.kind)) {
                (void)prop_begin_edit_internal(self, *s, row);
            } else {
                (void)prop_open_popup_internal(self, *s, row);
            }
            return 1;
        }

        case ALG_WE_WHEEL: {
            if (info == nullptr) return 0;
            const PropGeo g = prop_layout(self, *s);
            if (g.max_scroll <= 0) return 0;
            const int32_t mult = (info->alt != 0 && info->ctrl == 0) ? 5 : 1;
            const int32_t step = (info->delta > 0.0f ? -3 : 3) * mult;
            const int32_t next = std::max(0, std::min(g.max_scroll, s->scroll_row + step));
            if (next != s->scroll_row) {
                s->scroll_row = next;
                prop_reposition_edit(self, *s);
                alg_widget_invalidate(self);
                return 1;
            }
            return 0;
        }

        case ALG_WE_KEY_DOWN: {
            if (info == nullptr) return 0;
            const PropGeo g = prop_layout(self, *s);
            if (g.vis.empty()) return 0;

            // Shift+F10 / Apps 键触发上下文菜单
            const bool apps_key = (info->key == ALG_KEY_NONE) &&
                                  (info->key_code == 0x5D /*VK_APPS*/ || info->key_code == 0xFF67 /*XK_Menu*/) &&
                                  info->shift == 0 && info->ctrl == 0 && info->alt == 0;
            const bool shift_f10 = (info->key == ALG_KEY_NONE) &&
                                   info->shift != 0 && info->ctrl == 0 && info->alt == 0 &&
                                   (info->key_code == 0x79 /*VK_F10*/ || info->key_code == 0xFFC7 /*XK_F10*/);
            if ((apps_key || shift_f10) && s->on_context_menu != nullptr) {
                alg_rect rr{};
                float ax = g.body.x + g.body.w * 0.5f;
                float ay = g.body.y + g.pitch;
                if (s->selected >= 0 && prop_row_rect_window(self, *s, s->selected, rr)) {
                    ax = rr.x + g.gutter_w + g.name_col + 8.0f;
                    ay = rr.y + rr.h;
                }
                s->opening_context_menu = true;
                const int32_t handled = s->on_context_menu(self, s->selected, ax, ay, s->context_menu_user);
                s->opening_context_menu = false;
                return handled != 0 ? 1 : 0;
            }

            // Ctrl+C：未进入行内编辑时直接复制当前选中属性的值文本
            if (info->ctrl != 0 && info->alt == 0 && info->shift == 0 && s->edit_row < 0 &&
                (info->key_code == 'C' || info->key_code == 'c') &&
                s->selected >= 0 && s->selected < static_cast<int32_t>(s->rows.size())) {
                const PropRow& r = s->rows[static_cast<size_t>(s->selected)];
                if (r.kind != ALGUI_PROP_CATEGORY) {
                    if (alg_window win = alg_widget_window(self)) {
                        const char* copy_txt = (r.kind == ALGUI_PROP_COLOR && r.value.empty())
                            ? classic_color_name(r.color_argb,
                                                 (r.flags & ALGUI_PROP_FLAG_COLOR_TRANSPARENT) != 0u)
                            : r.value.c_str();
                        (void)alg_clipboard_set_text(win, copy_txt);
                        return 1;
                    }
                }
            }

            const int32_t last_v = static_cast<int32_t>(g.vis.size()) - 1;
            int32_t cur_v = prop_find_visible_pos(g.vis, s->selected);
            if (cur_v < 0) cur_v = 0;

            // 分组行支持 ← 折叠 / → 展开
            if (s->selected >= 0 && s->rows[static_cast<size_t>(s->selected)].kind == ALGUI_PROP_CATEGORY) {
                const bool is_col = (s->rows[static_cast<size_t>(s->selected)].flags & ALGUI_PROP_FLAG_COLLAPSED) != 0u;
                if (info->key == ALG_KEY_LEFT && !is_col) {
                    prop_toggle_category(self, *s, s->selected);
                    return 1;
                }
                if (info->key == ALG_KEY_RIGHT && is_col) {
                    prop_toggle_category(self, *s, s->selected);
                    return 1;
                }
            }

            switch (info->key) {
                case ALG_KEY_UP:
                case ALG_KEY_LEFT:
                    prop_select_row(self, *s, g.vis[static_cast<size_t>(std::max(0, cur_v - 1))], true);
                    return 1;
                case ALG_KEY_DOWN:
                case ALG_KEY_RIGHT:
                    prop_select_row(self, *s, g.vis[static_cast<size_t>(std::min(last_v, cur_v + 1))], true);
                    return 1;
                case ALG_KEY_PAGE_UP:
                    prop_select_row(self, *s, g.vis[static_cast<size_t>(std::max(0, cur_v - kPageRows))], true);
                    return 1;
                case ALG_KEY_PAGE_DOWN:
                    prop_select_row(self, *s, g.vis[static_cast<size_t>(std::min(last_v, cur_v + kPageRows))], true);
                    return 1;
                case ALG_KEY_HOME:
                    prop_select_row(self, *s, g.vis[0], true);
                    return 1;
                case ALG_KEY_END:
                    prop_select_row(self, *s, g.vis[static_cast<size_t>(last_v)], true);
                    return 1;
                case ALG_KEY_ENTER:
                case ALG_KEY_SPACE: {
                    if (s->selected < 0) return 0;
                    const PropRow& r = s->rows[static_cast<size_t>(s->selected)];
                    if (r.kind == ALGUI_PROP_CATEGORY) {
                        prop_toggle_category(self, *s, s->selected);
                        return 1;
                    }
                    if (prop_is_inline_editable(r.kind)) {
                        return prop_begin_edit_internal(self, *s, s->selected);
                    }
                    return prop_open_popup_internal(self, *s, s->selected);
                }
                case ALG_KEY_ESCAPE:
                    prop_close_popup(*s);
                    return 1;
                default:
                    return 0;
            }
        }

        case ALG_WE_TEXT_INPUT: {
            if (info == nullptr || info->text_utf8 == nullptr || info->text_utf8[0] == '\0') return 0;
            // 控制字符 0x03（Ctrl+C）：兼容以字符事件送达的测试与平台路径
            if (info->ctrl != 0 && info->alt == 0 && s->edit_row < 0 &&
                static_cast<unsigned char>(info->text_utf8[0]) == 0x03u &&
                s->selected >= 0 && s->selected < static_cast<int32_t>(s->rows.size())) {
                const PropRow& r = s->rows[static_cast<size_t>(s->selected)];
                if (r.kind != ALGUI_PROP_CATEGORY) {
                    if (alg_window win = alg_widget_window(self)) {
                        const char* copy_txt = (r.kind == ALGUI_PROP_COLOR && r.value.empty())
                            ? classic_color_name(r.color_argb,
                                                 (r.flags & ALGUI_PROP_FLAG_COLOR_TRANSPARENT) != 0u)
                            : r.value.c_str();
                        (void)alg_clipboard_set_text(win, copy_txt);
                        return 1;
                    }
                }
            }
            return 0;
        }

        case ALG_WE_FOCUS_IN:
        case ALG_WE_FOCUS_OUT:
            alg_widget_invalidate(self);
            return 1;

        default:
            return 0;
    }
}

} // namespace
} // namespace algui::property_grid

using namespace algui::property_grid;

// 公开 C ABI 包装（必须在匿名命名空间之外）
extern "C" {

ALG_API alg_widget ALG_CALL algui_prop_grid_create(alg_widget parent, const alg_rect* bounds) {
    if (parent == 0 || bounds == 0) return 0;
    return alg_widget_create_ex(parent, ALGUI_CLASS_PROPERTY_GRID, bounds);
}

ALG_API void ALG_CALL algui_prop_grid_clear(alg_widget grid) {
    auto* s = prop_of(grid);
    if (s == nullptr) return;
    prop_close_popup(*s);
    prop_hide_edit(*s);
    s->rows.clear();
    s->selected = -1;
    s->hover_row = -1;
    s->scroll_row = 0;
    s->name_w_dirty = true;
    alg_widget_invalidate(grid);
}

ALG_API int32_t ALG_CALL algui_prop_grid_add_row(alg_widget grid, const algui_prop_row_desc* desc) {
    auto* s = prop_of(grid);
    if (s == nullptr || desc == nullptr || desc->struct_size < sizeof(algui_prop_row_desc)) {
        return -1;
    }
    PropRow r{};
    r.name        = desc->name_utf8 != nullptr ? desc->name_utf8 : "";
    r.value       = desc->value_utf8 != nullptr ? desc->value_utf8 : "";
    r.options     = split_options(desc->options_utf8);
    r.description = desc->description_utf8 != nullptr ? desc->description_utf8 : "";
    r.kind        = desc->kind;
    r.flags       = desc->flags;
    r.color_argb  = desc->color_argb;
    r.indent      = desc->indent > 0 ? desc->indent : 0;
    r.user_data   = desc->user_data;
    if (r.kind == ALGUI_PROP_COLOR && r.value.empty()) {
        const bool transp = (r.flags & ALGUI_PROP_FLAG_COLOR_TRANSPARENT) != 0u;
        r.value = classic_color_name(r.color_argb, transp);
    }
    s->rows.push_back(std::move(r));
    s->name_w_dirty = true;
    alg_widget_invalidate(grid);
    return static_cast<int32_t>(s->rows.size()) - 1;
}

ALG_API int32_t ALG_CALL algui_prop_grid_row_count(alg_widget grid) {
    auto* s = prop_of(grid);
    return s != nullptr ? static_cast<int32_t>(s->rows.size()) : 0;
}

ALG_API void ALG_CALL algui_prop_grid_set_value(alg_widget grid, int32_t row,
                                                const char* value_utf8) {
    auto* s = prop_of(grid);
    if (s == nullptr || row < 0 || row >= static_cast<int32_t>(s->rows.size())) return;
    s->rows[static_cast<size_t>(row)].value = value_utf8 != nullptr ? value_utf8 : "";
    alg_widget_invalidate(grid);
}

ALG_API int32_t ALG_CALL algui_prop_grid_get_value(alg_widget grid, int32_t row,
                                                   char* buf, int32_t cap) {
    auto* s = prop_of(grid);
    if (s == nullptr || row < 0 || row >= static_cast<int32_t>(s->rows.size())) return 0;
    const std::string& v = s->rows[static_cast<size_t>(row)].value;
    const int32_t n = static_cast<int32_t>(v.size());
    if (buf == nullptr) return n;
    if (cap <= n) return 0;
    if (n > 0) std::memcpy(buf, v.data(), static_cast<size_t>(n));
    buf[n] = '\0';
    return n;
}

ALG_API void ALG_CALL algui_prop_grid_set_color(alg_widget grid, int32_t row, uint32_t color_argb) {
    auto* s = prop_of(grid);
    if (s == nullptr || row < 0 || row >= static_cast<int32_t>(s->rows.size())) return;
    PropRow& r = s->rows[static_cast<size_t>(row)];
    r.color_argb = color_argb;
    r.value = classic_color_name(color_argb, (r.flags & ALGUI_PROP_FLAG_COLOR_TRANSPARENT) != 0u);
    alg_widget_invalidate(grid);
}

ALG_API uint32_t ALG_CALL algui_prop_grid_get_color(alg_widget grid, int32_t row) {
    auto* s = prop_of(grid);
    if (s == nullptr || row < 0 || row >= static_cast<int32_t>(s->rows.size())) {
        return ALGUI_PROP_COLOR_UNSET;
    }
    return s->rows[static_cast<size_t>(row)].color_argb;
}

ALG_API void ALG_CALL algui_prop_grid_set_flags(alg_widget grid, int32_t row, uint32_t flags) {
    auto* s = prop_of(grid);
    if (s == nullptr || row < 0 || row >= static_cast<int32_t>(s->rows.size())) return;
    s->rows[static_cast<size_t>(row)].flags = flags;
    alg_widget_invalidate(grid);
}

ALG_API uint32_t ALG_CALL algui_prop_grid_get_flags(alg_widget grid, int32_t row) {
    auto* s = prop_of(grid);
    if (s == nullptr || row < 0 || row >= static_cast<int32_t>(s->rows.size())) return 0u;
    return s->rows[static_cast<size_t>(row)].flags;
}

ALG_API void ALG_CALL algui_prop_grid_set_selected(alg_widget grid, int32_t row) {
    auto* s = prop_of(grid);
    if (s == nullptr) return;
    prop_select_row(grid, *s, row, true);
}

ALG_API int32_t ALG_CALL algui_prop_grid_selected(alg_widget grid) {
    auto* s = prop_of(grid);
    return s != nullptr ? s->selected : -1;
}

ALG_API void ALG_CALL algui_prop_grid_set_scroll_row(alg_widget grid, int32_t first_row) {
    auto* s = prop_of(grid);
    if (s == nullptr) return;
    const PropGeo g = prop_layout(grid, *s);
    s->scroll_row = std::max(0, std::min(g.max_scroll, first_row));
    prop_reposition_edit(grid, *s);
    alg_widget_invalidate(grid);
}

ALG_API int32_t ALG_CALL algui_prop_grid_scroll_row(alg_widget grid) {
    auto* s = prop_of(grid);
    return s != nullptr ? s->scroll_row : 0;
}

ALG_API void ALG_CALL algui_prop_grid_set_empty_text(alg_widget grid, const char* text_utf8) {
    auto* s = prop_of(grid);
    if (s == nullptr) return;
    s->empty_text = text_utf8 != nullptr ? text_utf8 : "";
    alg_widget_invalidate(grid);
}

ALG_API const char* ALG_CALL algui_prop_grid_row_name(alg_widget grid, int32_t row) {
    auto* s = prop_of(grid);
    if (s == nullptr || row < 0 || row >= static_cast<int32_t>(s->rows.size())) return "";
    return s->rows[static_cast<size_t>(row)].name.c_str();
}

ALG_API const char* ALG_CALL algui_prop_grid_row_description(alg_widget grid, int32_t row) {
    auto* s = prop_of(grid);
    if (s == nullptr || row < 0 || row >= static_cast<int32_t>(s->rows.size())) return "";
    return s->rows[static_cast<size_t>(row)].description.c_str();
}

ALG_API void* ALG_CALL algui_prop_grid_row_user_data(alg_widget grid, int32_t row) {
    auto* s = prop_of(grid);
    if (s == nullptr || row < 0 || row >= static_cast<int32_t>(s->rows.size())) return nullptr;
    return s->rows[static_cast<size_t>(row)].user_data;
}

ALG_API void ALG_CALL algui_prop_grid_set_category_collapsed(alg_widget grid, int32_t row,
                                                             int32_t collapsed) {
    auto* s = prop_of(grid);
    if (s == nullptr || row < 0 || row >= static_cast<int32_t>(s->rows.size())) return;
    PropRow& r = s->rows[static_cast<size_t>(row)];
    if (r.kind != ALGUI_PROP_CATEGORY) return;
    const bool cur = (r.flags & ALGUI_PROP_FLAG_COLLAPSED) != 0u;
    const bool want = collapsed != 0;
    if (cur != want) prop_toggle_category(grid, *s, row);
}

ALG_API int32_t ALG_CALL algui_prop_grid_category_collapsed(alg_widget grid, int32_t row) {
    auto* s = prop_of(grid);
    if (s == nullptr || row < 0 || row >= static_cast<int32_t>(s->rows.size())) return 0;
    const PropRow& r = s->rows[static_cast<size_t>(row)];
    return (r.kind == ALGUI_PROP_CATEGORY && (r.flags & ALGUI_PROP_FLAG_COLLAPSED) != 0u) ? 1 : 0;
}

ALG_API int32_t ALG_CALL algui_prop_grid_row_rect(alg_widget grid, int32_t row, alg_rect* out_rect) {
    auto* s = prop_of(grid);
    if (s == nullptr || out_rect == nullptr) return 0;
    return prop_row_rect_window(grid, *s, row, *out_rect) ? 1 : 0;
}

ALG_API int32_t ALG_CALL algui_prop_grid_button_rect(alg_widget grid, int32_t row,
                                                     alg_rect* out_rect) {
    auto* s = prop_of(grid);
    if (s == nullptr || out_rect == nullptr) return 0;
    return prop_button_rect_window(grid, *s, row, *out_rect) ? 1 : 0;
}

ALG_API float ALG_CALL algui_prop_grid_name_column_width(alg_widget grid) {
    auto* s = prop_of(grid);
    if (s == nullptr) return 0.0f;
    return prop_layout(grid, *s).name_col;
}

ALG_API int32_t ALG_CALL algui_prop_grid_begin_edit(alg_widget grid, int32_t row) {
    auto* s = prop_of(grid);
    if (s == nullptr) return 0;
    return prop_begin_edit_internal(grid, *s, row);
}

ALG_API void ALG_CALL algui_prop_grid_commit_edit(alg_widget grid) {
    auto* s = prop_of(grid);
    if (s == nullptr) return;
    prop_commit_edit_internal(grid, *s, true);
}

ALG_API void ALG_CALL algui_prop_grid_cancel_edit(alg_widget grid) {
    auto* s = prop_of(grid);
    if (s == nullptr) return;
    prop_cancel_edit_internal(grid, *s);
}

ALG_API int32_t ALG_CALL algui_prop_grid_editing_row(alg_widget grid) {
    auto* s = prop_of(grid);
    return s != nullptr ? s->edit_row : -1;
}

ALG_API alg_widget ALG_CALL algui_prop_grid_edit_box(alg_widget grid) {
    auto* s = prop_of(grid);
    if (s == nullptr || s->edit_row < 0) return 0;
    return s->edit;
}

ALG_API int32_t ALG_CALL algui_prop_grid_open_popup(alg_widget grid, int32_t row) {
    auto* s = prop_of(grid);
    if (s == nullptr) return 0;
    return prop_open_popup_internal(grid, *s, row);
}

ALG_API const char* ALG_CALL algui_prop_grid_color_name(uint32_t color_argb,
                                                        int32_t transparent_default) {
    return classic_color_name(color_argb, transparent_default != 0);
}

ALG_API void ALG_CALL algui_prop_grid_on_select(alg_widget grid, algui_prop_grid_select_fn fn,
                                                void* user) {
    auto* s = prop_of(grid);
    if (s == nullptr) return;
    s->on_select = fn;
    s->select_user = user;
}

ALG_API void ALG_CALL algui_prop_grid_on_change(alg_widget grid, algui_prop_grid_change_fn fn,
                                                void* user) {
    auto* s = prop_of(grid);
    if (s == nullptr) return;
    s->on_change = fn;
    s->change_user = user;
}

ALG_API void ALG_CALL algui_prop_grid_on_action(alg_widget grid, algui_prop_grid_action_fn fn,
                                                void* user) {
    auto* s = prop_of(grid);
    if (s == nullptr) return;
    s->on_action = fn;
    s->action_user = user;
}

ALG_API void ALG_CALL algui_prop_grid_on_context_menu(alg_widget grid,
                                                      algui_prop_grid_context_menu_fn fn,
                                                      void* user) {
    auto* s = prop_of(grid);
    if (s == nullptr) return;
    s->on_context_menu = fn;
    s->context_menu_user = user;
}

} // extern "C"

int32_t algui_property_grid_ctl_register_self(alg_engine engine) {
    if (engine == 0) return 0;
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = ALGUI_CLASS_PROPERTY_GRID;
    cls.user_data_size = sizeof(PropGridState);
    cls.flags = ALG_WCF_INTERACTIVE | ALG_WCF_FOCUSABLE;
    cls.cursor = ALG_CURSOR_ARROW;
    cls.proc = &prop_grid_proc;
    cls.user = nullptr;
    return alg_widget_class_register(engine, &cls) != 0 ? 1 : 0;
}
