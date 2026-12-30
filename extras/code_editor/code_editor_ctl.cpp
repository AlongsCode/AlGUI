#include "code_editor_internal.h"

#include "../base/edit_line.h"
#include "../shared/abi_size.h"

#include <climits>
#include <cmath>
#include <cstring>
#include <iterator>
#include <new>
#include <utility>

namespace algui::code_editor {

namespace {

bool handle_editor_ctrl_text(alg_widget self, CodeEditor& editor, const char* text_utf8,
                             int32_t shift, int32_t ctrl, int32_t alt, bool edit_mode) {
    if (consume_suppressed_ctrl_char(editor, text_utf8, ctrl, alt)) return true;
    if (!ctrl || alt || !text_utf8 || !text_utf8[0]) return false;
    const unsigned char ch = static_cast<unsigned char>(text_utf8[0]);
    // 区分 Backspace、Tab、LF、CR 和 Ctrl+H、Ctrl+I、Ctrl+J、Ctrl+M。
    if (ch == 0x08u || ch == 0x09u || ch == 0x0Au || ch == 0x0Du) return true;
    int32_t mapped_kc = 0;
    if (ch >= 0x01u && ch <= 0x1Au) mapped_kc = 'A' + static_cast<int32_t>(ch - 1);
    else if (ch == 0x1Fu || ch == '/') mapped_kc = '/';
    else if (ch == '=' || ch == '+') mapped_kc = '=';
    if (mapped_kc == 0) return false;
    const bool handled = handle_editor_shortcuts(self, editor, ALG_KEY_NONE, mapped_kc, shift, ctrl, alt, edit_mode);
    editor.suppress_ctrl_char = 0;
    return handled;
}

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
                is_flag_cell_kind(editor->declarations[static_cast<size_t>(anchor_row)].kind, anchor_col) &&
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
                if (is_flag_cell_kind(editor->declarations[static_cast<size_t>(anchor_row)].kind, anchor_col) &&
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
    dismiss_hover(self, *editor);
    clear_ctrl_link_hover(self, *editor);
    const bool is_shift_f10 = (info->key_code == 0x79 || info->key_code == 0xFFC7) &&
                              info->shift && !info->ctrl && !info->alt;
    const bool is_apps_key = (info->key_code == 0x5D || info->key_code == 0xFF67) &&
                             !info->shift && !info->ctrl && !info->alt;
    if ((is_shift_f10 || is_apps_key) && editor->context_menu_cb) {
        return dispatch_code_context_menu(self, *editor, body, -1.0f, -1.0f, true);
    }
    if (handle_editor_shortcuts(self, *editor, info->key, info->key_code,
                                info->shift, info->ctrl, info->alt, false)) {
        return 1;
    }
    if (editor->visible.empty()) return 0;
    const int cur_row = editor->active_row >= 0 ? editor->active_row : editor->visible.front();
    const float step = std::max(1.0f, vp.step);
    const int page = std::max(1, static_cast<int>(vp.view_h / step) - 2);
    const auto move_row = [&](int target_row) {
        if (target_row < 0) return;
        if (info->shift) {
            const int anchor = editor->selection.anchor >= 0 ? editor->selection.anchor : cur_row;
            set_single_row_range(*editor, anchor, target_row);
        } else {
            clear_row_selection(*editor);
        }
        editor->active_row = target_row;
        editor->active_flag_sub = 0;
        if (!info->shift && is_active_flag_cell(*editor)) {
            editor->flag_caret_phase_ms = 0.0f;
            editor->flag_caret_on = true;
            if (editor->self_focused) alg_widget_request_frame(self, 530.0f);
        }
        scroll_row_into_view(self, *editor, target_row);
        alg_widget_invalidate(self);
    };
    if (info->alt) return 0;
    switch (info->key) {
        case ALG_KEY_UP:
            move_row(step_visible_row(*editor, cur_row, -1));
            return 1;
        case ALG_KEY_DOWN:
            move_row(step_visible_row(*editor, cur_row, 1));
            return 1;
        case ALG_KEY_PAGE_UP:
            move_row(step_visible_row(*editor, cur_row, -page));
            return 1;
        case ALG_KEY_PAGE_DOWN:
            move_row(step_visible_row(*editor, cur_row, page));
            return 1;
        case ALG_KEY_HOME:
            move_row(editor->visible.front());
            return 1;
        case ALG_KEY_END:
            move_row(editor->visible.back());
            return 1;
        case ALG_KEY_LEFT:
        case ALG_KEY_RIGHT: {
            const int ncols = static_cast<int>(editor->rows[static_cast<size_t>(cur_row)].size());
            if (ncols > 0) {
                const int dir = (info->key == ALG_KEY_LEFT) ? -1 : 1;
                const auto kind = editor->source_mode
                    ? editor->declarations[static_cast<size_t>(cur_row)].kind : Declaration::None;
                if (is_active_flag_cell(*editor) && kind == Declaration::Param && editor->active_col == 2) {
                    const int next_sub = editor->active_flag_sub + dir;
                    if (next_sub >= 0 && next_sub < 3) {
                        focus_flag_cell(self, *editor, cur_row, 2, next_sub);
                        return 1;
                    }
                }
                clear_row_selection(*editor);
                const int next_col = std::clamp(editor->active_col + dir, 0, ncols - 1);
                if (editor->source_mode && is_flag_cell_kind(kind, next_col) &&
                    editor->rows[static_cast<size_t>(cur_row)][static_cast<size_t>(next_col)].editable) {
                    const int sub = (dir < 0) ? (flag_sub_count(kind, next_col) - 1) : 0;
                    focus_flag_cell(self, *editor, cur_row, next_col, sub);
                    return 1;
                }
                editor->active_row = cur_row;
                editor->active_col = next_col;
                editor->active_flag_sub = 0;
                alg_widget_invalidate(self);
            }
            return 1;
        }
        case ALG_KEY_TAB:
            if (!info->ctrl && !info->alt) {
                const bool start_edit = is_active_flag_cell(*editor) ||
                    (editor->active_row >= 0 && !has_row_selection(*editor));
                step_tab_cell(self, *editor, cur_row, editor->active_col, info->shift != 0, start_edit);
                return 1;
            }
            return 0;
        case ALG_KEY_BACKSPACE:
        case ALG_KEY_DELETE: {
            if (editor->source_mode && !info->ctrl && !info->alt) {
                if (has_row_selection(*editor)) {
                    const auto ranges = editor->selection.ranges;
                    if (delete_selected_ranges(self, *editor, ranges)) return 1;
                } else if (is_active_flag_cell(*editor)) {
                    return 1;
                } else if (delete_selected_rows(self, *editor, cur_row, cur_row)) {
                    return 1;
                }
            }
            return 0;
        }
        case ALG_KEY_ENTER: {
            if (is_active_flag_cell(*editor)) {
                if (!editor->readonly) {
                    insert_after_declaration_row_on_enter(self, *editor, cur_row, editor->active_col);
                }
                return 1;
            }
            if (editor->cell_activate_cb &&
                editor->cell_activate_cb(self, cur_row, editor->active_col, 2, editor->cell_activate_user)) {
                return 1;
            }
            if (is_synthetic_blank_landing(*editor, cur_row)) {
                (void)materialize_blank_landing(self, *editor, cur_row, true);
            } else {
                focus_cell(self, *editor, cur_row, editor->active_col, true);
            }
            return 1;
        }
        case ALG_KEY_ESCAPE: {
            if (has_row_selection(*editor)) {
                clear_row_selection(*editor);
                alg_widget_invalidate(self);
                return 1;
            }
            return 0;
        }
        case ALG_KEY_SPACE: {
            if (info->ctrl && is_foldable_row(*editor, cur_row)) {
                algui_code_editor_toggle_fold(self, cur_row);
                return 1;
            }
            if (is_active_flag_cell(*editor)) {
                toggle_flag_cell(self, *editor, cur_row, editor->active_col, editor->active_flag_sub);
                return 1;
            }
            return 0;
        }
        default:
            return 0;
    }
}

int32_t CodeEvent::text_input() const {
    dismiss_hover(self, *editor);
    if (!info->text_utf8 || !info->text_utf8[0]) return 0;
    if (handle_editor_ctrl_text(self, *editor, info->text_utf8,
                                info->shift, info->ctrl, info->alt, false)) {
        return 1;
    }
    if (editor->readonly) return 1;
    if (info->ctrl && !info->alt) return 0;
    // 行选中态下直接打字：若选中语句行则替换选区并落入新行，否则进入单元格编辑
    if (!info->ctrl && !info->alt && !editor->visible.empty()) {
        const unsigned char lead = static_cast<unsigned char>(info->text_utf8[0]);
        if (lead >= 0x20u && lead != 0x7Fu) {
            if (editor->source_mode && has_row_selection(*editor) &&
                replace_row_selection_with_text(self, *editor, info->text_utf8)) {
                return 1;
            }
            if (editor->source_mode && !has_row_selection(*editor) && is_active_flag_cell(*editor)) {
                return 1;
            }
            const int target_row = editor->active_row >= 0 ? editor->active_row : editor->visible.front();
            const int target_col = editor->active_col >= 0 ? editor->active_col : 0;
            if (editor->cell_activate_cb &&
                editor->cell_activate_cb(self, target_row, target_col, 0, editor->cell_activate_user)) {
                return 1;
            }
            if (is_synthetic_blank_landing(*editor, target_row)) {
                (void)materialize_blank_landing(self, *editor, target_row, true);
            } else {
                focus_cell(self, *editor, target_row, target_col, true, 1e6f);
            }
            if (editor->row >= 0 && editor->input.widget) {
                if (alg_window win = alg_widget_window(self)) {
                    alg_window_inject_text(win, info->text_utf8);
                }
                return 1;
            }
        }
    }
    return 0;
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
                        if (is_flag_cell_kind(editor->declarations[static_cast<size_t>(r)].kind, c))
                            return ALG_CURSOR_HAND;
                        const auto dkind = editor->declarations[static_cast<size_t>(r)].kind;
                        if (c == 1 && (dkind == Declaration::Constant || dkind == Declaration::Resource)) {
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

void copy_utf8_field(char* dst, size_t cap, std::string_view src) {
    if (!dst || cap == 0) return;
    const size_t room = cap > 1 ? cap - 1 : 0;
    size_t n = std::min(src.size(), room);
    n = clamp_caret(src, n);
    if (n > 0) std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

bool readonly_code_action(int32_t action) {
    switch (action) {
        case ALGUI_CODE_ACT_FOLD_ENCLOSING:
        case ALGUI_CODE_ACT_UNFOLD_ENCLOSING:
        case ALGUI_CODE_ACT_PREV_SUB:
        case ALGUI_CODE_ACT_NEXT_SUB:
        case ALGUI_CODE_ACT_TOGGLE_BOOKMARK:
        case ALGUI_CODE_ACT_PREV_BOOKMARK:
        case ALGUI_CODE_ACT_NEXT_BOOKMARK:
        case ALGUI_CODE_ACT_TOGGLE_BREAKPOINT:
        case ALGUI_CODE_ACT_CLEAR_ALL_BREAKPOINTS:
        case ALGUI_CODE_ACT_GOTO_EXEC_ROW:
            return true;
        default:
            return false;
    }
}

} // namespace

bool handle_editor_shortcuts(alg_widget self, CodeEditor& editor, int32_t key, int32_t raw_key_code,
                             int32_t shift, int32_t ctrl, int32_t alt, bool edit_mode) {
    editor.suppress_ctrl_char = 0;
    editor.suppress_next_space = false;
    const int32_t norm_kc = normalize_key_code(raw_key_code);
    if (editor.readonly) {
        if (key == ALG_KEY_BACKSPACE || key == ALG_KEY_DELETE || key == ALG_KEY_ENTER ||
            (norm_kc == 0x2D && (!ctrl || shift)) || norm_kc == 0x79) return true;
        const bool copy_or_select = ctrl && !shift && !alt &&
            (norm_kc == 'A' || norm_kc == 'C' || norm_kc == 0x2D);
        const bool navigate = key == ALG_KEY_UP || key == ALG_KEY_DOWN ||
            key == ALG_KEY_LEFT || key == ALG_KEY_RIGHT || norm_kc == 0x78 ||
            norm_kc == 0x71 || norm_kc == 0x75 ||
            (ctrl && !alt && (norm_kc == '=' || norm_kc == '+' || norm_kc == 0xBB ||
                              norm_kc == 0x6B || norm_kc == 0xFFAB));
        if (!copy_or_select && !navigate) return false;
    }
    if (editor.key_code_preview &&
        editor.key_code_preview(self, key, norm_kc, shift, ctrl, alt, editor.key_code_preview_user)) {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        if (key == ALG_KEY_SPACE && !ctrl && !alt) editor.suppress_next_space = true;
        return true;
    }
    if (editor.key_preview &&
        editor.key_preview(self, key, shift, ctrl, alt, editor.key_preview_user)) {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        if (key == ALG_KEY_SPACE && !ctrl && !alt) editor.suppress_next_space = true;
        return true;
    }

    const auto active_row_or_first = [&]() -> int {
        if (edit_mode && editor.row >= 0) return editor.row;
        if (editor.active_row >= 0) return editor.active_row;
        return editor.visible.empty() ? -1 : editor.visible.front();
    };
    const auto active_range = [&](int& lo, int& hi) -> bool {
        if (!edit_mode && has_row_selection(editor)) {
            lo = editor.selection.ranges.front().first;
            hi = editor.selection.ranges.back().last;
            return true;
        }
        const int r = active_row_or_first();
        if (r < 0) return false;
        lo = hi = r;
        return true;
    };

    // Undo / Redo: Ctrl+Z, Alt+Backspace, Ctrl+Y, Ctrl+Shift+Z
    if ((!shift && ctrl && !alt && norm_kc == 'Z') ||
        (!shift && !ctrl && alt && key == ALG_KEY_BACKSPACE)) {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        algui_code_editor_undo(self);
        return true;
    }
    if ((!shift && ctrl && !alt && norm_kc == 'Y') ||
        (shift && ctrl && !alt && norm_kc == 'Z')) {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        algui_code_editor_redo(self);
        return true;
    }
    // Insert param: Ctrl+Shift+A / Ctrl+Alt+P
    if (editor.source_mode &&
        ((shift && ctrl && !alt && norm_kc == 'A') ||
         (!shift && ctrl && alt && norm_kc == 'P'))) {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        insert_param_in_current_sub(self, editor);
        return true;
    }
    // Insert local variable: Ctrl+L
    if (editor.source_mode && !shift && ctrl && !alt && norm_kc == 'L') {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        insert_local_variable_in_current_sub(self, editor);
        return true;
    }
    // Comment (Ctrl+K), Uncomment (Ctrl+M), Toggle comment (Ctrl+/)
    if (editor.source_mode && !shift && ctrl && !alt &&
        (norm_kc == 'K' || norm_kc == 'M' || norm_kc == '/')) {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        const CommentOp op = norm_kc == 'K' ? CommentOp::Comment
                           : norm_kc == 'M' ? CommentOp::Uncomment
                                            : CommentOp::Toggle;
        if (!edit_mode && has_row_selection(editor)) {
            const auto ranges = editor.selection.ranges;
            for (const auto& r : ranges) {
                apply_comment_rows(self, editor, r.first, r.last, op, false);
            }
        } else {
            int lo = -1, hi = -1;
            if (active_range(lo, hi)) {
                apply_comment_rows(self, editor, lo, hi, op, edit_mode);
            }
        }
        return true;
    }
    // Duplicate current row: Ctrl+D
    if (editor.source_mode && !shift && ctrl && !alt && norm_kc == 'D') {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        duplicate_current_row(self, editor, edit_mode);
        return true;
    }
    // 在展开的参数格中只全选该格，其他位置全选整页。
    if (!shift && ctrl && !alt && norm_kc == 'A') {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        if (editor.editing_param && editor.input.widget) {
            algui_edit_box_select_all(editor.input.widget);
            notify_caret_change(self, editor);
        } else {
            select_all_rows(self, editor);
        }
        return true;
    }
    // Copy: Ctrl+C / Ctrl+Insert
    if (!shift && ctrl && !alt && (norm_kc == 'C' || norm_kc == 0x2D)) {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        copy_selection_action(self, editor, edit_mode);
        return true;
    }
    // Cut: Ctrl+X / Shift+Delete
    if ((!shift && ctrl && !alt && norm_kc == 'X') ||
        (shift && !ctrl && !alt && key == ALG_KEY_DELETE)) {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        cut_selection_action(self, editor, edit_mode, true);
        return true;
    }
    // Paste: Ctrl+V / Shift+Insert
    if ((!shift && ctrl && !alt && norm_kc == 'V') ||
        (shift && !ctrl && !alt && norm_kc == 0x2D)) {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        return handle_editor_paste(self, editor, edit_mode);
    }
    // Insert blank row / same-kind declaration before current row: bare Insert
    if (editor.source_mode && !shift && !ctrl && !alt && norm_kc == 0x2D) {
        insert_before_current_row(self, editor);
        return true;
    }
    // Delete current/selected rows: bare F10
    if (editor.source_mode && !shift && !ctrl && !alt && norm_kc == 0x79) {
        delete_selection_action(self, editor, true);
        return true;
    }
    // Commit & validate current line: Shift+Enter
    if (editor.source_mode && shift && !ctrl && !alt && key == ALG_KEY_ENTER) {
        if (edit_mode) {
            finish(self, editor, true, true, false, true);
        } else {
            notify_source_preview(self, editor, 0);
        }
        return true;
    }
    // Insert blank statement row below: Ctrl+Enter
    if (editor.source_mode && !shift && ctrl && !alt && key == ALG_KEY_ENTER) {
        insert_blank_row_below(self, editor);
        return true;
    }
    // Fold / Unfold enclosing block or subprogram: Alt+Left / Alt+Right
    if (!shift && !ctrl && alt && (key == ALG_KEY_LEFT || key == ALG_KEY_RIGHT)) {
        fold_or_unfold_enclosing(self, editor, key == ALG_KEY_LEFT);
        return true;
    }
    // Recursively expand all expandable call arguments on active statement row: Ctrl+=
    if (editor.source_mode && ctrl && !alt &&
        (norm_kc == '=' || norm_kc == '+' || norm_kc == 0xBB || norm_kc == 0x6B || norm_kc == 0xFFAB)) {
        arm_ctrl_char_suppression(editor, norm_kc, ctrl, alt);
        const int r = editor.editing_param ? editor.active_param_row : active_row_or_first();
        if (r >= 0) {
            expand_all_param_paths_recursive(self, editor, r);
        }
        return true;
    }
    // Expand / Collapse call statement parameter sub-table: Alt+Down / Alt+Plus / Alt+Minus
    if (editor.source_mode && !shift && !ctrl && alt) {
        const bool is_plus = (norm_kc == '+' || norm_kc == '=' || norm_kc == 0xBB ||
                              norm_kc == 0x6B || norm_kc == 0xFFAB);
        const bool is_minus = (norm_kc == 0xBD || norm_kc == 0x6D || norm_kc == 0xFFAD
#ifndef _WIN32
                               || norm_kc == '-'
#endif
        );
        if (key == ALG_KEY_DOWN || is_plus || is_minus) {
            if (editor.editing_param && editor.active_param_row >= 0 && !editor.active_param_path.empty()) {
                const int prow = editor.active_param_row;
                const ParamPath ppath = editor.active_param_path;
                const auto pt = editor.param_tables.find(prow);
                const ExpandedParamTable* node = nullptr;
                int leaf_idx = -1;
                if (pt != editor.param_tables.end() &&
                    find_param_table_and_index(pt->second, ppath, node, leaf_idx) &&
                    static_cast<size_t>(leaf_idx) < node->can_expand.size() &&
                    node->can_expand[static_cast<size_t>(leaf_idx)] != 0) {
                    if (key == ALG_KEY_DOWN) toggle_param_path_expand_impl(self, editor, prow, ppath);
                    else set_param_path_expanded_impl(self, editor, prow, ppath, is_plus);
                    return true;
                }
            }
            const int r = editor.editing_param ? editor.active_param_row : active_row_or_first();
            if (r >= 0 && can_expand_call_live(self, editor, r)) {
                if (editor.row >= 0 || editor.editing_param) finish(self, editor, true, true);
                if (key == ALG_KEY_DOWN) algui_code_editor_toggle_param_expand(self, r);
                else algui_code_editor_set_param_expanded(self, r, is_plus ? 1 : 0);
                return true;
            }
        }
    }
    // Breakpoint toggle fallback (F9)
    if (editor.source_mode && !shift && !ctrl && !alt && norm_kc == 0x78) {
        toggle_row_flag(self, editor, active_row_or_first(), ALGUI_CODE_ROW_BREAKPOINT);
        return true;
    }
    // Bookmark toggle fallback (Ctrl+F2 / Ctrl+F6)
    if (editor.source_mode && !shift && ctrl && !alt && (norm_kc == 0x71 || norm_kc == 0x75)) {
        toggle_row_flag(self, editor, active_row_or_first(), ALGUI_CODE_ROW_BOOKMARK);
        return true;
    }
    // Scroll viewport without moving caret: Ctrl+Up / Ctrl+Down
    if (!shift && ctrl && !alt && (key == ALG_KEY_UP || key == ALG_KEY_DOWN)) {
        const alg_rect body = alg_widget_get_bounds(self);
        editor.viewport.y += (key == ALG_KEY_UP ? -editor.viewport.step : editor.viewport.step);
        editor.viewport.clamp();
        sync_input(self, editor, body);
        alg_widget_invalidate(self);
        return true;
    }
    // Jump to previous/next subprogram: Ctrl+Alt+Up / Ctrl+Alt+Down
    if (editor.source_mode && !shift && ctrl && alt && (key == ALG_KEY_UP || key == ALG_KEY_DOWN)) {
        jump_adjacent_sub(self, editor, key == ALG_KEY_UP ? -1 : 1, edit_mode);
        return true;
    }
    return false;
}

void ALG_CALL input_changed(alg_widget input, void* user) {
    auto owner = alg_widget_from_user(user);
    auto* code = code_of(owner);
    if (!code || code->readonly) return;
    dismiss_hover(owner, *code);
    // 实时重绘父代码编辑器以保持活跃编辑行的语法高亮
    alg_widget_invalidate(owner);
    const char* txt = alg_widget_get_text(input);
    if (code->editing_param) {
        sync_param_draft_preview(owner, *code, txt ? txt : "", true);
        notify_caret_change(owner, *code);
        return;
    }
    if (code->source_mode && code->row >= 0 &&
        static_cast<size_t>(code->row) < code->declarations.size() &&
        code->declarations[static_cast<size_t>(code->row)].kind != Declaration::None) {
        sync_live_edit_layout(owner, *code, true);
    }
    if (code->draft && code->row >= 0) {
        code->draft(owner, code->row, code->column, txt ? txt : "", code->draft_user);
    }
    if (code->source_mode && code->preview && code->row >= 0) {
        const auto source = serialize_source(*code, code->row, code->column, txt ? txt : "");
        code->preview(owner, source.c_str(), 0, code->preview_user);
    }
    notify_caret_change(owner, *code);
}

void ALG_CALL input_caret_changed(alg_widget, void* user) {
    auto owner = alg_widget_from_user(user);
    if (auto* code = code_of(owner)) {
        alg_widget_invalidate(owner);
        notify_caret_change(owner, *code);
    }
}

int32_t input_drag(alg_widget input, int32_t phase, float x, float y, int32_t shift, int32_t ctrl, void* user) {
    auto owner = alg_widget_from_user(user);
    auto* code = code_of(owner);
    if (!code || code->editing_param || code->row < 0) return 0;
    const alg_rect ib = alg_widget_get_bounds(input);
    const alg_rect body = alg_widget_get_bounds(owner);
    const float local_x = (ib.x - body.x) + x;
    const float local_y = (ib.y - body.y) + y;
    if (phase == 4) {
        // 内联编辑框双击：先给宿主 cell_activate_cb(trigger=1) 接管机会，接管则关闭内联编辑并吞掉双击。
        dismiss_hover(owner, *code);
        code->pending_auto_close_tail.clear();
        const int edit_row = code->row;
        const int edit_col = code->column;
        if (code->cell_activate_cb && edit_row >= 0 && edit_col >= 0 &&
            code->cell_activate_cb(owner, edit_row, edit_col, 1, code->cell_activate_user)) {
            reset_drag_state(*code);
            if (code->row >= 0) {
                finish(owner, *code, false, true, false, true);
            }
            return 1;
        }
        return 0;
    }
    if (phase == 3) {
        update_ctrl_link_hover(owner, *code, body, local_x, local_y, ctrl != 0 && !shift);
        arm_hover_at(owner, *code, body, local_x, local_y);
        return 0;
    }
    if (phase == 0) {
        dismiss_hover(owner, *code);
        code->pending_auto_close_tail.clear();
        if (ctrl && !shift && code->ctrl_click_cb) {
            algui_code_hover_info hi{};
            if (code_editor_hit_test_local(owner, *code, body, local_x, local_y, hi) &&
                hi.on_heading == 0) {
                clear_ctrl_link_hover(owner, *code);
                if (code->ctrl_click_cb(owner, hi.row, hi.column, hi.byte_offset,
                                        code->ctrl_click_user)) {
                    return 1;
                }
            }
        }
        clear_ctrl_link_hover(owner, *code);
        code->drag.start_row = code->row;
        code->drag.start_col = code->column;
        code->drag.cross_row = false;
        code->drag.last_x = local_x;
        code->drag.last_y = local_y;
        code->drag.autoscroll_accum_ms = 0.0f;
        return 0;
    }
    if (phase == 1) {
        code->drag.last_x = local_x;
        code->drag.last_y = local_y;
        const int target_row = row_at_local_y(*code, local_y);
        if (target_row >= 0 && code->drag.start_row >= 0 && target_row != code->drag.start_row &&
            can_drag_select_row(*code, code->drag.start_row) &&
            can_drag_select_row(*code, target_row)) {
            code->drag.cross_row = true;
            set_single_row_range(*code, code->drag.start_row, target_row);
            code->active_row = target_row;
            if (local_y < 0.0f || local_y >= code->viewport.view_h) {
                alg_widget_request_frame(owner, 16);
            }
            sync_input_style(owner, *code, true);
            alg_widget_invalidate(owner);
            return 1;
        }
        if (code->drag.cross_row) {
            code->drag.cross_row = false;
            clear_row_selection(*code);
            code->active_row = code->drag.start_row;
            sync_input_style(owner, *code, true);
            alg_widget_invalidate(owner);
        }
        return 0;
    }
    if (phase == 2) {
        const bool crossed = code->drag.cross_row;
        code->drag.cross_row = false;
        code->drag.start_row = -1;
        code->drag.autoscroll_accum_ms = 0.0f;
        if (crossed) {
            finish(owner, *code, true, true, false, true);
            alg_widget_invalidate(owner);
            return 1;
        }
        return 0;
    }
    return 0;
}

int32_t input_filter(alg_widget, const char* text_utf8, int32_t shift, int32_t ctrl, int32_t alt, void* user) {
    auto owner = alg_widget_from_user(user);
    auto* code = code_of(owner);
    if (!code || !text_utf8 || !text_utf8[0]) return 0;
    dismiss_hover(owner, *code);
    code->goal_x = -1.0f;
    if (handle_editor_ctrl_text(owner, *code, text_utf8, shift, ctrl, alt, true)) return 1;
    if (code->readonly) return 1;
    if (code->suppress_next_space) {
        code->suppress_next_space = false;
        if (!ctrl && !alt && text_utf8[0] == ' ' && text_utf8[1] == '\0') return 1;
    }
    if (ctrl && !alt) return 0;
    if (code->editing_param) {
        if (!ctrl && !alt && handle_auto_pair(owner, *code, text_utf8)) return 1;
        return 0;
    }
    if (!ctrl && !alt && handle_column_text_input(owner, *code, text_utf8)) return 1;
    return 0;
}

int32_t input_key(alg_widget, int32_t key, int32_t key_code, int32_t shift, int32_t ctrl, int32_t alt, void* user) {
    auto owner = alg_widget_from_user(user);
    auto* code = code_of(owner);
    if (!code) return 0;
    dismiss_hover(owner, *code);
    if (algui_edit_box_preedit(code->input.widget, nullptr, 0)) return 0;
    if (code->editing_param) return parameter_key(owner, code, key, key_code, shift, ctrl, alt);
    if (handle_editor_shortcuts(owner, *code, key, key_code, shift, ctrl, alt, true)) {
        return 1;
    }
    if (key == ALG_KEY_BACKSPACE && !ctrl && !alt && code->source_mode) {
        code->goal_x = -1.0f;
        if (backspace_source_cell(owner, *code)) return 1;
        return 0;
    }
    if (key == ALG_KEY_DELETE && !ctrl && !alt && !shift && code->source_mode) {
        code->goal_x = -1.0f;
        if (delete_source_cell(owner, *code)) return 1;
        return 0;
    }
    if (key == ALG_KEY_ENTER || key == ALG_KEY_ESCAPE) {
        code->goal_x = -1.0f;
        if (key == ALG_KEY_ENTER && code->source_mode) {
            if (enter_source_statement(owner, *code)) return 1;
            if (enter_source_declaration(owner, *code)) return 1;
        }
        finish(owner, *code, key == ALG_KEY_ENTER, true, key == ALG_KEY_ENTER);
        return 1;
    }
    if (code->source_mode && shift && ctrl && !alt &&
        (key == ALG_KEY_HOME || key == ALG_KEY_END) && !code->visible.empty()) {
        const int cur_row = code->row;
        const int target_row = (key == ALG_KEY_HOME) ? code->visible.front() : code->visible.back();
        finish(owner, *code, true, true);
        set_single_row_range(*code, cur_row, target_row);
        code->active_row = target_row;
        scroll_row_into_view(owner, *code, target_row);
        alg_widget_invalidate(owner);
        return 1;
    }
    if (!code->source_mode || ctrl || alt) return 0;
    if ((key == ALG_KEY_LEFT || key == ALG_KEY_RIGHT) && !shift) {
        code->goal_x = -1.0f;
        int32_t s = 0, e = 0;
        algui_edit_box_selection(code->input.widget, &s, &e);
        if (key == ALG_KEY_RIGHT && s == e && !code->pending_auto_close_tail.empty()) {
            const char* raw = alg_widget_get_text(code->input.widget);
            const std::string_view cur = raw ? std::string_view(raw) : std::string_view{};
            const auto b = edit_offsets(cur);
            const size_t idx_c = std::min<size_t>(static_cast<size_t>(std::max(0, s)), b.size() - 1);
            const size_t caret = b[idx_c];
            const std::string_view tail = cur.substr(caret);
            bool stepped_close = false;
            if (tail == code->pending_auto_close_tail && idx_c + 1 < b.size()) {
                const size_t step_len = b[idx_c + 1] - caret;
                const std::string_view ch = tail.substr(0, step_len);
                if (ch == "\"" || ch == "”" || ch == ")" || ch == "]" || ch == "}" ||
                    ch == "）" || ch == "】" || ch == "］" || ch == "｝") {
                    code->pending_auto_close_tail.erase(0, step_len);
                    stepped_close = true;
                }
            }
            if (!stepped_close) code->pending_auto_close_tail.clear();
        } else {
            code->pending_auto_close_tail.clear();
        }
        alg_widget_invalidate(owner);
        const int32_t len = algui_edit_box_length(code->input.widget);
        if (s == e && key == ALG_KEY_LEFT && s == 0) {
            const int cur_row = code->row;
            const int cur_col = code->column;
            if (cur_col > 0 && code->declarations[static_cast<size_t>(cur_row)].kind != Declaration::None) {
                finish(owner, *code, true, true);
                step_tab_cell(owner, *code, cur_row, cur_col, true, true);
                return 1;
            }
            const int prev_row = step_visible_row(*code, cur_row, -1);
            if (prev_row >= 0 && prev_row != cur_row) {
                const size_t rows_before = code->rows.size();
                finish(owner, *code, true, true);
                if (code->rows.size() != rows_before) {
                    sync_view(owner, *code, alg_widget_get_bounds(owner));
                    const int np = step_visible_row(*code, code->active_row, -1);
                    if (np >= 0) focus_cell(owner, *code, np, 0, true, 1e6f);
                } else {
                    focus_cell(owner, *code, prev_row, 0, true, 1e6f);
                }
                return 1;
            }
        } else if (s == e && key == ALG_KEY_RIGHT && s == len) {
            const int cur_row = code->row;
            const int cur_col = code->column;
            const int ncols = static_cast<int>(code->rows[static_cast<size_t>(cur_row)].size());
            if (cur_col + 1 < ncols && code->declarations[static_cast<size_t>(cur_row)].kind != Declaration::None) {
                finish(owner, *code, true, true);
                step_tab_cell(owner, *code, cur_row, cur_col, false, true);
                return 1;
            }
            const int next_row = step_visible_row(*code, cur_row, 1);
            if (next_row >= 0 && next_row != cur_row) {
                const size_t rows_before = code->rows.size();
                finish(owner, *code, true, true);
                if (code->rows.size() != rows_before) {
                    sync_view(owner, *code, alg_widget_get_bounds(owner));
                    if (code->active_row >= 0) focus_cell(owner, *code, code->active_row, 0, true, 0.0f);
                } else {
                    focus_cell(owner, *code, next_row, 0, true, 0.0f);
                }
                return 1;
            }
        }
        return 0;
    }
    if (key == ALG_KEY_UP || key == ALG_KEY_DOWN ||
        key == ALG_KEY_PAGE_UP || key == ALG_KEY_PAGE_DOWN) {
        const int cur_row = code->row;
        const int cur_col = code->column;
        const float step = std::max(1.0f, code->viewport.step);
        const int page = std::max(1, static_cast<int>(code->viewport.view_h / step) - 2);
        const int delta = (key == ALG_KEY_UP) ? -1 :
                          (key == ALG_KEY_DOWN) ? 1 :
                          (key == ALG_KEY_PAGE_UP) ? -page : page;
        if (shift) {
            const size_t rows_before = code->rows.size();
            finish(owner, *code, true, true);
            if (code->rows.size() != rows_before) sync_view(owner, *code, alg_widget_get_bounds(owner));
            const int base_row = (code->rows.size() != rows_before && code->active_row >= 0)
                ? code->active_row : cur_row;
            const int next_row = step_visible_row(*code, base_row, delta);
            if (next_row >= 0) {
                set_single_row_range(*code, base_row, next_row);
                code->active_row = next_row;
                scroll_row_into_view(owner, *code, next_row);
                alg_widget_invalidate(owner);
            }
            return 1;
        }
        // 垂直移动时保留水平像素位置。
        float keep_x = code->goal_x;
        if (keep_x < 0.0f) {
            const char* raw = alg_widget_get_text(code->input.widget);
            const std::string_view tv = raw ? raw : "";
            std::vector<size_t> b;
            std::vector<float> pos;
            if (measure_grapheme_xs(owner, tv, b, pos)) {
                const int32_t c_idx = std::clamp(algui_edit_box_caret(code->input.widget),
                                                 0, static_cast<int32_t>(pos.size()) - 1);
                keep_x = pos[static_cast<size_t>(c_idx)];
            } else {
                keep_x = 0.0f;
            }
        }
        const size_t rows_before = code->rows.size();
        finish(owner, *code, true, true);
        if (code->rows.size() != rows_before) {
            sync_view(owner, *code, alg_widget_get_bounds(owner));
            const int target_row = (delta > 0)
                ? std::clamp(code->active_row, 0, std::max(0, static_cast<int>(code->rows.size()) - 1))
                : step_visible_row(*code, code->active_row, delta);
            if (target_row >= 0) {
                focus_cell(owner, *code, target_row, cur_col, true, keep_x);
                code->goal_x = keep_x;
            }
            return 1;
        }
        const int next_row = step_visible_row(*code, cur_row, delta);
        if (next_row >= 0) {
            focus_cell(owner, *code, next_row, cur_col, true, keep_x);
            code->goal_x = keep_x;
        }
        return 1;
    }
    if (key == ALG_KEY_TAB) {
        code->goal_x = -1.0f;
        const int cur_row = code->row;
        const int cur_col = code->column;
        const size_t rows_before = code->rows.size();
        finish(owner, *code, true, true);
        if (code->rows.size() != rows_before) {
            sync_view(owner, *code, alg_widget_get_bounds(owner));
            const int safe_row = code->rows.empty()
                ? 0 : std::clamp(code->active_row, 0, static_cast<int>(code->rows.size()) - 1);
            step_tab_cell(owner, *code, safe_row, cur_col, shift != 0, true);
        } else {
            step_tab_cell(owner, *code, cur_row, cur_col, shift != 0, true);
        }
        return 1;
    }
    if (key == ALG_KEY_HOME || key == ALG_KEY_END) {
        code->goal_x = -1.0f;
        code->pending_auto_close_tail.clear();
    }
    return 0;
}

void ALG_CALL input_focus(alg_widget, int32_t focused, void* user) {
    auto owner = alg_widget_from_user(user);
    if (!focused) {
        auto* code = code_of(owner);
        if (!code) return;
        if (code->opening_context_menu || algui_popup_top() != 0) return;
        finish(owner, *code, true, false);
    }
}

int32_t ALG_CALL input_context_menu(alg_widget, float wx, float wy, void* user) {
    auto owner = alg_widget_from_user(user);
    auto* code = code_of(owner);
    if (!code) return 0;
    const alg_rect body = alg_widget_get_bounds(owner);
    const bool kb = (wx < 0.0f && wy < 0.0f);
    return dispatch_code_context_menu(owner, *code, body,
                                      kb ? -1.0f : (wx - body.x),
                                      kb ? -1.0f : (wy - body.y), kb);
}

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

int32_t dispatch_code_context_menu(alg_widget self, CodeEditor& editor, const alg_rect& body,
                                   float local_x, float local_y, bool keyboard) {
    dismiss_hover(self, editor);
    if (!editor.context_menu_cb) return 0;
    sync_view(self, editor, body);

    algui_code_context_info ctx{};
    ctx.struct_size = sizeof(ctx);
    ctx.row = -1;
    ctx.column = -1;
    ctx.zone = ALGUI_CODE_CTX_ZONE_CODE;
    ctx.decl_kind = ALGUI_CODE_DECL_NONE;
    ctx.in_param_table = 0;
    ctx.byte_offset = -1;

    if (keyboard) {
        ctx.row = active_or_edit_row(editor);
        ctx.column = editor.row >= 0 ? editor.column : std::max(0, editor.active_col);
        if (editor.row >= 0 && editor.row == ctx.row && editor.column == ctx.column &&
            !editor.editing_param && editor.input.widget) {
            ctx.byte_offset = algui_code_editor_active_caret_byte(self);
        }
        alg_rect cr{};
        if (algui_code_editor_caret_rect(self, &cr)) {
            ctx.window_x = cr.x + 4.0f;
            ctx.window_y = cr.y + cr.h + 2.0f;
        } else {
            ctx.window_x = body.x + 36.0f;
            ctx.window_y = body.y + 36.0f;
        }
        ctx.in_param_table = editor.editing_param ? 1 : 0;
    } else {
        ctx.window_x = body.x + local_x + 2.0f;
        ctx.window_y = body.y + local_y + 2.0f;
        bool on_heading = false;
        const int slot = hit_slot_or_heading(editor, local_y, on_heading);
        if (slot >= 0 && slot < static_cast<int>(editor.visible.size())) {
            const int hit_row = editor.visible[static_cast<size_t>(slot)];
            const auto bounds = row_rect(editor, body, slot);
            ctx.row = hit_row;
            if (editor.source_mode) {
                const float fold_start = 22.0f + editor.number_gutter;
                const float strip_w = param_gutter_strip_w(editor);
                if (local_x < 20.0f) {
                    ctx.zone = ALGUI_CODE_CTX_ZONE_MARKS;
                } else if (editor.number_gutter > 0.0f && local_x >= 22.0f && local_x < fold_start) {
                    ctx.zone = ALGUI_CODE_CTX_ZONE_LINENUM;
                } else if (local_x >= fold_start && local_x < fold_start + std::max(editor.fold_gutter, strip_w)) {
                    ctx.zone = ALGUI_CODE_CTX_ZONE_FOLD;
                } else if (on_heading) {
                    ctx.zone = ALGUI_CODE_CTX_ZONE_HEADING;
                } else if (body.y + local_y >= bounds.y + bounds.h) {
                    if (editor.param_tables.count(hit_row)) ctx.in_param_table = 1;
                }
            }

            const float px = body.x + local_x;
            const auto& cells = editor.rows[static_cast<size_t>(hit_row)];
            ctx.column = 0;
            if (ctx.zone == ALGUI_CODE_CTX_ZONE_CODE && !ctx.in_param_table && cells.size() > 1) {
                for (int c = 0; c < static_cast<int>(cells.size()); ++c) {
                    const auto cr = cell_rect(editor, body, hit_row, c);
                    if (px >= cr.x && px < cr.x + cr.w) {
                        ctx.column = c;
                        break;
                    }
                }
            }

            if (ctx.zone == ALGUI_CODE_CTX_ZONE_CODE && !ctx.in_param_table) {
                algui_code_hover_info hi{};
                hi.struct_size = sizeof(hi);
                if (code_editor_hit_test_local(self, editor, body, local_x, local_y, hi) &&
                    hi.on_heading == 0 && hi.row == hit_row && hi.column == ctx.column) {
                    ctx.byte_offset = hi.byte_offset;
                }
            }

            // 右键点击选区外时移动活动光标，保留原选区。
            bool inside_existing_sel = is_row_selected(editor, hit_row);
            if (!inside_existing_sel && editor.row == hit_row && editor.input.widget && !editor.editing_param) {
                int32_t s = 0, e = 0;
                algui_edit_box_selection(editor.input.widget, &s, &e);
                if (s != e) inside_existing_sel = true;
            }
            if (!inside_existing_sel) {
                if (editor.row >= 0 && (editor.row != hit_row || editor.column != ctx.column ||
                                        ctx.zone != ALGUI_CODE_CTX_ZONE_CODE)) {
                    finish(self, editor, true, false);
                }
                clear_row_selection(editor);
                editor.active_row = hit_row;
                editor.active_col = std::max(0, ctx.column);
                alg_widget_invalidate(self);
            }
        }
    }

    if (ctx.row >= 0 && editor.source_mode &&
        static_cast<size_t>(ctx.row) < editor.declarations.size()) {
        ctx.decl_kind = static_cast<int32_t>(editor.declarations[static_cast<size_t>(ctx.row)].kind);
    }

    bool has_sel = has_row_selection(editor);
    if (!has_sel && editor.row >= 0 && editor.input.widget) {
        int32_t s = 0, e = 0;
        algui_edit_box_selection(editor.input.widget, &s, &e);
        if (s != e) has_sel = true;
    }
    ctx.has_selection = has_sel ? 1 : 0;

    editor.opening_context_menu = true;
    const int32_t handled = editor.context_menu_cb(self, &ctx, editor.context_menu_user);
    editor.opening_context_menu = false;
    return handled ? 1 : 0;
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

int32_t ALG_CALL algui_code_editor_register_block(alg_widget widget, int32_t kind, const char* start,
                                                  const char* end, const char* branch, const char* fallback) {
    auto* editor = code_of(widget);
    if (!editor || !start || !*start || !end || !*end) return 0;
    SourceBlock rule{kind, start, end, branch ? branch : "", fallback ? fallback : ""};
    if (kind < ALGUI_CODE_BLOCK_IF || kind > ALGUI_CODE_BLOCK_SWITCH ||
        (kind == ALGUI_CODE_BLOCK_SWITCH) != !rule.branch.empty() ||
        (kind == ALGUI_CODE_BLOCK_LOOP && !rule.fallback.empty())) return 0;
    std::unordered_set<std::string_view> used{
        "版本", "支持库", "程序集", "程序集变量", "子程序", "参数", "局部变量",
        "全局变量", "数据类型", "成员", "DLL命令", "DLL库", "DLL入口", "DLL参数",
        "常量", "图片资源", "声音资源"};
    for (const auto* name : {&rule.start, &rule.end, &rule.branch, &rule.fallback}) {
        if (name->empty()) continue;
        SourceRole role;
        if (name->find_first_of(".,() \r\n\t") != name->npos || name->find("（") != name->npos ||
            name->find("）") != name->npos || source_marker(*editor, *name, role) ||
            !used.insert(*name).second) return 0;
    }
    editor->source_blocks.push_back(std::move(rule));
    alg_widget_invalidate(widget);
    return 1;
}

void ALG_CALL algui_code_editor_set_readonly(alg_widget widget, int32_t readonly) {
    auto* editor = code_of(widget);
    if (!editor || editor->readonly == (readonly != 0)) return;
    if (editor->row >= 0 || editor->editing_param) finish(widget, *editor, true, false);
    editor->readonly = readonly != 0;
    if (editor->input.widget) algui_edit_box_set_readonly(editor->input.widget, readonly);
    reset_drag_state(*editor);
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_code_editor_readonly(alg_widget widget) {
    const auto* editor = code_of(widget);
    return editor && editor->readonly;
}

void ALG_CALL algui_code_editor_set_decl_insert_defaults(alg_widget widget, int32_t enable) {
    auto* editor = code_of(widget);
    if (!editor) return;
    editor->decl_insert_defaults = (enable != 0);
}

int32_t ALG_CALL algui_code_editor_decl_insert_defaults(alg_widget widget) {
    const auto* editor = code_of(widget);
    return (editor && editor->decl_insert_defaults) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_load_source(alg_widget widget, const char* utf8, int32_t* error_line) {
    if (error_line) *error_line = 0;
    auto* editor = code_of(widget);
    if (!editor || !utf8) return 0;
    SourceDocument parsed;
    int32_t line = 0;
    if (!parse_code_source(utf8, parsed, line, editor->source_blocks)) {
        if (error_line) *error_line = line;
        return 0;
    }
    editor->history.undo.clear();
    editor->history.redo.clear();
    editor->active_row = -1;
    editor->active_col = 0;
    editor->diag_focus_row = -1;
    editor->active_flag_sub = 0;
    editor->flag_toggled_on_press = false;
    editor->search_query.clear();
    editor->search_cur_row = -1;
    editor->search_cur_col = -1;
    editor->search_cur_byte_start = -1;
    editor->search_cur_byte_len = 0;
    editor->range_sel_row = -1;
    editor->range_sel_col = -1;
    editor->range_sel_byte_start = -1;
    editor->range_sel_byte_len = 0;
    clear_row_selection(*editor);
    reset_drag_state(*editor);
    clear_ctrl_link_hover(widget, *editor);
    editor->expanded_param_paths.clear();
    editor->param_tables.clear();
    editor->row_can_expand.clear();
    editor->hover_param_toggle_row = -1;
    editor->hover_param_toggle_path.clear();
    editor->active_param_row = -1;
    editor->active_param_path.clear();
    editor->editing_param = false;
    editor->viewport.x = 0.0f;
    editor->viewport.y = 0.0f;
    install_source(widget, editor, parsed);
    return 1;
}

int32_t ALG_CALL algui_code_editor_replace_source_undoable(alg_widget widget, const char* utf8,
                                                           int32_t* error_line) {
    if (error_line) *error_line = 0;
    auto* editor = code_of(widget);
    if (!editor || editor->readonly || !utf8) return 0;
    if (editor->row >= 0 || editor->editing_param) {
        finish(widget, *editor, true, false, false, false);
    }
    SourceDocument parsed;
    int32_t line = 0;
    if (!parse_code_source(utf8, parsed, line, editor->source_blocks)) {
        if (error_line) *error_line = line;
        return 0;
    }
    if (editor->source_mode) {
        push_undo_snapshot(*editor);
    }
    clear_row_selection(*editor);
    reset_drag_state(*editor);
    clear_ctrl_link_hover(widget, *editor);
    install_source(widget, editor, parsed);
    if (editor->change) {
        const int r = editor->active_row >= 0 ? editor->active_row : 0;
        const std::string txt = (!editor->rows.empty() && r < static_cast<int>(editor->rows.size()) &&
                                 !editor->rows[static_cast<size_t>(r)].empty())
            ? editor->rows[static_cast<size_t>(r)][0].text : std::string{};
        editor->change(widget, r, 0, txt.c_str(), editor->change_user);
    }
    if (editor->preview) editor->preview(widget, utf8, 0, editor->preview_user);
    return 1;
}

size_t ALG_CALL algui_code_editor_export_source(alg_widget widget, char* buffer, size_t capacity) {
    const auto* editor = code_of(widget);
    if (!editor || !editor->source_mode) return 0;
    const auto& text = cached_serialize_source(*editor);
    const size_t required = text.size() + 1;
    if (buffer && capacity >= required) std::memcpy(buffer, text.c_str(), required);
    return required;
}

int32_t ALG_CALL algui_code_editor_add_row(alg_widget widget) {
    auto* editor = code_of(widget);
    if (!editor || editor->source_mode) return -1;
    editor->rows.emplace_back();
    editor->indents.push_back(0);
    editor->row_flags.push_back(0);
    editor->layout_dirty = true;
    alg_widget_invalidate(widget);
    return static_cast<int32_t>(editor->rows.size() - 1);
}

int32_t ALG_CALL algui_code_editor_add_cell(alg_widget widget, int32_t row, const char* text,
    float width, alg_color background, int32_t editable) {
    auto* editor = code_of(widget);
    if (!editor || editor->source_mode || row < 0 || row >= static_cast<int>(editor->rows.size()) ||
        is_group_row(*editor, row) || !std::isfinite(width) || width <= 0 || width > 1000000 ||
        !text || std::strpbrk(text, "\r\n")) return -1;
    auto& cells = editor->rows[static_cast<size_t>(row)];
    cells.push_back({text, width, background, editable != 0, {}});
    alg_widget_invalidate(widget);
    return static_cast<int32_t>(cells.size() - 1);
}

int32_t ALG_CALL algui_code_editor_add_cell_group(alg_widget widget, int32_t rows, int32_t cols) {
    auto* editor = code_of(widget);
    if (!editor || editor->source_mode || rows <= 0 || cols <= 0 || rows > 1048576 / cols ||
        editor->rows.size() > static_cast<size_t>(INT32_MAX - rows)) return -1;
    const int first = static_cast<int>(editor->rows.size());
    try {
        CellGroup group;
        group.widths.assign(cols, 1);
        group.edges.resize(cols + 1);
        for (int c = 0; c <= cols; ++c) group.edges[c] = c;
        std::vector<Cell> cells(cols, Cell{"", 1, {}, true, {}});
        cells[0].group = static_cast<int>(editor->groups.size());
        std::vector<std::vector<Cell>> added(rows, cells);
        const size_t size = editor->rows.size() + rows;
        editor->rows.reserve(size);
        editor->indents.reserve(size);
        editor->groups.push_back(std::move(group));
        editor->rows.insert(editor->rows.end(), std::make_move_iterator(added.begin()),
                            std::make_move_iterator(added.end()));
        editor->indents.resize(size, 0);
        editor->row_flags.resize(size, 0);
    } catch (const std::bad_alloc&) {
        return -1;
    }
    editor->layout_dirty = true;
    alg_widget_invalidate(widget);
    return first;
}

int32_t ALG_CALL algui_code_editor_set_group_column_weight(alg_widget widget, int32_t row,
                                                         int32_t col, float weight) {
    auto* editor = code_of(widget);
    if (!editor || !cell_at(*editor, row, col) || !is_group_row(*editor, row) ||
        !std::isfinite(weight) || weight <= 0 || weight > 1000000) return 0;
    auto& group = editor->groups[editor->rows[row][0].group];
    double edge = group.edges[col];
    for (size_t c = col; c < group.widths.size(); ++c) {
        const double next = edge + (c == static_cast<size_t>(col) ? weight : group.widths[c]);
        if (next <= edge) return 0;
        edge = next;
    }
    group.widths[col] = weight;
    for (size_t c = col; c < group.widths.size(); ++c)
        group.edges[c + 1] = group.edges[c] + group.widths[c];
    alg_widget_invalidate(widget);
    return 1;
}

int32_t ALG_CALL algui_code_editor_merge_cells(alg_widget widget, int32_t row, int32_t col,
                                               int32_t rows, int32_t cols) {
    auto* editor = code_of(widget);
    if (!editor || !cell_at(*editor, row, col) || !is_group_row(*editor, row) ||
        rows <= 0 || cols <= 0 || (rows == 1 && cols == 1) ||
        rows > static_cast<int>(editor->rows.size()) - row ||
        cols > static_cast<int>(editor->rows[row].size()) - col) return 0;
    const int id = editor->rows[row][0].group;
    for (int r = row; r < row + rows; ++r) {
        if (!is_group_row(*editor, r) || editor->rows[r][0].group != id) return 0;
        for (int c = col; c < col + cols; ++c) {
            const auto& cell = editor->rows[r][c];
            if (cell.span_rows != 1 || cell.span_cols != 1) return 0;
            if ((r != row || c != col) && r == editor->row && c == editor->column) return 0;
        }
    }
    for (int r = row; r < row + rows; ++r) {
        for (int c = col; c < col + cols; ++c) {
            auto& cell = editor->rows[r][c];
            cell.span_rows = row - r;
            cell.span_cols = col - c;
        }
    }
    auto& anchor = editor->rows[row][col];
    anchor.span_rows = rows;
    anchor.span_cols = cols;
    alg_widget_invalidate(widget);
    return 1;
}

int32_t ALG_CALL algui_code_editor_unmerge_cells(alg_widget widget, int32_t row, int32_t col) {
    auto* editor = code_of(widget);
    const Cell* member = editor ? cell_at(*editor, row, col) : nullptr;
    if (!member || (member->span_rows == 1 && member->span_cols == 1)) return 0;
    row += std::min(0, member->span_rows);
    col += std::min(0, member->span_cols);
    const auto& anchor = editor->rows[row][col];
    const int end_row = row + anchor.span_rows, end_col = col + anchor.span_cols;
    for (int r = row; r < end_row; ++r) {
        for (int c = col; c < end_col; ++c) {
            editor->rows[r][c].span_rows = 1;
            editor->rows[r][c].span_cols = 1;
        }
    }
    alg_widget_invalidate(widget);
    return 1;
}

int32_t ALG_CALL algui_code_editor_set_cell(alg_widget widget, int32_t row, int32_t col,
                                           const char* text, int32_t editable) {
    auto* editor = code_of(widget);
    auto* cell = editor && !editor->source_mode ? cell_at(*editor, row, col) : nullptr;
    if (!cell || !text || std::strpbrk(text, "\r\n")) return 0;
    cell->text = text;
    cell->editable = editable != 0;
    cell->spans.clear();
    cell->width_gen = 0;
    if (row == editor->row && col == editor->column) {
        if (cell->editable) alg_widget_set_text(editor->input.widget, cell->text.c_str());
        else finish(widget, *editor, false, true);
    }
    alg_widget_invalidate(widget);
    return 1;
}

const char* ALG_CALL algui_code_editor_cell_text(alg_widget widget, int32_t row, int32_t col) {
    auto* editor = code_of(widget);
    auto* cell = editor ? cell_at(*editor, row, col) : nullptr;
    return cell ? cell->text.c_str() : nullptr;
}

void ALG_CALL algui_code_editor_set_cell_background(alg_widget widget, int32_t row,
    int32_t col, alg_color color) {
    auto* editor = code_of(widget);
    if (auto* cell = editor ? cell_at(*editor, row, col) : nullptr) {
        cell->background = color;
        alg_widget_invalidate(widget);
    }
}

void ALG_CALL algui_code_editor_set_words(alg_widget widget, int32_t functions,
    const char* const* words, int32_t count) {
    auto* editor = code_of(widget);
    if (!editor) return;
    if (functions == ALGUI_CODE_WORDS_MACROS) {
        std::unordered_set<std::string> next;
        for (int i = 0; words && i < count; ++i) {
            if (words[i] && words[i][0]) next.emplace(fold_ascii_lower(words[i]));
        }
        if (next == editor->defined_macros) return;
        editor->defined_macros = std::move(next);
        alg_widget_invalidate(widget);
        return;
    }
    auto& set = functions == ALGUI_CODE_WORDS_GLOBALS ? editor->project_globals :
                functions ? editor->functions : editor->keywords;
    set.clear();
    for (int i = 0; words && i < count; ++i) {
        if (words[i] && words[i][0]) set.emplace(words[i]);
    }
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_code_editor_set_condition_words(alg_widget widget, const char* if_true,
    const char* if_else) {
    if (auto* editor = code_of(widget)) {
        editor->if_true_word = if_true ? if_true : "";
        editor->if_else_word = if_else ? if_else : "";
    }
}

void ALG_CALL algui_code_editor_color_span(alg_widget widget, int32_t row, int32_t col,
    int32_t start, int32_t end, alg_color color) {
    auto* editor = code_of(widget);
    auto* cell = editor ? cell_at(*editor, row, col) : nullptr;
    if (!cell || start < 0 || end <= start || static_cast<size_t>(end) > cell->text.size()) return;
    cell->spans.push_back({static_cast<size_t>(start), static_cast<size_t>(end), color});
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_code_editor_set_palette(alg_widget widget, int32_t brackets,
    const alg_color* colors, int32_t count) {
    auto* editor = code_of(widget);
    if (!editor) return;
    auto& palette = brackets ? editor->palette.bracket_colors : editor->palette.flow_colors;
    if (colors && count > 0) {
        palette.assign(colors, colors + count);
        if (brackets) editor->palette.custom_bracket_palette = true;
    } else if (brackets) {
        palette.assign(std::begin(kBracketColors), std::end(kBracketColors));
        editor->palette.custom_bracket_palette = false;
    } else {
        palette.assign(std::begin(kFlowColors), std::end(kFlowColors));
    }
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_code_editor_add_flow(alg_widget widget, int32_t first, int32_t last,
    int32_t depth, int32_t dashed) {
    auto* editor = code_of(widget);
    if (!editor || first < 0 || last <= first || last >= static_cast<int>(editor->rows.size()) || depth < 0) return -1;
    editor->flows.push_back({first, last, depth, dashed != 0});
    editor->layout_dirty = true;
    alg_widget_invalidate(widget);
    return static_cast<int32_t>(editor->flows.size() - 1);
}

void ALG_CALL algui_code_editor_set_row_indent(alg_widget widget, int32_t row, int32_t level) {
    auto* editor = code_of(widget);
    if (!editor || row < 0 || row >= static_cast<int>(editor->indents.size()) || level < 0) return;
    editor->indents[static_cast<size_t>(row)] = level;
    if (editor->source_mode) editor->layout_dirty = true;
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_code_editor_add_loop(alg_widget widget, int32_t first, int32_t last,
    int32_t depth, int32_t dashed) {
    const int32_t id = algui_code_editor_add_flow(widget, first, last, depth, dashed);
    if (id >= 0) code_of(widget)->flows[static_cast<size_t>(id)].kind = FlowKind::Loop;
    return id;
}

int32_t ALG_CALL algui_code_editor_add_if_else(alg_widget widget, int32_t first, int32_t true_last,
    int32_t otherwise, int32_t last, int32_t continuation, int32_t depth) {
    const auto* editor = code_of(widget);
    if (!editor || first >= true_last || true_last >= otherwise || otherwise > last ||
        (continuation != -1 && (continuation <= last || continuation >= static_cast<int>(editor->rows.size())))) return -1;
    const int32_t id = algui_code_editor_add_flow(widget, first, last, depth, 1);
    if (id >= 0) {
        auto& flow = code_of(widget)->flows[static_cast<size_t>(id)];
        flow.kind = FlowKind::IfElse;
        flow.true_last = true_last;
        flow.otherwise = otherwise;
        flow.continuation = continuation;
    }
    return id;
}

void ALG_CALL algui_code_editor_set_flow_attachment(alg_widget widget, int32_t id,
    int32_t arrival, float start_y_offset, float end_y_offset) {
    auto* editor = code_of(widget);
    if (!editor || id < 0 || id >= static_cast<int>(editor->flows.size()) ||
        arrival < ALGUI_CODE_ARRIVAL_AUTO || arrival > ALGUI_CODE_ARRIVAL_TOP ||
        !std::isfinite(start_y_offset) || !std::isfinite(end_y_offset)) return;
    auto& flow = editor->flows[static_cast<size_t>(id)];
    flow.arrival = arrival;
    flow.start_y_offset = start_y_offset;
    flow.end_y_offset = end_y_offset;
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_code_editor_set_else_folded(alg_widget widget, int32_t id, int32_t folded) {
    auto* editor = code_of(widget);
    if (!editor || id < 0 || id >= static_cast<int>(editor->flows.size())) return;
    auto& flow = editor->flows[static_cast<size_t>(id)];
    if (flow.kind != FlowKind::IfElse) return;
    flow.else_folded = folded != 0;
    editor->layout_dirty = true;
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_code_editor_set_folded(alg_widget widget, int32_t flow, int32_t folded) {
    auto* editor = code_of(widget);
    if (!editor || flow < 0 || flow >= static_cast<int>(editor->flows.size())) return;
    auto& block = editor->flows[static_cast<size_t>(flow)];
    block.folded = folded != 0;
    editor->layout_dirty = true;
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_code_editor_on_change(alg_widget widget, algui_code_editor_change_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->change = fn;
        editor->change_user = user;
    }
}

void ALG_CALL algui_code_editor_on_source_preview(alg_widget widget, algui_code_editor_source_preview_fn fn,
                                                  void* user) {
    if (auto* editor = code_of(widget)) {
        editor->preview = fn;
        editor->preview_user = user;
    }
}

void ALG_CALL algui_code_editor_on_draw(alg_widget widget, algui_code_editor_draw_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->draw = fn;
        editor->draw_user = user;
        alg_widget_invalidate(widget);
    }
}

int32_t ALG_CALL algui_code_editor_flow_range(alg_widget widget, int32_t index,
    int32_t* first, int32_t* otherwise, int32_t* last) {
    const auto* editor = code_of(widget);
    if (!editor || index < 0 || static_cast<size_t>(index) >= editor->flows.size()) return 0;
    const auto& flow = editor->flows[static_cast<size_t>(index)];
    if (first) *first = flow.first;
    if (otherwise) *otherwise = flow.otherwise;
    if (last) *last = flow.last;
    return 1;
}

int32_t ALG_CALL algui_code_editor_row_count(alg_widget widget) {
    const auto* editor = code_of(widget);
    return editor ? static_cast<int32_t>(editor->rows.size()) : 0;
}

int32_t ALG_CALL algui_code_editor_row_decl_kind(alg_widget widget, int32_t row) {
    static_assert(static_cast<int32_t>(Declaration::None) == ALGUI_CODE_DECL_NONE);
    static_assert(static_cast<int32_t>(Declaration::Assembly) == ALGUI_CODE_DECL_ASSEMBLY);
    static_assert(static_cast<int32_t>(Declaration::Class) == ALGUI_CODE_DECL_CLASS);
    static_assert(static_cast<int32_t>(Declaration::AssemblyVar) == ALGUI_CODE_DECL_ASSEMBLY_VAR);
    static_assert(static_cast<int32_t>(Declaration::Sub) == ALGUI_CODE_DECL_SUB);
    static_assert(static_cast<int32_t>(Declaration::Param) == ALGUI_CODE_DECL_PARAM);
    static_assert(static_cast<int32_t>(Declaration::Local) == ALGUI_CODE_DECL_LOCAL);
    static_assert(static_cast<int32_t>(Declaration::Global) == ALGUI_CODE_DECL_GLOBAL);
    static_assert(static_cast<int32_t>(Declaration::DataType) == ALGUI_CODE_DECL_DATA_TYPE);
    static_assert(static_cast<int32_t>(Declaration::Member) == ALGUI_CODE_DECL_MEMBER);
    static_assert(static_cast<int32_t>(Declaration::DllCmd) == ALGUI_CODE_DECL_DLL_CMD);
    static_assert(static_cast<int32_t>(Declaration::DllLib) == ALGUI_CODE_DECL_DLL_LIB);
    static_assert(static_cast<int32_t>(Declaration::DllApi) == ALGUI_CODE_DECL_DLL_API);
    static_assert(static_cast<int32_t>(Declaration::DllParam) == ALGUI_CODE_DECL_DLL_PARAM);
    static_assert(static_cast<int32_t>(Declaration::Constant) == ALGUI_CODE_DECL_CONSTANT);
    static_assert(static_cast<int32_t>(Declaration::Resource) == ALGUI_CODE_DECL_RESOURCE);
    static_assert(static_cast<int32_t>(Declaration::Attribute) == ALGUI_CODE_DECL_ATTRIBUTE);
    const auto* editor = code_of(widget);
    if (!editor || !editor->source_mode || row < 0 ||
        static_cast<size_t>(row) >= editor->declarations.size()) {
        return ALGUI_CODE_DECL_NONE;
    }
    return static_cast<int32_t>(editor->declarations[static_cast<size_t>(row)].kind);
}

int32_t ALG_CALL algui_code_editor_active_cell(alg_widget widget, int32_t* out_row, int32_t* out_col) {
    const auto* editor = code_of(widget);
    if (!editor) return 0;
    const int r = editor->editing_param ? editor->active_param_row
                : (editor->row >= 0 ? editor->row : editor->active_row);
    const int c = editor->editing_param ? 0
                : (editor->row >= 0 ? editor->column : editor->active_col);
    if (out_row) *out_row = r;
    if (out_col) *out_col = c;
    return r >= 0 ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_focus_cell(alg_widget widget, int32_t row,
                                              int32_t column, int32_t start_edit) {
    auto* editor = code_of(widget);
    if (!editor || row < 0 || row >= static_cast<int32_t>(editor->rows.size())) return 0;
    if (editor->row >= 0 || editor->editing_param) finish(widget, *editor, true, false);
    if (start_edit != 0 && is_synthetic_blank_landing(*editor, row)) {
        return materialize_blank_landing(widget, *editor, row, true) ? 1 : 0;
    }
    focus_cell(widget, *editor, row, column, start_edit != 0, 1e6f, false);
    return 1;
}

void ALG_CALL algui_code_editor_set_search_highlight(
    alg_widget widget, const char* query_utf8, int32_t match_case, int32_t whole_word,
    int32_t cur_row, int32_t cur_col, int32_t cur_byte_start, int32_t cur_byte_len) {
    auto* editor = code_of(widget);
    if (!editor) return;
    if (!query_utf8 || !query_utf8[0]) {
        editor->search_query.clear();
        editor->search_match_case = false;
        editor->search_whole_word = false;
        editor->search_cur_row = -1;
        editor->search_cur_col = -1;
        editor->search_cur_byte_start = -1;
        editor->search_cur_byte_len = 0;
    } else {
        editor->search_query = query_utf8;
        editor->search_match_case = (match_case != 0);
        editor->search_whole_word = (whole_word != 0);
        editor->search_cur_row = cur_row;
        editor->search_cur_col = cur_col;
        editor->search_cur_byte_start = cur_byte_start;
        editor->search_cur_byte_len = std::max<int32_t>(0, cur_byte_len);
    }
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_code_editor_select_cell_range(
    alg_widget widget, int32_t row, int32_t col, int32_t byte_start, int32_t byte_len) {
    auto* editor = code_of(widget);
    if (!editor || row < 0 || row >= static_cast<int32_t>(editor->rows.size())) return 0;
    const auto* cell = cell_at(*editor, row, col);
    if (!cell) return 0;

    const bool had_auto_tail = (!editor->editing_param && editor->row == row && editor->column == col &&
                                !editor->pending_auto_close_tail.empty());
    if (editor->row >= 0 || editor->editing_param) finish(widget, *editor, true, false);
    scroll_row_into_view(widget, *editor, row);

    const size_t txt_len = cell->text.size();
    const size_t bs = std::min<size_t>(txt_len, static_cast<size_t>(std::max<int32_t>(0, byte_start)));
    const size_t bl = std::min<size_t>(txt_len - bs, static_cast<size_t>(std::max<int32_t>(0, byte_len)));
    const size_t be = bs + bl;

    std::vector<size_t> breaks;
    std::vector<float> pos;
    const bool measured = measure_grapheme_xs(widget, cell->text, breaks, pos);
    const int32_t lo_cp = static_cast<int32_t>(
        std::lower_bound(breaks.begin(), breaks.end(), bs) - breaks.begin());
    const int32_t hi_cp = static_cast<int32_t>(
        std::lower_bound(breaks.begin(), breaks.end(), be) - breaks.begin());

    const alg_rect body = alg_widget_get_bounds(widget);
    sync_view(widget, *editor, body);
    const alg_rect rect = cell_rect(*editor, body, row, col);

    // 水平滚入视口，确保命中的子串位于可见区
    float sub_x0 = 0.0f;
    float sub_x1 = 0.0f;
    if (measured) {
        sub_x0 = pos[std::min<size_t>(static_cast<size_t>(lo_cp), pos.size() - 1)];
        sub_x1 = pos[std::min<size_t>(static_cast<size_t>(hi_cp), pos.size() - 1)];
        const float pad = cell_padding(*editor, row);
        const float left_edge = body.x + (editor->source_mode ? 22.0f + editor->number_gutter + editor->fold_gutter : 0.0f);
        const float right_edge = body.x + editor->viewport.view_w - 12.0f;
        const float abs_x0 = rect.x + pad + sub_x0;
        const float abs_x1 = rect.x + pad + sub_x1;
        if (abs_x1 > right_edge && right_edge > left_edge) {
            editor->viewport.x += (abs_x1 - right_edge) + 24.0f;
            editor->viewport.clamp();
        } else if (abs_x0 < left_edge) {
            editor->viewport.x = std::max(0.0f, editor->viewport.x - (left_edge - abs_x0) - 16.0f);
            editor->viewport.clamp();
        }
    }

    clear_row_selection(*editor);
    editor->active_row = row;
    editor->active_col = col;
    editor->active_flag_sub = 0;

    // 当查找栏等外部控件持有焦点时，只更新区间高亮，保留原焦点。
    alg_window win = alg_widget_window(widget);
    const alg_widget fw = win ? alg_window_focused_widget(win) : 0;
    const bool external_focus = (fw != 0 && fw != widget && fw != editor->input.widget);
    const auto kind = editor->source_mode ? editor->declarations[static_cast<size_t>(row)].kind : Declaration::None;
    const bool can_inline_edit = !external_focus && !editor->readonly && cell->editable &&
                                 !(editor->source_mode && is_flag_cell_kind(kind, col));

    if (can_inline_edit) {
        const alg_rect fresh_rect = cell_rect(*editor, body, row, col);
        if (begin(widget, *editor, fresh_rect, row, col, sub_x1)) {
            algui_edit_box_set_selection(editor->input.widget, lo_cp, hi_cp);
            if (had_auto_tail) {
                const char* cur_txt = alg_widget_get_text(editor->input.widget);
                const std::string_view cur_sv = cur_txt ? cur_txt : "";
                if (be < cur_sv.size()) {
                    const std::string_view tail_after = cur_sv.substr(be);
                    size_t dlen = 0;
                    if (is_auto_close_delim_suffix(tail_after) &&
                        (is_auto_close_delim_prefix(tail_after, dlen) ||
                         tail_after.starts_with(",") || tail_after.starts_with("，"))) {
                        editor->pending_auto_close_tail.assign(tail_after.data(), tail_after.size());
                    }
                }
            }
            notify_caret_change(widget, *editor);
        }
    } else {
        editor->range_sel_row = row;
        editor->range_sel_col = col;
        editor->range_sel_byte_start = static_cast<int32_t>(bs);
        editor->range_sel_byte_len = static_cast<int32_t>(bl);
    }
    alg_widget_invalidate(widget);
    return 1;
}

int32_t ALG_CALL algui_code_editor_caret_rect(alg_widget widget, alg_rect* out_rect) {
    auto* editor = code_of(widget);
    if (!editor || !out_rect) return 0;
    const alg_rect body = alg_widget_get_bounds(widget);
    sync_view(widget, *editor, body);
    if ((editor->row >= 0 || editor->editing_param) && editor->input.widget) {
        const alg_rect ib = alg_widget_get_bounds(editor->input.widget);
        const char* raw = alg_widget_get_text(editor->input.widget);
        const std::string_view text = raw ? raw : "";
        const int32_t caret = std::max<int32_t>(0, algui_edit_box_caret(editor->input.widget));
        std::vector<size_t> breaks;
        std::vector<float> pos;
        float cx = 0.0f;
        if (measure_grapheme_xs(widget, text, breaks, pos)) {
            const size_t idx = std::min(static_cast<size_t>(caret), pos.size() - 1);
            cx = pos[idx];
        }
        float px = cell_padding(*editor, editor->row);
        if (editor->editing_param) {
            const auto pt = editor->param_tables.find(editor->active_param_row);
            px = (pt != editor->param_tables.end() && pt->second.simple_mode) ? 2.0f : 5.0f;
        }
        const float x = std::clamp(ib.x + px + cx, ib.x, ib.x + std::max(0.0f, ib.w));
        *out_rect = {x, ib.y, 1.0f, ib.h};
        return 1;
    }
    if (editor->active_row >= 0 && editor->active_row < static_cast<int>(editor->slots.size()) &&
        editor->slots[static_cast<size_t>(editor->active_row)] >= 0) {
        const int col = std::clamp(editor->active_col, 0,
            std::max(0, static_cast<int>(editor->rows[static_cast<size_t>(editor->active_row)].size()) - 1));
        const alg_rect r = cell_rect(*editor, body, editor->active_row, col);
        if (is_active_flag_cell(*editor)) {
            *out_rect = flag_caret_rect(*editor, r, editor->active_row, col, editor->active_flag_sub);
            return 1;
        }
        *out_rect = {r.x + cell_padding(*editor, editor->active_row), r.y, 1.0f, r.h};
        return 1;
    }
    return 0;
}

int32_t ALG_CALL algui_code_editor_active_caret_byte(alg_widget widget) {
    const auto* editor = code_of(widget);
    if (!editor || (!editor->editing_param && editor->row < 0) || !editor->input.widget) return -1;
    const char* raw = alg_widget_get_text(editor->input.widget);
    const std::string_view text = raw ? raw : "";
    const auto b = edit_offsets(text);
    const int32_t c = std::clamp(algui_edit_box_caret(editor->input.widget), 0, static_cast<int32_t>(b.size()) - 1);
    return static_cast<int32_t>(b[static_cast<size_t>(c)]);
}

const char* ALG_CALL algui_code_editor_active_text(alg_widget widget) {
    const auto* editor = code_of(widget);
    if (!editor || (!editor->editing_param && editor->row < 0) || !editor->input.widget) return nullptr;
    return alg_widget_get_text(editor->input.widget);
}

int32_t ALG_CALL algui_code_editor_set_active_text_ex(alg_widget widget, const char* text_utf8,
                                                      int32_t caret_byte) {
    auto* editor = code_of(widget);
    if (!editor || editor->readonly || !text_utf8) return 0;
    // 若用户点击补全弹框导致 editor.input.widget 刚失焦，先恢复该单元格或参数格的编辑态再写回
    if (!editor->editing_param && (editor->row < 0 || !editor->input.widget)) {
        if (editor->active_param_row >= 0 && !editor->active_param_path.empty() &&
            is_param_root_expanded(*editor, editor->active_param_row)) {
            begin_param_edit_path(widget, *editor, editor->active_param_row, editor->active_param_path, 1e6f);
        } else if (editor->active_row >= 0) {
            focus_cell(widget, *editor, editor->active_row, editor->active_col, true, 1e6f);
        }
    }
    if ((!editor->editing_param && editor->row < 0) || !editor->input.widget) return 0;
    alg_widget_set_text(editor->input.widget, text_utf8);
    if (editor->editing_param ||
        (editor->source_mode && editor->row >= 0 &&
         static_cast<size_t>(editor->row) < editor->declarations.size() &&
         editor->declarations[static_cast<size_t>(editor->row)].kind != Declaration::None)) {
        // 补全写回声明表或参数子表单元格时先扩宽列宽再设光标，避免横向滚动截断前缀
        sync_live_edit_layout(widget, *editor, false);
    }
    const size_t new_len = std::strlen(text_utf8);
    if (caret_byte < 0) {
        algui_edit_box_set_caret(editor->input.widget, algui_edit_box_length(editor->input.widget));
        editor->pending_auto_close_tail.clear();
    } else {
        const size_t pos = std::min<size_t>(static_cast<size_t>(caret_byte), new_len);
        set_edit_caret_byte(editor->input.widget, pos);
        const std::string_view full_sv(text_utf8, new_len);
        if (is_auto_close_tail_at(full_sv, pos)) {
            editor->pending_auto_close_tail.assign(text_utf8 + pos, new_len - pos);
        } else {
            editor->pending_auto_close_tail.clear();
        }
    }
    alg_widget_set_focus(editor->input.widget);
    alg_widget_invalidate(widget);
    if (editor->editing_param) {
        sync_param_draft_preview(widget, *editor, text_utf8, false);
    } else if (editor->source_mode && editor->preview) {
        const auto source = serialize_source(*editor, editor->row, editor->column, text_utf8);
        editor->preview(widget, source.c_str(), 0, editor->preview_user);
    }
    notify_caret_change(widget, *editor);
    return 1;
}

int32_t ALG_CALL algui_code_editor_set_active_text(alg_widget widget, const char* text_utf8) {
    return algui_code_editor_set_active_text_ex(widget, text_utf8, -1);
}

void ALG_CALL algui_code_editor_set_row_flags(alg_widget widget, int32_t row, uint32_t flags) {
    auto* editor = code_of(widget);
    if (!editor || row < 0 || row >= static_cast<int>(editor->rows.size())) return;
    if (editor->row_flags.size() < editor->rows.size())
        editor->row_flags.resize(editor->rows.size(), 0);
    editor->row_flags[static_cast<size_t>(row)] = flags;
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_code_editor_set_diag_focus(alg_widget widget, int32_t row) {
    CodeEditor* editor = code_of(widget);
    if (!editor) return;
    if (editor->diag_focus_row == row) return;
    editor->diag_focus_row = row;
    alg_widget_invalidate(widget);
}

uint32_t ALG_CALL algui_code_editor_row_flags(alg_widget widget, int32_t row) {
    const auto* editor = code_of(widget);
    if (!editor || row < 0 || static_cast<size_t>(row) >= editor->row_flags.size()) return 0;
    return editor->row_flags[static_cast<size_t>(row)];
}

int32_t ALG_CALL algui_code_editor_toggle_fold(alg_widget widget, int32_t row) {
    auto* editor = code_of(widget);
    if (!editor || row < 0 || row >= static_cast<int>(editor->rows.size())) return 0;
    if (editor->source_mode && row < static_cast<int>(editor->declarations.size()) &&
        editor->declarations[static_cast<size_t>(row)].kind == Declaration::Sub) {
        const int end = sub_body_end(*editor, row);
        if (end <= row) return 0;
        const bool next = !editor->declarations[static_cast<size_t>(row)].sub_folded;
        if (next && ((editor->row > row && editor->row <= end) ||
                     (editor->editing_param && editor->active_param_row > row && editor->active_param_row <= end))) {
            finish(widget, *editor, true, true);
        }
        editor->declarations[static_cast<size_t>(row)].sub_folded = next;
        editor->layout_dirty = true;
        alg_widget_invalidate(widget);
        return 1;
    }
    if (Flow* f = flow_at_head(*editor, row)) {
        if (f->last <= f->first) return 0;
        const bool next = !f->folded;
        if (next && ((editor->row > f->first && editor->row <= f->last) ||
                     (editor->editing_param && editor->active_param_row > f->first && editor->active_param_row <= f->last))) {
            finish(widget, *editor, true, true);
        }
        f->folded = next;
        editor->layout_dirty = true;
        alg_widget_invalidate(widget);
        return 1;
    }
    return 0;
}

void ALG_CALL algui_code_editor_fold_all(alg_widget widget, int32_t folded) {
    auto* editor = code_of(widget);
    if (!editor) return;
    const bool f = folded != 0;
    if (f && (editor->row >= 0 || editor->editing_param)) finish(widget, *editor, true, true);
    if (editor->source_mode) {
        for (int r = 0; r < static_cast<int>(editor->declarations.size()); ++r) {
            if (editor->declarations[static_cast<size_t>(r)].kind == Declaration::Sub &&
                sub_body_end(*editor, r) > r) {
                editor->declarations[static_cast<size_t>(r)].sub_folded = f;
            }
        }
    }
    for (auto& flow : editor->flows) {
        if (flow.last > flow.first) flow.folded = f;
    }
    editor->layout_dirty = true;
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_code_editor_scroll_to_row(alg_widget widget, int32_t row) {
    auto* editor = code_of(widget);
    if (!editor) return;
    scroll_row_into_view(widget, *editor, row);
}

int32_t ALG_CALL algui_code_editor_edit_state(alg_widget widget) {
    const auto* editor = code_of(widget);
    if (!editor) return 0;
    const auto input = (editor->row >= 0 || editor->editing_param) ? editor->input.widget : 0;
    int32_t start = 0, end = 0;
    if (input) algui_edit_box_selection(input, &start, &end);
    int32_t flags = (start != end || has_row_selection(*editor)) ? ALGUI_CODE_HAS_SELECTION : 0;
    if (input && start == end && !editor->pending_auto_close_tail.empty()) {
        const char* raw = alg_widget_get_text(input);
        const std::string_view cur = raw ? std::string_view(raw) : std::string_view{};
        const auto b = edit_offsets(cur);
        const size_t idx_c = std::min<size_t>(static_cast<size_t>(std::max(0, start)), b.size() - 1);
        const size_t caret = b[idx_c];
        if (caret > 0 && caret < cur.size() && cur.substr(caret) == editor->pending_auto_close_tail) {
            flags |= ALGUI_CODE_IN_AUTO_CLOSE_TAIL;
        }
    }
    if (!editor->readonly) {
        if ((input && algui_edit_box_can_undo(input)) || (editor->source_mode && !editor->history.undo.empty()))
            flags |= ALGUI_CODE_CAN_UNDO;
        if ((input && algui_edit_box_can_redo(input)) || (editor->source_mode && !editor->history.redo.empty()))
            flags |= ALGUI_CODE_CAN_REDO;
    }
    return flags;
}

int32_t ALG_CALL algui_code_editor_undo(alg_widget widget) {
    auto* editor = code_of(widget);
    if (!editor || editor->readonly) return 0;
    if ((editor->row >= 0 || editor->editing_param) && editor->input.widget && algui_edit_box_can_undo(editor->input.widget))
        return algui_edit_box_undo(editor->input.widget);
    return apply_history_step(widget, editor, editor->history.undo, editor->history.redo);
}

int32_t ALG_CALL algui_code_editor_redo(alg_widget widget) {
    auto* editor = code_of(widget);
    if (!editor || editor->readonly) return 0;
    if ((editor->row >= 0 || editor->editing_param) && editor->input.widget && algui_edit_box_can_redo(editor->input.widget))
        return algui_edit_box_redo(editor->input.widget);
    return apply_history_step(widget, editor, editor->history.redo, editor->history.undo);
}

void ALG_CALL algui_code_editor_on_draft(alg_widget widget, algui_code_editor_change_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->draft = fn;
        editor->draft_user = user;
    }
}

void ALG_CALL algui_code_editor_on_gutter_click(alg_widget widget, algui_code_editor_gutter_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->gutter_click = fn;
        editor->gutter_user = user;
    }
}

void ALG_CALL algui_code_editor_on_key_preview(alg_widget widget, algui_code_editor_key_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->key_preview = fn;
        editor->key_preview_user = user;
    }
}

void ALG_CALL algui_code_editor_on_key_code_preview(alg_widget widget, algui_code_editor_key_code_fn fn,
                                                    void* user) {
    if (auto* editor = code_of(widget)) {
        editor->key_code_preview = fn;
        editor->key_code_preview_user = user;
    }
}

void ALG_CALL algui_code_editor_on_caret_change(alg_widget widget, algui_code_editor_caret_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->caret_change = fn;
        editor->caret_change_user = user;
    }
}

void ALG_CALL algui_code_editor_on_before_commit(alg_widget widget, algui_code_editor_before_commit_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->before_commit = fn;
        editor->before_commit_user = user;
    }
}

void ALG_CALL algui_code_editor_on_cell_activate(alg_widget widget, algui_code_editor_cell_activate_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->cell_activate_cb = fn;
        editor->cell_activate_user = user;
    }
}

void ALG_CALL algui_code_editor_on_edit_end(alg_widget widget, alg_click_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->edit_end = fn;
        editor->edit_end_user = user;
    }
}

void ALG_CALL algui_code_editor_set_param_provider(alg_widget widget,
                                                   algui_code_editor_param_provider_fn fn,
                                                   void* user) {
    if (auto* editor = code_of(widget)) {
        editor->param_provider = fn;
        editor->param_provider_user = user;
        editor->layout_dirty = true;
        alg_widget_invalidate(widget);
    }
}

int32_t ALG_CALL algui_code_editor_can_expand_params(alg_widget widget, int32_t row) {
    const auto* editor = code_of(widget);
    return (editor && can_expand_call_live(widget, *editor, row)) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_set_param_expanded(alg_widget widget, int32_t row, int32_t expanded) {
    auto* editor = code_of(widget);
    if (!editor) return 0;
    return set_param_path_expanded_impl(widget, *editor, row, ParamPath{}, expanded != 0) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_toggle_param_expand(alg_widget widget, int32_t row) {
    auto* editor = code_of(widget);
    if (!editor) return 0;
    return toggle_param_path_expand_impl(widget, *editor, row, ParamPath{}) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_is_param_expanded(alg_widget widget, int32_t row) {
    const auto* editor = code_of(widget);
    if (!editor || !editor->source_mode || row < 0) return 0;
    return is_param_root_expanded(*editor, row) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_param_count(alg_widget widget, int32_t row) {
    auto* editor = code_of(widget);
    if (!editor || !editor->source_mode || row < 0 || row >= static_cast<int32_t>(editor->rows.size())) {
        return 0;
    }
    rebuild(widget, *editor);
    if (const auto it = editor->param_tables.find(row); it != editor->param_tables.end()) {
        return static_cast<int32_t>(it->second.values.size());
    }
    ExpandedParamTable tbl;
    return resolve_param_table(widget, *editor, row, tbl)
        ? static_cast<int32_t>(tbl.values.size()) : 0;
}

int32_t ALG_CALL algui_code_editor_get_param_item(alg_widget widget, int32_t row, int32_t param_index,
                                                  algui_code_param_meta* out_meta,
                                                  char* value_buf, int32_t value_cap) {
    if (out_meta && !algui::abi::output_fits(out_meta)) return 0;
    auto* editor = code_of(widget);
    if (!editor || !editor->source_mode || row < 0 || param_index < 0 ||
        row >= static_cast<int32_t>(editor->rows.size())) {
        return 0;
    }
    rebuild(widget, *editor);
    ExpandedParamTable local_tbl;
    const ExpandedParamTable* tbl = nullptr;
    if (const auto it = editor->param_tables.find(row); it != editor->param_tables.end()) {
        tbl = &it->second;
    } else if (resolve_param_table(widget, *editor, row, local_tbl)) {
        tbl = &local_tbl;
    }
    if (!tbl || param_index >= static_cast<int32_t>(tbl->values.size())) return 0;
    if (out_meta) {
        std::memset(out_meta, 0, sizeof(*out_meta));
        out_meta->struct_size = sizeof(*out_meta);
        const auto& m = tbl->meta[static_cast<size_t>(param_index)];
        copy_utf8_field(out_meta->name_utf8, sizeof(out_meta->name_utf8), m.name);
        copy_utf8_field(out_meta->type_utf8, sizeof(out_meta->type_utf8), m.type);
        copy_utf8_field(out_meta->flags_utf8, sizeof(out_meta->flags_utf8), m.flags);
        copy_utf8_field(out_meta->remark_utf8, sizeof(out_meta->remark_utf8), m.remark);
        out_meta->optional = m.optional ? 1 : 0;
        int32_t ac = 0;
        for (const auto& at : m.attrs) {
            if (ac >= ALGUI_CODE_PARAM_ATTR_MAX) break;
            copy_utf8_field(out_meta->attrs[ac].name_utf8,
                            sizeof(out_meta->attrs[ac].name_utf8), at.first);
            copy_utf8_field(out_meta->attrs[ac].value_utf8,
                            sizeof(out_meta->attrs[ac].value_utf8), at.second);
            ++ac;
        }
        out_meta->attr_count = ac;
    }
    if (value_buf && value_cap > 0) {
        copy_utf8_field(value_buf, static_cast<size_t>(value_cap),
                        tbl->values[static_cast<size_t>(param_index)]);
    }
    return 1;
}

int32_t ALG_CALL algui_code_editor_set_param_value(alg_widget widget, int32_t row, int32_t param_index,
                                                   const char* value_utf8) {
    auto* editor = code_of(widget);
    if (!editor || editor->readonly || !editor->source_mode || !value_utf8 || row < 0 || param_index < 0 ||
        row >= static_cast<int32_t>(editor->rows.size())) {
        return 0;
    }
    if (editor->row >= 0 || editor->editing_param) {
        finish(widget, *editor, true, false, false, false);
    }
    auto* cell = cell_at(*editor, row, 0);
    if (!cell || !cell->editable ||
        editor->declarations[static_cast<size_t>(row)].kind != Declaration::None) {
        return 0;
    }
    std::string rewritten;
    if (!rewrite_statement_call_arg(cell->text, param_index, value_utf8, rewritten)) return 0;
    const std::string formatted = format_easy_statement(rewritten);
    if (!formatted.empty() && !invalid_source_cell(*editor, editor->source_blocks, row, 0, formatted)) {
        rewritten = formatted;
    }
    if (invalid_source_cell(*editor, editor->source_blocks, row, 0, rewritten)) return 0;
    (void)commit_rewritten_statement(widget, *editor, row, rewritten, false, false, false);
    editor->layout_dirty = true;
    rebuild(widget, *editor);
    alg_widget_invalidate(widget);
    if (editor->change) editor->change(widget, row, 0, cell->text.c_str(), editor->change_user);
    notify_source_preview(widget, *editor, 0);
    return 1;
}

int32_t ALG_CALL algui_code_editor_focus_param_cell(alg_widget widget, int32_t row, int32_t param_index,
                                                    int32_t start_edit) {
    if (param_index < 0) return 0;
    return algui_code_editor_focus_param_path_cell(widget, row, &param_index, 1, start_edit);
}

int32_t ALG_CALL algui_code_editor_param_toggle_rect(alg_widget widget, int32_t row, alg_rect* out_rect) {
    auto* editor = code_of(widget);
    if (!editor || !out_rect) return 0;
    const alg_rect body = alg_widget_get_bounds(widget);
    sync_view(widget, *editor, body);
    return param_toggle_rect_of(*editor, body, row, *out_rect) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_set_param_path_expanded(alg_widget widget, int32_t row,
                                                           const int32_t* path, int32_t depth,
                                                           int32_t expanded) {
    auto* editor = code_of(widget);
    if (!editor || depth < 0 || depth > kMaxParamExpandDepth || (depth > 0 && !path)) return 0;
    ParamPath p;
    p.reserve(static_cast<size_t>(depth));
    for (int32_t i = 0; i < depth; ++i) p.push_back(path[i]);
    return set_param_path_expanded_impl(widget, *editor, row, p, expanded != 0) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_is_param_path_expanded(alg_widget widget, int32_t row,
                                                          const int32_t* path, int32_t depth) {
    const auto* editor = code_of(widget);
    if (!editor || !editor->source_mode || row < 0 || depth < 0 || (depth > 0 && !path)) return 0;
    ParamPath p;
    p.reserve(static_cast<size_t>(depth));
    for (int32_t i = 0; i < depth; ++i) p.push_back(path[i]);
    return is_param_path_expanded(*editor, row, p) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_param_path_toggle_rect(alg_widget widget, int32_t row,
                                                          const int32_t* path, int32_t depth,
                                                          alg_rect* out_rect) {
    auto* editor = code_of(widget);
    if (!editor || !out_rect || depth < 0 || (depth > 0 && !path)) return 0;
    const alg_rect body = alg_widget_get_bounds(widget);
    sync_view(widget, *editor, body);
    if (depth == 0) return param_toggle_rect_of(*editor, body, row, *out_rect) ? 1 : 0;
    const auto it = editor->param_tables.find(row);
    if (it == editor->param_tables.end()) return 0;
    ParamPath p;
    p.reserve(static_cast<size_t>(depth));
    for (int32_t i = 0; i < depth; ++i) p.push_back(path[i]);
    const ExpandedParamTable* node = nullptr;
    int leaf_idx = -1;
    if (!find_param_table_and_index(it->second, p, node, leaf_idx)) return 0;
    if (static_cast<size_t>(leaf_idx) >= node->can_expand.size() ||
        node->can_expand[static_cast<size_t>(leaf_idx)] == 0) {
        return 0;
    }
    *out_rect = param_child_toggle_rect(*editor, body, *node, leaf_idx);
    return 1;
}

int32_t ALG_CALL algui_code_editor_focus_param_path_cell(alg_widget widget, int32_t row,
                                                         const int32_t* path, int32_t depth,
                                                         int32_t start_edit) {
    auto* editor = code_of(widget);
    if (!editor || !editor->source_mode || row < 0 || row >= static_cast<int32_t>(editor->rows.size()) ||
        depth <= 0 || depth > kMaxParamExpandDepth + 1 || !path) {
        return 0;
    }
    ParamPath p;
    p.reserve(static_cast<size_t>(depth));
    for (int32_t i = 0; i < depth; ++i) {
        if (path[i] < 0) return 0;
        p.push_back(path[i]);
    }
    if (start_edit) {
        return begin_param_edit_path(widget, *editor, row, p, 1e6f) ? 1 : 0;
    }
    ParamPath table_path(p.begin(), p.end() - 1);
    if (!is_param_path_expanded(*editor, row, table_path)) {
        if (!set_param_path_expanded_impl(widget, *editor, row, table_path, true)) return 0;
    }
    if (editor->row >= 0 || editor->editing_param) finish(widget, *editor, true, false);
    rebuild(widget, *editor);
    const auto it = editor->param_tables.find(row);
    const ExpandedParamTable* node = nullptr;
    int leaf_idx = -1;
    if (it == editor->param_tables.end() || !find_param_table_and_index(it->second, p, node, leaf_idx)) {
        return 0;
    }
    editor->active_row = row;
    editor->active_col = 0;
    editor->active_param_row = row;
    editor->active_param_path = p;
    alg_widget_set_focus(widget);
    if (editor->caret_change && node && leaf_idx >= 0 &&
        static_cast<size_t>(leaf_idx) < node->values.size()) {
        editor->caret_change(widget, row, 0, 0,
                             node->values[static_cast<size_t>(leaf_idx)].c_str(),
                             editor->caret_change_user);
    }
    alg_widget_invalidate(widget);
    return 1;
}

int32_t ALG_CALL algui_code_editor_active_param_info(alg_widget widget,
                                                     algui_code_active_param_info* out_info) {
    if (!out_info) return 0;
    const uint32_t req_size = out_info->struct_size;
    if (req_size != 0 && req_size < sizeof(algui_code_active_param_info)) return 0;
    std::memset(out_info, 0, sizeof(*out_info));
    out_info->struct_size = sizeof(*out_info);
    out_info->row = -1;
    out_info->param_index = -1;
    out_info->meta.struct_size = sizeof(out_info->meta);

    auto* editor = code_of(widget);
    if (!editor || !editor->source_mode || editor->active_param_row < 0 ||
        editor->active_param_path.empty()) {
        return 0;
    }
    const int prow = editor->active_param_row;
    if (prow >= static_cast<int>(editor->rows.size())) return 0;
    if (editor->layout_dirty) rebuild(widget, *editor);
    const auto it = editor->param_tables.find(prow);
    if (it == editor->param_tables.end()) return 0;
    const ExpandedParamTable* node = nullptr;
    int leaf_idx = -1;
    if (!find_param_table_and_index(it->second, editor->active_param_path, node, leaf_idx) ||
        !node || leaf_idx < 0 || static_cast<size_t>(leaf_idx) >= node->values.size()) {
        return 0;
    }
    out_info->row = prow;
    out_info->param_index = leaf_idx;
    out_info->editing = editor->editing_param ? 1 : 0;
    out_info->is_key = (editor->editing_param && editor->editing_param_key) ? 1 : 0;
    out_info->label_hit = editor->active_param_label ? 1 : 0;
    copy_utf8_field(out_info->callee_utf8, sizeof(out_info->callee_utf8), node->callee);
    if (static_cast<size_t>(leaf_idx) < node->meta.size()) {
        const auto& pm = node->meta[static_cast<size_t>(leaf_idx)];
        copy_utf8_field(out_info->meta.name_utf8, sizeof(out_info->meta.name_utf8), pm.name);
        copy_utf8_field(out_info->meta.type_utf8, sizeof(out_info->meta.type_utf8), pm.type);
        copy_utf8_field(out_info->meta.flags_utf8, sizeof(out_info->meta.flags_utf8), pm.flags);
        copy_utf8_field(out_info->meta.remark_utf8, sizeof(out_info->meta.remark_utf8), pm.remark);
        out_info->meta.optional = pm.optional ? 1 : 0;
        int32_t ac = 0;
        for (const auto& at : pm.attrs) {
            if (ac >= ALGUI_CODE_PARAM_ATTR_MAX) break;
            copy_utf8_field(out_info->meta.attrs[ac].name_utf8,
                            sizeof(out_info->meta.attrs[ac].name_utf8), at.first);
            copy_utf8_field(out_info->meta.attrs[ac].value_utf8,
                            sizeof(out_info->meta.attrs[ac].value_utf8), at.second);
            ++ac;
        }
        out_info->meta.attr_count = ac;
    }
    return 1;
}

int32_t ALG_CALL algui_code_editor_visible_row_count(alg_widget widget) {
    auto* editor = code_of(widget);
    if (!editor) return 0;
    rebuild(widget, *editor);
    int32_t count = static_cast<int32_t>(editor->visible.size());
    for (const auto& kv : editor->param_tables) {
        count += count_param_table_visible_rows(kv.second);
    }
    return count;
}

void ALG_CALL algui_code_editor_select_all(alg_widget widget) {
    auto* editor = code_of(widget);
    if (!editor) return;
    select_all_rows(widget, *editor);
}

int32_t ALG_CALL algui_code_editor_select_row(alg_widget widget, int32_t row) {
    auto* editor = code_of(widget);
    if (!editor || editor->rows.empty()) return 0;
    if (row < 0 || row >= static_cast<int32_t>(editor->rows.size())) return 0;
    if (editor->row >= 0 || editor->editing_param) finish(widget, *editor, true, false);
    reset_drag_state(*editor);
    set_single_row_range(*editor, row, row);
    editor->selection.anchor = row;
    editor->selection.focus = row;
    editor->selection.all = false;
    editor->active_row = row;
    editor->active_col = 0;
    alg_widget_set_focus(widget);
    alg_widget_invalidate(widget);
    return 1;
}

void ALG_CALL algui_code_editor_clear_selection(alg_widget widget) {
    auto* editor = code_of(widget);
    if (!editor) return;
    clear_row_selection(*editor);
    reset_drag_state(*editor);
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_code_editor_has_row_selection(alg_widget widget) {
    const auto* editor = code_of(widget);
    return (editor && has_row_selection(*editor)) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_is_row_selected(alg_widget widget, int32_t row) {
    const auto* editor = code_of(widget);
    return (editor && is_row_selected(*editor, row)) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_selected_row_count(alg_widget widget) {
    const auto* editor = code_of(widget);
    return editor ? selected_row_count(*editor) : 0;
}

int32_t ALG_CALL algui_code_editor_copy_selection(alg_widget widget) {
    auto* editor = code_of(widget);
    if (!editor) return 0;
    const bool edit_mode = (editor->row >= 0 || editor->editing_param);
    return copy_selection_action(widget, *editor, edit_mode) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_cut_selection(alg_widget widget) {
    auto* editor = code_of(widget);
    if (!editor || editor->readonly) return 0;
    const bool edit_mode = (editor->row >= 0 || editor->editing_param);
    return cut_selection_action(widget, *editor, edit_mode, false) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_paste_selection(alg_widget widget) {
    auto* editor = code_of(widget);
    if (!editor || editor->readonly) return 0;
    const bool edit_mode = (editor->row >= 0 || editor->editing_param) && editor->input.widget != 0 &&
                           !has_row_selection(*editor);
    return handle_editor_paste(widget, *editor, edit_mode) ? 1 : 0;
}

int32_t ALG_CALL algui_code_editor_delete_selection(alg_widget widget) {
    auto* editor = code_of(widget);
    if (!editor) return 0;
    return delete_selection_action(widget, *editor, false) ? 1 : 0;
}

void ALG_CALL algui_code_editor_on_hover(alg_widget widget, algui_code_editor_hover_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->hover_cb = fn;
        editor->hover_user = user;
        if (!fn) {
            editor->hover_pending = false;
            editor->hover_active = false;
            editor->hover_dwell_ms = 0.0f;
        }
    }
}

int32_t ALG_CALL algui_code_editor_hit_test(alg_widget widget, float window_x, float window_y,
                                            algui_code_hover_info* out_info) {
    auto* editor = code_of(widget);
    if (!editor || !algui::abi::output_fits(out_info)) return 0;
    const alg_rect body = alg_widget_get_bounds(widget);
    sync_view(widget, *editor, body);
    return code_editor_hit_test_local(widget, *editor, body, window_x - body.x, window_y - body.y, *out_info) ? 1 : 0;
}

void ALG_CALL algui_code_editor_on_ctrl_click(alg_widget widget, algui_code_editor_ctrl_click_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->ctrl_click_cb = fn;
        editor->ctrl_click_user = user;
        if (!fn) clear_ctrl_link_hover(widget, *editor);
    }
}

void ALG_CALL algui_code_editor_on_ctrl_probe(alg_widget widget, algui_code_editor_ctrl_click_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->ctrl_probe_cb = fn;
        editor->ctrl_probe_user = user;
    }
}

void ALG_CALL algui_code_editor_on_context_menu(alg_widget widget,
                                                algui_code_editor_context_menu_fn fn, void* user) {
    if (auto* editor = code_of(widget)) {
        editor->context_menu_cb = fn;
        editor->context_menu_user = user;
    }
}

int32_t ALG_CALL algui_code_editor_can_exec_action(alg_widget widget, int32_t action, int32_t param) {
    auto* editor = code_of(widget);
    if (!editor || !editor->source_mode || editor->rows.empty()) return 0;
    if (editor->readonly && !readonly_code_action(action)) return 0;
    const int cur = active_or_edit_row(*editor);
    if (cur < 0 || cur >= static_cast<int>(editor->declarations.size())) return 0;
    const DeclarationRow decl = editor->declarations[static_cast<size_t>(cur)];
    const Declaration kind = decl.kind;
    const Declaration eff_kind = decl_effective_kind(decl.kind, decl.host_kind);
    switch (action) {
        case ALGUI_CODE_ACT_INSERT_NEW_LINE:
            return (kind == Declaration::None || kind == Declaration::Local || kind == Declaration::Param ||
                    kind == Declaration::AssemblyVar || kind == Declaration::Global ||
                    kind == Declaration::Member || kind == Declaration::Constant ||
                    kind == Declaration::DllParam) ? 1 : 0;
        case ALGUI_CODE_ACT_INSERT_LINE_BELOW:
            return 1;
        case ALGUI_CODE_ACT_DELETE_LINE:
            return (!assembly_row(kind) || has_row_selection(*editor)) ? 1 : 0;
        case ALGUI_CODE_ACT_DUPLICATE_LINE:
            return (kind == Declaration::None || kind == Declaration::Local || kind == Declaration::Param ||
                    kind == Declaration::AssemblyVar || kind == Declaration::Global ||
                    kind == Declaration::Member || kind == Declaration::Constant ||
                    kind == Declaration::DllParam) ? 1 : 0;
        case ALGUI_CODE_ACT_INSERT_LOCAL_VAR:
            return find_enclosing_sub_row(*editor, cur) >= 0 ? 1 : 0;
        case ALGUI_CODE_ACT_INSERT_PARAM:
            return (find_enclosing_sub_row(*editor, cur) >= 0 || dll_row(eff_kind)) ? 1 : 0;
        case ALGUI_CODE_ACT_INSERT_DECL_AFTER:
            return (kind == Declaration::Assembly || kind == Declaration::Class ||
                    kind == Declaration::AssemblyVar || kind == Declaration::Global ||
                    kind == Declaration::DataType || kind == Declaration::Member ||
                    kind == Declaration::Constant || dll_row(eff_kind) ||
                    kind == Declaration::Local || kind == Declaration::Param) ? 1 : 0;
        case ALGUI_CODE_ACT_FORMAT_CURRENT_LINE:
            return kind == Declaration::None ? 1 : 0;
        case ALGUI_CODE_ACT_COMMENT_LINES:
        case ALGUI_CODE_ACT_UNCOMMENT_LINES: {
            int lo = cur, hi = cur;
            if (has_row_selection(*editor)) {
                lo = editor->selection.ranges.front().first;
                hi = editor->selection.ranges.back().last;
            }
            for (int r = lo; r <= hi && r < static_cast<int>(editor->declarations.size()); ++r) {
                if (editor->declarations[static_cast<size_t>(r)].kind == Declaration::None) return 1;
            }
            return 0;
        }
        case ALGUI_CODE_ACT_FOLD_ENCLOSING:
        case ALGUI_CODE_ACT_UNFOLD_ENCLOSING:
        case ALGUI_CODE_ACT_PREV_SUB:
        case ALGUI_CODE_ACT_NEXT_SUB:
        case ALGUI_CODE_ACT_TOGGLE_BOOKMARK:
        case ALGUI_CODE_ACT_TOGGLE_BREAKPOINT:
            return 1;
        case ALGUI_CODE_ACT_WRAP_BLOCK: {
            if (!wrap_block_spec_for(param)) return 0;
            int lo = cur, hi = cur;
            if (has_row_selection(*editor)) {
                lo = editor->selection.ranges.front().first;
                hi = editor->selection.ranges.back().last;
            }
            for (int r = lo; r <= hi && r < static_cast<int>(editor->declarations.size()); ++r) {
                if (editor->declarations[static_cast<size_t>(r)].kind != Declaration::None) return 0;
            }
            return 1;
        }
        case ALGUI_CODE_ACT_CONVERT_BLOCK:
            return (wrap_block_spec_for(param) && find_innermost_enclosing_flow(*editor, cur, false) != nullptr) ? 1 : 0;
        case ALGUI_CODE_ACT_INSERT_SWITCH_CASE:
            return find_innermost_enclosing_flow(*editor, cur, true) != nullptr ? 1 : 0;
        case ALGUI_CODE_ACT_PREV_BOOKMARK:
        case ALGUI_CODE_ACT_NEXT_BOOKMARK:
            for (uint32_t fl : editor->row_flags) if (fl & ALGUI_CODE_ROW_BOOKMARK) return 1;
            return 0;
        case ALGUI_CODE_ACT_CLEAR_ALL_BREAKPOINTS:
            for (uint32_t fl : editor->row_flags) if (fl & ALGUI_CODE_ROW_BREAKPOINT) return 1;
            return 0;
        case ALGUI_CODE_ACT_GOTO_EXEC_ROW:
            for (uint32_t fl : editor->row_flags) if (fl & ALGUI_CODE_ROW_EXEC) return 1;
            return 0;
        default:
            return 0;
    }
}

int32_t ALG_CALL algui_code_editor_exec_action(alg_widget widget, int32_t action, int32_t param) {
    auto* editor = code_of(widget);
    if (!editor || !editor->source_mode || editor->rows.empty()) return 0;
    if (editor->readonly && !readonly_code_action(action)) return 0;
    const int cur = active_or_edit_row(*editor);
    if (cur < 0 || cur >= static_cast<int>(editor->declarations.size())) return 0;
    switch (action) {
        case ALGUI_CODE_ACT_INSERT_NEW_LINE:
            return insert_before_current_row(widget, *editor) ? 1 : 0;
        case ALGUI_CODE_ACT_INSERT_LINE_BELOW:
            return insert_blank_row_below(widget, *editor) ? 1 : 0;
        case ALGUI_CODE_ACT_DELETE_LINE:
            return algui_code_editor_delete_selection(widget);
        case ALGUI_CODE_ACT_DUPLICATE_LINE:
            return duplicate_current_row(widget, *editor, false) ? 1 : 0;
        case ALGUI_CODE_ACT_INSERT_LOCAL_VAR:
            return insert_local_variable_in_current_sub(widget, *editor) ? 1 : 0;
        case ALGUI_CODE_ACT_INSERT_PARAM:
            return insert_param_in_current_sub(widget, *editor) ? 1 : 0;
        case ALGUI_CODE_ACT_INSERT_DECL_AFTER: {
            if (editor->row >= 0) finish(widget, *editor, true, false, false, false);
            if (editor->declarations.empty()) return 0;
            const int safe_cur = std::clamp(cur, 0, static_cast<int>(editor->declarations.size()) - 1);
            const DeclarationRow cur_decl = editor->declarations[static_cast<size_t>(safe_cur)];
            const Declaration cur_kind = cur_decl.kind;
            if (cur_kind == Declaration::Assembly || cur_kind == Declaration::Class) {
                const int after = find_decl_cluster_end(*editor, safe_cur, cur_kind);
                return insert_declaration_after_row(widget, *editor, after, Declaration::AssemblyVar) ? 1 : 0;
            }
            if (cur_kind == Declaration::DataType) {
                const int after = find_decl_cluster_end(*editor, safe_cur, Declaration::DataType);
                return insert_declaration_after_row(widget, *editor, after, Declaration::Member) ? 1 : 0;
            }
            if (cur_kind == Declaration::DllCmd || cur_kind == Declaration::DllLib || cur_kind == Declaration::DllApi ||
                (cur_kind == Declaration::Attribute && cur_decl.host_kind == Declaration::DllCmd)) {
                const int after = find_decl_cluster_end(*editor, safe_cur, Declaration::DllCmd);
                return insert_declaration_after_row(widget, *editor, after, Declaration::DllParam) ? 1 : 0;
            }
            if (cur_kind == Declaration::Attribute && cur_decl.host_kind == Declaration::DllParam) {
                int after = safe_cur;
                const int n = static_cast<int>(editor->declarations.size());
                while (after + 1 < n &&
                       editor->declarations[static_cast<size_t>(after + 1)].kind == Declaration::Attribute &&
                       editor->declarations[static_cast<size_t>(after + 1)].host_kind == Declaration::DllParam) {
                    ++after;
                }
                return insert_declaration_after_row(widget, *editor, after, Declaration::DllParam) ? 1 : 0;
            }
            if (cur_kind == Declaration::Local) return insert_local_variable_in_current_sub(widget, *editor) ? 1 : 0;
            if (cur_kind == Declaration::Param) return insert_param_in_current_sub(widget, *editor) ? 1 : 0;
            if (cur_kind == Declaration::AssemblyVar || cur_kind == Declaration::Global ||
                cur_kind == Declaration::Member || cur_kind == Declaration::Constant ||
                cur_kind == Declaration::DllParam) {
                return insert_declaration_after_row(widget, *editor, safe_cur, cur_kind) ? 1 : 0;
            }
            return 0;
        }
        case ALGUI_CODE_ACT_FORMAT_CURRENT_LINE:
            return format_current_statement_line(widget, *editor) ? 1 : 0;
        case ALGUI_CODE_ACT_COMMENT_LINES:
        case ALGUI_CODE_ACT_UNCOMMENT_LINES: {
            int lo = cur, hi = cur;
            if (has_row_selection(*editor)) {
                lo = editor->selection.ranges.front().first;
                hi = editor->selection.ranges.back().last;
            }
            return apply_comment_rows(widget, *editor, lo, hi,
                                      action == ALGUI_CODE_ACT_COMMENT_LINES ? CommentOp::Comment : CommentOp::Uncomment,
                                      false) ? 1 : 0;
        }
        case ALGUI_CODE_ACT_FOLD_ENCLOSING:
            return fold_or_unfold_enclosing(widget, *editor, true) ? 1 : 0;
        case ALGUI_CODE_ACT_UNFOLD_ENCLOSING:
            return fold_or_unfold_enclosing(widget, *editor, false) ? 1 : 0;
        case ALGUI_CODE_ACT_PREV_SUB:
            return jump_adjacent_sub(widget, *editor, -1, false) ? 1 : 0;
        case ALGUI_CODE_ACT_NEXT_SUB:
            return jump_adjacent_sub(widget, *editor, +1, false) ? 1 : 0;
        case ALGUI_CODE_ACT_WRAP_BLOCK:
            return wrap_lines_in_block(widget, *editor, param) ? 1 : 0;
        case ALGUI_CODE_ACT_CONVERT_BLOCK:
            return convert_enclosing_block(widget, *editor, param) ? 1 : 0;
        case ALGUI_CODE_ACT_INSERT_SWITCH_CASE:
            return insert_switch_branch_at_cur(widget, *editor) ? 1 : 0;
        case ALGUI_CODE_ACT_TOGGLE_BOOKMARK:
            toggle_row_flag(widget, *editor, cur, ALGUI_CODE_ROW_BOOKMARK);
            return 1;
        case ALGUI_CODE_ACT_PREV_BOOKMARK:
            return jump_bookmark_dir(widget, *editor, -1) ? 1 : 0;
        case ALGUI_CODE_ACT_NEXT_BOOKMARK:
            return jump_bookmark_dir(widget, *editor, +1) ? 1 : 0;
        case ALGUI_CODE_ACT_TOGGLE_BREAKPOINT:
            toggle_row_flag(widget, *editor, cur, ALGUI_CODE_ROW_BREAKPOINT);
            return 1;
        case ALGUI_CODE_ACT_CLEAR_ALL_BREAKPOINTS: {
            bool any = false;
            for (auto& fl : editor->row_flags) {
                if (fl & ALGUI_CODE_ROW_BREAKPOINT) {
                    fl &= ~ALGUI_CODE_ROW_BREAKPOINT;
                    any = true;
                }
            }
            if (any) alg_widget_invalidate(widget);
            return any ? 1 : 0;
        }
        case ALGUI_CODE_ACT_GOTO_EXEC_ROW: {
            for (size_t r = 0; r < editor->row_flags.size(); ++r) {
                if (editor->row_flags[r] & ALGUI_CODE_ROW_EXEC) {
                    if (editor->row >= 0) finish(widget, *editor, true, false);
                    focus_cell(widget, *editor, static_cast<int>(r), 0, false);
                    return 1;
                }
            }
            return 0;
        }
        default:
            return 0;
    }
}
