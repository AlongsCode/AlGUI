/* AlGUI 扩展控件 · 树视图 */
#ifndef ALGUI_TREE_H
#define ALGUI_TREE_H

#include <algui/algui_items.h>
#include <algui/algui_scroll.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 树（algui.tree）。通过 alg_item_model 的 child_count 和 child_at 读取节点层级，生成可见行时跳过折叠的子树。
   上下键移动选中项，左右键收起或展开。支持 Home、End、回车、空格和按前缀查找。 */
#define ALGUI_CLASS_TREE "algui.tree"

/* 节点标志（放在 `algui_tree_set_node_flags` / 模型里由调用方给的都可以） */
#define ALGUI_TREE_NODE_DISABLED 0x1   /* 灰掉、不可选、键盘跳过 */
#define ALGUI_TREE_NODE_HIDDEN   0x2   /* 不显示、不占位（子树也不显示） */
#define ALGUI_TREE_NODE_CHECK    0x4   /* 这一行显示复选框 */
#define ALGUI_TREE_NODE_DIM      0x8   /* 淡化图标及文字，保留选择与展开 */

/* algui_tree_node_check 仅返回 OFF 或 ON。部分选中状态由调用方计算，ALGUI_TREE_CHECK_ANY 为预留值。 */
#define ALGUI_TREE_CHECK_OFF 0
#define ALGUI_TREE_CHECK_ON  1
#define ALGUI_TREE_CHECK_ANY 2   /* 子树里有的勾了有的没勾 —— 只读回来，不主动算出 */

/* 插入和删除通过模型的 insert_child 与 remove 回调进行。未提供回调时插入返回 -1，删除返回 0。
   插入时 parent_id 为 -1 表示根层，index 为负数表示追加。成功返回新节点 ID，自动展开父节点，选中新节点并滚动到可见位置。
   删除节点及其子树成功时返回 1。清空操作将绑定空模型并重置展开、选中及勾选状态。 */
ALG_API int32_t ALG_CALL algui_tree_insert(alg_widget widget, int32_t parent_id, int32_t index);
ALG_API int32_t ALG_CALL algui_tree_remove(alg_widget widget, int32_t id);
ALG_API void    ALG_CALL algui_tree_clear(alg_widget widget);

/* 绑定模型（层级由 child_count/child_at 表达；model 为 NULL = 用内置"根层 N 条"平表） */
ALG_API void    ALG_CALL algui_tree_set_model(alg_widget widget, const alg_item_model* model);
/* 数据改完后通知（刷新可见表 + 重绘） */
ALG_API void    ALG_CALL algui_tree_notify(alg_widget widget);
/* 批量修改开始/结束（支持嵌套）：延迟重建可见表与重绘，结束最外层时统一刷新一次。 */
ALG_API void    ALG_CALL algui_tree_begin_update(alg_widget widget);
ALG_API void    ALG_CALL algui_tree_end_update(alg_widget widget);

/* expand 为非零值时展开，为 0 时收起。状态发生变化时返回 1。初次展开仅读取直接子节点。 */
ALG_API int32_t ALG_CALL algui_tree_expand(alg_widget widget, int32_t id, int32_t expand);
ALG_API int32_t ALG_CALL algui_tree_is_expanded(alg_widget widget, int32_t id);
/* 这个节点有没有孩子（拿它决定画不画加减框） */
ALG_API int32_t ALG_CALL algui_tree_has_children(alg_widget widget, int32_t id);
/* 节点深度（-1 = 不在可见表里或不知道） */
ALG_API int32_t ALG_CALL algui_tree_node_depth(alg_widget widget, int32_t id);
/* 节点现在看不看得见（祖先链全展开才算） */
ALG_API int32_t ALG_CALL algui_tree_is_visible(alg_widget widget, int32_t id);
/* 所有可见节点（按显示顺序写进 out_ids；返回可见条数）。ids 可为 NULL 只问数量。 */
ALG_API int32_t ALG_CALL algui_tree_visible_ids(alg_widget widget, int32_t* out_ids,
                                                int32_t cap);
/* 折叠或展开整棵树，需要遍历全部节点。 */
ALG_API void    ALG_CALL algui_tree_collapse_all(alg_widget widget);
ALG_API void    ALG_CALL algui_tree_expand_all(alg_widget widget);

/* 节点文字和用户数据指针，用户数据由调用方管理。 */
ALG_API const char* ALG_CALL algui_tree_node_text(alg_widget widget, int32_t id);
ALG_API void    ALG_CALL algui_tree_set_node_text(alg_widget widget, int32_t id,
                                                  const char* text_utf8);
ALG_API void    ALG_CALL algui_tree_set_node_data(alg_widget widget, int32_t id, void* data);
ALG_API void*   ALG_CALL algui_tree_node_data(alg_widget widget, int32_t id);
ALG_API void    ALG_CALL algui_tree_set_node_flags(alg_widget widget, int32_t id, int32_t flags);
ALG_API int32_t ALG_CALL algui_tree_node_flags(alg_widget widget, int32_t id);
/* algui_tree_node_icon 返回节点当前显示的图标。algui_tree_set_node_icon 设置常态图标，传入 0 清除。
   控件借用图像句柄，请确保图像在控件生命周期内有效。 */
ALG_API alg_image ALG_CALL algui_tree_node_icon(alg_widget widget, int32_t id);
ALG_API void    ALG_CALL algui_tree_set_node_icon(alg_widget widget, int32_t id,
                                                  alg_image icon);

/* 节点图标按选中、展开、常态的顺序查找适用的图像，均未设置时使用模型的 cell_icon。
   algui_tree_node_icon_state 返回指定状态下实际显示的图标，查询不会改变选中或展开状态。 */
#define ALGUI_TREE_ICON_NORMAL   0   /* 常态档（`algui_tree_set_node_icon` 写的就是它） */
#define ALGUI_TREE_ICON_EXPANDED 1   /* 节点展开时的图标。 */
#define ALGUI_TREE_ICON_SELECTED 2   /* 节点选中时的图标。 */
ALG_API alg_image ALG_CALL algui_tree_node_icon_state(alg_widget widget, int32_t id,
                                                       int32_t state);
/* state 无效时忽略写入。 */
ALG_API void    ALG_CALL algui_tree_set_node_icon_state(alg_widget widget, int32_t id,
                                                        int32_t state, alg_image icon);
/* 父节点 id（-1 = 根层/未知）。O(全部节点) 一次——按 id 的父子链只有模型知道。 */
ALG_API int32_t ALG_CALL algui_tree_parent(alg_widget widget, int32_t id);
/* 枚举子项时 id 为 -1 表示根层。父节点和兄弟节点查询可能遍历整个模型，频繁查询时建议在模型中维护索引。 */
ALG_API int32_t ALG_CALL algui_tree_child_count(alg_widget widget, int32_t id);
ALG_API int32_t ALG_CALL algui_tree_child_at(alg_widget widget, int32_t id, int32_t index);
ALG_API int32_t ALG_CALL algui_tree_node_count(alg_widget widget);
ALG_API int32_t ALG_CALL algui_tree_first(alg_widget widget);
ALG_API int32_t ALG_CALL algui_tree_next_sibling(alg_widget widget, int32_t id);
ALG_API int32_t ALG_CALL algui_tree_prev_sibling(alg_widget widget, int32_t id);
/* 按窗口坐标查询节点 ID，未命中返回 -1。 */
ALG_API int32_t ALG_CALL algui_tree_hit_test(alg_widget widget, float x, float y);

/* checked 取 ALGUI_TREE_CHECK_*。cascade 非零时子节点跟随父节点。
   通过模型的 set_checked 回写，未提供时仅在控件中保存。读取时优先使用控件已记录的状态，否则查询模型的 is_checked。 */
ALG_API int32_t ALG_CALL algui_tree_node_check(alg_widget widget, int32_t id);
ALG_API void    ALG_CALL algui_tree_set_node_check(alg_widget widget, int32_t id,
                                                   int32_t checked, int32_t cascade);

/* 选中（与列表同一套"选中记的是 id"的语义；-1 = 清空） */
ALG_API int32_t ALG_CALL algui_tree_selected(alg_widget widget);
ALG_API void    ALG_CALL algui_tree_set_selected(alg_widget widget, int32_t id);
typedef void (ALG_CALL *algui_tree_select_fn)(alg_widget widget, int32_t id, void* user);
ALG_API void    ALG_CALL algui_tree_on_select(alg_widget widget, algui_tree_select_fn fn,
                                              void* user);
/* 单击、回车或空格触发激活回调，返回非零值表示已处理。单击行本身不切换展开状态，展开和收起请使用展开按钮或左右键。 */
typedef int32_t (ALG_CALL *algui_tree_activate_fn)(alg_widget widget, int32_t id, void* user);
ALG_API void    ALG_CALL algui_tree_on_activate(alg_widget widget, algui_tree_activate_fn fn,
                                                void* user);
/* 展开状态变了（鼠标点加减框 / 键盘 ←→ / 双击 / API 都算） */
typedef void (ALG_CALL *algui_tree_expand_fn)(alg_widget widget, int32_t id, int32_t expanded,
                                              void* user);
ALG_API void    ALG_CALL algui_tree_on_expand(alg_widget widget, algui_tree_expand_fn fn,
                                              void* user);

/* 右击节点时提供窗口坐标。右击不改变选中和展开状态，也不触发激活回调。返回非零值表示已处理。 */
typedef int32_t (ALG_CALL *algui_tree_context_fn)(alg_widget widget, int32_t id, float x,
                                                  float y, void* user);
ALG_API void    ALG_CALL algui_tree_on_context_menu(alg_widget widget,
                                                    algui_tree_context_fn fn, void* user);

/* 把节点滚进视野（已可见时是空操作） */
ALG_API void    ALG_CALL algui_tree_ensure_visible(alg_widget widget, int32_t id);
/* 滚动位置与内容总高度，单位为像素。 */
ALG_API float   ALG_CALL algui_tree_scroll(alg_widget widget);
ALG_API void    ALG_CALL algui_tree_set_scroll(alg_widget widget, float y);
ALG_API float   ALG_CALL algui_tree_content_height(alg_widget widget);
/* 可用 Shift 加滚轮横向滚动。内容宽度按可见行计算。 */
ALG_API float   ALG_CALL algui_tree_scroll_x(alg_widget widget);
ALG_API void    ALG_CALL algui_tree_set_scroll_x(alg_widget widget, float x);
/* 内容宽度（可见行最宽那条的右边界；<= 控件宽 = 没有横条） */
ALG_API float   ALG_CALL algui_tree_content_width(alg_widget widget);
/* 可见条数（只算展开的层） */
ALG_API int32_t ALG_CALL algui_tree_visible_count(alg_widget widget);
/* 节点行的窗口坐标矩形。节点不在可见行列表中时返回 0。 */
ALG_API int32_t ALG_CALL algui_tree_node_rect(alg_widget widget, int32_t id, alg_rect* out_rect);
/* 展开按钮的窗口坐标矩形。无子节点时返回 0。 */
ALG_API int32_t ALG_CALL algui_tree_expand_rect(alg_widget widget, int32_t id, alg_rect* out_rect);
/* 复选框的矩形（窗口坐标；这一行没勾选框返回 0） */
ALG_API int32_t ALG_CALL algui_tree_check_rect(alg_widget widget, int32_t id, alg_rect* out_rect);

/* 自定义整行绘制。 */
typedef void (ALG_CALL *algui_tree_draw_row_fn)(alg_widget widget, alg_canvas* canvas,
                                                int32_t id, int32_t depth,
                                                const alg_rect* row_rect, void* user);
ALG_API void    ALG_CALL algui_tree_on_draw_row(alg_widget widget, algui_tree_draw_row_fn fn,
                                                void* user);

/* 树样式属性 */
#define ALGUI_STYLE_TREE_ROW_H     "tree-row-height"  /* 行高，默认 24。 */
#define ALGUI_STYLE_TREE_INDENT    "tree-indent"      /* 每层缩进，默认 18。 */
#define ALGUI_STYLE_TREE_BOX       "tree-box-size"    /* 展开按钮边长，默认 13。 */
#define ALGUI_STYLE_TREE_CHECK_BOX "tree-check-size"  /* 复选框边长，默认 16。 */
#define ALGUI_STYLE_TREE_LINES     "tree-lines"       /* 非零时绘制层级虚线，默认 1。 */
#define ALGUI_STYLE_TREE_TEXT      "tree-text"        /* 色：文字 */
#define ALGUI_STYLE_TREE_DIM       "tree-dim"         /* 色：禁用文字 */
#define ALGUI_STYLE_TREE_HOVER     "tree-hover"       /* 色：悬停行底 */
#define ALGUI_STYLE_TREE_SELECT    "tree-select"      /* 色：选中行底 */
#define ALGUI_STYLE_TREE_STRIPE    "tree-stripe"      /* 隔行底色。透明度为 0 时不绘制。 */
#define ALGUI_STYLE_TREE_LINE      "tree-line-color"  /* 色：层级虚线 */
#define ALGUI_STYLE_TREE_BOX_FG    "tree-box-fg"      /* 色：加减框三角 */
#define ALGUI_STYLE_TREE_CHECK_FG  "tree-check-fg"    /* 色：勾/框 */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ALGUI_TREE_H */
