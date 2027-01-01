// 选项卡（algui.tab）布局、滚动溢出、选择切换、拖拽重排与命中计算。
#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "shared/extras_util.h"
#include "tab_ctl_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace algui::tab {
namespace {

void tab_vflip_rect(const alg_rect& body, alg_rect& r) {
    if (r.w <= 0.0f && r.h <= 0.0f) return;
    r.y = body.y + body.h - ((r.y - body.y) + r.h);
}

/// 计算单标签的自然宽（不含隐藏项）。
float tab_natural_width(alg_widget self, const TabState& s, int32_t i, alg_window win,
                        float pad_x, float min_w, float fixed_w, float icon_sz,
                        bool reserve_close, float close_sz) {
    if (tab_item_hidden(s, i)) return 0.0f;
    if (fixed_w > 0.0f) return fixed_w;
    float text_w = 0.0f;
    if (win != 0 && !s.titles[static_cast<size_t>(i)].empty()) {
        text_w = alg_window_measure_text(win, self,
                                         s.titles[static_cast<size_t>(i)].c_str(), 0.0f).w;
    }
    float extra = 0.0f;
    if (i < static_cast<int32_t>(s.icons.size()) && s.icons[static_cast<size_t>(i)] != 0) {
        extra += icon_sz + 6.0f;
    }
    if (reserve_close || tab_item_modified(s, i)) {
        extra += close_sz + 4.0f;
    }
    float wi = text_w + pad_x * 2.0f + extra;
    if (wi < min_w) wi = min_w;
    return std::ceil(wi);
}

/// 判断某标签是否应当给出关闭叉命中区（由 tab-closeable + tab-close-mode 共同决定）。
bool tab_should_show_close(alg_widget self, const TabState& s, int32_t index) {
    if (style_num(self, ALGUI_STYLE_TAB_CLOSEABLE, 0.0f) == 0.0f) return false;
    if (tab_item_hidden(s, index)) return false;
    const int32_t mode = tab_close_mode_of(self);
    if (mode == 2) return true;
    if (mode == 1) return index == s.selected || index == s.hover;
    return index == s.selected;
}

} // namespace

/// 返回标签图标的窗口矩形。没有图标时返回 0。
bool tab_icon_rect_win(alg_widget self, const TabState& s, int32_t index, alg_rect* out) {
    if (out == nullptr || index < 0 || index >= static_cast<int32_t>(s.rects.size())) return false;
    if (index >= static_cast<int32_t>(s.icons.size()) || s.icons[static_cast<size_t>(index)] == 0) {
        return false;
    }
    const alg_rect& r = s.rects[static_cast<size_t>(index)];
    if (r.w <= 0.0f || r.h <= 0.0f) return false;
    const float icon_sz = std::max(8.0f, style_num(self, ALGUI_STYLE_TAB_ICON_SIZE, 14.0f));
    const float pad_x = std::min(style_num(self, ALGUI_STYLE_TAB_PAD_X, 14.0f), r.w * 0.25f);
    if (r.w < icon_sz + pad_x + 4.0f) return false;
    out->x = r.x + std::max(6.0f, pad_x * 0.7f);
    out->y = r.y + (r.h - icon_sz) * 0.5f;
    out->w = icon_sz;
    out->h = icon_sz;
    return true;
}

/// 关闭叉的命中区（控件局部；绘制时再加 body 原点）。index 越界 ⇒ 返回 0。
int32_t tab_close_rect_local(alg_widget self, const TabState& s, int32_t index,
                                    alg_rect* out) {
    if (out == nullptr || index < 0 || index >= static_cast<int32_t>(s.titles.size())) return 0;
    if (!tab_should_show_close(self, s, index)) return 0;
    if (index >= static_cast<int32_t>(s.rects.size())) return 0;
    const alg_rect& r = s.rects[static_cast<size_t>(index)];
    float size = style_num(self, ALGUI_STYLE_TAB_CLOSE_SIZE, 16.0f);
    if (size < 8.0f) size = 8.0f;
    const alg_rect body = alg_widget_get_bounds(self);
    const float wl = r.x - body.x;
    const float wt = r.y - body.y;
    if (r.w < size + 12.0f || r.h <= 0.0f) return 0;
    out->x = wl + r.w - size - 4.0f;
    // 关闭按钮右侧内缩 2px。
    if (tab_close_mode_of(self) == 0 && tab_variant_of(self) == ALGUI_TAB_VARIANT_PILL) {
        out->x = wl + r.w - size - 2.0f;
    }
    out->y = wt + (r.h - size) * 0.5f;
    out->w = size;
    out->h = size;
    // 单行滚动时若关闭叉滚出了裁剪边界，则不可命中
    if (s.has_scroll_arrows) {
        const float wx = body.x + out->x;
        const float wy = body.y + out->y;
        if (wx < s.tab_clip_rect.x - 0.5f ||
            wx + out->w > s.tab_clip_rect.x + s.tab_clip_rect.w + 0.5f ||
            wy < s.tab_clip_rect.y - 0.5f ||
            wy + out->h > s.tab_clip_rect.y + s.tab_clip_rect.h + 0.5f) {
            return 0;
        }
    }
    return 1;
}

/// 关闭槽矩形（即使未开 closeable，有 ALGUI_TAB_ITEM_MODIFIED 时也用同一槽位画圆点）。
bool tab_close_slot_win(alg_widget self, const TabState& s, int32_t index, alg_rect* out) {
    if (out == nullptr || index < 0 || index >= static_cast<int32_t>(s.rects.size())) return false;
    const alg_rect& r = s.rects[static_cast<size_t>(index)];
    float size = style_num(self, ALGUI_STYLE_TAB_CLOSE_SIZE, 16.0f);
    if (size < 8.0f) size = 8.0f;
    if (r.w < size + 12.0f || r.h <= 0.0f) return false;
    const float margin = (tab_close_mode_of(self) == 0 && tab_variant_of(self) == ALGUI_TAB_VARIANT_PILL)
                             ? 2.0f : 4.0f;
    out->x = r.x + r.w - size - margin;
    out->y = r.y + (r.h - size) * 0.5f;
    out->w = size;
    out->h = size;
    return true;
}

/// 结算标签条 / 页区 / 每个标签的矩形。几何只有这一处（绘制、命中、对外查询共用）。
void tab_layout(alg_widget self, TabState& s) {
    const alg_rect body = alg_widget_get_bounds(self);
    const int32_t n = static_cast<int32_t>(s.titles.size());
    const int32_t placement = tab_placement_of(self);
    const int32_t overflow = tab_overflow_of(self);
    if (placement != s.last_placement || overflow != s.last_overflow) {
        s.last_placement = placement;
        s.last_overflow = overflow;
        s.pill_w = 0.0f;
        s.animating = 0;
        s.anim = 1.0f;
    }
    s.rects.assign(n > 0 ? static_cast<size_t>(n) : 0u, alg_rect{});
    s.item_rows.assign(n > 0 ? static_cast<size_t>(n) : 0u, -1);
    s.strip = alg_rect{body.x, body.y, body.w, 0.0f};
    s.content = alg_rect{body.x, body.y, body.w, body.h};
    s.tab_clip_rect = alg_rect{};
    s.scroll_prev_rect = alg_rect{};
    s.scroll_next_rect = alg_rect{};
    s.has_scroll_arrows = false;
    s.max_first_visible = 0;
    s.rows = 0;
    if (n <= 0) {
        s.first_visible = 0;
        return;
    }

    const float tab_h = style_num(self, ALGUI_STYLE_TAB_HEIGHT, 30.0f);
    const float pad_x = style_num(self, ALGUI_STYLE_TAB_PAD_X, 14.0f);
    const float gap = style_num(self, ALGUI_STYLE_TAB_GAP, 2.0f);
    const float min_w = style_num(self, ALGUI_STYLE_TAB_MIN_WIDTH, 56.0f);
    const float fixed_w = style_num(self, ALGUI_STYLE_TAB_FIXED_WIDTH, 0.0f);
    const float icon_sz = std::max(8.0f, style_num(self, ALGUI_STYLE_TAB_ICON_SIZE, 14.0f));
    const bool closeable = style_num(self, ALGUI_STYLE_TAB_CLOSEABLE, 0.0f) != 0.0f;
    const float close_sz = std::max(8.0f, style_num(self, ALGUI_STYLE_TAB_CLOSE_SIZE, 16.0f));
    const bool reserve_close = closeable && (tab_close_mode_of(self) > 0 || tab_variant_of(self) == ALGUI_TAB_VARIANT_CARD);
    alg_window win = alg_widget_window(self);

    // 分支 A：LEFT / RIGHT 竖排侧栏（文字水平可读，溢出时底部提供 ▲/▼ 滚动箭头）
    if (tab_is_vertical_placement(placement)) {
        float side_w = style_num(self, ALGUI_STYLE_TAB_SIDE_WIDTH, 148.0f);
        if (side_w < 40.0f) side_w = 40.0f;
        if (body.w > 0.0f && side_w > body.w) side_w = body.w;
        const float strip_x = (placement == ALGUI_TAB_LEFT) ? body.x : (body.x + body.w - side_w);
        const float content_x = (placement == ALGUI_TAB_LEFT) ? (body.x + side_w) : body.x;
        const float content_w = body.w - side_w;

        std::vector<int32_t> visible_items;
        visible_items.reserve(static_cast<size_t>(n));
        for (int32_t i = 0; i < n; ++i) {
            if (!tab_item_hidden(s, i)) visible_items.push_back(i);
        }
        const int32_t vn = static_cast<int32_t>(visible_items.size());
        const float total_h = vn > 0 ? static_cast<float>(vn) * tab_h + static_cast<float>(vn - 1) * gap : 0.0f;
        float avail_h = body.h;
        if (body.h > 0.0f && total_h > body.h && vn > 1) {
            const float arrow_h = 24.0f;
            const float arrow_area = arrow_h + 4.0f;
            avail_h = std::max(tab_h, body.h - arrow_area);
            s.has_scroll_arrows = true;
            // 确定使最后一个标签完全可见所需的最小滚动量。
            int32_t max_pos = 0;
            float removed_h = 0.0f;
            for (int32_t k = 0; k < vn - 1 && (total_h - removed_h) > avail_h; ++k) {
                removed_h += tab_h + gap;
                max_pos = k + 1;
            }
            s.max_first_visible = visible_items[static_cast<size_t>(max_pos)];
            if (s.first_visible < visible_items.front()) s.first_visible = visible_items.front();
            if (s.first_visible > s.max_first_visible) s.first_visible = s.max_first_visible;
            const float bw = (side_w - 6.0f) * 0.5f;
            const float by = body.y + body.h - arrow_h - 2.0f;
            s.scroll_prev_rect = alg_rect{strip_x + 2.0f, by, bw, arrow_h};
            s.scroll_next_rect = alg_rect{strip_x + 4.0f + bw, by, bw, arrow_h};
        } else {
            s.first_visible = 0;
            s.max_first_visible = 0;
        }
        s.tab_clip_rect = alg_rect{strip_x, body.y, side_w, avail_h};

        float y = body.y;
        int32_t row_idx = 0;
        for (int32_t i : visible_items) {
            if (s.has_scroll_arrows && i < s.first_visible) continue;
            if (s.has_scroll_arrows && y >= body.y + avail_h) break;
            s.rects[static_cast<size_t>(i)] = alg_rect{strip_x, y, side_w, tab_h};
            s.item_rows[static_cast<size_t>(i)] = row_idx++;
            y += tab_h + gap;
        }
        s.rows = vn;
        s.strip = alg_rect{strip_x, body.y, side_w, body.h};
        s.content = alg_rect{content_x, body.y, content_w > 0.0f ? content_w : 0.0f, body.h};
        return;
    }

    std::vector<float> w(static_cast<size_t>(n), 0.0f);
    std::vector<int32_t> vis;
    vis.reserve(static_cast<size_t>(n));
    float natural = 0.0f;
    for (int32_t i = 0; i < n; ++i) {
        if (tab_item_hidden(s, i)) continue;
        const float wi = tab_natural_width(self, s, i, win, pad_x, min_w, fixed_w, icon_sz,
                                           reserve_close, close_sz);
        w[static_cast<size_t>(i)] = wi;
        natural += wi;
        vis.push_back(i);
    }
    const int32_t vn = static_cast<int32_t>(vis.size());
    if (vn <= 0) {
        s.first_visible = 0;
        return;
    }
    const float gaps = gap * static_cast<float>(vn - 1);

    if (overflow == ALGUI_TAB_OVERFLOW_SCROLL) {
        const float total_w = natural + gaps;
        float cx_tabs = body.w > 0.0f ? body.w : total_w;
        if (body.w > 0.0f && total_w > body.w && vn > 1) {
            const float arrow_w = std::max(22.0f, tab_h * 0.78f);
            const float arrows_total = arrow_w * 2.0f + 5.0f;
            if (body.w > arrows_total + 16.0f) {
                cx_tabs = body.w - arrows_total;
                int32_t max_pos = 0;
                float removed = 0.0f;
                for (int32_t k = 0; k < vn - 1 && (total_w - removed) > cx_tabs; ++k) {
                    removed += w[static_cast<size_t>(vis[static_cast<size_t>(k)])] + gap;
                    max_pos = k + 1;
                }
                s.has_scroll_arrows = true;
                s.max_first_visible = vis[static_cast<size_t>(max_pos)];
                if (s.first_visible < vis.front()) s.first_visible = vis.front();
                if (s.first_visible > s.max_first_visible) s.first_visible = s.max_first_visible;
                s.scroll_prev_rect = alg_rect{body.x + cx_tabs + 2.0f, body.y + 2.0f,
                                              arrow_w, std::max(10.0f, tab_h - 4.0f)};
                s.scroll_next_rect = alg_rect{body.x + cx_tabs + 3.0f + arrow_w, body.y + 2.0f,
                                              arrow_w, std::max(10.0f, tab_h - 4.0f)};
            }
        }
        if (!s.has_scroll_arrows) {
            s.first_visible = 0;
            s.max_first_visible = 0;
        }
        s.tab_clip_rect = alg_rect{body.x, body.y, cx_tabs, tab_h};

        float x = body.x;
        for (int32_t i : vis) {
            if (s.has_scroll_arrows && i < s.first_visible) continue;
            if (s.has_scroll_arrows && x >= body.x + cx_tabs) break;
            const float wi = w[static_cast<size_t>(i)];
            s.rects[static_cast<size_t>(i)] = alg_rect{x, body.y, wi, tab_h};
            s.item_rows[static_cast<size_t>(i)] = 0;
            x += wi + gap;
        }
        s.rows = 1;
    } else if (overflow == ALGUI_TAB_OVERFLOW_MULTILINE_JUSTIFY) {
        // 多行模式按自然宽度换行，将活动行移到内容区一侧。
        const float limit = body.w > 0.0f ? body.w : 0.0f;
        float x = body.x;
        float y = body.y;
        int32_t rows = 1;
        for (int32_t i : vis) {
            float wi = w[static_cast<size_t>(i)];
            if (limit > 0.0f && wi > limit) wi = limit;
            if (x > body.x && limit > 0.0f && x + wi > body.x + limit) {
                x = body.x;
                y += tab_h;
                ++rows;
            }
            s.rects[static_cast<size_t>(i)] = alg_rect{x, y, wi, tab_h};
            s.item_rows[static_cast<size_t>(i)] = rows - 1;
            x += wi + gap;
        }
        s.rows = rows;
        s.first_visible = 0;

        // 多行时将每行标签拉伸至可用宽度。
        if (rows > 1 && limit > 0.0f) {
            for (int32_t r = 0; r < rows; ++r) {
                std::vector<int32_t> row_items;
                for (int32_t i : vis) {
                    if (s.item_rows[static_cast<size_t>(i)] == r) row_items.push_back(i);
                }
                if (row_items.empty()) continue;
                const int32_t last_idx = row_items.back();
                const float used_right = s.rects[static_cast<size_t>(last_idx)].x +
                                         s.rects[static_cast<size_t>(last_idx)].w;
                const float hspace = (body.x + limit) - used_right;
                if (hspace > 0.5f) {
                    const float add = hspace / static_cast<float>(row_items.size());
                    float moved = 0.0f;
                    for (int32_t idx : row_items) {
                        s.rects[static_cast<size_t>(idx)].x += moved;
                        s.rects[static_cast<size_t>(idx)].w += add;
                        moved += add;
                    }
                }
            }
            // 将选中标签所在行移到紧邻页面的位置。
            if (s.selected >= 0 && s.selected < n && !tab_item_hidden(s, s.selected)) {
                const int32_t sel_row = s.item_rows[static_cast<size_t>(s.selected)];
                const int32_t last_row = rows - 1;
                if (sel_row >= 0 && sel_row != last_row) {
                    for (int32_t i : vis) {
                        int32_t& ri = s.item_rows[static_cast<size_t>(i)];
                        if (ri > sel_row) {
                            ri -= 1;
                            s.rects[static_cast<size_t>(i)].y -= tab_h;
                        } else if (ri == sel_row) {
                            s.rects[static_cast<size_t>(i)].y += tab_h * static_cast<float>(last_row - sel_row);
                            ri = last_row;
                        }
                    }
                }
            }
        }
    } else {
        // 默认先按比例压缩，再在达到最小宽度后换行。
        if (fixed_w <= 0.0f && body.w > 0.0f && natural + gaps > body.w) {
            const float overflow_px = natural + gaps - body.w;
            float total_excess = 0.0f;
            for (int32_t i : vis) {
                const float ex = w[static_cast<size_t>(i)] - min_w;
                if (ex > 0.0f) total_excess += ex;
            }
            if (total_excess > 0.0f) {
                const float keep = total_excess > overflow_px
                                       ? (total_excess - overflow_px) / total_excess
                                       : 0.0f;
                for (int32_t i : vis) {
                    const float ex = w[static_cast<size_t>(i)] - min_w;
                    w[static_cast<size_t>(i)] = min_w + (ex > 0.0f ? ex * keep : 0.0f);
                }
            }
        }
        const float limit = body.w > 0.0f ? body.w : 0.0f;
        float x = body.x;
        float y = body.y;
        int32_t rows = 1;
        for (int32_t i : vis) {
            float wi = w[static_cast<size_t>(i)];
            if (limit > 0.0f && wi > limit) wi = limit;
            if (x > body.x && limit > 0.0f && x + wi > body.x + limit) {
                x = body.x;
                y += tab_h;
                ++rows;
            }
            s.rects[static_cast<size_t>(i)] = alg_rect{x, y, wi, tab_h};
            s.item_rows[static_cast<size_t>(i)] = rows - 1;
            x += wi + gap;
        }
        s.rows = rows;
        s.first_visible = 0;
    }

    const float strip_h = static_cast<float>(s.rows) * tab_h;
    const float content_h = body.h - strip_h;
    if (placement == ALGUI_TAB_BOTTOM) {
        for (int32_t i = 0; i < n; ++i) {
            tab_vflip_rect(body, s.rects[static_cast<size_t>(i)]);
        }
        if (s.has_scroll_arrows) {
            tab_vflip_rect(body, s.scroll_prev_rect);
            tab_vflip_rect(body, s.scroll_next_rect);
            tab_vflip_rect(body, s.tab_clip_rect);
        }
        s.strip = alg_rect{body.x, body.y + body.h - strip_h, body.w, strip_h};
        s.content = alg_rect{body.x, body.y, body.w, content_h > 0.0f ? content_h : 0.0f};
    } else {
        s.strip = alg_rect{body.x, body.y, body.w, strip_h};
        s.content = alg_rect{body.x, body.y + strip_h, body.w, content_h > 0.0f ? content_h : 0.0f};
    }
    if (!s.has_scroll_arrows) {
        s.tab_clip_rect = s.strip;
    }
}

// 单行或垂直排列时将目标标签滚动到可见区域。
void tab_ensure_visible(alg_widget self, TabState& s, int32_t index) {
    const int32_t n = static_cast<int32_t>(s.titles.size());
    if (index < 0 || index >= n || tab_item_hidden(s, index)) return;
    tab_layout(self, s);
    if (!s.has_scroll_arrows) return;

    const int32_t placement = tab_placement_of(self);
    if (index < s.first_visible) {
        s.first_visible = index;
        tab_layout(self, s);
        return;
    }
    // 若当前在右侧/下侧被裁掉，就逐项右推 first_visible 直到 index 完整落入 tab_clip_rect
    for (int32_t guard = 0; guard < n; ++guard) {
        const alg_rect& r = s.rects[static_cast<size_t>(index)];
        const bool visible = tab_is_vertical_placement(placement)
                                 ? (r.h > 0.0f && r.y >= s.tab_clip_rect.y - 0.5f &&
                                    r.y + r.h <= s.tab_clip_rect.y + s.tab_clip_rect.h + 0.5f)
                                 : (r.w > 0.0f && r.x >= s.tab_clip_rect.x - 0.5f &&
                                    r.x + r.w <= s.tab_clip_rect.x + s.tab_clip_rect.w + 0.5f);
        if (visible || s.first_visible >= index) break;
        int32_t next_fv = s.first_visible + 1;
        while (next_fv < n && tab_item_hidden(s, next_fv)) ++next_fv;
        if (next_fv > index) next_fv = index;
        if (next_fv == s.first_visible) break;
        s.first_visible = next_fv;
        tab_layout(self, s);
    }
}

/// 滚动箭头翻一格（delta: -1 往前, +1 往后）。
void tab_step_scroll(alg_widget self, TabState& s, int32_t delta) {
    tab_layout(self, s);
    if (!s.has_scroll_arrows) return;
    const int32_t n = static_cast<int32_t>(s.titles.size());
    int32_t target = s.first_visible + delta;
    while (target >= 0 && target < n && tab_item_hidden(s, target)) target += delta;
    if (target < 0) target = 0;
    if (target > s.max_first_visible) target = s.max_first_visible;
    if (target != s.first_visible) {
        s.first_visible = target;
        s.pill_w = 0.0f;
        s.animating = 0;
        s.anim = 1.0f;
        tab_layout(self, s);
        alg_widget_invalidate(self);
    }
}

int32_t tab_find_adjacent_row(const TabState& s, int32_t cur, int32_t dir) {
    const int32_t n = static_cast<int32_t>(s.rects.size());
    if (cur < 0 || cur >= n) return cur;
    const alg_rect& cr = s.rects[static_cast<size_t>(cur)];
    const float cur_y = cr.y;
    const float cur_cx = cr.x + cr.w * 0.5f;

    bool found_row = false;
    float best_row_y = 0.0f;
    for (int32_t i = 0; i < n; ++i) {
        if (!tab_is_selectable(s, i)) continue;
        const alg_rect& r = s.rects[static_cast<size_t>(i)];
        if (r.w <= 0.0f || r.h <= 0.0f) continue;
        if (dir < 0 && r.y < cur_y - 0.5f) {
            if (!found_row || r.y > best_row_y) {
                found_row = true;
                best_row_y = r.y;
            }
        } else if (dir > 0 && r.y > cur_y + 0.5f) {
            if (!found_row || r.y < best_row_y) {
                found_row = true;
                best_row_y = r.y;
            }
        }
    }
    if (!found_row) return cur;

    int32_t best = cur;
    float best_dist = 1e30f;
    for (int32_t i = 0; i < n; ++i) {
        if (!tab_is_selectable(s, i)) continue;
        const alg_rect& r = s.rects[static_cast<size_t>(i)];
        if (r.w <= 0.0f || r.h <= 0.0f) continue;
        if (std::fabs(r.y - best_row_y) > 0.5f) continue;
        if (cur_cx >= r.x && cur_cx <= r.x + r.w) return i;
        const float dist = std::fabs((r.x + r.w * 0.5f) - cur_cx);
        if (dist < best_dist) {
            best_dist = dist;
            best = i;
        }
    }
    return best;
}

/// 平板在第 index 个标签上的目标几何（窗口坐标）。
void tab_pill_goal(TabState& s, int32_t index, float& x, float& y, float& w, float& h) {
    if (index < 0 || index >= static_cast<int32_t>(s.rects.size())) {
        x = y = w = h = 0.0f;
        return;
    }
    const alg_rect& r = s.rects[static_cast<size_t>(index)];
    x = r.x;
    y = r.y;
    w = r.w;
    h = r.h;
}

/// 把当前页摆进页区、其余页隐藏。当启用文档边框（如 CARD 风格紫色边框）时，
/// 子页容器内缩 ceil(frame_w)，防止不透明子控件（如代码编辑框）把父边框盖住。
void tab_apply_pages(alg_widget self, TabState& s) {
    const int32_t variant = tab_variant_of(self);
    const float frame_w = tab_frame_border_of(self, variant);
    const float inset = frame_w > 0.0f ? std::ceil(frame_w) : 0.0f;
    alg_rect inner = s.content;
    if (inset > 0.0f && inner.w > inset * 2.0f && inner.h > inset * 2.0f) {
        inner.x += inset;
        inner.y += inset;
        inner.w -= inset * 2.0f;
        inner.h -= inset * 2.0f;
    }
    for (size_t i = 0; i < s.pages.size(); ++i) {
        alg_widget page = s.pages[i];
        if (page == 0) continue;
        const bool on = (static_cast<int32_t>(i) == s.selected);
        const bool was_on = alg_widget_is_visible(page) != 0;
        if (on) {
            const alg_rect now = alg_widget_get_bounds(page);
            const bool moved = (now.x != inner.x || now.y != inner.y ||
                                now.w != inner.w || now.h != inner.h);
            if (moved) alg_widget_set_bounds(page, &inner);
            alg_widget_set_visible(page, 1);
            if (moved || !was_on) {
                algui_layout_apply(page);
                if (alg_window win = alg_widget_window(self)) {
                    alg_window_sync_native_hosts(win);
                }
            }
        } else {
            alg_widget_set_visible(page, 0);
        }
    }
}

void tab_settle(alg_widget self, TabState& s) {
    tab_layout(self, s);
    tab_apply_pages(self, s);
}

/// 切换当前页。fire_callback = 用户点的（先过 on_changing，再发 on_change）；程序化传 false。
void tab_select(alg_widget self, TabState& s, int32_t index, bool fire_callback) {
    if (!tab_is_selectable(s, index)) return;
    if (index == s.selected) return;
    if (fire_callback && s.on_changing != nullptr) {
        if (s.on_changing(self, s.selected, index, s.changing_user) != 0) {
            return;   // 取消切换
        }
    }
    tab_layout(self, s);
    if (s.pill_w <= 0.0f) {
        tab_pill_goal(s, s.selected, s.pill_x, s.pill_y, s.pill_w, s.pill_h);
    }
    s.from_x = s.pill_x;
    s.from_y = s.pill_y;
    s.from_w = s.pill_w;
    s.from_h = s.pill_h;

    s.selected = index;
    ++s.changes;
    // 单行滚动自动滚入可视区；多行落底模式选中后需立刻重算行顺序
    tab_ensure_visible(self, s, index);
    tab_layout(self, s);
    tab_pill_goal(s, index, s.to_x, s.to_y, s.to_w, s.to_h);

    if (s.anim_ms > 0.0f && s.pill_w > 0.0f && s.to_w > 0.0f) {
        s.anim = 0.0f;
        s.animating = 1;
        alg_widget_request_frame(self, 8.0f);
    } else {
        s.anim = 1.0f;
        s.animating = 0;
        s.pill_x = s.to_x;
        s.pill_y = s.to_y;
        s.pill_w = s.to_w;
        s.pill_h = s.to_h;
    }
    tab_apply_pages(self, s);
    alg_widget_invalidate(self);
    if (fire_callback && s.on_change != nullptr) s.on_change(self, index, s.change_user);
}

/// 移动第 from_index 项到 to_index（selected 跟随原页移动，不销毁页控件）。
int32_t tab_move_page_internal(alg_widget self, TabState& s, int32_t from_index,
                               int32_t to_index, bool fire_cb) {
    const int32_t n = static_cast<int32_t>(s.titles.size());
    if (from_index < 0 || from_index >= n || to_index < 0 || to_index >= n) return 0;
    if (from_index == to_index) return 0;

    auto move_vec = [from_index, to_index](auto& vec) {
        auto val = std::move(vec[static_cast<size_t>(from_index)]);
        vec.erase(vec.begin() + from_index);
        vec.insert(vec.begin() + to_index, std::move(val));
    };
    move_vec(s.titles);
    move_vec(s.pages);
    move_vec(s.icons);
    move_vec(s.item_flags);
    move_vec(s.item_data);

    if (s.selected == from_index) {
        s.selected = to_index;
    } else if (from_index < s.selected && s.selected <= to_index) {
        s.selected -= 1;
    } else if (to_index <= s.selected && s.selected < from_index) {
        s.selected += 1;
    }
    s.pill_w = 0.0f;
    s.anim = 1.0f;
    s.animating = 0;
    tab_settle(self, s);
    alg_widget_invalidate(self);
    if (fire_cb && s.on_reorder != nullptr) {
        s.on_reorder(self, from_index, to_index, s.reorder_user);
    }
    return 1;
}

/// 指针控件内局部坐标 → 命中的滚动箭头（0 prev / 1 next / -1 无）。
int32_t tab_arrow_at(alg_widget self, const TabState& s, float x, float y) {
    if (!s.has_scroll_arrows) return -1;
    const alg_rect body = alg_widget_get_bounds(self);
    const float wx = x + body.x;
    const float wy = y + body.y;
    if (tab_hit(wx, wy, s.scroll_prev_rect)) return 0;
    if (tab_hit(wx, wy, s.scroll_next_rect)) return 1;
    return -1;
}

/// 指针控件内局部坐标 → 第几个标签（不在任何标签或被滚动裁剪返回 -1）。
int32_t tab_index_at(alg_widget self, const TabState& s, float x, float y) {
    const alg_rect body = alg_widget_get_bounds(self);
    const float wx = x + body.x;
    const float wy = y + body.y;
    if (s.has_scroll_arrows && !tab_hit(wx, wy, s.tab_clip_rect)) return -1;
    for (int32_t i = 0; i < static_cast<int32_t>(s.rects.size()); ++i) {
        if (tab_item_hidden(s, i)) continue;
        if (tab_hit(wx, wy, s.rects[static_cast<size_t>(i)])) return i;
    }
    return -1;
}

} // namespace algui::tab
