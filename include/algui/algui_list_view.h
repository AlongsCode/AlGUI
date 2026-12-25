/* AlGUI 扩展控件 · 列表、报表与单元格编辑 */
#ifndef ALGUI_LIST_VIEW_H
#define ALGUI_LIST_VIEW_H

#include <algui/algui_items.h>
#include <algui/algui_scroll.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 列表视图。控件按行绘制模型提供的数据。行和单元格没有独立的控件句柄。 */
#define ALGUI_CLASS_LIST_VIEW "algui.list_view"
#define ALGUI_STYLE_LIST_ROW_HEIGHT        "list-row-height"         /* 数：行高，默认 36 */
#define ALGUI_STYLE_LIST_HEADER_HEIGHT     "list-header-height"      /* 数：表头高，默认 32；0 = 不画表头 */
#define ALGUI_STYLE_LIST_HEADER_COLOR      "list-header-color"       /* 色：表头底色 */
#define ALGUI_STYLE_LIST_HEADER_TEXT_COLOR "list-header-text-color"  /* 色：列标题文字 */
#define ALGUI_STYLE_LIST_TEXT_COLOR        "list-text-color"         /* 色：单元格默认文字 */
#define ALGUI_STYLE_LIST_STRIPE            "list-stripe"             /* 色：奇数行斑马纹（默认不画） */
/* 分类行文字色，默认沿用表头文字色。 */
#define ALGUI_STYLE_LIST_GROUP_TEXT_COLOR  "list-group-text-color"
#define ALGUI_STYLE_LIST_GROUP_BG          "list-group-bg"           /* 色：分组头底色 */
#define ALGUI_STYLE_LIST_HOVER_COLOR       "list-hover-color"        /* 色：悬停行底色 */
#define ALGUI_STYLE_LIST_SELECT_COLOR      "list-select-color"       /* 色：选中行底色 */
#define ALGUI_STYLE_LIST_CELL_SELECT_COLOR "list-cell-select-color"  /* 色：单元格选中底色（列表开了 cell_mode 才画） */
#define ALGUI_STYLE_LIST_LINE_COLOR        "list-line-color"         /* 色：行分隔线（默认不画） */
#define ALGUI_STYLE_LIST_CELL_PAD          "list-cell-pad"           /* 数：单元格左右内缩，默认 12 */
#define ALGUI_STYLE_LIST_TILE_WIDTH        "list-tile-width"         /* 数：图标/平铺模式每格宽度（ICON 默认 72 / TILE 默认 116） */
#define ALGUI_STYLE_LIST_TILE_HEIGHT       "list-tile-height"        /* 数：图标/平铺模式每格高度（ICON 默认 64 / TILE 默认 30） */
#define ALGUI_STYLE_LIST_GRID_STRETCH      "list-grid-stretch"       /* 数：1 = 图标/平铺网格把剩余宽度均摊到每格，0 = 固定格宽 */
#define ALGUI_STYLE_LIST_ICON_SIZE         "list-icon-size"          /* 数：LIST/ICON/TILE 模式图标边长（ICON 默认 24 / 其余默认 16） */
#define ALGUI_STYLE_LIST_ITEM_GAP          "list-item-gap"           /* 数：ICON/TILE 网格项间距，默认 4 */
/* 第 0 列文字的每层缩进量，默认 18 像素。 */
#define ALGUI_STYLE_LIST_INDENT            "list-indent"
/* 数：排序三角的半宽，默认 5。中心距列内容右边界 = `list-sort-arrow-gap`；
   标题的预留宽度 = `2 × 本值 + 8`。三处是一套，只调一处会贴字（见 paint 里的注释）。 */
#define ALGUI_STYLE_LIST_SORT_ARROW_SIZE   "list-sort-arrow-size"
/* 数：排序三角中心距"列内容右边界"的像素，默认 12。 */
#define ALGUI_STYLE_LIST_SORT_ARROW_GAP    "list-sort-arrow-gap"
/* 当前排序方向的指示器颜色，默认沿用表头文字色。 */
#define ALGUI_STYLE_LIST_SORT_ARROW_COLOR  "list-sort-arrow-color"
/* 非当前排序方向的指示器亮度比例，取值 0 至 1，默认 0.28。颜色与表头底色混合。 */
#define ALGUI_STYLE_LIST_SORT_ARROW_DIM    "list-sort-arrow-dim"
/* 数：排序指示器的模式：1（默认）= 双三角 ▲▼（当前方向高亮、另一个压暗，
   现代表格通行的观感）；0 = 单三角（老观感，只想看到一个箭头的人用这个）。 */
#define ALGUI_STYLE_LIST_SORT_ARROW_MODE   "list-sort-arrow-mode"
/* 排序三角形的高度与半宽之比，默认 0.8。双三角样式同时调整两个三角形。 */
#define ALGUI_STYLE_LIST_SORT_ARROW_ASPECT "list-sort-arrow-aspect"
/* 数：双三角之间的缝（px），默认 2。0 = 两个三角贴着。 */
#define ALGUI_STYLE_LIST_SORT_ARROW_SEAM   "list-sort-arrow-seam"
/* 数：标题与箭头之间预留的额外空气（px），默认 8。
   预留总宽 = `gap + size + 空气`；调 0 = 贴着标题（字形通常还有 1~2px 自身内收）。 */
#define ALGUI_STYLE_LIST_SORT_ARROW_AIR    "list-sort-arrow-air"
/* 允许用户点击表头排序，默认 1。设为 0 时隐藏排序指示器，程序仍可调用 algui_list_view_set_sort。
   列还须设置 ALG_LIST_COL_SORTABLE 才能通过表头排序。 */
#define ALGUI_STYLE_LIST_SORTABLE          "list-sortable"
/* 列宽调整提示线。0 为隐藏，1 为悬停到可拖动边界时显示（默认），2 为仅在拖动时显示。此设置不影响光标和拖动行为。 */
#define ALGUI_STYLE_LIST_RESIZE_HINT_MODE  "list-resize-hint-mode"
/* 列宽调整提示线颜色，默认 {79,70,229,200}，与窗口底色混合。 */
#define ALGUI_STYLE_LIST_RESIZE_HINT_COLOR "list-resize-hint-color"
/* 数：提示线宽（像素），默认 2。线围着边界居中，所以奇偶都不会偏半格。 */
#define ALGUI_STYLE_LIST_RESIZE_HINT_WIDTH "list-resize-hint-width"
/* 调整列宽的命中范围，默认距列右边界 6 像素以内。 */
#define ALGUI_STYLE_LIST_RESIZE_HIT        "list-resize-hit"

/* 绑定/解绑模型（model 为 NULL = 回到内置简单模型） */
ALG_API void ALG_CALL algui_list_view_set_model(alg_widget widget, const alg_item_model* model);
/* 数据改完后通知视图刷新。first/count 是条目 id 区间；视图只重绘覆盖这些行的那一段 */
ALG_API void ALG_CALL algui_list_view_notify(alg_widget widget, int32_t first, int32_t count);

ALG_API void ALG_CALL algui_list_view_set_column_defs(alg_widget widget,
                                                      const alg_list_column* columns,
                                                      int32_t count);

/* 排序只改变显示顺序。col 为负时恢复模型顺序，ascending 非零时升序排列。 */
ALG_API void ALG_CALL algui_list_view_set_sort(alg_widget widget, int32_t col, int32_t ascending);
ALG_API int32_t ALG_CALL algui_list_view_sort_column(alg_widget widget);      /* -1 = 未排序 */
ALG_API int32_t ALG_CALL algui_list_view_sort_ascending(alg_widget widget);
/* 第 display 行对应哪个模型行（未排序时等于 display） */
ALG_API int32_t ALG_CALL algui_list_view_model_row(alg_widget widget, int32_t display);
/* 模型行的用户数据（透传 model->row_data；无模型时 NULL） */
ALG_API void*   ALG_CALL algui_list_view_row_data(alg_widget widget, int32_t model_row);
/* 第 display 行的矩形（窗口坐标）；越界返回 0 */
ALG_API int32_t ALG_CALL algui_list_view_row_rect(alg_widget widget, int32_t display,
                                                  alg_rect* out_rect);

/* 分组与折叠。折叠后组内数据行从可见行列表移除，键盘导航、命中和滚动都会跳过这些行。 */
ALG_API int32_t ALG_CALL algui_list_view_add_group(alg_widget widget, const char* title_utf8);
ALG_API void    ALG_CALL algui_list_view_set_row_group(alg_widget widget, int32_t id, int32_t group);
ALG_API void    ALG_CALL algui_list_view_set_group_expanded(alg_widget widget, int32_t group,
                                                            int32_t on);
ALG_API int32_t ALG_CALL algui_list_view_is_group_expanded(alg_widget widget, int32_t group);
ALG_API int32_t ALG_CALL algui_list_view_group_count(alg_widget widget);
/* 按行 ID 设置缩进层级。depth 非正时不缩进。排序和折叠不会改变该行的缩进。 */
ALG_API void    ALG_CALL algui_list_view_set_row_depth(alg_widget widget, int32_t id, int32_t depth);
/* 第 display 个可见条目的缩进像素数，等于 depth 乘以 list-indent。 */
ALG_API float   ALG_CALL algui_list_view_row_indent(alg_widget widget, int32_t display);
/* 当前行为分类标题时返回 1，为数据行时返回 0。键盘可定位到分类标题，此时 algui_list_view_selected 返回 -1。 */
ALG_API int32_t ALG_CALL algui_list_view_lead_is_group(alg_widget widget);
/* 正在拖列宽时那根提示线在哪里：返回 1 = 现在有提示线（悬停在可拖边界上，
   或正在拖），`*out_x` = 线的 x（控件局部坐标，绘制时加控件原点）。
   拖动期间随鼠标位置更新。
   `out_x` 可为 NULL（只问"有没有"）。 */
ALG_API int32_t ALG_CALL algui_list_view_resize_hint(alg_widget widget, float* out_x);
/* 可见条目数，包含分组标题，不含折叠组内的数据行。 */
ALG_API int32_t ALG_CALL algui_list_view_visible_count(alg_widget widget);
/* 列的实际宽度（含拖拽后的结果）；越界返回 0 */
ALG_API float   ALG_CALL algui_list_view_column_width(alg_widget widget, int32_t column);
/* 列的矩形（窗口坐标，含左内缩）；越界返回 0。命中列边界/做叠加层都要它 */
ALG_API int32_t ALG_CALL algui_list_view_column_rect(alg_widget widget, int32_t column,
                                                     alg_rect* out_rect);

/* 单元格矩形与命中测试。行号均为显示行号，受排序和分组影响。 */
/* 返回指定单元格的窗口坐标矩形。行列越界返回 0。滚出视口的单元格仍可查询，调用方可据此判断其可见性。 */
ALG_API int32_t ALG_CALL algui_list_view_cell_rect(alg_widget widget, int32_t display,
                                                   int32_t column, alg_rect* out_rect);
/* 按控件局部坐标获取行列，输出参数可为 NULL。表头、视口外或内容区外均返回 0。 */
ALG_API int32_t ALG_CALL algui_list_view_cell_at(alg_widget widget, float x, float y,
                                                 int32_t* out_display, int32_t* out_column);

/* 单元格选择默认关闭。启用后，点击单元格会同时选中所在行，当前单元格的高亮叠加在行底色上。
   单元格使用显示行号，排序和分组后仍按可见位置定位。 */
ALG_API void    ALG_CALL algui_list_view_set_cell_mode(alg_widget widget, int32_t on);
ALG_API int32_t ALG_CALL algui_list_view_cell_mode(alg_widget widget);
/* 选中单元格，越界时清空选择。指定单元格被选中时返回 1，否则返回 0。重复选择不触发回调。 */
ALG_API int32_t ALG_CALL algui_list_view_select_cell(alg_widget widget, int32_t display,
                                                     int32_t column);
/* 读当前格：没选返回 0，出参可传 NULL */
ALG_API int32_t ALG_CALL algui_list_view_selected_cell(alg_widget widget, int32_t* out_display,
                                                       int32_t* out_column);
/* 当前单元格变化时调用，重复点击同一格不会触发。 */
typedef void (ALG_CALL *algui_list_view_cell_select_fn)(alg_widget widget, int32_t display,
                                                        int32_t column, void* user);
ALG_API void    ALG_CALL algui_list_view_on_cell_select(alg_widget widget,
                                                        algui_list_view_cell_select_fn fn,
                                                        void* user);

/* 就地编辑需要先调用 algui_list_view_set_cell_mode 启用单元格选择。
   双击单元格或选中后按回车进入编辑。回车或失焦时提交，Esc 取消，点击其他单元格时先提交再切换。
   仅当值发生变化时调用提交回调。调用方负责在回调中更新模型。 */
/* 仅当提交的值发生变化时调用。text_utf8 仅在回调期间有效，display 为显示行号。 */
typedef void (ALG_CALL *algui_list_edit_fn)(alg_widget widget, int32_t display, int32_t column,
                                            const char* text_utf8, void* user);
ALG_API void    ALG_CALL algui_list_view_on_cell_edit(alg_widget widget, algui_list_edit_fn fn,
                                                      void* user);
/* 进入编辑时返回 1。未开启 cell_mode、索引越界、分组标题、行可见区域过小、只读列或模型禁止编辑时返回 0。 */
ALG_API int32_t ALG_CALL algui_list_view_edit_cell(alg_widget widget, int32_t display,
                                                   int32_t column);
/* 当前是否正在编辑 */
ALG_API int32_t ALG_CALL algui_list_view_edit_active(alg_widget widget);

/* 按列指定编辑器类型 ALG_LIST_EDIT_*。ALG_LIST_EDIT_NONE 表示按内容类型选择。标记为 ALG_LIST_COL_READONLY 的列不可编辑。 */
ALG_API void    ALG_CALL algui_list_view_set_column_editor(alg_widget widget, int32_t column,
                                                           int32_t kind);
ALG_API int32_t ALG_CALL algui_list_view_column_editor(alg_widget widget, int32_t column);
/* 替换指定列的默认候选项。需要按行更新选项时，可在 algui_combo_box_on_dropdown 回调中设置。 */
ALG_API void    ALG_CALL algui_list_view_set_column_choices(alg_widget widget, int32_t column,
                                                            const char* const* items, int32_t count);
ALG_API int32_t ALG_CALL algui_list_view_column_choice_count(alg_widget widget, int32_t column);
/* 借用当前编辑器的控件句柄，可用于配置文本框、下拉列表、日期框或取色器。未编辑时返回 0。 */
ALG_API alg_widget ALG_CALL algui_list_view_editing_widget(alg_widget widget);

ALG_API void    ALG_CALL algui_list_view_set_selection_mode(alg_widget widget, int32_t mode);
ALG_API int32_t ALG_CALL algui_list_view_selection_mode(alg_widget widget);
ALG_API int32_t ALG_CALL algui_list_view_selected_count(alg_widget widget);
ALG_API int32_t ALG_CALL algui_list_view_is_selected(alg_widget widget, int32_t id);
/* 枚举选中的第 nth 条（按显示顺序，nth 从 0 开始）；没有更多返回 -1 */
ALG_API int32_t ALG_CALL algui_list_view_selected_at(alg_widget widget, int32_t nth);
ALG_API void    ALG_CALL algui_list_view_select_all(alg_widget widget);
ALG_API void    ALG_CALL algui_list_view_clear_selection(alg_widget widget);
ALG_API void    ALG_CALL algui_list_view_toggle_selected(alg_widget widget, int32_t id);
/* Shift 连选的起点，-1 表示未设置。 */
ALG_API int32_t ALG_CALL algui_list_view_selection_anchor(alg_widget widget);

/* 自定义绘制。draw_row 在行底色绘制后绘制前景，draw_cell 可替代默认文本和图标。返回非零值表示已完成绘制。 */
typedef int32_t (ALG_CALL *algui_list_draw_row_fn)(alg_widget widget, alg_canvas* canvas,
                                                   int32_t id, const alg_rect* row_rect, void* user);
typedef int32_t (ALG_CALL *algui_list_draw_cell_fn)(alg_widget widget, alg_canvas* canvas,
                                                    int32_t id, int32_t column,
                                                    const alg_rect* cell_rect, void* user);
ALG_API void ALG_CALL algui_list_view_on_draw_row(alg_widget widget, algui_list_draw_row_fn fn,
                                                  void* user);
ALG_API void ALG_CALL algui_list_view_on_draw_cell(alg_widget widget, algui_list_draw_cell_fn fn,
                                                   void* user);

/* 列宽：> 0 固定像素；<= 0 弹性（所有弹性列平分剩余宽度）。列标题用 set_header 给。 */
ALG_API void ALG_CALL algui_list_view_set_columns(alg_widget widget, const float* widths,
                                                  const char* const* titles, int32_t count);
/* 整列的水平对齐（alg_halign）；数字列一般用 ALG_ALIGN_RIGHT */
ALG_API void ALG_CALL algui_list_view_set_column_align(alg_widget widget, int32_t column,
                                                       int32_t align);
/* 追加一行（返回行号，-1 = 失败）。cells 不够的列留空。 */
ALG_API int32_t ALG_CALL algui_list_view_add_row(alg_widget widget, const char* const* cells,
                                                 int32_t count);
ALG_API void  ALG_CALL algui_list_view_clear_rows(alg_widget widget);
ALG_API void  ALG_CALL algui_list_view_set_cell_text(alg_widget widget, int32_t row, int32_t column,
                                                     const char* text_utf8);
/* 单元格文字色（a == 0 恢复默认）。状态列"监控中/等待中"这类就靠它。 */
ALG_API void  ALG_CALL algui_list_view_set_cell_color(alg_widget widget, int32_t row, int32_t column,
                                                      alg_color color);
ALG_API int32_t ALG_CALL algui_list_view_row_count(alg_widget widget);
/* 选中行：-1 = 没有选中 */
ALG_API int32_t ALG_CALL algui_list_view_selected(alg_widget widget);
ALG_API void  ALG_CALL algui_list_view_set_selected(alg_widget widget, int32_t index);
/* 滚到某一行可见 */
ALG_API void  ALG_CALL algui_list_view_scroll_to_row(alg_widget widget, int32_t index);
/* 横向滚到某一列"露出来"（内容比视口宽时才动）；列号越界返回 0。
   格矩形、命中与绘制使用相同的横向偏移量。 */
ALG_API int32_t ALG_CALL algui_list_view_scroll_to_column(alg_widget widget, int32_t column);
ALG_API float ALG_CALL algui_list_view_scroll(alg_widget widget);
ALG_API void  ALG_CALL algui_list_view_set_scroll(alg_widget widget, float offset);
/* 横向滚动。内容宽度为各列宽度之和。支持 Shift 加滚轮或拖动横向滚动条。 */
ALG_API float ALG_CALL algui_list_view_scroll_x(alg_widget widget);
ALG_API void  ALG_CALL algui_list_view_set_scroll_x(alg_widget widget, float offset);
/* 视图模式。REPORT（0，默认）为带表头的多列表格。LIST（1）为无表头的单列图文列表，支持分组折叠。
   ICON（2）将文字置于大图标下方，TILE（3）将文字置于图标右侧。两种网格模式按组换行。 */
typedef enum alg_list_view_mode {
    ALG_LIST_VIEW_REPORT = 0,
    ALG_LIST_VIEW_LIST   = 1,
    ALG_LIST_VIEW_ICON   = 2,
    ALG_LIST_VIEW_TILE   = 3
} alg_list_view_mode;

ALG_API void    ALG_CALL algui_list_view_set_view_mode(alg_widget widget, int32_t mode);
ALG_API int32_t ALG_CALL algui_list_view_view_mode(alg_widget widget);
/* 简单模型首列复选框开关与逐行勾选状态读写（无需外部 model 即可呈现选择列表框）。 */
ALG_API void    ALG_CALL algui_list_view_set_checkboxes(alg_widget widget, int32_t enable);
ALG_API int32_t ALG_CALL algui_list_view_checkboxes(alg_widget widget);
ALG_API void    ALG_CALL algui_list_view_set_row_checked(alg_widget widget, int32_t row, int32_t checked);
ALG_API int32_t ALG_CALL algui_list_view_row_checked(alg_widget widget, int32_t row);
/* 简单模型逐行图标（库不拥有图像句柄；在 LIST/ICON/TILE 与 REPORT 图标列均可直接生效） */
ALG_API void    ALG_CALL algui_list_view_set_row_icon(alg_widget widget, int32_t row,
                                                      alg_image icon);
/* 分组头整行点击即切换折叠/展开（0 = 默认仅点左侧三角折叠；1 = 整行点击均折叠，适合工具箱） */
ALG_API void    ALG_CALL algui_list_view_set_group_header_full_toggle(alg_widget widget,
                                                                      int32_t enable);

typedef void (ALG_CALL *algui_list_select_fn)(alg_widget widget, int32_t index, void* user);
ALG_API void  ALG_CALL algui_list_view_on_select(alg_widget widget, algui_list_select_fn fn,
                                                 void* user);
/* 关闭单元格编辑模式时，双击条目或按回车键触发激活。 */
ALG_API void  ALG_CALL algui_list_view_on_activate(alg_widget widget, algui_list_select_fn fn,
                                                   void* user);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ALGUI_LIST_VIEW_H */
