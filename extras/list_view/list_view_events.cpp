// 列表视图（algui.list_view）指针、键盘、滚动交互与事件分发实现。
#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "list_view_state.h"
#include "../shared/extras_util.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace algui::list_view {
namespace {

// 分组头可以成为当前行。
void list_lead_group_row(ListViewState& s, int32_t display) {
    s.lead_display = display;
    s.lead = -1;
    s.selected = -1;
    list_sel_clear(s);
}

/// 在两个 id 之间按显示顺序连选（Shift 语义）。anchor 由调用方保证有效。
void list_sel_range(ListViewState& s, int32_t from_id, int32_t to_id, bool add) {
    int32_t a = list_display_of_id(s, from_id);
    int32_t b = list_display_of_id(s, to_id);
    if (a < 0 || b < 0) return;
    if (a > b) std::swap(a, b);
    if (!add) list_sel_clear(s);
    for (int32_t d = a; d <= b; ++d) {
        const int32_t id = list_id_at(s, d);      // 分组头返回 -1，自动跳过
        if (id >= 0) list_sel_set(s, id, true);
    }
    s.lead = to_id;
    s.selected = to_id;
}

/// 组号 → 它在可见表里的显示位（分组头）。组号非法返回 -1。
int32_t list_header_display_of_group(const ListViewState& s, int32_t g) {
    if (g < 0) return -1;
    for (int32_t d = 0; d < static_cast<int32_t>(s.visible.size()); ++d) {
        const VisibleRow& e = s.visible[static_cast<size_t>(d)];
        if (e.kind == 1 && e.group == g) return d;
    }
    return -1;
}

/// 用户点击某一行：按选择模式 + 修饰键落地（WinUI Extended 的语义）
void list_click_row(alg_widget self, ListViewState& state, int32_t id, bool shift, bool ctrl) {
    if (id < 0 || id >= state.rows) return;
    switch (state.sel_mode) {
        case ALG_LIST_SEL_MULTI:
            list_sel_set(state, id, !list_sel_test(state, id));
            state.lead = id;
            state.selected = id;
            break;
        case ALG_LIST_SEL_EXTENDED:
            if (ctrl) {
                list_sel_set(state, id, !list_sel_test(state, id));
                state.lead = id;
                state.selected = id;
            } else if (shift && state.anchor >= 0) {
                list_sel_range(state, state.anchor, id, /*add=*/false);
            } else {
                list_sel_only(state, id);
                state.anchor = id;
            }
            break;
        case ALG_LIST_SEL_SINGLE:
        default:
            list_sel_only(state, id);
            state.anchor = id;
            break;
    }
    ++state.activations;
    alg_widget_invalidate(self);
    if (state.on_select != nullptr) state.on_select(self, id, state.select_user);
}

/// 表头命中：返回列号；out_right_edge 返回该列右边界（局部坐标，拖宽判定用）。
int32_t list_header_col_at(alg_widget self, ListViewState& state, const alg_rect& body,
                           float x_local, float* out_right_edge, float* out_hit_right) {
    const float pad = style_num(self, ALGUI_STYLE_LIST_CELL_PAD, 12.0f);
    std::vector<alg_rect> cols;
    const alg_rect content = list_content_rect(self, state, body);
    list_column_geometry(state, content, pad, cols);
    const int32_t col_count = std::min(state.columns, static_cast<int32_t>(cols.size()));
    const int32_t fc = list_eff_frozen_cols(state);
    const float frozen_right_local =
        (fc > 0) ? (list_frozen_right_x(state, cols, content) - body.x) : -1e9f;
    const float rz_hit = list_resize_hit(self);

    // 冻结列优先命中（不减 vp.x），并且其右边界允许 ±rz_hit 拖拽列宽
    for (int32_t c = 0; c < fc && c < col_count; ++c) {
        const float left = cols[static_cast<size_t>(c)].x - body.x;
        const float right = cols[static_cast<size_t>(c)].x + cols[static_cast<size_t>(c)].w - body.x;
        const float hit_right = (c + 1 == fc) ? (right + rz_hit) : right;
        if (x_local >= left && x_local <= hit_right) {
            if (out_right_edge != nullptr) *out_right_edge = right;
            if (out_hit_right != nullptr) *out_hit_right = right;
            return c;
        }
    }

    // 滚动列仅在冻结区右侧有效
    if (fc > 0 && x_local < frozen_right_local) return -1;
    for (int32_t c = fc; c < col_count; ++c) {
        const float left = cols[static_cast<size_t>(c)].x - body.x - state.vp.x;
        const float right = (c + 1 < col_count)
                                ? cols[static_cast<size_t>(c) + 1].x - body.x - state.vp.x
                                : cols[static_cast<size_t>(c)].x +
                                      cols[static_cast<size_t>(c)].w - body.x - state.vp.x;
        const float hit_right = (c + 1 < col_count)
                                    ? right
                                    : content.x + content.w - body.x - state.vp.x;
        const float eff_left = fc > 0 ? std::max(left, frozen_right_local) : left;
        if (x_local >= eff_left && x_local <= hit_right) {
            if (out_right_edge != nullptr) *out_right_edge = right;
            if (out_hit_right != nullptr) *out_hit_right = hit_right;
            return c;
        }
    }
    return -1;
}

/// 拖选过程中若指针略微滑入缝隙/边缘，解析到最近的合法数据行与列，保证框选手感顺滑
bool list_hit_cell_clamped(alg_widget self, ListViewState& state, float local_x, float local_y,
                           int32_t& out_d, int32_t& out_c) {
    if (algui_list_view_cell_at(self, local_x, local_y, &out_d, &out_c) == 1) return true;
    list_refresh_visible(self, state);
    const int32_t vis = list_visible_count(state);
    if (vis <= 0 || state.columns <= 0) return false;
    const alg_rect body = alg_widget_get_bounds(self);
    int32_t d = list_display_at(self, state, body, local_x, local_y);
    if (d < 0) {
        const float top_local = list_body_top(self, body) - body.y;
        d = (local_y < top_local) ? 0 : (vis - 1);
    }
    if (list_kind_at(state, d) != 0) {
        if (d + 1 < vis && list_kind_at(state, d + 1) == 0) ++d;
        else if (d - 1 >= 0 && list_kind_at(state, d - 1) == 0) --d;
        else return false;
    }
    const float pad = style_num(self, ALGUI_STYLE_LIST_CELL_PAD, 12.0f);
    const alg_rect content = list_content_rect(self, state, body);
    std::vector<alg_rect> cols;
    list_column_geometry(state, content, pad, cols);
    if (cols.empty()) return false;
    const float wx = local_x + body.x;
    const int32_t fc = list_eff_frozen_cols(state);
    const float frozen_right = list_frozen_right_x(state, cols, content);
    int32_t best_c = 0;
    if (fc > 0 && wx < frozen_right) {
        best_c = fc - 1;
        for (int32_t c = 0; c < fc; ++c) {
            if (wx <= cols[static_cast<size_t>(c)].x + cols[static_cast<size_t>(c)].w) {
                best_c = c;
                break;
            }
        }
    } else {
        const float content_x = wx + state.vp.x;
        best_c = static_cast<int32_t>(cols.size()) - 1;
        for (int32_t c = fc; c < static_cast<int32_t>(cols.size()); ++c) {
            if (content_x <= cols[static_cast<size_t>(c)].x + cols[static_cast<size_t>(c)].w) {
                best_c = c;
                break;
            }
        }
    }
    out_d = d;
    out_c = best_c;
    return true;
}

void list_update_cell_tip(alg_widget self, ListViewState& state, float local_x, float local_y) {
    if (state.cell_tip == 0) return;
    if (state.view_mode != ALG_LIST_VIEW_REPORT || state.edit_active != 0 ||
        state.cell_dragging != 0 || state.resize_col >= 0 || state.vp.dragging != 0) {
        list_hide_cell_tip(state);
        return;
    }
    int32_t d = -1;
    int32_t c = -1;
    if (algui_list_view_cell_at(self, local_x, local_y, &d, &c) != 1) {
        list_hide_cell_tip(state);
        return;
    }
    if (d == state.tip_hover_row && c == state.tip_hover_col) return;
    state.tip_hover_row = d;
    state.tip_hover_col = c;
    const int32_t id = list_id_at(state, d);
    if (id < 0) {
        list_hide_cell_tip(state);
        return;
    }
    std::string text;
    list_cell_string(state, id, c, text);
    if (text.empty()) {
        algui_cell_tip_hide(state.cell_tip);
        return;
    }
    alg_rect cr{};
    if (algui_list_view_cell_rect(self, d, c, &cr) != 1) {
        algui_cell_tip_hide(state.cell_tip);
        return;
    }
    const alg_rect body = alg_widget_get_bounds(self);
    const alg_rect content = list_content_rect(self, state, body);
    const float pad = style_num(self, ALGUI_STYLE_LIST_CELL_PAD, 12.0f);
    const int32_t fc = list_eff_frozen_cols(state);
    if (fc > 0 && c >= fc) {
        std::vector<alg_rect> cols;
        list_column_geometry(state, content, pad, cols);
        const float frozen_right = list_frozen_right_x(state, cols, content);
        if (cr.x < frozen_right) {
            const float cut = frozen_right - cr.x;
            cr.x = frozen_right;
            cr.w = std::max(0.0f, cr.w - cut);
        }
    }
    // 格子实际绘制文字宽度扣除了一个 pad
    cr.w = std::max(0.0f, cr.w - pad);
    if (cr.w <= 2.0f) {
        algui_cell_tip_hide(state.cell_tip);
        return;
    }
    algui_cell_tip_show_if_overflow(state.cell_tip, self, &cr, text.c_str(), 4.0f);
}

int32_t list_activate(alg_widget self, ListViewState* state, const alg_widget_event_info* info) {
    // 双击单元格进入编辑。
    if (state->cell_mode != 0) {
        int32_t d = -1;
        int32_t c = -1;
        if (algui_list_view_cell_at(self, info->x, info->y, &d, &c) != 1) return 0;
        return list_begin_edit(self, *state, d, c) == 1 ? 1 : 0;
    }
    if (state->on_activate == nullptr) return 0;
    const alg_rect body = alg_widget_get_bounds(self);
    const int32_t d = list_display_at(self, *state, body, info->x, info->y);
    if (d < 0 || list_kind_at(*state, d) != 0) return 0;
    const int32_t id = list_id_at(*state, d);
    if (id < 0) return 0;
    state->on_activate(self, id, state->activate_user);
    return 1;
}

int32_t list_pointer_move(alg_widget self, ListViewState* state, const alg_widget_event_info* info) {
    if (state->vp.bar(true) || state->vp.bar(false)) alg_widget_invalidate(self);
    const alg_rect body = alg_widget_get_bounds(self);
    // 滚动条的悬停（放大 / AUTO 淡出计时）先维护：两根各查一次再"或"起来
    {
        list_sync_viewport(self, *state, body);
        const bool on_v = state->vp.needs_v() &&
                          state->vp.in_bar_zone(true, list_bar_rect(self, *state, body, true),
                                                info->x, info->y);
        const bool on_h = state->vp.needs_h() &&
                          state->vp.in_bar_zone(false, list_bar_rect(self, *state, body, false),
                                                info->x, info->y);
        if (state->vp.set_hot(on_v || on_h)) {
            alg_widget_request_frame(self, 8.0f);   // 放大/淡出是动画：要帧
            alg_widget_invalidate(self);
        }
    }
    if (state->vp.dragging) {
        state->vp.drag_to(state->vp.dragging == 1,
                          list_bar_rect(self, *state, body, state->vp.dragging == 1),
                          state->vp.dragging == 1 ? info->y : info->x);
        alg_widget_invalidate(self);
        return 1;
    }
    // 根据移动距离选择水平或竖直填充方向。
    if (state->fill_dragging != 0 && state->cell_mode != 0 &&
        state->view_mode == ALG_LIST_VIEW_REPORT) {
        int32_t hr = -1;
        int32_t hc = -1;
        if (list_hit_cell_clamped(self, *state, info->x, info->y, hr, hc)) {
            const CellRange& s = state->fill_src;
            const int32_t dy = hr > s.r1 ? (hr - s.r1) : (hr < s.r0 ? (s.r0 - hr) : 0);
            const int32_t dx = hc > s.c1 ? (hc - s.c1) : (hc < s.c0 ? (s.c0 - hc) : 0);
            CellRange next = s;
            if (dy >= dx && dy > 0) {
                if (hr > s.r1) next.r1 = hr;
                else if (hr < s.r0) next.r0 = hr;
            } else if (dx > 0) {
                if (hc > s.c1) next.c1 = hc;
                else if (hc < s.c0) next.c0 = hc;
            }
            if (next.r0 != state->fill_dst.r0 || next.c0 != state->fill_dst.c0 ||
                next.r1 != state->fill_dst.r1 || next.c1 != state->fill_dst.c1) {
                state->fill_dst = next;
                alg_widget_invalidate(self);
            }
        }
        return 1;
    }
    // 矩形多格框选拖拽（仅单元格模式 + REPORT 视图）
    if (state->cell_dragging != 0 && state->cell_mode != 0 &&
        state->view_mode == ALG_LIST_VIEW_REPORT && !state->cell_ranges.empty()) {
        int32_t hr = -1;
        int32_t hc = -1;
        if (list_hit_cell_clamped(self, *state, info->x, info->y, hr, hc)) {
            const int32_t ar = state->cell_anchor_row >= 0 ? state->cell_anchor_row : hr;
            const int32_t ac = state->cell_anchor_col >= 0 ? state->cell_anchor_col : hc;
            CellRange& cur_rg = state->cell_ranges.back();
            const CellRange next_rg{std::min(ar, hr), std::min(ac, hc),
                                    std::max(ar, hr), std::max(ac, hc)};
            if (cur_rg.r0 != next_rg.r0 || cur_rg.c0 != next_rg.c0 ||
                cur_rg.r1 != next_rg.r1 || cur_rg.c1 != next_rg.c1 ||
                state->sel_display != hr || state->sel_col != hc) {
                cur_rg = next_rg;
                const bool active_changed =
                    (state->sel_display != hr || state->sel_col != hc);
                state->sel_display = hr;
                state->sel_col = hc;
                state->lead_display = hr;
                const int32_t hid = list_id_at(*state, hr);
                if (hid >= 0) {
                    state->lead = hid;
                    state->selected = hid;
                }
                alg_widget_invalidate(self);
                if (active_changed && state->on_cell_select != nullptr) {
                    state->on_cell_select(self, hr, hc, state->cell_select_user);
                }
            }
        }
        return 1;
    }
    // 拖列宽：实时改宽度并夹到下限（表头交互之一）
    if (state->resize_col >= 0 && state->resize_col < static_cast<int32_t>(state->widths.size())) {
        // 移动至少 3 像素后开始拖动，避免将点击误判为调整列宽。
        if (state->resize_moved == 0) {
            if (std::fabs(info->x - state->resize_x0) < 3.0f) return 1;
            state->resize_moved = 1;
            // 弹性列（width <= 0）在这一刻转成固定宽，基准是它的当前有效宽度
            state->widths[static_cast<size_t>(state->resize_col)] = state->resize_w0;
        }
        const float min_w = list_col_min_w(*state, state->resize_col);
        float w = state->resize_w0 + (info->x - state->resize_x0);
        if (w < min_w) w = min_w;
        state->widths[static_cast<size_t>(state->resize_col)] = w;
        // 提示线跟随当前边界。
        state->edge_col = state->resize_col;
        state->edge_x = state->resize_edge0 + (w - state->resize_w0);
        alg_widget_invalidate(self);
        return 1;
    }
    // 表头边界高亮：命中区只有几像素，不给反馈谁也发现不了列宽能拖
    const float edge_header_h = list_header_height(self);
    if (edge_header_h > 0.0f && info->y < edge_header_h) {
        float right_edge = 0.0f;
        float hit_right = 0.0f;
        const int32_t col =
            list_header_col_at(self, *state, body, info->x, &right_edge, &hit_right);
        const float rz_hit = list_resize_hit(self);
        const bool on_edge = col >= 0 && info->x >= right_edge - rz_hit &&
                             info->x <= hit_right + rz_hit;
        const int32_t want =
            (on_edge && (list_col_flags(*state, col) & ALG_LIST_COL_RESIZABLE) != 0) ? col : -1;
        if (want != state->edge_col) {
            state->edge_col = want;
            state->edge_x = on_edge ? right_edge : 0.0f;
            alg_widget_invalidate(self);
        }
        if (on_edge) return 1;      // 停在边界上：不改悬停行高亮
    } else if (state->edge_col != -1) {
        state->edge_col = -1;
        alg_widget_invalidate(self);
    }

    const int32_t d = list_display_at(self, *state, body, info->x, info->y);
    if (d != state->hover) {
        state->hover = d;
        alg_widget_invalidate(self);
    }
    list_update_cell_tip(self, *state, info->x, info->y);
    return 1;
}

int32_t list_pointer_leave(alg_widget self, ListViewState* state, const alg_widget_event_info*) {
    list_hide_cell_tip(*state);
    // 指针跑出窗口时收不到 PointerUp：按住的箭头必须在这里松掉，否则会一直滚
    state->vp.release_bar_press();
    if (state->vp.set_hot(false)) {
        alg_widget_request_frame(self, 8.0f);
        alg_widget_invalidate(self);
    }
    if (state->hover != -1) {
        state->hover = -1;
        alg_widget_invalidate(self);
    }
    return 0;
}

int32_t list_tick(alg_widget self, ListViewState* state, const alg_widget_event_info* info) {
    const bool moved = state->motion.tick(state->vp, info->delta);
    if (!state->vp.tick(info->delta) && !moved) return 0;
    if (state->vp.arrow_dir != 0) {
        const alg_rect body = alg_widget_get_bounds(self);
        list_clamp(self, *state, body);      // 滚动后修正位置。
    }
    alg_widget_invalidate(self);
    return 1;
}

int32_t list_cursor(alg_widget self, ListViewState* state, const alg_widget_event_info* info) {
    const alg_rect body = alg_widget_get_bounds(self);
    // 选区右下角自动填充柄：十字准星光标
    {
        alg_rect fh_rc{};
        if (list_fill_handle_rect(self, *state, fh_rc)) {
            const float wx = info->x + body.x;
            const float wy = info->y + body.y;
            if (wx >= fh_rc.x - 3.0f && wx <= fh_rc.x + fh_rc.w + 3.0f &&
                wy >= fh_rc.y - 3.0f && wy <= fh_rc.y + fh_rc.h + 3.0f) {
                return ALG_CURSOR_CROSS;
            }
        }
    }
    const float header_h = list_header_height(self);
    if (header_h > 0.0f && info->y < header_h) {
        float right_edge = 0.0f;
        float hit_right = 0.0f;
        const int32_t col =
            list_header_col_at(self, *state, body, info->x, &right_edge, &hit_right);
        const float rz_hit = list_resize_hit(self);
        if (col >= 0 && (list_col_flags(*state, col) & ALG_LIST_COL_RESIZABLE) != 0 &&
            info->x >= right_edge - rz_hit && info->x <= hit_right + rz_hit) {
            return ALG_CURSOR_SIZE_WE;
        }
    }
    list_clamp(self, *state, body);
    list_sync_viewport(self, *state, body);
    if (state->vp.needs_v() &&
        state->vp.in_bar_zone(true, list_bar_rect(self, *state, body, true), info->x, info->y)) {
        return ALG_CURSOR_HAND;
    }
    if (state->vp.needs_h() &&
        state->vp.in_bar_zone(false, list_bar_rect(self, *state, body, false), info->x, info->y)) {
        return ALG_CURSOR_HAND;
    }
    return -1;
}

int32_t list_pointer_down(alg_widget self, ListViewState* state, const alg_widget_event_info* info) {
    list_hide_cell_tip(*state);
    const alg_rect body = alg_widget_get_bounds(self);
    // 两条滚动条重叠时优先命中横向滚动条。
    {
        list_sync_viewport(self, *state, body);
        alg_rect thumb{};
        if (state->vp.needs_h()) {
            const int32_t hit = state->vp.hit_bar(false, list_bar_rect(self, *state, body, false),
                                                  info->x, info->y, &thumb);
            if (hit == algui::extras::kVpHitThumb) {
                state->vp.begin_drag(2, info->x);
                return 1;
            }
            if (hit == algui::extras::kVpHitTrack) {
                state->vp.press_track(false, info->x > thumb.x ? 1 : -1);
                alg_widget_invalidate(self);
                return 1;
            }
            if (hit == algui::extras::kVpHitArrowBack || hit == algui::extras::kVpHitArrowFwd) {
                state->vp.press_arrow(false, hit == algui::extras::kVpHitArrowFwd ? 1 : -1);
                state->vp.set_hot(true);
                alg_widget_request_frame(self, 8.0f);
                alg_widget_invalidate(self);
                return 1;
            }
        }
        if (state->vp.needs_v()) {
            const int32_t hit = state->vp.hit_bar(true, list_bar_rect(self, *state, body, true),
                                                 info->x, info->y, &thumb);
            if (hit == algui::extras::kVpHitThumb) {
                state->vp.begin_drag(1, info->y);
                return 1;
            }
            if (hit == algui::extras::kVpHitTrack) {
                state->vp.press_track(true, info->y > thumb.y ? 1 : -1);
                alg_widget_invalidate(self);
                return 1;
            }
            if (hit == algui::extras::kVpHitArrowBack || hit == algui::extras::kVpHitArrowFwd) {
                state->vp.press_arrow(true, hit == algui::extras::kVpHitArrowFwd ? 1 : -1);
                state->vp.set_hot(true);
                alg_widget_request_frame(self, 8.0f);
                alg_widget_invalidate(self);
                return 1;
            }
        }
    }
    // 选区右下角自动填充柄命中（先于普通单元格点击）
    if (state->cell_mode != 0 && state->fill_handle != 0 &&
        state->view_mode == ALG_LIST_VIEW_REPORT) {
        alg_rect fh_rc{};
        if (list_fill_handle_rect(self, *state, fh_rc)) {
            const float wx = info->x + body.x;
            const float wy = info->y + body.y;
            if (wx >= fh_rc.x - 3.0f && wx <= fh_rc.x + fh_rc.w + 3.0f &&
                wy >= fh_rc.y - 3.0f && wy <= fh_rc.y + fh_rc.h + 3.0f) {
                if (state->edit_active && !list_commit_edit(self, *state)) return 1;
                CellRange src{};
                if (!state->cell_ranges.empty()) {
                    src = state->cell_ranges.back();
                } else {
                    src = CellRange{state->sel_display, state->sel_col,
                                    state->sel_display, state->sel_col};
                }
                state->fill_dragging = 1;
                state->fill_src = src;
                state->fill_dst = src;
                alg_widget_invalidate(self);
                return 1;
            }
        }
    }
    // 表头右侧边界用于调整列宽，其他区域用于排序。
    const float header_h = list_header_height(self);
    if (header_h > 0.0f && info->y < header_h) {
        if (state->edit_active && !list_commit_edit(self, *state)) return 1;
        float right_edge = 0.0f;
        float hit_right = 0.0f;
        const int32_t col =
            list_header_col_at(self, *state, body, info->x, &right_edge, &hit_right);
        if (col >= 0) {
            const int32_t flags = list_col_flags(*state, col);
            const float rz_hit = list_resize_hit(self);
            const bool on_edge =
                info->x >= right_edge - rz_hit && info->x <= hit_right + rz_hit;
            if (on_edge && (flags & ALG_LIST_COL_RESIZABLE) != 0 &&
                col < static_cast<int32_t>(state->widths.size())) {
                float base = 0.0f;
                std::vector<alg_rect> gc;
                list_column_geometry(*state, list_content_rect(self, *state, body),
                                     style_num(self, ALGUI_STYLE_LIST_CELL_PAD, 12.0f), gc);
                if (col < static_cast<int32_t>(gc.size())) {
                    base = gc[static_cast<size_t>(col)].w;
                }
                if (base <= 0.0f) return 1;
                state->resize_col = col;
                state->resize_x0 = info->x;
                state->resize_w0 = base;
                state->resize_edge0 = right_edge;      // 提示线跟随边界。
                state->resize_moved = 0;
                return 1;
            }
            if ((flags & ALG_LIST_COL_SORTABLE) != 0 &&
                style_num(self, ALGUI_STYLE_LIST_SORTABLE, 1.0f) > 0.5f) {
                state->sort_asc = (state->sort_col == col) ? (state->sort_asc ? 0 : 1) : 1;
                state->sort_col = col;
                list_apply_sort(self, *state);   // 只重排 order，不动数据
                alg_widget_invalidate(self);
                return 1;
            }
        }
        return 1;   // 表头空白处：吃掉点击，不误选行
    }
    // 点行：先看是不是点在复选框列的小方框上（那是"切换勾选"，不是"选中行"）
    const int32_t d = list_display_at(self, *state, body, info->x, info->y);
    // 点击分组按钮切换折叠状态，其他区域执行行操作。
    if (d >= 0 && list_kind_at(*state, d) == 1) {
        const int32_t g = list_group_at(*state, d);
        bool on_glyph = false;
        alg_rect row{};
        if (algui_list_view_row_rect(self, d, &row) == 1) {
            const alg_rect glyph = list_group_glyph_cell(self, row);
            // 指针位置相对控件，需加上原点才能与窗口坐标下的行矩形比较。
            const float wx = info->x + body.x;
            const float wy = info->y + body.y;
            on_glyph = wx >= glyph.x && wx <= glyph.x + glyph.w && wy >= glyph.y &&
                       wy <= glyph.y + glyph.h;
        }
        if ((on_glyph || state->group_full_toggle != 0) && g >= 0 &&
            g < static_cast<int32_t>(state->group_open.size())) {
            state->visible_rows = -1;
            state->group_open[static_cast<size_t>(g)] =
                state->group_open[static_cast<size_t>(g)] ? 0 : 1;
            list_clamp(self, *state, body);
            list_sync_active_editor(self, *state);
            alg_widget_invalidate(self);
            return 1;
        }
        // 整行 = 选分类行当"当前行"：分类不是数据 ⇒ 条目选中清掉（单一 SELITEM 语义）
        if (state->edit_active && !list_commit_edit(self, *state)) return 1;
        if (state->lead_display != d) {
            list_lead_group_row(*state, d);
            alg_widget_invalidate(self);
        }
        return 1;
    }
    if (state->edit_active && !list_commit_edit(self, *state)) return 1;
    const int32_t id = list_id_at(*state, d);
    if (id >= 0) {
        const float cell_pad = style_num(self, ALGUI_STYLE_LIST_CELL_PAD, 12.0f);
        const float row_h = list_row_height(self);
        const alg_rect content = list_content_rect(self, *state, body);
        std::vector<alg_rect> cols;
        list_column_geometry(*state, content, cell_pad, cols);
        const int32_t fc = list_eff_frozen_cols(*state);
        const float frozen_right_local =
            fc > 0 ? (list_frozen_right_x(*state, cols, content) - body.x) : -1e9f;
        for (int32_t c = 0; c < state->columns && c < static_cast<int32_t>(cols.size()); ++c) {
            if (list_col_kind(*state, c) != ALG_LIST_CELL_CHECKBOX) continue;
            if (list_col_readonly(*state, c)) continue;
            if (state->model.cell_editable != nullptr &&
                state->model.cell_editable(state->model.user, id, c) == 0) {
                continue;
            }
            const float sx = list_col_screen_x(*state, cols, c);
            const alg_rect cell{sx, 0.0f, cols[static_cast<size_t>(c)].w - cell_pad, row_h};
            alg_rect box{};
            list_check_box_rect(cell, row_h, box);
            const float lx = box.x - body.x;      // 命中判定用局部坐标
            if (c >= fc && fc > 0 && info->x < frozen_right_local) continue;
            if (info->x >= lx - 4.0f && info->x <= lx + box.w + 4.0f) {
                if (state->model.set_checked != nullptr) {
                    const bool on = state->model.is_checked != nullptr &&
                                    state->model.is_checked(state->model.user, id) != 0;
                    state->model.set_checked(state->model.user, id, on ? 0 : 1);
                } else if (id >= 0) {
                    if (static_cast<size_t>(id) >= state->simple_checked.size()) {
                        state->simple_checked.resize(static_cast<size_t>(id) + 1, 0);
                    }
                    state->simple_checked[static_cast<size_t>(id)] =
                        state->simple_checked[static_cast<size_t>(id)] ? 0 : 1;
                }
                algui_list_view_notify(self, id, 1);   // 调用方已更新数据，仅刷新受影响行。
                return 1;
            }
        }
    }
    // 单元格模式（默认关）：支持单击 1x1、Shift+点击矩形扩选、Ctrl+点击追加多选区、鼠标框选拖拽
    if (state->cell_mode != 0 && id >= 0) {
        int32_t cell_row = -1;
        int32_t cell_col = -1;
        if (algui_list_view_cell_at(self, info->x, info->y, &cell_row, &cell_col) == 1) {
            if (state->view_mode == ALG_LIST_VIEW_REPORT && info->shift != 0 &&
                state->cell_anchor_row >= 0 && state->cell_anchor_col >= 0) {
                algui_list_view_select_cell_range(self, state->cell_anchor_row,
                                                  state->cell_anchor_col,
                                                  cell_row, cell_col, 0);
                state->cell_dragging = 1;
            } else if (state->view_mode == ALG_LIST_VIEW_REPORT && info->ctrl != 0) {
                algui_list_view_select_cell_range(self, cell_row, cell_col,
                                                  cell_row, cell_col, 1);
                state->cell_dragging = 2;
            } else {
                algui_list_view_select_cell(self, cell_row, cell_col);
                if (state->view_mode == ALG_LIST_VIEW_REPORT) {
                    state->cell_dragging = 1;
                }
            }
        } else {
            // 清除单元格选择，继续处理行选择。
            algui_list_view_select_cell(self, -1, -1);
        }
    }
    state->lead_display = d;
    list_click_row(self, *state, id, info->shift != 0, info->ctrl != 0);
    return 1;
}

int32_t list_pointer_up(alg_widget self, ListViewState* state, const alg_widget_event_info*) {
    state->vp.release_bar_press();      // 按住箭头到这里结束（重复滚动停）
    if (state->vp.dragging) {
        state->vp.dragging = 0;
        return 1;
    }
    if (state->fill_dragging != 0) {
        const CellRange src = state->fill_src;
        const CellRange dst = state->fill_dst;
        state->fill_dragging = 0;
        list_auto_fill_impl(self, *state, src, dst);
        alg_widget_invalidate(self);
        return 1;
    }
    if (state->cell_dragging != 0) {
        state->cell_dragging = 0;
        return 1;
    }
    if (state->resize_col >= 0) {
        state->resize_col = -1;
        state->resize_moved = 0;
        return 1;
    }
    return 0;
}

int32_t list_scroll_input(alg_widget self, ListViewState* state, int32_t event,
                          const alg_widget_event_info* info) {
    list_hide_cell_tip(*state);
    const alg_rect body = alg_widget_get_bounds(self);
    list_clamp(self, *state, body);                    // 先夹一次（顺带把内容高度算出来）
    list_sync_viewport(self, *state, body);
    if (event == ALG_WE_PAN_UPDATE) return state->motion.update(self, state->vp, *info);
    state->vp.poke();                                  // AUTO：滚一下就让它露出来
    // Shift 切换为水平滚动，Alt 将步长放大五倍。
    const bool horizontal = info->shift != 0 && state->vp.needs_h();
    if ((horizontal ? state->vp.max_x() : state->vp.max_y()) <= 0.0f) return 0;
    const float step = style_num(self, ALGUI_STYLE_SCROLL_STEP, 48.0f);
    const float before_x = state->vp.x;
    const float before_y = state->vp.y;
    state->vp.wheel(algui::extras::wheel_delta(info->delta, info->alt, info->ctrl), step, horizontal);
    if (state->vp.x == before_x && state->vp.y == before_y) return 0;   // 到头了就不吞事件
    alg_widget_request_frame(self, 8.0f);      // AUTO 模式下要让滚动条重新露出来
    alg_widget_invalidate(self);
    return 1;
}

int32_t list_key(alg_widget self, ListViewState* state, const alg_widget_event_info* info) {
    list_refresh_visible(self, *state);
    const int32_t vis = list_visible_count(*state);
    if (vis <= 0) return 0;
    const int32_t last = vis - 1;
    int32_t display = list_display_of_id(*state, state->lead);
    // Group headers have no model id. Resolve data rows after every reorder.
    const int32_t cur = state->lead < 0 && list_kind_at(*state, state->lead_display) == 1
                            ? state->lead_display : display;
    // 单元格模式剪贴板与撤销快捷键：Ctrl+C / Ctrl+X / Ctrl+V / Ctrl+Z / Ctrl+Y / Ctrl+Shift+Z
    if (state->cell_mode != 0 && info->ctrl != 0 && info->alt == 0) {
        const int32_t norm_key = alg_accel_normalize_key_code(info->key_code);
        if (info->shift == 0) {
            if (norm_key == 'C') {
                algui_list_view_copy_cells(self);
                return 1;
            }
            if (norm_key == 'X') {
                algui_list_view_cut_cells(self);
                return 1;
            }
            if (norm_key == 'V') {
                algui_list_view_paste_cells(self);
                return 1;
            }
            if (norm_key == 'Z') {
                algui_list_view_undo(self);
                return 1;
            }
            if (norm_key == 'Y') {
                algui_list_view_redo(self);
                return 1;
            }
        } else if (norm_key == 'Z') {
            algui_list_view_redo(self);
            return 1;
        }
    }
    // Tab / Shift+Tab 单元格游走（多格选区内循环；单格跨行换行并跳过分组头）
    if (info->key == ALG_KEY_TAB && state->cell_mode != 0 && !list_is_grid_mode(*state)) {
        int32_t next_d = -1;
        int32_t next_c = -1;
        bool in_range = false;
        if (list_step_tab_cell(self, *state, info->shift != 0, /*editable_only=*/false,
                               next_d, next_c, in_range)) {
            if (in_range) {
                const bool changed =
                    (state->sel_display != next_d || state->sel_col != next_c);
                state->sel_display = next_d;
                state->sel_col = next_c;
                state->lead_display = next_d;
                const int32_t tid = list_id_at(*state, next_d);
                if (tid >= 0) {
                    state->lead = tid;
                    state->selected = tid;
                }
                alg_widget_invalidate(self);
                if (changed && state->on_cell_select != nullptr) {
                    state->on_cell_select(self, next_d, next_c, state->cell_select_user);
                }
            } else {
                list_select_display(self, *state, next_d);
                state->lead_display = next_d;
                algui_list_view_select_cell(self, next_d, next_c);
            }
            algui_list_view_scroll_to_column(self, next_c);
            list_scroll_to_row(self, *state, next_d);
            return 1;
        }
        return 0;
    }
    if (info->key == ALG_KEY_SPACE) {
        if (state->lead < 0) return 0;
        if (state->sel_mode == ALG_LIST_SEL_SINGLE) return 0;   // 单选模式空格没有意义
        list_sel_set(*state, state->lead, !list_sel_test(*state, state->lead));
        alg_widget_invalidate(self);
        if (state->on_select != nullptr) state->on_select(self, state->lead, state->select_user);
        return 1;
    }
    if (info->key == ALG_KEY_ENTER) {
        // 回车时编辑当前单元格或激活普通条目。
        if (state->cell_mode != 0 && state->sel_display >= 0 && state->sel_col >= 0) {
            return list_begin_edit(self, *state, state->sel_display, state->sel_col) == 1
                       ? 1 : 0;
        }
        if (state->on_activate != nullptr && state->lead >= 0 && state->lead < state->rows) {
            state->on_activate(self, state->lead, state->activate_user);
            return 1;
        }
        return 0;
    }
    if (info->key == ALG_KEY_DOWN || info->key == ALG_KEY_UP) {
        const int32_t dir = (info->key == ALG_KEY_DOWN) ? 1 : -1;
        if (list_is_grid_mode(*state)) {
            const ListGridLayout grid(self, *state, list_grid_avail_w(self, *state));
            display = grid.adjacent_row(cur, dir);
        } else if (dir > 0) {
            const int32_t from = cur;
            display = from < 0 ? 0 : (from + 1 > last ? last : from + 1);
        } else {
            const int32_t from = cur < 0 ? 1 : cur;
            display = from <= 0 ? 0 : from - 1;
        }
    } else if (info->key == ALG_KEY_HOME) {
        display = 0;
    } else if (info->key == ALG_KEY_END) {
        display = last;
    } else if (info->key == ALG_KEY_LEFT || info->key == ALG_KEY_RIGHT) {
        const bool on_group = cur >= 0 && cur < vis && list_kind_at(*state, cur) == 1;
        if (on_group) {
            const int32_t g = list_group_at(*state, cur);
            const bool has_g = g >= 0 && g < static_cast<int32_t>(state->group_open.size());
            const bool open = has_g && state->group_open[static_cast<size_t>(g)] != 0;
            const bool want = (info->key == ALG_KEY_RIGHT);   // true = 展开方向
            if (has_g && want != open) {
                state->visible_rows = -1;
                state->group_open[static_cast<size_t>(g)] = want ? 1 : 0;
                list_clamp(self, *state, alg_widget_get_bounds(self));
                alg_widget_invalidate(self);
                return 1;
            }
            // → 且已展开 ⇒ 走到第一个子行（分类头后面紧跟的就是本组的数据行）
            if (want && cur + 1 <= last && list_kind_at(*state, cur + 1) == 0) {
                list_select_display(self, *state, cur + 1);
                state->lead_display = cur + 1;
                list_scroll_to_row(self, *state, cur + 1);
            }
            return 1;      // ← 且已折叠 ⇒ 不动；空组 ⇒ 不动
        }
        if (list_is_grid_mode(*state)) {
            // 左右键只在当前行内移动，不换行。
            const ListGridLayout grid(self, *state, list_grid_avail_w(self, *state));
            const int32_t cand = cur + (info->key == ALG_KEY_RIGHT ? 1 : -1);
            if (cur >= 0 && cur < grid.count && cand >= 0 && cand < grid.count &&
                list_kind_at(*state, cand) == 0 &&
                std::fabs(grid.at(cand).rect.y - grid.at(cur).rect.y) < 1.0f) {
                display = cand;
            } else {
                return 1;
            }
        } else {
            if (state->cell_mode != 0 && state->columns > 0) {
                // 单元格模式下的 ←→：只动列、不动行（Shift+←→ 扩展矩形选区）
                const int32_t from = state->sel_col >= 0 ? state->sel_col : 0;
                const int32_t to = info->key == ALG_KEY_LEFT
                                       ? (from - 1 < 0 ? from : from - 1)
                                       : (from + 1 > state->columns - 1 ? from : from + 1);
                const int32_t row = state->sel_display >= 0
                                        ? (state->sel_display > last ? last : state->sel_display)
                                        : display;
                if (row < 0) return 0;
                if (info->shift != 0 && state->view_mode == ALG_LIST_VIEW_REPORT) {
                    const int32_t ar = state->cell_anchor_row >= 0 ? state->cell_anchor_row : row;
                    const int32_t ac = state->cell_anchor_col >= 0 ? state->cell_anchor_col : from;
                    algui_list_view_select_cell_range(self, ar, ac, row, to, 0);
                } else {
                    algui_list_view_select_cell(self, row, to);
                }
                algui_list_view_scroll_to_column(self, to);
                list_scroll_to_row(self, *state, row);
                return 1;
            }
            // 数据行按左键跳到父分组，右键不移动。
            if (info->key == ALG_KEY_LEFT) {
                const int32_t g = list_group_at(*state, cur);
                const int32_t hd = list_header_display_of_group(*state, g);
                if (hd >= 0) {
                    list_lead_group_row(*state, hd);
                    list_scroll_to_row(self, *state, hd);
                    alg_widget_invalidate(self);
                }
            }
            return 1;
        }
    } else {
        return 0;
    }
    if (list_kind_at(*state, display) == 1) {
        list_lead_group_row(*state, display);
        list_scroll_to_row(self, *state, display);
        alg_widget_invalidate(self);
        return 1;
    }
    const int32_t id = list_id_at(*state, display);
    if (id < 0) return 0;    // 落在分组头上：分组头不可选，当作没处理（交给别的键）
    if (info->shift != 0 && state->sel_mode == ALG_LIST_SEL_EXTENDED && state->anchor >= 0) {
        list_sel_range(*state, state->anchor, id, /*add=*/false);
        alg_widget_invalidate(self);
        if (state->on_select != nullptr) state->on_select(self, id, state->select_user);
    } else {
        list_select_display(self, *state, display);
    }
    state->lead_display = display;      // 落在数据行上：当前可见行也记下来（← 要按它跳父）
    if (state->cell_mode != 0) {
        if (state->sel_col >= state->columns) state->sel_col = state->columns - 1;
        if (state->sel_col >= 0) {
            if (info->shift != 0 && state->view_mode == ALG_LIST_VIEW_REPORT) {
                const int32_t ar = state->cell_anchor_row >= 0
                                       ? state->cell_anchor_row
                                       : (state->sel_display >= 0 ? state->sel_display : display);
                const int32_t ac = state->cell_anchor_col >= 0 ? state->cell_anchor_col
                                                               : state->sel_col;
                algui_list_view_select_cell_range(self, ar, ac, display, state->sel_col, 0);
            } else {
                state->sel_display = display;
                list_sync_single_cell_range(*state, display, state->sel_col);
                alg_widget_invalidate(self);
                if (state->on_cell_select != nullptr) {
                    state->on_cell_select(self, display, state->sel_col, state->cell_select_user);
                }
            }
            algui_list_view_scroll_to_column(self, state->sel_col);
        }
    }
    list_scroll_to_row(self, *state, display);
    return 1;
}

} // namespace

int32_t list_view_proc(alg_widget self, int32_t event, const alg_widget_event_info* info,
                       ListViewState* state) {
    if (event == ALG_WE_INIT) {
        list_init_choice_model(*state);
        return 1;
    }

    if (info) state->motion.observe(self, state->vp, event, *info);
    list_ensure_groups(self, *state);

    // Editor children own focus. When focus leaves the active editor, commit
    // before routing the next event, except during the initial focus transfer.
    if (state->edit_active != 0 && state->edit_entering == 0 &&
        alg_window_focused_widget(alg_widget_window(self)) != list_editing_widget(*state)) {
        if (!list_commit_edit(self, *state)) return 0;
    }

    switch (event) {
        case ALG_WE_FOCUS_IN:
            state->clipboard_synced = 1;
            return 0;

        case ALG_WE_FOCUS_OUT:
            state->cell_dragging = 0;
            state->fill_dragging = 0;
            list_hide_cell_tip(*state);
            // edit_entering 过滤因编辑器获得焦点而产生的 FocusOut。
            return 0;
        case ALG_WE_DOUBLE_CLICK: return list_activate(self, state, info);
        case ALG_WE_PAINT: return list_paint(self, state, info);
        case ALG_WE_POINTER_MOVE: return list_pointer_move(self, state, info);
        case ALG_WE_POINTER_LEAVE: return list_pointer_leave(self, state, info);
        case ALG_WE_TICK: return list_tick(self, state, info);
        case ALG_WE_CURSOR_QUERY: return list_cursor(self, state, info);
        case ALG_WE_POINTER_DOWN_RIGHT: {
            const alg_rect body = alg_widget_get_bounds(self);
            list_sync_viewport(self, *state, body);
            const int32_t d = list_display_at(self, *state, body, info->x, info->y);
            if (d >= 0 && list_kind_at(*state, d) == 0) {
                const int32_t id = list_id_at(*state, d);
                if (id >= 0) {
                    list_sel_only(*state, id);
                    state->lead = id;
                    state->selected = id;
                    state->anchor = id;
                    alg_widget_invalidate(self);
                }
            }
            if (state->on_context != nullptr) {
                state->on_context(self, info->x + body.x, info->y + body.y, state->context_user);
            }
            return 1;
        }
        case ALG_WE_POINTER_DOWN: return list_pointer_down(self, state, info);
        case ALG_WE_POINTER_UP: return list_pointer_up(self, state, info);
        case ALG_WE_PAN_UPDATE:
        case ALG_WE_WHEEL: return list_scroll_input(self, state, event, info);
        case ALG_WE_KEY_DOWN: return list_key(self, state, info);
        default:
            return 0;
    }
}

} // namespace algui::list_view
