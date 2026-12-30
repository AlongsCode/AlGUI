/* AlGUI 扩展控件 · 结构化代码编辑器 */
#ifndef ALGUI_CODE_EDITOR_H
#define ALGUI_CODE_EDITOR_H

#include <algui/algui_scroll.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 结构化代码编辑器
   行、列和流程块返回追加后的零基编号，失败返回 -1。单元格为单行 UTF-8 文本；
   width 是宽度权重，背景 alpha=0 透出行底色。*/
#define ALGUI_CLASS_CODE_EDITOR "algui.code_editor"
#define ALGUI_CODE_KEYWORD_COLOR "code-keyword-color"
#define ALGUI_CODE_TYPE_COLOR "code-type-color"
#define ALGUI_CODE_VARIABLE_COLOR "code-variable-color"
#define ALGUI_CODE_GLOBAL_COLOR "code-global-color"
#define ALGUI_CODE_MEMBER_COLOR "code-member-color"
#define ALGUI_CODE_PARAMETER_COLOR "code-parameter-color"
#define ALGUI_CODE_INACTIVE_COLOR "code-inactive-color"
#define ALGUI_CODE_MACRO_COLOR "code-macro-color"
/* 参数展开样式：0 = 经典简单展开（原版缩进树行，默认），1 = 智能参数表格展开 */
#define ALGUI_CODE_PARAM_EXPAND_STYLE "code-param-expand-style"
/* 悬停触发停顿毫秒数：默认 700ms，范围 [50, 5000] */
#define ALGUI_CODE_HOVER_DWELL_MS "code-hover-dwell-ms"
/* ALG_STYLE_BACKGROUND_IMAGE 固定在代码视口。图片不透明度 0～100，模式 0 铺满裁切、
 * 1 完整显示、2 拉伸、3 原尺寸居中。调用方持有图片句柄。 */
#define ALGUI_CODE_IMAGE_OPACITY "code-image-opacity"
#define ALGUI_CODE_IMAGE_MODE "code-image-mode"
#define ALGUI_CODE_CONSTANT_COLOR "code-constant-color"
#define ALGUI_CODE_FUNCTION_COLOR "code-function-color"
#define ALGUI_CODE_STRING_COLOR "code-string-color"
#define ALGUI_CODE_NUMBER_COLOR "code-number-color"
#define ALGUI_CODE_COMMENT_COLOR "code-comment-color"
/* Per-editor .ecore block grammar. Register bare directive names without the dot.
   IF accepts an optional fallback; SWITCH requires a repeatable branch word and
   accepts an optional fallback; LOOP uses a visible closing statement. Pass NULL
   for unused words. Names must be unique across the grammar. Returns 1 on success. */
enum { ALGUI_CODE_BLOCK_IF = 1, ALGUI_CODE_BLOCK_LOOP, ALGUI_CODE_BLOCK_SWITCH };
ALG_API int32_t ALG_CALL algui_code_editor_register_block(alg_widget editor, int32_t kind,
    const char* start, const char* end, const char* branch, const char* fallback);
/* Block user edits, including history, parameter cells and editing actions.
   Navigation, selection, copy, folds, bookmarks and breakpoints stay available.
   The host may still load a document with algui_code_editor_load_source. */
ALG_API void ALG_CALL algui_code_editor_set_readonly(alg_widget editor, int32_t readonly);
ALG_API int32_t ALG_CALL algui_code_editor_readonly(alg_widget editor);
/* Ctrl+L 或 Enter 新增声明行时，0 表示留空（默认），1 表示填入默认名称和整数类型。 */
ALG_API void    ALG_CALL algui_code_editor_set_decl_insert_defaults(alg_widget widget, int32_t enable);
ALG_API int32_t ALG_CALL algui_code_editor_decl_insert_defaults(alg_widget widget);
/* Replace the document with UTF-8 .ecore source. Returns 1 on success.
   Invalid structure leaves the existing document intact and reports a one-based line. */
ALG_API int32_t ALG_CALL algui_code_editor_load_source(alg_widget editor, const char* utf8,
    int32_t* error_line);
/* Replace the document with UTF-8 .ecore source while preserving and recording an undo step.
   Returns 1 on success. Invalid structure leaves the existing document intact. */
ALG_API int32_t ALG_CALL algui_code_editor_replace_source_undoable(alg_widget editor, const char* utf8,
    int32_t* error_line);
/* Commit inline text on Enter before exporting. Returns required UTF-8 bytes including NUL;
   pass NULL or an undersized buffer to query the size. Returns 0 for a non-source document. */
ALG_API size_t ALG_CALL algui_code_editor_export_source(alg_widget editor, char* buffer, size_t capacity);
/* A source-mode inline edit publishes UTF-8 drafts as the user types. Esc publishes
   the committed document again. A rejected commit publishes the draft and its one-based
   error line so the host can keep it for correction. The string is valid during the call.
   Programmatic document loads are silent. */
typedef void (ALG_CALL *algui_code_editor_source_preview_fn)(alg_widget editor,
    const char* utf8, int32_t error_line, void* user);
ALG_API void ALG_CALL algui_code_editor_on_source_preview(alg_widget editor,
    algui_code_editor_source_preview_fn fn, void* user);
ALG_API int32_t ALG_CALL algui_code_editor_add_row(alg_widget editor);
/* 手工模式：追加 rows × columns 的等宽单元格组，返回首行（失败 -1）。
   每组最多 1048576 格。初始为空、可编辑；组内列数固定。
   以下接口使用编辑器绝对行号、组内零基列号。设置操作成功返回 1，失败返回 0。 */
ALG_API int32_t ALG_CALL algui_code_editor_add_cell_group(alg_widget editor, int32_t rows, int32_t columns);
/* 设置整组指定列的宽度权重。group_row 可指向组内任一行；权重范围 (0, 1000000]。 */
ALG_API int32_t ALG_CALL algui_code_editor_set_group_column_weight(alg_widget editor, int32_t group_row,
    int32_t column, float weight);
/* 合并同组矩形内两个或更多单元格。区域须无重叠，且不能覆盖正在输入的非锚点格。
   自绘、点击和编辑使用左上格及合并矩形；其余格的内容和样式保留。 */
ALG_API int32_t ALG_CALL algui_code_editor_merge_cells(alg_widget editor, int32_t row, int32_t column,
    int32_t rows, int32_t columns);
/* 指向合并区域内任一格即可拆分。 */
ALG_API int32_t ALG_CALL algui_code_editor_unmerge_cells(alg_widget editor, int32_t row, int32_t column);
/* 手工模式：设置单行文本与可编辑性，清除原字符着色区间。可设置被合并覆盖的原始格。 */
ALG_API int32_t ALG_CALL algui_code_editor_set_cell(alg_widget editor, int32_t row, int32_t column,
    const char* text_utf8, int32_t editable);
ALG_API int32_t ALG_CALL algui_code_editor_add_cell(alg_widget editor, int32_t row,
    const char* text_utf8, float width, alg_color background, int32_t editable);
/* 返回值由控件持有，修改该格或继续追加内容前使用。 */
ALG_API const char* ALG_CALL algui_code_editor_cell_text(alg_widget editor, int32_t row, int32_t column);
ALG_API void ALG_CALL algui_code_editor_set_cell_background(alg_widget editor, int32_t row,
    int32_t column, alg_color background);
#define ALGUI_CODE_WORDS_GLOBALS 2
#define ALGUI_CODE_WORDS_MACROS  3
/* 复制 UTF-8 词表。functions 为 0 设置关键字，1 设置函数名，
 * ALGUI_CODE_WORDS_GLOBALS 设置其他代码页声明的全局变量，
 * ALGUI_CODE_WORDS_MACROS 设置当前已定义的条件编译宏（ASCII 忽略大小写）。 */
ALG_API void ALG_CALL algui_code_editor_set_words(alg_widget editor, int32_t functions,
    const char* const* words, int32_t count);
/* 设置 Enter 提交时生成条件结构的两个命令名。NULL 或空串禁用对应命令。
   只对首列未绑定流程的语句生效。 */
ALG_API void ALG_CALL algui_code_editor_set_condition_words(alg_widget editor,
    const char* if_true_utf8, const char* if_else_utf8);
/* 后加的颜色覆盖先前颜色。范围使用 UTF-8 字节偏移，在字素边界上取整。 */
ALG_API void ALG_CALL algui_code_editor_color_span(alg_widget editor, int32_t row,
    int32_t column, int32_t start_byte, int32_t end_byte, alg_color color);
/* brackets 非 0 设置括号调色板，否则设置流程线调色板。按嵌套深度循环。 */
ALG_API void ALG_CALL algui_code_editor_set_palette(alg_widget editor, int32_t brackets,
    const alg_color* colors, int32_t count);
/* 紧凑排版保留按字体和内容扩展的列宽，行距仍由 code-statement-lead 控制。 */
#define ALGUI_STYLE_CODE_COMPACT "code-compact"
#define ALGUI_CODE_HEADER_COLOR "code-header-color"
#define ALGUI_CODE_HEADER_TEXT_COLOR "code-header-text-color"
#define ALGUI_CODE_RULE_COLOR "code-rule-color"
#define ALGUI_CODE_GUTTER_COLOR "code-gutter-color"
#define ALGUI_CODE_LINE_NUMBER_COLOR "code-line-number-color"
#define ALGUI_STYLE_CODE_SHOW_GRID "code-show-grid"
#define ALGUI_STYLE_CODE_SHOW_LINE_NUMBERS "code-show-line-numbers"
#define ALGUI_STYLE_CODE_SHOW_FOLDS "code-show-folds"
#define ALGUI_STYLE_CODE_SHOW_GUTTER_MARKS "code-show-gutter-marks"
#define ALGUI_CODE_SELECTION_COLOR "code-selection-color"
#define ALGUI_CODE_ACTIVE_ROW_COLOR "code-active-row-color"
#define ALGUI_CODE_ACTIVE_ROW_BORDER_COLOR "code-active-row-border-color"
enum {
    ALGUI_CODE_ROW_BREAKPOINT = 1 << 0,
    ALGUI_CODE_ROW_EXEC       = 1 << 1,
    ALGUI_CODE_ROW_BOOKMARK   = 1 << 2,
    ALGUI_CODE_ROW_ERROR      = 1 << 3,
    ALGUI_CODE_ROW_WARNING    = 1 << 4,
    ALGUI_CODE_ROW_INACTIVE   = 1 << 5  /* 淡化正文，保留编辑、选择及调试标记 */
};
enum {
    ALGUI_CODE_GUTTER_MARKS    = 0,
    ALGUI_CODE_GUTTER_LINE_NUM = 1,
    ALGUI_CODE_GUTTER_FOLD     = 2
};
/* 从 first 行到 last 行画流程线。折叠由调用方控制，流程线本身只绘制。 */
ALG_API int32_t ALG_CALL algui_code_editor_add_flow(alg_widget editor, int32_t first,
    int32_t last, int32_t depth, int32_t dashed);
/* 设置首个单元格的语句缩进，level 为缩进级数。 */
ALG_API void ALG_CALL algui_code_editor_set_row_indent(alg_widget editor, int32_t row, int32_t level);
/* 循环尾沿左轨道回到开头，箭头指向首行。 */
ALG_API int32_t ALG_CALL algui_code_editor_add_loop(alg_widget editor, int32_t first,
    int32_t last, int32_t depth, int32_t dashed);
/* otherwise 为假分支第一条语句，无需单独创建否则行；真分支尾 true_last 用虚线接到 continuation。
   last 是条件块末行，continuation 是块后第一条语句，-1 表示落到文档末尾。 */
ALG_API int32_t ALG_CALL algui_code_editor_add_if_else(alg_widget editor, int32_t first,
    int32_t true_last, int32_t otherwise, int32_t last, int32_t continuation, int32_t depth);
#define ALGUI_CODE_ARRIVAL_AUTO 0
#define ALGUI_CODE_ARRIVAL_TEXT 1
#define ALGUI_CODE_ARRIVAL_TOP 2
/* 指定流程出口锚到语句或行顶，并设入口及出口相对锚点的像素偏移。
   如果/否则的出口指条件块之后的接续点。 */
ALG_API void ALG_CALL algui_code_editor_set_flow_attachment(alg_widget editor, int32_t flow,
    int32_t arrival, float start_y_offset, float end_y_offset);
/* 收起或恢复假分支的可见语句。 */
ALG_API void ALG_CALL algui_code_editor_set_else_folded(alg_widget editor, int32_t flow, int32_t folded);
ALG_API void ALG_CALL algui_code_editor_set_folded(alg_widget editor, int32_t flow, int32_t folded);
typedef void (ALG_CALL *algui_code_editor_change_fn)(alg_widget editor, int32_t row,
    int32_t column, const char* text_utf8, void* user);
ALG_API void ALG_CALL algui_code_editor_on_change(alg_widget editor, algui_code_editor_change_fn fn, void* user);
/* 自绘返回非零替换可见单元格的默认绘制。bounds 和 Canvas 仅在回调期间有效。 */
typedef int32_t (ALG_CALL *algui_code_editor_draw_fn)(alg_widget editor, alg_canvas* canvas,
    int32_t row, int32_t column, const alg_rect* bounds, void* user);
ALG_API void ALG_CALL algui_code_editor_on_draw(alg_widget editor, algui_code_editor_draw_fn fn, void* user);
typedef int32_t (ALG_CALL *algui_code_editor_gutter_fn)(alg_widget editor, int32_t row, int32_t zone, void* user);
typedef int32_t (ALG_CALL *algui_code_editor_key_fn)(alg_widget editor, int32_t key, int32_t shift,
    int32_t ctrl, int32_t alt, void* user);
typedef int32_t (ALG_CALL *algui_code_editor_key_code_fn)(alg_widget editor, int32_t key,
    int32_t key_code, int32_t shift, int32_t ctrl, int32_t alt, void* user);
typedef void (ALG_CALL *algui_code_editor_caret_fn)(alg_widget editor, int32_t row,
    int32_t column, int32_t caret_byte, const char* text_utf8, void* user);
/* 单元格提交前改写钩子（用于失焦/点击别处/Tab/方向键提交时的精准匹配自动展开）。
   返回非 0 表示已向 out_buf 写入新的 UTF-8 提交文本；返回 0 保持原文本不变。 */
typedef int32_t (ALG_CALL *algui_code_editor_before_commit_fn)(alg_widget editor, int32_t row,
    int32_t column, const char* text_utf8, int32_t caret_byte,
    char* out_buf, int32_t out_cap, void* user);
/* 单元格即将进入编辑态前的宿主拦截回调（trigger: 0=单击/Tab聚焦, 1=双击, 2=键盘Enter）。
   返回非 0 表示宿主已接管（例如保持选中或弹出多行常量编辑器），不再打开默认单行输入框。 */
typedef int32_t (ALG_CALL *algui_code_editor_cell_activate_fn)(alg_widget editor, int32_t row,
    int32_t column, int32_t trigger, void* user);
typedef enum algui_code_decl_kind {
    ALGUI_CODE_DECL_NONE = 0,
    ALGUI_CODE_DECL_ASSEMBLY,
    ALGUI_CODE_DECL_CLASS,
    ALGUI_CODE_DECL_ASSEMBLY_VAR,
    ALGUI_CODE_DECL_SUB,
    ALGUI_CODE_DECL_PARAM,
    ALGUI_CODE_DECL_LOCAL,
    ALGUI_CODE_DECL_GLOBAL,
    ALGUI_CODE_DECL_DATA_TYPE,
    ALGUI_CODE_DECL_MEMBER,
    ALGUI_CODE_DECL_DLL_CMD,
    ALGUI_CODE_DECL_DLL_LIB,
    ALGUI_CODE_DECL_DLL_API,
    ALGUI_CODE_DECL_DLL_PARAM,
    ALGUI_CODE_DECL_CONSTANT,
    ALGUI_CODE_DECL_RESOURCE,
    ALGUI_CODE_DECL_ATTRIBUTE
} algui_code_decl_kind;
ALG_API int32_t ALG_CALL algui_code_editor_row_count(alg_widget editor);
/* 按索引枚举逻辑行范围。first 是块头，last 包含末行，otherwise 是假分支首行或 -1。
   索引从 0 开始，越界返回 0，折叠不改变行号。 */
ALG_API int32_t ALG_CALL algui_code_editor_flow_range(alg_widget editor, int32_t index,
    int32_t* first, int32_t* otherwise, int32_t* last);
ALG_API int32_t ALG_CALL algui_code_editor_row_decl_kind(alg_widget editor, int32_t row);
ALG_API int32_t ALG_CALL algui_code_editor_active_cell(alg_widget editor, int32_t* out_row, int32_t* out_col);
ALG_API int32_t ALG_CALL algui_code_editor_focus_cell(alg_widget editor, int32_t row,
    int32_t column, int32_t start_edit);
ALG_API int32_t ALG_CALL algui_code_editor_caret_rect(alg_widget editor, alg_rect* out_rect);
ALG_API int32_t ALG_CALL algui_code_editor_active_caret_byte(alg_widget editor);
ALG_API const char* ALG_CALL algui_code_editor_active_text(alg_widget editor);
ALG_API int32_t ALG_CALL algui_code_editor_set_active_text(alg_widget editor, const char* text_utf8);
ALG_API int32_t ALG_CALL algui_code_editor_set_active_text_ex(alg_widget editor, const char* text_utf8,
    int32_t caret_byte);
ALG_API void ALG_CALL algui_code_editor_set_row_flags(alg_widget editor, int32_t row, uint32_t flags);
ALG_API uint32_t ALG_CALL algui_code_editor_row_flags(alg_widget editor, int32_t row);
ALG_API void     ALG_CALL algui_code_editor_set_diag_focus(alg_widget editor, int32_t row);
ALG_API int32_t ALG_CALL algui_code_editor_toggle_fold(alg_widget editor, int32_t row);
ALG_API void ALG_CALL algui_code_editor_fold_all(alg_widget editor, int32_t folded);
ALG_API void ALG_CALL algui_code_editor_scroll_to_row(alg_widget editor, int32_t row);
/* 当前行选区、格内文字选区和两层撤消栈的可用状态。查询不会提交编辑。 */
enum {
    ALGUI_CODE_HAS_SELECTION = 1,
    ALGUI_CODE_CAN_UNDO = 2,
    ALGUI_CODE_CAN_REDO = 4,
    ALGUI_CODE_IN_AUTO_CLOSE_TAIL = 8
};
ALG_API int32_t ALG_CALL algui_code_editor_edit_state(alg_widget editor);
ALG_API int32_t ALG_CALL algui_code_editor_undo(alg_widget editor);
ALG_API int32_t ALG_CALL algui_code_editor_redo(alg_widget editor);
ALG_API void ALG_CALL algui_code_editor_on_draft(alg_widget editor, algui_code_editor_change_fn fn, void* user);
ALG_API void ALG_CALL algui_code_editor_on_gutter_click(alg_widget editor, algui_code_editor_gutter_fn fn, void* user);
ALG_API void ALG_CALL algui_code_editor_on_key_preview(alg_widget editor, algui_code_editor_key_fn fn, void* user);
ALG_API void ALG_CALL algui_code_editor_on_key_code_preview(alg_widget editor, algui_code_editor_key_code_fn fn, void* user);
ALG_API void ALG_CALL algui_code_editor_on_caret_change(alg_widget editor, algui_code_editor_caret_fn fn, void* user);
ALG_API void ALG_CALL algui_code_editor_on_before_commit(alg_widget editor, algui_code_editor_before_commit_fn fn, void* user);
ALG_API void ALG_CALL algui_code_editor_on_cell_activate(alg_widget editor, algui_code_editor_cell_activate_fn fn, void* user);
ALG_API void ALG_CALL algui_code_editor_on_edit_end(alg_widget editor, alg_click_fn fn, void* user);

/* 语句行调用参数 + / - 展开收缩子表元数据与接口（纯 UI 投影，不影响 .e 源码序列化）。 */
/* 单项参数和悬停查询要求完整输出对象，兼容整块清零的缓冲区。
   参数提供者收到的是固定布局数组，须保留库为每项填写的 struct_size。 */
#define ALGUI_CODE_PARAM_ATTR_MAX 8
typedef struct algui_code_param_attr {
    char name_utf8[48];         /* 扩展属性名（如 "JSON名"） */
    char value_utf8[128];       /* 扩展属性值 */
} algui_code_param_attr;

typedef struct algui_code_param_meta {
    uint32_t struct_size;       /* = sizeof(algui_code_param_meta) */
    char     name_utf8[64];     /* 参数名（如 "提示信息"） */
    char     type_utf8[64];     /* 数据类型（如 "通用型" / "整数型"） */
    char     flags_utf8[64];    /* 修饰符（如 "可空" / "参考 可空" / "数组"） */
    char     remark_utf8[192];  /* 备注说明 */
    int32_t  optional;          /* 非 0 = 可空参数 */
    int32_t  attr_count;        /* 扩展属性条数（<= ALGUI_CODE_PARAM_ATTR_MAX） */
    algui_code_param_attr attrs[ALGUI_CODE_PARAM_ATTR_MAX]; /* 参数多属性名/属性值 */
} algui_code_param_meta;

/* 宿主参数元数据提供者：返回解析出的形参总数（>= 0；未知返回 -1），最多写入 min(total, capacity) 条。 */
typedef int32_t (ALG_CALL *algui_code_editor_param_provider_fn)(
    alg_widget editor, int32_t row,
    const char* stmt_utf8, const char* callee_utf8, int32_t open_paren_byte,
    algui_code_param_meta* out_params, int32_t capacity,
    int32_t* out_variadic, void* user);

ALG_API void    ALG_CALL algui_code_editor_set_param_provider(alg_widget editor,
    algui_code_editor_param_provider_fn fn, void* user);
ALG_API int32_t ALG_CALL algui_code_editor_can_expand_params(alg_widget editor, int32_t row);
ALG_API int32_t ALG_CALL algui_code_editor_set_param_expanded(alg_widget editor, int32_t row,
    int32_t expanded);
ALG_API int32_t ALG_CALL algui_code_editor_toggle_param_expand(alg_widget editor, int32_t row);
ALG_API int32_t ALG_CALL algui_code_editor_is_param_expanded(alg_widget editor, int32_t row);
ALG_API int32_t ALG_CALL algui_code_editor_param_count(alg_widget editor, int32_t row);
ALG_API int32_t ALG_CALL algui_code_editor_get_param_item(alg_widget editor, int32_t row,
    int32_t param_index, algui_code_param_meta* out_meta,
    char* value_buf, int32_t value_cap);
ALG_API int32_t ALG_CALL algui_code_editor_set_param_value(alg_widget editor, int32_t row,
    int32_t param_index, const char* value_utf8);
ALG_API int32_t ALG_CALL algui_code_editor_focus_param_cell(alg_widget editor, int32_t row,
    int32_t param_index, int32_t start_edit);
ALG_API int32_t ALG_CALL algui_code_editor_param_toggle_rect(alg_widget editor, int32_t row,
    alg_rect* out_rect);
ALG_API int32_t ALG_CALL algui_code_editor_set_param_path_expanded(alg_widget editor, int32_t row,
    const int32_t* path, int32_t depth, int32_t expanded);
ALG_API int32_t ALG_CALL algui_code_editor_is_param_path_expanded(alg_widget editor, int32_t row,
    const int32_t* path, int32_t depth);
ALG_API int32_t ALG_CALL algui_code_editor_param_path_toggle_rect(alg_widget editor, int32_t row,
    const int32_t* path, int32_t depth, alg_rect* out_rect);
ALG_API int32_t ALG_CALL algui_code_editor_focus_param_path_cell(alg_widget editor, int32_t row,
    const int32_t* path, int32_t depth, int32_t start_edit);

/* 当前光标/焦点所在的展开参数条目信息（供宿主在底部提示面板或参数签名浮层高亮当前形参）。 */
typedef struct algui_code_active_param_info {
    uint32_t              struct_size;       /* = sizeof(algui_code_active_param_info) */
    int32_t               row;               /* 所属语句行号（未处于展开参数中为 -1） */
    int32_t               param_index;       /* 当前所在形参 0-based 下标 */
    int32_t               editing;           /* 1 = 正在内联编辑该参数 */
    int32_t               is_key;            /* 1 = 正在编辑 JSON 键名 */
    int32_t               label_hit;         /* 1 = 当前选中的是参数名/前缀（非值格） */
    char                  callee_utf8[128];  /* 直接所属调用名（含嵌套调用） */
    algui_code_param_meta meta;              /* 当前参数元数据（名称/类型/修饰/备注/可空） */
} algui_code_active_param_info;

ALG_API int32_t ALG_CALL algui_code_editor_active_param_info(alg_widget editor,
    algui_code_active_param_info* out_info);
ALG_API int32_t ALG_CALL algui_code_editor_visible_row_count(alg_widget editor);

/* 代码页行级选区与剪贴板接口（支持单区间 / Ctrl 多区间选行、整页全选与完整流程块复制剪切粘贴删除）。 */
ALG_API void    ALG_CALL algui_code_editor_select_all(alg_widget editor);
/* 整行选中：清除其它选区并把指定逻辑行设为整行高亮（用于程序树定位资源等场景）。 */
ALG_API int32_t ALG_CALL algui_code_editor_select_row(alg_widget editor, int32_t row);
ALG_API void    ALG_CALL algui_code_editor_clear_selection(alg_widget editor);
ALG_API int32_t ALG_CALL algui_code_editor_has_row_selection(alg_widget editor);
ALG_API int32_t ALG_CALL algui_code_editor_is_row_selected(alg_widget editor, int32_t row);
ALG_API int32_t ALG_CALL algui_code_editor_selected_row_count(alg_widget editor);
ALG_API int32_t ALG_CALL algui_code_editor_copy_selection(alg_widget editor);
ALG_API int32_t ALG_CALL algui_code_editor_cut_selection(alg_widget editor);
ALG_API int32_t ALG_CALL algui_code_editor_paste_selection(alg_widget editor);
ALG_API int32_t ALG_CALL algui_code_editor_delete_selection(alg_widget editor);

/* 设置代码页全页搜索高亮（query_utf8 为空或 NULL 清除高亮；cur_* 标记当前聚焦命中的高亮强调）。 */
ALG_API void ALG_CALL algui_code_editor_set_search_highlight(
    alg_widget widget, const char* query_utf8, int32_t match_case, int32_t whole_word,
    int32_t cur_row, int32_t cur_col, int32_t cur_byte_start, int32_t cur_byte_len);

/* 精准选中指定单元格内的 UTF-8 字节区间（用于查找命中精准高亮/选中子串，进入编辑态或可见高亮）。 */
ALG_API int32_t ALG_CALL algui_code_editor_select_cell_range(
    alg_widget widget, int32_t row, int32_t col, int32_t byte_start, int32_t byte_len);

/* 代码页鼠标悬停停留提示与精确命中查询（支持语句行符号/表达式字节偏移与声明表表头/单元格命中）。 */
typedef struct algui_code_hover_info {
    uint32_t struct_size;      /* = sizeof(algui_code_hover_info) */
    int32_t  active;           /* 1 = 悬停停留触发, 0 = 取消/移出 */
    int32_t  row;              /* 命中的逻辑行号 */
    int32_t  column;           /* 命中的逻辑列号（声明表 0..N，语句为 0） */
    int32_t  on_heading;       /* 1 = 命中声明表表头行 */
    int32_t  byte_offset;      /* 命中的 UTF-8 字节偏移（表头/复选框为 -1） */
    alg_rect anchor_rect;      /* 窗口坐标系下的命中单元格/字符锚点矩形 */
    char     heading_utf8[64]; /* on_heading==1 时为命中的表头列文字 */
} algui_code_hover_info;

typedef void (ALG_CALL *algui_code_editor_hover_fn)(
    alg_widget editor, const algui_code_hover_info* info, void* user);

ALG_API void    ALG_CALL algui_code_editor_on_hover(
    alg_widget editor, algui_code_editor_hover_fn fn, void* user);
ALG_API int32_t ALG_CALL algui_code_editor_hit_test(
    alg_widget editor, float window_x, float window_y, algui_code_hover_info* out_info);

/* Ctrl+左键转到定义：probe 返回非 0 时悬停符号显示手型光标与蓝色下划线；click 返回非 0 消费点击不进编辑态。 */
typedef int32_t (ALG_CALL *algui_code_editor_ctrl_click_fn)(
    alg_widget editor, int32_t row, int32_t column, int32_t byte_offset, void* user);
ALG_API void    ALG_CALL algui_code_editor_on_ctrl_click(
    alg_widget editor, algui_code_editor_ctrl_click_fn fn, void* user);
ALG_API void    ALG_CALL algui_code_editor_on_ctrl_probe(
    alg_widget editor, algui_code_editor_ctrl_click_fn fn, void* user);

/* 代码页右键菜单的命中信息。 */
#define ALGUI_CODE_CTX_ZONE_CODE    0  /* 正文语句 / 声明单元格区 */
#define ALGUI_CODE_CTX_ZONE_MARKS   1  /* 最左侧断点/书签装订栏 (<=20px) */
#define ALGUI_CODE_CTX_ZONE_LINENUM 2  /* 行号栏 */
#define ALGUI_CODE_CTX_ZONE_FOLD    3  /* 折叠 / [+] 参数轨 */
#define ALGUI_CODE_CTX_ZONE_HEADING 4  /* 声明表表头行 */

/* 由库传给回调。使用较新字段前，请确认 struct_size 覆盖整个字段。 */
typedef struct algui_code_context_info {
    uint32_t struct_size;    /* = sizeof(algui_code_context_info) */
    int32_t  row;            /* 命中逻辑行号（空白处为 -1） */
    int32_t  column;         /* 命中逻辑列号（语句行为 0，声明表为 0..N，空白为 -1） */
    int32_t  zone;           /* ALGUI_CODE_CTX_ZONE_* */
    int32_t  decl_kind;      /* ALGUI_CODE_DECL_* */
    int32_t  has_selection;  /* 1 = 当前有行选区或单元格文本选区 */
    int32_t  in_param_table; /* 1 = 命中 [+] 展开的参数子表 */
    float    window_x;       /* 弹出菜单的窗口坐标 X */
    float    window_y;       /* 弹出菜单的窗口坐标 Y */
    int32_t  byte_offset;    /* 命中的 UTF-8 字节偏移（未知或非文本单元为 -1） */
} algui_code_context_info;

typedef int32_t (ALG_CALL *algui_code_editor_context_menu_fn)(
    alg_widget editor, const algui_code_context_info* info, void* user);

ALG_API void    ALG_CALL algui_code_editor_on_context_menu(
    alg_widget editor, algui_code_editor_context_menu_fn fn, void* user);

/* 代码页统一编辑/流控/折叠/书签动作（供右键菜单与快捷键共用）。 */
#define ALGUI_CODE_ACT_INSERT_NEW_LINE        1   /* Ins：当前行上方插入新行/声明项 */
#define ALGUI_CODE_ACT_INSERT_LINE_BELOW      2   /* 下方插入新行/声明项 */
#define ALGUI_CODE_ACT_DELETE_LINE            3   /* F10：删除当前行或选中行 */
#define ALGUI_CODE_ACT_DUPLICATE_LINE         4   /* 复制当前行到下方 */
#define ALGUI_CODE_ACT_INSERT_LOCAL_VAR       5   /* Ctrl+L：插入新局部变量 */
#define ALGUI_CODE_ACT_INSERT_PARAM           6   /* 插入新参数 */
#define ALGUI_CODE_ACT_INSERT_DECL_AFTER      7   /* 在当前声明表下追加同类声明（程序集变量/全局/成员/常量/DLL参数） */
#define ALGUI_CODE_ACT_FORMAT_CURRENT_LINE    8   /* Shift+Enter：格式化并提交当前行 */
#define ALGUI_CODE_ACT_COMMENT_LINES          9   /* Ctrl+K：屏蔽当前行或选中行 */
#define ALGUI_CODE_ACT_UNCOMMENT_LINES        10  /* Ctrl+M：解除屏蔽 */
#define ALGUI_CODE_ACT_FOLD_ENCLOSING         11  /* 收缩当前块/子程序 */
#define ALGUI_CODE_ACT_UNFOLD_ENCLOSING       12  /* 展开当前块/子程序 */
#define ALGUI_CODE_ACT_PREV_SUB               13  /* 到上一子程序 */
#define ALGUI_CODE_ACT_NEXT_SUB               14  /* 到下一子程序 */
#define ALGUI_CODE_ACT_WRAP_BLOCK             15  /* 加到当前块首尾（param = ALGUI_CODE_WRAP_*） */
#define ALGUI_CODE_ACT_CONVERT_BLOCK          16  /* 转换为 ->（param = ALGUI_CODE_WRAP_*） */
#define ALGUI_CODE_ACT_INSERT_SWITCH_CASE     17  /* 插入判断分支 */
#define ALGUI_CODE_ACT_TOGGLE_BOOKMARK        18  /* Ctrl+F6：设置或取消书签 */
#define ALGUI_CODE_ACT_PREV_BOOKMARK          19  /* Shift+F6：到前书签 */
#define ALGUI_CODE_ACT_NEXT_BOOKMARK          20  /* F6：到后书签 */
#define ALGUI_CODE_ACT_TOGGLE_BREAKPOINT      21  /* F9：设置或清除断点 */
#define ALGUI_CODE_ACT_CLEAR_ALL_BREAKPOINTS  22  /* Ctrl+Shift+F9：清除所有断点 */
#define ALGUI_CODE_ACT_GOTO_EXEC_ROW          23  /* Ctrl+.：到现行执行位置 */

/* 代码块包裹和转换目标。 */
#define ALGUI_CODE_WRAP_IF_ELSE      0  /* 如果 / 否则 / 如果结束 */
#define ALGUI_CODE_WRAP_IF_TRUE      1  /* 如果真 / 如果真结束 */
#define ALGUI_CODE_WRAP_SWITCH       2  /* 判断开始 / 默认 / 判断结束 */
#define ALGUI_CODE_WRAP_WHILE        3  /* 判断循环首 / 判断循环尾 */
#define ALGUI_CODE_WRAP_DO_WHILE     4  /* 循环判断首 / 循环判断尾 */
#define ALGUI_CODE_WRAP_COUNTER      5  /* 计次循环首 / 计次循环尾 */
#define ALGUI_CODE_WRAP_FOR          6  /* 变量循环首 / 变量循环尾 */

ALG_API int32_t ALG_CALL algui_code_editor_can_exec_action(
    alg_widget editor, int32_t action, int32_t param);
ALG_API int32_t ALG_CALL algui_code_editor_exec_action(
    alg_widget editor, int32_t action, int32_t param);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ALGUI_CODE_EDITOR_H */
