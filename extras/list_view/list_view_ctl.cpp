// 列表视图（algui.list_view）控件注册与核心列/行/模型/编辑/滚动公开 C 接口。
#include <algui/algui.h>
#include "../shared/control_proc.h"
#include <algui/algui_extras.h>

#include "list_view_state.h"
#include "../extras_components.h"
#include "../shared/console_layer.h"
#include "../shared/extras_util.h"
#include "../shared/item_model.h"
#include "../shared/scroll_layer.h"
#include "../shared/widget_access.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace algui::list_view {
namespace {

int32_t ALG_CALL list_view_dispatch(alg_widget self, int32_t event,
                                    const alg_widget_event_info* info, void*) {
    return algui::extras::control_proc<ListViewState, kListMagic>(self, event, info, list_view_proc);
}

} // namespace
} // namespace algui::list_view

using namespace algui::list_view;

extern "C" {

// 列表视图：对外 API（改状态 + 重绘）
void ALG_CALL algui_list_view_set_columns(alg_widget widget, const float* widths,
                                          const char* const* titles, int32_t count) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr || widths == nullptr || count < 0) return;
    if (count > kMaxListColumns) count = kMaxListColumns;
    state->widths.assign(widths, widths + count);
    state->aligns.assign(static_cast<size_t>(count), static_cast<int32_t>(ALG_ALIGN_LEFT));
    state->header.assign(static_cast<size_t>(count), std::string());
    if (titles != nullptr) {
        for (int32_t c = 0; c < count; ++c) {
            state->header[static_cast<size_t>(c)] = titles[c] != nullptr ? titles[c] : "";
        }
    }
    state->columns = count;
    // 重建列时同时清空列标志。
    state->col_flags.assign(static_cast<size_t>(count), 0);
    state->col_min_w.assign(static_cast<size_t>(count), 0.0f);
    state->col_kind.assign(static_cast<size_t>(count), ALG_LIST_CELL_TEXT);
    if (state->show_checkbox != 0 && count > 0) {
        state->col_kind[0] = ALG_LIST_CELL_CHECKBOX;
    }
    list_sync_editor_meta(*state);
    if (state->choice_col >= count) state->choice_col = -1;   // 指向的列没了：强制下次重指
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_list_view_set_column_align(alg_widget widget, int32_t column, int32_t align) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    if (column < 0 || column >= static_cast<int32_t>(state->aligns.size())) return;
    if (align != ALG_ALIGN_LEFT && align != ALG_ALIGN_CENTER && align != ALG_ALIGN_RIGHT) return;
    state->aligns[static_cast<size_t>(column)] = align;
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_list_view_add_row(alg_widget widget, const char* const* cells,
                                         int32_t count) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr || state->columns <= 0) return -1;
    // 简单模型只负责"存字符串"；外部模型走 set_model，数据不经过库
    const int32_t row = state->simple_rows;
    for (int32_t c = 0; c < state->columns; ++c) {
        state->cells.push_back(c < count && cells != nullptr && cells[c] != nullptr ? cells[c] : "");
        state->cell_colors.push_back(alg_color{0, 0, 0, 0});
    }
    state->simple_rows += 1;
    list_refresh_rows(*state);
    list_sel_resize(*state);
    if (state->sort_col >= 0) list_apply_sort(widget, *state);   // 排序生效时插入也要归位
    const alg_rect body = alg_widget_get_bounds(widget);
    list_clamp(widget, *state, body);
    alg_widget_invalidate(widget);
    return row;
}

void ALG_CALL algui_list_view_clear_rows(alg_widget widget) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    ++state->binding;
    if (state->edit_active) list_hide_editor(*state, widget);
    state->undo_replaying = 0;
    state->cells.clear();
    state->cell_colors.clear();
    state->model_colors.clear();
    state->row_icons.clear();
    state->simple_checked.clear();
    state->row_group.clear();
    state->row_depth.clear();
    state->visible.clear();
    state->headers.clear();
    state->simple_rows = 0;
    state->rows = state->model.row_count != nullptr ? state->rows : 0;
    state->visible_rows = -1;
    state->order.clear();
    list_sel_clear(*state);
    state->selected = -1;
    state->lead = -1;
    state->lead_display = -1;
    state->anchor = -1;
    state->hover = -1;
    state->sel_display = -1;
    state->sel_col = -1;
    state->cell_ranges.clear();
    state->cell_anchor_row = -1;
    state->cell_anchor_col = -1;
    state->cell_dragging = 0;
    state->fill_dragging = 0;
    state->undo_stack.clear();
    state->redo_stack.clear();
    list_hide_cell_tip(*state);
    state->motion.cancel();
    state->vp.y = 0.0f;
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_list_view_set_cell_text(alg_widget widget, int32_t row, int32_t column,
                                            const char* text_utf8) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    if (row < 0 || row >= state->simple_rows || column < 0 || column >= state->columns) return;
    const size_t index = static_cast<size_t>(row) * static_cast<size_t>(state->columns) +
                         static_cast<size_t>(column);
    if (index >= state->cells.size()) return;
    state->cells[index] = text_utf8 != nullptr ? text_utf8 : "";
    list_refresh_rows(*state);
    if (state->sort_col >= 0) list_apply_sort(widget, *state);
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_list_view_set_cell_color(alg_widget widget, int32_t row, int32_t column,
                                             alg_color color) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    if (row < 0 || row >= state->rows || column < 0 || column >= state->columns) return;
    const size_t index = static_cast<size_t>(row) * static_cast<size_t>(state->columns) +
                         static_cast<size_t>(column);
    if (state->model.row_count) {
        if (color.a) state->model_colors[index] = color;
        else if (!state->model_colors.erase(index)) return;
    } else {
        if (index >= state->cell_colors.size()) return;
        state->cell_colors[index] = color;
    }
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_list_view_row_count(alg_widget widget) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return 0;
    list_refresh_rows(*state);      // 通知前查询模型的最新行数
    return state->rows;
}

int32_t ALG_CALL algui_list_view_selected(alg_widget widget) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    return state != nullptr ? state->selected : -1;
}

void ALG_CALL algui_list_view_set_selected(alg_widget widget, int32_t index) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    list_refresh_rows(*state);
    list_sel_resize(*state);
    if (index < 0) {                        // -1 = 清空选中（老语义）
        list_sel_clear(*state);
        state->selected = -1;
        state->lead = -1;
        state->anchor = -1;
        alg_widget_invalidate(widget);
        return;
    }
    if (index >= state->rows) return;
    // 程序化选择时不触发用户选择回调。
    if (state->sel_count == 1 && list_sel_test(*state, index)) return;
    list_sel_only(*state, index);
    state->anchor = index;
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_list_view_scroll_to_row(alg_widget widget, int32_t index) {
    auto* state = list_layout_state(widget);
    if (state == nullptr) return;
    if (index < 0 || index >= state->rows) return;
    list_scroll_to_row(widget, *state, index);
}

float ALG_CALL algui_list_view_scroll(alg_widget widget) {
    const auto* state = list_layout_state(widget);
    return state != nullptr ? state->vp.y : 0.0f;
}

void ALG_CALL algui_list_view_set_scroll(alg_widget widget, float offset) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    state->motion.cancel();
    state->vp.y = offset;
    list_clamp(widget, *state, alg_widget_get_bounds(widget));
    alg_widget_invalidate(widget);
}

float ALG_CALL algui_list_view_scroll_x(alg_widget widget) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    return state != nullptr ? state->vp.x : 0.0f;
}

void ALG_CALL algui_list_view_set_scroll_x(alg_widget widget, float offset) {
    auto* state = list_layout_state(widget);
    if (state == nullptr) return;
    const alg_rect body = alg_widget_get_bounds(widget);
    list_sync_viewport(widget, *state, body);
    state->motion.cancel();
    state->vp.x = offset;
    state->vp.clamp();
    alg_widget_invalidate(widget);
}

int ALG_CALL algui_scrollbar_state(alg_widget widget, int vertical, alg_scrollbar_state* out) {
    if (widget == 0 || out == 0) return 0;
    if (out->struct_size < sizeof(alg_scrollbar_state)) return 0;

    const alg_rect body = alg_widget_get_bounds(widget);
    algui::extras::Viewport* vp = nullptr;
    alg_rect bar_body = body;      // 条自身的矩形：列表要扣掉表头（和横条），滚动区就是整个控件
    bool needs = false;
    algui::extras::Viewport console_vp{};   // 控制台：原地算一份（不改控件状态）
    bool console_needs_v = false;
    bool console_needs_h = false;
    // 控制台的"条区" = 日志区（扣掉内嵌输入行；输入行是真控件，条不能伸进去）
    alg_rect console_bar_body_log = body;
    if (alg_widget in = algui_console_input(widget)) {
        const alg_rect ir = alg_widget_get_bounds(in);
        if (ir.h > 0.0f && ir.y > console_bar_body_log.y) {
            console_bar_body_log.h = ir.y - console_bar_body_log.y;
        }
    }

    if (auto* s = static_cast<ListViewState*>(state_of(widget, kListMagic))) {
        list_clamp(widget, *s, body);
        list_sync_viewport(widget, *s, body);
        vp = &s->vp;
        bar_body = vertical != 0 ? list_vbar_rect(widget, *s, body)
                                 : list_hbar_rect(widget, *s, body);
        needs = vertical != 0 ? s->vp.needs_v() : s->vp.needs_h();
    } else if (auto* sv = static_cast<ScrollViewState*>(state_of(widget, kScrollMagic))) {
        scroll_view_settle(widget, sv);
        vp_style(widget, sv->vp);
        vp = &sv->vp;
        needs = vertical != 0 ? sv->vp.needs_v() : sv->vp.needs_h();
    } else if (algui_roll_menu_viewport_info(widget, &console_vp, &console_bar_body_log,
                                             &console_needs_v)) {
        vp = &console_vp;
        needs = vertical != 0 ? console_needs_v : false;
        bar_body = console_bar_body_log;
    } else if (console_viewport(widget, &console_vp, &console_bar_body_log, &console_needs_v,
                               &console_needs_h)) {
        // 控制台和列表共享视口的滚动条实现。
        vp = &console_vp;
        needs = vertical != 0 ? console_needs_v : console_needs_h;
        bar_body = console_bar_body_log;
    }
    if (vp == nullptr) return 0;

    out->thickness = vp->thickness(vertical != 0);
    out->alpha = vp->alpha(vertical != 0);
    out->arrows = vp->arrows_fit(vertical != 0, bar_body) ? 1 : 0;
    out->visible = (vp->visible(vertical != 0) && needs && out->alpha > 0.02f) ? 1 : 0;
    if (needs) {
        vp->bar_geometry(vertical != 0, bar_body, &out->track, &out->thumb);
    } else {
        out->track = alg_rect{0.0f, 0.0f, 0.0f, 0.0f};
        out->thumb = alg_rect{0.0f, 0.0f, 0.0f, 0.0f};
    }
    return 1;
}

void ALG_CALL algui_list_view_on_context_menu(alg_widget widget,
                                            algui_list_view_context_menu_fn fn, void* user) {
    auto* s = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (s == nullptr) return;
    s->on_context = fn;
    s->context_user = user;
}

void ALG_CALL algui_list_view_on_select(alg_widget widget, algui_list_select_fn fn, void* user) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    state->on_select = fn;
    state->select_user = user;
}

void ALG_CALL algui_list_view_on_activate(alg_widget widget, algui_list_select_fn fn, void* user) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    state->on_activate = fn;
    state->activate_user = user;
}

// 数据源、列定义与排序。
void ALG_CALL algui_list_view_set_model(alg_widget widget, const alg_item_model* model) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    ++state->binding;
    if (state->edit_active) list_hide_editor(*state, widget);
    state->undo_stack.clear();
    state->redo_stack.clear();
    state->undo_replaying = 0;
    state->lead_display = -1;
    state->sel_display = state->sel_col = -1;
    list_sync_single_cell_range(*state, -1, -1);
    state->model_colors.clear();
    state->model = algui::extras::copy_item_model(model);
    state->visible_rows = -1;
    state->order.clear();
    list_sel_clear(*state);
    state->lead = -1;
    state->selected = -1;
    state->anchor = -1;
    state->hover = -1;
    state->motion.cancel();
    state->vp.y = 0.0f;
    list_refresh_rows(*state);
    list_sel_resize(*state);
    if (state->sort_col >= 0) list_apply_sort(widget, *state);
    list_clamp(widget, *state, alg_widget_get_bounds(widget));
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_list_view_notify(alg_widget widget, int32_t first, int32_t count) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    const int32_t before = state->rows;
    list_refresh_rows(*state);
    if (count < 0) count = 0;
    if (state->sort_col >= 0 && (state->rows != before || count > 0)) {
        list_apply_sort(widget, *state);            // 数据变了：排序必须重算
    }
    list_clamp(widget, *state, alg_widget_get_bounds(widget));

    // 只重绘受影响的那些行（局部坐标）：行号区间换算到显示位置。
    const alg_rect body = alg_widget_get_bounds(widget);
    const float row_h = list_row_height(widget);
    const float top = list_header_height(widget);
    const int32_t d0 = list_display_of_model_row(*state, first);
    const int32_t d1 = list_display_of_model_row(*state, first + count - 1);
    if (d0 >= 0 && d1 >= d0 && count > 0) {
        const float y0 = top + static_cast<float>(d0) * row_h - state->vp.y;
        const float y1 = top + static_cast<float>(d1 + 1) * row_h - state->vp.y;
        const alg_rect band{0.0f, y0, body.w, y1 - y0};
        alg_rect clipped = band;
        if (clipped.y < top) {
            clipped.h -= (top - clipped.y);
            clipped.y = top;
        }
        if (clipped.h > 0.0f) {
            alg_widget_invalidate_rect(widget, &clipped);
        } else {
            alg_widget_invalidate(widget);
        }
    } else {
        alg_widget_invalidate(widget);
    }
}

void ALG_CALL algui_list_view_set_column_defs(alg_widget widget, const alg_list_column* columns,
                                              int32_t count) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr || columns == nullptr || count <= 0) return;
    const int32_t n = count > kMaxListColumns ? kMaxListColumns : count;
    state->columns = n;
    state->widths.assign(static_cast<size_t>(n), 0.0f);
    state->aligns.assign(static_cast<size_t>(n), static_cast<int32_t>(ALG_ALIGN_LEFT));
    state->col_flags.assign(static_cast<size_t>(n), 0);
    state->col_min_w.assign(static_cast<size_t>(n), 0.0f);
    state->col_kind.assign(static_cast<size_t>(n), ALG_LIST_CELL_TEXT);
    state->header.clear();
    for (int32_t i = 0; i < n; ++i) {
        const alg_list_column& c = columns[i];
        state->widths[static_cast<size_t>(i)] = c.width;
        state->aligns[static_cast<size_t>(i)] =
            c.align != 0 ? c.align : static_cast<int32_t>(ALG_ALIGN_LEFT);
        state->col_flags[static_cast<size_t>(i)] = c.flags;
        state->col_min_w[static_cast<size_t>(i)] = c.min_width;
        state->col_kind[static_cast<size_t>(i)] = c.kind;
        state->header.push_back(c.title_utf8 != nullptr ? c.title_utf8 : "");
    }
    if (state->sort_col >= state->columns) {
        state->sort_col = -1;
        state->visible_rows = -1;
        state->order.clear();
    }
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_list_view_set_sort(alg_widget widget, int32_t col, int32_t ascending) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    state->sort_col = (col >= 0 && col < state->columns) ? col : -1;
    state->sort_asc = ascending ? 1 : 0;
    list_apply_sort(widget, *state);
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_list_view_sort_column(alg_widget widget) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    return state != nullptr ? state->sort_col : -1;
}

int32_t ALG_CALL algui_list_view_sort_ascending(alg_widget widget) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    return state != nullptr ? state->sort_asc : 1;
}

int32_t ALG_CALL algui_list_view_model_row(alg_widget widget, int32_t display) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return -1;
    list_refresh_visible(widget, *state);
    return list_id_at(*state, display);
}

void* ALG_CALL algui_list_view_row_data(alg_widget widget, int32_t model_row) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr || state->model.row_data == nullptr) return nullptr;
    if (model_row < 0) return nullptr;
    return state->model.row_data(state->model.user, model_row);
}

int32_t ALG_CALL algui_list_view_row_rect(alg_widget widget, int32_t display,
                                          alg_rect* out_rect) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr || out_rect == nullptr) return 0;
    list_refresh_visible(widget, *state);
    if (display < 0 || display >= list_visible_count(*state)) return 0;
    const alg_rect body = alg_widget_get_bounds(widget);
    const float top = list_header_height(widget);
    if (list_is_grid_mode(*state)) {
        const auto r = list_grid_rect(widget, *state, display);
        *out_rect = alg_rect{body.x + r.x, body.y + top + r.y - state->vp.y, r.w, r.h};
        return 1;
    }
    out_rect->x = body.x;
    out_rect->y = body.y + top + list_entry_top(widget, *state, display) - state->vp.y;
    out_rect->w = body.w;
    out_rect->h = list_entry_height(widget, *state, display);
    return 1;
}

float ALG_CALL algui_list_view_column_width(alg_widget widget, int32_t column) {
    alg_rect r{};
    return algui_list_view_column_rect(widget, column, &r) == 1 ? r.w : 0.0f;
}

int32_t ALG_CALL algui_list_view_cell_rect(alg_widget widget, int32_t display, int32_t column,
                                           alg_rect* out_rect) {
    if (out_rect == nullptr) return 0;
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return 0;
    alg_rect row{};
    alg_rect col{};
    if (algui_list_view_row_rect(widget, display, &row) != 1) return 0;
    if (algui_list_view_column_rect(widget, column, &col) != 1) return 0;
    // 冻结列不减去 vp.x；滚动列减去横向滚动量，与绘制保持同一份几何
    const int32_t fc = list_eff_frozen_cols(*state);
    const float sx = (column < fc) ? col.x : (col.x - state->vp.x);
    *out_rect = alg_rect{sx, row.y, col.w, row.h};
    return 1;
}

int32_t ALG_CALL algui_list_view_cell_at(alg_widget widget, float x, float y,
                                         int32_t* out_display, int32_t* out_column) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return 0;
    list_refresh_visible(widget, *state);
    const alg_rect body = alg_widget_get_bounds(widget);
    const float wx = x + body.x;
    const float wy = y + body.y;
    const alg_rect rows = list_rows_rect(widget, body);
    if (wy < rows.y || wy > rows.y + rows.h) return 0;          // 表头 / 视口外
    if (state->rows <= 0) return 0;
    const int32_t display = list_display_at(widget, *state, body, x, y);
    if (display < 0) return 0;
    if (list_kind_at(*state, display) == 1) return 0;
    const float pad = style_num(widget, ALGUI_STYLE_LIST_CELL_PAD, 12.0f);
    const alg_rect content = list_content_rect(widget, *state, body);
    std::vector<alg_rect> cols;
    list_column_geometry(*state, content, pad, cols);
    const int32_t fc = list_eff_frozen_cols(*state);
    const float frozen_right = list_frozen_right_x(*state, cols, content);
    int32_t hit_col = -1;
    // 先命中冻结列（不受 vp.x 影响）
    for (int32_t c = 0; c < fc && c < static_cast<int32_t>(cols.size()); ++c) {
        const alg_rect& r = cols[static_cast<size_t>(c)];
        if (wx >= r.x && wx <= r.x + r.w) {
            hit_col = c;
            break;
        }
    }
    // 再在冻结区右侧命中滚动列
    if (hit_col < 0 && (fc <= 0 || wx >= frozen_right)) {
        const float content_x = wx + state->vp.x;
        for (int32_t c = fc; c < static_cast<int32_t>(cols.size()); ++c) {
            const alg_rect& r = cols[static_cast<size_t>(c)];
            if (content_x >= r.x && content_x <= r.x + r.w) {
                hit_col = c;
                break;
            }
        }
    }
    if (hit_col < 0) return 0;                                   // 横向滚出内容区 / 在排水沟里
    if (out_display != nullptr) *out_display = display;
    if (out_column != nullptr) *out_column = hit_col;
    return 1;
}

void ALG_CALL algui_list_view_set_cell_mode(alg_widget widget, int32_t on) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    const int32_t want = on != 0 ? 1 : 0;
    if (state->cell_mode == want) return;
    state->cell_mode = want;
    if (want == 0) {                 // 关闭单元格模式时清除当前单元格选择。
        state->sel_display = -1;
        state->sel_col = -1;
        state->cell_ranges.clear();
        state->cell_anchor_row = -1;
        state->cell_anchor_col = -1;
        state->cell_dragging = 0;
    }
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_list_view_cell_mode(alg_widget widget) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    return state != nullptr ? state->cell_mode : 0;
}

int32_t ALG_CALL algui_list_view_select_cell(alg_widget widget, int32_t display,
                                             int32_t column) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return 0;
    list_refresh_visible(widget, *state);
    const bool valid = display >= 0 && display < list_visible_count(*state) && column >= 0 &&
                       column < state->columns;
    if (!valid) {                    // 越界 = 清空
        const bool had = state->sel_display >= 0 || state->sel_col >= 0 ||
                         !state->cell_ranges.empty();
        state->sel_display = -1;
        state->sel_col = -1;
        state->cell_ranges.clear();
        state->cell_anchor_row = -1;
        state->cell_anchor_col = -1;
        if (had) alg_widget_invalidate(widget);
        return 0;
    }
    const bool active_same = (state->sel_display == display && state->sel_col == column);
    const bool range_already_single =
        state->cell_ranges.size() == 1 &&
        state->cell_ranges[0].r0 == display && state->cell_ranges[0].r1 == display &&
        state->cell_ranges[0].c0 == column && state->cell_ranges[0].c1 == column;
    if (active_same && range_already_single) return 1;
    state->sel_display = display;
    state->sel_col = column;
    list_sync_single_cell_range(*state, display, column);
    alg_widget_invalidate(widget);
    if (!active_same && state->on_cell_select != nullptr) {
        state->on_cell_select(widget, display, column, state->cell_select_user);
    }
    return 1;
}

int32_t ALG_CALL algui_list_view_selected_cell(alg_widget widget, int32_t* out_display,
                                               int32_t* out_column) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr || state->sel_display < 0 || state->sel_col < 0) return 0;
    if (out_display != nullptr) *out_display = state->sel_display;
    if (out_column != nullptr) *out_column = state->sel_col;
    return 1;
}

void ALG_CALL algui_list_view_on_cell_select(alg_widget widget,
                                             algui_list_view_cell_select_fn fn, void* user) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    state->on_cell_select = fn;
    state->cell_select_user = user;
}

// 就地编辑公开 API
void ALG_CALL algui_list_view_on_cell_edit(alg_widget widget, algui_list_edit_fn fn, void* user) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    state->on_cell_edit = fn;
    state->edit_user = user;
}

int32_t ALG_CALL algui_list_view_edit_cell(alg_widget widget, int32_t display, int32_t column) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return 0;
    return list_begin_edit(widget, *state, display, column);
}

int32_t ALG_CALL algui_list_view_edit_active(alg_widget widget) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    return state != nullptr ? state->edit_active : 0;
}

// 类型化编辑器：按列指定种类 + 候选项
void ALG_CALL algui_list_view_set_column_editor(alg_widget widget, int32_t column, int32_t kind) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    if (column < 0 || column >= state->columns) return;
    list_sync_editor_meta(*state);
    if (kind < ALG_LIST_EDIT_NONE || kind > ALG_LIST_EDIT_COLOR) kind = ALG_LIST_EDIT_NONE;
    state->col_editor[static_cast<size_t>(column)] = kind;
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_list_view_column_editor(alg_widget widget, int32_t column) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr || column < 0 || column >= state->columns) return ALG_LIST_EDIT_NONE;
    // id 为 -1 时只查列定义。
    return list_editor_kind_of(*state, -1, column);
}

int32_t ALG_CALL algui_list_view_cell_editor(alg_widget widget, int32_t display, int32_t column) {
    const auto* state = list_layout_state(widget);
    if (state == nullptr || column < 0 || column >= state->columns) return ALG_LIST_EDIT_NONE;
    const int32_t id = list_id_at(*state, display);
    return list_editor_kind_of(*state, id, column);
}

void ALG_CALL algui_list_view_set_column_choices(alg_widget widget, int32_t column,
                                                 const char* const* items, int32_t count) {
    auto* state = static_cast<ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr) return;
    if (column < 0 || column >= state->columns) return;
    list_sync_editor_meta(*state);
    std::vector<std::string>& dst = state->col_choices[static_cast<size_t>(column)];
    dst.clear();
    for (int32_t i = 0; i < count; ++i) {
        dst.push_back(items != nullptr && items[i] != nullptr ? items[i] : "");
    }
    if (state->edit_combo != 0) {
        if (state->choice_col == column) {
            algui_combo_box_set_model(state->edit_combo, &state->choice_model);
        } else {
            state->choice_col = -1;      // 强制下次进入编辑时重指
        }
    }
}

int32_t ALG_CALL algui_list_view_column_choice_count(alg_widget widget, int32_t column) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    if (state == nullptr || column < 0 || column >= state->columns) return 0;
    const size_t ci = static_cast<size_t>(column);
    if (ci >= state->col_choices.size()) return 0;
    return static_cast<int32_t>(state->col_choices[ci].size());
}

alg_widget ALG_CALL algui_list_view_editing_widget(alg_widget widget) {
    const auto* state = static_cast<const ListViewState*>(state_of(widget, kListMagic));
    if (state == 0 || state->edit_active == 0) return 0;
    return list_editing_widget(*state);
}

int32_t ALG_CALL algui_list_view_column_rect(alg_widget widget, int32_t column,
                                             alg_rect* out_rect) {
    auto* state = list_layout_state(widget);
    if (state == nullptr || out_rect == nullptr) return 0;
    if (column < 0 || column >= state->columns) return 0;
    const float pad = style_num(widget, ALGUI_STYLE_LIST_CELL_PAD, 12.0f);
    std::vector<alg_rect> cols;
    const alg_rect body = alg_widget_get_bounds(widget);
    list_column_geometry(*state, list_content_rect(widget, *state, body), pad, cols);
    if (column >= static_cast<int32_t>(cols.size())) return 0;
    // 列宽按内容区计算，列高保持控件全高，避免受水平滚动条影响。
    *out_rect = alg_rect{cols[static_cast<size_t>(column)].x, body.y,
                         cols[static_cast<size_t>(column)].w, body.h};
    return 1;
}

int32_t ALG_CALL algui_list_view_scroll_to_column(alg_widget widget, int32_t column) {
    auto* state = list_layout_state(widget);
    if (state == nullptr) return 0;
    const alg_rect body = alg_widget_get_bounds(widget);
    const alg_rect content = list_content_rect(widget, *state, body);   // 与绘制同一套列几何
    const float pad = style_num(widget, ALGUI_STYLE_LIST_CELL_PAD, 12.0f);
    std::vector<alg_rect> cols;
    list_column_geometry(*state, content, pad, cols);
    if (column < 0 || column >= static_cast<int32_t>(cols.size())) return 0;
    const int32_t fc = list_eff_frozen_cols(*state);
    if (column < fc) return 0; // 冻结列始终常驻可视区，无需横向滚动
    const float left_limit = (fc > 0) ? list_frozen_right_x(*state, cols, content) : content.x;
    const float right_limit = content.x + content.w;
    const alg_rect& target = cols[static_cast<size_t>(column)];
    state->motion.cancel();
    const float before = state->vp.x;
    const float target_left = (column == fc && fc == 0) ? (target.x - pad) : target.x;
    if (target_left - state->vp.x < left_limit) {
        state->vp.x = target_left - left_limit;
    } else if (target.x + target.w - state->vp.x > right_limit) {
        state->vp.x = target.x + target.w - right_limit;
    }
    list_clamp(widget, *state, body);
    list_sync_viewport(widget, *state, body);
    if (state->vp.x != before) alg_widget_invalidate(widget);
    return state->vp.x != before ? 1 : 0;
}

} // extern "C"

int32_t algui_list_view_ctl_register_self(alg_engine engine) {
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = ALGUI_CLASS_LIST_VIEW;
    cls.user_data_size = static_cast<uint32_t>(sizeof(ListViewState));
    cls.flags = ALG_WCF_INTERACTIVE | ALG_WCF_FOCUSABLE;
    cls.cursor = ALG_CURSOR_ARROW;
    cls.proc = &list_view_dispatch;
    cls.user = nullptr;
    return algui_register_scroll_host(engine, &cls, &make_list_bar) ? 1 : 0;
}

alg_widget make_list_bar(alg_widget host, bool vertical) {
    auto* state = static_cast<ListViewState*>(state_of(host, kListMagic));
    return state ? algui::extras::bind_scrollbar(host, state->vp, vertical) : 0;
}
