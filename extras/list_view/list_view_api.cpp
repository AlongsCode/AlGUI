// 列表视图（algui.list_view）选择、分组、视图模式、多格选区、剪贴板与撤销公开 C 接口。
#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "list_view_state.h"
#include "../shared/extras_util.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

using namespace algui::list_view;

extern "C" {

// 选择模型。
void ALG_CALL algui_list_view_set_selection_mode(alg_widget widget, int32_t mode) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    state->sel_mode = (mode == ALG_LIST_SEL_MULTI || mode == ALG_LIST_SEL_EXTENDED)
                          ? mode
                          : ALG_LIST_SEL_SINGLE;
    if (state->sel_mode == ALG_LIST_SEL_SINGLE && state->sel_count > 1) {
        // 切回单选时仅保留当前行。
        const int32_t keep = state->lead;
        list_sel_clear(*state);
        if (keep >= 0) list_sel_set(*state, keep, true);
    }
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_list_view_selection_mode(alg_widget widget) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    return state != nullptr ? state->sel_mode : ALG_LIST_SEL_SINGLE;
}

int32_t ALG_CALL algui_list_view_selected_count(alg_widget widget) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return 0;
    list_refresh_rows(*state);
    list_sel_resize(*state);
    return state->sel_count;
}

int32_t ALG_CALL algui_list_view_is_selected(alg_widget widget, int32_t id) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return 0;
    return list_sel_test(*state, id) ? 1 : 0;
}

int32_t ALG_CALL algui_list_view_selected_at(alg_widget widget, int32_t nth) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr || nth < 0) return -1;
    list_refresh_visible(widget, *state);
    int32_t seen = 0;
    const int32_t visible = list_visible_count(*state);
    for (int32_t d = 0; d < visible; ++d) {
        const int32_t id = list_model_row_of_display(*state, d);
        if (id >= 0 && list_sel_test(*state, id)) {
            if (seen == nth) return id;
            ++seen;
        }
    }
    return -1;
}

void ALG_CALL algui_list_view_select_all(alg_widget widget) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    list_refresh_rows(*state);
    list_sel_resize(*state);
    for (uint64_t& w : state->sel_bits) w = ~0ull;   // 全选 O(n/64)
    state->sel_count = state->rows;
    // 末尾那些"越界的位"要清掉，否则计数会虚高
    for (int32_t id = state->rows; id < static_cast<int32_t>(state->sel_bits.size() * 64); ++id) {
        list_sel_set(*state, id, false);
    }
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_list_view_clear_selection(alg_widget widget) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    list_sel_clear(*state);
    state->lead = -1;
    state->selected = -1;
    state->anchor = -1;
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_list_view_toggle_selected(alg_widget widget, int32_t id) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    list_refresh_rows(*state);
    if (id < 0 || id >= state->rows) return;
    if (state->sel_mode == ALG_LIST_SEL_SINGLE) {
        list_sel_only(*state, id);
        state->anchor = id;
    } else {
        list_sel_set(*state, id, !list_sel_test(*state, id));
        state->lead = id;
        state->selected = id;
    }
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_list_view_selection_anchor(alg_widget widget) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    return state != nullptr ? state->anchor : -1;
}

// 分组。
int32_t ALG_CALL algui_list_view_add_group(alg_widget widget, const char* title_utf8) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return -1;
    state->group_titles.push_back(title_utf8 != nullptr ? title_utf8 : "");
    state->visible_rows = -1;
    state->group_open.push_back(1);          // 默认展开
    alg_widget_invalidate(widget);
    return static_cast<int32_t>(state->group_titles.size()) - 1;
}

void ALG_CALL algui_list_view_set_row_group(alg_widget widget, int32_t id, int32_t group) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    list_refresh_rows(*state);
    if (id < 0 || id >= state->rows) return;
    if (static_cast<int32_t>(state->row_group.size()) < state->rows) {
        state->row_group.resize(static_cast<size_t>(state->rows), -1);
    }
    state->visible_rows = -1;
    state->row_group[static_cast<size_t>(id)] = group;
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_list_view_set_row_depth(alg_widget widget, int32_t id, int32_t depth) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    list_refresh_rows(*state);
    if (id < 0 || id >= state->rows) return;
    if (static_cast<int32_t>(state->row_depth.size()) < state->rows) {
        state->row_depth.resize(static_cast<size_t>(state->rows), 0);
    }
    state->visible_rows = -1;
    state->row_depth[static_cast<size_t>(id)] = depth > 0 ? depth : 0;
    alg_widget_invalidate(widget);
}

float ALG_CALL algui_list_view_row_indent(alg_widget widget, int32_t display) {
    const auto* state = list_layout_state(widget);
    if (state == nullptr) return 0.0f;
    const ListViewState& s = *state;
    int32_t depth = 0;
    if (s.group_titles.empty()) {
        if (display < 0 || display >= s.rows) return 0.0f;
        const int32_t id = list_model_row_of_display(s, display);
        if (id >= 0 && id < static_cast<int32_t>(s.row_depth.size())) {
            depth = s.row_depth[static_cast<size_t>(id)];
        }
    } else {
        if (display < 0 || display >= static_cast<int32_t>(s.visible.size())) return 0.0f;
        depth = s.visible[static_cast<size_t>(display)].depth;
    }
    return depth > 0 ? static_cast<float>(depth) * style_num(widget, ALGUI_STYLE_LIST_INDENT, 18.0f)
                     : 0.0f;
}

int32_t ALG_CALL algui_list_view_lead_is_group(alg_widget widget) {
    const auto* state = list_layout_state(widget);
    if (state == nullptr) return 0;
    const ListViewState& s = *state;
    if (s.group_titles.empty() || s.lead_display < 0 ||
        s.lead_display >= static_cast<int32_t>(s.visible.size())) {
        return 0;
    }
    return s.visible[static_cast<size_t>(s.lead_display)].kind == 1 ? 1 : 0;
}

/// 拖动列宽时提示线的横坐标，相对控件原点。
int32_t ALG_CALL algui_list_view_resize_hint(alg_widget widget, float* out_x) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr || state->edge_col < 0) return 0;
    if (out_x != nullptr) *out_x = state->edge_x;
    return 1;
}

void ALG_CALL algui_list_view_set_group_expanded(alg_widget widget, int32_t group, int32_t on) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    if (group < 0 || group >= static_cast<int32_t>(state->group_titles.size())) return;
    state->visible_rows = -1;
    state->group_open[static_cast<size_t>(group)] = on ? 1 : 0;
    list_clamp(widget, *state, alg_widget_get_bounds(widget));
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_list_view_is_group_expanded(alg_widget widget, int32_t group) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr || group < 0 || group >= static_cast<int32_t>(state->group_open.size())) {
        return 0;
    }
    return state->group_open[static_cast<size_t>(group)] != 0 ? 1 : 0;
}

int32_t ALG_CALL algui_list_view_group_count(alg_widget widget) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    return state != nullptr ? static_cast<int32_t>(state->group_titles.size()) : 0;
}

int32_t ALG_CALL algui_list_view_visible_count(alg_widget widget) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return 0;
    list_refresh_visible(widget, *state);
    return list_visible_count(*state);
}

// 自定义绘制。
void ALG_CALL algui_list_view_on_draw_row(alg_widget widget, algui_list_draw_row_fn fn,
                                          void* user) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    state->draw_row = fn;
    state->draw_row_user = user;
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_list_view_on_draw_cell(alg_widget widget, algui_list_draw_cell_fn fn,
                                           void* user) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    state->draw_cell = fn;
    state->draw_cell_user = user;
    alg_widget_invalidate(widget);
}

// 视图模式。
void ALG_CALL algui_list_view_set_view_mode(alg_widget widget, int32_t mode) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    const int32_t clamped = (mode >= ALG_LIST_VIEW_REPORT && mode <= ALG_LIST_VIEW_TILE)
                                ? mode
                                : ALG_LIST_VIEW_REPORT;
    if (state->view_mode == clamped) return;
    if (state->edit_active && !list_commit_edit(widget, *state)) return;
    state->view_mode = clamped;
    state->hover = -1;
    state->motion.cancel();
    state->vp.x = 0.0f;
    const alg_rect body = alg_widget_get_bounds(widget);
    list_clamp(widget, *state, body);
    list_sync_viewport(widget, *state, body);
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_list_view_view_mode(alg_widget widget) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    return state != nullptr ? state->view_mode : ALG_LIST_VIEW_REPORT;
}

void ALG_CALL algui_list_view_set_row_icon(alg_widget widget, int32_t row, alg_image icon) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr || row < 0) return;
    if (static_cast<size_t>(row) >= state->row_icons.size()) {
        state->row_icons.resize(static_cast<size_t>(row) + 1u, 0);
    }
    state->row_icons[static_cast<size_t>(row)] = icon;
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_list_view_set_group_header_full_toggle(alg_widget widget, int32_t enable) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    state->group_full_toggle = enable ? 1 : 0;
}

// 网格增强公开 API
int32_t ALG_CALL algui_list_view_select_cell_range(alg_widget widget,
                                                   int32_t r0, int32_t c0,
                                                   int32_t r1, int32_t c1,
                                                   int32_t additive) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return 0;
    list_refresh_visible(widget, *state);
    const int32_t vis = list_visible_count(*state);
    if (vis <= 0 || state->columns <= 0) return 0;
    r0 = std::clamp(r0, 0, vis - 1);
    r1 = std::clamp(r1, 0, vis - 1);
    c0 = std::clamp(c0, 0, state->columns - 1);
    c1 = std::clamp(c1, 0, state->columns - 1);
    const CellRange nr{std::min(r0, r1), std::min(c0, c1), std::max(r0, r1), std::max(c0, c1)};
    if (additive == 0) {
        state->cell_ranges.assign(1u, nr);
    } else {
        state->cell_ranges.push_back(nr);
    }
    const bool active_changed = (state->sel_display != r1 || state->sel_col != c1);
    state->cell_anchor_row = r0;
    state->cell_anchor_col = c0;
    state->sel_display = r1;
    state->sel_col = c1;
    state->lead_display = r1;
    const int32_t id = list_id_at(*state, r1);
    if (id >= 0) {
        state->lead = id;
        state->selected = id;
    }
    alg_widget_invalidate(widget);
    if (active_changed && state->on_cell_select != nullptr) {
        state->on_cell_select(widget, r1, c1, state->cell_select_user);
    }
    return 1;
}

int32_t ALG_CALL algui_list_view_cell_range_count(alg_widget widget) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    return state != nullptr ? static_cast<int32_t>(state->cell_ranges.size()) : 0;
}

int32_t ALG_CALL algui_list_view_cell_range_at(alg_widget widget, int32_t index,
                                               algui_cell_range* out_range) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr || out_range == nullptr) return 0;
    if (index < 0 || index >= static_cast<int32_t>(state->cell_ranges.size())) return 0;
    const CellRange& rg = state->cell_ranges[static_cast<size_t>(index)];
    out_range->row_begin = rg.r0;
    out_range->col_begin = rg.c0;
    out_range->row_end = rg.r1;
    out_range->col_end = rg.c1;
    return 1;
}

int32_t ALG_CALL algui_list_view_is_cell_selected(alg_widget widget,
                                                  int32_t display, int32_t column) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr || state->cell_mode == 0) return 0;
    if (list_cell_in_ranges(*state, display, column)) return 1;
    return (state->sel_display == display && state->sel_col == column &&
            display >= 0 && column >= 0)
               ? 1
               : 0;
}

void ALG_CALL algui_list_view_clear_cell_ranges(alg_widget widget) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    if (state->cell_ranges.empty() && state->sel_display < 0 && state->sel_col < 0) return;
    state->cell_ranges.clear();
    state->sel_display = -1;
    state->sel_col = -1;
    state->cell_anchor_row = -1;
    state->cell_anchor_col = -1;
    state->cell_dragging = 0;
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_list_view_set_tab_enter_edit(alg_widget widget, int32_t on) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    state->tab_enter_edit = on != 0 ? 1 : 0;
}

int32_t ALG_CALL algui_list_view_tab_enter_edit(alg_widget widget) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    return state != nullptr ? state->tab_enter_edit : 0;
}

void ALG_CALL algui_list_view_on_cells_paste(alg_widget widget,
                                             algui_list_cells_paste_fn fn, void* user) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    state->on_cells_paste = fn;
    state->cells_paste_user = user;
}

int32_t ALG_CALL algui_list_view_export_tsv(alg_widget widget, char* buf, int32_t cap) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return 0;
    std::string tsv;
    if (list_export_tsv_string(widget, *state, tsv) <= 0) return 0;
    const int32_t len = static_cast<int32_t>(tsv.size());
    if (buf == nullptr || cap <= 0) return len;
    const int32_t copy_n = std::min(len, cap - 1);
    if (copy_n > 0) std::memcpy(buf, tsv.data(), static_cast<size_t>(copy_n));
    buf[copy_n] = '\0';
    return copy_n;
}

int32_t ALG_CALL algui_list_view_copy_cells(alg_widget widget) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return 0;
    std::string tsv;
    const int32_t cells = list_export_tsv_string(widget, *state, tsv);
    if (cells <= 0) return 0;
    state->clipboard_fallback = tsv;
    int32_t ok = 0;
    if (alg_window win = alg_widget_window(widget)) {
        ok = alg_clipboard_set_text(win, tsv.c_str());
    }
    state->clipboard_synced = ok != 0 ? 1 : 0;
    return cells;
}

int32_t ALG_CALL algui_list_view_cut_cells(alg_widget widget) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return 0;
    const int32_t copied = algui_list_view_copy_cells(widget);
    if (copied <= 0) return 0;
    CellRange rg{};
    if (!list_active_copy_range(widget, *state, rg)) return copied;
    const int32_t n_rows = rg.r1 - rg.r0 + 1;
    const int32_t n_cols = rg.c1 - rg.c0 + 1;
    const size_t total = static_cast<size_t>(n_rows) * static_cast<size_t>(n_cols);
    std::vector<std::string> storage(total);
    std::vector<const char*> ptrs(total, nullptr);
    for (int32_t dr = 0; dr < n_rows; ++dr) {
        const int32_t d = rg.r0 + dr;
        if (list_kind_at(*state, d) != 0) continue;
        for (int32_t dc = 0; dc < n_cols; ++dc) {
            const int32_t c = rg.c0 + dc;
            if (!list_cell_editable(*state, d, c)) continue;
            const size_t idx = static_cast<size_t>(dr) * static_cast<size_t>(n_cols) +
                               static_cast<size_t>(dc);
            storage[idx].clear();
            ptrs[idx] = storage[idx].c_str();
        }
    }
    list_apply_cells_batch(widget, *state, rg.r0, rg.c0, n_rows, n_cols, storage, ptrs, true);
    return copied;
}

int32_t ALG_CALL algui_list_view_paste_tsv(alg_widget widget, const char* tsv_utf8) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return 0;
    return list_paste_tsv_impl(widget, *state, tsv_utf8);
}

int32_t ALG_CALL algui_list_view_paste_cells(alg_widget widget) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return 0;
    if (state->clipboard_synced != 0) {
        if (alg_window win = alg_widget_window(widget)) {
            const int32_t need = alg_clipboard_get_text(win, nullptr, 0);
            if (need > 0) {
                std::string buf(static_cast<size_t>(need) + 1u, '\0');
                const int32_t got = alg_clipboard_get_text(win, buf.data(), need + 1);
                if (got > 0) {
                    buf.resize(static_cast<size_t>(got));
                    return list_paste_tsv_impl(widget, *state, buf.c_str());
                }
            }
        }
    }
    if (!state->clipboard_fallback.empty()) {
        return list_paste_tsv_impl(widget, *state, state->clipboard_fallback.c_str());
    }
    return 0;
}

void ALG_CALL algui_list_view_set_frozen_columns(alg_widget widget, int32_t count) {
    auto* state = list_layout_state(widget);
    if (state == nullptr) return;
    const int32_t clamped = count > 0 ? count : 0;
    if (state->frozen_cols == clamped) return;
    state->frozen_cols = clamped;
    list_hide_cell_tip(*state);
    list_sync_active_editor(widget, *state);
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_list_view_frozen_columns(alg_widget widget) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    return state != nullptr ? list_eff_frozen_cols(*state) : 0;
}

void ALG_CALL algui_list_view_set_cell_tip(alg_widget widget, alg_widget cell_tip) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    if (state->cell_tip != 0 && state->cell_tip != cell_tip) {
        algui_cell_tip_hide(state->cell_tip);
    }
    state->cell_tip = cell_tip;
    state->tip_hover_row = -1;
    state->tip_hover_col = -1;
}

void ALG_CALL algui_list_view_set_fill_handle(alg_widget widget, int32_t on) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    const int32_t want = on != 0 ? 1 : 0;
    if (state->fill_handle == want) return;
    state->fill_handle = want;
    if (want == 0) state->fill_dragging = 0;
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_list_view_fill_handle(alg_widget widget) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    return state != nullptr ? state->fill_handle : 0;
}

int32_t ALG_CALL algui_list_view_auto_fill(alg_widget widget,
                                           int32_t target_r0, int32_t target_c0,
                                           int32_t target_r1, int32_t target_c1) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return 0;
    CellRange src{};
    if (!list_active_copy_range(widget, *state, src)) return 0;
    const CellRange dst{std::min(target_r0, target_r1), std::min(target_c0, target_c1),
                        std::max(target_r0, target_r1), std::max(target_c0, target_c1)};
    return list_auto_fill_impl(widget, *state, src, dst);
}

void ALG_CALL algui_list_view_set_undo_enabled(alg_widget widget, int32_t on) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    state->undo_enabled = on != 0 ? 1 : 0;
    if (state->undo_enabled == 0) {
        state->undo_stack.clear();
        state->redo_stack.clear();
    }
}

int32_t ALG_CALL algui_list_view_undo_enabled(alg_widget widget) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    return state != nullptr ? state->undo_enabled : 0;
}

int32_t ALG_CALL algui_list_view_undo(alg_widget widget) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return 0;
    return list_replay_undo(widget, *state, /*is_redo=*/false);
}

int32_t ALG_CALL algui_list_view_redo(alg_widget widget) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return 0;
    return list_replay_undo(widget, *state, /*is_redo=*/true);
}

int32_t ALG_CALL algui_list_view_can_undo(alg_widget widget) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    return (state != nullptr && !state->undo_stack.empty()) ? 1 : 0;
}

int32_t ALG_CALL algui_list_view_can_redo(alg_widget widget) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    return (state != nullptr && !state->redo_stack.empty()) ? 1 : 0;
}

void ALG_CALL algui_list_view_clear_undo(alg_widget widget) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    state->undo_stack.clear();
    state->redo_stack.clear();
}

void ALG_CALL algui_list_view_set_checkboxes(alg_widget widget, int32_t enable) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    state->show_checkbox = enable != 0 ? 1 : 0;
    if (!state->col_kind.empty()) {
        state->col_kind[0] = state->show_checkbox ? ALG_LIST_CELL_CHECKBOX : ALG_LIST_CELL_TEXT;
    }
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_list_view_checkboxes(alg_widget widget) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    return state != nullptr ? state->show_checkbox : 0;
}

void ALG_CALL algui_list_view_set_row_checked(alg_widget widget, int32_t row, int32_t checked) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr || row < 0) return;
    if (static_cast<size_t>(row) >= state->simple_checked.size()) {
        state->simple_checked.resize(static_cast<size_t>(row) + 1, 0);
    }
    state->simple_checked[static_cast<size_t>(row)] = checked != 0 ? 1 : 0;
    algui_list_view_notify(widget, row, 1);
}

int32_t ALG_CALL algui_list_view_row_checked(alg_widget widget, int32_t row) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr || row < 0) return 0;
    if (state->model.is_checked != nullptr) {
        return state->model.is_checked(state->model.user, row) != 0 ? 1 : 0;
    }
    if (static_cast<size_t>(row) >= state->simple_checked.size()) return 0;
    return state->simple_checked[static_cast<size_t>(row)] != 0 ? 1 : 0;
}

} // extern "C"
