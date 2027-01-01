#include "code_editor_internal.h"

#include "../base/edit_line.h"

#include <cmath>
#include <new>
#include <utility>

namespace algui::code_editor {

namespace {

// 每次事件分发在 sync_view 后快照局部滚动几何，所有事件处理函数共享该视图。
struct CodeEvent {
    alg_widget self;
    CodeEditor* editor;
    const alg_widget_event_info* info;
    alg_rect body;
    Viewport& vp = editor->viewport;
    const bool vertical = !editor->source_mode || (vp.visible(true) && vp.needs_v());
    const bool horizontal = editor->source_mode && vp.visible(false) && vp.needs_h();
    const alg_rect vbar{0, 0, body.w, vp.view_h};
    const alg_rect hbar{0, 0, vp.view_w, body.h};

    int32_t paint() const;
    int32_t wheel() const;
    int32_t pointer_down() const;
    int32_t press_cell(int slot, int row, alg_rect bounds, float x) const;
    int32_t pointer_down_right() const;
    int32_t double_click() const;
    int32_t key_down() const;
    int32_t text_input() const;
    int32_t cursor_query() const;
    int32_t pointer_move() const;
    int32_t pointer_up() const;
    int32_t focus_in() const;
    int32_t focus_out() const;
    int32_t pointer_leave() const;
    int32_t tick() const;
};

int32_t CodeEvent::paint() const {
    paint_code_editor(self, *editor, info->canvas, body, vertical, horizontal, vbar, hbar);
    return 1;
}

int32_t CodeEvent::wheel() const {
    dismiss_hover(self, *editor);
    clear_ctrl_link_hover(self, *editor);
    const bool across = horizontal && info->shift;
    const float before = across ? vp.x : vp.y;
    vp.wheel(algui::extras::wheel_delta(info->delta, info->alt, info->ctrl), vp.step, across);
    if ((across ? vp.x : vp.y) == before) return 0;
    sync_input(self, *editor, body);
    alg_widget_invalidate(self);
    return 1;
}

int32_t CodeEvent::pointer_down() const {
    dismiss_hover(self, *editor);
    editor->suppress_ctrl_char = 0;
    reset_drag_state(*editor);
    alg_rect thumb{};
    int hit = horizontal ? vp.hit_bar(false, hbar, info->x, info->y, &thumb) : algui::extras::kVpHitNone;
    const bool across = hit != algui::extras::kVpHitNone;
    if (!across && vertical) hit = vp.hit_bar(true, vbar, info->x, info->y, &thumb);
    if (hit != algui::extras::kVpHitNone) {
        const float pos = across ? info->x : info->y;
        if (hit == algui::extras::kVpHitThumb) vp.begin_drag(across ? 2 : 1, pos);
        else if (hit == algui::extras::kVpHitTrack)
            vp.press_track(!across, pos > (across ? thumb.x : thumb.y) ? 1 : -1);
        else vp.press_arrow(!across, hit == algui::extras::kVpHitArrowFwd ? 1 : -1);
        alg_widget_request_frame(self, 8);
        alg_widget_invalidate(self);
        return 1;
    }
    if (info->x >= vp.view_w || info->y >= vp.view_h) return 0;
    bool on_heading = false;
    int slot = hit_slot_or_heading(*editor, info->y, on_heading);
    if (slot < 0 || slot >= static_cast<int>(editor->visible.size())) {
        alg_widget_set_focus(self);
        return 1;
    }
    auto bounds = row_rect(*editor, body, slot);
    int row = editor->visible[static_cast<size_t>(slot)];
    if (!on_heading && body.y + info->y >= bounds.y + bounds.h) {
        if (editor->source_mode) {
            const auto pt = editor->param_tables.find(row);
            if (pt != editor->param_tables.end()) {
                const float px = body.x + info->x;
                const float py = body.y + info->y;
                const ParamHitResult phit = hit_test_param_table(*editor, body, pt->second, px, py);
                if (phit.kind == ParamHitResult::Kind::Toggle) {
                    return toggle_param_path_expand_impl(self, *editor, row, phit.path) ? 1 : 0;
                }
                if (phit.kind == ParamHitResult::Kind::KeyCell) {
                    return begin_param_edit_path(self, *editor, row, phit.path, phit.local_x, true) ? 1 : 0;
                }
                if (phit.kind == ParamHitResult::Kind::ParamLabelCell) {
                    return select_param_label_path(self, *editor, row, phit.path) ? 1 : 0;
                }
                if (phit.kind == ParamHitResult::Kind::ValueCell) {
                    return begin_param_edit_path(self, *editor, row, phit.path, phit.local_x, false) ? 1 : 0;
                }
            }
        }
        const float content_left = editor->source_mode
            ? (22.0f + editor->number_gutter + editor->fold_gutter) : 0.0f;
        if (slot == static_cast<int>(editor->visible.size()) - 1 && info->x >= content_left) {
            if (editor->row >= 0 || editor->editing_param) {
                finish(self, *editor, true, false);
                if (editor->layout_dirty) sync_view(self, *editor, body);
            }
            if (editor->visible.empty()) return 1;
            row = editor->visible.back();
            bool is_row_folded = false;
            (void)is_foldable_row(*editor, row, &is_row_folded);
            const bool has_hidden_after =
                is_row_folded || (row < static_cast<int>(editor->rows.size()) - 1);
            if (has_hidden_after) {
                // 末可见行处于折叠态时，点击下方空白区域不插入新空行
                clear_row_selection(*editor);
                alg_widget_invalidate(self);
                return 1;
            }
            const auto last_kind = editor->source_mode
                ? editor->declarations[static_cast<size_t>(row)].kind : Declaration::None;
            if (last_kind == Declaration::None) {
                clear_row_selection(*editor);
                focus_cell(self, *editor, row, 0, true, 1e6f);
                return 1;
            }
            if (editor->source_mode &&
                (last_kind == Declaration::Sub || last_kind == Declaration::Param ||
                 last_kind == Declaration::Local)) {
                clear_row_selection(*editor);
                editor->active_row = row;
                editor->active_col = 0;
                return insert_blank_row_below(self, *editor) ? 1 : 0;
            }
        }
        return 0;
    }
    const auto begin_gutter_row_select = [&](int zone, bool include_heading) {
        const size_t rows_before = editor->rows.size();
        finish(self, *editor, true, false);
        if (editor->layout_dirty) sync_view(self, *editor, body);
        if (editor->rows.size() != rows_before) {
            bool nh = false;
            const int ns = hit_slot_or_heading(*editor, info->y, nh);
            if (ns >= 0 && ns < static_cast<int>(editor->visible.size())) {
                row = editor->visible[static_cast<size_t>(ns)];
            } else if (!editor->visible.empty()) {
                row = editor->visible.back();
            } else {
                return;
            }
        }
        editor->active_row = row;
        editor->active_col = 0;
        editor->drag.mode = DragMode::Gutter;
        editor->drag.last_x = info->x;
        editor->drag.last_y = info->y;
        if (info->ctrl) {
            editor->drag.base_ranges = editor->selection.ranges;
            editor->drag.start_row = row;
            const bool was_sel = is_row_selected(*editor, row);
            editor->drag.ctrl_remove = was_sel;
            if (was_sel) {
                remove_row_range(*editor, row, row);
                editor->selection.headings.erase(row);
            } else {
                add_row_range(*editor, row, row);
                if (include_heading) editor->selection.headings.insert(row);
            }
            editor->selection.anchor = row;
            editor->selection.focus = row;
        } else if (info->shift && editor->selection.anchor >= 0) {
            editor->drag.start_row = editor->selection.anchor;
            editor->drag.base_ranges.clear();
            editor->drag.ctrl_remove = false;
            set_single_row_range(*editor, editor->selection.anchor, row);
            if (include_heading) editor->selection.headings.insert(row);
        } else {
            editor->drag.start_row = row;
            editor->drag.base_ranges.clear();
            editor->drag.ctrl_remove = false;
            editor->selection.headings.clear();
            set_single_row_range(*editor, row, row);
            if (include_heading) editor->selection.headings.insert(row);
        }
        alg_widget_set_focus(self);
        if (editor->gutter_click)
            editor->gutter_click(self, row, zone, editor->gutter_user);
        alg_widget_invalidate(self);
    };
    if (editor->source_mode) {
        // 对齐经典表格代码页：左侧空白边栏与行号区 [0, 22 + number_gutter) 统一用于单击选行与拖拽多选（无 2px 死区）；
        // 断点通过 F9、右键菜单或双击最左侧标记栏 [0, 22) 切换，避免误点下断点。
        if (info->x < 22.0f + editor->number_gutter) {
            begin_gutter_row_select(ALGUI_CODE_GUTTER_LINE_NUM, on_heading);
            return 1;
        }
        const float fold_start = 22.0f + editor->number_gutter;
        const float strip_w = param_gutter_strip_w(*editor);
        if (info->x >= fold_start && info->x < fold_start + strip_w) {
            if (!on_heading && editor->fold_gutter > 0 && is_foldable_row(*editor, row)) {
                const int handled = editor->gutter_click
                    ? editor->gutter_click(self, row, ALGUI_CODE_GUTTER_FOLD, editor->gutter_user) : 0;
                if (!handled) algui_code_editor_toggle_fold(self, row);
                return 1;
            }
            alg_rect tr{};
            if (!on_heading && param_toggle_rect_of(*editor, body, row, tr)) {
                finish(self, *editor, true, false);
                algui_code_editor_toggle_param_expand(self, row);
                return 1;
            }
            if (editor->fold_gutter > 0) return 0;
        }
        if (info->x < fold_start + editor->fold_gutter) return 0;
    }
    const float x = body.x + info->x;
    if (on_heading) {
        // 点击声明表表头（含程序集/类模块顶栏）可选中并拖选整表或跨行选择。
        const float tw = declaration_table_width(*editor, row);
        if (x >= bounds.x && x < bounds.x + tw && can_drag_select_row(*editor, row)) {
            begin_gutter_row_select(ALGUI_CODE_GUTTER_LINE_NUM, true);
            return 1;
        }
        return 0;
    }
    if (info->ctrl && !info->shift && !info->alt && editor->ctrl_click_cb) {
        algui_code_hover_info chi{};
        if (code_editor_hit_test_local(self, *editor, body, info->x, info->y, chi) && chi.on_heading == 0) {
            clear_ctrl_link_hover(self, *editor);
            dismiss_hover(self, *editor);
            if (editor->ctrl_click_cb(self, chi.row, chi.column, chi.byte_offset, editor->ctrl_click_user)) {
                return 1;
            }
        }
    }
    return press_cell(slot, row, bounds, x);
}

int32_t CodeEvent::press_cell(int slot, int row, alg_rect bounds, float x) const {
    clear_ctrl_link_hover(self, *editor);
    const bool was_flag_focused = editor->self_focused && is_active_flag_cell(*editor);
    const int prev_flag_row = editor->active_row;
    const int prev_flag_col = editor->active_col;
    const int prev_flag_sub = editor->active_flag_sub;
    editor->flag_toggled_on_press = false;
    const size_t rows_before_click = editor->rows.size();
    const size_t vis_before_click = editor->visible.size();
    finish(self, *editor, true, false);
    if (editor->layout_dirty) sync_view(self, *editor, body);
    if (editor->rows.size() != rows_before_click || editor->visible.size() != vis_before_click) {
        // 若 finish() 删除了被清空的流控指令行导致行数变化，按点击坐标重新命中
        bool nh = false;
        const int ns = hit_slot_or_heading(*editor, info->y, nh);
        if (ns < 0 || ns >= static_cast<int>(editor->visible.size()) || nh) {
            if (!editor->visible.empty()) {
                const int last_r = editor->visible.back();
                if (!editor->source_mode || editor->declarations[static_cast<size_t>(last_r)].kind == Declaration::None) {
                    clear_row_selection(*editor);
                    focus_cell(self, *editor, last_r, 0, true, 1e6f);
                }
            }
            return 1;
        }
        slot = ns;
        bounds = row_rect(*editor, body, slot);
        row = editor->visible[static_cast<size_t>(slot)];
        if (body.y + info->y >= bounds.y + bounds.h) {
            const int last_r = editor->visible.back();
            if (!editor->source_mode || editor->declarations[static_cast<size_t>(last_r)].kind == Declaration::None) {
                clear_row_selection(*editor);
                focus_cell(self, *editor, last_r, 0, true, 1e6f);
            }
            return 1;
        }
    }
    {
        alg_rect pill{};
        const float py = body.y + info->y;
        if (fold_badge_rect(self, *editor, body, row, bounds, pill) &&
            x >= pill.x && x <= pill.x + pill.w &&
            py >= pill.y && py <= pill.y + pill.h) {
            algui_code_editor_toggle_fold(self, row);
            return 1;
        }
    }
    const auto& cells = editor->rows[static_cast<size_t>(row)];
    for (int c = 0; c < static_cast<int>(cells.size()); ++c) {
        const auto rect = cell_rect(*editor, body, row, c);
        const bool stmt_indent_hit = (c == 0 && cells.size() == 1 &&
            (!editor->source_mode || editor->declarations[static_cast<size_t>(row)].kind == Declaration::None) &&
            x < rect.x && rect.w > 0.0f);
        if ((x >= rect.x && x < rect.x + rect.w) || stmt_indent_hit) {
            int anchor_row = row;
            int anchor_col = c;
            alg_rect anchor_rect = rect;
            resolve_attr_host_cell(*editor, body, row, c, anchor_row, anchor_col, anchor_rect);
            const auto& anchor_cells = editor->rows[static_cast<size_t>(anchor_row)];
            if (editor->source_mode &&
                is_flag_cell(*editor, anchor_row, anchor_col) &&
                static_cast<size_t>(anchor_col) < anchor_cells.size() &&
                anchor_cells[static_cast<size_t>(anchor_col)].editable) {
                const int clicked_sub = flag_sub_from_local_x(*editor, anchor_row, anchor_col, x - anchor_rect.x);
                if (was_flag_focused && prev_flag_row == anchor_row &&
                    prev_flag_col == anchor_col && prev_flag_sub == clicked_sub) {
                    editor->flag_toggled_on_press = toggle_flag_cell(self, *editor, anchor_row, anchor_col, clicked_sub);
                    return editor->flag_toggled_on_press ? 1 : 0;
                }
                focus_flag_cell(self, *editor, anchor_row, anchor_col, clicked_sub);
                return 1;
            }
            if (info->shift && editor->active_row >= 0 && editor->active_row != anchor_row) {
                const int base = editor->selection.anchor >= 0 ? editor->selection.anchor : editor->active_row;
                set_single_row_range(*editor, base, anchor_row);
                editor->active_row = anchor_row;
                editor->active_col = anchor_col;
                alg_widget_set_focus(self);
                alg_widget_invalidate(self);
                return 1;
            }
            clear_row_selection(*editor);
            editor->active_row = anchor_row;
            editor->active_col = anchor_col;
            if (editor->cell_activate_cb &&
                editor->cell_activate_cb(self, anchor_row, anchor_col, 0, editor->cell_activate_user)) {
                editor->active_flag_sub = 0;
                alg_widget_set_focus(self);
                editor->self_focused = true;
                alg_widget_invalidate(self);
                return 1;
            }
            const float local_x = stmt_indent_hit ? 0.0f : (x - anchor_rect.x - cell_padding(*editor, anchor_row));
            bool started = false;
            if (is_synthetic_blank_landing(*editor, anchor_row)) {
                started = materialize_blank_landing(self, *editor, anchor_row, true);
            } else {
                started = begin(self, *editor, anchor_rect, anchor_row, anchor_col, local_x);
            }
            if (started) {
                editor->drag.mode = DragMode::Cell;
                editor->drag.start_row = anchor_row;
                editor->drag.start_col = anchor_col;
                editor->drag.anchor_cp = editor->input.widget ? algui_edit_box_caret(editor->input.widget) : 0;
                editor->drag.crossed_row = false;
                editor->drag.last_x = info->x;
                editor->drag.last_y = info->y;
                return 1;
            }
            // 点击声明行中不可编辑格（如 .程序集 的「保留」列）时直接选中该行并允许拖选。
            if (can_drag_select_row(*editor, anchor_row)) {
                editor->drag.mode = DragMode::Gutter;
                editor->drag.start_row = anchor_row;
                editor->drag.base_ranges.clear();
                editor->drag.last_x = info->x;
                editor->drag.last_y = info->y;
                editor->drag.ctrl_remove = false;
                editor->selection.headings.clear();
                set_single_row_range(*editor, anchor_row, anchor_row);
                editor->selection.headings.insert(anchor_row);
                alg_widget_set_focus(self);
                alg_widget_invalidate(self);
                return 1;
            }
            return 0;
        }
    }
    return 0;
}

int32_t CodeEvent::pointer_down_right() const {
    if (info->x >= vp.view_w || info->y >= vp.view_h) return 0;
    return dispatch_code_context_menu(self, *editor, body, info->x, info->y, false);
}

int32_t CodeEvent::double_click() const {
    dismiss_hover(self, *editor);
    if (!editor->source_mode || info->x >= vp.view_w || info->y >= vp.view_h) return 0;
    bool on_heading = false;
    const int slot = hit_slot_or_heading(*editor, info->y, on_heading);
    if (slot < 0 || slot >= static_cast<int>(editor->visible.size())) return 0;
    const auto bounds = row_rect(*editor, body, slot);
    const int row = editor->visible[static_cast<size_t>(slot)];
    if (on_heading || body.y + info->y >= bounds.y + bounds.h) return 0;
    if (info->x < 22.0f) {
        // 最左侧标记栏双击切换断点（单击与拖拽始终保留给行选/多选）
        reset_drag_state(*editor);
        const int handled = editor->gutter_click
            ? editor->gutter_click(self, row, ALGUI_CODE_GUTTER_MARKS, editor->gutter_user) : 0;
        if (!handled) {
            toggle_row_flag(self, *editor, row, ALGUI_CODE_ROW_BREAKPOINT);
        }
        return 1;
    }
    if (editor->number_gutter > 0.0f && info->x >= 22.0f && info->x < 22.0f + editor->number_gutter) {
        // 行号双击：若为子程序头或流程块头则选中整个子程序或流程块
        reset_drag_state(*editor);
        select_block_or_sub_at(self, *editor, row);
        return 1;
    }
    const float fixed = 22.0f + editor->number_gutter + editor->fold_gutter;
    if (info->x < fixed) return 0;
    const float x = body.x + info->x;
    const auto& cells = editor->rows[static_cast<size_t>(row)];
    const auto kind = editor->declarations[static_cast<size_t>(row)].kind;
    if (kind != Declaration::None) {
        // 双击复选格或标志格时与 PointerDown 去重，其余声明格不双击选词。
        for (int c = 0; c < static_cast<int>(cells.size()); ++c) {
            const auto rect = cell_rect(*editor, body, row, c);
            if (x >= rect.x && x < rect.x + rect.w) {
                int anchor_row = row;
                int anchor_col = c;
                alg_rect anchor_rect = rect;
                resolve_attr_host_cell(*editor, body, row, c, anchor_row, anchor_col, anchor_rect);
                const auto& anchor_cells = editor->rows[static_cast<size_t>(anchor_row)];
                if (is_flag_cell(*editor, anchor_row, anchor_col) &&
                    static_cast<size_t>(anchor_col) < anchor_cells.size() &&
                    anchor_cells[static_cast<size_t>(anchor_col)].editable) {
                    if (editor->flag_toggled_on_press) return 1;
                    const int clicked_sub = flag_sub_from_local_x(*editor, anchor_row, anchor_col, x - anchor_rect.x);
                    if (editor->self_focused && is_active_flag_cell(*editor) &&
                        editor->active_row == anchor_row &&
                        editor->active_col == anchor_col &&
                        editor->active_flag_sub == clicked_sub) {
                        return toggle_flag_cell(self, *editor, anchor_row, anchor_col, clicked_sub) ? 1 : 0;
                    }
                    focus_flag_cell(self, *editor, anchor_row, anchor_col, clicked_sub);
                    return 1;
                }
                if (editor->cell_activate_cb &&
                    editor->cell_activate_cb(self, anchor_row, anchor_col, 1, editor->cell_activate_user)) {
                    return 1;
                }
                return 0;
            }
        }
        return 0;
    }
    // 语句行：浏览态双击直接进入行内编辑并选中点击处完整词
    if (cells.empty()) return 0;
    const auto rect = cell_rect(*editor, body, row, 0);
    const bool stmt_indent_hit = (x < rect.x && rect.w > 0.0f);
    if (!((x >= rect.x && x < rect.x + rect.w) || stmt_indent_hit)) return 0;
    if (editor->row >= 0 || editor->editing_param) {
        finish(self, *editor, true, false);
        if (editor->layout_dirty) sync_view(self, *editor, body);
        if (row >= static_cast<int>(editor->rows.size())) return 0;
    }
    reset_drag_state(*editor);
    clear_row_selection(*editor);
    editor->active_row = row;
    editor->active_col = 0;
    const alg_rect fresh_rect = cell_rect(*editor, body, row, 0);
    const float local_x = stmt_indent_hit ? 0.0f : (x - fresh_rect.x - cell_padding(*editor, row));
    bool started = false;
    if (is_synthetic_blank_landing(*editor, row)) {
        started = materialize_blank_landing(self, *editor, row, true);
    } else {
        started = begin(self, *editor, fresh_rect, row, 0, local_x);
    }
    if (started) {
        reset_drag_state(*editor);
        select_easy_word_in_input(self, *editor, local_x);
        return 1;
    }
    return 0;
}

int32_t CodeEvent::key_down() const {
    return handle_code_editor_key_down(self, *editor, info, body);
}

int32_t CodeEvent::text_input() const {
    return handle_code_editor_text_input(self, *editor, info);
}

int32_t CodeEvent::cursor_query() const {
    if ((vertical && vp.in_bar_zone(true, vbar, info->x, info->y)) ||
        (horizontal && vp.in_bar_zone(false, hbar, info->x, info->y))) {
        return ALG_CURSOR_ARROW;
    }
    if (editor->source_mode) {
        if (info->x < 22.0f + editor->number_gutter) {
            return ALG_CURSOR_RIGHT_ARROW;
        }
        const float fold_start = 22.0f + editor->number_gutter;
        const float strip_w = param_gutter_strip_w(*editor);
        if (info->x >= fold_start && info->x < fold_start + strip_w) {
            const int slot = slot_at_doc_y(*editor, info->y + vp.y);
            if (slot >= 0 && slot < static_cast<int>(editor->visible.size())) {
                const int r = editor->visible[static_cast<size_t>(slot)];
                const auto bounds = row_rect(*editor, body, slot);
                if (body.y + info->y < bounds.y + bounds.h) {
                    if (editor->fold_gutter > 0.0f && is_foldable_row(*editor, r)) return ALG_CURSOR_HAND;
                    alg_rect tr{};
                    if (param_toggle_rect_of(*editor, body, r, tr)) return ALG_CURSOR_HAND;
                } else if (const auto pt = editor->param_tables.find(r); pt != editor->param_tables.end()) {
                    const ParamHitResult hit = hit_test_param_table(
                        *editor, body, pt->second, body.x + info->x, body.y + info->y);
                    if (hit.kind == ParamHitResult::Kind::Toggle) return ALG_CURSOR_HAND;
                }
            }
            return ALG_CURSOR_ARROW;
        }
        if (info->x < fold_start + editor->fold_gutter) return ALG_CURSOR_ARROW;
        if (editor->ctrl_link_active) {
            const float px = body.x + info->x;
            const float py = body.y + info->y;
            if (px >= editor->ctrl_link_rect.x - 1.0f &&
                px <= editor->ctrl_link_rect.x + editor->ctrl_link_rect.w + 1.0f &&
                py >= editor->ctrl_link_rect.y &&
                py <= editor->ctrl_link_rect.y + editor->ctrl_link_rect.h) {
                return ALG_CURSOR_HAND;
            }
        }
        bool on_heading = false;
        const int slot = hit_slot_or_heading(*editor, info->y, on_heading);
        if (slot >= 0 && slot < static_cast<int>(editor->visible.size())) {
            const int r = editor->visible[static_cast<size_t>(slot)];
            const auto bounds = row_rect(*editor, body, slot);
            if (on_heading) return ALG_CURSOR_ARROW;
            if (body.y + info->y >= bounds.y + bounds.h) {
                if (const auto pt = editor->param_tables.find(r); pt != editor->param_tables.end()) {
                    const ParamHitResult hit = hit_test_param_table(
                        *editor, body, pt->second, body.x + info->x, body.y + info->y);
                    if (hit.kind == ParamHitResult::Kind::Toggle) return ALG_CURSOR_HAND;
                    if (hit.kind == ParamHitResult::Kind::ValueCell || hit.kind == ParamHitResult::Kind::KeyCell)
                        return ALG_CURSOR_TEXT;
                }
                if (slot == static_cast<int>(editor->visible.size()) - 1 &&
                    static_cast<size_t>(r) < editor->declarations.size()) {
                    const auto last_kind = editor->declarations[static_cast<size_t>(r)].kind;
                    if (last_kind == Declaration::None || last_kind == Declaration::Sub ||
                        last_kind == Declaration::Param || last_kind == Declaration::Local) {
                        return ALG_CURSOR_TEXT;
                    }
                }
                return ALG_CURSOR_ARROW;
            }
            if (static_cast<size_t>(r) < editor->declarations.size() &&
                editor->declarations[static_cast<size_t>(r)].kind != Declaration::None) {
                const float px = body.x + info->x;
                const float tw = declaration_table_width(*editor, r);
                if (px < bounds.x || px >= bounds.x + tw) return ALG_CURSOR_ARROW;
                const auto& cells = editor->rows[static_cast<size_t>(r)];
                for (int c = 0; c < static_cast<int>(cells.size()); ++c) {
                    const auto cr = cell_rect(*editor, body, r, c);
                    if (px >= cr.x && px < cr.x + cr.w) {
                        if (!cells[static_cast<size_t>(c)].editable) return ALG_CURSOR_ARROW;
                        if (is_flag_cell(*editor, r, c))
                            return ALG_CURSOR_HAND;
                        const auto dkind = editor->declarations[static_cast<size_t>(r)].kind;
                        if (is_decl_value_column(dkind, c)) {
                            const auto v = trim_source(cells[static_cast<size_t>(c)].text);
                            if (v.size() >= 2 && v.front() == '<' && v.back() == '>') return ALG_CURSOR_HAND;
                        }
                        return ALG_CURSOR_TEXT;
                    }
                }
                return ALG_CURSOR_ARROW;
            }
        }
        return ALG_CURSOR_TEXT;
    }
    return -1;
}

int32_t CodeEvent::pointer_move() const {
    if (vp.set_hot((vertical && vp.in_bar_zone(true, vbar, info->x, info->y)) ||
                   (horizontal && vp.in_bar_zone(false, hbar, info->x, info->y))))
        alg_widget_request_frame(self, 8);
    if (editor->drag.mode != DragMode::None) {
        dismiss_hover(self, *editor);
        update_active_drag(self, *editor, body, info->x, info->y);
        if (info->y < 0.0f || info->y >= vp.view_h) {
            alg_widget_request_frame(self, 16);
        }
        return 1;
    }
    if (!vp.dragging) {
        arm_hover_at(self, *editor, body, info->x, info->y);
        update_ctrl_link_hover(self, *editor, body, info->x, info->y,
                               info->ctrl != 0 && !info->shift && !info->alt);
    } else {
        dismiss_hover(self, *editor);
        clear_ctrl_link_hover(self, *editor);
    }
    int next_hover_fold = -1;
    int next_hover_param = -1;
    ParamPath next_hover_param_path;
    if (editor->source_mode && !vp.dragging && info->y >= 0.0f && info->y < vp.view_h) {
        const float fold_start = 22.0f + editor->number_gutter;
        const float strip_w = param_gutter_strip_w(*editor);
        const int slot = slot_at_doc_y(*editor, info->y + vp.y);
        if (slot >= 0 && slot < static_cast<int>(editor->visible.size())) {
            const int r = editor->visible[static_cast<size_t>(slot)];
            const auto bounds = row_rect(*editor, body, slot);
            if (body.y + info->y < bounds.y + bounds.h) {
                if (info->x >= fold_start && info->x < fold_start + strip_w) {
                    if (editor->fold_gutter > 0.0f && is_foldable_row(*editor, r)) {
                        next_hover_fold = r;
                    } else {
                        alg_rect tr{};
                        if (param_toggle_rect_of(*editor, body, r, tr)) next_hover_param = r;
                    }
                }
            } else if (const auto pt = editor->param_tables.find(r); pt != editor->param_tables.end()) {
                const ParamHitResult hit = hit_test_param_table(
                    *editor, body, pt->second, body.x + info->x, body.y + info->y);
                if (hit.kind == ParamHitResult::Kind::Toggle) {
                    next_hover_param = r;
                    next_hover_param_path = hit.path;
                }
            }
        }
    }
    if (next_hover_fold != editor->hover_fold_row ||
        next_hover_param != editor->hover_param_toggle_row ||
        next_hover_param_path != editor->hover_param_toggle_path) {
        editor->hover_fold_row = next_hover_fold;
        editor->hover_param_toggle_row = next_hover_param;
        editor->hover_param_toggle_path = std::move(next_hover_param_path);
        alg_widget_invalidate(self);
    }
    if (!vp.dragging) return 0;
    vp.drag_to(vp.dragging == 1, vp.dragging == 1 ? vbar : hbar, vp.dragging == 1 ? info->y : info->x);
    sync_input(self, *editor, body);
    alg_widget_invalidate(self);
    return 1;
}

int32_t CodeEvent::pointer_up() const {
    const bool finish_gutter = (editor->drag.mode == DragMode::Gutter);
    const bool finish_cross = (editor->drag.mode == DragMode::Cell && editor->drag.crossed_row);
    reset_drag_state(*editor);
    editor->flag_toggled_on_press = false;
    vp.dragging = 0;
    vp.release_bar_press();
    if (finish_cross) {
        finish(self, *editor, true, true, false, true);
        alg_widget_invalidate(self);
    }
    if ((finish_gutter || finish_cross) && editor->gutter_click && editor->active_row >= 0) {
        editor->gutter_click(self, editor->active_row, ALGUI_CODE_GUTTER_LINE_NUM, editor->gutter_user);
    }
    return 1;
}

int32_t CodeEvent::focus_in() const {
    editor->self_focused = true;
    if (is_active_flag_cell(*editor)) {
        editor->flag_caret_phase_ms = 0.0f;
        editor->flag_caret_on = true;
        alg_widget_request_frame(self, 530.0f);
    }
    alg_widget_invalidate(self);
    return 1;
}

int32_t CodeEvent::focus_out() const {
    editor->self_focused = false;
    editor->flag_caret_on = true;
    editor->flag_caret_phase_ms = 0.0f;
    alg_widget_invalidate(self);
    return 1;
}

int32_t CodeEvent::pointer_leave() const {
    dismiss_hover(self, *editor);
    clear_ctrl_link_hover(self, *editor);
    if (editor->hover_fold_row != -1 || editor->hover_param_toggle_row != -1 ||
        !editor->hover_param_toggle_path.empty()) {
        editor->hover_fold_row = -1;
        editor->hover_param_toggle_row = -1;
        editor->hover_param_toggle_path.clear();
        alg_widget_invalidate(self);
    }
    vp.set_hot(false);
    vp.release_bar_press();
    alg_widget_request_frame(self, 8);
    return 0;
}

int32_t CodeEvent::tick() const {
    const float dt = std::max(0.0f, info->delta);
    const bool vp_anim = vp.tick(dt);
    bool need_paint = vp_anim;
    const bool edge_drag = (editor->drag.mode != DragMode::None || editor->drag.cross_row) &&
                           (editor->drag.last_y < 0.0f || editor->drag.last_y >= vp.view_h);
    if (edge_drag) {
        editor->drag.autoscroll_accum_ms += dt;
        if (editor->drag.autoscroll_accum_ms >= 32.0f) {
            editor->drag.autoscroll_accum_ms = 0.0f;
            const float dir = editor->drag.last_y < 0.0f ? -1.0f : 1.0f;
            const float before_y = vp.y;
            vp.y += dir * std::max(12.0f, vp.step);
            vp.clamp();
            if (vp.y != before_y) {
                update_active_drag(self, *editor, body, editor->drag.last_x, editor->drag.last_y);
            }
        }
        need_paint = true;
    }
    bool need_hover_tick = false;
    const float hover_target_ms = std::clamp(
        alg_widget_style_number(self, ALGUI_CODE_HOVER_DWELL_MS, 700.0f, ALG_STATE_NORMAL),
        50.0f, 5000.0f);
    if (editor->hover_pending && editor->hover_cb) {
        editor->hover_dwell_ms = std::chrono::duration<float, std::milli>(
            std::chrono::steady_clock::now() - editor->hover_since).count();
        if (editor->hover_dwell_ms >= hover_target_ms) {
            editor->hover_pending = false;
            editor->hover_dwell_ms = 0.0f;
            algui_code_hover_info hi{};
            if (code_editor_hit_test_local(self, *editor, body,
                                           editor->hover_local_x, editor->hover_local_y, hi)) {
                editor->hover_active = true;
                editor->hover_active_row = hi.row;
                editor->hover_active_col = hi.column;
                editor->hover_active_heading = hi.on_heading;
                editor->hover_active_tag = hi.heading_utf8;
                editor->hover_active_x = editor->hover_local_x;
                editor->hover_active_y = editor->hover_local_y;
                editor->hover_cb(self, &hi, editor->hover_user);
            }
        } else {
            need_hover_tick = true;
        }
    }
    const bool need_flag_blink = editor->self_focused && is_active_flag_cell(*editor);
    float flag_next_ms = 530.0f;
    if (need_flag_blink) {
        editor->flag_caret_phase_ms += dt;
        if (editor->flag_caret_phase_ms >= 530.0f) {
            const int toggles = static_cast<int>(editor->flag_caret_phase_ms / 530.0f);
            editor->flag_caret_phase_ms -= static_cast<float>(toggles) * 530.0f;
            if ((toggles & 1) != 0) {
                editor->flag_caret_on = !editor->flag_caret_on;
                need_paint = true;
            }
        }
        flag_next_ms = std::max(16.0f, 530.0f - editor->flag_caret_phase_ms);
    }
    if (!need_paint && !need_hover_tick && !need_flag_blink) return 0;
    if (need_paint) alg_widget_invalidate(self);
    const float next_ms = edge_drag ? 16.0f
                        : vp_anim ? 8.0f
                        : need_hover_tick ? std::min(flag_next_ms, std::max(1.0f, hover_target_ms - editor->hover_dwell_ms))
                        : flag_next_ms;
    alg_widget_request_frame(self, next_ms);
    return 1;
}

int32_t ALG_CALL code_proc(alg_widget self, int32_t event, const alg_widget_event_info* info, void*) {
    auto* editor = static_cast<CodeEditor*>(alg_widget_user_data(self));
    if (!editor) return 0;
    if (event == ALG_WE_INIT) {
        new (editor) CodeEditor{};
        editor->self_widget = self;
        alg_widget_set_clip_children(self, 1);
        return 1;
    }
    if (event == ALG_WE_DESTROY) {
        editor->hover_cb = nullptr;
        editor->hover_user = nullptr;
        editor->context_menu_cb = nullptr;
        editor->context_menu_user = nullptr;
        editor->input.disconnect();
        editor->~CodeEditor();
        return 1;
    }
    const alg_rect body = alg_widget_get_bounds(self);
    sync_view(self, *editor, body);
    const CodeEvent e{self, editor, info, body};
    switch (event) {
        case ALG_WE_PAINT: return e.paint();
        case ALG_WE_WHEEL: return e.wheel();
        case ALG_WE_POINTER_DOWN: return e.pointer_down();
        case ALG_WE_POINTER_DOWN_RIGHT: return e.pointer_down_right();
        case ALG_WE_DOUBLE_CLICK: return e.double_click();
        case ALG_WE_KEY_DOWN: return e.key_down();
        case ALG_WE_TEXT_INPUT: return e.text_input();
        case ALG_WE_CURSOR_QUERY: return e.cursor_query();
        case ALG_WE_POINTER_MOVE: return e.pointer_move();
        case ALG_WE_POINTER_UP: return e.pointer_up();
        case ALG_WE_FOCUS_IN: return e.focus_in();
        case ALG_WE_FOCUS_OUT: return e.focus_out();
        case ALG_WE_POINTER_LEAVE: return e.pointer_leave();
        case ALG_WE_TICK: return e.tick();
        default:
            return 0;
    }
}

} // namespace

void update_active_drag(alg_widget self, CodeEditor& editor, const alg_rect& body, float local_x, float local_y) {
    editor.drag.last_x = local_x;
    editor.drag.last_y = local_y;
    const int target_row = row_at_local_y(editor, local_y);
    if (target_row < 0) return;

    if (editor.drag.mode == DragMode::Gutter) {
        const int anchor = editor.drag.start_row >= 0 ? editor.drag.start_row : target_row;
        if (!editor.drag.base_ranges.empty() || editor.drag.ctrl_remove) {
            editor.selection.ranges = editor.drag.base_ranges;
            if (editor.drag.ctrl_remove) remove_row_range(editor, anchor, target_row);
            else add_row_range(editor, anchor, target_row);
            editor.selection.anchor = anchor;
            editor.selection.focus = target_row;
        } else {
            set_single_row_range(editor, anchor, target_row);
        }
        editor.active_row = target_row;
        editor.active_col = 0;
        alg_widget_invalidate(self);
        return;
    }

    if (editor.drag.mode == DragMode::Cell) {
        if (editor.drag.start_row < 0) return;
        if (target_row != editor.drag.start_row &&
            can_drag_select_row(editor, editor.drag.start_row) &&
            can_drag_select_row(editor, target_row)) {
            editor.drag.crossed_row = true;
            set_single_row_range(editor, editor.drag.start_row, target_row);
            editor.active_row = target_row;
            sync_input_style(self, editor, true);
            alg_widget_invalidate(self);
            return;
        }
        if (editor.drag.crossed_row) {
            editor.drag.crossed_row = false;
            clear_row_selection(editor);
            editor.active_row = editor.drag.start_row;
            sync_input_style(self, editor, true);
        }
        if (editor.row == editor.drag.start_row && editor.input.widget) {
            const alg_rect rect = cell_rect(editor, body, editor.drag.start_row, editor.drag.start_col);
            const float rel_x = (body.x + local_x) - rect.x - cell_padding(editor, editor.drag.start_row);
            const char* raw = alg_widget_get_text(editor.input.widget);
            const std::string cur = raw ? raw : "";
            const int32_t cur_cp = edit_caret_at_x(self, cur, rel_x);
            algui_edit_box_set_selection(editor.input.widget, editor.drag.anchor_cp, cur_cp);
            notify_caret_change(self, editor);
        }
        alg_widget_invalidate(self);
        return;
    }

    if (editor.drag.cross_row && editor.drag.start_row >= 0 &&
        can_drag_select_row(editor, editor.drag.start_row) &&
        can_drag_select_row(editor, target_row)) {
        set_single_row_range(editor, editor.drag.start_row, target_row);
        editor.active_row = target_row;
        alg_widget_invalidate(self);
    }
}

} // namespace algui::code_editor

using namespace algui::code_editor;

alg_widget make_code_editor_bar(alg_widget host, bool vertical) {
    auto* editor = code_of(host);
    return editor ? algui::extras::bind_scrollbar(host, editor->viewport, vertical) : 0;
}

int32_t algui_code_editor_register(alg_engine engine) {
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = ALGUI_CLASS_CODE_EDITOR;
    cls.user_data_size = sizeof(CodeEditor);
    cls.flags = ALG_WCF_INTERACTIVE | ALG_WCF_FOCUSABLE;
    cls.cursor = ALG_CURSOR_ARROW;
    cls.proc = code_proc;
    return algui_register_scroll_host(engine, &cls, &make_code_editor_bar);
}
