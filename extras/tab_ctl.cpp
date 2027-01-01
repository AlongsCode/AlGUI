// 选项卡（algui.tab）事件分发、控件注册与公开 C 接口。
#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "extras_components.h"
#include "shared/extras_util.h"
#include "tab_ctl_internal.h"

#include <algorithm>
#include <cstdint>
#include <new>
#include <string>
#include <vector>

namespace algui::tab {
namespace {

int32_t ALG_CALL tab_proc(alg_widget self, int32_t event,
                          const alg_widget_event_info* info, void* /*user*/) {
    auto raw = alg_widget_user_data(self);
    if (raw == nullptr) return 0;
    if (event == ALG_WE_INIT) {
        auto* fresh = new (raw) TabState();
        fresh->magic = kTabMagic;
        alg_widget_set_clip_children(self, 1);
        return 1;
    }
    auto* s = static_cast<TabState*>(raw);
    if (event == ALG_WE_DESTROY) {
        if (s->magic == kTabMagic) s->~TabState();
        return 0;
    }
    if (s->magic != kTabMagic) return 0;

    switch (event) {
        case ALG_WE_RESIZE:
            tab_settle(self, *s);
            return 1;
        case ALG_WE_PAINT:
            return tab_paint(self, s, info);

        case ALG_WE_TICK: {
            tab_settle(self, *s);
            if (!s->animating) return 0;
            const float dur = s->anim_ms > 0.0f ? s->anim_ms : 1.0f;
            s->anim += info->delta / dur;
            if (s->anim >= 1.0f) {
                s->anim = 1.0f;
                s->animating = 0;
                s->pill_x = s->to_x;
                s->pill_y = s->to_y;
                s->pill_w = s->to_w;
                s->pill_h = s->to_h;
                return 0;
            }
            const float t = alg_easing_in_out_quad(s->anim);
            s->pill_x = s->from_x + (s->to_x - s->from_x) * t;
            s->pill_y = s->from_y + (s->to_y - s->from_y) * t;
            s->pill_w = s->from_w + (s->to_w - s->from_w) * t;
            s->pill_h = s->from_h + (s->to_h - s->from_h) * t;
            return 1;
        }

        case ALG_WE_POINTER_MOVE: {
            tab_settle(self, *s);
            if (s->drag_index >= 0) {
                if (!s->dragging) {
                    const float dx = info->x - s->drag_start_x;
                    const float dy = info->y - s->drag_start_y;
                    if (dx * dx + dy * dy >= 36.0f) {
                        s->dragging = true;
                        alg_widget_invalidate(self);
                    }
                }
                if (s->dragging) {
                    const int32_t over = tab_index_at(self, *s, info->x, info->y);
                    if (over >= 0 && over != s->drag_index && !tab_item_hidden(*s, over)) {
                        const alg_rect body = alg_widget_get_bounds(self);
                        const alg_rect& r_over = s->rects[static_cast<size_t>(over)];
                        const bool vert = tab_is_vertical_placement(tab_placement_of(self));
                        const float coord = vert ? (info->y + body.y) : (info->x + body.x);
                        const float mid = vert ? (r_over.y + r_over.h * 0.5f)
                                               : (r_over.x + r_over.w * 0.5f);
                        const bool crossed = (over > s->drag_index) ? (coord >= mid) : (coord <= mid);
                        if (crossed) {
                            const int32_t from = s->drag_index;
                            if (tab_move_page_internal(self, *s, from, over, /*fire_cb=*/true) != 0) {
                                s->drag_index = over;
                                s->hover = over;
                            }
                        }
                    }
                    return 1;
                }
            }
            const int32_t arrow = tab_arrow_at(self, *s, info->x, info->y);
            const int32_t hover = arrow >= 0 ? -1 : tab_index_at(self, *s, info->x, info->y);
            const int32_t hover_close = arrow >= 0 ? -1 : algui_tab_close_hit(self, info->x, info->y);
            if (hover != s->hover || arrow != s->hover_arrow || hover_close != s->hover_close) {
                s->hover = hover;
                s->hover_arrow = arrow;
                s->hover_close = hover_close;
                alg_widget_invalidate(self);
            }
            return 1;
        }

        case ALG_WE_POINTER_UP:
            if (s->drag_index >= 0 || s->dragging) {
                s->drag_index = -1;
                s->dragging = false;
                alg_widget_invalidate(self);
                return 1;
            }
            return 0;

        case ALG_WE_POINTER_LEAVE:
            if (!s->dragging && (s->hover != -1 || s->hover_arrow != -1 || s->hover_close != -1)) {
                s->hover = -1;
                s->hover_arrow = -1;
                s->hover_close = -1;
                alg_widget_invalidate(self);
            }
            return 0;

        case ALG_WE_CURSOR_QUERY:
            return static_cast<int32_t>(ALG_CURSOR_ARROW);

        case ALG_WE_WHEEL: {
            tab_settle(self, *s);
            if (!s->has_scroll_arrows) return 0;
            const alg_rect body = alg_widget_get_bounds(self);
            if (!tab_hit(info->x + body.x, info->y + body.y, s->strip)) return 0;
            tab_step_scroll(self, *s, info->delta > 0.0f ? -1 : +1);
            return 1;
        }

        case ALG_WE_POINTER_DOWN: {
            tab_settle(self, *s);
            s->drag_index = -1;
            s->dragging = false;
            const int32_t arrow = tab_arrow_at(self, *s, info->x, info->y);
            if (arrow >= 0) {
                tab_step_scroll(self, *s, arrow == 0 ? -1 : +1);
                return 1;
            }
            {
                const int32_t cx = algui_tab_close_hit(self, info->x, info->y);
                if (cx >= 0) {
                    if (s->on_closing != nullptr &&
                        s->on_closing(self, cx, s->closing_user) != 0) {
                        return 1;
                    }
                    (void)algui_tab_close_page(self, cx);
                    return 1;
                }
            }
            const int32_t hit = tab_index_at(self, *s, info->x, info->y);
            if (hit < 0) return 0;
            if (!tab_is_selectable(*s, hit)) return 1;  // 点中禁用标签：吃掉但不切换
            tab_select(self, *s, hit);
            if (style_on(self, ALGUI_STYLE_TAB_REORDERABLE, false)) {
                s->drag_index = hit;
                s->dragging = false;
                s->drag_start_x = info->x;
                s->drag_start_y = info->y;
            }
            return 1;
        }

        case ALG_WE_POINTER_DOWN_RIGHT: {
            tab_settle(self, *s);
            const int32_t hit = tab_index_at(self, *s, info->x, info->y);
            if (hit < 0) return 0;
            if (s->on_context != nullptr) {
                s->on_context(self, hit, info->x, info->y, s->context_user);
                return 1;
            }
            return 0;
        }

        case ALG_WE_KEY_DOWN: {
            const int32_t n = static_cast<int32_t>(s->titles.size());
            if (n <= 0) return 0;
            tab_settle(self, *s);
            const int32_t placement = tab_placement_of(self);
            const int32_t cur = (s->selected >= 0 && s->selected < n) ? s->selected : tab_first_selectable(*s);
            if (cur < 0) return 0;
            int32_t want = -1;
            if (tab_is_vertical_placement(placement)) {
                if (info->key == ALG_KEY_DOWN || info->key == ALG_KEY_RIGHT) want = tab_step_selectable(*s, cur, +1);
                else if (info->key == ALG_KEY_UP || info->key == ALG_KEY_LEFT) want = tab_step_selectable(*s, cur, -1);
                else if (info->key == ALG_KEY_HOME) want = tab_first_selectable(*s);
                else if (info->key == ALG_KEY_END) want = tab_last_selectable(*s);
            } else {
                if (info->key == ALG_KEY_RIGHT) want = tab_step_selectable(*s, cur, +1);
                else if (info->key == ALG_KEY_LEFT) want = tab_step_selectable(*s, cur, -1);
                else if (info->key == ALG_KEY_UP) want = tab_find_adjacent_row(*s, cur, -1);
                else if (info->key == ALG_KEY_DOWN) want = tab_find_adjacent_row(*s, cur, +1);
                else if (info->key == ALG_KEY_HOME) want = tab_first_selectable(*s);
                else if (info->key == ALG_KEY_END) want = tab_last_selectable(*s);
            }
            if (want < 0) return 0;
            tab_select(self, *s, want);
            return 1;
        }

        case ALG_WE_FOCUS_IN:
        case ALG_WE_FOCUS_OUT:
            alg_widget_invalidate(self);
            return 0;

        default:
            return 0;
    }
}

} // namespace
} // namespace algui::tab

using namespace algui::tab;

// 选项卡公共接口。
static alg_widget tab_make_page(alg_widget self, TabState& s) {
    tab_layout(self, s);
    const alg_rect rect = s.content.h > 0.0f ? s.content : alg_rect{0.0f, 0.0f, 0.0f, 0.0f};
    return alg_widget_create_ex(self, ALGUI_CLASS_COLUMN, &rect);
}

static void tab_fix_selected_after_remove(TabState& s, int32_t removed) {
    const int32_t n = static_cast<int32_t>(s.titles.size());
    if (n <= 0) {
        s.selected = -1;
        return;
    }
    if (removed < 0) return;
    if (removed < s.selected) {
        s.selected -= 1;
    } else if (removed == s.selected) {
        int32_t pick = -1;
        // 接位者优先：向后找第一个可选页，否则向前找
        for (int32_t i = removed; i < n; ++i) {
            if (tab_is_selectable(s, i)) { pick = i; break; }
        }
        if (pick < 0) {
            for (int32_t i = std::min(removed - 1, n - 1); i >= 0; --i) {
                if (tab_is_selectable(s, i)) { pick = i; break; }
            }
        }
        s.selected = pick >= 0 ? pick : (removed < n ? removed : n - 1);
    }
    if (s.selected >= n) s.selected = n - 1;
    if (s.selected < 0) s.selected = 0;
}

static alg_widget tab_detach_page(alg_widget self, TabState& s, int32_t index) {
    const int32_t n = static_cast<int32_t>(s.titles.size());
    if (index < 0 || index >= n) return 0;
    alg_widget page = s.pages[static_cast<size_t>(index)];
    s.titles.erase(s.titles.begin() + index);
    s.pages.erase(s.pages.begin() + index);
    s.icons.erase(s.icons.begin() + index);
    s.item_flags.erase(s.item_flags.begin() + index);
    s.item_data.erase(s.item_data.begin() + index);
    if (index < static_cast<int32_t>(s.rects.size())) {
        s.rects.erase(s.rects.begin() + index);
    }
    if (index < static_cast<int32_t>(s.item_rows.size())) {
        s.item_rows.erase(s.item_rows.begin() + index);
    }
    if (s.first_visible > index) --s.first_visible;
    tab_fix_selected_after_remove(s, index);
    s.hover = -1;
    s.hover_close = -1;
    s.drag_index = -1;
    s.dragging = false;
    s.pill_w = 0.0f;
    s.anim = 1.0f;
    s.animating = 0;
    tab_settle(self, s);
    alg_widget_invalidate(self);
    ++s.changes;
    if (s.on_change != nullptr) s.on_change(self, s.selected, s.change_user);
    return page;
}

alg_widget ALG_CALL algui_tab_add_page(alg_widget widget, const char* title_utf8) {
    return algui_tab_insert_page(widget, -1, title_utf8);
}

alg_widget ALG_CALL algui_tab_insert_page(alg_widget widget, int32_t index,
                                           const char* title_utf8) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == 0) return 0;
    const int32_t n = static_cast<int32_t>(s->titles.size());
    if (index < 0 || index > n) index = n;
    alg_widget page = tab_make_page(widget, *s);
    if (page == 0) return 0;
    s->titles.insert(s->titles.begin() + index, title_utf8 != nullptr ? title_utf8 : "");
    s->pages.insert(s->pages.begin() + index, page);
    s->icons.insert(s->icons.begin() + index, 0);
    s->item_flags.insert(s->item_flags.begin() + index, 0u);
    s->item_data.insert(s->item_data.begin() + index, nullptr);
    if (index < static_cast<int32_t>(s->rects.size())) {
        s->rects.insert(s->rects.begin() + index, alg_rect{});
    }
    if (index < static_cast<int32_t>(s->item_rows.size())) {
        s->item_rows.insert(s->item_rows.begin() + index, 0);
    }
    if (s->selected < 0) {
        s->selected = 0;
        s->pill_w = 0.0f;
    } else if (index <= s->selected) {
        s->selected += 1;
    }
    if (s->first_visible > index) s->first_visible += 1;
    tab_settle(widget, *s);
    alg_widget_invalidate(widget);
    return page;
}

int32_t ALG_CALL algui_tab_remove_page(alg_widget widget, int32_t index) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr) return 0;
    return tab_detach_page(widget, *s, index) != 0 ? 1 : 0;
}

int32_t ALG_CALL algui_tab_close_page(alg_widget widget, int32_t index) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr) return 0;
    alg_widget page = tab_detach_page(widget, *s, index);
    if (page == 0) return 0;
    alg_widget_destroy(page);
    return 1;
}

int32_t ALG_CALL algui_tab_close_rect(alg_widget widget, int32_t index, alg_rect* out_rect) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr || out_rect == nullptr) return 0;
    tab_layout(widget, *s);
    return tab_close_rect_local(widget, *s, index, out_rect);
}

int32_t ALG_CALL algui_tab_close_hit(alg_widget widget, float x, float y) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr) return -1;
    tab_layout(widget, *s);
    const int32_t n = static_cast<int32_t>(s->titles.size());
    for (int32_t i = 0; i < n; ++i) {
        alg_rect c{};
        if (tab_close_rect_local(widget, *s, i, &c) == 0) continue;
        if (x >= c.x && x <= c.x + c.w && y >= c.y && y <= c.y + c.h) return i;
    }
    return -1;
}

int32_t ALG_CALL algui_tab_count(alg_widget widget) {
    const auto* s = static_cast<const TabState*>(state_of(widget, kTabMagic));
    return s != nullptr ? static_cast<int32_t>(s->titles.size()) : 0;
}

int32_t ALG_CALL algui_tab_selected(alg_widget widget) {
    const auto* s = static_cast<const TabState*>(state_of(widget, kTabMagic));
    return s != nullptr ? s->selected : -1;
}

alg_widget ALG_CALL algui_tab_page(alg_widget widget, int32_t index) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == 0 || index < 0 || index >= static_cast<int32_t>(s->pages.size())) return 0;
    return s->pages[static_cast<size_t>(index)];
}

void ALG_CALL algui_tab_set_selected(alg_widget widget, int32_t index) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr) return;
    if (index < 0 || index >= static_cast<int32_t>(s->titles.size())) return;
    tab_select(widget, *s, index, /*fire_callback=*/false);
}

void ALG_CALL algui_tab_on_change(alg_widget widget, algui_tab_change_fn fn, void* user) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr) return;
    s->on_change = fn;
    s->change_user = user;
}

void ALG_CALL algui_tab_on_changing(alg_widget widget, algui_tab_changing_fn fn, void* user) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr) return;
    s->on_changing = fn;
    s->changing_user = user;
}

void ALG_CALL algui_tab_on_closing(alg_widget widget, algui_tab_closing_fn fn, void* user) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr) return;
    s->on_closing = fn;
    s->closing_user = user;
}

void ALG_CALL algui_tab_on_context(alg_widget widget, algui_tab_context_fn fn, void* user) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr) return;
    s->on_context = fn;
    s->context_user = user;
}

int32_t ALG_CALL algui_tab_move_page(alg_widget widget, int32_t from_index, int32_t to_index) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr) return 0;
    return tab_move_page_internal(widget, *s, from_index, to_index, /*fire_cb=*/false);
}

void ALG_CALL algui_tab_on_reorder(alg_widget widget, algui_tab_reorder_fn fn, void* user) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr) return;
    s->on_reorder = fn;
    s->reorder_user = user;
}

void ALG_CALL algui_tab_set_page_icon(alg_widget widget, int32_t index, alg_image image) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr || index < 0 || index >= static_cast<int32_t>(s->icons.size())) return;
    s->icons[static_cast<size_t>(index)] = image;
    tab_layout(widget, *s);
    alg_widget_invalidate(widget);
}

alg_image ALG_CALL algui_tab_page_icon(alg_widget widget, int32_t index) {
    const auto* s = static_cast<const TabState*>(state_of(widget, kTabMagic));
    if (s == 0 || index < 0 || index >= static_cast<int32_t>(s->icons.size())) return 0;
    return s->icons[static_cast<size_t>(index)];
}

void ALG_CALL algui_tab_set_page_flags(alg_widget widget, int32_t index, uint32_t flags) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr || index < 0 || index >= static_cast<int32_t>(s->item_flags.size())) return;
    s->item_flags[static_cast<size_t>(index)] = flags;
    if (index == s->selected && !tab_is_selectable(*s, index)) {
        const int32_t fallback = tab_step_selectable(*s, index, +1);
        s->selected = fallback;
        s->pill_w = 0.0f;
        s->animating = 0;
        s->anim = 1.0f;
    }
    tab_settle(widget, *s);
    alg_widget_invalidate(widget);
}

uint32_t ALG_CALL algui_tab_page_flags(alg_widget widget, int32_t index) {
    const auto* s = static_cast<const TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr || index < 0 || index >= static_cast<int32_t>(s->item_flags.size())) return 0u;
    return s->item_flags[static_cast<size_t>(index)];
}

void ALG_CALL algui_tab_set_page_data(alg_widget widget, int32_t index, void* data) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr || index < 0 || index >= static_cast<int32_t>(s->item_data.size())) return;
    s->item_data[static_cast<size_t>(index)] = data;
}

void* ALG_CALL algui_tab_page_data(alg_widget widget, int32_t index) {
    const auto* s = static_cast<const TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr || index < 0 || index >= static_cast<int32_t>(s->item_data.size())) return nullptr;
    return s->item_data[static_cast<size_t>(index)];
}

void ALG_CALL algui_tab_scroll_to(alg_widget widget, int32_t index) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr) return;
    tab_ensure_visible(widget, *s, index);
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_tab_first_visible(alg_widget widget) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr) return 0;
    tab_layout(widget, *s);
    return s->first_visible;
}

int32_t ALG_CALL algui_tab_scroll_button_rect(alg_widget widget, int32_t which, alg_rect* out_rect) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr || out_rect == nullptr) return 0;
    tab_layout(widget, *s);
    if (!s->has_scroll_arrows) return 0;
    if (which == 0) {
        *out_rect = s->scroll_prev_rect;
        return 1;
    }
    if (which == 1) {
        *out_rect = s->scroll_next_rect;
        return 1;
    }
    return 0;
}

int32_t ALG_CALL algui_tab_row_count(alg_widget widget) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr) return 0;
    tab_layout(widget, *s);
    return s->rows;
}

int32_t ALG_CALL algui_tab_strip_rect(alg_widget widget, alg_rect* out_rect) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr || out_rect == nullptr) return 0;
    tab_layout(widget, *s);
    *out_rect = s->strip;
    return s->strip.w > 0.0f && s->strip.h > 0.0f ? 1 : 0;
}

int32_t ALG_CALL algui_tab_hit_test(alg_widget widget, float x, float y, uint32_t* out_flags) {
    if (out_flags != nullptr) *out_flags = ALGUI_TCHT_NOWHERE;
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr) return -1;
    tab_layout(widget, *s);
    const int32_t arrow = tab_arrow_at(widget, *s, x, y);
    if (arrow == 0) {
        if (out_flags != nullptr) *out_flags = ALGUI_TCHT_ONSCROLLPREV;
        return -1;
    }
    if (arrow == 1) {
        if (out_flags != nullptr) *out_flags = ALGUI_TCHT_ONSCROLLNEXT;
        return -1;
    }
    const int32_t cx = algui_tab_close_hit(widget, x, y);
    if (cx >= 0) {
        if (out_flags != nullptr) *out_flags = ALGUI_TCHT_ONITEMCLOSE;
        return cx;
    }
    const int32_t hit = tab_index_at(widget, *s, x, y);
    if (hit >= 0) {
        const alg_rect body = alg_widget_get_bounds(widget);
        alg_rect icon_r{};
        if (tab_icon_rect_win(widget, *s, hit, &icon_r) &&
            tab_hit(x + body.x, y + body.y, icon_r)) {
            if (out_flags != nullptr) *out_flags = ALGUI_TCHT_ONITEMICON;
        } else if (out_flags != nullptr) {
            *out_flags = ALGUI_TCHT_ONITEMLABEL;
        }
        return hit;
    }
    return -1;
}

const char* ALG_CALL algui_tab_page_title(alg_widget widget, int32_t index) {
    const auto* s = static_cast<const TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr || index < 0 || index >= static_cast<int32_t>(s->titles.size())) return "";
    return s->titles[static_cast<size_t>(index)].c_str();
}

void ALG_CALL algui_tab_set_page_title(alg_widget widget, int32_t index, const char* title_utf8) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr || index < 0 || index >= static_cast<int32_t>(s->titles.size())) return;
    s->titles[static_cast<size_t>(index)] = title_utf8 != nullptr ? title_utf8 : "";
    tab_layout(widget, *s);
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_tab_tab_rect(alg_widget widget, int32_t index, alg_rect* out_rect) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr || out_rect == nullptr) return 0;
    tab_layout(widget, *s);
    if (index < 0 || index >= static_cast<int32_t>(s->rects.size())) return 0;
    *out_rect = s->rects[static_cast<size_t>(index)];
    return 1;
}

int32_t ALG_CALL algui_tab_page_rect(alg_widget widget, int32_t index, alg_rect* out_rect) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr || out_rect == nullptr) return 0;
    if (index < 0 || index >= static_cast<int32_t>(s->pages.size())) return 0;
    tab_layout(widget, *s);
    *out_rect = s->content;
    return s->content.w > 0.0f && s->content.h > 0.0f ? 1 : 0;
}

float ALG_CALL algui_tab_strip_height(alg_widget widget) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr) return 0.0f;
    tab_layout(widget, *s);
    return s->strip.h;
}

void ALG_CALL algui_tab_set_anim_ms(alg_widget widget, float ms) {
    auto* s = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (s == nullptr) return;
    s->anim_ms = ms;
    if (ms <= 0.0f && s->animating) {
        s->animating = 0;
        s->anim = 1.0f;
        s->pill_x = s->to_x;
        s->pill_y = s->to_y;
        s->pill_w = s->to_w;
        s->pill_h = s->to_h;
        alg_widget_invalidate(widget);
    }
}

float ALG_CALL algui_tab_anim(alg_widget widget) {
    const auto* s = static_cast<const TabState*>(state_of(widget, kTabMagic));
    return s != nullptr ? s->anim : 1.0f;
}

int32_t algui_tab_ctl_register_self(alg_engine engine) {
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = ALGUI_CLASS_TAB;
    cls.user_data_size = static_cast<uint32_t>(sizeof(TabState));
    cls.flags = ALG_WCF_INTERACTIVE | ALG_WCF_FOCUSABLE;
    cls.cursor = ALG_CURSOR_HAND;
    cls.proc = &tab_proc;
    cls.user = nullptr;
    return alg_widget_class_register(engine, &cls) ? 1 : 0;
}

int32_t algui_tab_settle_self(alg_widget widget) {
    auto* state = static_cast<TabState*>(state_of(widget, kTabMagic));
    if (state == nullptr) return 0;
    tab_settle(widget, *state);
    return 1;
}
