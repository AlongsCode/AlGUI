/* AlGUI 办公 / 设计器级绘制原语与扩展控件（纯 C ABI，后端无关）
 *
 * 吸收经典报表/排版控件的几何与绘制算法，但全部运行在 AlGUI 统一抽象画布
 * (`alg_canvas*`) 上，零 HWND / 零 GDI，跨 Skia / Direct2D / Cairo 通用：
 *   1. 复合边框线拐角衔接 + 矢量底纹 + 箭头线 + 表格斜线表头 (`algui.slash_table`)
 *   2. 自适应刻度标尺 + 实时游标线 + 缩进滑块 (`algui.ruler`)
 *   3. 单元格原地溢出浮层 (`algui.cell_tip`) + 滚动条悬浮页码胶囊 (`algui.scroll_badge`)
 *   4. 所见即所得微选择器族 (`algui.matrix_picker` / `algui.style_picker`) + 分体按钮 (`algui.split_button`)
 *   5. 2D/3D 饼图环形图 (`algui.pie_chart`) + 多系列柱状图 (`algui.bar_chart`) + 矢量画布 (`algui.vector_canvas`)
 *   6. 工作表底部梯形标签栏 (`algui.sheet_tabs`) + 艺术字 (`algui.art_text`) + 弧形电子印章 (`algui.seal_stamp`) */
#ifndef ALGUI_OFFICE_H
#define ALGUI_OFFICE_H

#include <algui/algui.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 类名常量（追加注册，共 13 个扩展控件类） */
#define ALGUI_CLASS_SLASH_TABLE    "algui.slash_table"
#define ALGUI_CLASS_RULER          "algui.ruler"
#define ALGUI_CLASS_CELL_TIP       "algui.cell_tip"
#define ALGUI_CLASS_SCROLL_BADGE   "algui.scroll_badge"
#define ALGUI_CLASS_MATRIX_PICKER  "algui.matrix_picker"
#define ALGUI_CLASS_STYLE_PICKER   "algui.style_picker"
#define ALGUI_CLASS_SPLIT_BUTTON   "algui.split_button"
#define ALGUI_CLASS_PIE_CHART      "algui.pie_chart"
#define ALGUI_CLASS_BAR_CHART      "algui.bar_chart"
#define ALGUI_CLASS_VECTOR_CANVAS  "algui.vector_canvas"
#define ALGUI_CLASS_SHEET_TABS     "algui.sheet_tabs"
#define ALGUI_CLASS_ART_TEXT       "algui.art_text"
#define ALGUI_CLASS_SEAL_STAMP     "algui.seal_stamp"

/* 1. 纯画布矢量绘图工具（复合边框 / 线型 / 底纹 / 箭头 / 斜线表头 / 弧形字） */

typedef enum algui_line_style {
    ALGUI_LINE_NONE          = 0,
    ALGUI_LINE_SOLID         = 1,  /* 单实线 */
    ALGUI_LINE_DASH          = 2,  /* 虚线 */
    ALGUI_LINE_DOT           = 3,  /* 点线 */
    ALGUI_LINE_DASH_DOT      = 4,  /* 点划线 */
    ALGUI_LINE_DASH_DOT_DOT  = 5,  /* 双点划线 */
    ALGUI_LINE_DOUBLE_EQUAL  = 6,  /* 等宽双线 */
    ALGUI_LINE_THICK_THIN    = 7,  /* 外粗内细双线 */
    ALGUI_LINE_THIN_THICK    = 8,  /* 外细内粗双线 */
    ALGUI_LINE_TRIPLE        = 9   /* 三线（细-粗-细） */
} algui_line_style;

typedef enum algui_hatch_style {
    ALGUI_HATCH_NONE         = 0,
    ALGUI_HATCH_HORIZONTAL   = 1,  /* 水平条纹 */
    ALGUI_HATCH_VERTICAL     = 2,  /* 垂直条纹 */
    ALGUI_HATCH_FDIAG        = 3,  /* 正斜线 (/) */
    ALGUI_HATCH_BDIAG        = 4,  /* 反斜线 (\) */
    ALGUI_HATCH_CROSS        = 5,  /* 十字网格 */
    ALGUI_HATCH_DIAGCROSS    = 6,  /* 斜向菱格 */
    ALGUI_HATCH_DOTS         = 7,  /* 规则点阵 */
    ALGUI_HATCH_BRICK        = 8   /* 错缝砖纹 */
} algui_hatch_style;

typedef enum algui_arrow_style {
    ALGUI_ARROW_NONE         = 0,
    ALGUI_ARROW_TRIANGLE     = 1,  /* 实心三角 */
    ALGUI_ARROW_OPEN_V       = 2,  /* 开放 V 形 */
    ALGUI_ARROW_DIAMOND      = 3,  /* 菱形 */
    ALGUI_ARROW_CIRCLE       = 4,  /* 圆点 */
    ALGUI_ARROW_STEALTH      = 5,  /* 燕尾箭头 */
    ALGUI_ARROW_BAR          = 6   /* 端点竖杠 (T 型止点) */
} algui_arrow_style;

typedef struct algui_border_side {
    int32_t   style;   /* algui_line_style */
    float     width;   /* 主线基宽 (px)，<=0 默认 1.0 */
    alg_color color;
} algui_border_side;

/* 按线型绘制任意角度线段（支持虚线/点线/双线/粗细双线/三线） */
ALG_API void ALG_CALL algui_draw_styled_line(alg_canvas* canvas, float x0, float y0,
                                             float x1, float y1, float width,
                                             int32_t line_style, alg_color color);

/* 绘制四边可独立配样式的复合矩形边框，自动计算双线/粗细线/三线拐角斜接与端头闭合 */
ALG_API void ALG_CALL algui_draw_compound_border(alg_canvas* canvas, const alg_rect* rect,
                                                 const algui_border_side* top,
                                                 const algui_border_side* right,
                                                 const algui_border_side* bottom,
                                                 const algui_border_side* left);

/* 在矩形内填充矢量底纹（bg.a > 0 时先铺底色） */
ALG_API void ALG_CALL algui_draw_hatch_rect(alg_canvas* canvas, const alg_rect* rect,
                                            int32_t hatch_style, alg_color fg, alg_color bg,
                                            float spacing);

/* 绘制带起止端帽/箭头的任意角度线段 */
ALG_API void ALG_CALL algui_draw_arrow_line(alg_canvas* canvas, float x0, float y0,
                                            float x1, float y1, float width, int32_t line_style,
                                            int32_t start_arrow, int32_t end_arrow,
                                            alg_color color);

/* 绘制中文报表风格斜线表头：
   mode = 0: 单斜线 (左上→右下，2 标题：[左下, 右上])
   mode = 1: 反斜线 (左下→右上，2 标题：[左上, 右下])
   mode = 2: 双射线三区 (左上→底中 & 左上→右中，3 标题：[左下, 右下, 右上])
   mode = 3: 三射线四区 (左上→底1/3, 右下, 右1/3，4 标题：[左, 下, 右, 上]) */
ALG_API void ALG_CALL algui_draw_diagonal_header(alg_canvas* canvas, alg_widget owner,
                                                 const alg_rect* rect, int32_t mode,
                                                 const char* const* labels_utf8, int32_t count,
                                                 alg_color line_color, alg_color text_color,
                                                 alg_color bg_color, float font_size);

/* 沿圆/椭圆弧线均匀排布旋转文字（ObjectAligByEllipse 算法，支持中文 UTF-8 逐字切向旋转）
   center_deg: 弧线中心角（-90° = 顶部 12 点钟，90° = 底部 6 点钟）
   span_deg:   弧线总张角（正数顺时针）
   inward_bottom: 1 = 底部弧字保持正向可读（字顶朝圆心） */
ALG_API void ALG_CALL algui_draw_arc_text(alg_canvas* canvas, alg_widget owner,
                                          const char* text_utf8, float cx, float cy,
                                          float rx, float ry, float center_deg, float span_deg,
                                          int32_t inward_bottom, float font_size,
                                          alg_color color);

/* 复合边框 + 斜线表头报表控件 (`algui.slash_table`) */
ALG_API alg_widget ALG_CALL algui_slash_table_create(alg_widget parent, const alg_rect* rect);
ALG_API int32_t ALG_CALL algui_slash_table_set_size(alg_widget w, int32_t rows, int32_t cols);
ALG_API int32_t ALG_CALL algui_slash_table_set_col_width(alg_widget w, int32_t col, float width);
ALG_API int32_t ALG_CALL algui_slash_table_set_row_height(alg_widget w, int32_t row, float height);
ALG_API int32_t ALG_CALL algui_slash_table_set_cell_text(alg_widget w, int32_t row, int32_t col,
                                                         const char* text_utf8);
ALG_API int32_t ALG_CALL algui_slash_table_set_cell_bg(alg_widget w, int32_t row, int32_t col,
                                                       alg_color bg, int32_t hatch_style,
                                                       alg_color hatch_fg);
ALG_API int32_t ALG_CALL algui_slash_table_set_outer_border(alg_widget w, int32_t style,
                                                            float width, alg_color color);
ALG_API int32_t ALG_CALL algui_slash_table_set_header_border(alg_widget w, int32_t style,
                                                             float width, alg_color color);
ALG_API int32_t ALG_CALL algui_slash_table_set_grid_border(alg_widget w, int32_t style,
                                                           float width, alg_color color);
ALG_API int32_t ALG_CALL algui_slash_table_set_diagonal_header(alg_widget w, int32_t mode,
                                                               const char* const* labels_utf8,
                                                               int32_t count);
ALG_API int32_t ALG_CALL algui_slash_table_cell_rect(alg_widget w, int32_t row, int32_t col,
                                                     alg_rect* out_rect);
/* 绑定原地溢出浮层控件（悬停截断单元格时自动原地展开完整文本） */
ALG_API void ALG_CALL algui_slash_table_set_cell_tip(alg_widget w, alg_widget cell_tip);

/* 2. 自适应刻度标尺与实时游标线 (`algui.ruler`) */
#define ALGUI_RULER_HORIZONTAL 0
#define ALGUI_RULER_VERTICAL   1

#define ALGUI_RULER_UNIT_PX    0
#define ALGUI_RULER_UNIT_MM    1
#define ALGUI_RULER_UNIT_CM    2
#define ALGUI_RULER_UNIT_INCH  3
#define ALGUI_RULER_UNIT_PT    4

typedef void (ALG_CALL *algui_ruler_marker_fn)(alg_widget ruler, int32_t marker_id,
                                               float pos_px, void* user);

ALG_API alg_widget ALG_CALL algui_ruler_create(alg_widget parent, const alg_rect* rect);
ALG_API void ALG_CALL algui_ruler_set_orientation(alg_widget w, int32_t orientation);
ALG_API void ALG_CALL algui_ruler_set_unit(alg_widget w, int32_t unit);
ALG_API void ALG_CALL algui_ruler_set_scale(alg_widget w, float scale);
ALG_API void ALG_CALL algui_ruler_set_origin(alg_widget w, float origin_px);
ALG_API void ALG_CALL algui_ruler_set_margins(alg_widget w, float start_px, float end_px);
/* 设置游标参考线位置（控件局部 px，< 0 隐藏） */
ALG_API void ALG_CALL algui_ruler_set_cursor_pos(alg_widget w, float pos_px);
/* 设置段落缩进/页边滑块（仅水平标尺生效；< 0 表示隐藏该滑块） */
ALG_API void ALG_CALL algui_ruler_set_indents(alg_widget w, float first_line_px,
                                              float hanging_px, float right_indent_px);
ALG_API void ALG_CALL algui_ruler_set_selection_band(alg_widget w, float start_px, float end_px);
ALG_API void ALG_CALL algui_ruler_on_marker_change(alg_widget w, algui_ruler_marker_fn fn,
                                                   void* user);

/* 3. 单元格原地溢出浮层 (`algui.cell_tip`) + 滚动条悬浮页码胶囊 (`algui.scroll_badge`) */
ALG_API alg_widget ALG_CALL algui_cell_tip_create(alg_widget parent);
ALG_API void ALG_CALL algui_cell_tip_show(alg_widget tip, const alg_rect* anchor_rect,
                                          const char* text_utf8);
/* 若 text 在 anchor_rect（扣除 2*pad_x）内确实发生截断，则原地弹出并返回 1；否则隐藏并返回 0 */
ALG_API int32_t ALG_CALL algui_cell_tip_show_if_overflow(alg_widget tip, alg_widget owner,
                                                         const alg_rect* anchor_rect,
                                                         const char* text_utf8, float pad_x);
ALG_API void ALG_CALL algui_cell_tip_hide(alg_widget tip);
ALG_API int32_t ALG_CALL algui_cell_tip_is_visible(alg_widget tip);

/* 滚动条悬浮页码/位置胶囊 */
#define ALGUI_BADGE_SIDE_LEFT   0  /* 竖滚动条滑块左侧（尖角朝右） */
#define ALGUI_BADGE_SIDE_RIGHT  1  /* 竖滚动条滑块右侧（尖角朝左） */
#define ALGUI_BADGE_SIDE_ABOVE  2  /* 横滚动条滑块上方（尖角朝下） */
#define ALGUI_BADGE_SIDE_BELOW  3  /* 横滚动条滑块下方（尖角朝上） */

ALG_API alg_widget ALG_CALL algui_scroll_badge_create(alg_widget parent);
ALG_API void ALG_CALL algui_scroll_badge_update(alg_widget badge, const alg_rect* thumb_rect,
                                                const char* text_utf8, int32_t side,
                                                int32_t visible);
ALG_API void ALG_CALL algui_scroll_badge_hide(alg_widget badge);
ALG_API int32_t ALG_CALL algui_scroll_badge_is_visible(alg_widget badge);

/* 给任意独立 `algui.scrollbar` 绑定自动拖拽页码胶囊回调 */
typedef int32_t (ALG_CALL *algui_scrollbar_badge_fn)(alg_widget bar, float value, float max_val,
                                                     char* out_utf8, int32_t cap, void* user);
ALG_API void ALG_CALL algui_scrollbar_set_badge_host(alg_widget bar, alg_widget badge,
                                                     algui_scrollbar_badge_fn fmt_fn, void* user);
ALG_API void ALG_CALL algui_scrollbar_set_badge_pinned(alg_widget bar, int32_t pinned);

/* 4. 所见即所得微选择器族 (`algui.matrix_picker` / `algui.style_picker`) + 分体按钮 (`algui.split_button`) */
typedef void (ALG_CALL *algui_matrix_pick_fn)(alg_widget picker, int32_t rows, int32_t cols,
                                              void* user);

ALG_API alg_widget ALG_CALL algui_matrix_picker_create(alg_widget parent, const alg_rect* rect);
ALG_API void ALG_CALL algui_matrix_picker_set_limits(alg_widget w, int32_t init_rows,
                                                     int32_t init_cols, int32_t max_rows,
                                                     int32_t max_cols);
ALG_API void ALG_CALL algui_matrix_picker_set_hover(alg_widget w, int32_t rows, int32_t cols);
ALG_API void ALG_CALL algui_matrix_picker_get_selection(alg_widget w, int32_t* rows, int32_t* cols);
ALG_API void ALG_CALL algui_matrix_picker_on_pick(alg_widget w, algui_matrix_pick_fn fn,
                                                  void* user);

#define ALGUI_STYLE_PICK_LINE  0   /* 线型可视化选择器 (ALGUI_LINE_SOLID..TRIPLE) */
#define ALGUI_STYLE_PICK_HATCH 1   /* 矢量底纹可视化选择器 (ALGUI_HATCH_NONE..BRICK) */
#define ALGUI_STYLE_PICK_ARROW 2   /* 箭头组合可视化选择器 (起止箭头预设) */

typedef void (ALG_CALL *algui_style_pick_fn)(alg_widget picker, int32_t value, void* user);

ALG_API alg_widget ALG_CALL algui_style_picker_create(alg_widget parent, const alg_rect* rect);
ALG_API void ALG_CALL algui_style_picker_set_kind(alg_widget w, int32_t kind);
ALG_API void ALG_CALL algui_style_picker_set_value(alg_widget w, int32_t value);
ALG_API int32_t ALG_CALL algui_style_picker_value(alg_widget w);
ALG_API void ALG_CALL algui_style_picker_set_preview_color(alg_widget w, alg_color color);
ALG_API void ALG_CALL algui_style_picker_on_change(alg_widget w, algui_style_pick_fn fn,
                                                   void* user);

typedef void (ALG_CALL *algui_split_btn_fn)(alg_widget btn, void* user);

ALG_API alg_widget ALG_CALL algui_split_button_create(alg_widget parent, const alg_rect* rect);
ALG_API void ALG_CALL algui_split_button_set_text(alg_widget w, const char* text_utf8);
/* 底部色条 / 线型状态预览条（如 Word 字体颜色/边框分体按钮） */
ALG_API void ALG_CALL algui_split_button_set_indicator(alg_widget w, alg_color color,
                                                       int32_t line_style);
ALG_API void ALG_CALL algui_split_button_set_dropdown_open(alg_widget w, int32_t open);
ALG_API void ALG_CALL algui_split_button_on_click(alg_widget w, algui_split_btn_fn fn, void* user);
ALG_API void ALG_CALL algui_split_button_on_dropdown(alg_widget w, algui_split_btn_fn fn,
                                                     void* user);

/* 5. 图表补全 (`algui.pie_chart` / `algui.bar_chart`) + 矢量画布 (`algui.vector_canvas`) */
#define ALGUI_PIE_LABEL_NONE          0
#define ALGUI_PIE_LABEL_VALUE         1
#define ALGUI_PIE_LABEL_PERCENT       2
#define ALGUI_PIE_LABEL_VALUE_PERCENT 3

ALG_API alg_widget ALG_CALL algui_pie_chart_create(alg_widget parent, const alg_rect* rect);
ALG_API void ALG_CALL algui_pie_chart_clear(alg_widget w);
ALG_API int32_t ALG_CALL algui_pie_chart_add_slice(alg_widget w, const char* label_utf8,
                                                   float value, alg_color color);
ALG_API void ALG_CALL algui_pie_chart_set_donut_ratio(alg_widget w, float ratio);
ALG_API void ALG_CALL algui_pie_chart_set_depth_3d(alg_widget w, float depth_px);
ALG_API void ALG_CALL algui_pie_chart_set_explode(alg_widget w, int32_t slice_index,
                                                  float offset_px);
ALG_API void ALG_CALL algui_pie_chart_set_label_mode(alg_widget w, int32_t mode);
ALG_API void ALG_CALL algui_pie_chart_set_show_legend(alg_widget w, int32_t show);

ALG_API alg_widget ALG_CALL algui_bar_chart_create(alg_widget parent, const alg_rect* rect);
ALG_API void ALG_CALL algui_bar_chart_clear(alg_widget w);
ALG_API void ALG_CALL algui_bar_chart_set_categories(alg_widget w, const char* const* labels_utf8,
                                                     int32_t count);
ALG_API int32_t ALG_CALL algui_bar_chart_add_series(alg_widget w, const char* name_utf8,
                                                    const float* values, int32_t count,
                                                    alg_color color);
ALG_API void ALG_CALL algui_bar_chart_set_stacked(alg_widget w, int32_t stacked);
ALG_API void ALG_CALL algui_bar_chart_set_depth_3d(alg_widget w, float depth_px);
ALG_API void ALG_CALL algui_bar_chart_set_show_values(alg_widget w, int32_t show);
ALG_API void ALG_CALL algui_bar_chart_set_show_legend(alg_widget w, int32_t show);

/* 矢量画布对象模型与 8 向缩放/旋转手柄交互 */
typedef enum algui_shape_kind {
    ALGUI_SHAPE_RECT           = 0,  /* 矩形 */
    ALGUI_SHAPE_ROUND_RECT     = 1,  /* 圆角矩形 */
    ALGUI_SHAPE_ELLIPSE        = 2,  /* 椭圆 */
    ALGUI_SHAPE_DIAMOND        = 3,  /* 菱形（流程判断） */
    ALGUI_SHAPE_FLOW_PROCESS   = 4,  /* 预定义过程（两侧竖线） */
    ALGUI_SHAPE_FLOW_DOCUMENT  = 5,  /* 文档图元（底边波浪） */
    ALGUI_SHAPE_ARROW_LINE     = 6   /* 箭头连线（从左上角→右下角或自定义方向） */
} algui_shape_kind;

typedef struct algui_vector_shape {
    int32_t     kind;         /* algui_shape_kind */
    alg_rect    bounds;       /* 对象逻辑矩形 */
    float       angle_deg;    /* 顺时针旋转角（度） */
    alg_color   fill;         /* 填充色 */
    int32_t     hatch_style;  /* algui_hatch_style */
    alg_color   hatch_fg;
    alg_color   stroke;       /* 描边色 */
    float       stroke_width;
    int32_t     line_style;   /* algui_line_style */
    int32_t     start_arrow;  /* algui_arrow_style (ARROW_LINE 用) */
    int32_t     end_arrow;    /* algui_arrow_style (ARROW_LINE 用) */
    const char* label_utf8;   /* 居中文字 */
} algui_vector_shape;

typedef void (ALG_CALL *algui_vector_change_fn)(alg_widget canvas_w, int32_t shape_index,
                                                void* user);

ALG_API alg_widget ALG_CALL algui_vector_canvas_create(alg_widget parent, const alg_rect* rect);
ALG_API void ALG_CALL algui_vector_canvas_clear(alg_widget w);
ALG_API int32_t ALG_CALL algui_vector_canvas_add_shape(alg_widget w,
                                                       const algui_vector_shape* shape);
ALG_API int32_t ALG_CALL algui_vector_canvas_count(alg_widget w);
ALG_API int32_t ALG_CALL algui_vector_canvas_get_shape(alg_widget w, int32_t index,
                                                       algui_vector_shape* out);
ALG_API void ALG_CALL algui_vector_canvas_select(alg_widget w, int32_t index, int32_t additive);
ALG_API void ALG_CALL algui_vector_canvas_clear_selection(alg_widget w);
ALG_API void ALG_CALL algui_vector_canvas_set_show_grid(alg_widget w, int32_t show, float step_px);
ALG_API void ALG_CALL algui_vector_canvas_set_snap(alg_widget w, int32_t enabled,
                                                   float threshold_px);
/* 显式设定框选橡皮筋或对齐参考线预览（用于交互回放/演示截图） */
ALG_API void ALG_CALL algui_vector_canvas_set_marquee(alg_widget w, const alg_rect* rect,
                                                      int32_t active);
ALG_API void ALG_CALL algui_vector_canvas_on_change(alg_widget w, algui_vector_change_fn fn,
                                                    void* user);

/* 6. 工作表底部梯形标签栏 (`algui.sheet_tabs`) + 艺术字 (`algui.art_text`) + 印章 (`algui.seal_stamp`) */
typedef void (ALG_CALL *algui_sheet_tab_fn)(alg_widget w, int32_t index, void* user);
typedef void (ALG_CALL *algui_sheet_split_fn)(alg_widget w, float split_ratio, void* user);

ALG_API alg_widget ALG_CALL algui_sheet_tabs_create(alg_widget parent, const alg_rect* rect);
ALG_API int32_t ALG_CALL algui_sheet_tabs_add(alg_widget w, const char* name_utf8,
                                              alg_color accent_color);
ALG_API void ALG_CALL algui_sheet_tabs_set_active(alg_widget w, int32_t index);
ALG_API int32_t ALG_CALL algui_sheet_tabs_active(alg_widget w);
ALG_API int32_t ALG_CALL algui_sheet_tabs_count(alg_widget w);
ALG_API void ALG_CALL algui_sheet_tabs_set_split_ratio(alg_widget w, float ratio);
ALG_API void ALG_CALL algui_sheet_tabs_set_hscroll(alg_widget w, float pos_ratio,
                                                   float page_ratio);
ALG_API void ALG_CALL algui_sheet_tabs_on_change(alg_widget w, algui_sheet_tab_fn fn, void* user);
ALG_API void ALG_CALL algui_sheet_tabs_on_add(alg_widget w, algui_split_btn_fn fn, void* user);
ALG_API void ALG_CALL algui_sheet_tabs_on_split(alg_widget w, algui_sheet_split_fn fn, void* user);

/* 艺术字控件 */
ALG_API alg_widget ALG_CALL algui_art_text_create(alg_widget parent, const alg_rect* rect);
ALG_API void ALG_CALL algui_art_text_set_text(alg_widget w, const char* text_utf8);
ALG_API void ALG_CALL algui_art_text_set_effect(alg_widget w, const alg_text_effect_desc* desc);
/* 设置弧形路径张角（0 = 水平直排，>0 = 上凸拱形，<0 = 下凹弧形） */
ALG_API void ALG_CALL algui_art_text_set_arc_span(alg_widget w, float span_deg);

/* 弧形 / 椭圆 / 矩形电子印章控件 */
#define ALGUI_SEAL_CIRCLE  0
#define ALGUI_SEAL_ELLIPSE 1
#define ALGUI_SEAL_RECT    2

ALG_API alg_widget ALG_CALL algui_seal_stamp_create(alg_widget parent, const alg_rect* rect);
ALG_API void ALG_CALL algui_seal_stamp_set_shape(alg_widget w, int32_t shape);
ALG_API void ALG_CALL algui_seal_stamp_set_color(alg_widget w, alg_color color);
ALG_API void ALG_CALL algui_seal_stamp_set_top_text(alg_widget w, const char* text_utf8);
ALG_API void ALG_CALL algui_seal_stamp_set_center_text(alg_widget w, const char* text_utf8);
ALG_API void ALG_CALL algui_seal_stamp_set_bottom_text(alg_widget w, const char* text_utf8);
ALG_API void ALG_CALL algui_seal_stamp_set_show_star(alg_widget w, int32_t show);
ALG_API void ALG_CALL algui_seal_stamp_set_top_arc_deg(alg_widget w, float span_deg);
ALG_API void ALG_CALL algui_seal_stamp_set_ring_widths(alg_widget w, float outer_w, float inner_w);

/* 网格支持矩形选区、Tab 连续录入、TSV 剪贴板、冻结列和溢出浮层。以显示行号定位，排序不改变外部模型。 */
typedef struct algui_cell_range {
    int32_t row_begin;   /* 含：起始显示位行号（归一化后 <= row_end） */
    int32_t col_begin;   /* 含：起始列号（归一化后 <= col_end） */
    int32_t row_end;     /* 含：结束显示位行号 */
    int32_t col_end;     /* 含：结束列号 */
} algui_cell_range;

/* 批量粘贴 / 剪切清空事务回调：
 *   * start_display / start_col：写入区域左上角（显示位行号、列号）；
 *   * rows / cols：本次写入矩阵尺寸；
 *   * cells_utf8：行主序 `rows * cols` 个 UTF-8 指针；
 *     只读格 / 分组头 / 越界格对应槽位为 NULL（调用方应跳过）；
 *   * is_cut_clear：0 = 粘贴写入，1 = Ctrl+X 剪切后清空可编辑选区；
 *   * 返回非 0 表示外部模型已原子提交本批变更（不再逐格触发 on_cell_edit）；
 *     返回 0（或未注册回调）则回退到内置 cells 更新 + 逐格触发 on_cell_edit。 */
typedef int32_t (ALG_CALL *algui_list_cells_paste_fn)(
    alg_widget widget, int32_t start_display, int32_t start_col,
    int32_t rows, int32_t cols, const char* const* cells_utf8,
    int32_t is_cut_clear, void* user);

/* 矩形多格选区（additive != 0 等价 Ctrl+拖选追加一个矩形选区；0 替换为唯一选区） */
ALG_API int32_t ALG_CALL algui_list_view_select_cell_range(alg_widget widget,
                                                           int32_t r0, int32_t c0,
                                                           int32_t r1, int32_t c1,
                                                           int32_t additive);
ALG_API int32_t ALG_CALL algui_list_view_cell_range_count(alg_widget widget);
ALG_API int32_t ALG_CALL algui_list_view_cell_range_at(alg_widget widget, int32_t index,
                                                       algui_cell_range* out_range);
ALG_API int32_t ALG_CALL algui_list_view_is_cell_selected(alg_widget widget,
                                                          int32_t display, int32_t column);
ALG_API void    ALG_CALL algui_list_view_clear_cell_ranges(alg_widget widget);

/* Tab / Shift+Tab 连续录入：on != 0 时在编辑器内按 Tab 自动提交当前格并直接开启下一可编辑格 */
ALG_API void    ALG_CALL algui_list_view_set_tab_enter_edit(alg_widget widget, int32_t on);
ALG_API int32_t ALG_CALL algui_list_view_tab_enter_edit(alg_widget widget);

/* 跨平台 UTF-8 TSV 整块剪贴板与批量粘贴事务回调 */
ALG_API void    ALG_CALL algui_list_view_on_cells_paste(alg_widget widget,
                                                        algui_list_cells_paste_fn fn, void* user);
/* 导出当前矩形选区（或当前单格）为 UTF-8 TSV；buf == NULL 返回所需字节数（不含 NUL） */
ALG_API int32_t ALG_CALL algui_list_view_export_tsv(alg_widget widget, char* buf, int32_t cap);
/* 复制 / 剪切当前选区到系统剪贴板（返回复制的单元格数） */
ALG_API int32_t ALG_CALL algui_list_view_copy_cells(alg_widget widget);
ALG_API int32_t ALG_CALL algui_list_view_cut_cells(alg_widget widget);
/* 从系统剪贴板或显式 TSV 串向当前选区粘贴（支持单格广播填充与边界裁剪，返回写入的可编辑格数） */
ALG_API int32_t ALG_CALL algui_list_view_paste_cells(alg_widget widget);
ALG_API int32_t ALG_CALL algui_list_view_paste_tsv(alg_widget widget, const char* tsv_utf8);

/* 冻结左侧 N 列（仅 REPORT 视图生效；范围自动夹至 0..max(0, columns-1)） */
ALG_API void    ALG_CALL algui_list_view_set_frozen_columns(alg_widget widget, int32_t count);
ALG_API int32_t ALG_CALL algui_list_view_frozen_columns(alg_widget widget);

/* 绑定单元格原地溢出浮层 (`algui.cell_tip`)：悬停文字被截断的单元格时原地自动展开完整内容 */
ALG_API void    ALG_CALL algui_list_view_set_cell_tip(alg_widget widget, alg_widget cell_tip);

/* 竖向网格线、自动填充、撤销和重做。 */
/* 可选竖向列分隔线颜色（默认透明 {0,0,0,0} 不画；设成浅灰即切换电子表格完整网格观感） */
#define ALGUI_STYLE_LIST_COL_LINE_COLOR "list-col-line-color"

/* 选区右下角 7x7 自动填充柄开关（默认关；开启后拖动可做序列递增或循环复制填充） */
ALG_API void    ALG_CALL algui_list_view_set_fill_handle(alg_widget widget, int32_t on);
ALG_API int32_t ALG_CALL algui_list_view_fill_handle(alg_widget widget);
/* 程序化以当前主选区为源，向目标矩形 (r0,c0..r1,c1) 自动填充（支持等差数字/带前缀编号递增与循环复制） */
ALG_API int32_t ALG_CALL algui_list_view_auto_fill(alg_widget widget,
                                                   int32_t target_r0, int32_t target_c0,
                                                   int32_t target_r1, int32_t target_c1);

/* 表格级撤销 / 重做事务栈（Ctrl+Z / Ctrl+Y / Ctrl+Shift+Z；按 model_id 跟踪，排序后仍准确回退） */
ALG_API void    ALG_CALL algui_list_view_set_undo_enabled(alg_widget widget, int32_t on);
ALG_API int32_t ALG_CALL algui_list_view_undo_enabled(alg_widget widget);
ALG_API int32_t ALG_CALL algui_list_view_undo(alg_widget widget);
ALG_API int32_t ALG_CALL algui_list_view_redo(alg_widget widget);
ALG_API int32_t ALG_CALL algui_list_view_can_undo(alg_widget widget);
ALG_API int32_t ALG_CALL algui_list_view_can_redo(alg_widget widget);
ALG_API void    ALG_CALL algui_list_view_clear_undo(alg_widget widget);

#ifdef __cplusplus
}
#endif

#endif /* ALGUI_OFFICE_H */
