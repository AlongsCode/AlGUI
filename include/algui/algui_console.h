/* AlGUI 扩展控件 · 控制台与输出面板 */
#ifndef ALGUI_CONSOLE_H
#define ALGUI_CONSOLE_H

#include <algui/algui_scroll.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 控制台（algui.console）支持滚动日志、行选择、复制和可选输入行。
   algui_console_add 每次追加一行。时间戳由调用方提供，文字颜色由 console-color-* 按级别设置。
   超过行数上限时丢弃最早的条目。可配置是否自动滚动到底部。 */
#define ALGUI_CLASS_CONSOLE "algui.console"

/* 级别：只影响正文的文字色（时间戳保持 `console-time-color`） */
#define ALG_CONSOLE_NORMAL 0   /* 常态（用控件的 `text-color`） */
#define ALG_CONSOLE_INFO   1
#define ALG_CONSOLE_WARN   2
#define ALG_CONSOLE_ERROR  3

/* 追加一行，返回从 0 开始的逻辑行号，失败返回 -1。无效级别按 ALG_CONSOLE_NORMAL 处理。
   time_utf8 为 NULL 时不显示时间戳，text_utf8 为 NULL 时追加空行。超长文本按字符簇边界截断。 */
ALG_API int32_t ALG_CALL algui_console_add(alg_widget widget, int32_t level,
                                           const char* time_utf8, const char* text_utf8);
/* 清空（`trimmed` 一并归零 = 回到刚建好的状态） */
ALG_API void    ALG_CALL algui_console_clear(alg_widget widget);
/* 当前行数（不含已经丢掉的旧行） */
ALG_API int32_t ALG_CALL algui_console_line_count(alg_widget widget);
/* 累计已经丢掉的行数（`console-max-lines` 超限时丢最旧的） */
ALG_API int32_t ALG_CALL algui_console_trimmed(alg_widget widget);

/* 取某一行的正文 / 时间戳：缓冲不够时返回所需长度且不写半截（本仓 `cell_text` 惯例）；
   索引越界返回 -1。 */
ALG_API int32_t ALG_CALL algui_console_line_text(alg_widget widget, int32_t index, char* buf,
                                                 int32_t cap);
ALG_API int32_t ALG_CALL algui_console_line_time(alg_widget widget, int32_t index, char* buf,
                                                 int32_t cap);
/* 整块导出（每行 `时间戳 + 空格 + 正文`、行间 `\n`）——给"另存日志"用。语义同上。 */
ALG_API int32_t ALG_CALL algui_console_text(alg_widget widget, char* buf, int32_t cap);

/* 行的窗口坐标矩形。滚出视口的行仍可查询。行号越界返回 0。 */
ALG_API int32_t ALG_CALL algui_console_line_rect(alg_widget widget, int32_t index,
                                                 alg_rect* out_rect);
/* 命中：窗口坐标 → 行号（-1 = 没落在任何一行上） */
ALG_API int32_t ALG_CALL algui_console_line_at(alg_widget widget, float x, float y);
/* 首个可见行的行号和可见行数。 */
ALG_API int32_t ALG_CALL algui_console_visible_first(alg_widget widget);
ALG_API int32_t ALG_CALL algui_console_visible_count(alg_widget widget);

/* 滚动位置（像素，与 `algui_list_view_scroll` 同一套约定） */
ALG_API float   ALG_CALL algui_console_scroll(alg_widget widget);
ALG_API void    ALG_CALL algui_console_set_scroll(alg_widget widget, float offset);
/* 跳到最新（并把"粘底"复位成贴底） */
ALG_API void    ALG_CALL algui_console_scroll_to_bottom(alg_widget widget);
/* 是否贴底（给"跳到最新"按钮判显隐） */
ALG_API int32_t ALG_CALL algui_console_at_bottom(alg_widget widget);

/* 选中（v1 = 整行级）：-1 = 没选中。`select_all` 全选；`copy` 把选中的行
   （`时间戳 + 空格 + 正文`、行间 `\n`）写进系统剪贴板，返回复制的行数。 */
ALG_API int32_t ALG_CALL algui_console_selected(alg_widget widget);
/* 返回选中的显示行闭区间。没有选中行时，lo 和 hi 均为 -1。 */
ALG_API void    ALG_CALL algui_console_selection(alg_widget widget, int32_t* lo, int32_t* hi);
ALG_API void    ALG_CALL algui_console_set_selected(alg_widget widget, int32_t index);
ALG_API void    ALG_CALL algui_console_select_all(alg_widget widget);
ALG_API int32_t ALG_CALL algui_console_copy(alg_widget widget);

/* console-input 为 1 时返回内嵌编辑框的句柄，否则返回 0。 */
ALG_API alg_widget ALG_CALL algui_console_input(alg_widget widget);
/* 提交输入行，清空输入框并触发 on_submit。未启用输入行或文本为空时返回 0。 */
ALG_API int32_t ALG_CALL algui_console_submit(alg_widget widget);

/* 回车提交时调用。text_utf8 仅在回调期间有效。应用可自行追加一行回显输入。 */
typedef void (ALG_CALL *algui_console_submit_fn)(alg_widget widget, const char* text_utf8,
                                                 void* user);
ALG_API void    ALG_CALL algui_console_on_submit(alg_widget widget, algui_console_submit_fn fn,
                                                 void* user);
/* 某一行被双击 / 回车激活（`index` = 行号） */
typedef void (ALG_CALL *algui_console_activate_fn)(alg_widget widget, int32_t index, void* user);
ALG_API void    ALG_CALL algui_console_on_activate(alg_widget widget,
                                                   algui_console_activate_fn fn, void* user);
/* 右键回调提供控件句柄与窗口坐标（鼠标位置），应用可调用 algui_menu_popup 显示菜单。
   右键不改变选区，也不触发激活；没挂钩子时返回 0 让窗口级右键接手。 */
typedef int32_t (ALG_CALL *algui_console_context_menu_fn)(alg_widget widget, float x, float y,
                                                          void* user);
ALG_API void    ALG_CALL algui_console_on_context_menu(alg_widget widget,
                                                       algui_console_context_menu_fn fn, void* user);
/* 仅当是否滚动到底部的状态发生变化时调用。 */
typedef void (ALG_CALL *algui_console_stick_fn)(alg_widget widget, int32_t at_bottom, void* user);
ALG_API void    ALG_CALL algui_console_on_stick_change(alg_widget widget,
                                                       algui_console_stick_fn fn, void* user);

/* 控制台样式属性使用 console- 前缀。另支持 scroll-*、font-* 等通用属性。 */
#define ALGUI_STYLE_CONSOLE_BG         "console-bg"           /* 色：日志区底色，默认 #1E1E1E */
#define ALGUI_STYLE_CONSOLE_ROW_H      "console-row-height"   /* 数：固定行高；0 = 按字体自动量（默认 0） */
#define ALGUI_STYLE_CONSOLE_ROW_PAD    "console-row-pad"      /* 数：行内上下留白，默认 2 */
#define ALGUI_STYLE_CONSOLE_PAD_X      "console-pad-x"        /* 数：行内左右留白，默认 6 */
#define ALGUI_STYLE_CONSOLE_MAX_LINES  "console-max-lines"    /* 数：最多留几行，超了丢最旧的，默认 2000 */
#define ALGUI_STYLE_CONSOLE_AUTOSCROLL "console-autoscroll"   /* 数：1 = 贴底时自动跟（默认 1） */
#define ALGUI_STYLE_CONSOLE_STICK_EPS  "console-stick-epsilon" /* 数：贴底判定阈值 px，默认 2 */
#define ALGUI_STYLE_CONSOLE_WRAP       "console-word-wrap"    /* 数：1 = 长行折行（默认 1）；0 = 裁掉 */
#define ALGUI_STYLE_CONSOLE_GUTTER_W   "console-gutter-width" /* 数：时间戳列宽，默认 76；0 = 紧排不列对齐 */
#define ALGUI_STYLE_CONSOLE_TIME_FG    "console-time-color"   /* 色：时间戳文字色，默认暗灰 */
#define ALGUI_STYLE_CONSOLE_INFO_FG    "console-color-info"   /* 色：INFO 正文色 */
#define ALGUI_STYLE_CONSOLE_WARN_FG    "console-color-warn"   /* 色：WARN 正文色 */
#define ALGUI_STYLE_CONSOLE_ERROR_FG   "console-color-error"  /* 色：ERROR 正文色 */
#define ALGUI_STYLE_CONSOLE_SELECT_BG  "console-select-color" /* 色：选中行底色 */
#define ALGUI_STYLE_CONSOLE_HOVER_BG   "console-hover-color"  /* 色：悬停行底色（a=0 = 不画） */
#define ALGUI_STYLE_CONSOLE_INPUT      "console-input"        /* 数：1 = 开内嵌输入行（默认 0） */
#define ALGUI_STYLE_CONSOLE_INPUT_H    "console-input-height" /* 数：输入行高，默认 28（0 = 等同关掉） */
#define ALGUI_STYLE_CONSOLE_INPUT_LINE "console-input-line"   /* 色：输入行上方那条分隔线 */
#define ALGUI_STYLE_CONSOLE_PAGE_OVERLAP "console-page-overlap" /* PageUp 和 PageDown 翻页时的重叠行数，默认 1。 */

/* console-mode 为 1 时按气泡显示，为 0 时显示标准日志。 */
#define ALGUI_STYLE_CONSOLE_MODE          "console-mode"           /* 数：0 = 日志（默认）/ 1 = 气泡 */
#define ALGUI_STYLE_CONSOLE_BUBBLE_PAD    "console-bubble-pad"     /* 数：气泡内边距（默认 10） */
#define ALGUI_STYLE_CONSOLE_BUBBLE_MAX_W  "console-bubble-max-w"   /* 数：气泡最大宽（0 = 取可用宽 × 3/4） */
#define ALGUI_STYLE_CONSOLE_BUBBLE_RADIUS "console-bubble-radius"  /* 数：气泡圆角半径（默认 8） */
#define ALGUI_STYLE_CONSOLE_BUBBLE_L_BG   "console-bubble-left-bg"  /* 色：左（对端）气泡底（默认 #2A3038） */
#define ALGUI_STYLE_CONSOLE_BUBBLE_L_FG   "console-bubble-left-fg"  /* 色：左气泡正文（默认 #E6E9EF） */
#define ALGUI_STYLE_CONSOLE_BUBBLE_R_BG   "console-bubble-right-bg" /* 色：右（自己）气泡底（默认 #2E6E4E） */
#define ALGUI_STYLE_CONSOLE_BUBBLE_R_FG   "console-bubble-right-fg" /* 色：右气泡正文（默认 #FFFFFF） */
#define ALGUI_STYLE_CONSOLE_MSG_NAME_FG   "console-msg-name-fg"     /* 色：发送者/时间那行小字（默认 #8A93A3） */
#define ALGUI_STYLE_CONSOLE_MSG_NAME_H    "console-msg-name-h"      /* 数：发送者行高（默认 18；0 = 不画名字与时间） */
#define ALGUI_STYLE_CONSOLE_MSG_GAP       "console-msg-gap"         /* 数：消息间距（默认 8） */
#define ALGUI_STYLE_CONSOLE_MSG_SIDE_PAD  "console-msg-side-pad"    /* 数：气泡离行左右缘的留白（默认 12） */

/* 消息的侧别（`algui_console_add_ex` 的 `side`） */
#define ALG_CONSOLE_SIDE_LEFT   0   /* 对端（左对齐气泡） */
#define ALG_CONSOLE_SIDE_RIGHT  1   /* 自己（右对齐气泡） */

/* 日期分隔条 */
#define ALGUI_STYLE_CONSOLE_SEP_PAD  "console-separator-pad"  /* 数：上下留白，默认 6（高 = 单行高 + 2×它） */
#define ALGUI_STYLE_CONSOLE_SEP_FG   "console-separator-fg"   /* 色：居中标签色（默认 #6B7280） */

/* 悬停复制按钮默认关闭。启用后只在指针所在的条目内显示并响应点击。 */
#define ALGUI_STYLE_CONSOLE_COPY_BTN  "console-copy-btn"    /* 数：1 = 开悬停复制小片（默认 0） */
#define ALGUI_STYLE_CONSOLE_COPY_W    "console-copy-w"      /* 数：小片宽，默认 42 */
#define ALGUI_STYLE_CONSOLE_COPY_H    "console-copy-h"      /* 数：小片高，默认 18 */
#define ALGUI_STYLE_CONSOLE_COPY_R    "console-copy-radius" /* 数：小片圆角，默认 4 */
#define ALGUI_STYLE_CONSOLE_COPY_BG   "console-copy-bg"     /* 色：小片底（默认 #3A4150） */
#define ALGUI_STYLE_CONSOLE_COPY_FG   "console-copy-fg"     /* 色：小片文字「复制」（默认 #E6E9EF） */
#define ALGUI_STYLE_CONSOLE_COPY_M    "console-copy-margin" /* 数：离条目边的留白，默认 6 */

/* 追加一条带侧别与发送者的消息（气泡形态用；日志形态也允许调，只是名字不画）。
 * `side` = `ALG_CONSOLE_SIDE_*`；`sender_utf8`/`time_utf8` 可为 NULL。
 * 返回：新行号（>= 0）；-1 = 不是控制台 / 参数非法（`text_utf8` 为 NULL）。 */
ALG_API int32_t ALG_CALL algui_console_add_ex(alg_widget widget, int32_t side,
                                              const char* sender_utf8, const char* time_utf8,
                                              const char* text_utf8);
/* 该行的侧别；索引非法（< 0 / >= 行数）返回 -1。日志形态的行恒为 `ALG_CONSOLE_SIDE_LEFT`。 */
ALG_API int32_t ALG_CALL algui_console_line_side(alg_widget widget, int32_t index);
/* 读取该行的发送者名称并返回字节数。buf 为 NULL 时只查询长度。
   名称为空、索引无效或 cap 不足时返回 0，不写入缓冲区。 */
ALG_API int32_t ALG_CALL algui_console_line_sender(alg_widget widget, int32_t index, char* buf,
                                                   int32_t cap);
/* 查询气泡矩形，采用窗口坐标。成功返回 1。控件类型或索引无效、非气泡模式或分隔条均返回 0。 */
ALG_API int32_t ALG_CALL algui_console_msg_rect(alg_widget widget, int32_t index,
                                                alg_rect* out_rect);
/* 追加一条日期分隔条（第三种行形态：整行居中标签、无气泡/无名字/无时间）。
 * 与 `console-mode` 正交：日志形态与气泡形态都能用。
 * 返回：新行号（>= 0）；-1 = 不是控制台 / `text_utf8` 为 NULL。 */
ALG_API int32_t ALG_CALL algui_console_add_separator(alg_widget widget, const char* text_utf8);
/* 查询条目上复制按钮的预定矩形，采用窗口坐标，与当前悬停状态无关。
   成功返回 1。功能关闭、索引越界或条目为分隔条时返回 0。 */
ALG_API int32_t ALG_CALL algui_console_copy_rect(alg_widget widget, int32_t index,
                                                 alg_rect* out_rect);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ALGUI_CONSOLE_H */
