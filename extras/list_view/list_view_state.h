// 列表视图（algui.list_view）的共享状态结构、几何辅助与跨编译单元声明。
#pragma once

#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "../shared/scroll_motion.h"
#include "../shared/viewport.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace algui::list_view {

struct VisibleRow {
    int32_t kind;    ///< 0 = 数据行，1 = 分组头
    int32_t id;      ///< kind==0 时是条目 id；kind==1 时是组号
    int32_t group;   ///< 所属组（-1 = 无）
    int32_t depth;   ///< 缩进层（0 = 根层）
};

struct CellRange {
    int32_t r0 = 0;
    int32_t c0 = 0;
    int32_t r1 = 0;
    int32_t c1 = 0;
};

struct UndoCellDelta {
    int32_t     model_id = -1;
    int32_t     col      = -1;
    std::string before;
    std::string after;
};

struct UndoEntry {
    std::vector<UndoCellDelta> cells;
};

struct ListViewState {
    uint32_t magic = 0;
    std::vector<std::string> cells;        ///< 简单模型的行主序文本（row * columns + col）
    std::vector<std::string> header;       ///< 列标题（行号 -1；行数据从 0 开始）
    std::vector<alg_color>   cell_colors;  ///< 同上；a == 0 表示"用默认文字色"
    std::vector<float>       widths;       ///< > 0 固定像素；<= 0 弹性（平分剩余宽度）
    std::vector<int32_t>     aligns;       ///< 每列水平对齐（alg_halign）
    // 数据由调用方持有。
    uint64_t                 binding = 0;  // advances on model replacement or clear, not cell notifications
    alg_item_model           model{};      ///< 外部模型副本（按 struct_size 截断拷贝）；row_count != nullptr 表示有效
    // Virtual models may contain millions of cells. Only store explicit overrides.
    std::unordered_map<size_t, alg_color> model_colors;
    alg_color cell_color(size_t index) const {
        if (!model.row_count) return index < cell_colors.size() ? cell_colors[index] : alg_color{};
        const auto it = model_colors.find(index);
        return it == model_colors.end() ? alg_color{} : it->second;
    }
    int32_t                  simple_rows = 0; ///< 简单模型的行数
    std::vector<int32_t>     order;        ///< 显示顺序：display → model id；空 = 恒等（未排序）
    // 列定义与排序。
    std::vector<int32_t>     col_flags;    ///< ALG_LIST_COL_*
    std::vector<float>       col_min_w;    ///< 拖拽下限
    std::vector<int32_t>     col_kind;     ///< ALG_LIST_CELL_*（文本/图标/复选框）
    int32_t                  sort_col = -1;///< -1 = 未排序
    int32_t                  sort_asc = 1;
    // 选择位图和锚点。
    int32_t                  sel_mode = ALG_LIST_SEL_SINGLE;
    std::vector<uint64_t>    sel_bits;     ///< 1 bit/条：10 万条只占 12.5KB，test/set 都是 O(1)
    int32_t                  sel_count = 0;
    int32_t                  lead = -1;    ///< 当前行，供 selected() 查询
    // 当前行按显示位置保存，-1 表示没有当前行。
    int32_t                  lead_display = -1;
    int32_t                  anchor = -1;  ///< Shift 连选的锚点
    // 单元格选择。
    int32_t                  cell_mode = 0;      ///< 0 表示按行选择
    int32_t                  sel_display = -1;   ///< 当前格的行（显示位）；-1 = 没选格
    int32_t                  sel_col = -1;       ///< 当前格的列；-1 = 没选格
    algui_list_view_cell_select_fn on_cell_select = nullptr;
    void*                    cell_select_user = nullptr;
    // 单元格内编辑。
    int32_t                  edit_active = 0;    ///< 1 = 正在编辑
    // 获取焦点可能同步触发失焦回调，进入编辑期间暂缓提交。
    int32_t                  edit_entering = 0;
    int32_t                  edit_id = -1;
    int32_t                  edit_display = -1;  ///< 编辑的是哪一格（显示位）
    int32_t                  edit_col = -1;
    alg_widget              edit_widget =  0;   ///< 常驻编辑器（首次进入编辑时建，之后一直复用）
    std::string              edit_snapshot;           ///< 编辑初值，用于回滚和变更检测
    // 类型化编辑器：每类一个常驻实例，按列挑一个；check 不用子控件。
    int32_t                  edit_kind = 0;       ///< 当前这一格用的编辑器种类（ALG_LIST_EDIT_*）
    alg_widget              edit_combo =  0;///< choice 列的常驻下拉
    alg_widget              edit_date =  0; ///< date 列的常驻日期框
    alg_widget              edit_color =  0;
    std::vector<std::vector<std::string>> col_choices;  ///< 每列候选项（仅 choice 列有）
    std::vector<int32_t>     col_editor;          ///< 每列的编辑器种类（缺省 ALG_LIST_EDIT_NONE）
    // 候选列表直接使用当前列的数据。
    alg_item_model           choice_model{};
    int32_t                  choice_col = -1;      ///< 模型现在指着哪一列（-1 = 没指）
    algui_list_edit_fn       on_cell_edit = nullptr;
    void*                    edit_user = nullptr;
    // 分组与可见行。
    // 平铺列表不分配 visible，有分组时才建立。
    std::vector<std::string> group_titles;   ///< 组标题
    std::vector<int32_t>     row_group;      ///< id → 组号；-1 = 未分组
    std::vector<int32_t>     row_depth;      ///< id → 缩进层（0 = 不缩进）
    std::vector<uint8_t>     group_open;     ///< 组是否展开（默认展开）
    int32_t visible_rows = -1; // invalidated by sorting, grouping, indentation or row count
    struct GroupPosition { int32_t display; mutable int32_t tile_rows = 0; };
    std::vector<GroupPosition> headers;
    mutable int32_t grid_columns = 0;
    auto header_position(int32_t display) const {
        return std::lower_bound(headers.begin(), headers.end(), display,
            [](GroupPosition it, int32_t d) { return it.display < d; });
    }
    std::vector<VisibleRow>  visible;        ///< display → 条目（仅分组时有效）
    // 自定义绘制。
    algui_list_draw_row_fn   draw_row = nullptr;
    void*                    draw_row_user = nullptr;
    algui_list_draw_cell_fn  draw_cell = nullptr;
    void*                    draw_cell_user = nullptr;
    // 表头交互
    int32_t                  resize_col = -1;
    int32_t                  edge_col = -1;   // 指针停在可拖的边界上时高亮的列（-1 = 没有）
    float                    edge_x = 0.0f; ///< 提示线的 x（控件局部：绘制时加 body.x）
    float                    resize_x0 = 0.0f, resize_w0 = 0.0f;
    // 用按下时的边界坐标计算位移，防止拖动过程中累计误差。
    float                    resize_edge0 = 0.0f;
    int32_t                  resize_moved = 0;
    int32_t  columns;
    int32_t  rows;
    int32_t  selected = -1;                     ///< 与 lead 同步
    int32_t  hover = -1;                        ///< 显示行号（跟位置走）；-1 = 没有
    algui::extras::Viewport vp;            // 与 scroll_view 共用滚动视口。
    algui::extras::ScrollMotion motion;
    int32_t  activations;                  ///< 选中变化次数
    algui_list_select_fn on_select;
    void*    select_user;
    algui_list_select_fn on_activate;
    void*    activate_user;
    algui_list_view_context_menu_fn on_context = nullptr;
    void*    context_user = nullptr;
    // 视图模式。
    int32_t                  view_mode = ALG_LIST_VIEW_REPORT; ///< REPORT / LIST / ICON / TILE
    int32_t                  group_full_toggle = 0;            ///< 非 0 = 点分组头任意处均折叠/展开
    std::vector<alg_image>  row_icons;                        ///< 简单模型的逐行图标（id → alg_image）
    int32_t                  show_checkbox = 0;                ///< 简单模型首列复选框开关
    std::vector<uint8_t>     simple_checked;                   ///< 简单模型的逐行勾选状态（id → 0/1）
    // 网格增强（矩形多格选区 / Tab 连续录入 / TSV 剪贴板 / 冻结列 / 溢出浮层）
    std::vector<CellRange>   cell_ranges;          ///< 归一化矩形选区列表（r0<=r1, c0<=c1）
    int32_t                  cell_anchor_row = -1; ///< 拖选 / Shift 扩选锚点显示行
    int32_t                  cell_anchor_col = -1; ///< 拖选 / Shift 扩选锚点列
    int32_t                  cell_dragging   = 0;  ///< 0=无, 1=替换拖选, 2=Ctrl追加拖选
    int32_t                  frozen_cols     = 0;  ///< 冻结左侧列数（仅 REPORT 视图生效）
    int32_t                  tab_enter_edit  = 0;  ///< 非 0 = 编辑态 Tab 提交并自动进下一可编辑格
    algui_list_cells_paste_fn on_cells_paste = nullptr;
    void*                    cells_paste_user = nullptr;
    alg_widget               cell_tip        = 0;  ///< 绑定的 algui.cell_tip 溢出浮层
    int32_t                  tip_hover_row   = -1;
    int32_t                  tip_hover_col   = -1;
    std::string              clipboard_fallback;   ///< 系统剪贴板不可用/短暂加锁时的本地备用缓冲
    int32_t                  clipboard_synced = 1; ///< 1 = 系统剪贴板有效；0 = 上次写入被系统拒，回退本地缓冲
    // 右下角自动填充柄 + 表格级撤销/重做栈
    int32_t                  fill_handle      = 0; ///< 非 0 = 绘制选区右下角填充柄并允许拖拽自动填充
    int32_t                  fill_dragging    = 0; ///< 1 = 正在拖拽填充柄
    CellRange                fill_src{};           ///< 拖拽开始时的源选区
    CellRange                fill_dst{};           ///< 拖拽预览的目标覆盖选区
    int32_t                  undo_enabled     = 1; ///< 非 0 = 记录单格编辑/粘贴/剪切/填充的撤销事务
    int32_t                  undo_replaying   = 0; ///< 撤销或重做期间禁止递归入栈
    std::vector<UndoEntry>   undo_stack;
    std::vector<UndoEntry>   redo_stack;
};

inline constexpr int32_t   kMaxListColumns = 16;
inline constexpr alg_color kListHover      {0, 0, 0, 0};
inline constexpr alg_color kListCellSelect {208, 220, 248, 255};
inline constexpr alg_color kListHeaderText {138, 147, 163, 255};
inline constexpr alg_color kListCheckOn    {79, 70, 229, 255};
inline constexpr alg_color kListCheckOff   {176, 182, 192, 255};
inline constexpr alg_color kListGroupBg    {244, 245, 248, 255};
inline constexpr alg_color kListGroupLine  {228, 231, 237, 255};
inline constexpr alg_color kListEdgeHint   {79, 70, 229, 200};
inline constexpr alg_color kListScrollBar  {140, 148, 164, 190};

struct ListGridEntry {
    int32_t  display = 0;
    int32_t  kind = 0;   ///< 0 = 数据项，1 = 分组头
    alg_rect rect{};     ///< 内容坐标（相对内容区左上角）
};

inline float lv_style_num(alg_widget widget, const char* name, float fallback) {
    return alg_widget_style_number(widget, name, fallback, ALG_STYLE_ANY_STATE);
}

// ---------------------------------------------------------------- 核心模型、选择与布局声明（list_view_model.cpp）
void           list_sel_resize(ListViewState& s);
void           list_sel_set(ListViewState& s, int32_t id, bool on);
void           list_sel_clear(ListViewState& s);
void           list_sel_only(ListViewState& s, int32_t id);
ListViewState* list_layout_state(alg_widget self);
float          list_header_height(alg_widget self);
void           list_column_geometry(const ListViewState& state, const alg_rect& body, float pad,
                                    std::vector<alg_rect>& out);
bool           list_binding_current(alg_widget self, uint64_t binding);
void           list_push_undo(ListViewState& state, UndoEntry&& entry);
void           list_refresh_rows(ListViewState& s);
void           list_cell_string(ListViewState& s, int32_t model_row, int32_t col, std::string& out);
void           list_rebuild_visible(ListViewState& s);
int32_t        list_display_of_id(const ListViewState& s, int32_t id);
int32_t        list_display_of_model_row(const ListViewState& s, int32_t model_row);
void           list_apply_sort(alg_widget self, ListViewState& s);
float          list_entry_top(alg_widget self, const ListViewState& s, int32_t display);
float          list_content_height(alg_widget self, const ListViewState& s);
float          list_entry_height(alg_widget self, const ListViewState& s, int32_t display);
int32_t        list_display_at(alg_widget self, const ListViewState& state, const alg_rect& body,
                               float x, float y);
void           list_layout(alg_widget self, ListViewState& state, const alg_rect& body);
void           list_clamp(alg_widget self, ListViewState& state, const alg_rect& body);
void           list_ensure_groups(alg_widget self, ListViewState& state);
void           list_refresh_visible(alg_widget self, ListViewState& state);
void           list_sync_viewport(alg_widget self, ListViewState& state, const alg_rect& body);
void           list_select_display(alg_widget self, ListViewState& state, int32_t display);
int32_t        list_scroll_to_row(alg_widget self, ListViewState& state, int32_t index);

// ---------------------------------------------------------------- 事件处理声明（list_view_events.cpp）
int32_t list_view_proc(alg_widget self, int32_t event, const alg_widget_event_info* info,
                       ListViewState* state);

// ---------------------------------------------------------------- 绘制声明（list_view_paint.cpp）
int32_t list_paint(alg_widget self, ListViewState* state, const alg_widget_event_info* info);

// ---------------------------------------------------------------- 编辑/剪贴板/撤销/填充声明（list_view_edit.cpp）
void        list_hide_editor(ListViewState& state, alg_widget self);
alg_widget  list_editing_widget(const ListViewState& state);
bool        list_commit_edit(alg_widget self, ListViewState& state, bool restore_focus = true);
void        list_cancel_edit(alg_widget self, ListViewState& state);
int32_t     list_editor_kind_of(const ListViewState& state, int32_t id, int32_t col);
void        list_sync_editor_meta(ListViewState& state);
bool        list_col_readonly(const ListViewState& state, int32_t col);
bool        list_cell_editable(const ListViewState& state, int32_t display, int32_t col);
void        list_init_choice_model(ListViewState& state);
int32_t     list_begin_edit(alg_widget self, ListViewState& state, int32_t display, int32_t col);
void        list_sync_active_editor(alg_widget self, ListViewState& state);
bool        list_step_tab_cell(alg_widget self, ListViewState& state, bool reverse,
                               bool editable_only, int32_t& out_display, int32_t& out_col,
                               bool& out_in_range);
bool        list_active_copy_range(alg_widget self, ListViewState& state, CellRange& out_rg);
int32_t     list_export_tsv_string(alg_widget self, ListViewState& state, std::string& out_tsv);
int32_t     list_apply_cells_batch(alg_widget self, ListViewState& state, int32_t start_d,
                                   int32_t start_c, int32_t n_rows, int32_t n_cols,
                                   const std::vector<std::string>& storage,
                                   const std::vector<const char*>& ptrs, bool is_cut_clear,
                                   bool record_undo = true);
int32_t     list_replay_undo(alg_widget self, ListViewState& state, bool is_redo);
int32_t     list_auto_fill_impl(alg_widget self, ListViewState& state,
                                const CellRange& src, const CellRange& dst);
bool        list_fill_handle_rect(alg_widget self, const ListViewState& state, alg_rect& out_rect);
int32_t     list_paste_tsv_impl(alg_widget self, ListViewState& state, const char* tsv_utf8);

// ---------------------------------------------------------------- 内联几何与模型访问器
inline float list_row_height(alg_widget self) {
    return lv_style_num(self, ALGUI_STYLE_LIST_ROW_HEIGHT, 36.0f);
}

inline float list_group_height(alg_widget self) {
    const float h = list_row_height(self) * 0.82f;
    return h < 20.0f ? 20.0f : h;
}

inline float list_resize_hit(alg_widget self) {
    const float h = lv_style_num(self, ALGUI_STYLE_LIST_RESIZE_HIT, 6.0f);
    return h > 1.0f ? h : 1.0f;
}

inline alg_rect list_group_glyph_cell(alg_widget self, const alg_rect& head_rect) {
    const float w = lv_style_num(self, ALGUI_STYLE_LIST_INDENT, 18.0f);
    return alg_rect{head_rect.x, head_rect.y, w > 4.0f ? w : 4.0f, head_rect.h};
}

inline int32_t list_eff_frozen_cols(const ListViewState& state) {
    if (state.view_mode != ALG_LIST_VIEW_REPORT || state.frozen_cols <= 0 || state.columns <= 1) {
        return 0;
    }
    return std::min(state.frozen_cols, state.columns - 1);
}

inline float list_frozen_right_x(const ListViewState& state, const std::vector<alg_rect>& cols,
                                 const alg_rect& content) {
    const int32_t fc = list_eff_frozen_cols(state);
    if (fc <= 0 || fc > static_cast<int32_t>(cols.size())) return content.x;
    const alg_rect& last = cols[static_cast<size_t>(fc - 1)];
    return last.x + last.w;
}

inline float list_col_screen_x(const ListViewState& state, const std::vector<alg_rect>& cols,
                               int32_t c) {
    const int32_t fc = list_eff_frozen_cols(state);
    const float cx = cols[static_cast<size_t>(c)].x;
    return c < fc ? cx : (cx - state.vp.x);
}

inline bool list_cell_in_ranges(const ListViewState& state, int32_t display, int32_t col) {
    for (const CellRange& rg : state.cell_ranges) {
        if (display >= rg.r0 && display <= rg.r1 && col >= rg.c0 && col <= rg.c1) return true;
    }
    return false;
}

inline bool list_has_multi_cell_selection(const ListViewState& state) {
    if (state.cell_ranges.size() > 1) return true;
    if (state.cell_ranges.size() == 1) {
        const CellRange& rg = state.cell_ranges[0];
        return rg.r1 > rg.r0 || rg.c1 > rg.c0;
    }
    return false;
}

inline void list_sync_single_cell_range(ListViewState& state, int32_t display, int32_t col) {
    if (display < 0 || col < 0) {
        state.cell_ranges.clear();
        state.cell_anchor_row = -1;
        state.cell_anchor_col = -1;
        return;
    }
    state.cell_ranges.assign(1u, CellRange{display, col, display, col});
    state.cell_anchor_row = display;
    state.cell_anchor_col = col;
}

inline void list_hide_cell_tip(ListViewState& state) {
    if (state.cell_tip != 0) algui_cell_tip_hide(state.cell_tip);
    state.tip_hover_row = -1;
    state.tip_hover_col = -1;
}

inline int32_t list_visible_count(const ListViewState& s) {
    return s.group_titles.empty() ? s.rows : static_cast<int32_t>(s.visible.size());
}

inline int32_t list_model_row_of_display(const ListViewState& s, int32_t display) {
    if (!s.group_titles.empty()) {
        if (display < 0 || display >= static_cast<int32_t>(s.visible.size())) return -1;
        const VisibleRow& e = s.visible[static_cast<size_t>(display)];
        return e.kind == 0 ? e.id : -1;
    }
    if (display < 0 || display >= s.rows) return -1;
    if (s.order.empty()) return display;
    if (display >= static_cast<int32_t>(s.order.size())) return -1;
    return s.order[static_cast<size_t>(display)];
}

inline int32_t list_kind_at(const ListViewState& s, int32_t display) {
    if (s.group_titles.empty()) return 0;
    if (display < 0 || display >= static_cast<int32_t>(s.visible.size())) return -1;
    return s.visible[static_cast<size_t>(display)].kind;
}

inline int32_t list_id_at(const ListViewState& s, int32_t display) {
    if (s.group_titles.empty()) return list_model_row_of_display(s, display);
    if (display < 0 || display >= static_cast<int32_t>(s.visible.size())) return -1;
    const VisibleRow& e = s.visible[static_cast<size_t>(display)];
    return e.kind == 0 ? e.id : -1;
}

inline int32_t list_group_at(const ListViewState& s, int32_t display) {
    if (s.group_titles.empty()) return -1;
    if (display < 0 || display >= static_cast<int32_t>(s.visible.size())) return -1;
    return s.visible[static_cast<size_t>(display)].group;
}

inline int32_t list_col_flags(const ListViewState& s, int32_t col) {
    if (col < 0 || col >= static_cast<int32_t>(s.col_flags.size())) {
        return ALG_LIST_COL_SORTABLE | ALG_LIST_COL_RESIZABLE;
    }
    const int32_t f = s.col_flags[static_cast<size_t>(col)];
    return f != 0 ? f : (ALG_LIST_COL_SORTABLE | ALG_LIST_COL_RESIZABLE);
}

inline int32_t list_col_kind(const ListViewState& s, int32_t col) {
    if (col < 0 || col >= static_cast<int32_t>(s.col_kind.size())) return ALG_LIST_CELL_TEXT;
    return s.col_kind[static_cast<size_t>(col)];
}

inline float list_col_min_w(const ListViewState& s, int32_t col) {
    if (col >= 0 && col < static_cast<int32_t>(s.col_min_w.size())) {
        const float v = s.col_min_w[static_cast<size_t>(col)];
        if (v > 0.0f) return v;
    }
    return 40.0f;
}

inline void list_check_box_rect(const alg_rect& cell, float row_h, alg_rect& out) {
    const float side = row_h * 0.45f;
    const float s = side > 18.0f ? 18.0f : (side < 10.0f ? 10.0f : side);
    out = alg_rect{cell.x, cell.y + (row_h - s) * 0.5f, s, s};
}

inline bool list_is_grid_mode(const ListViewState& s) {
    return s.view_mode == ALG_LIST_VIEW_ICON || s.view_mode == ALG_LIST_VIEW_TILE;
}

inline alg_image list_row_icon(const ListViewState& s, int32_t id, int32_t col) {
    if (s.model.cell_icon != nullptr) {
        if (alg_image img = s.model.cell_icon(s.model.user, id, col)) return img;
    }
    if (col == 0 && id >= 0 && id < static_cast<int32_t>(s.row_icons.size())) {
        return s.row_icons[static_cast<size_t>(id)];
    }
    return 0;
}

inline bool list_sel_test(const ListViewState& s, int32_t id) {
    if (id < 0 || id >= s.rows) return false;
    const size_t w = static_cast<size_t>(id) / 64u;
    if (w >= s.sel_bits.size()) return false;
    return (s.sel_bits[w] >> (static_cast<unsigned>(id) % 64u)) & 1ull;
}

inline float list_grid_avail_w(alg_widget self, const ListViewState& s) {
    const alg_rect body = alg_widget_get_bounds(self);
    const float gutter = s.vp.gutter(true, lv_style_num(self, ALGUI_STYLE_SCROLLBAR_WIDTH, 4.0f));
    return std::max(1.0f, body.w - gutter);
}

inline void list_grid_metrics(alg_widget self, const ListViewState& s, float avail_w,
                              float& tile_w, float& tile_h, float& gap, float& pad, int32_t& cols) {
    const bool is_icon = (s.view_mode == ALG_LIST_VIEW_ICON);
    tile_w = std::max(28.0f, lv_style_num(self, ALGUI_STYLE_LIST_TILE_WIDTH, is_icon ? 72.0f : 116.0f));
    tile_h = std::max(24.0f, lv_style_num(self, ALGUI_STYLE_LIST_TILE_HEIGHT, is_icon ? 64.0f : 30.0f));
    gap = std::max(0.0f, lv_style_num(self, ALGUI_STYLE_LIST_ITEM_GAP, 4.0f));
    pad = std::max(0.0f, lv_style_num(self, ALGUI_STYLE_LIST_CELL_PAD, 6.0f));
    const float usable = std::max(0.0f, avail_w - pad * 2.0f);
    cols = std::max(1, static_cast<int32_t>((usable + gap) / (tile_w + gap)));
    if (lv_style_num(self, ALGUI_STYLE_LIST_GRID_STRETCH, 0.0f) > 0.5f) {
        // 把除不尽的剩余宽度均摊给每一格，避免面板拉宽/拉窄时右侧忽大忽小，
        // 同时给图标下的文字留出更多宽度。
        const float used = static_cast<float>(cols) * tile_w + static_cast<float>(cols - 1) * gap;
        if (usable > used) tile_w += (usable - used) / static_cast<float>(cols);
    }
}

// A group header breaks the tile row. Store only group positions and the
// preceding row count. Width changes only affect that count when columns change.
struct ListGridLayout {
    const ListViewState& state;
    int32_t count;
    int32_t cols = 1;
    float width, group_h;
    float tile_w{}, tile_h{}, gap{}, pad{};

    ListGridLayout(alg_widget self, const ListViewState& s, float available)
        : state(s), count(list_visible_count(s)), width(available), group_h(list_group_height(self)) {
        list_grid_metrics(self, s, width, tile_w, tile_h, gap, pad, cols);
        if (s.grid_columns == cols) return;
        int32_t start = 0, rows = 0;
        for (auto& header : s.headers) {
            const int32_t items = header.display - start;
            rows += items / cols + (items % cols != 0);
            header.tile_rows = rows;
            start = header.display + 1;
        }
        s.grid_columns = cols;
    }

    ListGridEntry at(int32_t display) const {
        const auto& headers = state.headers;
        const auto next = state.header_position(display);
        const auto groups = static_cast<float>(next - headers.begin());
        const auto* previous = next == headers.begin() ? nullptr : &next[-1];
        const int32_t slot = display - (previous ? previous->display + 1 : 0);
        const bool header = next != headers.end() && next->display == display;
        const int32_t row = header ? next->tile_rows :
            (previous ? previous->tile_rows : 0) + slot / cols;
        const float y = pad + groups * (group_h + gap) + row * (tile_h + gap);
        if (header) return {display, 1, {0, y, width, group_h}};
        return {display, 0, {pad + (slot % cols) * (tile_w + gap), y, tile_w, tile_h}};
    }

    float height() const {
        // Keep a trailing gap for a complete row and after a group header.
        const auto end = at(count);
        return end.rect.y + pad + (end.rect.x > pad ? tile_h : 0.0f);
    }

    // The first item whose bottom lies below y. Rows are monotone, including headers.
    int32_t first(float y) const {
        if (state.headers.empty()) {
            if (y < pad + tile_h) return 0;
            const float row = std::floor((y - pad + gap) / (tile_h + gap));
            return row >= static_cast<float>(count) / cols ? count : static_cast<int32_t>(row) * cols;
        }
        int32_t lo = 0, hi = count;
        while (lo < hi) {
            const int32_t mid = lo + (hi - lo) / 2;
            const auto r = at(mid).rect;
            if (r.y + r.h <= y) lo = mid + 1;
            else hi = mid;
        }
        return lo;
    }

    int32_t hit(float x, float y) const {
        const int32_t start = first(y);
        if (start >= count) return -1;
        auto e = at(start);
        if (!e.kind) {
            const float col = (x - pad) / (tile_w + gap);
            if (!(col >= 0 && col < cols && col < count - start)) return -1;
            e = at(start + static_cast<int32_t>(col));
        }
        const auto r = e.rect;
        return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h ? e.display : -1;
    }

    int32_t adjacent_row(int32_t current, int32_t direction) const {
        if (current < 0 || current >= count) return direction > 0 ? 0 : count - 1;
        const auto here = at(current).rect;
        int32_t target = first(here.y + here.h);
        if (direction < 0) {
            const auto start = first(here.y);
            if (start == 0) return current;
            target = first(at(start - 1).rect.y);
        }
        if (target >= count) return current;
        const float row_y = at(target).rect.y;
        const float center = here.x + here.w * 0.5f;
        float nearest = 1e30f;
        int32_t best = target;
        for (int32_t d = target; d < count; ++d) {
            const auto r = at(d).rect;
            if (r.y != row_y) break;
            const float dx = std::fabs(r.x + r.w * 0.5f - center);
            if (dx < nearest) { best = d; nearest = dx; }
        }
        return best;
    }
};

inline alg_rect list_grid_rect(alg_widget self, const ListViewState& s, int32_t display) {
    const ListGridLayout grid(self, s, list_grid_avail_w(self, s));
    return display >= 0 && display < grid.count ? grid.at(display).rect : alg_rect{};
}

inline float list_body_top(alg_widget self, const alg_rect& body) {
    return body.y + list_header_height(self);
}

inline float list_viewport_h(alg_widget self, const alg_rect& body) {
    return body.h - list_header_height(self);
}

inline alg_rect list_rows_rect(alg_widget self, const alg_rect& body) {
    return alg_rect{body.x, list_body_top(self, body), body.w, list_viewport_h(self, body)};
}

inline alg_rect list_content_rect(alg_widget self, const ListViewState& state,
                                  const alg_rect& body) {
    const float base = lv_style_num(self, ALGUI_STYLE_SCROLLBAR_WIDTH, 4.0f);
    const float width = std::max(0.0f, body.w - state.vp.gutter(true, base));
    return alg_rect{body.x, list_body_top(self, body), width, list_viewport_h(self, body)};
}

inline alg_rect list_vbar_rect(alg_widget self, const ListViewState& state, const alg_rect& body) {
    const float base = lv_style_num(self, ALGUI_STYLE_SCROLLBAR_WIDTH, 4.0f);
    alg_rect r = list_rows_rect(self, body);
    r.h = std::max(0.0f, r.h - state.vp.gutter(false, base));
    return r;
}

inline alg_rect list_hbar_rect(alg_widget self, const ListViewState& state, const alg_rect& body) {
    alg_rect r = list_rows_rect(self, body);
    r.w = list_content_rect(self, state, body).w;
    return r;
}

inline alg_rect list_bar_rect(alg_widget self, const ListViewState& state, const alg_rect& body,
                              bool vertical) {
    alg_rect r = vertical ? list_vbar_rect(self, state, body) : list_hbar_rect(self, state, body);
    r.x -= body.x;
    r.y -= body.y;
    return r;
}

inline float list_total_columns_w(const ListViewState& state) {
    float total = 0.0f;
    for (size_t c = 0; c < state.widths.size(); ++c) {
        const float w = state.widths[c];
        if (w > 0.0f) total += w;
    }
    return total;
}

inline float list_view_width(alg_widget self, const ListViewState& state, const alg_rect& body) {
    return list_content_rect(self, state, body).w;
}

} // namespace algui::list_view
