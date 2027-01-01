/* AlGUI 扩展控件 · 布局、分隔板、侧栏和卷帘菜单 */
#ifndef ALGUI_LAYOUT_H
#define ALGUI_LAYOUT_H

#include <algui/algui_scroll.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ALGUI_CLASS_COLUMN       "algui.column"
#define ALGUI_CLASS_ROW          "algui.row"
#define ALGUI_CLASS_GRID         "algui.grid"
#define ALGUI_CLASS_ANCHOR       "algui.anchor"

/* 分隔板由多个面板和相邻面板之间的手柄组成。面板大小按像素指定，容器尺寸变化时按 stretch 权重分摊差额。 */
#define ALGUI_CLASS_SPLITTER     "algui.splitter"

/* 手风琴默认允许多个分组独立展开。启用 single-expand 后同时只展开一个分组。 */
#define ALGUI_CLASS_ACCORDION    "algui.accordion"
#define ALGUI_CLASS_ROLL_MENU    "algui.roll_menu"

/* 方向指面板的排列方向。 */
#define ALGUI_SPLITTER_HORIZONTAL 0   /* 面板左右并排：手柄是竖条、光标 SIZE_WE */
#define ALGUI_SPLITTER_VERTICAL   1   /* 面板上下堆叠：手柄是横条、光标 SIZE_NS */

/* 手柄厚度，默认 4 像素。 */
#define ALGUI_STYLE_SPLITTER_HANDLE_SIZE       "splitter-handle-size"
/* 色：手柄底色（常态） */
#define ALGUI_STYLE_SPLITTER_HANDLE_COLOR      "splitter-handle-color"
/* 色：悬停时的手柄底色 */
#define ALGUI_STYLE_SPLITTER_HOVER_COLOR       "splitter-handle-hover-color"
/* 色：按下时的手柄底色 */
#define ALGUI_STYLE_SPLITTER_PRESSED_COLOR     "splitter-handle-pressed-color"
/* 手柄纹路样式。0 为隐藏，1 为点阵（默认），2 为双线。 */
#define ALGUI_STYLE_SPLITTER_GRIP_STYLE        "splitter-grip-style"
/* 色：手柄纹路颜色 */
#define ALGUI_STYLE_SPLITTER_GRIP_COLOR        "splitter-grip-color"
/* 数：手柄点距（px），默认 3 */
#define ALGUI_STYLE_SPLITTER_GRIP_SIZE         "splitter-grip-size"
/* 数：键盘（方向键）一次移动多少 px，默认 8 */
#define ALGUI_STYLE_SPLITTER_STEP              "splitter-step"
/* 数：双击手柄是否把面板收到 min-size，默认 1 */
#define ALGUI_STYLE_SPLITTER_DBLCLICK_COLLAPSE "splitter-dblclick-collapse"

/* 建一个分隔板容器（`parent` 里、`rect` 上）。面板用 `algui_splitter_add` 追加。 */
ALG_API alg_widget ALG_CALL algui_splitter_create(alg_widget parent, const alg_rect* rect);
/* 依次从左到右或从上到下添加面板。pane 必须是分隔板的子控件。成功返回面板序号，失败返回 -1。 */
ALG_API int32_t ALG_CALL algui_splitter_add(alg_widget widget, alg_widget pane);
/* 面板个数 */
ALG_API int32_t ALG_CALL algui_splitter_count(alg_widget widget);
/* 取第 index 个面板（越界返回 NULL） */
ALG_API alg_widget ALG_CALL algui_splitter_pane(alg_widget widget, int32_t index);
/* 方向：`ALGUI_SPLITTER_HORIZONTAL` / `ALGUI_SPLITTER_VERTICAL`（改了立刻按新方向重排） */
ALG_API int32_t ALG_CALL algui_splitter_set_orientation(alg_widget widget, int32_t orientation);
ALG_API int32_t ALG_CALL algui_splitter_orientation(alg_widget widget);
/* 一次性设所有面板的像素尺寸（`count` 少于面板数时，其余按 `stretch` 分剩余空间）。
 * 尺寸会被 `min` / `max` 夹住；返回实际写入的面板数。 */
ALG_API int32_t ALG_CALL algui_splitter_set_sizes(alg_widget widget, const float* sizes,
                                                  int32_t count);
/* 读回当前像素尺寸：返回写入 `out` 的个数（`cap` 不够就只写前 `cap` 个）。 */
ALG_API int32_t ALG_CALL algui_splitter_get_sizes(alg_widget widget, float* out, int32_t cap);
/* 第 index 个面板的最小尺寸（px，默认 24；设 0 = 不限制下限） */
ALG_API int32_t ALG_CALL algui_splitter_set_min(alg_widget widget, int32_t index, float px);
/* 第 index 个面板的最大尺寸（px，0 = 不限制上限） */
ALG_API int32_t ALG_CALL algui_splitter_set_max(alg_widget widget, int32_t index, float px);
/* 拉伸权重默认为 1。设为 0 时，面板尺寸不随容器尺寸变化。 */
ALG_API int32_t ALG_CALL algui_splitter_set_stretch(alg_widget widget, int32_t index, float factor);
/* 锁定第 handle 条手柄（0..N-2）：锁住之后拖不动（= 固定分隔线），光标也不变 */
ALG_API int32_t ALG_CALL algui_splitter_set_handle_locked(alg_widget widget, int32_t handle,
                                                          int32_t locked);
ALG_API int32_t ALG_CALL algui_splitter_handle_locked(alg_widget widget, int32_t handle);
/* 第 handle 条手柄中心在容器主轴上的像素位置（控件局部坐标） */
ALG_API float   ALG_CALL algui_splitter_handle_pos(alg_widget widget, int32_t handle);
/* 移动手柄到指定像素位置，受两侧面板最小和最大尺寸限制。锁定的手柄无法移动，返回 0。 */
ALG_API int32_t ALG_CALL algui_splitter_set_handle_pos(alg_widget widget, int32_t handle,
                                                       float px);
/* 第 handle 条手柄的控件局部坐标矩形，包含手柄厚度。 */
ALG_API int32_t ALG_CALL algui_splitter_handle_rect(alg_widget widget, int32_t handle,
                                                    alg_rect* out_rect);

/* 手风琴分组。点击标题栏任意位置可切换状态。收起后内容区不占空间，也不响应鼠标。
   上下键移动光标，左右键收起和展开，Home 和 End 定位首末，空格或回车切换状态。 */
/* 分组标题栏行高，默认 30 像素。 */
#define ALGUI_STYLE_ACCORDION_HEADER_H   "accordion-header-height"
/* 数：1 = 侧栏形态（同时只展开一个），0 = 手风琴形态（默认） */
#define ALGUI_STYLE_ACCORDION_SINGLE     "accordion-single-expand"
/* 展开和收起动画时长，默认 220 毫秒，设为 0 时禁用动画。 */
#define ALGUI_STYLE_ACCORDION_ANIM_MS    "accordion-animation-ms"
/* 数：折叠指示器形状。0 = 加减号（默认），1 = 三角（▼ 展开 / ▶ 收起） */
#define ALGUI_STYLE_ACCORDION_INDICATOR  "accordion-indicator"
/* 色：指示器的笔画色（默认 #6E7685） */
#define ALGUI_STYLE_ACCORDION_INDICATOR_COLOR "accordion-indicator-color"
/* 色：分组头底色（常态；悬停/选中走状态档 —— 与其它控件的 `background` 一套规矩） */
#define ALGUI_STYLE_ACCORDION_HEADER_BG  "accordion-header-background"
/* 内容区底色，默认透明。 */
#define ALGUI_STYLE_ACCORDION_CONTENT_BG "accordion-content-background"
/* 色：分组头之间的分隔线（默认透明 = 不画） */
#define ALGUI_STYLE_ACCORDION_LINE_COLOR "accordion-line-color"

/* 建一个手风琴容器（`parent` 里、`rect` 上）。分组用 `algui_accordion_add_group` 追加。 */
ALG_API alg_widget ALG_CALL algui_accordion_create(alg_widget parent, const alg_rect* rect);
/* 追加标题为 title_utf8 的分组。content 必须是手风琴的子控件，传入 0 表示无内容。
   高度取 content 当前高度。高度为 0 时填满剩余空间，并为后续标题栏留出高度。
   成功返回分组下标，参数无效或分组已满时返回 -1。 */
ALG_API int32_t ALG_CALL algui_accordion_add_group(alg_widget widget, const char* title_utf8,
                                                   alg_widget content);
/* 删除第 index 个分组。保留内容控件，停止对它进行布局。 */
ALG_API int32_t ALG_CALL algui_accordion_remove_group(alg_widget widget, int32_t index);
/* 删掉全部分组 */
ALG_API void    ALG_CALL algui_accordion_clear(alg_widget widget);
/* 分组个数 */
ALG_API int32_t ALG_CALL algui_accordion_group_count(alg_widget widget);
/* 改第 index 个分组的标题；返回 1/0 */
ALG_API int32_t ALG_CALL algui_accordion_set_title(alg_widget widget, int32_t index,
                                                   const char* title_utf8);
/* 读第 index 个分组的标题（越界返回 NULL） */
ALG_API const char* ALG_CALL algui_accordion_title(alg_widget widget, int32_t index);
/* 第 index 个分组是否展开（逻辑值：动画途中也按目标值回答） */
ALG_API int32_t ALG_CALL algui_accordion_is_expanded(alg_widget widget, int32_t index);
/* 展开/收起第 index 个分组（带动画；`single-expand=1` 时展开它会自动收起别的） */
ALG_API int32_t ALG_CALL algui_accordion_set_expanded(alg_widget widget, int32_t index,
                                                      int32_t expanded);
/* 全部展开 / 全部收起（`single-expand=1` 时"全部展开"退化成"只展开第一个"） */
ALG_API void    ALG_CALL algui_accordion_expand_all(alg_widget widget);
ALG_API void    ALG_CALL algui_accordion_collapse_all(alg_widget widget);
/* 键盘游标（= 分组下标；-1 = 没有）。它同时是焦点环画在哪一组 */
ALG_API int32_t ALG_CALL algui_accordion_selected(alg_widget widget);
ALG_API int32_t ALG_CALL algui_accordion_set_selected(alg_widget widget, int32_t index);
/* 查询控件局部坐标矩形。group_rect 包含标题及已展开内容，header_rect 仅含标题，content_rect 仅含内容。 */
ALG_API int32_t ALG_CALL algui_accordion_group_rect(alg_widget widget, int32_t index,
                                                    alg_rect* out_rect);
ALG_API int32_t ALG_CALL algui_accordion_header_rect(alg_widget widget, int32_t index,
                                                     alg_rect* out_rect);
ALG_API int32_t ALG_CALL algui_accordion_content_rect(alg_widget widget, int32_t index,
                                                      alg_rect* out_rect);
/* 按控件局部坐标查询分组下标。标题栏及内容区均可命中，未命中返回 -1。 */
ALG_API int32_t ALG_CALL algui_accordion_hit(alg_widget widget, float x, float y);
/* 展开状态变化的回调（`index` = 分组下标，`expanded` = 目标状态 1/0）。改 `selected` 不回调。 */
typedef void (ALG_CALL *algui_accordion_fn)(alg_widget widget, int32_t index, int32_t expanded,
                                            void* user);
ALG_API void ALG_CALL algui_accordion_on_change(alg_widget widget, algui_accordion_fn fn,
                                                void* user);

/* 卷帘导航菜单。分组与菜单项使用递增的正整数 ID。删除选中项或其分组时清空选中状态。
   展开状态变化触发 on_group_change，选中项变化触发 on_item_select。每次点击均触发 on_item_click，程序设置选中项不会触发点击事件。
   普通模式滚动整列。Outlook 模式保留底部折叠分组的标题栏，在展开的分组内独立滚动。
   滚动范围随展开动画更新。键盘导航时自动滚动到目标项。 */
#define ALGUI_ROLL_LAYOUT_NORMAL       0
#define ALGUI_ROLL_LAYOUT_OUTLOOK      1

#define ALGUI_STYLE_ROLL_HEADER_H      "roll-header-height"       /* 分组头高度，默认 36 */
#define ALGUI_STYLE_ROLL_ITEM_H        "roll-item-height"         /* 菜单项高度，默认 32 */
#define ALGUI_STYLE_ROLL_SINGLE_EXPAND "roll-single-expand"       /* 1=单开，0=多开（默认 0） */
#define ALGUI_STYLE_ROLL_LAYOUT_MODE   "roll-layout-mode"         /* 0=普通，1=Outlook（默认 0） */
#define ALGUI_STYLE_ROLL_ANIM_MS       "roll-animation-ms"        /* 动画时长 ms，默认 220 */
#define ALGUI_STYLE_ROLL_HEADER_BG     "roll-header-background"   /* 分组头底色 */
#define ALGUI_STYLE_ROLL_HEADER_HOVER  "roll-header-hover"        /* 分组头悬停底色 */
#define ALGUI_STYLE_ROLL_HEADER_TEXT   "roll-header-text"         /* 分组头文字色 */
#define ALGUI_STYLE_ROLL_ITEM_BG       "roll-item-background"     /* 菜单项底色 */
#define ALGUI_STYLE_ROLL_ITEM_HOVER    "roll-item-hover"          /* 菜单项悬停底色 */
#define ALGUI_STYLE_ROLL_ITEM_SELECTED "roll-item-selected"       /* 菜单项选中底色 */
#define ALGUI_STYLE_ROLL_ITEM_TEXT     "roll-item-text"           /* 菜单项文字色 */
#define ALGUI_STYLE_ROLL_ITEM_SEL_TEXT "roll-item-selected-text"  /* 菜单项选中文字色 */
#define ALGUI_STYLE_ROLL_ACCENT        "roll-accent-color"        /* 选中左指示条与焦点主色 */
#define ALGUI_STYLE_ROLL_INDICATOR     "roll-indicator-color"     /* 分组折叠箭头颜色 */
#define ALGUI_STYLE_ROLL_LINE_COLOR    "roll-line-color"          /* 分组底部分隔线颜色 */
#define ALGUI_STYLE_ROLL_INDENT        "roll-item-indent"         /* 菜单项左缩进，默认 26 */
#define ALGUI_STYLE_ROLL_BADGE_BG      "roll-badge-background"    /* 徽章胶囊底色 */
#define ALGUI_STYLE_ROLL_BADGE_TEXT    "roll-badge-text"          /* 徽章胶囊文字色 */

typedef void (ALG_CALL *algui_roll_group_fn)(alg_widget widget, int32_t group_id,
                                             int32_t expanded, void* user);
typedef void (ALG_CALL *algui_roll_item_fn)(alg_widget widget, int32_t group_id,
                                            int32_t item_id, void* user);

ALG_API alg_widget  ALG_CALL algui_roll_menu_create(alg_widget parent, const alg_rect* rect);
ALG_API void        ALG_CALL algui_roll_menu_set_single_expand(alg_widget widget, int32_t single);
ALG_API int32_t     ALG_CALL algui_roll_menu_single_expand(alg_widget widget);
ALG_API void        ALG_CALL algui_roll_menu_set_layout_mode(alg_widget widget, int32_t mode);
ALG_API int32_t     ALG_CALL algui_roll_menu_layout_mode(alg_widget widget);

/* 分组管理（返回稳定 group_id > 0，失败返回 0） */
ALG_API int32_t     ALG_CALL algui_roll_menu_add_group(alg_widget widget, const char* title_utf8,
                                                       int32_t expanded);
ALG_API int32_t     ALG_CALL algui_roll_menu_insert_group(alg_widget widget, int32_t index,
                                                          const char* title_utf8,
                                                          int32_t expanded);
ALG_API int32_t     ALG_CALL algui_roll_menu_remove_group(alg_widget widget, int32_t group_id);
ALG_API void        ALG_CALL algui_roll_menu_clear(alg_widget widget);
ALG_API int32_t     ALG_CALL algui_roll_menu_group_count(alg_widget widget);
ALG_API int32_t     ALG_CALL algui_roll_menu_group_id_at(alg_widget widget, int32_t index);
ALG_API int32_t     ALG_CALL algui_roll_menu_group_index_of(alg_widget widget, int32_t group_id);
ALG_API int32_t     ALG_CALL algui_roll_menu_set_group_title(alg_widget widget, int32_t group_id,
                                                             const char* title_utf8);
ALG_API const char* ALG_CALL algui_roll_menu_group_title(alg_widget widget, int32_t group_id);
ALG_API int32_t     ALG_CALL algui_roll_menu_set_group_expanded(alg_widget widget, int32_t group_id,
                                                                int32_t expanded);
ALG_API int32_t     ALG_CALL algui_roll_menu_is_group_expanded(alg_widget widget, int32_t group_id);
ALG_API void        ALG_CALL algui_roll_menu_expand_all(alg_widget widget);
ALG_API void        ALG_CALL algui_roll_menu_collapse_all(alg_widget widget);

/* 菜单项管理（返回稳定 item_id > 0，失败返回 0） */
ALG_API int32_t     ALG_CALL algui_roll_menu_add_item(alg_widget widget, int32_t group_id,
                                                      const char* title_utf8);
ALG_API int32_t     ALG_CALL algui_roll_menu_insert_item(alg_widget widget, int32_t group_id,
                                                         int32_t index, const char* title_utf8);
ALG_API int32_t     ALG_CALL algui_roll_menu_remove_item(alg_widget widget, int32_t group_id,
                                                         int32_t item_id);
ALG_API int32_t     ALG_CALL algui_roll_menu_item_count(alg_widget widget, int32_t group_id);
ALG_API int32_t     ALG_CALL algui_roll_menu_item_id_at(alg_widget widget, int32_t group_id,
                                                        int32_t index);
ALG_API int32_t     ALG_CALL algui_roll_menu_item_index_of(alg_widget widget, int32_t group_id,
                                                           int32_t item_id);
ALG_API int32_t     ALG_CALL algui_roll_menu_item_group(alg_widget widget, int32_t item_id);
ALG_API int32_t     ALG_CALL algui_roll_menu_set_item_title(alg_widget widget, int32_t item_id,
                                                            const char* title_utf8);
ALG_API const char* ALG_CALL algui_roll_menu_item_title(alg_widget widget, int32_t item_id);
ALG_API int32_t     ALG_CALL algui_roll_menu_set_item_badge(alg_widget widget, int32_t item_id,
                                                            const char* badge_utf8);
ALG_API const char* ALG_CALL algui_roll_menu_item_badge(alg_widget widget, int32_t item_id);
ALG_API int32_t     ALG_CALL algui_roll_menu_set_item_icon(alg_widget widget, int32_t item_id,
                                                           alg_image icon);

/* 选中项（稳定 ID；程序设选中只在状态变化时发 on_item_select，不发 on_item_click） */
ALG_API int32_t     ALG_CALL algui_roll_menu_selected_group(alg_widget widget);
ALG_API int32_t     ALG_CALL algui_roll_menu_selected_item(alg_widget widget);
ALG_API int32_t     ALG_CALL algui_roll_menu_get_selection(alg_widget widget,
                                                           int32_t* out_group_id,
                                                           int32_t* out_item_id);
ALG_API int32_t     ALG_CALL algui_roll_menu_select_item(alg_widget widget, int32_t group_id,
                                                         int32_t item_id);
ALG_API void        ALG_CALL algui_roll_menu_clear_selection(alg_widget widget);

/* 回调注册 */
ALG_API void        ALG_CALL algui_roll_menu_on_group_change(alg_widget widget,
                                                             algui_roll_group_fn fn, void* user);
ALG_API void        ALG_CALL algui_roll_menu_on_item_select(alg_widget widget,
                                                            algui_roll_item_fn fn, void* user);
ALG_API void        ALG_CALL algui_roll_menu_on_item_click(alg_widget widget,
                                                           algui_roll_item_fn fn, void* user);

/* 滚动与几何查询（控件局部坐标） */
ALG_API float       ALG_CALL algui_roll_menu_scroll(alg_widget widget);
ALG_API void        ALG_CALL algui_roll_menu_set_scroll(alg_widget widget, float offset);
ALG_API float       ALG_CALL algui_roll_menu_max_scroll(alg_widget widget);
ALG_API float       ALG_CALL algui_roll_menu_content_height(alg_widget widget);
ALG_API int32_t     ALG_CALL algui_roll_menu_scroll_to_item(alg_widget widget, int32_t item_id);
ALG_API int32_t     ALG_CALL algui_roll_menu_group_header_rect(alg_widget widget, int32_t group_id,
                                                               alg_rect* out_rect);
ALG_API int32_t     ALG_CALL algui_roll_menu_group_body_rect(alg_widget widget, int32_t group_id,
                                                             alg_rect* out_rect);
ALG_API int32_t     ALG_CALL algui_roll_menu_item_rect(alg_widget widget, int32_t item_id,
                                                       alg_rect* out_rect);
ALG_API int32_t     ALG_CALL algui_roll_menu_focus_row(alg_widget widget, int32_t* out_is_group,
                                                       int32_t* out_group_id,
                                                       int32_t* out_item_id);

/* 容器在绘制时按当前尺寸和布局规则排列子控件。需要在绘制前获取最新坐标时调用 algui_layout_apply。 */
#define ALGUI_STYLE_GAP             "gap"              /* 数：子项间距，默认 8 */
#define ALGUI_STYLE_FILL_PARENT     "fill-parent"      /* 数：非 0 = 自己撑满父控件（四周留 fill-margin） */
#define ALGUI_STYLE_FILL_MARGIN     "fill-margin"      /* 数：撑满时的四周留白，默认 0 */

#define ALGUI_STYLE_GRID_COLUMNS    "grid-columns"     /* 数：网格列数，默认 12 */
#define ALGUI_STYLE_GRID_COL        "grid-col"         /* 数：第几列（0 基），默认 0 */
#define ALGUI_STYLE_GRID_ROW        "grid-row"         /* 数：第几行（0 基），默认 0 */
#define ALGUI_STYLE_GRID_COL_SPAN   "grid-col-span"    /* 数：跨几列，默认 1 */
#define ALGUI_STYLE_GRID_ROW_SPAN   "grid-row-span"    /* 数：跨几行，默认 1 */
#define ALGUI_STYLE_GRID_ROW_HEIGHT "grid-row-height"  /* 数：行高，0 = 由该行最高的孩子决定 */
#define ALGUI_STYLE_GRID_PADDING    "grid-padding"     /* 数：网格内边距，默认 0 */

/* 弹性/盒模型布局属性（Flexbox 语义，作用于 algui.row / column / grid / scroll_view）-- */
#define ALGUI_STYLE_DISPLAY         "display"          /* 串：flex / none（none 跳过排布） */
#define ALGUI_STYLE_PADDING         "padding"          /* 数/串：统一四边内边距（CSS 可展开四值简写） */
#define ALGUI_STYLE_PADDING_TOP     "padding-top"      /* 数/串：上内边距（支持 px / %） */
#define ALGUI_STYLE_PADDING_RIGHT   "padding-right"    /* 数/串：右内边距 */
#define ALGUI_STYLE_PADDING_BOTTOM  "padding-bottom"   /* 数/串：下内边距 */
#define ALGUI_STYLE_PADDING_LEFT    "padding-left"     /* 数/串：左内边距 */
#define ALGUI_STYLE_MARGIN          "margin"           /* 数/串：子项统一四边外边距 */
#define ALGUI_STYLE_MARGIN_TOP      "margin-top"       /* 数/串：子项上外边距 */
#define ALGUI_STYLE_MARGIN_RIGHT    "margin-right"     /* 数/串：子项右外边距 */
#define ALGUI_STYLE_MARGIN_BOTTOM   "margin-bottom"    /* 数/串：子项下外边距 */
#define ALGUI_STYLE_MARGIN_LEFT     "margin-left"      /* 数/串：子项左外边距 */
#define ALGUI_STYLE_ROW_GAP         "row-gap"          /* 数：行间距（缺省回落 gap） */
#define ALGUI_STYLE_COLUMN_GAP      "column-gap"       /* 数：列间距（缺省回落 gap） */
#define ALGUI_STYLE_FLEX_DIRECTION  "flex-direction"   /* 数/串：row / column / row-reverse / column-reverse */
#define ALGUI_STYLE_JUSTIFY_CONTENT "justify-content"  /* 数/串：start / center / end / space-between / space-around / space-evenly */
#define ALGUI_STYLE_ALIGN_ITEMS     "align-items"      /* 数/串：stretch / start / center / end */
#define ALGUI_STYLE_ALIGN_SELF      "align-self"       /* 数/串：auto / stretch / start / center / end */
#define ALGUI_STYLE_FLEX_WRAP       "flex-wrap"        /* 数/串：nowrap(0) / wrap(1) */
#define ALGUI_STYLE_FLEX_GROW       "flex-grow"        /* 数：剩余主轴空间分配权重（默认 0） */
#define ALGUI_STYLE_FLEX_SHRINK     "flex-shrink"      /* 数：溢出时收缩权重（默认 0，兼容既有定宽） */
#define ALGUI_STYLE_FLEX_BASIS      "flex-basis"       /* 数/串：弹性基准尺寸（px / % / auto） */
#define ALGUI_STYLE_FLEX_ORDER      "order"            /* 数：子项排布序号（默认 0，稳定排序） */
#define ALGUI_STYLE_WIDTH           "width"            /* 数/串：显式宽度（px / % / auto） */
#define ALGUI_STYLE_HEIGHT          "height"           /* 数/串：显式高度（px / % / auto） */
#define ALGUI_STYLE_MIN_WIDTH       "min-width"        /* 数/串：最小宽度（px / %） */
#define ALGUI_STYLE_MAX_WIDTH       "max-width"        /* 数/串：最大宽度（px / %） */
#define ALGUI_STYLE_MIN_HEIGHT      "min-height"       /* 数/串：最小高度（px / %） */
#define ALGUI_STYLE_MAX_HEIGHT      "max-height"       /* 数/串：最大高度（px / %） */

/* 锚定容器（algui.anchor）的子项定位属性。 */
#define ALGUI_STYLE_LEFT            "left"             /* 数/串：距父内容区左缘偏移（px / % / auto） */
#define ALGUI_STYLE_TOP             "top"              /* 数/串：距父内容区顶缘偏移（px / % / auto） */
#define ALGUI_STYLE_RIGHT           "right"            /* 数/串：距父内容区右缘偏移（px / % / auto） */
#define ALGUI_STYLE_BOTTOM          "bottom"           /* 数/串：距父内容区底缘偏移（px / % / auto） */
#define ALGUI_STYLE_ANCHOR_X        "anchor-x"         /* 数/串：水平枢轴 0..1 或 0%..100%（0.5/50% = 居中） */
#define ALGUI_STYLE_ANCHOR_Y        "anchor-y"         /* 数/串：垂直枢轴 0..1 或 0%..100%（0.5/50% = 居中） */

typedef enum algui_flex_direction {
    ALGUI_FLEX_ROW            = 0,
    ALGUI_FLEX_COLUMN         = 1,
    ALGUI_FLEX_ROW_REVERSE    = 2,
    ALGUI_FLEX_COLUMN_REVERSE = 3
} algui_flex_direction;

typedef enum algui_justify_content {
    ALGUI_JUSTIFY_START         = 0,
    ALGUI_JUSTIFY_CENTER        = 1,
    ALGUI_JUSTIFY_END           = 2,
    ALGUI_JUSTIFY_SPACE_BETWEEN = 3,
    ALGUI_JUSTIFY_SPACE_AROUND  = 4,
    ALGUI_JUSTIFY_SPACE_EVENLY  = 5
} algui_justify_content;

typedef enum algui_align_items {
    ALGUI_ALIGN_AUTO    = -1,
    ALGUI_ALIGN_STRETCH = 0,
    ALGUI_ALIGN_START   = 1,
    ALGUI_ALIGN_CENTER  = 2,
    ALGUI_ALIGN_END     = 3
} algui_align_items;

typedef enum algui_flex_wrap {
    ALGUI_WRAP_NONE = 0,
    ALGUI_WRAP_WRAP = 1
} algui_flex_wrap;

/* 立刻结算一次布局（绘制与窗口 Resize 时也会自动结算；自顶向下递归全树） */
ALG_API void ALG_CALL algui_layout_apply(alg_widget widget);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ALGUI_LAYOUT_H */
