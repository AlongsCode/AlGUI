// 列表视图（algui.list_view）数据模型、选择位图、分组排序与布局几何实现。
#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "list_view_state.h"
#include "../shared/extras_util.h"
#include "../shared/widget_access.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace algui::list_view {
namespace {

const std::string& list_cell(const ListViewState& state, int32_t row, int32_t col) {
    static const std::string kEmpty;
    const size_t index = static_cast<size_t>(row) * static_cast<size_t>(state.columns) +
                         static_cast<size_t>(col);
    if (index >= state.cells.size()) return kEmpty;
    return state.cells[index];
}

} // namespace

void list_sel_resize(ListViewState& s) {
    const size_t words = static_cast<size_t>(s.rows > 0 ? (s.rows + 63) / 64 : 0);
    if (s.sel_bits.size() < words) {
        s.sel_bits.resize(words, 0ull);          // 只增不减：保留已选的位（数据变多不该丢选中）
        return;
    }
    if (s.sel_bits.size() > words) {
        s.sel_bits.resize(words);                // 数据变少：截断并重算计数
        s.sel_count = 0;
        for (uint64_t w : s.sel_bits) {
            uint64_t v = w;
            while (v != 0) {
                s.sel_count += static_cast<int32_t>(v & 1ull);
                v >>= 1;
            }
        }
    }
}

void list_sel_set(ListViewState& s, int32_t id, bool on) {
    if (id < 0 || id >= s.rows) return;
    list_sel_resize(s);
    const size_t w = static_cast<size_t>(id) / 64u;
    if (w >= s.sel_bits.size()) return;
    const uint64_t bit = 1ull << (static_cast<unsigned>(id) % 64u);
    const bool was = (s.sel_bits[w] & bit) != 0;
    if (was == on) return;
    if (on) {
        s.sel_bits[w] |= bit;
        ++s.sel_count;
    } else {
        s.sel_bits[w] &= ~bit;
        if (s.sel_count > 0) --s.sel_count;
    }
}

void list_sel_clear(ListViewState& s) {
    std::fill(s.sel_bits.begin(), s.sel_bits.end(), 0ull);
    s.sel_count = 0;
}

/// 单选模式下的"唯一选中"：清掉旧的，只留这一条
void list_sel_only(ListViewState& s, int32_t id) {
    list_sel_clear(s);
    list_sel_set(s, id, true);
    s.lead = id;
    s.selected = id;
}

ListViewState* list_layout_state(alg_widget self) {
    auto* state = static_cast<ListViewState*>(state_of(self, kListMagic));
    if (state) list_ensure_groups(self, *state);
    return state;
}

float list_header_height(alg_widget self) {
    if (const auto* s = static_cast<const ListViewState*>(state_of(self, kListMagic))) {
        if (s->view_mode != ALG_LIST_VIEW_REPORT) return 0.0f;
    }
    return style_num(self, ALGUI_STYLE_LIST_HEADER_HEIGHT, 32.0f);
}

void list_column_geometry(const ListViewState& state, const alg_rect& body, float pad,
                          std::vector<alg_rect>& out) {
    out.clear();
    const int32_t n = state.columns > 0 ? state.columns : 0;
    float fixed = 0.0f;
    int32_t flex = 0;
    for (int32_t i = 0; i < n; ++i) {
        const float w = i < static_cast<int32_t>(state.widths.size()) ? state.widths[static_cast<size_t>(i)] : 0.0f;
        if (w > 0.0f) fixed += w;
        else ++flex;
    }
    const float usable = body.w - pad * 2.0f;
    const float each = flex > 0 ? (usable - fixed) / static_cast<float>(flex) : 0.0f;
    float x = body.x + pad;
    for (int32_t i = 0; i < n; ++i) {
        const float w = i < static_cast<int32_t>(state.widths.size()) ? state.widths[static_cast<size_t>(i)] : 0.0f;
        const float cw = w > 0.0f ? w : (each > 0.0f ? each : 0.0f);
        out.push_back(alg_rect{x, body.y, cw, body.h});
        x += cw;
    }
}

// A callback may replace the model or retire this control. Only the original
// binding may continue a batch or restore focus to the current editor.
bool list_binding_current(alg_widget self, uint64_t binding) {
    auto* current = static_cast<ListViewState*>(algui_attached_instance_data(self));
    return current && current->binding == binding;
}

void list_push_undo(ListViewState& state, UndoEntry&& entry) {
    if (state.undo_enabled == 0 || state.undo_replaying != 0 || entry.cells.empty()) return;
    state.redo_stack.clear();
    constexpr size_t kMaxUndoDepth = 64;
    if (state.undo_stack.size() >= kMaxUndoDepth) {
        state.undo_stack.erase(state.undo_stack.begin());
    }
    state.undo_stack.push_back(std::move(entry));
}

// 绑定外部模型时由模型提供行数。
void list_refresh_rows(ListViewState& s) {
    if (s.model.row_count != nullptr) {
        const int32_t n = s.model.row_count(s.model.user);
        s.rows = n > 0 ? n : 0;
    } else {
        s.rows = s.simple_rows;
    }
}

/// 取 (model_row, col) 的文本。模型走"先问长度再取"的两段协议；简单模型直接拿存的串。
void list_cell_string(ListViewState& s, int32_t model_row, int32_t col, std::string& out) {
    out.clear();
    if (model_row < 0 || col < 0 || col >= s.columns) return;
    if (s.model.row_count != nullptr) {
        if (s.model.cell_text == nullptr) return;
        const int32_t need = s.model.cell_text(s.model.user, model_row, col, nullptr, 0);
        if (need <= 0) return;
        out.resize(static_cast<size_t>(need) + 1);          // 多留 1 字节给 NUL
        s.model.cell_text(s.model.user, model_row, col, &out[0], need + 1);
        out.resize(static_cast<size_t>(need));              // 去掉 NUL 再作为文本用
        return;
    }
    out = list_cell(s, model_row, col);
}

void list_rebuild_visible(ListViewState& s) {
    if (s.group_titles.empty()) return;
    if (s.visible_rows == s.rows) return;
    s.visible.clear();
    s.headers.clear();
    s.grid_columns = 0;
    s.visible_rows = -1;
    s.visible.reserve(static_cast<size_t>(s.rows) + s.group_titles.size());
    std::vector<uint8_t> emitted(s.group_titles.size(), 0);

    const int32_t n = s.rows;
    for (int32_t d = 0; d < n; ++d) {
        const int32_t id = (s.order.empty() || d >= static_cast<int32_t>(s.order.size()))
                               ? (s.order.empty() ? d : -1)
                               : s.order[static_cast<size_t>(d)];
        if (id < 0) break;
        const int32_t g = (id < static_cast<int32_t>(s.row_group.size())) ? s.row_group[static_cast<size_t>(id)] : -1;
        if (g >= 0 && g < static_cast<int32_t>(s.group_titles.size())) {
            if (!emitted[static_cast<size_t>(g)]) {
                emitted[static_cast<size_t>(g)] = 1;
                s.headers.push_back({static_cast<int32_t>(s.visible.size())});
                s.visible.push_back(VisibleRow{1, g, g, 0});          // 分组头
            }
            const bool open = g < static_cast<int32_t>(s.group_open.size())
                                  ? s.group_open[static_cast<size_t>(g)] != 0
                                  : true;
            if (!open) continue;                                   // 折叠：数据行不进可见表
        }
        const int32_t dep = (id >= 0 && id < static_cast<int32_t>(s.row_depth.size()))
                                ? s.row_depth[static_cast<size_t>(id)]
                                : 0;
        s.visible.push_back(VisibleRow{0, id, g, dep > 0 ? dep : 0});
    }
    s.visible_rows = s.rows;
}

/// 某个 id 在可见表里的显示位（分组/排序都会影响它）
int32_t list_display_of_id(const ListViewState& s, int32_t id) {
    if (s.group_titles.empty()) return list_display_of_model_row(s, id);
    for (int32_t d = 0; d < static_cast<int32_t>(s.visible.size()); ++d) {
        const VisibleRow& e = s.visible[static_cast<size_t>(d)];
        if (e.kind == 0 && e.id == id) return d;
    }
    return -1;
}

/// 模型行 → 显示行（键盘导航/滚动定位用）。O(n)，只在按键与滚动时调用。
int32_t list_display_of_model_row(const ListViewState& s, int32_t model_row) {
    if (model_row < 0) return -1;
    if (!s.group_titles.empty()) {
        for (int32_t d = 0; d < static_cast<int32_t>(s.visible.size()); ++d) {
            const VisibleRow& e = s.visible[static_cast<size_t>(d)];
            if (e.kind == 0 && e.id == model_row) return d;
        }
        return -1;                                   // 在折叠的组里 ⇒ 当前不可见
    }
    if (s.order.empty()) return model_row < s.rows ? model_row : -1;
    for (int32_t d = 0; d < static_cast<int32_t>(s.order.size()); ++d) {
        if (s.order[static_cast<size_t>(d)] == model_row) return d;
    }
    return -1;
}

/// 仅更改显示顺序索引，不修改业务数据或选择关联。
void list_apply_sort(alg_widget self, ListViewState& s) {
    list_refresh_rows(s);
    s.visible_rows = -1;
    s.order.clear();
    if (s.sort_col < 0 || s.sort_col >= s.columns || s.rows <= 1) return;
    const int32_t n = s.rows;
    const int32_t col = s.sort_col;
    const bool asc = s.sort_asc != 0;
    s.order.resize(static_cast<size_t>(n));
    for (int32_t i = 0; i < n; ++i) s.order[static_cast<size_t>(i)] = i;

    std::string ta, tb;   // 比较时复用，避免每次分配
    if (s.model.compare != nullptr) {
        const alg_item_model m = s.model;   // 拷贝一份，避免比较期间被改
        std::stable_sort(s.order.begin(), s.order.end(), [&](int32_t a, int32_t b) {
            const int32_t cmp = m.compare(m.user, a, b, col);
            return asc ? cmp < 0 : cmp > 0;
        });
    } else {
        std::stable_sort(s.order.begin(), s.order.end(), [&](int32_t a, int32_t b) {
            list_cell_string(s, a, col, ta);
            list_cell_string(s, b, col, tb);
            const int32_t cmp = ta < tb ? -1 : (ta > tb ? 1 : 0);
            return asc ? cmp < 0 : cmp > 0;
        });
    }
    (void)self;
}

// Prefix height is determined by the number of preceding group headers.
float list_entry_top(alg_widget self, const ListViewState& s, int32_t display) {
    if (list_is_grid_mode(s)) return list_grid_rect(self, s, display).y;
    const float row_h = list_row_height(self);
    if (s.group_titles.empty()) return static_cast<float>(display) * row_h;
    display = std::clamp(display, 0, list_visible_count(s));
    const auto headers = static_cast<int32_t>(s.header_position(display) - s.headers.begin());
    return (display - headers) * row_h + headers * list_group_height(self);
}

float list_content_height(alg_widget self, const ListViewState& s) {
    if (list_is_grid_mode(s)) return ListGridLayout(self, s, list_grid_avail_w(self, s)).height();
    return list_entry_top(self, s, list_visible_count(s));
}

/// 第 display 个可见条目的高度
float list_entry_height(alg_widget self, const ListViewState& s, int32_t display) {
    if (list_is_grid_mode(s)) return list_grid_rect(self, s, display).h;
    if (s.group_titles.empty()) return list_row_height(self);
    if (display < 0 || display >= static_cast<int32_t>(s.visible.size())) return 0.0f;
    return s.visible[static_cast<size_t>(display)].kind == 1 ? list_group_height(self)
                                                             : list_row_height(self);
}

/// 指针局部坐标 → 显示位（不在项上返回 -1）。
int32_t list_display_at(alg_widget self, const ListViewState& state, const alg_rect& body, float x,
                        float y) {
    (void)body;
    const float top = list_header_height(self);
    if (y < top) return -1;
    const float want_y = y - top + state.vp.y;
    if (list_is_grid_mode(state)) {
        return ListGridLayout(self, state, list_grid_avail_w(self, state)).hit(x, want_y);
    }
    const float row_h = list_row_height(self);
    if (row_h <= 0.0f) return -1;
    const int32_t n = list_visible_count(state);
    if (state.group_titles.empty()) {
        const int32_t index = static_cast<int32_t>(want_y / row_h);
        return (index >= 0 && index < n) ? index : -1;
    }
    int32_t lo = 0, hi = n;
    while (lo < hi) {
        const int32_t mid = lo + (hi - lo) / 2;
        if (list_entry_top(self, state, mid + 1) <= want_y) lo = mid + 1;
        else hi = mid;
    }
    return lo < n ? lo : -1;
}

void list_layout(alg_widget self, ListViewState& state, const alg_rect& body) {
    list_sel_resize(state);
    list_rebuild_visible(state);   // 分组/折叠变了要重算可见表（平铺时它是空操作）
    const float view_h = list_viewport_h(self, body);
    if (list_is_grid_mode(state)) {
        // Determine overflow at full width first, then reserve the vertical track.
        state.vp.set_view(body.w, view_h);
        state.vp.content_h = ListGridLayout(self, state, std::max(1.0f, body.w)).height();
        if (state.vp.needs_v())
            state.vp.content_h = list_content_height(self, state);
    } else {
        state.vp.content_h = list_content_height(self, state);
    }
    const float max_offset = state.vp.content_h > view_h ? state.vp.content_h - view_h : 0.0f;
    state.vp.y = clamp_float(state.vp.y, 0.0f, max_offset);
}

void list_clamp(alg_widget self, ListViewState& state, const alg_rect& body) {
    list_refresh_rows(state);
    list_layout(self, state, body);
}

// Group assignments often arrive in a batch. Resolve the display map and its
// scroll bounds together on first use, without re-entering model callbacks.
void list_ensure_groups(alg_widget self, ListViewState& state) {
    if (!state.group_titles.empty() && state.visible_rows != state.rows)
        list_layout(self, state, alg_widget_get_bounds(self));
}

void list_refresh_visible(alg_widget self, ListViewState& state) {
    list_refresh_rows(state);
    list_ensure_groups(self, state);
}

// 同步内容尺寸、视口和滚动范围，再限制滚动偏移。
void list_sync_viewport(alg_widget self, ListViewState& state, const alg_rect& body) {
    vp_style(self, state.vp);
    const float view_h = list_viewport_h(self, body);
    state.vp.set_view(body.w, view_h);
    const float cw = (state.view_mode == ALG_LIST_VIEW_REPORT) ? list_total_columns_w(state) : 0.0f;
    state.vp.set_content(cw, state.vp.content_h);
    state.vp.set_view(list_view_width(self, state, body), view_h);
    state.vp.clamp();
}

/// 选中"显示顺序里的第 display 行"（内部换算成 id 再落地）。
void list_select_display(alg_widget self, ListViewState& state, int32_t display) {
    if (display < 0 || display >= list_visible_count(state)) return;
    const int32_t id = list_model_row_of_display(state, display);
    if (id < 0) return;
    if (state.sel_count == 1 && list_sel_test(state, id)) return;   // 已经是唯一选中
    list_sel_only(state, id);
    state.anchor = id;
    ++state.activations;
    alg_widget_invalidate(self);
    if (state.on_select != nullptr) state.on_select(self, id, state.select_user);
}

/// 把某一行/格滚进可视区（bring-into-view）
int32_t list_scroll_to_row(alg_widget self, ListViewState& state, int32_t index) {
    state.motion.cancel();
    const alg_rect body = alg_widget_get_bounds(self);
    const float view_h = list_viewport_h(self, body);
    const bool grid = list_is_grid_mode(state);
    const auto tile = grid ? list_grid_rect(self, state, index) : alg_rect{};
    const float top = grid ? tile.y : list_entry_top(self, state, index);
    const float h = grid ? tile.h : list_entry_height(self, state, index);
    const float bottom = top + (h > 0.0f ? h : list_row_height(self));
    const float before = state.vp.y;
    if (top < state.vp.y) {
        state.vp.y = top;
    } else if (bottom > state.vp.y + view_h) {
        state.vp.y = bottom - view_h;
    }
    list_clamp(self, state, body);
    if (state.vp.y != before) alg_widget_invalidate(self);
    return state.vp.y != before ? 1 : 0;
}

} // namespace algui::list_view
