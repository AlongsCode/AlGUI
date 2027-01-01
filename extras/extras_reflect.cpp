// AlGUI 内置标准组件反射注册表。
//
// 所有内置控件与扩展控件在此统一登记：
//   - 中文名称、分类、说明、默认尺寸、容器标记
//   - 属性表（含类型、默认值、分组线、枚举映射 "标签=值|..."）
//   - 事件表（规范英文键 + 中文事件名）
//   - 字符串化属性读写与事件绑定适配器
// 声明式层（alg_decl）、多语言绑定与外部可视化设计器均自动读取此注册表。
#include "extras_reflect_internal.h"
#include "shared/reflect.h"

namespace algui::reflect_detail {
namespace {

alg_event_value integer(int32_t n) {
    alg_event_value v{};
    v.kind = ALG_EVENT_INT;
    v.i32 = n;
    return v;
}
alg_event_value boolean(int32_t b) {
    auto v = integer(b != 0);
    v.kind = ALG_EVENT_BOOL;
    return v;
}
alg_event_value real(double n) {
    alg_event_value v{};
    v.kind = ALG_EVENT_DOUBLE;
    v.f64 = n;
    return v;
}
alg_event_value text(const char* s) {
    alg_event_value v{};
    v.kind = ALG_EVENT_TEXT;
    v.text_utf8 = s ? s : "";
    return v;
}
void emit(alg_widget w, void* slot, std::initializer_list<alg_event_value> args) {
    alg_widget_reflect_fire_event_ex(w, slot, args.begin(), static_cast<int32_t>(args.size()), nullptr);
}

struct EventDecl {
    alg_event_meta meta;
    alg_event_signature signature;
};

constexpr EventDecl E(const char* key, const char* label, const char* explain) {
    return {{sizeof(alg_event_meta), key, label, explain}, {sizeof(alg_event_signature), nullptr, 0, ALG_EVENT_VOID}};
}

template <size_t N>
constexpr EventDecl E(const char* key, const char* label, const char* explain,
                      const alg_event_arg_meta (&args)[N], int32_t result = ALG_EVENT_VOID) {
    static_assert(N <= ALG_EVENT_MAX_ARGS);
    return {{sizeof(alg_event_meta), key, label, explain},
            {sizeof(alg_event_signature), args, static_cast<int32_t>(N), result}};
}

template <size_t N>
struct EventTable {
    alg_event_meta meta[N];
    alg_event_signature signatures[N];

    template <class... T>
    constexpr EventTable(T... event) : meta{event.meta...}, signatures{event.signature...} {}
};
template <class... T> EventTable(T...) -> EventTable<sizeof...(T)>;

constexpr alg_event_arg_meta kChecked[]     = {{"是否选中", ALG_EVENT_BOOL}};
constexpr alg_event_arg_meta kSwitchOn[]    = {{"是否开启", ALG_EVENT_BOOL}};
constexpr alg_event_arg_meta kIndex[]       = {{"索引", ALG_EVENT_INT}};
constexpr alg_event_arg_meta kValue[]       = {{"当前值", ALG_EVENT_INT}};
constexpr alg_event_arg_meta kDelta[]       = {{"增量", ALG_EVENT_INT}};
constexpr alg_event_arg_meta kPosition[]    = {{"当前位置", ALG_EVENT_DOUBLE}};
constexpr alg_event_arg_meta kLink[]        = {{"索引", ALG_EVENT_INT}, {"网址", ALG_EVENT_TEXT}};
constexpr alg_event_arg_meta kGroupChange[] = {{"分组索引", ALG_EVENT_INT}, {"是否展开", ALG_EVENT_BOOL}};
constexpr alg_event_arg_meta kMenuItem[]    = {{"分组标识", ALG_EVENT_INT}, {"项目标识", ALG_EVENT_INT}};
constexpr alg_event_arg_meta kDate[]        = {{"年", ALG_EVENT_INT}, {"月", ALG_EVENT_INT}, {"日", ALG_EVENT_INT}};
constexpr alg_event_arg_meta kHotkey[]      = {{"修饰键", ALG_EVENT_INT}, {"键码", ALG_EVENT_INT}};
constexpr alg_event_arg_meta kIp[]          = {{"第一段", ALG_EVENT_INT}, {"第二段", ALG_EVENT_INT},
                                               {"第三段", ALG_EVENT_INT}, {"第四段", ALG_EVENT_INT}};
constexpr alg_event_arg_meta kColor[]       = {{"红", ALG_EVENT_INT}, {"绿", ALG_EVENT_INT},
                                               {"蓝", ALG_EVENT_INT}, {"不透明度", ALG_EVENT_INT}};
constexpr alg_event_arg_meta kRow[]         = {{"行号", ALG_EVENT_INT}};
constexpr alg_event_arg_meta kCellEdit[]    = {{"行号", ALG_EVENT_INT}, {"列号", ALG_EVENT_INT}, {"新内容", ALG_EVENT_TEXT}};
constexpr alg_event_arg_meta kNode[]        = {{"节点标识", ALG_EVENT_INT}};
constexpr alg_event_arg_meta kMarker[]      = {{"标记标识", ALG_EVENT_INT}, {"位置", ALG_EVENT_DOUBLE}};
constexpr alg_event_arg_meta kSize[]        = {{"行数", ALG_EVENT_INT}, {"列数", ALG_EVENT_INT}};
constexpr alg_event_arg_meta kMenuPick[]    = {{"菜单标识", ALG_EVENT_INT}};
constexpr alg_event_arg_meta kCommand[]     = {{"命令号", ALG_EVENT_INT}};
constexpr alg_event_arg_meta kPanel[]       = {{"面板索引", ALG_EVENT_INT}, {"单击类型", ALG_EVENT_INT}};

constexpr EventTable kEvClick      = { E("click",    "被单击",       "单击组件时触发") };
constexpr EventTable kEvEditChange = { E("change",   "内容被改变",   "输入或修改内容后触发") };
constexpr EventTable kEvCheckSel   = { E("change",   "被选择",       "选中状态改变时触发", kChecked) };
constexpr EventTable kEvSwitchChg  = { E("change",   "状态被改变",   "开关开启或关闭时触发", kSwitchOn) };
constexpr EventTable kEvSliderChg  = { E("change",   "位置被改变",   "滑块位置发生变化时触发", kPosition) };
constexpr EventTable kEvComboSel   = { E("change",   "列表项被选择", "切换下拉列表选中项时触发", kIndex) };
constexpr EventTable kEvNumber     = {
    E("change", "内容被改变", "当前数值变化时触发", kValue),
    E("delta",  "即将增减", "按键、滚轮或箭头调整数值前触发，返回真取消本次调整", kDelta, ALG_EVENT_BOOL),
};
constexpr EventTable kEvLinkAct    = { E("activate", "链接被点击",   "单击或回车激活超链接时触发", kLink) };
constexpr EventTable kEvImgChg     = { E("change",   "翻页被改变",   "幻灯片翻页切换图片时触发", kIndex) };
constexpr EventTable kEvSplitBtn   = {
    E("click",    "被单击",     "点击主按钮区时触发"),
    E("dropdown", "下拉被单击", "点击右侧下拉箭头区时触发"),
};
constexpr EventTable kEvTabChg     = { E("change", "页被切换", "用户切换当前选项卡页时触发", kIndex) };
constexpr EventTable kEvSegmented  = { E("change", "被选择", "切换当前选项时触发", kIndex) };
constexpr EventTable kEvAccChg     = { E("change", "分组被切换", "手风琴分组展开或收起时触发", kGroupChange) };
constexpr EventTable kEvRollMenu   = {
    E("select", "项目被选择", "卷帘菜单选中项变化时触发", kMenuItem),
    E("click",  "项目被单击", "单击卷帘菜单项时触发", kMenuItem),
};
constexpr EventTable kEvDateChg    = { E("change", "日期被改变", "选中日期发生变化时触发", kDate) };
constexpr EventTable kEvCalendar   = {
    E("change",   "日期被改变", "月历选中日期变化时触发", kDate),
    E("activate", "日期被选中", "用户点击或回车确认日期时触发", kDate),
};
constexpr EventTable kEvHotkey     = { E("change", "内容被改变", "组合键变化时触发", kHotkey) };
constexpr EventTable kEvIp         = { E("change", "内容被改变", "地址变化时触发", kIp) };
constexpr EventTable kEvColorPick  = {
    E("change", "颜色被改变", "预览颜色变化时实时触发", kColor),
    E("commit", "颜色被确定", "确认选定最终颜色时触发", kColor),
};
constexpr EventTable kEvListView   = {
    E("select",    "列表项被选择", "列表选中行发生变化时触发", kRow),
    E("activate",  "被双击",       "双击列表项或按回车激活时触发", kRow),
    E("cell-edit", "单元格被编辑", "电子表格模式下提交单元格编辑时触发", kCellEdit),
};
constexpr EventTable kEvTree       = {
    E("select",   "项目被选择", "树型框选中节点变化时触发", kNode),
    E("activate", "项目被激活", "点击或回车激活树节点时触发，返回真表示已处理", kNode, ALG_EVENT_BOOL),
};
constexpr EventTable kEvVectorChg  = { E("change", "图形被改变", "选中、移动或变换图元后触发", kIndex) };
constexpr EventTable kEvSheetTabs  = {
    E("change", "工作表被切换", "用户切换当前工作表标签时触发", kIndex),
    E("add",    "新建工作表",   "点击右侧加号新建工作表时触发"),
};
constexpr EventTable kEvRulerChg   = { E("change", "标记被移动", "拖动标尺缩进或边界游标时触发", kMarker) };
constexpr EventTable kEvMatrixPick = { E("pick", "网格被选中", "用户点击确认行列尺寸时触发", kSize) };
constexpr EventTable kEvPaintBox   = {
    E("paint",         "被重绘",   "画布需要重绘时触发（也支持异步协程直接调用画布_开始绘制/提交绘制）"),
    E("pointer_down",  "指针按下", "鼠标左键或触点在画布内按下时触发"),
    E("pointer_move",  "指针移动", "指针在画布内移动时触发"),
    E("pointer_up",    "指针抬起", "指针在画布内抬起时触发"),
    E("pointer_leave", "指针离开", "指针离开画布区域时触发"),
    E("wheel",         "滚轮滚动", "在画布内滚动滚轮时触发"),
    E("double_click",  "被双击",   "左键双击画布时触发"),
};
constexpr EventTable kEvMenuBar   = { E("pick",    "菜单项被选择", "点击菜单栏下任意菜单项时触发", kMenuPick) };
constexpr EventTable kEvToolbar   = { E("command", "按钮被单击",   "点击工具条按钮时触发", kCommand) };
constexpr EventTable kEvStatusBar = { E("click",   "面板被单击",   "点击状态条面板时触发", kPanel) };

struct Builtin {
    alg_widget_class_meta meta;
    const alg_event_signature* signatures;
};

template <size_t NE>
Builtin make_meta(const char* cls, const char* sh, const char* disp,
                  const char* cat, const char* explain,
                  float w, float h, uint32_t flags,
                  PropSpan props,
                  const EventTable<NE>& events,
                  alg_reflect_set_prop_fn set_fn = nullptr,
                  alg_reflect_get_prop_fn get_fn = nullptr,
                  alg_reflect_bind_event_fn bind_fn = nullptr) {
    return {{sizeof(alg_widget_class_meta), cls, sh, disp, cat, explain, w, h,
            flags | ALG_CLASS_META_DESIGNABLE,
            props.data, props.count, events.meta, static_cast<int32_t>(NE),
            set_fn, get_fn, bind_fn, nullptr}, events.signatures};
}

Builtin make_meta_no_ev(const char* cls, const char* sh, const char* disp,
                        const char* cat, const char* explain,
                        float w, float h, uint32_t flags,
                        PropSpan props,
                        alg_reflect_set_prop_fn set_fn = nullptr,
                        alg_reflect_get_prop_fn get_fn = nullptr,
                        alg_reflect_bind_event_fn bind_fn = nullptr) {
    return {{sizeof(alg_widget_class_meta), cls, sh, disp, cat, explain, w, h,
            flags | ALG_CLASS_META_DESIGNABLE,
            props.data, props.count, nullptr, 0,
            set_fn, get_fn, bind_fn, nullptr}, nullptr};
}

const Builtin* builtin_table(int32_t& out_count) {
    static const Builtin kBuiltins[] = {
        // 0..12：原有 13 个核心组件（严格保持顺序与短名）
        make_meta_no_ev("container",               "container",       "容器",       "布局", "跨平台布局容器（支持自由/纵向/横向/网格/锚点布局）", 180, 120, ALG_CLASS_META_CONTAINER, props_container()),
        make_meta_no_ev("label",                   "label",           "标签",       "基础", "AlGUI 文本标签",                                   120, 28,  0,                        props_label()),
        make_meta      ("button",                  "button",          "按钮",       "基础", "AlGUI 按钮",                                       104, 36,  0,                        props_button(),         kEvClick,      nullptr,           nullptr,          button_bind),
        make_meta      (ALGUI_CLASS_EDIT_BOX,      "edit_box",        "编辑框",     "输入", "AlGUI 单行/多行/密码/搜索编辑框",                   160, 32,  0,                        props_edit(),           kEvEditChange, nullptr,           nullptr,          edit_bind),
        make_meta      (ALGUI_CLASS_CHECK_BOX,     "check_box",       "选择框",     "输入", "AlGUI 复选框",                                     110, 28,  0,                        props_check(),          kEvCheckSel,   check_set,         check_get,        check_bind),
        make_meta      (ALGUI_CLASS_SWITCH,        "switch",          "开关",       "输入", "AlGUI 现代滑动开关（支持标准胶囊与日夜切换形态）",   54,  28,  0,                        props_switch(),         kEvSwitchChg,  switch_set,        switch_get,       switch_bind),
        make_meta      (ALGUI_CLASS_RADIO,         "radio",           "单选框",     "输入", "AlGUI 分组互斥单选框",                             110, 28,  0,                        props_radio(),          kEvCheckSel,   radio_set,         radio_get,        radio_bind),
        make_meta_no_ev(ALGUI_CLASS_PROGRESS_BAR,  "progress_bar",    "进度条",     "展示", "AlGUI 进度条",                                     180, 22,  0,                        props_progress(),                      progress_set,      progress_get),
        make_meta      (ALGUI_CLASS_SLIDER,        "slider",          "滑块条",     "输入", "AlGUI 横向/竖向滑块条",                            180, 28,  0,                        props_slider(),         kEvSliderChg,  slider_set,        slider_get,       slider_bind),
        make_meta      (ALGUI_CLASS_COMBO_BOX,     "combo_box",       "组合框",     "输入", "AlGUI 下拉组合框",                                 150, 32,  0,                        props_combo(),          kEvComboSel,   combo_set,         combo_get,        combo_bind),
        make_meta      (ALGUI_CLASS_NUMBER_BOX,    "number_box",      "数字框",     "输入", "AlGUI 整数微调数字框",                             120, 32,  0,                        props_number(),         kEvNumber,     number_set,        number_get,       number_bind),
        make_meta_no_ev(ALGUI_CLASS_GROUP_BOX,     "group_box",       "分组框",     "布局", "AlGUI 带标题分组框容器",                           200, 130, ALG_CLASS_META_CONTAINER, props_group()),
        make_meta      (ALGUI_CLASS_HYPERLINK,     "hyperlink",       "超链接",     "基础", "AlGUI 富标记超链接标签",                           140, 28,  0,                        props_hyperlink(),      kEvLinkAct,    hyperlink_set,     hyperlink_get,    hyperlink_bind),

        // 13..36：常用跨平台标准组件
        make_meta      (ALGUI_CLASS_IMAGE_VIEW,     "image_view",      "图片框",     "展示", "跨平台图片与幻灯片展示组件（支持 PNG/JPEG/SVG）",  160, 120, 0,                        props_image_view(),      kEvImgChg,     image_view_set,    image_view_get,   image_view_bind),
        make_meta      (ALGUI_CLASS_ICON_BUTTON,    "icon_button",     "图标按钮",   "基础", "带图标与文字对齐的跨平台按钮",                     116, 36,  0,                        props_icon_btn(),        kEvClick,      icon_btn_set,      icon_btn_get,     button_bind),
        make_meta      (ALGUI_CLASS_SPLIT_BUTTON,   "split_button",    "分体按钮",   "基础", "主操作与右侧下拉箭头分离的双功能按钮",              128, 34,  0,                        props_split_btn(),       kEvSplitBtn,   split_btn_set,     nullptr,          split_btn_bind),
        make_meta_no_ev(ALGUI_CLASS_SCROLL_VIEW,    "scroll_view",     "滚动视图",   "布局", "带平滑滚动条的跨平台滚动容器",                     220, 160, ALG_CLASS_META_CONTAINER, props_scroll_view()),
        make_meta      (ALGUI_CLASS_TAB,            "tab",             "选项卡",     "导航", "支持四向停靠与多种现代风格的多页选项卡",           280, 180, ALG_CLASS_META_CONTAINER, props_tab(),            kEvTabChg,     tab_set,           tab_get,          tab_bind),
        make_meta      (ALGUI_CLASS_SEGMENTED,      "segmented",       "分段选择器", "导航", "带滑动高亮胶囊的多段互斥选择器",                   220, 34,  0,                        props_segmented(),      kEvSegmented,  segmented_set,     segmented_get,    segmented_bind),
        make_meta_no_ev(ALGUI_CLASS_SPLITTER,       "splitter",        "分割条",     "布局", "可拖拽调整比例的水平/竖直分割面板容器",            260, 160, ALG_CLASS_META_CONTAINER, props_splitter(),                      splitter_set,      splitter_get),
        make_meta      (ALGUI_CLASS_ACCORDION,      "accordion",       "手风琴",     "导航", "带动画展开/收起的多分组折叠侧栏",                  220, 180, 0,                        props_accordion(),      kEvAccChg,     accordion_set,     accordion_get,    accordion_bind),
        make_meta      (ALGUI_CLASS_ROLL_MENU,      "roll_menu",       "卷帘菜单",   "导航", "支持普通与 Outlook 模式的分组导航菜单",            200, 220, 0,                        props_roll_menu(),       kEvRollMenu,   roll_menu_set,     roll_menu_get,    roll_menu_bind),
        make_meta_no_ev(ALGUI_CLASS_CIRCLE_PROGRESS,"circle_progress", "环形进度",   "展示", "带中心百分比显示的环形进度指示器",                 92,  92,  0,                        props_circle_progress(),                circle_set,        circle_get),
        make_meta_no_ev(ALGUI_CLASS_SPINNER,        "spinner",         "加载指示器", "展示", "流畅逐帧旋转的加载等待指示器",                     48,  48,  0,                        props_spinner()),
        make_meta      (ALGUI_CLASS_DATE_BOX,       "date_box",        "日期框",     "输入", "可弹出月历选择的跨平台日期输入框",                 156, 32,  0,                        props_date_box(),        kEvDateChg,    date_box_set,      date_box_get,     date_box_bind),
        make_meta      (ALGUI_CLASS_CALENDAR,       "calendar",        "月历",       "输入", "支持键盘与鼠标导航的跨平台月历组件",               248, 224, 0,                        props_calendar(),       kEvCalendar,   calendar_set,      calendar_get,     calendar_bind),
        make_meta      (ALGUI_CLASS_HOTKEY_BOX,     "hotkey_box",      "热键框",     "输入", "捕获组合快捷键的输入框",                           156, 32,  0,                        props_hotkey(),         kEvHotkey,     nullptr,           hotkey_get,       hotkey_bind),
        make_meta      (ALGUI_CLASS_IP_ADDRESS,     "ip_address",      "IP地址框",   "输入", "四段式 IPv4 地址专用输入框",                       180, 32,  0,                        props_ip_address(),      kEvIp,         ip_set,            ip_get,           ip_bind),
        make_meta      (ALGUI_CLASS_COLOR_PICKER,   "color_picker",    "颜色选择器", "输入", "带色板与 HSV 取色弹层的取色器",                    120, 32,  0,                        props_color_picker(),    kEvColorPick,  color_picker_set,  color_picker_get, color_picker_bind),
        make_meta      (ALGUI_CLASS_LIST_VIEW,      "list_view",       "列表框",     "数据", "支持报表/列表/图标/平铺四视图与电子表格网格（冻结列/自动填充柄/TSV剪贴板/撤销）", 260, 168, 0, props_list_view(), kEvListView, list_view_set, list_view_get, list_view_bind),
        make_meta      (ALGUI_CLASS_TREE,           "tree",            "树型框",     "数据", "支持折叠展开与复选框的树状层级视图",               200, 180, 0,                        props_tree(),           kEvTree,       tree_set,          tree_get,         tree_bind),
        make_meta_no_ev(ALGUI_CLASS_RICH_TEXT,      "rich_text",       "富文本框",   "输入", "支持多段与富文本格式的跨平台编辑器",               240, 140, 0,                        props_rich_text(),                      rich_text_set,     rich_text_get),
        make_meta_no_ev(ALGUI_CLASS_LINE_CHART,     "line_chart",      "折线图",     "图表", "带网格与面积填充的矢量折线趋势图",                 260, 160, 0,                        props_line_chart(),                     line_chart_set,    line_chart_get),
        make_meta_no_ev(ALGUI_CLASS_BAR_CHART,      "bar_chart",       "柱状图",     "图表", "支持堆叠与立体深度的分类柱状图",                   260, 160, 0,                        props_bar_chart(),                      bar_chart_set,     bar_chart_get),
        make_meta_no_ev(ALGUI_CLASS_PIE_CHART,      "pie_chart",       "饼图",       "图表", "支持实心/环形/立体深度的比例饼图",                 220, 180, 0,                        props_pie_chart(),                      pie_chart_set,     nullptr),
        make_meta_no_ev(ALGUI_CLASS_ART_TEXT,       "art_text",        "艺术字",     "展示", "支持特效与弧形路径的矢量艺术字",                   200, 56,  0,                        props_art_text(),                       art_text_set,      nullptr),
        make_meta_no_ev(ALGUI_CLASS_SEAL_STAMP,     "seal_stamp",      "电子印章",   "展示", "支持圆形/椭圆/矩形与五角星的矢量电子印章",         120, 120, 0,                        props_seal_stamp(),                     seal_stamp_set,    nullptr),

        // 37..43：办公报表、矢量画布与独立滚动条套件
        make_meta_no_ev(ALGUI_CLASS_SLASH_TABLE,    "slash_table",     "报表表格",   "办公", "办公报表表格（双线/三线拐角斜接复合边框 + 中文斜线表头 + 底纹）", 320, 176, 0, props_slash_table(),                   slash_table_set,   slash_table_get),
        make_meta      (ALGUI_CLASS_VECTOR_CANVAS,  "vector_canvas",   "矢量画布",   "办公", "跨平台矢量画板与流程图编辑器（8向缩放/旋转手柄/网格磁吸）",   280, 160, 0, props_vector_canvas(), kEvVectorChg,   vector_canvas_set, vector_canvas_get, vector_canvas_bind),
        make_meta      (ALGUI_CLASS_SHEET_TABS,     "sheet_tabs",      "工作表标签", "办公", "电子表格底部梯形多工作表标签栏（支持新建页签与分割比例）",         300, 28,  0, props_sheet_tabs(),    kEvSheetTabs,   sheet_tabs_set,    sheet_tabs_get,    sheet_tabs_bind),
        make_meta      (ALGUI_CLASS_RULER,          "ruler",           "刻度标尺",   "办公", "自适应办公刻度标尺（px/mm/cm/in/pt 切换与实时游标线）",            280, 28,  0, props_ruler(),        kEvRulerChg,    ruler_set,         ruler_get,         ruler_bind),
        make_meta      (ALGUI_CLASS_SCROLLBAR,      "scrollbar",       "滚动条",     "布局", "独立水平/竖直跨平台滚动条（支持自定义滑块与轨道配色）",            16,  140, 0, props_scrollbar(),    kEvSliderChg,   scrollbar_set,     scrollbar_get,     scrollbar_bind),
        make_meta      (ALGUI_CLASS_MATRIX_PICKER,  "matrix_picker",   "矩阵选择器", "办公", "所见即所得行列网格尺寸选择器（办公插入表格同款）",                 176, 148, 0, props_matrix_picker(), kEvMatrixPick,  matrix_picker_set, matrix_picker_get, matrix_picker_bind),
        make_meta      (ALGUI_CLASS_PAINT_BOX,      "paint_box",       "自绘画布",   "展示", "跨平台自定义绘制与微交互动画画布（支持 Skia 路径/滤镜/3D 与异步帧循环）", 320, 200, 0, props_paint_box(), kEvPaintBox, paint_box_set, paint_box_get, paint_box_bind),

        // 44..46：桌面标准菜单栏、工具条与状态条
        make_meta      (ALGUI_CLASS_MENU_BAR,       "menu_bar",        "菜单栏",     "导航", "跨平台桌面顶栏多级下拉菜单（支持快捷键提示、勾选与分隔线）",       420, 30,  0, props_menu_bar(),  kEvMenuBar,  menu_bar_set,   menu_bar_get,   menu_bar_bind),
        make_meta      (ALGUI_CLASS_TOOLBAR,        "toolbar",         "工具条",     "导航", "跨平台桌面工具栏（支持按钮、可勾选状态、分隔线、弹簧与溢出菜单）", 420, 34,  0, props_toolbar(),  kEvToolbar,  toolbar_set,    toolbar_get,    toolbar_bind),
        make_meta      (ALGUI_CLASS_STATUSBAR,      "status_bar",      "状态条",     "导航", "跨平台底部多面板状态栏（支持定宽/弹性分栏、单格模式与缩放握把）", 420, 26,  0, props_status_bar(),kEvStatusBar,status_bar_set, status_bar_get, status_bar_bind),

        // 47..48：内置跨平台农历日期框与农历月历（复用日历渲染内核，暴露全套公农历属性）
        make_meta      (ALGUI_CLASS_LUNAR_DATE_BOX, "lunar_date_box",  "农历日期框", "输入", "跨平台农历下拉选择框（支持干支、属相、节气、节日与自定义格式化文本）", 248, 34,  0, props_lunar_date_box(),  kEvDateChg,  date_box_set, date_box_get, date_box_bind),
        make_meta      (ALGUI_CLASS_LUNAR_CALENDAR, "lunar_calendar",  "农历月历",   "输入", "跨平台双行农历月历（内置 1900-2100 农历、干支生肖、二十四节气与节日）", 268, 268, 0, props_lunar_calendar(), kEvCalendar, calendar_set, calendar_get, calendar_bind),
        make_meta_no_ev(ALGUI_CLASS_PAGE_HOST, "page_host", "页面容器", "布局", "挂载页面，管理切换动画、焦点和返回手势", 320, 420, ALG_CLASS_META_CONTAINER, props_page_host()),
    };
    out_count = static_cast<int32_t>(sizeof(kBuiltins) / sizeof(kBuiltins[0]));
    return kBuiltins;
}

std::string_view strip_prefix(std::string_view s) {
    if (s.starts_with("algui.")) s.remove_prefix(6);
    return s;
}

const Builtin* find_builtin(std::string_view q) {
    int32_t count = 0;
    const Builtin* list = builtin_table(count);
    const auto sq = strip_prefix(q);
    for (int32_t i = 0; i < count; ++i) {
        const auto& m = list[i].meta;
        if (q == m.class_name_utf8 || q == m.short_name_utf8 || q == m.display_name_utf8 || sq == m.short_name_utf8)
            return &list[i];
    }
    if (sq == "column" || sq == "row" || sq == "grid" || sq == "anchor" || sq == "box" || sq == "div")
        return &list[0];
    return nullptr;
}

} // namespace

void ALG_CALL fire_void(alg_widget w, void* slot) { alg_widget_reflect_fire_event(w, slot); }
void ALG_CALL fire_i32(alg_widget w, int32_t n, void* slot) { emit(w, slot, {integer(n)}); }
void ALG_CALL fire_bool(alg_widget w, int32_t b, void* slot) { emit(w, slot, {boolean(b)}); }
void ALG_CALL fire_checked(alg_widget w, void* slot) { fire_bool(w, algui_check_box_is_checked(w), slot); }
void ALG_CALL fire_switch(alg_widget w, void* slot) { fire_bool(w, algui_switch_is_on(w), slot); }
void ALG_CALL fire_f32(alg_widget w, float n, void* slot) { emit(w, slot, {real(n)}); }
void ALG_CALL fire_i32_i32(alg_widget w, int32_t a, int32_t b, void* slot) {
    emit(w, slot, {integer(a), integer(b)});
}
void ALG_CALL fire_expand(alg_widget w, int32_t index, int32_t expanded, void* slot) {
    emit(w, slot, {integer(index), boolean(expanded)});
}
void ALG_CALL fire_link(alg_widget w, int32_t index, const char* url, void* slot) {
    emit(w, slot, {integer(index), text(url)});
}
void ALG_CALL fire_date(alg_widget w, int32_t y, int32_t m, int32_t d, void* slot) {
    emit(w, slot, {integer(y), integer(m), integer(d)});
}
void ALG_CALL fire_color(alg_widget w, alg_color c, void* slot) {
    emit(w, slot, {integer(c.r), integer(c.g), integer(c.b), integer(c.a)});
}
void ALG_CALL fire_ip(alg_widget w, const int32_t* parts, void* slot) {
    if (parts) emit(w, slot, {integer(parts[0]), integer(parts[1]), integer(parts[2]), integer(parts[3])});
}
void ALG_CALL fire_cell_edit(alg_widget w, int32_t row, int32_t col, const char* value, void* slot) {
    emit(w, slot, {integer(row), integer(col), text(value)});
}
void ALG_CALL fire_i32_f32(alg_widget w, int32_t id, float x, void* slot) {
    emit(w, slot, {integer(id), real(x)});
}
int32_t ALG_CALL fire_tree_act(alg_widget w, int32_t id, void* slot) {
    const auto arg = integer(id);
    alg_event_value result{};
    if (!alg_widget_reflect_fire_event_ex(w, slot, &arg, 1, &result)) return 1; // 兼容旧的无返回值通知
    return result.i32 != 0;
}
int32_t ALG_CALL fire_number_delta(alg_widget w, int32_t* delta, void* slot) {
    if (!delta) return 0;
    const auto arg = integer(*delta);
    alg_event_value result{};
    return alg_widget_reflect_fire_event_ex(w, slot, &arg, 1, &result) && result.i32 != 0;
}

} // namespace algui::reflect_detail

using namespace algui::reflect_detail;

bool algui_builtin_event_signature(const char* name, const char* event, alg_event_signature& out) {
    const auto* entry = find_builtin(name);
    if (!entry) return false;
    for (int32_t i = 0; i < entry->meta.event_count; ++i) {
        const auto& ev = entry->meta.events[i];
        if (std::strcmp(event, ev.key_utf8) == 0 || std::strcmp(event, ev.label_utf8) == 0) {
            out = entry->signatures[i];
            return true;
        }
    }
    return false;
}

extern "C" {

int32_t ALG_CALL alg_widget_meta_builtin_count(void) {
    int32_t count = 0;
    (void)builtin_table(count);
    return count;
}

int32_t ALG_CALL alg_widget_meta_builtin_at(int32_t index, alg_widget_class_meta* out_meta) {
    int32_t count = 0;
    const Builtin* list = builtin_table(count);
    if (!out_meta || index < 0 || index >= count) return 0;
    *out_meta = list[index].meta;
    return 1;
}

int32_t ALG_CALL alg_widget_meta_builtin_find(const char* name_utf8, alg_widget_class_meta* out_meta) {
    if (!name_utf8 || !*name_utf8 || !out_meta) return 0;
    const auto* entry = find_builtin(name_utf8);
    if (!entry) return 0;
    *out_meta = entry->meta;
    return 1;
}

int32_t ALG_CALL algui_reflect_register_builtins(alg_engine engine) {
    if (engine == 0) return 0;
    int32_t total = 0;
    const Builtin* list = builtin_table(total);
    int32_t count = 0;
    for (int32_t i = 0; i < total; ++i) {
        const auto& entry = list[i];
        const auto& m = entry.meta;
        if (!alg_widget_meta_register(engine, &m)) continue;
        bool ok = true;
        for (int32_t j = 0; j < m.event_count; ++j) {
            const auto& sig = entry.signatures[j];
            if (!sig.arg_count && sig.result_kind == ALG_EVENT_VOID) continue;
            if (!alg_widget_meta_register_event_signature(engine, m.class_name_utf8, m.events[j].key_utf8, &sig))
                ok = false;
        }
        if (ok) ++count;
    }
    return count;
}

} // extern "C"
