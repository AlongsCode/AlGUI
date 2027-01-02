#include "decl/apply.h"

#include <algui/algui_dock.h>     // 停靠扩展样式属性名（已知属性表）
#include <algui/algui_mdi.h>      // MDI 扩展样式属性名（已知属性表）
#include <algui/algui_extras.h>   // 扩展控件的样式属性名（只为了"已知名字表"，不是依赖它）

#include <algorithm>
#include <array>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace alg::decl {

namespace {

// 未知属性计入诊断但仍允许写入，以支持扩展控件的自定义属性。
constexpr std::array kKnownProperties = {
    ALG_STYLE_BACKGROUND,     ALG_STYLE_TEXT_COLOR,     ALG_STYLE_BORDER_COLOR,
    ALG_STYLE_BORDER_RADIUS,  ALG_STYLE_BORDER_WIDTH,  ALG_STYLE_PADDING_X,
    ALG_STYLE_PADDING_Y,      ALG_STYLE_GRADIENT_START, ALG_STYLE_GRADIENT_END,
    ALG_STYLE_GRADIENT_AXIS,  ALG_STYLE_BORDER_GRADIENT, ALG_STYLE_BORDER_GLOW,
    ALG_STYLE_BORDER_SPIN,    ALG_STYLE_PRESS_OFFSET_X, ALG_STYLE_PRESS_OFFSET_Y, ALG_STYLE_PRESS_DURATION,
    ALG_STYLE_FONT_SIZE,      ALG_STYLE_BACKGROUND_IMAGE,
    ALG_STYLE_BG_ANIM_FRAMES, ALG_STYLE_BG_ANIM_FPS,    ALG_STYLE_BG_ANIM_MODE,
    // 字体与排版
    ALG_STYLE_FONT_FAMILY,    ALG_STYLE_FONT_WEIGHT,   ALG_STYLE_FONT_ITALIC,
    ALG_STYLE_TEXT_ELLIPSIS,
    // 编辑框（extras/algui_extras.h）
    ALGUI_STYLE_READONLY,     ALGUI_STYLE_PASSWORD,     ALGUI_STYLE_MAX_LENGTH,
    ALGUI_STYLE_PLACEHOLDER,  ALGUI_STYLE_PLACEHOLDER_COLOR,
    ALGUI_STYLE_CARET_COLOR,  ALGUI_STYLE_CARET_BLINK,   ALGUI_STYLE_SELECTION_COLOR,
    ALGUI_STYLE_UNDO_LIMIT,    ALGUI_STYLE_MULTILINE,     ALGUI_STYLE_WORD_WRAP,

    // 复选框、开关、进度条和滑块
    ALGUI_STYLE_CHECK_SIDE,   ALGUI_STYLE_CHECK_COLOR,  ALGUI_STYLE_INDICATOR_SIZE,
    ALGUI_STYLE_THUMB_COLOR,  ALGUI_STYLE_THUMB_SIZE,   ALGUI_STYLE_SWITCH_DURATION,
    ALGUI_STYLE_SWITCH_VARIANT,
    ALGUI_STYLE_PROGRESS,     ALGUI_STYLE_PROGRESS_COLOR, ALGUI_STYLE_PROGRESS_TEXT,
    ALGUI_STYLE_SLIDER_MIN,   ALGUI_STYLE_SLIDER_MAX,   ALGUI_STYLE_SLIDER_VALUE,
    ALGUI_STYLE_SLIDER_STEP,  ALGUI_STYLE_TRACK_THICKNESS, ALGUI_STYLE_ORIENTATION,
    ALGUI_STYLE_FOCUS_RING,
    // 滚动区与布局容器
    ALGUI_STYLE_GAP,               ALGUI_STYLE_FILL_PARENT,      ALGUI_STYLE_FILL_MARGIN,
    ALGUI_STYLE_SCROLL_STEP,       ALGUI_STYLE_SCROLLBAR_WIDTH,  ALGUI_STYLE_SCROLLBAR_COLOR,
    // 滚动条显示策略支持 AUTO、ALWAYS 和 NEVER。
    ALGUI_STYLE_SCROLLBAR_MODE,
    ALGUI_STYLE_GRID_COLUMNS,      ALGUI_STYLE_GRID_COL,         ALGUI_STYLE_GRID_ROW,
    ALGUI_STYLE_GRID_COL_SPAN,     ALGUI_STYLE_GRID_ROW_SPAN,    ALGUI_STYLE_GRID_ROW_HEIGHT,
    ALGUI_STYLE_GRID_PADDING,      ALGUI_STYLE_CONTENT_HEIGHT,
    // 弹性/盒模型布局属性（CSS 布局原生白名单）
    ALGUI_STYLE_DISPLAY,           ALGUI_STYLE_PADDING,          ALGUI_STYLE_PADDING_TOP,
    ALGUI_STYLE_PADDING_RIGHT,     ALGUI_STYLE_PADDING_BOTTOM,   ALGUI_STYLE_PADDING_LEFT,
    ALGUI_STYLE_MARGIN,            ALGUI_STYLE_MARGIN_TOP,       ALGUI_STYLE_MARGIN_RIGHT,
    ALGUI_STYLE_MARGIN_BOTTOM,     ALGUI_STYLE_MARGIN_LEFT,      ALGUI_STYLE_ROW_GAP,
    ALGUI_STYLE_COLUMN_GAP,        ALGUI_STYLE_FLEX_DIRECTION,   ALGUI_STYLE_JUSTIFY_CONTENT,
    ALGUI_STYLE_ALIGN_ITEMS,       ALGUI_STYLE_ALIGN_SELF,       ALGUI_STYLE_FLEX_WRAP,
    ALGUI_STYLE_FLEX_GROW,         ALGUI_STYLE_FLEX_SHRINK,      ALGUI_STYLE_FLEX_BASIS,
    ALGUI_STYLE_FLEX_ORDER,        ALGUI_STYLE_WIDTH,            ALGUI_STYLE_HEIGHT,
    ALGUI_STYLE_MIN_WIDTH,         ALGUI_STYLE_MAX_WIDTH,        ALGUI_STYLE_MIN_HEIGHT,
    ALGUI_STYLE_MAX_HEIGHT,        ALGUI_STYLE_LEFT,             ALGUI_STYLE_TOP,
    ALGUI_STYLE_RIGHT,             ALGUI_STYLE_BOTTOM,           ALGUI_STYLE_ANCHOR_X,
    ALGUI_STYLE_ANCHOR_Y,
    // 列表视图
    ALGUI_STYLE_LIST_ROW_HEIGHT,   ALGUI_STYLE_LIST_HEADER_HEIGHT,
    ALGUI_STYLE_LIST_HEADER_COLOR, ALGUI_STYLE_LIST_HEADER_TEXT_COLOR,
    ALGUI_STYLE_LIST_TEXT_COLOR,   ALGUI_STYLE_LIST_STRIPE,
    ALGUI_STYLE_LIST_HOVER_COLOR,  ALGUI_STYLE_LIST_SELECT_COLOR,
    ALGUI_STYLE_LIST_LINE_COLOR,   ALGUI_STYLE_LIST_CELL_PAD,
    // 单元格选中背景色，仅 cell_mode 生效。
    ALGUI_STYLE_LIST_CELL_SELECT_COLOR,
    // 加载指示器、提示、遮罩和分段控件
    ALGUI_STYLE_SPINNER_COLOR,     ALGUI_STYLE_SPINNER_SPEED,
    ALGUI_STYLE_SPINNER_DOTS,      ALGUI_STYLE_SPINNER_RUNNING,
    ALGUI_STYLE_TOAST_DURATION,    ALGUI_STYLE_TOAST_ANIM,
    ALGUI_STYLE_OVERLAY_MASK,      ALGUI_STYLE_SEGMENT_PILL,
    ALGUI_STYLE_SEGMENT_TEXT,      ALGUI_STYLE_SEGMENT_TEXT_ACTIVE,
    ALGUI_STYLE_SEGMENT_PAD,
    // 弹层与下拉框
    ALGUI_STYLE_POPUP_BG,          ALGUI_STYLE_POPUP_BORDER,     ALGUI_STYLE_POPUP_RADIUS,
    ALGUI_STYLE_POPUP_PAD,
    ALGUI_STYLE_COMBO_ARROW,       ALGUI_STYLE_COMBO_POPUP_H,    ALGUI_STYLE_COMBO_ROW_H,
    ALGUI_STYLE_COMBO_POPUP_ITEMS, ALGUI_STYLE_COMBO_POPUP_W,    ALGUI_STYLE_COMBO_HOVER_BG,
    ALGUI_STYLE_COMBO_POPUP_BG,    ALGUI_STYLE_COMBO_POPUP_BORDER,
    ALGUI_STYLE_COMBO_SELECT_BG,   ALGUI_STYLE_COMBO_TEXT,       ALGUI_STYLE_COMBO_PLACEHOLDER,
    // 树
    ALGUI_STYLE_TREE_ROW_H,        ALGUI_STYLE_TREE_INDENT,      ALGUI_STYLE_TREE_BOX,
    ALGUI_STYLE_TREE_CHECK_BOX,    ALGUI_STYLE_TREE_LINES,       ALGUI_STYLE_TREE_TEXT,
    ALGUI_STYLE_TREE_DIM,          ALGUI_STYLE_TREE_HOVER,       ALGUI_STYLE_TREE_SELECT,
    ALGUI_STYLE_TREE_LINE,         ALGUI_STYLE_TREE_BOX_FG,      ALGUI_STYLE_TREE_CHECK_FG,
    ALGUI_STYLE_TREE_STRIPE,
    // 选项卡与页面
    ALGUI_STYLE_TAB_HEIGHT,        ALGUI_STYLE_TAB_MIN_WIDTH,    ALGUI_STYLE_TAB_PAD_X,
    ALGUI_STYLE_TAB_GAP,           ALGUI_STYLE_TAB_TRACK,        ALGUI_STYLE_TAB_PILL,
    ALGUI_STYLE_TAB_HOVER,         ALGUI_STYLE_TAB_TEXT,         ALGUI_STYLE_TAB_TEXT_ACTIVE,
    ALGUI_STYLE_TAB_PAGE_BG,       ALGUI_STYLE_TAB_LINE,
    // 工具栏和状态栏共享的属性
    ALGUI_STYLE_BAR_ITEM_PAD,      ALGUI_STYLE_BAR_ITEM_GAP,     ALGUI_STYLE_BAR_SEPARATOR,
    ALGUI_STYLE_BAR_OVERFLOW,      ALGUI_STYLE_BAR_BG,           ALGUI_STYLE_BAR_LINE,
    ALGUI_STYLE_BAR_HOVER,         ALGUI_STYLE_BAR_CHECKED,      ALGUI_STYLE_BAR_TEXT,
    ALGUI_STYLE_BAR_PANEL_BG,
    // 月历和日期框
    ALGUI_STYLE_CAL_HEADER_H,      ALGUI_STYLE_CAL_WEEK_H,       ALGUI_STYLE_CAL_CELL_W,
    ALGUI_STYLE_CAL_CELL_H,        ALGUI_STYLE_CAL_DIM,          ALGUI_STYLE_CAL_WEEKEND,
    ALGUI_STYLE_CAL_TODAY,         ALGUI_STYLE_CAL_HOVER,        ALGUI_STYLE_CAL_SELECTED,
    ALGUI_STYLE_CAL_SEL_TEXT,      ALGUI_STYLE_DATE_ARROW,
    // 其余已发布扩展控件 + 停靠工作区样式属性（同步全量公共宏，避免误报未知属性）
    ALGUI_STYLE_COLORPAL_COLS,     ALGUI_STYLE_COLORPAL_SWATCH_W, ALGUI_STYLE_COLORPAL_SWATCH_H,
    ALGUI_STYLE_COLORPAL_GAP,      ALGUI_STYLE_COLORPAL_PAD,      ALGUI_STYLE_COLORPAL_BORDER,
    ALGUI_STYLE_COLORPAL_RING,     ALGUI_STYLE_COLORPAL_RING_W,   ALGUI_STYLE_COLORPAL_HOVER,
    ALGUI_STYLE_COLORPAL_HSV_H,    ALGUI_STYLE_COLORPAL_VALUE_W,  ALGUI_STYLE_COLORPICK_BORDER,
    ALGUI_STYLE_COLORPICK_INSET,   ALGUI_STYLE_COLORPICK_NONE_A,  ALGUI_STYLE_COLORPICK_NONE_B,
    ALGUI_STYLE_SPLITTER_HANDLE_SIZE, ALGUI_STYLE_SPLITTER_HANDLE_COLOR, ALGUI_STYLE_SPLITTER_HOVER_COLOR,
    ALGUI_STYLE_SPLITTER_PRESSED_COLOR, ALGUI_STYLE_SPLITTER_GRIP_STYLE, ALGUI_STYLE_SPLITTER_GRIP_COLOR,
    ALGUI_STYLE_SPLITTER_GRIP_SIZE, ALGUI_STYLE_SPLITTER_STEP,    ALGUI_STYLE_SPLITTER_DBLCLICK_COLLAPSE,
    ALGUI_STYLE_ACCORDION_HEADER_H, ALGUI_STYLE_ACCORDION_SINGLE, ALGUI_STYLE_ACCORDION_ANIM_MS,
    ALGUI_STYLE_ACCORDION_INDICATOR, ALGUI_STYLE_ACCORDION_INDICATOR_COLOR, ALGUI_STYLE_ACCORDION_HEADER_BG,
    ALGUI_STYLE_ACCORDION_CONTENT_BG, ALGUI_STYLE_ACCORDION_LINE_COLOR, ALGUI_STYLE_HYPERLINK_COLOR,
    ALGUI_STYLE_HYPERLINK_HOVER_COLOR, ALGUI_STYLE_HYPERLINK_VISITED_COLOR, ALGUI_STYLE_HYPERLINK_UNDERLINE,
    ALGUI_STYLE_HYPERLINK_AUTO_VISITED, ALGUI_STYLE_MDLG_MIN_W,   ALGUI_STYLE_MDLG_MAX_W,
    ALGUI_STYLE_MDLG_MIN_H,        ALGUI_STYLE_MDLG_PAD_X,        ALGUI_STYLE_MDLG_PAD_Y,
    ALGUI_STYLE_MDLG_TITLE_BG,     ALGUI_STYLE_MDLG_TITLE_COLOR,  ALGUI_STYLE_MDLG_INSTRUCTION_SIZE,
    ALGUI_STYLE_MDLG_INSTRUCTION_COLOR, ALGUI_STYLE_MDLG_EXPANDO_INDICATOR, ALGUI_STYLE_MDLG_EXPANDO_BG,
    ALGUI_STYLE_MDLG_BUTTON_H,     ALGUI_STYLE_MDLG_BUTTON_MIN_W, ALGUI_STYLE_MDLG_BUTTON_GAP_X,
    ALGUI_STYLE_MDLG_BUTTON_GAP_Y, ALGUI_STYLE_MDLG_BUTTON_BG,    ALGUI_STYLE_MDLG_BUTTON_HOVER_BG,
    ALGUI_STYLE_MDLG_BUTTON_PRESSED_BG, ALGUI_STYLE_MDLG_BUTTON_COLOR, ALGUI_STYLE_MDLG_VERIFICATION_BOX,
    ALGUI_STYLE_MDLG_VERIFICATION_CHECK_COLOR, ALGUI_STYLE_MDLG_FOOTER_COLOR, ALGUI_STYLE_MDLG_FOOTER_LINE_COLOR,
    ALGUI_STYLE_MDLG_ANIMATION_MS, ALGUI_STYLE_TOOLTIP_BG,        ALGUI_STYLE_TOOLTIP_COLOR,
    ALGUI_STYLE_TOOLTIP_BORDER,    ALGUI_STYLE_TOOLTIP_RADIUS,    ALGUI_STYLE_TOOLTIP_PAD_X,
    ALGUI_STYLE_TOOLTIP_PAD_Y,     ALGUI_STYLE_TOOLTIP_OFFSET_X,  ALGUI_STYLE_TOOLTIP_OFFSET_Y,
    ALGUI_STYLE_TOOLTIP_INITIAL_MS, ALGUI_STYLE_TOOLTIP_AUTOPOP_MS, ALGUI_STYLE_TOOLTIP_RESHOW_MS,
    ALGUI_STYLE_TOOLTIP_MAX_W,     ALGUI_STYLE_SELECTION_KEEP_ON_BLUR, ALGUI_STYLE_SELECTION_BLURRED_COLOR,
    ALGUI_STYLE_SELECTION_TEXT_COLOR, ALGUI_STYLE_SELECTION_BLURRED_TEXT_COLOR, ALGUI_STYLE_EDIT_DIGITS_ONLY,
    ALGUI_STYLE_SEARCH_MODE,
    ALGUI_STYLE_TAB_SIZE,          ALGUI_STYLE_SCROLLBAR_TRACK_IMAGE, ALGUI_STYLE_SCROLLBAR_THUMB_IMAGE,
    ALGUI_STYLE_SCROLLBAR_DECREMENT_IMAGE, ALGUI_STYLE_SCROLLBAR_INCREMENT_IMAGE, ALGUI_STYLE_SCROLLBAR_TRACK_COLOR,
    ALGUI_STYLE_SCROLLBAR_THUMB_COLOR, ALGUI_STYLE_SCROLLBAR_ARROW_COLOR, ALGUI_STYLE_SCROLLBAR_ARROW_BACKGROUND,
    ALGUI_STYLE_SCROLLBAR_RADIUS,  ALGUI_STYLE_CODE_SHOW_GRID,    ALGUI_STYLE_CODE_SHOW_LINE_NUMBERS,
    ALGUI_STYLE_LIST_GROUP_TEXT_COLOR, ALGUI_STYLE_LIST_INDENT,   ALGUI_STYLE_LIST_SORT_ARROW_SIZE,
    ALGUI_STYLE_LIST_SORT_ARROW_GAP, ALGUI_STYLE_LIST_SORT_ARROW_COLOR, ALGUI_STYLE_LIST_SORT_ARROW_DIM,
    ALGUI_STYLE_LIST_SORT_ARROW_MODE, ALGUI_STYLE_LIST_SORT_ARROW_ASPECT, ALGUI_STYLE_LIST_SORT_ARROW_SEAM,
    ALGUI_STYLE_LIST_SORT_ARROW_AIR, ALGUI_STYLE_LIST_SORTABLE,   ALGUI_STYLE_LIST_RESIZE_HINT_MODE,
    ALGUI_STYLE_LIST_RESIZE_HINT_COLOR, ALGUI_STYLE_LIST_RESIZE_HINT_WIDTH, ALGUI_STYLE_LIST_RESIZE_HIT,
    ALGUI_STYLE_MENU_ITEM_H,       ALGUI_STYLE_MENU_SEP_H,        ALGUI_STYLE_MENU_LEFT_W,
    ALGUI_STYLE_MENU_PAD,          ALGUI_STYLE_MENU_WIDTH,        ALGUI_STYLE_MENU_BG,
    ALGUI_STYLE_MENU_BORDER,       ALGUI_STYLE_MENU_TEXT,         ALGUI_STYLE_MENU_DISABLED,
    ALGUI_STYLE_MENU_SHORTCUT,     ALGUI_STYLE_MENU_HOVER,        ALGUI_STYLE_MENU_ARROW,
    ALGUI_STYLE_MENU_CHECK,        ALGUI_STYLE_MENU_SEP,          ALGUI_STYLE_MENU_BAR_PAD,
    ALGUI_STYLE_MENU_BAR_INSET_Y,  ALGUI_STYLE_MENU_BAR_GAP,      ALGUI_STYLE_MENU_BAR_BG,
    ALGUI_STYLE_MENU_BAR_TEXT,     ALGUI_STYLE_MENU_BAR_HOVER,    ALGUI_STYLE_MENU_BAR_OPEN_BG,
    ALGUI_STYLE_MENU_BAR_OPEN_FG,  ALGUI_STYLE_MENU_BAR_LINE,     ALGUI_STYLE_MENU_BAR_HOVER_MS,
    ALGUI_STYLE_TAB_CLOSEABLE,     ALGUI_STYLE_TAB_CLOSE_COLOR,   ALGUI_STYLE_TAB_CLOSE_SIZE,
    ALGUI_STYLE_TAB_CLOSE_MODE,    ALGUI_STYLE_TAB_PLACEMENT,     ALGUI_STYLE_TAB_SIDE_WIDTH,
    ALGUI_STYLE_TAB_OVERFLOW,      ALGUI_STYLE_TAB_VARIANT,       ALGUI_STYLE_TAB_FIXED_WIDTH,
    ALGUI_STYLE_TAB_ICON_SIZE,     ALGUI_STYLE_TAB_ACCENT,        ALGUI_STYLE_TAB_UNFOCUSED_ACCENT,
    ALGUI_STYLE_TAB_FRAME_BORDER,  ALGUI_STYLE_TAB_DISABLED_TEXT, ALGUI_STYLE_TAB_REORDERABLE,
    ALGUI_STYLE_TOOLBAR_ICON_ONLY, ALGUI_STYLE_CONSOLE_BG,        ALGUI_STYLE_CONSOLE_ROW_H,
    ALGUI_STYLE_CONSOLE_ROW_PAD,   ALGUI_STYLE_CONSOLE_PAD_X,     ALGUI_STYLE_CONSOLE_MAX_LINES,
    ALGUI_STYLE_CONSOLE_AUTOSCROLL, ALGUI_STYLE_CONSOLE_STICK_EPS, ALGUI_STYLE_CONSOLE_WRAP,
    ALGUI_STYLE_CONSOLE_GUTTER_W,  ALGUI_STYLE_CONSOLE_TIME_FG,   ALGUI_STYLE_CONSOLE_INFO_FG,
    ALGUI_STYLE_CONSOLE_WARN_FG,   ALGUI_STYLE_CONSOLE_ERROR_FG,  ALGUI_STYLE_CONSOLE_SELECT_BG,
    ALGUI_STYLE_CONSOLE_HOVER_BG,  ALGUI_STYLE_CONSOLE_INPUT,     ALGUI_STYLE_CONSOLE_INPUT_H,
    ALGUI_STYLE_CONSOLE_INPUT_LINE, ALGUI_STYLE_CONSOLE_PAGE_OVERLAP, ALGUI_STYLE_CONSOLE_MODE,
    ALGUI_STYLE_CONSOLE_BUBBLE_PAD, ALGUI_STYLE_CONSOLE_BUBBLE_MAX_W, ALGUI_STYLE_CONSOLE_BUBBLE_RADIUS,
    ALGUI_STYLE_CONSOLE_BUBBLE_L_BG, ALGUI_STYLE_CONSOLE_BUBBLE_L_FG, ALGUI_STYLE_CONSOLE_BUBBLE_R_BG,
    ALGUI_STYLE_CONSOLE_BUBBLE_R_FG, ALGUI_STYLE_CONSOLE_MSG_NAME_FG, ALGUI_STYLE_CONSOLE_MSG_NAME_H,
    ALGUI_STYLE_CONSOLE_MSG_GAP,   ALGUI_STYLE_CONSOLE_MSG_SIDE_PAD, ALGUI_STYLE_CONSOLE_SEP_PAD,
    ALGUI_STYLE_CONSOLE_SEP_FG,    ALGUI_STYLE_CONSOLE_COPY_BTN,  ALGUI_STYLE_CONSOLE_COPY_W,
    ALGUI_STYLE_CONSOLE_COPY_H,    ALGUI_STYLE_CONSOLE_COPY_R,    ALGUI_STYLE_CONSOLE_COPY_BG,
    ALGUI_STYLE_CONSOLE_COPY_FG,   ALGUI_STYLE_CONSOLE_COPY_M,    ALGUI_STYLE_NUMBER_STEP,
    ALGUI_STYLE_NUMBER_MIN,        ALGUI_STYLE_NUMBER_MAX,        ALGUI_STYLE_NUMBER_WRAP,
    ALGUI_STYLE_NUMBER_GROUPING,   ALGUI_STYLE_NUMBER_BASE,       ALGUI_STYLE_NUMBER_ARROW_W,
    ALGUI_STYLE_NUMBER_ARROW_BG,   ALGUI_STYLE_NUMBER_ARROW_FG,   ALGUI_STYLE_HOTKEY_ALLOW_MOD_ONLY,
    ALGUI_STYLE_HOTKEY_SHOW_PLACEHOLDER, ALGUI_STYLE_HOTKEY_BG,   ALGUI_STYLE_HOTKEY_BORDER,
    ALGUI_STYLE_HOTKEY_TEXT,       ALGUI_STYLE_IMAGE_FIT,         ALGUI_STYLE_IMAGE_BG,
    ALGUI_STYLE_IMAGE_BORDER,      ALGUI_STYLE_IMAGE_ARROWS,      ALGUI_STYLE_IMAGE_DOTS,
    ALGUI_STYLE_IMAGE_MARK,        ALGUI_STYLE_IMAGE_MARK_ON,     ALGUI_STYLE_CIRCLE_THICKNESS,
    ALGUI_STYLE_CIRCLE_TRACK,      ALGUI_STYLE_CIRCLE_FILL,       ALGUI_STYLE_CIRCLE_TEXT,
    ALGUI_STYLE_CIRCLE_TEXT_SIZE,  ALGUI_STYLE_LINE_COLOR,        ALGUI_STYLE_LINE_FILL,
    ALGUI_STYLE_LINE_GRID,         ALGUI_STYLE_LINE_WIDTH,        ALGUI_STYLE_IPADDR_PAD,
    ALGUI_STYLE_IPADDR_DOT,        ALGUI_STYLE_DOCK_PANE_TOOLS,   ALGUI_STYLE_DOCK_PANE_NO_HEADER,
    ALGUI_STYLE_DOCK_TOOLBAR_HEIGHT, ALGUI_STYLE_DOCK_TOOLBAR_WIDTH, ALGUI_STYLE_DOCK_TABS_BOTTOM,
    ALGUI_STYLE_DOCK_TAB_BG,       ALGUI_STYLE_DOCK_TAB_SELECTED, ALGUI_STYLE_DOCK_TAB_HOVER,
    ALGUI_STYLE_DOCK_TAB_TEXT,     ALGUI_STYLE_DOCK_TAB_ACTIVE_TEXT, ALGUI_STYLE_DOCK_TAB_ACCENT,
    ALGUI_STYLE_DOCK_BORDER,       ALGUI_STYLE_DOCK_ACTIVE_BORDER, ALGUI_STYLE_DOCK_CLOSE_HOVER,
    ALGUI_STYLE_DOCK_GUIDE_COLOR,  ALGUI_STYLE_DOCK_GUIDE_BG,     ALGUI_STYLE_DOCK_PREVIEW_COLOR,
    "dock-new-pane-share",         "dock-top-margin",             "dock-divider-line-width",
    "dock-toolbar-inset",          "dock-toolbar-row-gap",        "dock-toolbar-wrap",
    "dock-strip-background",       "dock-strip-border",           "dock-grip-color",
    ALGUI_STYLE_STATUSBAR_SIZE_GRIP, ALGUI_STYLE_STATUSBAR_MIN_HEIGHT, ALGUI_STYLE_STATUSBAR_AUTO_TIP,
    ALGUI_STYLE_MDI_BORDER_ACTIVE, ALGUI_STYLE_MDI_BORDER_INACTIVE, ALGUI_STYLE_MDI_FRAME_BG,
    ALGUI_STYLE_MDI_TITLE_ACTIVE,  ALGUI_STYLE_MDI_TITLE_INACTIVE,  ALGUI_STYLE_MDI_TITLE_TEXT,
    ALGUI_STYLE_MDI_TITLE_TEXT_INACTIVE, ALGUI_STYLE_MDI_BUTTON_HOVER, ALGUI_STYLE_MDI_CLOSE_HOVER,
    ALGUI_STYLE_MDI_ALLOW_OVERFLOW,
    ALGUI_STYLE_PROP_BG,           ALGUI_STYLE_PROP_CELL_BG,      ALGUI_STYLE_PROP_LINE_COLOR,
    ALGUI_STYLE_PROP_TEXT_COLOR,   ALGUI_STYLE_PROP_VALUE_COLOR,  ALGUI_STYLE_PROP_SEL_BG,
    ALGUI_STYLE_PROP_SEL_TEXT,     ALGUI_STYLE_PROP_DISABLED_COLOR, ALGUI_STYLE_PROP_ROW_HEIGHT,
    ALGUI_STYLE_PROP_NAME_WIDTH,   ALGUI_STYLE_PROP_BORDER_STYLE, ALGUI_STYLE_PROP_SCROLL_BG,
    ALGUI_STYLE_PROP_SCROLL_THUMB, ALGUI_STYLE_PROP_BTN_BG,       ALGUI_STYLE_PROP_BTN_FG,
    ALGUI_STYLE_PROP_GUTTER_BG,    ALGUI_STYLE_PROP_CATEGORY_BG,  ALGUI_STYLE_PROP_CATEGORY_FG,
    ALGUI_STYLE_PROP_POPUP_BG,     ALGUI_STYLE_PROP_POPUP_BORDER, ALGUI_STYLE_PROP_ACCENT,
    ALGUI_STYLE_FD_SURFACE,        ALGUI_STYLE_FD_BUTTON_BG,      ALGUI_STYLE_FD_ACCENT,
    ALGUI_STYLE_FR_SURFACE,        ALGUI_STYLE_FR_BUTTON_BG,      ALGUI_STYLE_FR_ACCENT,
    ALGUI_STYLE_FILD_SURFACE,      ALGUI_STYLE_FILD_BUTTON_BG,    ALGUI_STYLE_FILD_ACCENT,
    ALGUI_STYLE_EDIT_FILE_BTN_BG,  ALGUI_STYLE_EDIT_FILE_BORDER,
    ALGUI_STYLE_LIST_GROUP_BG,     ALGUI_STYLE_LIST_TILE_WIDTH,   ALGUI_STYLE_LIST_TILE_HEIGHT,
    ALGUI_STYLE_LIST_ICON_SIZE,    ALGUI_STYLE_LIST_ITEM_GAP,
};

alg_color to_abi(Color c) noexcept { return alg_color{c.r, c.g, c.b, c.a}; }

/// 一个属性"算完之后应该长什么样"：基态值 + 各状态覆盖值
struct Computed {
    const Declaration* base = nullptr;                        ///< 基态（不带伪类）的赢家
    std::array<const Declaration*, ALG_STATE_COUNT> per_state{};  ///< 各伪类的赢家

    /// 该状态最终用的声明：状态覆盖优先，其次基态
    const Declaration* effective(int32_t state) const {
        if (state >= 0 && state < ALG_STATE_COUNT && per_state[static_cast<size_t>(state)] != nullptr) {
            return per_state[static_cast<size_t>(state)];
        }
        return base;
    }
    bool uniform() const {
        for (const Declaration* decl : per_state) {
            if (decl != nullptr) return false;
        }
        return base != nullptr;
    }
};

// 只改底色时保留按钮的明暗反馈。极深色继续变暗、极浅色继续变亮都很难看出区别。
Color button_tone(Color base, bool pressed) {
    const int luma = (299 * base.r + 587 * base.g + 114 * base.b) / 1000;
    const bool lighten = luma < (pressed ? 80 : 176);
    const auto invert = [](Color c) {
        return Color{uint8_t(255 - c.r), uint8_t(255 - c.g), uint8_t(255 - c.b), c.a};
    };
    const auto scaled = scale_rgb(lighten ? invert(base) : base, pressed ? 0.84f : 0.93f);
    return lighten ? invert(scaled) : scaled;
}

bool same_value(const Value& a, const Value& b) {
    if (a.kind != b.kind) return false;
    switch (a.kind) {
        case Value::Kind::Color:
            return a.color.r == b.color.r && a.color.g == b.color.g &&
                   a.color.b == b.color.b && a.color.a == b.color.a;
        case Value::Kind::Number:
            return a.number == b.number;
        case Value::Kind::String:
            return a.text == b.text;
        default:
            return true;
    }
}

/// 内核里该属性在该状态下的现值
Value current_value(alg_widget widget, const std::string& name, int32_t state) {
    Value out;
    const char* key = name.c_str();
    if (alg_widget_style_has(widget, key, state) == 0) return out;      // kind = None = 没设过

    // 逐个类型试：内核里同名的项只有一种类型（写入时会覆盖类型），所以这样问最省事
    const alg_color color = alg_widget_style_color(widget, key, alg_color{0, 0, 0, 0}, state);
    const char* text = alg_widget_style_string(widget, key, "", state);
    const float number = alg_widget_style_number(widget, key, 0.0f, state);
    // 判断顺序：非空字符串 → 字符串；否则若"颜色不与全零相同"→ 颜色；否则数字。
    // 这个推断不完美（黑色全零的合法颜色会被当成数字），所以下面还有 revision 校验回退：
    // 类型判错时最坏结果是"多写一次"，不会写出错误的值。
    if (text != nullptr && text[0] != '\0') {
        out.kind = Value::Kind::String;
        out.text = text;
        return out;
    }
    if (color.a != 0 || color.r != 0 || color.g != 0 || color.b != 0) {
        out.kind = Value::Kind::Color;
        out.color = Color{color.r, color.g, color.b, color.a};
        return out;
    }
    out.kind = Value::Kind::Number;
    out.number = number;
    return out;
}



/// 该属性在控件上的现状是否已经等于算出来的结果
bool already_matches(alg_widget widget, const std::string& name, const Computed& computed) {
    const bool want_any = computed.base != nullptr;
    const bool has_any = alg_widget_style_has(widget, name.c_str(), ALG_STYLE_ANY_STATE) != 0;
    if (computed.uniform()) {
        // 期望：只有"任意状态"一项，且值相同，且没有残留的状态项
        if (!has_any || !want_any) return false;
        if (!same_value(current_value(widget, name, ALG_STYLE_ANY_STATE), computed.base->value)) {
            return false;
        }
        for (int32_t state = 0; state < ALG_STATE_COUNT; ++state) {
            if (alg_widget_style_has(widget, name.c_str(), state) != 0) return false;
        }
        return true;
    }
    // 期望：逐状态写；基态项有则必须相同
    if (want_any != has_any) return false;
    if (want_any && !same_value(current_value(widget, name, ALG_STYLE_ANY_STATE), computed.base->value)) {
        return false;
    }
    for (int32_t state = 0; state < ALG_STATE_COUNT; ++state) {
        const Declaration* want = computed.effective(state);
        const bool has = alg_widget_style_has(widget, name.c_str(), state) != 0;
        if ((want != nullptr) != has) return false;
        if (want != nullptr && !same_value(current_value(widget, name, state), want->value)) {
            return false;
        }
    }
    return true;
}

} // namespace

bool is_known_property(std::string_view name) {
    return std::any_of(kKnownProperties.begin(), kKnownProperties.end(),
                       [name](const char* known) { return name == known; });
}

bool is_image_property(std::string_view name) {
    return name == ALG_STYLE_BACKGROUND_IMAGE ||
           name == ALGUI_STYLE_SCROLLBAR_TRACK_IMAGE ||
           name == ALGUI_STYLE_SCROLLBAR_THUMB_IMAGE ||
           name == ALGUI_STYLE_SCROLLBAR_DECREMENT_IMAGE ||
           name == ALGUI_STYLE_SCROLLBAR_INCREMENT_IMAGE;
}

namespace {

/// 从 `@gear` / `url(gear)` / `url("gear")` 里取出素材名字。取不到返回空串
std::string asset_name_of(std::string_view text) {
    std::string value(text);
    if (!value.empty() && value[0] == '@') return value.substr(1);
    if (value.rfind("url(", 0) == 0 && value.back() == ')') {
        std::string inner = value.substr(4, value.size() - 5);
        while (!inner.empty() && (inner.front() == ' ' || inner.front() == '"' || inner.front() == '\'')) {
            inner.erase(inner.begin());
        }
        while (!inner.empty() && (inner.back() == ' ' || inner.back() == '"' || inner.back() == '\'')) {
            inner.pop_back();
        }
        return inner;
    }
    return {};
}

/// 把一条声明写进控件；返回"值真的变了"。
/// 图像属性走专门的通道：值先解析成图像句柄 —— 解析不出来就什么都不写，
/// 让控件保留上一张图（悄悄变空白是最难查的那种"样式没生效"）。
bool write_value(alg_widget widget, const std::string& name, int32_t state, const Value& value,
                 ImageResolver* images) {
    if (is_image_property(name)) {
        std::string asset = asset_name_of(value.text);
        if (asset.empty()) return false;                 // 不是 @名字/url() → 交给上层报"写法不对"
        if (images == nullptr || !images->resolve) return false;
        alg_image image = images->resolve(asset);       // 失败时 resolver 已把原因写进 diagnostics
        if (image == 0) return false;
        const uint32_t before = alg_widget_style_revision(widget);
        alg_widget_set_style_image(widget, name.c_str(), image, state);
        return alg_widget_style_revision(widget) != before;
    }

    switch (value.kind) {
        case Value::Kind::Color:
            if (state == StyleSheet::kAnyStateSlot) {
                alg_widget_set_style_color_all(widget, name.c_str(), to_abi(value.color));
            } else {
                alg_widget_set_style_color(widget, name.c_str(), to_abi(value.color), state);
            }
            return true;
        case Value::Kind::Number:
            alg_widget_set_style_number(widget, name.c_str(), value.number, state);
            return true;
        case Value::Kind::String:
            alg_widget_set_style_string(widget, name.c_str(), value.text.c_str(), state);
            return true;
        default:
            return false;
    }
}

} // namespace

ApplyReport apply_declarations(alg_widget widget, const std::vector<Declaration>& declarations,
                               int32_t state, ImageResolver* images) {
    ApplyReport report;
    if (widget == 0) return report;
    for (const Declaration& decl : declarations) {
        if (decl.value.kind == Value::Kind::None) continue;   // 值没解析成功：不写，也不冒充"已应用"
        ++report.written_properties;
        if (!is_known_property(decl.name) && decl.name.rfind("--", 0) != 0) {
            ++report.unknown_properties;
        }
        const uint32_t before = alg_widget_style_revision(widget);
        write_value(widget, decl.name, state, decl.value, images);
        if (alg_widget_style_revision(widget) != before) ++report.changed_properties;
    }
    return report;
}

ApplyReport apply_style(alg_widget widget, const StyleSheet& sheet,
                        const StyleSheet::Match& element,
                        const std::vector<Declaration>* inline_overrides,
                        ImageResolver* images,
                        std::vector<std::string>* applied_properties) {
    ApplyReport report;
    if (widget == 0) return report;

    std::map<std::string, Computed> computed;
    for (const Declaration* decl : sheet.resolve(element, StyleSheet::kAnyStateSlot)) {
        if (decl->value.kind == Value::Kind::None) continue;
        computed[decl->name].base = decl;
    }
    for (int32_t state = 0; state < ALG_STATE_COUNT; ++state) {
        for (const Declaration* decl : sheet.resolve(element, state)) {
            if (decl->value.kind == Value::Kind::None) continue;
            computed[decl->name].per_state[static_cast<size_t>(state)] = decl;
        }
    }

    if (inline_overrides != nullptr) {
        for (const Declaration& decl : *inline_overrides) {
            if (decl.value.kind == Value::Kind::None) continue;
            Computed& slot = computed[decl.name];
            slot.base = &decl;
            slot.per_state = {};
        }
    }

    // 在样式计算阶段补足缺失的状态。显式指定同色也有效，直接调用 C API 设全状态色不受影响。
    Declaration hover, pressed;
    const auto matches = [&](std::string_view qualified) {
        return element.type == qualified || element.type == qualified.substr(sizeof("algui.") - 1);
    };
    if (element.type == "button" || matches(ALGUI_CLASS_ICON_BUTTON) || matches(ALGUI_CLASS_COMBO_BOX)) {
        const auto it = computed.find(ALG_STYLE_BACKGROUND);
        if (it != computed.end() && it->second.base && it->second.base->value.kind == Value::Kind::Color) {
            Computed& bg = it->second;
            const auto supply = [&](int state, Declaration& out) {
                if (bg.per_state[state]) return;
                out.value.kind = Value::Kind::Color;
                out.value.color = button_tone(bg.base->value.color, state == ALG_STATE_PRESSED);
                bg.per_state[state] = &out;
            };
            supply(ALG_STATE_HOVER, hover);
            supply(ALG_STATE_PRESSED, pressed);
        }
    }

    // 复位新样式表已移除的属性，避免旧主题残留。
    if (applied_properties != nullptr) {
        for (const std::string& prev_name : *applied_properties) {
            if (computed.find(prev_name) != computed.end()) continue;
            const uint32_t before = alg_widget_style_revision(widget);
            alg_widget_reset_style(widget, prev_name.c_str());
            if (alg_widget_style_revision(widget) != before) {
                ++report.changed_properties;
                report.changed_names.push_back(prev_name);
            }
        }
    }

    std::vector<std::string> next_applied;
    next_applied.reserve(computed.size());

    auto resolve_image_decl = [&](const Declaration* decl) -> alg_image {
        if (decl == 0 || images == 0 || !images->resolve) return 0;
        const std::string asset = asset_name_of(decl->value.text);
        if (asset.empty()) return 0;
        return images->resolve(asset);
    };

    for (const auto& [name, values] : computed) {
        if (!is_known_property(name) && name.rfind("--", 0) != 0) ++report.unknown_properties;
        ++report.written_properties;
        next_applied.push_back(name);

        if (is_image_property(name)) {
            // 图像属性先解析句柄再比对差异与写入：
            // 1) 与现值一致 ⇒ 0 次写入（换肤/重套保持幂等）；
            // 2) 解析失败 ⇒ 不 reset 旧图，兑现 apply.h 保留上一张图的契约。
            alg_image base_img = resolve_image_decl(values.base);
            std::array<alg_image, ALG_STATE_COUNT> state_imgs{};
            bool any_resolved = base_img != 0;
            if (!values.uniform()) {
                for (int32_t st = 0; st < ALG_STATE_COUNT; ++st) {
                    const Declaration* d = values.effective(st);
                    if (d == values.base) state_imgs[static_cast<size_t>(st)] = base_img;
                    else state_imgs[static_cast<size_t>(st)] = resolve_image_decl(d);
                    if (state_imgs[static_cast<size_t>(st)] != 0) any_resolved = true;
                }
            }
            if (!any_resolved) continue;

            bool img_matches = true;
            if (values.uniform()) {
                const bool has_any = alg_widget_style_has(widget, name.c_str(), ALG_STYLE_ANY_STATE) != 0;
                alg_image cur = alg_widget_style_image(widget, name.c_str(), 0, ALG_STYLE_ANY_STATE);
                if (!has_any || cur != base_img) img_matches = false;
                for (int32_t st = 0; st < ALG_STATE_COUNT && img_matches; ++st) {
                    if (alg_widget_style_has(widget, name.c_str(), st) != 0) img_matches = false;
                }
            } else {
                const bool want_any = base_img != 0;
                const bool has_any = alg_widget_style_has(widget, name.c_str(), ALG_STYLE_ANY_STATE) != 0;
                if (want_any != has_any ||
                    (want_any && alg_widget_style_image(widget, name.c_str(), 0, ALG_STYLE_ANY_STATE) != base_img)) {
                    img_matches = false;
                }
                for (int32_t st = 0; st < ALG_STATE_COUNT && img_matches; ++st) {
                    alg_image want = state_imgs[static_cast<size_t>(st)];
                    const bool has = alg_widget_style_has(widget, name.c_str(), st) != 0;
                    if ((want != 0) != has ||
                        (want != 0 && alg_widget_style_image(widget, name.c_str(), 0, st) != want)) {
                        img_matches = false;
                    }
                }
            }
            if (img_matches) continue;

            alg_widget_reset_style(widget, name.c_str());
            if (values.uniform()) {
                alg_widget_set_style_image(widget, name.c_str(), base_img, ALG_STYLE_ANY_STATE);
            } else {
                if (base_img != 0) {
                    alg_widget_set_style_image(widget, name.c_str(), base_img, ALG_STYLE_ANY_STATE);
                }
                for (int32_t st = 0; st < ALG_STATE_COUNT; ++st) {
                    if (state_imgs[static_cast<size_t>(st)] != 0) {
                        alg_widget_set_style_image(widget, name.c_str(), state_imgs[static_cast<size_t>(st)], st);
                    }
                }
            }
            ++report.changed_properties;
            report.changed_names.push_back(name);
            continue;
        }

        if (already_matches(widget, name, values)) continue;

        alg_widget_reset_style(widget, name.c_str());
        if (values.uniform()) {
            write_value(widget, name, StyleSheet::kAnyStateSlot, values.base->value, images);
        } else {
            if (values.base != nullptr) {
                write_value(widget, name, StyleSheet::kAnyStateSlot, values.base->value, images);
            }
            for (int32_t state = 0; state < ALG_STATE_COUNT; ++state) {
                const Declaration* decl = values.effective(state);
                if (decl != nullptr) write_value(widget, name, state, decl->value, images);
            }
        }
        ++report.changed_properties;
        report.changed_names.push_back(name);
    }

    if (applied_properties != nullptr) {
        *applied_properties = std::move(next_applied);
    }
    return report;
}

} // namespace alg::decl
