// 数据、图表、办公套件及桌面栏位内置组件的反射属性读写与事件绑定适配器。
#include "extras_reflect_internal.h"
#include "shared/bar_reflection.h"

namespace algui::reflect_detail {
namespace {

using algui::extras::bar_reflection;
using algui::extras::menu_bar_reflection;

void rebuild_bar_chart(alg_widget w) {
    const char* cats_raw = alg_widget_style_string(w, "_bar-cats", "", ALG_STATE_NORMAL);
    const char* vals_raw = alg_widget_style_string(w, "_bar-vals", "", ALG_STATE_NORMAL);
    const auto cats = split_list(cats_raw ? cats_raw : "");
    const auto vals = parse_floats(vals_raw ? vals_raw : "");
    algui_bar_chart_clear(w);
    if (!cats.empty()) {
        std::vector<const char*> ptrs;
        ptrs.reserve(cats.size());
        for (const auto& c : cats) ptrs.push_back(c.c_str());
        algui_bar_chart_set_categories(w, ptrs.data(), static_cast<int32_t>(ptrs.size()));
    }
    if (!vals.empty()) {
        const alg_color c = alg_widget_style_color(w, "bar-color", {59, 130, 246, 255}, ALG_STATE_NORMAL);
        algui_bar_chart_add_series(w, "数据", vals.data(), static_cast<int32_t>(vals.size()), c);
    }
}

void rebuild_slash_table(alg_widget w) {
    const char* items_s = alg_widget_style_string(w, "_st-items", "", ALG_STATE_NORMAL);
    const char* dlab_s  = alg_widget_style_string(w, "_st-diag-labels", "部门|指标", ALG_STATE_NORMAL);
    const int32_t dmode = static_cast<int32_t>(alg_widget_style_number(w, "_st-diag-mode", 0.0f, ALG_STATE_NORMAL));
    const int32_t outer = static_cast<int32_t>(alg_widget_style_number(w, "_st-outer", float(ALGUI_LINE_DOUBLE_EQUAL), ALG_STATE_NORMAL));
    const int32_t grid  = static_cast<int32_t>(alg_widget_style_number(w, "_st-grid", float(ALGUI_LINE_SOLID), ALG_STATE_NORMAL));
    const char* col_s   = alg_widget_style_string(w, "_st-bcol", "#2A446C", ALG_STATE_NORMAL);
    alg_color bcol{42, 68, 108, 255};
    (void)parse_color_simple(col_s, bcol);

    const auto rows = split_list(items_s ? items_s : "", '|', '\n');
    std::vector<std::vector<std::string>> table;
    int32_t max_cols = 0;
    for (const auto& r : rows) {
        std::vector<std::string> cells;
        size_t pos = 0;
        std::string_view sv(r);
        while (pos <= sv.size()) {
            size_t sep = sv.find(',', pos);
            if (sep == std::string_view::npos) sep = sv.size();
            cells.emplace_back(trim_sv(sv.substr(pos, sep - pos)));
            if (sep == sv.size()) break;
            pos = sep + 1;
        }
        max_cols = std::max<int32_t>(max_cols, static_cast<int32_t>(cells.size()));
        table.push_back(std::move(cells));
    }
    const int32_t rc = std::max<int32_t>(2, static_cast<int32_t>(table.size()));
    const int32_t cc = std::max<int32_t>(2, max_cols);
    algui_slash_table_set_size(w, rc, cc);
    algui_slash_table_set_outer_border(w, outer, 1.4f, bcol);
    algui_slash_table_set_header_border(w, ALGUI_LINE_SOLID, 1.2f, bcol);
    algui_slash_table_set_grid_border(w, grid, 1.0f, alg_color{188, 200, 218, 255});

    for (int32_t r = 0; r < static_cast<int32_t>(table.size()); ++r) {
        for (int32_t c = 0; c < static_cast<int32_t>(table[static_cast<size_t>(r)].size()); ++c) {
            algui_slash_table_set_cell_text(w, r, c, table[static_cast<size_t>(r)][static_cast<size_t>(c)].c_str());
            if (r == 0 && c > 0) {
                algui_slash_table_set_cell_bg(w, r, c, alg_color{239, 245, 255, 255}, ALGUI_HATCH_NONE, alg_color{0, 0, 0, 0});
            }
        }
    }
    const auto dlabels = split_list(dlab_s ? dlab_s : "", '|', ',');
    if (!dlabels.empty()) {
        std::vector<const char*> ptrs;
        ptrs.reserve(dlabels.size());
        for (const auto& s : dlabels) ptrs.push_back(s.c_str());
        algui_slash_table_set_diagonal_header(w, dmode, ptrs.data(), static_cast<int32_t>(ptrs.size()));
    }
}

int32_t parse_shape_kind(std::string_view name) {
    if (name == "rect") return ALGUI_SHAPE_RECT;
    if (name == "round_rect") return ALGUI_SHAPE_ROUND_RECT;
    if (name == "ellipse") return ALGUI_SHAPE_ELLIPSE;
    if (name == "diamond") return ALGUI_SHAPE_DIAMOND;
    if (name == "process") return ALGUI_SHAPE_FLOW_PROCESS;
    if (name == "document") return ALGUI_SHAPE_FLOW_DOCUMENT;
    if (name == "arrow") return ALGUI_SHAPE_ARROW_LINE;
    return ALGUI_SHAPE_ROUND_RECT;
}

void ALG_CALL menubar_refl_pick(alg_widget menu, int32_t item_id, void*) {
    const auto bar = alg_widget_parent(menu);
    auto* st = menu_bar_reflection(bar);
    if (!st) return;
    const int32_t base = st->id_base.contains(menu) ? st->id_base[menu] : 0;
    st->last_id = base + item_id;
    const char* raw = algui_menu_item_text(menu, item_id);
    st->last_text = raw ? raw : "";
    if (st->event_slot) fire_i32(bar, st->last_id, st->event_slot);
}

void ALG_CALL toolbar_refl_cmd(alg_widget w, int32_t cmd, void*) {
    auto* st = bar_reflection(w);
    if (!st) return;
    st->last_cmd = cmd;
    auto it = st->cmd_text.find(cmd);
    st->last_text = (it != st->cmd_text.end()) ? it->second : "";
    if (st->event_slot) fire_i32(w, cmd, st->event_slot);
}

void ALG_CALL statusbar_refl_click(alg_widget w, int32_t panel_idx, int32_t click_kind, void*) {
    auto* st = bar_reflection(w);
    if (!st) return;
    st->last_panel = panel_idx;
    if (st->event_slot) fire_i32_i32(w, panel_idx, click_kind, st->event_slot);
}

} // namespace

// --- list_view (含电子表格网格/冻结列/自动填充柄/Tab连续录入/表格撤销扩展) ---
int32_t ALG_CALL list_view_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "view-mode") == 0) { algui_list_view_set_view_mode(w, to_int(v, 0)); return 1; }
    if (std::strcmp(k, "selected") == 0) { algui_list_view_set_selected(w, to_int(v, -1)); return 1; }
    if (std::strcmp(k, "cell-mode") == 0) { algui_list_view_set_cell_mode(w, to_bool(v) ? 1 : 0); return 1; }
    if (std::strcmp(k, "frozen-cols") == 0) { algui_list_view_set_frozen_columns(w, to_int(v, 0)); return 1; }
    if (std::strcmp(k, "fill-handle") == 0) { algui_list_view_set_fill_handle(w, to_bool(v) ? 1 : 0); return 1; }
    if (std::strcmp(k, "tab-enter-edit") == 0) { algui_list_view_set_tab_enter_edit(w, to_bool(v) ? 1 : 0); return 1; }
    if (std::strcmp(k, "undo-enabled") == 0) { algui_list_view_set_undo_enabled(w, to_bool(v) ? 1 : 0); return 1; }
    if (std::strcmp(k, "columns") == 0) {
        const auto cols = split_list(v ? v : "");
        if (!cols.empty()) {
            std::vector<std::string> names;
            std::vector<float> widths;
            names.reserve(cols.size());
            widths.reserve(cols.size());
            for (const auto& c : cols) {
                const size_t colon = c.rfind(':');
                float wpx = 0.0f;
                std::string title = c;
                if (colon != std::string::npos && colon + 1 < c.size()) {
                    char* end = nullptr;
                    const double parsed = std::strtod(c.c_str() + colon + 1, &end);
                    if (end && *end == '\0' && parsed > 0.0) {
                        title = c.substr(0, colon);
                        wpx = static_cast<float>(parsed);
                    }
                }
                names.push_back(std::move(title));
                widths.push_back(wpx);
            }
            std::vector<const char*> ptrs;
            ptrs.reserve(names.size());
            for (const auto& n : names) ptrs.push_back(n.c_str());
            algui_list_view_set_columns(w, widths.data(), ptrs.data(), static_cast<int32_t>(names.size()));
        }
        return 1;
    }
    if (std::strcmp(k, "items") == 0) {
        algui_list_view_clear_rows(w);
        if (v) {
            for (const auto& row : split_list(v, '|', '\n')) {
                const auto cells = split_list(row, ',', '\0');
                if (cells.empty()) continue;
                std::vector<const char*> ptrs;
                ptrs.reserve(cells.size());
                for (const auto& c : cells) ptrs.push_back(c.c_str());
                algui_list_view_add_row(w, ptrs.data(), static_cast<int32_t>(ptrs.size()));
            }
        }
        return 1;
    }
    if (std::strcmp(k, "show-checkbox") == 0) {
        algui_list_view_set_checkboxes(w, to_bool(v) ? 1 : 0);
        return 1;
    }
    if (std::strcmp(k, "checked-rows") == 0) {
        const int32_t n = algui_list_view_visible_count(w);
        for (int32_t i = 0; i < n; ++i) algui_list_view_set_row_checked(w, i, 0);
        if (v && *v) {
            for (const auto& tok : split_list(v, ',', '|')) {
                const int32_t idx = to_int(tok.c_str(), -1);
                if (idx >= 0) algui_list_view_set_row_checked(w, idx, 1);
            }
        }
        return 1;
    }
    return 0;
}
int32_t ALG_CALL list_view_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "view-mode") == 0) return copy_str(std::to_string(algui_list_view_view_mode(w)), buf, cap);
    if (std::strcmp(k, "selected") == 0) return copy_str(std::to_string(algui_list_view_selected(w)), buf, cap);
    if (std::strcmp(k, "cell-mode") == 0) return copy_str(algui_list_view_cell_mode(w) ? "1" : "0", buf, cap);
    if (std::strcmp(k, "frozen-cols") == 0) return copy_str(std::to_string(algui_list_view_frozen_columns(w)), buf, cap);
    if (std::strcmp(k, "fill-handle") == 0) return copy_str(algui_list_view_fill_handle(w) ? "1" : "0", buf, cap);
    if (std::strcmp(k, "tab-enter-edit") == 0) return copy_str(algui_list_view_tab_enter_edit(w) ? "1" : "0", buf, cap);
    if (std::strcmp(k, "undo-enabled") == 0) return copy_str(algui_list_view_undo_enabled(w) ? "1" : "0", buf, cap);
    if (std::strcmp(k, "show-checkbox") == 0) return copy_str(algui_list_view_checkboxes(w) ? "1" : "0", buf, cap);
    if (std::strcmp(k, "checked-rows") == 0) {
        std::string out;
        const int32_t n = algui_list_view_visible_count(w);
        for (int32_t i = 0; i < n; ++i) {
            if (algui_list_view_row_checked(w, i)) {
                if (!out.empty()) out.push_back(',');
                out += std::to_string(i);
            }
        }
        return copy_str(out, buf, cap);
    }
    return -1;
}
int32_t ALG_CALL list_view_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "select") == 0 || std::strcmp(ev, "change") == 0) {
        algui_list_view_on_select(w, &fire_i32, slot);
        return 1;
    }
    if (std::strcmp(ev, "activate") == 0) {
        algui_list_view_on_activate(w, &fire_i32, slot);
        return 1;
    }
    if (std::strcmp(ev, "cell-edit") == 0) {
        algui_list_view_on_cell_edit(w, &fire_cell_edit, slot);
        return 1;
    }
    return 0;
}

// --- tree ---
int32_t ALG_CALL tree_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "selected") == 0) { algui_tree_set_selected(w, to_int(v, -1)); return 1; }
    return 0;
}
int32_t ALG_CALL tree_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "selected") == 0) return copy_str(std::to_string(algui_tree_selected(w)), buf, cap);
    return -1;
}
int32_t ALG_CALL tree_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "select") == 0 || std::strcmp(ev, "change") == 0) {
        algui_tree_on_select(w, &fire_i32, slot);
        return 1;
    }
    if (std::strcmp(ev, "activate") == 0) {
        algui_tree_on_activate(w, &fire_tree_act, slot);
        return 1;
    }
    return 0;
}

// --- rich_text ---
int32_t ALG_CALL rich_text_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "text") == 0) { algui_rich_text_set_text(w, v ? v : ""); return 1; }
    if (std::strcmp(k, "readonly") == 0) { algui_rich_text_set_readonly(w, to_bool(v) ? 1 : 0); return 1; }
    return 0;
}
int32_t ALG_CALL rich_text_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "text") == 0) {
        const char* t = algui_rich_text_get_text(w);
        return copy_str(t ? t : "", buf, cap);
    }
    if (std::strcmp(k, "readonly") == 0) return copy_str(algui_rich_text_readonly(w) ? "1" : "0", buf, cap);
    return -1;
}

// --- line_chart ---
int32_t ALG_CALL line_chart_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "values") == 0) {
        const auto pts = parse_floats(v ? v : "");
        algui_line_chart_set_values(w, pts.empty() ? nullptr : pts.data(), static_cast<int32_t>(pts.size()));
        return 1;
    }
    if (std::strcmp(k, "min") == 0) { algui_line_chart_set_range(w, static_cast<float>(to_double(v, 0.0)), algui_line_chart_max(w)); return 1; }
    if (std::strcmp(k, "max") == 0) { algui_line_chart_set_range(w, algui_line_chart_min(w), static_cast<float>(to_double(v, 100.0))); return 1; }
    if (std::strcmp(k, "show-points") == 0) { algui_line_chart_set_show_points(w, to_bool(v, true) ? 1 : 0); return 1; }
    return 0;
}
int32_t ALG_CALL line_chart_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "min") == 0) return copy_str(fmt_num(algui_line_chart_min(w)), buf, cap);
    if (std::strcmp(k, "max") == 0) return copy_str(fmt_num(algui_line_chart_max(w)), buf, cap);
    if (std::strcmp(k, "show-points") == 0) return copy_str(algui_line_chart_show_points(w) ? "1" : "0", buf, cap);
    if (std::strcmp(k, "values") == 0) {
        std::string s;
        const int32_t n = algui_line_chart_count(w);
        for (int32_t i = 0; i < n; ++i) {
            if (i > 0) s.push_back(',');
            s += fmt_num(algui_line_chart_at(w, i));
        }
        return copy_str(s, buf, cap);
    }
    return -1;
}

// --- bar_chart ---
int32_t ALG_CALL bar_chart_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "categories") == 0) {
        alg_widget_set_style_string(w, "_bar-cats", v ? v : "", ALG_STYLE_ANY_STATE);
        rebuild_bar_chart(w);
        return 1;
    }
    if (std::strcmp(k, "values") == 0) {
        alg_widget_set_style_string(w, "_bar-vals", v ? v : "", ALG_STYLE_ANY_STATE);
        rebuild_bar_chart(w);
        return 1;
    }
    if (std::strcmp(k, "style.bar-color") == 0) {
        alg_color c{59, 130, 246, 255};
        if (parse_color_simple(v, c)) alg_widget_set_style_color_all(w, "bar-color", c);
        rebuild_bar_chart(w);
        return 1;
    }
    if (std::strcmp(k, "stacked") == 0) { algui_bar_chart_set_stacked(w, to_bool(v) ? 1 : 0); return 1; }
    if (std::strcmp(k, "depth-3d") == 0) { algui_bar_chart_set_depth_3d(w, static_cast<float>(to_double(v, 0.0))); return 1; }
    if (std::strcmp(k, "show-values") == 0) { algui_bar_chart_set_show_values(w, to_bool(v, true) ? 1 : 0); return 1; }
    if (std::strcmp(k, "show-legend") == 0) { algui_bar_chart_set_show_legend(w, to_bool(v, false) ? 1 : 0); return 1; }
    return 0;
}
int32_t ALG_CALL bar_chart_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "categories") == 0) {
        const char* s = alg_widget_style_string(w, "_bar-cats", "", ALG_STATE_NORMAL);
        return copy_str(s ? s : "", buf, cap);
    }
    if (std::strcmp(k, "values") == 0) {
        const char* s = alg_widget_style_string(w, "_bar-vals", "", ALG_STATE_NORMAL);
        return copy_str(s ? s : "", buf, cap);
    }
    return -1;
}

// --- pie_chart ---
int32_t ALG_CALL pie_chart_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "slices") == 0) {
        static const alg_color palette[] = {
            {59, 130, 246, 255}, {16, 185, 129, 255}, {245, 158, 11, 255},
            {239, 68, 68, 255},  {139, 92, 246, 255},  {6, 182, 212, 255}
        };
        algui_pie_chart_clear(w);
        size_t idx = 0;
        for (const auto& entry : split_list(v ? v : "")) {
            const size_t colon = entry.find(':');
            const std::string lbl = (colon == std::string::npos) ? entry : entry.substr(0, colon);
            const float val = (colon == std::string::npos) ? 10.0f : static_cast<float>(to_double(entry.c_str() + colon + 1, 10.0));
            algui_pie_chart_add_slice(w, lbl.c_str(), val, palette[idx % (sizeof(palette) / sizeof(palette[0]))]);
            ++idx;
        }
        return 1;
    }
    if (std::strcmp(k, "donut-ratio") == 0) { algui_pie_chart_set_donut_ratio(w, static_cast<float>(to_double(v, 0.0))); return 1; }
    if (std::strcmp(k, "depth-3d") == 0) { algui_pie_chart_set_depth_3d(w, static_cast<float>(to_double(v, 0.0))); return 1; }
    if (std::strcmp(k, "label-mode") == 0) { algui_pie_chart_set_label_mode(w, to_int(v, 2)); return 1; }
    if (std::strcmp(k, "show-legend") == 0) { algui_pie_chart_set_show_legend(w, to_bool(v, true) ? 1 : 0); return 1; }
    return 0;
}

// --- art_text ---
int32_t ALG_CALL art_text_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "text") == 0) { algui_art_text_set_text(w, v ? v : ""); return 1; }
    if (std::strcmp(k, "arc-span") == 0) { algui_art_text_set_arc_span(w, static_cast<float>(to_double(v, 0.0))); return 1; }
    return 0;
}

// --- seal_stamp ---
int32_t ALG_CALL seal_stamp_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "shape") == 0) { algui_seal_stamp_set_shape(w, to_int(v, 0)); return 1; }
    if (std::strcmp(k, "top-text") == 0) { algui_seal_stamp_set_top_text(w, v ? v : ""); return 1; }
    if (std::strcmp(k, "center-text") == 0) { algui_seal_stamp_set_center_text(w, v ? v : ""); return 1; }
    if (std::strcmp(k, "bottom-text") == 0) { algui_seal_stamp_set_bottom_text(w, v ? v : ""); return 1; }
    if (std::strcmp(k, "show-star") == 0) { algui_seal_stamp_set_show_star(w, to_bool(v, true) ? 1 : 0); return 1; }
    if (std::strcmp(k, "color") == 0) {
        alg_color c{214, 42, 42, 255};
        if (parse_color_simple(v, c)) algui_seal_stamp_set_color(w, c);
        return 1;
    }
    return 0;
}

// --- slash_table (办公报表表格：复合边框 + 斜线表头 + 单元格底纹) ---
int32_t ALG_CALL slash_table_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "items") == 0) {
        alg_widget_set_style_string(w, "_st-items", v ? v : "", ALG_STATE_NORMAL);
        rebuild_slash_table(w);
        return 1;
    }
    if (std::strcmp(k, "diag-labels") == 0) {
        alg_widget_set_style_string(w, "_st-diag-labels", v ? v : "", ALG_STATE_NORMAL);
        rebuild_slash_table(w);
        return 1;
    }
    if (std::strcmp(k, "diag-mode") == 0) {
        alg_widget_set_style_number(w, "_st-diag-mode", static_cast<float>(to_int(v, 0)), ALG_STATE_NORMAL);
        rebuild_slash_table(w);
        return 1;
    }
    if (std::strcmp(k, "outer-border") == 0) {
        alg_widget_set_style_number(w, "_st-outer", static_cast<float>(to_int(v, ALGUI_LINE_DOUBLE_EQUAL)), ALG_STATE_NORMAL);
        rebuild_slash_table(w);
        return 1;
    }
    if (std::strcmp(k, "grid-border") == 0) {
        alg_widget_set_style_number(w, "_st-grid", static_cast<float>(to_int(v, ALGUI_LINE_SOLID)), ALG_STATE_NORMAL);
        rebuild_slash_table(w);
        return 1;
    }
    if (std::strcmp(k, "border-color") == 0) {
        alg_widget_set_style_string(w, "_st-bcol", v ? v : "#2A446C", ALG_STATE_NORMAL);
        rebuild_slash_table(w);
        return 1;
    }
    return 0;
}
int32_t ALG_CALL slash_table_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "items") == 0) return copy_str(alg_widget_style_string(w, "_st-items", "", ALG_STATE_NORMAL), buf, cap);
    if (std::strcmp(k, "diag-labels") == 0) return copy_str(alg_widget_style_string(w, "_st-diag-labels", "部门|指标", ALG_STATE_NORMAL), buf, cap);
    if (std::strcmp(k, "diag-mode") == 0) return copy_str(std::to_string(static_cast<int32_t>(alg_widget_style_number(w, "_st-diag-mode", 0.0f, ALG_STATE_NORMAL))), buf, cap);
    if (std::strcmp(k, "outer-border") == 0) return copy_str(std::to_string(static_cast<int32_t>(alg_widget_style_number(w, "_st-outer", float(ALGUI_LINE_DOUBLE_EQUAL), ALG_STATE_NORMAL))), buf, cap);
    if (std::strcmp(k, "grid-border") == 0) return copy_str(std::to_string(static_cast<int32_t>(alg_widget_style_number(w, "_st-grid", float(ALGUI_LINE_SOLID), ALG_STATE_NORMAL))), buf, cap);
    if (std::strcmp(k, "border-color") == 0) return copy_str(alg_widget_style_string(w, "_st-bcol", "#2A446C", ALG_STATE_NORMAL), buf, cap);
    return -1;
}

// --- vector_canvas (跨平台矢量画布 / 流程图编辑器) ---
int32_t ALG_CALL vector_canvas_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "show-grid") == 0) {
        const bool on = to_bool(v, true);
        const float step = alg_widget_style_number(w, "_vc-step", 20.0f, ALG_STATE_NORMAL);
        alg_widget_set_style_number(w, "_vc-grid", on ? 1.0f : 0.0f, ALG_STATE_NORMAL);
        algui_vector_canvas_set_show_grid(w, on ? 1 : 0, step);
        return 1;
    }
    if (std::strcmp(k, "grid-step") == 0) {
        const float step = static_cast<float>(std::max(4.0, to_double(v, 20.0)));
        const bool on = alg_widget_style_number(w, "_vc-grid", 1.0f, ALG_STATE_NORMAL) > 0.5f;
        alg_widget_set_style_number(w, "_vc-step", step, ALG_STATE_NORMAL);
        algui_vector_canvas_set_show_grid(w, on ? 1 : 0, step);
        return 1;
    }
    if (std::strcmp(k, "snap") == 0) {
        const bool on = to_bool(v, true);
        alg_widget_set_style_number(w, "_vc-snap", on ? 1.0f : 0.0f, ALG_STATE_NORMAL);
        algui_vector_canvas_set_snap(w, on ? 1 : 0, 6.0f);
        return 1;
    }
    if (std::strcmp(k, "shapes") == 0) {
        alg_widget_set_style_string(w, "_vc-shapes", v ? v : "", ALG_STATE_NORMAL);
        algui_vector_canvas_clear(w);
        if (v && *v) {
            // 格式："kind:x,y,w,h,label,#fill,#stroke|..."
            for (const auto& entry : split_list(v, '|', '\n')) {
                const size_t colon = entry.find(':');
                if (colon == std::string::npos) continue;
                const std::string kind_s = entry.substr(0, colon);
                const auto parts = split_list(std::string_view(entry).substr(colon + 1), ',', '\0');
                if (parts.size() < 4) continue;
                algui_vector_shape sh{};
                sh.kind = parse_shape_kind(kind_s);
                sh.bounds = {
                    static_cast<float>(to_double(parts[0].c_str(), 20.0)),
                    static_cast<float>(to_double(parts[1].c_str(), 20.0)),
                    static_cast<float>(to_double(parts[2].c_str(), 88.0)),
                    static_cast<float>(to_double(parts[3].c_str(), 44.0))
                };
                sh.fill = {219, 234, 254, 255};
                sh.stroke = {37, 99, 235, 255};
                sh.stroke_width = 1.8f;
                sh.line_style = ALGUI_LINE_SOLID;
                if (sh.kind == ALGUI_SHAPE_ARROW_LINE) sh.end_arrow = ALGUI_ARROW_TRIANGLE;
                if (parts.size() >= 5 && !parts[4].empty()) sh.label_utf8 = parts[4].c_str();
                if (parts.size() >= 6 && !parts[5].empty()) (void)parse_color_simple(parts[5].c_str(), sh.fill);
                if (parts.size() >= 7 && !parts[6].empty()) (void)parse_color_simple(parts[6].c_str(), sh.stroke);
                algui_vector_canvas_add_shape(w, &sh);
            }
        }
        return 1;
    }
    return 0;
}
int32_t ALG_CALL vector_canvas_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "show-grid") == 0) return copy_str(alg_widget_style_number(w, "_vc-grid", 1.0f, ALG_STATE_NORMAL) > 0.5f ? "1" : "0", buf, cap);
    if (std::strcmp(k, "grid-step") == 0) return copy_str(fmt_num(alg_widget_style_number(w, "_vc-step", 20.0f, ALG_STATE_NORMAL)), buf, cap);
    if (std::strcmp(k, "snap") == 0) return copy_str(alg_widget_style_number(w, "_vc-snap", 1.0f, ALG_STATE_NORMAL) > 0.5f ? "1" : "0", buf, cap);
    if (std::strcmp(k, "shapes") == 0) return copy_str(alg_widget_style_string(w, "_vc-shapes", "", ALG_STATE_NORMAL), buf, cap);
    return -1;
}
int32_t ALG_CALL vector_canvas_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "change") == 0) { algui_vector_canvas_on_change(w, &fire_i32, slot); return 1; }
    return 0;
}

// --- sheet_tabs (底部梯形工作表标签栏) ---
int32_t ALG_CALL sheet_tabs_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "tabs") == 0) {
        alg_widget_set_style_string(w, "_sh-tabs", v ? v : "", ALG_STATE_NORMAL);
        if (algui_sheet_tabs_count(w) == 0 && v && *v) {
            for (const auto& item : split_list(v, '|', '\n')) {
                const size_t colon = item.find(':');
                const std::string title = (colon == std::string::npos) ? item : item.substr(0, colon);
                alg_color accent{0, 0, 0, 0};
                if (colon != std::string::npos) (void)parse_color_simple(item.c_str() + colon + 1, accent);
                algui_sheet_tabs_add(w, title.c_str(), accent);
            }
        }
        return 1;
    }
    if (std::strcmp(k, "active") == 0) { algui_sheet_tabs_set_active(w, to_int(v, 0)); return 1; }
    if (std::strcmp(k, "split-ratio") == 0) {
        const float r = static_cast<float>(std::clamp(to_double(v, 0.62), 0.2, 0.9));
        alg_widget_set_style_number(w, "_sh-split", r, ALG_STATE_NORMAL);
        algui_sheet_tabs_set_split_ratio(w, r);
        return 1;
    }
    return 0;
}
int32_t ALG_CALL sheet_tabs_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "tabs") == 0) return copy_str(alg_widget_style_string(w, "_sh-tabs", "", ALG_STATE_NORMAL), buf, cap);
    if (std::strcmp(k, "active") == 0) return copy_str(std::to_string(algui_sheet_tabs_active(w)), buf, cap);
    if (std::strcmp(k, "split-ratio") == 0) return copy_str(fmt_num(alg_widget_style_number(w, "_sh-split", 0.62f, ALG_STATE_NORMAL)), buf, cap);
    return -1;
}
int32_t ALG_CALL sheet_tabs_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "change") == 0) { algui_sheet_tabs_on_change(w, &fire_i32, slot); return 1; }
    if (std::strcmp(ev, "add") == 0) { algui_sheet_tabs_on_add(w, &fire_void, slot); return 1; }
    return 0;
}

// --- ruler (自适应办公刻度标尺) ---
int32_t ALG_CALL ruler_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "orientation") == 0) {
        const int32_t o = to_int(v, 0);
        alg_widget_set_style_number(w, "_rl-orient", float(o), ALG_STATE_NORMAL);
        algui_ruler_set_orientation(w, o);
        return 1;
    }
    if (std::strcmp(k, "unit") == 0) {
        const int32_t u = to_int(v, 0);
        alg_widget_set_style_number(w, "_rl-unit", float(u), ALG_STATE_NORMAL);
        algui_ruler_set_unit(w, u);
        return 1;
    }
    if (std::strcmp(k, "scale") == 0) {
        const float s = static_cast<float>(std::clamp(to_double(v, 1.0), 0.1, 10.0));
        alg_widget_set_style_number(w, "_rl-scale", s, ALG_STATE_NORMAL);
        algui_ruler_set_scale(w, s);
        return 1;
    }
    if (std::strcmp(k, "origin") == 0) {
        const float o = static_cast<float>(to_double(v, 0.0));
        alg_widget_set_style_number(w, "_rl-origin", o, ALG_STATE_NORMAL);
        algui_ruler_set_origin(w, o);
        return 1;
    }
    if (std::strcmp(k, "cursor-pos") == 0) {
        const float p = static_cast<float>(to_double(v, -1.0));
        alg_widget_set_style_number(w, "_rl-cursor", p, ALG_STATE_NORMAL);
        algui_ruler_set_cursor_pos(w, p);
        return 1;
    }
    return 0;
}
int32_t ALG_CALL ruler_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "orientation") == 0) return copy_str(std::to_string(static_cast<int32_t>(alg_widget_style_number(w, "_rl-orient", 0.0f, ALG_STATE_NORMAL))), buf, cap);
    if (std::strcmp(k, "unit") == 0) return copy_str(std::to_string(static_cast<int32_t>(alg_widget_style_number(w, "_rl-unit", 0.0f, ALG_STATE_NORMAL))), buf, cap);
    if (std::strcmp(k, "scale") == 0) return copy_str(fmt_num(alg_widget_style_number(w, "_rl-scale", 1.0f, ALG_STATE_NORMAL)), buf, cap);
    if (std::strcmp(k, "origin") == 0) return copy_str(fmt_num(alg_widget_style_number(w, "_rl-origin", 0.0f, ALG_STATE_NORMAL)), buf, cap);
    if (std::strcmp(k, "cursor-pos") == 0) return copy_str(fmt_num(alg_widget_style_number(w, "_rl-cursor", -1.0f, ALG_STATE_NORMAL)), buf, cap);
    return -1;
}
int32_t ALG_CALL ruler_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "change") == 0) { algui_ruler_on_marker_change(w, &fire_i32_f32, slot); return 1; }
    return 0;
}

// --- scrollbar (独立横/竖跨平台滚动条) ---
int32_t ALG_CALL scrollbar_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "vertical") == 0) {
        const int vert = to_bool(v, true) ? 1 : 0;
        alg_widget_set_style_number(w, "_sb-vert", float(vert), ALG_STATE_NORMAL);
        algui_scrollbar_set_vertical(w, vert);
        return 1;
    }
    if (std::strcmp(k, "maximum") == 0 || std::strcmp(k, "page") == 0) {
        float mx = alg_widget_style_number(w, "_sb-max", 100.0f, ALG_STATE_NORMAL);
        float pg = alg_widget_style_number(w, "_sb-page", 25.0f, ALG_STATE_NORMAL);
        if (std::strcmp(k, "maximum") == 0) { mx = static_cast<float>(std::max(1.0, to_double(v, 100.0))); alg_widget_set_style_number(w, "_sb-max", mx, ALG_STATE_NORMAL); }
        else { pg = static_cast<float>(std::max(1.0, to_double(v, 25.0))); alg_widget_set_style_number(w, "_sb-page", pg, ALG_STATE_NORMAL); }
        algui_scrollbar_set_range(w, mx, pg, 8.0f);
        return 1;
    }
    if (std::strcmp(k, "value") == 0) { algui_scrollbar_set_value(w, static_cast<float>(to_double(v, 0.0))); return 1; }
    return 0;
}
int32_t ALG_CALL scrollbar_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "vertical") == 0) return copy_str(alg_widget_style_number(w, "_sb-vert", 1.0f, ALG_STATE_NORMAL) > 0.5f ? "1" : "0", buf, cap);
    if (std::strcmp(k, "maximum") == 0) return copy_str(fmt_num(alg_widget_style_number(w, "_sb-max", 100.0f, ALG_STATE_NORMAL)), buf, cap);
    if (std::strcmp(k, "page") == 0) return copy_str(fmt_num(alg_widget_style_number(w, "_sb-page", 25.0f, ALG_STATE_NORMAL)), buf, cap);
    if (std::strcmp(k, "value") == 0) return copy_str(fmt_num(algui_scrollbar_value(w)), buf, cap);
    return -1;
}
int32_t ALG_CALL scrollbar_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "change") == 0) { algui_scrollbar_on_change(w, &fire_f32, slot); return 1; }
    return 0;
}

// --- matrix_picker (所见即所得行列网格选择器) ---
int32_t ALG_CALL matrix_picker_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "rows") == 0 || std::strcmp(k, "cols") == 0 ||
        std::strcmp(k, "max-rows") == 0 || std::strcmp(k, "max-cols") == 0) {
        int32_t r  = static_cast<int32_t>(alg_widget_style_number(w, "_mp-r", 5.0f, ALG_STATE_NORMAL));
        int32_t c  = static_cast<int32_t>(alg_widget_style_number(w, "_mp-c", 6.0f, ALG_STATE_NORMAL));
        int32_t mr = static_cast<int32_t>(alg_widget_style_number(w, "_mp-mr", 10.0f, ALG_STATE_NORMAL));
        int32_t mc = static_cast<int32_t>(alg_widget_style_number(w, "_mp-mc", 10.0f, ALG_STATE_NORMAL));
        if (std::strcmp(k, "rows") == 0)     { r  = std::clamp(to_int(v, 5), 1, 20);  alg_widget_set_style_number(w, "_mp-r", float(r), ALG_STATE_NORMAL); }
        if (std::strcmp(k, "cols") == 0)     { c  = std::clamp(to_int(v, 6), 1, 20);  alg_widget_set_style_number(w, "_mp-c", float(c), ALG_STATE_NORMAL); }
        if (std::strcmp(k, "max-rows") == 0) { mr = std::clamp(to_int(v, 10), r, 24); alg_widget_set_style_number(w, "_mp-mr", float(mr), ALG_STATE_NORMAL); }
        if (std::strcmp(k, "max-cols") == 0) { mc = std::clamp(to_int(v, 10), c, 24); alg_widget_set_style_number(w, "_mp-mc", float(mc), ALG_STATE_NORMAL); }
        algui_matrix_picker_set_limits(w, r, c, mr, mc);
        return 1;
    }
    return 0;
}
int32_t ALG_CALL matrix_picker_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    int32_t r = 0, c = 0;
    algui_matrix_picker_get_selection(w, &r, &c);
    if (std::strcmp(k, "rows") == 0) return copy_str(std::to_string(r > 0 ? r : static_cast<int32_t>(alg_widget_style_number(w, "_mp-r", 5.0f, ALG_STATE_NORMAL))), buf, cap);
    if (std::strcmp(k, "cols") == 0) return copy_str(std::to_string(c > 0 ? c : static_cast<int32_t>(alg_widget_style_number(w, "_mp-c", 6.0f, ALG_STATE_NORMAL))), buf, cap);
    if (std::strcmp(k, "max-rows") == 0) return copy_str(std::to_string(static_cast<int32_t>(alg_widget_style_number(w, "_mp-mr", 10.0f, ALG_STATE_NORMAL))), buf, cap);
    if (std::strcmp(k, "max-cols") == 0) return copy_str(std::to_string(static_cast<int32_t>(alg_widget_style_number(w, "_mp-mc", 10.0f, ALG_STATE_NORMAL))), buf, cap);
    return -1;
}
int32_t ALG_CALL matrix_picker_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "pick") == 0 || std::strcmp(ev, "change") == 0) {
        algui_matrix_picker_on_pick(w, &fire_i32_i32, slot);
        return 1;
    }
    return 0;
}

// --- paint_box (通用自定义绘制画布) ---
int32_t ALG_CALL paint_box_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "text") == 0 || std::strcmp(k, "placeholder") == 0) {
        algui_paint_box_set_placeholder(w, v ? v : "");
        alg_widget_set_text(w, v ? v : "");
        return 1;
    }
    return 0;
}
int32_t ALG_CALL paint_box_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    if (std::strcmp(k, "text") == 0 || std::strcmp(k, "placeholder") == 0) {
        const char* t = alg_widget_get_text(w);
        return copy_str(t ? t : "", buf, cap);
    }
    return -1;
}
int32_t ALG_CALL paint_box_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "pointer_down") == 0 || std::strcmp(ev, "click") == 0) {
        algui_paint_box_set_event_cb(w, ALGUI_PBOX_PTR_DOWN, &fire_void, slot);
        return 1;
    }
    if (std::strcmp(ev, "pointer_up") == 0) {
        algui_paint_box_set_event_cb(w, ALGUI_PBOX_PTR_UP, &fire_void, slot);
        return 1;
    }
    if (std::strcmp(ev, "pointer_move") == 0) {
        algui_paint_box_set_event_cb(w, ALGUI_PBOX_PTR_MOVE, &fire_void, slot);
        return 1;
    }
    if (std::strcmp(ev, "pointer_leave") == 0) {
        algui_paint_box_set_event_cb(w, ALGUI_PBOX_PTR_LEAVE, &fire_void, slot);
        return 1;
    }
    if (std::strcmp(ev, "wheel") == 0) {
        algui_paint_box_set_event_cb(w, ALGUI_PBOX_PTR_WHEEL, &fire_void, slot);
        return 1;
    }
    if (std::strcmp(ev, "double_click") == 0) {
        algui_paint_box_set_event_cb(w, ALGUI_PBOX_PTR_DOUBLE_CLICK, &fire_void, slot);
        return 1;
    }
    if (std::strcmp(ev, "right_down") == 0) {
        algui_paint_box_set_event_cb(w, ALGUI_PBOX_PTR_RIGHT_DOWN, &fire_void, slot);
        return 1;
    }
    return 0;
}

// --- menu_bar (菜单栏) ---
int32_t ALG_CALL menu_bar_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "items") != 0) return 0;
    auto* st = menu_bar_reflection(w);
    if (!st) return 0;
    st->spec = v ? v : "";
    algui_menu_bar_clear(w);
    for (alg_widget old_m : st->menus) {
        if (old_m) alg_widget_destroy(old_m);
    }
    st->menus.clear();
    st->id_base.clear();
    int32_t next_base = 1;
    const alg_rect zero_r{0.f, 0.f, 0.f, 0.f};
    for (const auto& group : split_list(st->spec, '|', '\n')) {
        const size_t colon = group.find(':');
        const std::string title = std::string(trim_sv(colon == std::string::npos ? std::string_view(group) : std::string_view(group).substr(0, colon)));
        if (title.empty()) continue;
        alg_widget menu = alg_widget_create_ex(w, ALGUI_CLASS_MENU, &zero_r);
        if (!menu) continue;
        st->menus.push_back(menu);
        st->id_base[menu] = next_base;
        int32_t count_in_menu = 0;
        if (colon != std::string::npos) {
            const std::string_view body = std::string_view(group).substr(colon + 1);
            for (const auto& item_raw : split_list(body, ',', '\0')) {
                if (item_raw == "-" || item_raw == "---") {
                    algui_menu_add_separator(menu, -1);
                    ++count_in_menu;
                    continue;
                }
                std::string label = item_raw;
                std::string shortcut;
                int32_t flags = 0;
                if (!label.empty() && label[0] == '*') {
                    flags |= ALGUI_MENU_ITEM_CHECK;
                    label.erase(label.begin());
                } else if (!label.empty() && label[0] == '!') {
                    flags |= ALGUI_MENU_ITEM_DISABLED;
                    label.erase(label.begin());
                }
                const size_t lp = label.rfind('(');
                if (lp != std::string::npos && label.back() == ')' && lp > 0) {
                    shortcut = label.substr(lp + 1, label.size() - lp - 2);
                    label = std::string(trim_sv(std::string_view(label).substr(0, lp)));
                }
                const int32_t iid = algui_menu_add_item(menu, -1, label.c_str(), flags);
                if (iid >= 0 && !shortcut.empty()) {
                    algui_menu_set_item_shortcut(menu, iid, shortcut.c_str());
                }
                ++count_in_menu;
            }
        }
        algui_menu_on_pick(menu, &menubar_refl_pick, nullptr);
        algui_menu_bar_add(w, title.c_str(), menu);
        next_base += std::max(count_in_menu, 1);
    }
    return 1;
}
int32_t ALG_CALL menu_bar_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    const auto* st = menu_bar_reflection(w);
    if (!st) return -1;
    if (std::strcmp(k, "items") == 0) return copy_str(st->spec, buf, cap);
    if (std::strcmp(k, "last-id") == 0) return copy_str(std::to_string(st->last_id), buf, cap);
    if (std::strcmp(k, "last-text") == 0) return copy_str(st->last_text, buf, cap);
    return -1;
}
int32_t ALG_CALL menu_bar_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "pick") == 0 || std::strcmp(ev, "click") == 0) {
        auto* st = menu_bar_reflection(w);
        if (!st) return 0;
        st->event_slot = slot;
        for (alg_widget m : st->menus) {
            if (m) algui_menu_on_pick(m, &menubar_refl_pick, nullptr);
        }
        return 1;
    }
    return 0;
}

// --- toolbar (工具条) ---
int32_t ALG_CALL toolbar_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "items") != 0) return 0;
    auto* st = bar_reflection(w);
    if (!st) return 0;
    st->spec = v ? v : "";
    st->cmd_text.clear();
    algui_toolbar_clear(w);
    int32_t cmd = 1;
    for (const auto& tok : split_list(st->spec, '|', '\n')) {
        if (tok == "-" || tok == "---") {
            algui_toolbar_add_separator(w);
        } else if (tok == ">") {
            algui_toolbar_add_spacer(w, 0.0f);
        } else {
            bool checkable = false;
            std::string label = tok;
            if (!label.empty() && label[0] == '*') {
                checkable = true;
                label.erase(label.begin());
            }
            const int32_t idx = algui_toolbar_add_item(w, 0, label.c_str(), cmd);
            if (idx >= 0 && checkable) {
                algui_toolbar_set_item_flags(w, idx, ALGUI_TOOL_ITEM_CHECKABLE);
            }
            st->cmd_text[cmd] = label;
            ++cmd;
        }
    }
    algui_toolbar_on_command(w, &toolbar_refl_cmd, nullptr);
    return 1;
}
int32_t ALG_CALL toolbar_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    const auto* st = bar_reflection(w);
    if (!st) return -1;
    if (std::strcmp(k, "items") == 0) return copy_str(st->spec, buf, cap);
    if (std::strcmp(k, "last-command") == 0) return copy_str(std::to_string(st->last_cmd), buf, cap);
    if (std::strcmp(k, "last-text") == 0) return copy_str(st->last_text, buf, cap);
    return -1;
}
int32_t ALG_CALL toolbar_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "command") == 0 || std::strcmp(ev, "click") == 0) {
        auto* st = bar_reflection(w);
        if (!st) return 0;
        st->event_slot = slot;
        algui_toolbar_on_command(w, &toolbar_refl_cmd, nullptr);
        return 1;
    }
    return 0;
}

// --- status_bar (状态条) ---
int32_t ALG_CALL status_bar_set(alg_widget w, const char* k, const char* v, void*) {
    if (std::strcmp(k, "panels") == 0) {
        auto* st = bar_reflection(w);
        if (!st) return 0;
        st->spec = v ? v : "";
        algui_status_bar_clear(w);
        for (const auto& tok : split_list(st->spec, '|', '\n')) {
            const size_t colon = tok.rfind(':');
            std::string label = tok;
            float width = 0.0f;
            if (colon != std::string::npos && colon + 1 < tok.size()) {
                char* end = nullptr;
                const float parsed = std::strtof(tok.c_str() + colon + 1, &end);
                if (end != tok.c_str() + colon + 1 && *end == '\0' && std::isfinite(parsed)) {
                    label = std::string(trim_sv(std::string_view(tok).substr(0, colon)));
                    width = parsed;
                }
            }
            if (width > 0.0f) algui_status_bar_add_panel(w, label.c_str(), width);
            else algui_status_bar_add_spring(w, label.c_str());
        }
        algui_status_bar_on_click(w, &statusbar_refl_click, nullptr);
        return 1;
    }
    if (std::strcmp(k, "simple-mode") == 0) { algui_status_bar_set_simple(w, to_bool(v) ? 1 : 0); return 1; }
    if (std::strcmp(k, "simple-text") == 0) { algui_status_bar_set_simple_text(w, v ? v : ""); return 1; }
    return 0;
}
int32_t ALG_CALL status_bar_get(alg_widget w, const char* k, char* buf, int32_t cap, void*) {
    const auto* st = bar_reflection(w);
    if (!st) return -1;
    if (std::strcmp(k, "panels") == 0) return copy_str(st->spec, buf, cap);
    if (std::strcmp(k, "simple-mode") == 0) return copy_str(algui_status_bar_is_simple(w) ? "1" : "0", buf, cap);
    if (std::strcmp(k, "simple-text") == 0) {
        const char* t = algui_status_bar_simple_text(w);
        return copy_str(t ? t : "", buf, cap);
    }
    if (std::strcmp(k, "last-panel") == 0) return copy_str(std::to_string(st->last_panel), buf, cap);
    return -1;
}
int32_t ALG_CALL status_bar_bind(alg_widget w, const char* ev, void* slot, void*) {
    if (std::strcmp(ev, "click") == 0) {
        auto* st = bar_reflection(w);
        if (!st) return 0;
        st->event_slot = slot;
        algui_status_bar_on_click(w, &statusbar_refl_click, nullptr);
        return 1;
    }
    return 0;
}

} // namespace algui::reflect_detail
