#include "code_editor_internal.h"

#include "../base/edit_line.h"
#include "../shared/extras_util.h"

#include <cmath>
#include <cstdio>

namespace algui::code_editor {

namespace {

bool is_ctrl_link_ident_byte(unsigned char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '_' || c >= 0x80u;
}

bool compute_ctrl_link_rect(alg_widget self, CodeEditor& editor, const alg_rect& body,
                            const algui_code_hover_info& hi, alg_rect& out_rect) {
    if (hi.row < 0 || static_cast<size_t>(hi.row) >= editor.rows.size() || hi.on_heading != 0)
        return false;
    const auto& cells = editor.rows[static_cast<size_t>(hi.row)];
    const bool is_decl = static_cast<size_t>(hi.row) < editor.declarations.size() &&
                         editor.declarations[static_cast<size_t>(hi.row)].kind != Declaration::None;
    if (is_decl) {
        if (hi.column < 0 || static_cast<size_t>(hi.column) >= cells.size()) return false;
        const std::string& txt = cells[static_cast<size_t>(hi.column)].text;
        if (txt.empty()) return false;
        const alg_rect cr = cell_rect(editor, body, hi.row, hi.column);
        const float pad = cell_padding(editor, hi.row);
        const float tw = std::min(std::max(10.0f, table_text_width(self, txt)), std::max(0.0f, cr.w - pad * 2.0f));
        out_rect = {cr.x + pad, cr.y + 1.0f, tw, std::max(4.0f, cr.h - 2.0f)};
        return tw > 2.0f;
    }
    if (hi.byte_offset < 0 || cells.empty()) return false;
    const char* live_raw = (editor.row == hi.row && editor.column == 0 && !editor.editing_param && editor.input.widget)
        ? alg_widget_get_text(editor.input.widget) : nullptr;
    const std::string_view text = live_raw ? std::string_view(live_raw) : std::string_view(cells[0].text);
    if (text.empty()) return false;
    size_t pos = std::min<size_t>(static_cast<size_t>(hi.byte_offset), text.size());
    if (pos == text.size() && pos > 0) --pos;
    if (pos < text.size() && (text[pos] == '#' || text[pos] == '&') &&
        pos + 1 < text.size() && is_ctrl_link_ident_byte(static_cast<unsigned char>(text[pos + 1]))) {
        ++pos;
    }
    if (pos >= text.size() || !is_ctrl_link_ident_byte(static_cast<unsigned char>(text[pos])))
        return false;
    size_t b = pos, e = pos;
    while (b > 0 && is_ctrl_link_ident_byte(static_cast<unsigned char>(text[b - 1]))) --b;
    while (e < text.size() && is_ctrl_link_ident_byte(static_cast<unsigned char>(text[e]))) ++e;
    if (b > 0 && (text[b - 1] == '#' || text[b - 1] == '&')) --b;
    if (e <= b) return false;

    const alg_rect cr = cell_rect(editor, body, hi.row, 0);
    const float pad = cell_padding(editor, hi.row);
    const float scroll_x = (editor.row == hi.row && editor.column == 0 && !editor.editing_param && editor.input.widget)
        ? compute_input_scroll_x(self, editor.input.widget, text, pad) : 0.0f;
    const float tx = cr.x + pad - scroll_x;
    std::vector<size_t> breaks;
    std::vector<float> px_pos;
    if (!measure_grapheme_xs(self, text, breaks, px_pos) || breaks.size() < 2) return false;
    auto x_for_byte = [&](size_t target) -> float {
        size_t i = 0;
        while (i + 1 < breaks.size() && breaks[i] < target) ++i;
        return tx + px_pos[i];
    };
    const float x0 = x_for_byte(b);
    const float x1 = x_for_byte(e);
    if (x1 <= x0 + 2.0f) return false;
    out_rect = {x0, hi.anchor_rect.y, x1 - x0, hi.anchor_rect.h};
    return true;
}

} // namespace

void normalize_sel_ranges(CodeEditor& editor) {
    const int n = static_cast<int>(editor.rows.size());
    if (n <= 0) {
        editor.selection.ranges.clear();
        editor.selection.anchor = editor.selection.focus = -1;
        editor.selection.all = false;
        return;
    }
    std::vector<RowRange> valid;
    valid.reserve(editor.selection.ranges.size());
    for (auto r : editor.selection.ranges) {
        if (r.first > r.last) std::swap(r.first, r.last);
        r.first = std::clamp(r.first, 0, n - 1);
        r.last = std::clamp(r.last, 0, n - 1);
        if (r.first <= r.last) valid.push_back(r);
    }
    std::sort(valid.begin(), valid.end(), [](const RowRange& a, const RowRange& b) {
        return a.first != b.first ? a.first < b.first : a.last < b.last;
    });
    editor.selection.ranges.clear();
    for (const auto& r : valid) {
        if (!editor.selection.ranges.empty() && r.first <= editor.selection.ranges.back().last + 1) {
            editor.selection.ranges.back().last = std::max(editor.selection.ranges.back().last, r.last);
        } else {
            editor.selection.ranges.push_back(r);
        }
    }
    editor.selection.all = (editor.selection.ranges.size() == 1 &&
                            editor.selection.ranges[0].first == 0 &&
                            editor.selection.ranges[0].last == n - 1);
}

void clear_row_selection(CodeEditor& editor) {
    editor.selection.ranges.clear();
    editor.selection.headings.clear();
    editor.selection.anchor = -1;
    editor.selection.focus = -1;
    editor.selection.all = false;
}

bool has_row_selection(const CodeEditor& editor) {
    return !editor.selection.ranges.empty();
}

bool is_row_selected(const CodeEditor& editor, int row) {
    if (row < 0 || editor.selection.ranges.empty()) return false;
    for (const auto& r : editor.selection.ranges) {
        if (row < r.first) return false;
        if (row <= r.last) return true;
    }
    return false;
}

bool can_drag_select_row(const CodeEditor& editor, int row) {
    if (row < 0 || row >= static_cast<int>(editor.rows.size())) return false;
    if (!editor.source_mode) return true;
    return static_cast<size_t>(row) < editor.declarations.size();
}

bool is_decl_heading_selected(const CodeEditor& editor, int row) {
    if (!editor.source_mode || row < 0 || static_cast<size_t>(row) >= editor.declarations.size()) return false;
    const auto& data = editor.declarations[static_cast<size_t>(row)];
    if (!data.heading || data.kind == Declaration::None) return false;
    if (!is_row_selected(editor, row)) return false;
    if (assembly_row(data.kind) || data.kind == Declaration::Sub ||
        data.kind == Declaration::DataType || data.kind == Declaration::DllCmd) {
        return true;
    }
    if (editor.selection.all || editor.selection.headings.count(row) != 0) return true;
    if (row > 0 && is_row_selected(editor, row - 1)) return true;
    return false;
}

float declaration_table_width(const CodeEditor& editor, int row) {
    if (!editor.source_mode || row < 0 || static_cast<size_t>(row) >= editor.declarations.size()) return 0.0f;
    const auto& data = editor.declarations[static_cast<size_t>(row)];
    if (data.kind == Declaration::None || data.table < 0 ||
        static_cast<size_t>(data.table) >= editor.table_widths.size()) return 0.0f;
    const auto& widths = editor.table_widths[static_cast<size_t>(data.table)];
    const Declaration eff_kind = decl_effective_kind(data.kind, data.host_kind);
    const int slots = decl_visual_slot_count(eff_kind);
    float total = 0.0f;
    for (int i = 0; i < slots; ++i) {
        total += widths[static_cast<size_t>(i)];
    }
    return total;
}

int selected_row_count(const CodeEditor& editor) {
    int total = 0;
    for (const auto& r : editor.selection.ranges) {
        total += (r.last - r.first + 1);
    }
    return total;
}

void set_single_row_range(CodeEditor& editor, int anchor, int focus) {
    const int n = static_cast<int>(editor.rows.size());
    if (n <= 0) { clear_row_selection(editor); return; }
    anchor = std::clamp(anchor, 0, n - 1);
    focus = std::clamp(focus, 0, n - 1);
    editor.selection.ranges = {{std::min(anchor, focus), std::max(anchor, focus)}};
    editor.selection.anchor = anchor;
    editor.selection.focus = focus;
    editor.selection.all = (editor.selection.ranges[0].first == 0 && editor.selection.ranges[0].last == n - 1);
}

void add_row_range(CodeEditor& editor, int a, int b) {
    const int n = static_cast<int>(editor.rows.size());
    if (n <= 0) return;
    if (a > b) std::swap(a, b);
    editor.selection.ranges.push_back({std::clamp(a, 0, n - 1), std::clamp(b, 0, n - 1)});
    normalize_sel_ranges(editor);
}

void remove_row_range(CodeEditor& editor, int a, int b) {
    if (editor.selection.ranges.empty()) return;
    if (a > b) std::swap(a, b);
    std::vector<RowRange> next;
    next.reserve(editor.selection.ranges.size() + 1);
    for (const auto& r : editor.selection.ranges) {
        if (b < r.first || a > r.last) {
            next.push_back(r);
            continue;
        }
        if (a > r.first) next.push_back({r.first, a - 1});
        if (b < r.last) next.push_back({b + 1, r.last});
    }
    editor.selection.ranges = std::move(next);
    normalize_sel_ranges(editor);
    if (editor.selection.ranges.empty()) {
        editor.selection.anchor = -1;
        editor.selection.focus = -1;
    }
}

void reset_drag_state(CodeEditor& editor) {
    editor.drag.mode = DragMode::None;
    editor.drag.start_row = -1;
    editor.drag.start_col = 0;
    editor.drag.anchor_cp = 0;
    editor.drag.crossed_row = false;
    editor.drag.ctrl_remove = false;
    editor.drag.cross_row = false;
    editor.drag.base_ranges.clear();
    editor.drag.autoscroll_accum_ms = 0.0f;
}

void reveal_row(CodeEditor& editor, int row) {
    if (row < 0 || row >= static_cast<int>(editor.rows.size())) return;
    bool changed = false;
    for (auto& flow : editor.flows) {
        if (flow.folded && row > flow.first && row <= flow.last) {
            flow.folded = false;
            changed = true;
        }
        if (flow.else_folded && flow.otherwise >= 0 && row >= flow.otherwise && row <= flow.last) {
            flow.else_folded = false;
            changed = true;
        }
    }
    if (editor.source_mode) {
        for (int r = 0; r < static_cast<int>(editor.declarations.size()); ++r) {
            if (editor.declarations[static_cast<size_t>(r)].kind == Declaration::Sub &&
                editor.declarations[static_cast<size_t>(r)].sub_folded) {
                const int end = sub_body_end(editor, r);
                if (row > r && row <= end) {
                    editor.declarations[static_cast<size_t>(r)].sub_folded = false;
                    changed = true;
                }
            }
        }
    }
    if (changed) editor.layout_dirty = true;
}

void scroll_row_into_view(alg_widget self, CodeEditor& editor, int row) {
    if (row < 0 || row >= static_cast<int>(editor.rows.size())) return;
    reveal_row(editor, row);
    const alg_rect body = alg_widget_get_bounds(self);
    sync_view(self, editor, body);
    const int slot = editor.slots[static_cast<size_t>(row)];
    if (slot < 0) return;
    const auto bounds = row_rect(editor, body, slot);
    const float head_extra = (editor.source_mode && editor.declarations[static_cast<size_t>(row)].heading)
        ? editor.metrics.table_row_h : 0.0f;
    const float top = bounds.y - head_extra;
    const float bottom = bounds.y + bounds.h;
    auto& vp = editor.viewport;
    const bool overscroll_on = editor.source_mode &&
        alg_widget_style_number(self, "code-scroll-beyond-last-line", 1.0f, ALG_STYLE_ANY_STATE) > 0.0f;
    const float bottom_pad = (overscroll_on && vp.view_h > editor.metrics.stmt_row_h * 6.0f)
        ? std::min(vp.view_h * 0.18f, editor.metrics.stmt_row_h * 3.0f) : 0.0f;
    if (top < body.y) vp.y -= (body.y - top);
    else if (bottom > body.y + vp.view_h) vp.y += (bottom - (body.y + vp.view_h)) + bottom_pad;
    vp.clamp();
    alg_widget_invalidate(self);
}

int pick_editable_col(const CodeEditor& editor, int row, int preferred, bool skip_flags) {
    if (row < 0 || row >= static_cast<int>(editor.rows.size())) return -1;
    const auto& cells = editor.rows[static_cast<size_t>(row)];
    const auto ok = [&](int c) {
        if (c < 0 || c >= static_cast<int>(cells.size())) return false;
        if (!cells[static_cast<size_t>(c)].editable) return false;
        if (skip_flags && editor.source_mode && is_flag_cell(editor, row, c)) return false;
        return true;
    };
    if (ok(preferred)) return preferred;
    for (int c = 0; c < static_cast<int>(cells.size()); ++c) {
        if (ok(c)) return c;
    }
    if (skip_flags) {
        for (int c = 0; c < static_cast<int>(cells.size()); ++c) {
            if (cells[static_cast<size_t>(c)].editable) return c;
        }
    }
    return -1;
}

int step_visible_row(const CodeEditor& editor, int row, int delta) {
    if (editor.visible.empty()) return -1;
    int slot = (row >= 0 && row < static_cast<int>(editor.slots.size()))
        ? editor.slots[static_cast<size_t>(row)] : -1;
    if (slot < 0) slot = delta >= 0 ? 0 : static_cast<int>(editor.visible.size()) - 1;
    else slot = std::clamp(slot + delta, 0, static_cast<int>(editor.visible.size()) - 1);
    return editor.visible[static_cast<size_t>(slot)];
}

int row_at_local_y(const CodeEditor& editor, float local_y) {
    if (editor.visible.empty() || editor.slot_tops.empty()) return -1;
    bool on_heading = false;
    int slot = hit_slot_or_heading(editor, local_y, on_heading);
    slot = std::clamp(slot, 0, static_cast<int>(editor.visible.size()) - 1);
    return editor.visible[static_cast<size_t>(slot)];
}

void select_all_rows(alg_widget self, CodeEditor& editor) {
    if (editor.row >= 0 || editor.editing_param) finish(self, editor, true, false);
    if (editor.rows.empty()) return;
    reset_drag_state(editor);
    const int last = static_cast<int>(editor.rows.size()) - 1;
    set_single_row_range(editor, 0, last);
    editor.selection.all = true;
    if (editor.active_row < 0) editor.active_row = 0;
    editor.active_col = 0;
    alg_widget_set_focus(self);
    alg_widget_invalidate(self);
}

bool select_block_or_sub_at(alg_widget self, CodeEditor& editor, int row) {
    if (row < 0 || row >= static_cast<int>(editor.rows.size())) return false;
    if (editor.row >= 0 || editor.editing_param) finish(self, editor, true, false);
    int lo = row, hi = row;
    if (editor.source_mode && static_cast<size_t>(row) < editor.declarations.size()) {
        if (editor.declarations[static_cast<size_t>(row)].kind == Declaration::Sub) {
            hi = std::max(row, sub_body_end(editor, row));
        } else {
            for (const auto& f : editor.flows) {
                if (f.first == row && f.last > hi) hi = f.last;
            }
        }
    }
    set_single_row_range(editor, lo, hi);
    editor.active_row = lo;
    editor.active_col = 0;
    alg_widget_set_focus(self);
    alg_widget_invalidate(self);
    return true;
}

int hit_slot_or_heading(const CodeEditor& editor, float local_y, bool& out_on_heading) {
    out_on_heading = false;
    if (editor.visible.empty() || editor.slot_tops.empty()) return -1;
    const float doc_y = local_y + editor.viewport.y;
    const int raw_slot = slot_at_doc_y(editor, doc_y);
    if (editor.source_mode) {
        const int next_slot = raw_slot + 1;
        if (next_slot >= 0 && next_slot < static_cast<int>(editor.visible.size())) {
            const int next_row = editor.visible[static_cast<size_t>(next_slot)];
            if (static_cast<size_t>(next_row) < editor.declarations.size() &&
                editor.declarations[static_cast<size_t>(next_row)].heading) {
                const float head_top = editor.slot_tops[static_cast<size_t>(next_slot)] - editor.metrics.table_row_h;
                if (doc_y >= head_top && doc_y < editor.slot_tops[static_cast<size_t>(next_slot)]) {
                    out_on_heading = true;
                    return next_slot;
                }
            }
        }
    }
    return raw_slot;
}

void dismiss_hover(alg_widget self, CodeEditor& editor) {
    editor.hover_pending = false;
    editor.hover_dwell_ms = 0.0f;
    if (editor.hover_active) {
        editor.hover_active = false;
        editor.hover_active_row = -1;
        editor.hover_active_col = -1;
        editor.hover_active_heading = 0;
        editor.hover_active_tag.clear();
        if (editor.hover_cb) {
            algui_code_hover_info hi{};
            hi.struct_size = sizeof(hi);
            hi.active = 0;
            hi.row = -1;
            hi.column = -1;
            hi.byte_offset = -1;
            editor.hover_cb(self, &hi, editor.hover_user);
        }
    }
}

bool code_editor_hit_test_local(alg_widget self, CodeEditor& editor, const alg_rect& body,
                                float local_x, float local_y, algui_code_hover_info& out) {
    out = {};
    out.struct_size = sizeof(out);
    out.active = 1;
    out.row = -1;
    out.column = -1;
    out.byte_offset = -1;
    if (!editor.source_mode || editor.visible.empty()) return false;
    auto& vp = editor.viewport;
    if (local_x < 0.0f || local_y < 0.0f || local_x >= vp.view_w || local_y >= vp.view_h) return false;
    const float fixed = 22.0f + editor.number_gutter + editor.fold_gutter;
    if (local_x < 22.0f) {
        bool on_heading_g = false;
        const int slot_g = hit_slot_or_heading(editor, local_y, on_heading_g);
        if (!on_heading_g && slot_g >= 0 && slot_g < static_cast<int>(editor.visible.size())) {
            const int r_g = editor.visible[static_cast<size_t>(slot_g)];
            const uint32_t fl_g = static_cast<size_t>(r_g) < editor.row_flags.size()
                ? editor.row_flags[static_cast<size_t>(r_g)] : 0u;
            if (fl_g & (ALGUI_CODE_ROW_ERROR | ALGUI_CODE_ROW_WARNING)) {
                const alg_rect gb = row_rect(editor, body, slot_g);
                if (body.y + local_y >= gb.y && body.y + local_y < gb.y + gb.h) {
                    out.row = r_g;
                    out.column = -1;
                    out.on_heading = 3; // 3 = 左侧装订栏诊断徽标
                    out.byte_offset = -1;
                    out.anchor_rect = {body.x + 2.0f, gb.y, 18.0f, gb.h};
                    return true;
                }
            }
        }
        return false;
    }
    if (local_x < fixed) return false;

    bool on_heading = false;
    const int slot = hit_slot_or_heading(editor, local_y, on_heading);
    if (slot < 0 || slot >= static_cast<int>(editor.visible.size())) return false;
    const int row = editor.visible[static_cast<size_t>(slot)];
    const alg_rect bounds = row_rect(editor, body, slot);
    const float px = body.x + local_x;
    const float py = body.y + local_y;

    if (on_heading) {
        if (static_cast<size_t>(row) >= editor.declarations.size()) return false;
        const auto& data = editor.declarations[static_cast<size_t>(row)];
        if (!data.heading || data.kind == Declaration::None || data.table < 0 ||
            static_cast<size_t>(data.table) >= editor.table_widths.size()) return false;
        const auto& widths = editor.table_widths[static_cast<size_t>(data.table)];
        const Declaration eff_kind = decl_effective_kind(data.kind, data.host_kind);
        const auto* labels = declaration_titles(eff_kind, data.in_class);
        const float th = editor.metrics.table_row_h;
        float x = bounds.x;
        if (dll_span_row(eff_kind)) {
            const float w = declaration_table_width(editor, row);
            if (px >= x && px < x + w) {
                out.row = row;
                out.column = 0;
                out.on_heading = 1;
                out.anchor_rect = {x, bounds.y - th, w, th};
                if (labels && labels[0]) std::snprintf(out.heading_utf8, sizeof(out.heading_utf8), "%s", labels[0]);
                return true;
            }
            return false;
        }
        int hs0[8]{}, hs1[8]{};
        const int count = decl_header_visual_spans(eff_kind, hs0, hs1);
        for (int i = 0; i < count; ++i) {
            float w = 0.0f;
            for (int s = hs0[i]; s < hs1[i] && s < 8; ++s) w += widths[static_cast<size_t>(s)];
            if (px >= x && px < x + w) {
                out.row = row;
                out.column = i;
                out.on_heading = 1;
                out.anchor_rect = {x, bounds.y - th, w, th};
                if (labels && labels[i]) std::snprintf(out.heading_utf8, sizeof(out.heading_utf8), "%s", labels[i]);
                return true;
            }
            x += w;
        }
        return false;
    }

    if (py >= bounds.y + bounds.h) {
        if (const auto pt = editor.param_tables.find(row); pt != editor.param_tables.end()) {
            std::string p_callee;
            int p_idx = -1;
            int p_col = -1;
            alg_rect p_rect{};
            if (hit_test_param_hover_node(editor, body, pt->second, px, py,
                                          p_callee, p_idx, p_col, p_rect)) {
                out.row = row;
                out.column = p_idx;
                out.on_heading = 2; // 2 = 展开参数表行（heading_utf8 携带 callee，column 为参数序号）
                out.byte_offset = p_col;
                out.anchor_rect = p_rect;
                std::snprintf(out.heading_utf8, sizeof(out.heading_utf8), "%s", p_callee.c_str());
                return true;
            }
        }
        return false;
    }
    if (py < bounds.y) return false;
    if (static_cast<size_t>(row) >= editor.declarations.size()) return false;
    const auto& data = editor.declarations[static_cast<size_t>(row)];
    const auto& cells = editor.rows[static_cast<size_t>(row)];

    if (data.kind != Declaration::None) {
        const float tw = declaration_table_width(editor, row);
        if (px < bounds.x || px >= bounds.x + tw) return false;
        for (int c = 0; c < static_cast<int>(cells.size()); ++c) {
            const alg_rect cr = cell_rect(editor, body, row, c);
            if (px >= cr.x && px < cr.x + cr.w) {
                out.row = row;
                out.column = c;
                out.on_heading = 0;
                out.byte_offset = -1;
                out.anchor_rect = cr;
                return true;
            }
        }
        return false;
    }

    // 语句行：命中字形盒内返回精确字节偏移；若该行带有编译错误/警告，悬停空白处也命中行以便弹出诊断详情
    const uint32_t stmt_rflags = static_cast<size_t>(row) < editor.row_flags.size()
        ? editor.row_flags[static_cast<size_t>(row)] : 0u;
    const bool has_row_diag = (stmt_rflags & (ALGUI_CODE_ROW_ERROR | ALGUI_CODE_ROW_WARNING)) != 0u;
    if (cells.empty()) return false;
    const char* live_raw = (editor.row == row && editor.column == 0 && !editor.editing_param && editor.input.widget)
        ? alg_widget_get_text(editor.input.widget) : nullptr;
    const std::string_view text = live_raw ? std::string_view(live_raw) : std::string_view(cells[0].text);
    const alg_rect cr = cell_rect(editor, body, row, 0);
    if (text.empty()) {
        if (!has_row_diag) return false;
        out.row = row;
        out.column = 0;
        out.on_heading = 0;
        out.byte_offset = -1;
        out.anchor_rect = {std::max(cr.x, px - 4.0f), bounds.y, 16.0f, bounds.h};
        return true;
    }
    const float pad = cell_padding(editor, row);
    const float scroll_x = (editor.row == row && editor.column == 0 && !editor.editing_param && editor.input.widget)
        ? compute_input_scroll_x(self, editor.input.widget, text, pad) : 0.0f;
    const float tx = cr.x + pad - scroll_x;
    std::vector<size_t> breaks;
    std::vector<float> pos;
    if (!measure_grapheme_xs(self, text, breaks, pos) || breaks.size() < 2) return false;
    const float rel_x = px - tx;
    if (rel_x < -1.0f || rel_x >= pos.back() + 2.0f) {
        if (!has_row_diag) return false;
        out.row = row;
        out.column = 0;
        out.on_heading = 0;
        out.byte_offset = -1;
        out.anchor_rect = {std::max(tx, std::min(px, tx + pos.back())), bounds.y, 16.0f, bounds.h};
        return true;
    }
    size_t idx = 0;
    const size_t n_clusters = breaks.size() - 1;
    while (idx + 1 < n_clusters && rel_x >= pos[idx + 1]) ++idx;
    const float gx0 = tx + pos[idx];
    const float gx1 = tx + pos[idx + 1];
    out.row = row;
    out.column = 0;
    out.on_heading = 0;
    out.byte_offset = static_cast<int32_t>(breaks[idx]);
    out.anchor_rect = {gx0, bounds.y, std::max(8.0f, gx1 - gx0), bounds.h};
    return true;
}

void clear_ctrl_link_hover(alg_widget self, CodeEditor& editor) {
    if (!editor.ctrl_link_active) return;
    editor.ctrl_link_active = false;
    editor.ctrl_link_row = -1;
    editor.ctrl_link_col = -1;
    editor.ctrl_link_byte = -1;
    editor.ctrl_link_rect = {};
    alg_widget_invalidate(self);
}

void update_ctrl_link_hover(alg_widget self, CodeEditor& editor, const alg_rect& body,
                            float local_x, float local_y, bool ctrl_only) {
    if (!ctrl_only || !editor.ctrl_click_cb || editor.drag.mode != DragMode::None || editor.viewport.dragging) {
        clear_ctrl_link_hover(self, editor);
        return;
    }
    algui_code_hover_info hi{};
    if (!code_editor_hit_test_local(self, editor, body, local_x, local_y, hi) || hi.on_heading != 0) {
        clear_ctrl_link_hover(self, editor);
        return;
    }
    if (editor.ctrl_probe_cb &&
        !editor.ctrl_probe_cb(self, hi.row, hi.column, hi.byte_offset, editor.ctrl_probe_user)) {
        clear_ctrl_link_hover(self, editor);
        return;
    }
    alg_rect link_r{};
    if (!compute_ctrl_link_rect(self, editor, body, hi, link_r)) {
        clear_ctrl_link_hover(self, editor);
        return;
    }
    const bool changed = !editor.ctrl_link_active ||
                         editor.ctrl_link_row != hi.row ||
                         editor.ctrl_link_col != hi.column ||
                         std::fabs(editor.ctrl_link_rect.x - link_r.x) > 0.5f ||
                         std::fabs(editor.ctrl_link_rect.w - link_r.w) > 0.5f;
    editor.ctrl_link_active = true;
    editor.ctrl_link_row = hi.row;
    editor.ctrl_link_col = hi.column;
    editor.ctrl_link_byte = hi.byte_offset;
    editor.ctrl_link_rect = link_r;
    if (changed) alg_widget_invalidate(self);
}

void arm_hover_at(alg_widget self, CodeEditor& editor, const alg_rect& body, float local_x, float local_y) {
    if (!editor.hover_cb || !editor.source_mode || editor.drag.mode != DragMode::None ||
        editor.drag.cross_row || editor.viewport.dragging) {
        dismiss_hover(self, editor);
        return;
    }
    (void)body;
    if ((editor.hover_active || editor.hover_pending) &&
        local_x == editor.hover_local_x && local_y == editor.hover_local_y) return;
    if (editor.hover_active) dismiss_hover(self, editor);
    // 移动事件只重置时钟；停止后才计算字符命中和语义。
    editor.hover_since = std::chrono::steady_clock::now();
    editor.hover_local_x = local_x;
    editor.hover_local_y = local_y;
    editor.hover_dwell_ms = 0.0f;
    editor.hover_pending = true;
    const float hover_target_ms = std::clamp(
        alg_widget_style_number(self, ALGUI_CODE_HOVER_DWELL_MS, 700.0f, ALG_STATE_NORMAL),
        50.0f, 5000.0f);
    alg_widget_request_frame(self, hover_target_ms);
}

void resolve_attr_host_cell(CodeEditor& editor, const alg_rect& body, int row, int col,
                            int& anchor_row, int& anchor_col, alg_rect& anchor_rect) {
    const auto& cells = editor.rows[static_cast<size_t>(row)];
    anchor_row = row + std::min(0, cells[static_cast<size_t>(col)].span_rows);
    anchor_col = col + std::min(0, cells[static_cast<size_t>(col)].span_cols);
    if (editor.source_mode &&
        editor.declarations[static_cast<size_t>(anchor_row)].kind == Declaration::Attribute &&
        editor.declarations[static_cast<size_t>(anchor_row)].host_kind != Declaration::None &&
        !cells[static_cast<size_t>(col)].editable) {
        int hr = anchor_row - 1;
        while (hr > 0 && editor.declarations[static_cast<size_t>(hr)].kind == Declaration::Attribute) {
            --hr;
        }
        if (hr >= 0 && static_cast<size_t>(anchor_col) < editor.rows[static_cast<size_t>(hr)].size()) {
            anchor_row = hr;
            anchor_rect = cell_rect(editor, body, anchor_row, anchor_col);
        }
    }
}

} // namespace algui::code_editor
