// 全部内置组件的属性元数据表定义。
#include "extras_reflect_internal.h"

#include <iterator>

namespace algui::reflect_detail {
namespace {

constexpr alg_prop_meta P(const char* key, const char* label, const char* explain,
                          alg_prop_kind kind, uint32_t flags = 0,
                          const char* def = nullptr, const char* choices = nullptr) {
    return {sizeof(alg_prop_meta), key, label, explain, static_cast<int32_t>(kind), flags, def, choices};
}

constexpr uint32_t kDesign  = ALG_PROP_FLAG_DESIGN_ONLY;
constexpr uint32_t kStyle   = ALG_PROP_FLAG_STYLE;
constexpr uint32_t kGroup   = ALG_PROP_FLAG_GROUP_START;
constexpr uint32_t kSGroup  = ALG_PROP_FLAG_STYLE | ALG_PROP_FLAG_GROUP_START;
constexpr uint32_t kRO      = ALG_PROP_FLAG_READONLY;
constexpr uint32_t kROGroup = ALG_PROP_FLAG_READONLY | ALG_PROP_FLAG_GROUP_START;

constexpr char kChoicesLayout[]     = "自由定位=free|纵向排列=column|横向排列=row|网格布局=grid|锚点停靠=anchor";
constexpr char kChoicesJustify[]    = "起始=flex-start|居中=center|末尾=flex-end|两端分散=space-between|均匀分布=space-around";
constexpr char kChoicesAlignItems[] = "拉伸=stretch|起始=flex-start|居中=center|末尾=flex-end";
constexpr char kChoicesAlignSelf[]  = "自动=auto|拉伸=stretch|起始=flex-start|居中=center|末尾=flex-end";
constexpr char kChoicesFlexWrap[]   = "不换行=nowrap|换行=wrap";
constexpr char kChoicesHAlign[]     = "左对齐=left|居中=center|右对齐=right";
constexpr char kChoicesVAlign[]     = "顶对齐=top|居中=middle|底对齐=bottom";
constexpr char kChoicesWeight[]     = "常规=400|中等=500|粗体=700";
constexpr char kChoicesSwitchVar[]  = "标准胶囊=0|日夜切换=1";
constexpr char kChoicesOrient[]     = "横向=0|竖向=1";
constexpr char kChoicesImageFit[]   = "原尺寸=0|等比包含=1|等比铺满=2|拉伸铺满=3";
constexpr char kChoicesTabPlace[]   = "顶部=0|底部=1|左侧=2|右侧=3";
constexpr char kChoicesLineStyle[]  = "无边框=0|单实线=1|虚线=2|点线=3|点划线=4|等宽双线=6|外粗内细=7|外细内粗=8|三线=9";
constexpr char kChoicesDiagMode[]   = "单斜线=0|反斜线=1|双射线三区=2|三射线四区=3";
constexpr char kChoicesRulerUnit[]  = "像素(px)=0|毫米(mm)=1|厘米(cm)=2|英寸(in)=3|磅(pt)=4";
constexpr char kChoicesTabVar[]     = "滑动胶囊=0|文档卡片=1|扁平下划线=2|按钮式=3|平面按钮=4";
constexpr char kChoicesDateFmt[]    = "ISO(2026-01-15)=0|中文(2026年1月15日)=1|带星期=2|公历+农历=3";
constexpr char kChoicesRollMode[]   = "普通模式=0|Outlook模式=1";
constexpr char kChoicesListMode[]   = "报表表格=0|单列列表=1|大图标=2|平铺=3";
constexpr char kChoicesPieLabel[]   = "无标签=0|数值=1|百分比=2|数值与百分比=3";
constexpr char kChoicesSealShape[]  = "圆形=0|椭圆=1|矩形=2";
constexpr char kChoicesIconAlign[]  = "图标在左=0|图标在右=1|图标在上=2";

constexpr alg_prop_meta kContainerProps[] = {
    P("name",                   "名称",     "用于代码引用与事件绑定的唯一组件名",                       ALG_PROP_TEXT,   kDesign),
    P("class",                  "样式类",   "匹配 CSS 选择器的类名（多个以空格分隔）",                   ALG_PROP_TEXT,   kDesign),
    P("visible",                "可视",     "组件是否可见",                                           ALG_PROP_BOOL,   0,       "1"),
    P("enabled",                "可用",     "组件是否响应交互",                                       ALG_PROP_BOOL,   0,       "1"),
    P("layout",                 "布局方式", "子组件排布方式：自由定位 / 纵向 / 横向 / 网格 / 锚点",       ALG_PROP_CHOICE, kDesign | kGroup, "free", kChoicesLayout),
    P("style.gap",              "子项间距", "流式或网格布局中相邻子项之间的像素间距",                     ALG_PROP_INT,    kStyle),
    P("style.padding",          "内边距",   "容器内部四周留白（如 12 或 8 16）",                        ALG_PROP_TEXT,   kStyle),
    P("style.justify-content",  "主轴对齐", "子项沿主轴方向的对齐方式",                                 ALG_PROP_CHOICE, kStyle,  nullptr, kChoicesJustify),
    P("style.align-items",      "交叉对齐", "子项沿交叉轴方向的对齐方式",                               ALG_PROP_CHOICE, kStyle,  nullptr, kChoicesAlignItems),
    P("style.flex-wrap",        "允许换行", "子项超出主轴长度时是否折行",                               ALG_PROP_CHOICE, kStyle,  nullptr, kChoicesFlexWrap),
    P("style.grid-columns",     "网格列数", "网格布局每行列数",                                       ALG_PROP_INT,    kStyle),
    P("style.background-color", "背景颜色", "内联背景色（选默认可继承 CSS 样式表）",                     ALG_PROP_COLOR,  kSGroup, "#FFFFFF"),
    P("style.border-color",     "边框颜色", "边框颜色（选默认可继承 CSS）",                             ALG_PROP_COLOR,  kStyle,  "#D1DAE8"),
    P("style.border-width",     "边框宽度", "边框线条宽度（像素）",                                    ALG_PROP_INT,    kStyle,  "1"),
    P("style.border-radius",    "圆角半径", "四角圆角半径（像素）",                                    ALG_PROP_INT,    kStyle,  "8"),
    P("style.flex-grow",        "弹性占比", "在父级行/列容器中的弹性拉伸权重（0=固定）",                  ALG_PROP_DOUBLE, kSGroup),
    P("style.align-self",       "自身对齐", "在父级弹性容器中的独立对齐方式",                            ALG_PROP_CHOICE, kStyle,  nullptr, kChoicesAlignSelf),
    P("style.margin",           "外边距",   "组件外部留白（像素）",                                    ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kLabelProps[] = {
    P("name",                   "名称",     "用于代码引用的唯一组件名",                                 ALG_PROP_TEXT,   kDesign),
    P("text",                   "标题",     "标签显示的文本内容",                                      ALG_PROP_TEXT,   0,       "$NAME"),
    P("class",                  "样式类",   "匹配 CSS 规则的类名",                                    ALG_PROP_TEXT,   kDesign),
    P("visible",                "可视",     "组件是否可见",                                           ALG_PROP_BOOL,   0,       "1"),
    P("align",                  "水平对齐", "文本水平对齐方式",                                       ALG_PROP_CHOICE, kGroup,  nullptr, kChoicesHAlign),
    P("valign",                 "垂直对齐", "文本垂直对齐方式",                                       ALG_PROP_CHOICE, 0,       nullptr, kChoicesVAlign),
    P("wrap",                   "自动换行", "文本超宽时是否自动折行",                                  ALG_PROP_BOOL),
    P("style.color",            "文字颜色", "内联文字颜色（默认继承 CSS）",                             ALG_PROP_COLOR,  kSGroup),
    P("style.background-color", "背景颜色", "内联背景色（默认继承 CSS）",                               ALG_PROP_COLOR,  kStyle),
    P("style.font-size",        "字号",     "字体大小（像素）",                                       ALG_PROP_INT,    kStyle),
    P("style.font-weight",      "字重",     "字体粗细",                                              ALG_PROP_CHOICE, kStyle,  nullptr, kChoicesWeight),
    P("style.border-radius",    "圆角半径", "背景圆角半径（像素）",                                    ALG_PROP_INT,    kStyle),
    P("style.flex-grow",        "弹性占比", "在父级行/列容器中的弹性权重",                              ALG_PROP_DOUBLE, kSGroup),
    P("style.align-self",       "自身对齐", "在父级弹性容器中的对齐方式",                               ALG_PROP_CHOICE, kStyle,  nullptr, kChoicesAlignSelf),
    P("style.margin",           "外边距",   "外边距（像素）",                                         ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kButtonProps[] = {
    P("name",                   "名称",       "用于代码引用与事件绑定的唯一组件名",                     ALG_PROP_TEXT,   kDesign),
    P("text",                   "标题",       "按钮显示的文字",                                       ALG_PROP_TEXT,   0,       "$NAME"),
    P("class",                  "样式类",     "匹配 CSS 规则的类名（如 primary）",                     ALG_PROP_TEXT,   kDesign, "primary"),
    P("onClick",                "单击子程序", "被单击时调用的无参数子程序名",                           ALG_PROP_TEXT,   kDesign),
    P("checked",                "选中",       "按钮选中状态",                                         ALG_PROP_BOOL),
    P("visible",                "可视",       "组件是否可见",                                         ALG_PROP_BOOL,   0,       "1"),
    P("enabled",                "可用",       "组件是否可点击",                                       ALG_PROP_BOOL,   0,       "1"),
    P("style.background-color", "背景颜色",   "按钮背景色（默认继承 CSS）",                             ALG_PROP_COLOR,  kSGroup),
    P("style.color",            "文字颜色",   "按钮文字颜色（默认继承 CSS）",                           ALG_PROP_COLOR,  kStyle),
    P("style.border-color",     "边框颜色",   "按钮边框颜色",                                         ALG_PROP_COLOR,  kStyle),
    P("style.border-radius",    "圆角半径",   "圆角半径（像素）",                                     ALG_PROP_INT,    kStyle),
    P("style.font-size",        "字号",       "字体大小（像素）",                                     ALG_PROP_INT,    kStyle),
    P("style.flex-grow",        "弹性占比",   "在父级行/列容器中的弹性权重",                            ALG_PROP_DOUBLE, kSGroup),
    P("style.align-self",       "自身对齐",   "在父级弹性容器中的对齐方式",                             ALG_PROP_CHOICE, kStyle,  nullptr, kChoicesAlignSelf),
    P("style.margin",           "外边距",     "外边距（像素）",                                       ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kEditProps[] = {
    P("name",                   "名称",       "用于代码引用的唯一组件名",                               ALG_PROP_TEXT,   kDesign),
    P("text",                   "内容",       "编辑框当前文本内容",                                    ALG_PROP_TEXT,   0,       ""),
    P("class",                  "样式类",     "匹配 CSS 规则的类名",                                  ALG_PROP_TEXT,   kDesign),
    P("style.placeholder",      "提示文本",   "内容为空时显示的占位提示",                               ALG_PROP_TEXT,   kStyle,  "请输入..."),
    P("style.readonly",         "只读",       "是否禁止用户编辑",                                     ALG_PROP_BOOL,   kStyle),
    P("style.password",         "密码遮盖",   "是否以掩码显示输入内容",                                 ALG_PROP_BOOL,   kStyle),
    P("style.multiline",        "多行输入",   "是否允许多行文本输入",                                  ALG_PROP_BOOL,   kStyle),
    P("style.word-wrap",        "自动换行",   "多行模式下超宽自动换行",                                 ALG_PROP_BOOL,   kStyle),
    P("style.search-mode",      "搜索框样式", "显示放大镜图标与一键清空按钮",                            ALG_PROP_BOOL,   kStyle),
    P("style.max-length",       "最大长度",   "允许输入的最大字符数（0=不限）",                         ALG_PROP_INT,    kStyle),
    P("visible",                "可视",       "组件是否可见",                                         ALG_PROP_BOOL,   0,       "1"),
    P("enabled",                "可用",       "组件是否可用",                                         ALG_PROP_BOOL,   0,       "1"),
    P("style.background-color", "背景颜色",   "编辑框底色",                                           ALG_PROP_COLOR,  kSGroup),
    P("style.color",            "文字颜色",   "文字颜色",                                             ALG_PROP_COLOR,  kStyle),
    P("style.border-color",     "边框颜色",   "边框颜色",                                             ALG_PROP_COLOR,  kStyle),
    P("style.border-radius",    "圆角半径",   "圆角半径（像素）",                                     ALG_PROP_INT,    kStyle),
    P("style.font-size",        "字号",       "字体大小（像素）",                                     ALG_PROP_INT,    kStyle),
    P("style.flex-grow",        "弹性占比",   "在父级行/列容器中的弹性权重",                            ALG_PROP_DOUBLE, kSGroup),
    P("style.align-self",       "自身对齐",   "在父级弹性容器中的对齐方式",                             ALG_PROP_CHOICE, kStyle,  nullptr, kChoicesAlignSelf),
    P("style.margin",           "外边距",     "外边距（像素）",                                       ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kCheckProps[] = {
    P("name",              "名称",     "用于代码引用的唯一组件名",           ALG_PROP_TEXT,   kDesign),
    P("text",              "标题",     "选择框旁显示的说明文字",             ALG_PROP_TEXT,   0,       "$NAME"),
    P("checked",           "选中",     "是否勾选",                          ALG_PROP_BOOL,   0,       "0"),
    P("class",             "样式类",   "匹配 CSS 规则的类名",               ALG_PROP_TEXT,   kDesign),
    P("visible",           "可视",     "组件是否可见",                      ALG_PROP_BOOL,   0,       "1"),
    P("enabled",           "可用",     "组件是否可用",                      ALG_PROP_BOOL,   0,       "1"),
    P("style.check-color", "勾选颜色", "勾号与选中填充颜色",                ALG_PROP_COLOR,  kSGroup),
    P("style.color",       "文字颜色", "文字颜色",                          ALG_PROP_COLOR,  kStyle),
    P("style.font-size",   "字号",     "字体大小（像素）",                   ALG_PROP_INT,    kStyle),
    P("style.flex-grow",   "弹性占比", "在父级行/列容器中的弹性权重",         ALG_PROP_DOUBLE, kSGroup),
    P("style.margin",      "外边距",   "外边距（像素）",                     ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kSwitchProps[] = {
    P("name",                   "名称",     "用于代码引用的唯一组件名",                  ALG_PROP_TEXT,   kDesign),
    P("checked",                "选中",     "开关开启状态",                             ALG_PROP_BOOL,   0,       "1"),
    P("style.switch-variant",   "开关形态", "标准胶囊或日夜切换动画开关",                ALG_PROP_CHOICE, kStyle,  "0",     kChoicesSwitchVar),
    P("class",                  "样式类",   "匹配 CSS 规则的类名",                      ALG_PROP_TEXT,   kDesign),
    P("visible",                "可视",     "组件是否可见",                             ALG_PROP_BOOL,   0,       "1"),
    P("enabled",                "可用",     "组件是否可用",                             ALG_PROP_BOOL,   0,       "1"),
    P("style.background-color", "背景颜色", "轨道背景色",                               ALG_PROP_COLOR,  kSGroup),
    P("style.thumb-color",      "滑块颜色", "圆形滑块颜色",                             ALG_PROP_COLOR,  kStyle),
    P("style.flex-grow",        "弹性占比", "在父级行/列容器中的弹性权重",                ALG_PROP_DOUBLE, kSGroup),
    P("style.margin",           "外边距",   "外边距（像素）",                           ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kRadioProps[] = {
    P("name",              "名称",     "用于代码引用的唯一组件名",               ALG_PROP_TEXT,   kDesign),
    P("text",              "标题",     "单选框旁显示的文字",                     ALG_PROP_TEXT,   0,       "$NAME"),
    P("checked",           "选中",     "是否选中",                              ALG_PROP_BOOL,   0,       "0"),
    P("group",             "分组号",   "同组互斥编号（0=按父容器自动分组）",      ALG_PROP_INT,    0,       "0"),
    P("class",             "样式类",   "匹配 CSS 规则的类名",                   ALG_PROP_TEXT,   kDesign),
    P("visible",           "可视",     "组件是否可见",                          ALG_PROP_BOOL,   0,       "1"),
    P("enabled",           "可用",     "组件是否可用",                          ALG_PROP_BOOL,   0,       "1"),
    P("style.check-color", "勾选颜色", "选中圆点颜色",                          ALG_PROP_COLOR,  kSGroup),
    P("style.color",       "文字颜色", "文字颜色",                              ALG_PROP_COLOR,  kStyle),
    P("style.font-size",   "字号",     "字体大小（像素）",                       ALG_PROP_INT,    kStyle),
    P("style.flex-grow",   "弹性占比", "在父级行/列容器中的弹性权重",             ALG_PROP_DOUBLE, kSGroup),
    P("style.margin",      "外边距",   "外边距（像素）",                         ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kProgressProps[] = {
    P("name",                   "名称",       "用于代码引用的唯一组件名",       ALG_PROP_TEXT,   kDesign),
    P("value",                  "当前值",     "当前进度（0.0 到 1.0）",         ALG_PROP_DOUBLE, 0,       "0.65"),
    P("style.progress-text",    "显示百分比", "是否在进度条上绘制百分比文字",     ALG_PROP_BOOL,   kStyle,  "1"),
    P("class",                  "样式类",     "匹配 CSS 规则的类名",           ALG_PROP_TEXT,   kDesign),
    P("visible",                "可视",       "组件是否可见",                  ALG_PROP_BOOL,   0,       "1"),
    P("style.progress-color",   "进度颜色",   "已完成进度的填充颜色",           ALG_PROP_COLOR,  kSGroup),
    P("style.background-color", "背景颜色",   "轨道底色",                      ALG_PROP_COLOR,  kStyle),
    P("style.border-radius",    "圆角半径",   "圆角半径（像素）",               ALG_PROP_INT,    kStyle),
    P("style.flex-grow",        "弹性占比",   "在父级行/列容器中的弹性权重",     ALG_PROP_DOUBLE, kSGroup),
    P("style.margin",           "外边距",     "外边距（像素）",                 ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kSliderProps[] = {
    P("name",                 "名称",       "用于代码引用的唯一组件名",       ALG_PROP_TEXT,   kDesign),
    P("value",                "当前值",     "滑块当前位置数值",               ALG_PROP_DOUBLE, 0,       "50"),
    P("min",                  "最小值",     "滑块范围下界",                   ALG_PROP_DOUBLE, 0,       "0"),
    P("max",                  "最大值",     "滑块范围上界",                   ALG_PROP_DOUBLE, 0,       "100"),
    P("style.slider-step",    "步进值",     "键盘微调步长",                   ALG_PROP_DOUBLE, kStyle),
    P("style.orientation",    "方向",       "横向或竖向滑块",                 ALG_PROP_CHOICE, kStyle,  "0",     kChoicesOrient),
    P("class",                "样式类",     "匹配 CSS 规则的类名",           ALG_PROP_TEXT,   kDesign),
    P("visible",              "可视",       "组件是否可见",                  ALG_PROP_BOOL,   0,       "1"),
    P("enabled",              "可用",       "组件是否可拖动",                ALG_PROP_BOOL,   0,       "1"),
    P("style.progress-color", "轨道高亮色", "已滑过轨道颜色",                ALG_PROP_COLOR,  kSGroup),
    P("style.thumb-color",    "滑块颜色",   "手柄圆点颜色",                  ALG_PROP_COLOR,  kStyle),
    P("style.flex-grow",      "弹性占比",   "在父级行/列容器中的弹性权重",     ALG_PROP_DOUBLE, kSGroup),
    P("style.margin",         "外边距",     "外边距（像素）",                 ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kComboProps[] = {
    P("name",                    "名称",       "用于代码引用的唯一组件名",             ALG_PROP_TEXT,        kDesign),
    P("selected",                "现行选中项", "当前选中的列表项索引（-1=未选）",       ALG_PROP_INT,         0,       "0"),
    P("editable",                "可编辑",     "是否允许直接输入文本",                ALG_PROP_BOOL,        0,       "0"),
    P("items",                   "列表项",     "下拉选项列表（多项以 | 或换行分隔）",   ALG_PROP_STRING_LIST, 0,       "选项1|选项2|选项3"),
    P("style.combo-placeholder", "提示文本",   "未选中时显示的提示文字",               ALG_PROP_TEXT,        kStyle),
    P("class",                   "样式类",     "匹配 CSS 规则的类名",                 ALG_PROP_TEXT,        kDesign),
    P("visible",                 "可视",       "组件是否可见",                        ALG_PROP_BOOL,        0,       "1"),
    P("enabled",                 "可用",       "组件是否可用",                        ALG_PROP_BOOL,        0,       "1"),
    P("style.background-color",  "背景颜色",   "底色",                               ALG_PROP_COLOR,       kSGroup),
    P("style.border-color",      "边框颜色",   "边框颜色",                           ALG_PROP_COLOR,       kStyle),
    P("style.border-radius",     "圆角半径",   "圆角半径（像素）",                    ALG_PROP_INT,         kStyle),
    P("style.flex-grow",         "弹性占比",   "在父级行/列容器中的弹性权重",           ALG_PROP_DOUBLE,      kSGroup),
    P("style.margin",            "外边距",     "外边距（像素）",                      ALG_PROP_TEXT,        kStyle),
};

constexpr alg_prop_meta kNumberProps[] = {
    P("name",                   "名称",     "用于代码引用的唯一组件名",       ALG_PROP_TEXT,   kDesign),
    P("value",                  "当前值",   "当前整数值",                    ALG_PROP_INT,    0,       "10"),
    P("min",                    "最小值",   "允许的最小整数",                ALG_PROP_INT,    0,       "0"),
    P("max",                    "最大值",   "允许的最大整数",                ALG_PROP_INT,    0,       "100"),
    P("step",                   "步进值",   "点击微调箭头的增减步长",         ALG_PROP_INT,    0,       "1"),
    P("class",                  "样式类",   "匹配 CSS 规则的类名",           ALG_PROP_TEXT,   kDesign),
    P("visible",                "可视",     "组件是否可见",                  ALG_PROP_BOOL,   0,       "1"),
    P("enabled",                "可用",     "组件是否可用",                  ALG_PROP_BOOL,   0,       "1"),
    P("style.background-color", "背景颜色", "底色",                          ALG_PROP_COLOR,  kSGroup),
    P("style.border-color",     "边框颜色", "边框颜色",                      ALG_PROP_COLOR,  kStyle),
    P("style.border-radius",    "圆角半径", "圆角半径（像素）",               ALG_PROP_INT,    kStyle),
    P("style.flex-grow",        "弹性占比", "在父级行/列容器中的弹性权重",     ALG_PROP_DOUBLE, kSGroup),
    P("style.margin",           "外边距",   "外边距（像素）",                 ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kGroupProps[] = {
    P("name",                   "名称",     "用于代码引用的唯一组件名",       ALG_PROP_TEXT,   kDesign),
    P("text",                   "标题",     "分组框左上角标题文字",           ALG_PROP_TEXT,   0,       "$NAME"),
    P("class",                  "样式类",   "匹配 CSS 规则的类名",           ALG_PROP_TEXT,   kDesign),
    P("visible",                "可视",     "组件是否可见",                  ALG_PROP_BOOL,   0,       "1"),
    P("enabled",                "可用",     "组件是否可用",                  ALG_PROP_BOOL,   0,       "1"),
    P("style.background-color", "背景颜色", "底色",                          ALG_PROP_COLOR,  kSGroup),
    P("style.color",            "文字颜色", "标题文字颜色",                  ALG_PROP_COLOR,  kStyle),
    P("style.border-color",     "边框颜色", "边框颜色",                      ALG_PROP_COLOR,  kStyle),
    P("style.border-radius",    "圆角半径", "圆角半径（像素）",               ALG_PROP_INT,    kStyle),
    P("style.flex-grow",        "弹性占比", "在父级行/列容器中的弹性权重",     ALG_PROP_DOUBLE, kSGroup),
    P("style.margin",           "外边距",   "外边距（像素）",                 ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kHyperlinkProps[] = {
    P("name",                      "名称",       "用于代码引用的唯一组件名",                         ALG_PROP_TEXT,   kDesign),
    P("text",                      "标题",       "支持 <a href=\"URL\">文本</a> 标记的超链接文字",    ALG_PROP_TEXT,   0,       "<a href=\"https://example.com\">$NAME</a>"),
    P("class",                     "样式类",     "匹配 CSS 规则的类名",                             ALG_PROP_TEXT,   kDesign),
    P("visible",                   "可视",       "组件是否可见",                                    ALG_PROP_BOOL,   0,       "1"),
    P("enabled",                   "可用",       "组件是否可点击",                                  ALG_PROP_BOOL,   0,       "1"),
    P("style.hyperlink-color",     "链接颜色",   "链接常态文字颜色",                                ALG_PROP_COLOR,  kSGroup),
    P("style.hyperlink-underline", "显示下划线", "是否显示下划线",                                  ALG_PROP_BOOL,   kStyle,  "1"),
    P("style.font-size",           "字号",       "字体大小（像素）",                                 ALG_PROP_INT,    kStyle),
    P("style.flex-grow",           "弹性占比",   "在父级行/列容器中的弹性权重",                       ALG_PROP_DOUBLE, kSGroup),
    P("style.margin",              "外边距",     "外边距（像素）",                                   ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kImageViewProps[] = {
    P("name",               "名称",     "唯一组件名",                         ALG_PROP_TEXT,   kDesign),
    P("src",                "图片路径", "本地图像路径或 SVG 文件路径",         ALG_PROP_TEXT),
    P("style.image-fit",    "缩放模式", "图片缩放与裁切方式",                  ALG_PROP_CHOICE, kStyle,  "1", kChoicesImageFit),
    P("class",              "样式类",   "CSS 类名",                          ALG_PROP_TEXT,   kDesign),
    P("visible",            "可视",     "是否可见",                          ALG_PROP_BOOL,   0,       "1"),
    P("style.image-bg",     "背景颜色", "留白区域背景色",                     ALG_PROP_COLOR,  kSGroup, "#F1F5F9"),
    P("style.image-border", "边框颜色", "图片框描边颜色",                     ALG_PROP_COLOR,  kStyle,  "#CBD5E1"),
    P("style.flex-grow",    "弹性占比", "父级弹性容器权重",                   ALG_PROP_DOUBLE, kSGroup),
    P("style.margin",       "外边距",   "外边距（像素）",                     ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kIconBtnProps[] = {
    P("name",                   "名称",     "唯一组件名",                ALG_PROP_TEXT,   kDesign),
    P("text",                   "标题",     "按钮文字",                  ALG_PROP_TEXT,   0,       "$NAME"),
    P("src",                    "图标路径", "图标图片或 SVG 路径",        ALG_PROP_TEXT),
    P("icon-align",             "图标位置", "图标相对文字的排布方向",     ALG_PROP_CHOICE, 0,       "0", kChoicesIconAlign),
    P("icon-size",              "图标尺寸", "图标边长（像素）",           ALG_PROP_INT,    0,       "16"),
    P("class",                  "样式类",   "CSS 类名",                 ALG_PROP_TEXT,   kDesign),
    P("visible",                "可视",     "是否可见",                 ALG_PROP_BOOL,   0,       "1"),
    P("enabled",                "可用",     "是否可点击",               ALG_PROP_BOOL,   0,       "1"),
    P("style.background-color", "背景颜色", "按钮底色",                  ALG_PROP_COLOR,  kSGroup),
    P("style.color",            "文字颜色", "文字颜色",                  ALG_PROP_COLOR,  kStyle),
    P("style.border-radius",    "圆角半径", "圆角半径（像素）",           ALG_PROP_INT,    kStyle,  "6"),
    P("style.margin",           "外边距",   "外边距（像素）",             ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kSplitBtnProps[] = {
    P("name",            "名称",     "唯一组件名",          ALG_PROP_TEXT,  kDesign),
    P("text",            "标题",     "主按钮文字",          ALG_PROP_TEXT,  0,      "$NAME"),
    P("indicator-color", "指示条色", "底部彩色状态条颜色",   ALG_PROP_COLOR, 0,      "#3B82F6"),
    P("class",           "样式类",   "CSS 类名",           ALG_PROP_TEXT,  kDesign),
    P("visible",         "可视",     "是否可见",           ALG_PROP_BOOL,  0,      "1"),
    P("enabled",         "可用",     "是否可用",           ALG_PROP_BOOL,  0,      "1"),
    P("style.margin",    "外边距",   "外边距（像素）",      ALG_PROP_TEXT,  kStyle),
};

constexpr alg_prop_meta kPageHostProps[] = {
    P("name",          "名称",           "唯一组件名",                   ALG_PROP_TEXT,   kDesign),
    P("class",         "样式类",         "CSS 类名",                    ALG_PROP_TEXT,   kDesign),
    P("visible",       "可视",           "是否可见",                     ALG_PROP_BOOL,   0, "1"),
    P("enabled",       "可用",           "是否可用",                     ALG_PROP_BOOL,   0, "1"),
    P("initialPage",   "初始页面",       "首次加载的页面名称",           ALG_PROP_TEXT,   kDesign),
    P("transition",    "页面切换动效",   "进入和返回时的过渡方式",       ALG_PROP_CHOICE, kDesign, "slide", "无=none|滑动=slide|淡入=fade"),
    P("duration",      "动效时长",       "动画时长（毫秒，0 到 5000）",  ALG_PROP_INT,    kDesign, "250"),
    P("autoBack",      "自动处理返回键", "按返回键时回到上一页",         ALG_PROP_BOOL,   kDesign, "1"),
    P("cachePages",    "页面缓存",       "保存历史页面的控件与状态",     ALG_PROP_BOOL,   kDesign, "1"),
    P("swipeBack",     "侧滑返回",       "从页面左边缘向右滑动返回",     ALG_PROP_BOOL,   kDesign, "0"),
};

constexpr alg_prop_meta kScrollViewProps[] = {
    P("name",                   "名称",     "唯一组件名",                ALG_PROP_TEXT,   kDesign),
    P("class",                  "样式类",   "CSS 类名",                 ALG_PROP_TEXT,   kDesign),
    P("visible",                "可视",     "是否可见",                 ALG_PROP_BOOL,   0,       "1"),
    P("enabled",                "可用",     "是否可用",                 ALG_PROP_BOOL,   0,       "1"),
    P("style.background-color", "背景颜色", "滚动区底色",                ALG_PROP_COLOR,  kSGroup, "#FFFFFF"),
    P("style.border-color",     "边框颜色", "边框颜色",                  ALG_PROP_COLOR,  kStyle,  "#CBD5E1"),
    P("style.border-width",     "边框宽度", "边框宽度（像素）",           ALG_PROP_INT,    kStyle,  "1"),
    P("style.border-radius",    "圆角半径", "圆角半径（像素）",           ALG_PROP_INT,    kStyle,  "6"),
    P("style.flex-grow",        "弹性占比", "父级弹性容器权重",           ALG_PROP_DOUBLE, kSGroup),
    P("style.margin",           "外边距",   "外边距（像素）",             ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kTabProps[] = {
    P("name",                "名称",     "唯一组件名",                        ALG_PROP_TEXT,        kDesign),
    P("page-titles",         "标签页",   "各页标题列表（以 | 分隔）",          ALG_PROP_STRING_LIST, 0,       "标签页1|标签页2|标签页3"),
    P("selected",            "现行子夹", "当前选中页索引（0 基）",             ALG_PROP_INT,         0,       "0"),
    P("style.tab-placement", "标签位置", "标签条停靠方向",                    ALG_PROP_CHOICE,      kStyle,  "0", kChoicesTabPlace),
    P("style.tab-variant",   "视觉风格", "选项卡外观样式",                    ALG_PROP_CHOICE,      kStyle,  "1", kChoicesTabVar),
    P("class",               "样式类",   "CSS 类名",                         ALG_PROP_TEXT,        kDesign),
    P("visible",             "可视",     "是否可见",                         ALG_PROP_BOOL,        0,       "1"),
    P("style.tab-track",     "标签条色", "标签栏底色",                        ALG_PROP_COLOR,       kSGroup),
    P("style.tab-pill",      "选中底色", "选中标签页高亮底色",                ALG_PROP_COLOR,       kStyle),
    P("style.flex-grow",     "弹性占比", "父级弹性容器权重",                  ALG_PROP_DOUBLE,      kSGroup),
    P("style.margin",        "外边距",   "外边距（像素）",                    ALG_PROP_TEXT,        kStyle),
};

constexpr alg_prop_meta kSegmentedProps[] = {
    P("name",                      "名称",     "唯一组件名",                    ALG_PROP_TEXT,        kDesign),
    P("items",                     "分段项",   "各分段名称（以 | 分隔）",        ALG_PROP_STRING_LIST, 0,       "全部|进行中|已完成"),
    P("selected",                  "现行选中", "当前选中的分段索引（0 基）",     ALG_PROP_INT,         0,       "0"),
    P("class",                     "样式类",   "CSS 类名",                     ALG_PROP_TEXT,        kDesign),
    P("visible",                   "可视",     "是否可见",                     ALG_PROP_BOOL,        0,       "1"),
    P("enabled",                   "可用",     "是否可用",                     ALG_PROP_BOOL,        0,       "1"),
    P("style.background-color",    "轨道底色", "分段轨道背景色",                ALG_PROP_COLOR,       kSGroup),
    P("style.segment-pill",        "滑块颜色", "选中胶囊高亮色",                ALG_PROP_COLOR,       kStyle),
    P("style.segment-text-active", "选中字色", "选中项文字颜色",                ALG_PROP_COLOR,       kStyle),
    P("style.flex-grow",           "弹性占比", "父级弹性容器权重",              ALG_PROP_DOUBLE,      kSGroup),
    P("style.margin",              "外边距",   "外边距（像素）",                ALG_PROP_TEXT,        kStyle),
};

constexpr alg_prop_meta kSplitterProps[] = {
    P("name",                       "名称",     "唯一组件名",          ALG_PROP_TEXT,   kDesign),
    P("orientation",                "分割方向", "左右并排或上下堆叠",   ALG_PROP_CHOICE, 0,       "0", kChoicesOrient),
    P("class",                      "样式类",   "CSS 类名",           ALG_PROP_TEXT,   kDesign),
    P("visible",                    "可视",     "是否可见",           ALG_PROP_BOOL,   0,       "1"),
    P("style.splitter-handle-size", "手柄厚度", "分隔条厚度（像素）",   ALG_PROP_INT,    kSGroup, "5"),
    P("style.splitter-handle-color","手柄颜色", "分隔条常态颜色",      ALG_PROP_COLOR,  kStyle),
    P("style.flex-grow",            "弹性占比", "父级弹性容器权重",     ALG_PROP_DOUBLE, kSGroup),
    P("style.margin",               "外边距",   "外边距（像素）",       ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kAccordionProps[] = {
    P("name",                              "名称",       "唯一组件名",              ALG_PROP_TEXT,        kDesign),
    P("items",                             "分组列表",   "折叠分组标题（以 | 分隔）", ALG_PROP_STRING_LIST, 0,       "基础设置|显示主题|高级选项"),
    P("selected",                          "焦点分组",   "当前聚焦分组索引",        ALG_PROP_INT,         0,       "0"),
    P("style.accordion-single-expand",     "互斥展开",   "开启后同时只展开一个分组", ALG_PROP_BOOL,        kStyle,  "1"),
    P("class",                             "样式类",     "CSS 类名",               ALG_PROP_TEXT,        kDesign),
    P("visible",                           "可视",       "是否可见",               ALG_PROP_BOOL,        0,       "1"),
    P("style.accordion-header-background", "分组头底色", "标题栏背景色",           ALG_PROP_COLOR,       kSGroup),
    P("style.flex-grow",                   "弹性占比",   "父级弹性容器权重",        ALG_PROP_DOUBLE,      kSGroup),
    P("style.margin",                      "外边距",     "外边距（像素）",          ALG_PROP_TEXT,        kStyle),
};

constexpr alg_prop_meta kRollMenuProps[] = {
    P("name",                    "名称",     "唯一组件名",                        ALG_PROP_TEXT,        kDesign),
    P("items",                   "菜单结构", "格式：分组1:项A,项B|分组2:项C,项D", ALG_PROP_STRING_LIST, 0,       "常用导航:概览,任务,消息|系统管理:成员,设置"),
    P("single-expand",           "单组展开", "同时仅保持一个分组展开",             ALG_PROP_BOOL,        0,       "0"),
    P("layout-mode",             "布局形态", "普通列表或 Outlook 抽屉风格",       ALG_PROP_CHOICE,      0,       "0", kChoicesRollMode),
    P("class",                   "样式类",   "CSS 类名",                         ALG_PROP_TEXT,        kDesign),
    P("visible",                 "可视",     "是否可见",                         ALG_PROP_BOOL,        0,       "1"),
    P("style.roll-accent-color", "强调色",   "选中项左侧指示条颜色",              ALG_PROP_COLOR,       kSGroup),
    P("style.flex-grow",         "弹性占比", "父级弹性容器权重",                  ALG_PROP_DOUBLE,      kSGroup),
    P("style.margin",            "外边距",   "外边距（像素）",                    ALG_PROP_TEXT,        kStyle),
};

constexpr alg_prop_meta kCircleProgressProps[] = {
    P("name",                   "名称",     "唯一组件名",           ALG_PROP_TEXT,   kDesign),
    P("value",                  "当前值",   "当前数值（0..满值）",   ALG_PROP_DOUBLE, 0,       "72"),
    P("range",                  "满值",     "进度上限（默认 100）",  ALG_PROP_DOUBLE, 0,       "100"),
    P("class",                  "样式类",   "CSS 类名",            ALG_PROP_TEXT,   kDesign),
    P("visible",                "可视",     "是否可见",            ALG_PROP_BOOL,   0,       "1"),
    P("style.circle-fill",      "进度颜色", "进度圆弧颜色",         ALG_PROP_COLOR,  kSGroup, "#3B82F6"),
    P("style.circle-track",     "轨道颜色", "底圈轨道颜色",         ALG_PROP_COLOR,  kStyle),
    P("style.circle-text",      "文字颜色", "中心百分比文字颜色",    ALG_PROP_COLOR,  kStyle),
    P("style.circle-thickness", "环厚度",   "进度环线宽（像素）",    ALG_PROP_INT,    kStyle,  "8"),
    P("style.margin",           "外边距",   "外边距（像素）",       ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kSpinnerProps[] = {
    P("name",                  "名称",     "唯一组件名",     ALG_PROP_TEXT,   kDesign),
    P("style.spinner-running", "运行动画", "是否持续旋转",   ALG_PROP_BOOL,   kStyle,  "1"),
    P("style.spinner-speed",   "转速",     "每秒旋转圈数",   ALG_PROP_DOUBLE, kStyle,  "1.1"),
    P("style.spinner-dots",    "圆点数",   "圆环光点数量",   ALG_PROP_INT,    kStyle,  "8"),
    P("class",                 "样式类",   "CSS 类名",      ALG_PROP_TEXT,   kDesign),
    P("visible",               "可视",     "是否可见",      ALG_PROP_BOOL,   0,       "1"),
    P("style.spinner-color",   "指示颜色", "旋转点颜色",     ALG_PROP_COLOR,  kSGroup, "#3B82F6"),
    P("style.margin",          "外边距",   "外边距（像素）", ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kDateBoxProps[] = {
    P("name",                   "名称",         "唯一组件名",                                        ALG_PROP_TEXT,   kDesign),
    P("date",                   "日期",         "当前公历日期（YYYY-MM-DD）",                         ALG_PROP_TEXT,   0,       "2026-12-15"),
    P("format",                 "显示格式",     "日期文本格式化方式",                                 ALG_PROP_CHOICE, 0,       "0", kChoicesDateFmt),
    P("show-lunar",             "显示农历",     "弹出月历中显示农历、节气与节日",                      ALG_PROP_BOOL,   0,       "0"),
    P("format-text",            "格式化文本",   "自定义格式模板（%Y干支 %S属相 %M月 %D日 %y-%m-%d %J节气 %F节日）", ALG_PROP_TEXT, 0, ""),
    P("text",                   "显示文本",     "框内当前显示的格式化日期文本",                        ALG_PROP_TEXT,   kRO),
    P("lunar-year",             "农历年",       "当前农历年份（1900..2100，修改自动换算公历）",        ALG_PROP_INT,    kGroup),
    P("lunar-month",            "农历月",       "当前农历月份（1..12，修改自动换算公历）",             ALG_PROP_INT),
    P("lunar-day",              "农历日",       "当前农历日份（1..30，修改自动换算公历）",             ALG_PROP_INT),
    P("lunar-leap",             "是否闰月",     "当前农历月是否为闰月",                               ALG_PROP_BOOL),
    P("lunar-year-text",        "农历年份",     "干支年份文本（如 丙午）",                            ALG_PROP_TEXT,   kROGroup),
    P("lunar-month-text",       "农历月份",     "中文农历月份文本（如 冬月 / 闰六月）",               ALG_PROP_TEXT,   kRO),
    P("lunar-day-text",         "农历日份",     "中文农历日份文本（如 初七）",                        ALG_PROP_TEXT,   kRO),
    P("zodiac",                 "属相",         "生肖属相（鼠牛虎兔龙蛇马羊猴鸡狗猪）",                ALG_PROP_TEXT,   kRO),
    P("solar-term",             "节气",         "当天二十四节气名称（非节气为空）",                   ALG_PROP_TEXT,   kRO),
    P("festival",               "节日",         "当天传统/常用节日名称（非节日为空）",                 ALG_PROP_TEXT,   kRO),
    P("weekday",                "星期",         "1=周一 .. 7=周日",                                  ALG_PROP_INT,    kRO),
    P("lunar-month-days",       "农历本月天数", "当前农历月份总天数（29 或 30）",                     ALG_PROP_INT,    kRO),
    P("lunar-year-days",        "农历本年天数", "当前农历年份总天数（353..385）",                     ALG_PROP_INT,    kRO),
    P("lunar-text",             "农历文本",     "完整干支生肖农历文本（如 丙午马年 冬月初七）",        ALG_PROP_TEXT,   kRO),
    P("class",                  "样式类",       "CSS 类名",                                          ALG_PROP_TEXT,   kDesign),
    P("visible",                "可视",         "是否可见",                                          ALG_PROP_BOOL,   0,       "1"),
    P("enabled",                "可用",         "是否可用",                                          ALG_PROP_BOOL,   0,       "1"),
    P("style.background-color", "背景颜色",     "底色",                                              ALG_PROP_COLOR,  kSGroup),
    P("style.border-color",     "边框颜色",     "边框颜色",                                          ALG_PROP_COLOR,  kStyle),
    P("style.margin",           "外边距",       "外边距（像素）",                                     ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kCalendarProps[] = {
    P("name",                     "名称",         "唯一组件名",                                        ALG_PROP_TEXT,  kDesign),
    P("date",                     "选中日期",     "当前选中公历日期（YYYY-MM-DD）",                     ALG_PROP_TEXT,  0,      "2026-12-15"),
    P("show-lunar",               "显示农历",     "开启双行显示农历、节气与节日",                       ALG_PROP_BOOL,  0,      "0"),
    P("format-text",              "格式化文本",   "自定义日期文本格式模板（%Y/%S/%M/%D/%y/%m/%d/%J/%F）", ALG_PROP_TEXT, 0, ""),
    P("text",                     "日期文本",     "按格式化文本生成的当前选中日期文本",                  ALG_PROP_TEXT,  kRO),
    P("lunar-year",               "农历年",       "当前农历年份（1900..2100，修改自动换算公历）",        ALG_PROP_INT,   kGroup),
    P("lunar-month",              "农历月",       "当前农历月份（1..12，修改自动换算公历）",             ALG_PROP_INT),
    P("lunar-day",                "农历日",       "当前农历日份（1..30，修改自动换算公历）",             ALG_PROP_INT),
    P("lunar-leap",               "是否闰月",     "当前农历月是否为闰月",                               ALG_PROP_BOOL),
    P("lunar-year-text",          "农历年份",     "干支年份文本（如 丙午）",                            ALG_PROP_TEXT,  kROGroup),
    P("lunar-month-text",         "农历月份",     "中文农历月份文本（如 冬月 / 闰六月）",               ALG_PROP_TEXT,  kRO),
    P("lunar-day-text",           "农历日份",     "中文农历日份文本（如 初七）",                        ALG_PROP_TEXT,  kRO),
    P("zodiac",                   "属相",         "生肖属相（鼠牛虎兔龙蛇马羊猴鸡狗猪）",                ALG_PROP_TEXT,  kRO),
    P("solar-term",               "节气",         "当天二十四节气名称（非节气为空）",                   ALG_PROP_TEXT,  kRO),
    P("festival",                 "节日",         "当天传统/常用节日名称（非节日为空）",                 ALG_PROP_TEXT,  kRO),
    P("weekday",                  "星期",         "1=周一 .. 7=周日",                                  ALG_PROP_INT,   kRO),
    P("lunar-month-days",         "农历本月天数", "当前农历月份总天数（29 或 30）",                     ALG_PROP_INT,   kRO),
    P("lunar-year-days",          "农历本年天数", "当前农历年份总天数（353..385）",                     ALG_PROP_INT,   kRO),
    P("lunar-text",               "农历文本",     "完整干支生肖农历文本（如 丙午马年 冬月初七）",        ALG_PROP_TEXT,  kRO),
    P("class",                    "样式类",       "CSS 类名",                                          ALG_PROP_TEXT,  kDesign),
    P("visible",                  "可视",         "是否可见",                                          ALG_PROP_BOOL,  0,      "1"),
    P("style.cal-selected",       "选中底色",     "选中日期格子填充色",                                 ALG_PROP_COLOR, kSGroup),
    P("style.cal-today",          "今日底色",     "当天日期高亮底色",                                   ALG_PROP_COLOR, kStyle),
    P("style.cal-lunar-color",    "农历文字色",   "普通农历副标签文字色",                               ALG_PROP_COLOR, kStyle),
    P("style.cal-festival-color", "节气节日色",   "二十四节气与传统节日强调色",                         ALG_PROP_COLOR, kStyle),
    P("style.margin",             "外边距",       "外边距（像素）",                                     ALG_PROP_TEXT,  kStyle),
};

constexpr alg_prop_meta kLunarDateBoxProps[] = {
    P("name",                   "名称",         "唯一组件名",                                        ALG_PROP_TEXT,   kDesign),
    P("date",                   "公历日期",     "当前公历日期（YYYY-MM-DD）",                         ALG_PROP_TEXT,   0,       "2026-12-15"),
    P("lunar-year",             "农历年",       "当前农历年份（1900..2100，修改自动换算公历）",        ALG_PROP_INT),
    P("lunar-month",            "农历月",       "当前农历月份（1..12，修改自动换算公历）",             ALG_PROP_INT),
    P("lunar-day",              "农历日",       "当前农历日份（1..30，修改自动换算公历）",             ALG_PROP_INT),
    P("lunar-leap",             "是否闰月",     "当前农历月是否为闰月",                               ALG_PROP_BOOL),
    P("format-text",            "格式化文本",   "自定义格式模板（默认 %Y年(%S)%M%D %y-%m-%d）",       ALG_PROP_TEXT,   kGroup,  "%Y年(%S)%M%D %y-%m-%d"),
    P("text",                   "显示文本",     "框内按格式化文本显示的日期文本",                      ALG_PROP_TEXT,   kRO),
    P("format",                 "显示格式",     "格式化文本清空后的回退预设格式",                      ALG_PROP_CHOICE, 0,       "3", kChoicesDateFmt),
    P("show-lunar",             "显示农历",     "弹出月历中显示农历、节气与节日",                      ALG_PROP_BOOL,   0,       "1"),
    P("lunar-year-text",        "农历年份",     "干支年份文本（如 丙午）",                            ALG_PROP_TEXT,   kROGroup),
    P("lunar-month-text",       "农历月份",     "中文农历月份文本（如 冬月 / 闰六月）",               ALG_PROP_TEXT,   kRO),
    P("lunar-day-text",         "农历日份",     "中文农历日份文本（如 初七）",                        ALG_PROP_TEXT,   kRO),
    P("zodiac",                 "属相",         "生肖属相（鼠牛虎兔龙蛇马羊猴鸡狗猪）",                ALG_PROP_TEXT,   kRO),
    P("solar-term",             "节气",         "当天二十四节气名称（非节气为空）",                   ALG_PROP_TEXT,   kRO),
    P("festival",               "节日",         "当天传统/常用节日名称（非节日为空）",                 ALG_PROP_TEXT,   kRO),
    P("weekday",                "星期",         "1=周一 .. 7=周日",                                  ALG_PROP_INT,    kRO),
    P("lunar-month-days",       "农历本月天数", "当前农历月份总天数（29 或 30）",                     ALG_PROP_INT,    kRO),
    P("lunar-year-days",        "农历本年天数", "当前农历年份总天数（353..385）",                     ALG_PROP_INT,    kRO),
    P("lunar-text",             "农历文本",     "完整干支生肖农历文本（如 丙午马年 冬月初七）",        ALG_PROP_TEXT,   kRO),
    P("class",                  "样式类",       "CSS 类名",                                          ALG_PROP_TEXT,   kDesign),
    P("visible",                "可视",         "是否可见",                                          ALG_PROP_BOOL,   0,       "1"),
    P("enabled",                "可用",         "是否可用",                                          ALG_PROP_BOOL,   0,       "1"),
    P("style.background-color", "背景颜色",     "底色",                                              ALG_PROP_COLOR,  kSGroup),
    P("style.border-color",     "边框颜色",     "边框颜色",                                          ALG_PROP_COLOR,  kStyle),
    P("style.margin",           "外边距",       "外边距（像素）",                                     ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kLunarCalendarProps[] = {
    P("name",                     "名称",         "唯一组件名",                                        ALG_PROP_TEXT,  kDesign),
    P("date",                     "公历日期",     "当前选中公历日期（YYYY-MM-DD）",                     ALG_PROP_TEXT,  0,      "2026-12-15"),
    P("lunar-year",               "农历年",       "当前农历年份（1900..2100，修改自动换算公历）",        ALG_PROP_INT),
    P("lunar-month",              "农历月",       "当前农历月份（1..12，修改自动换算公历）",             ALG_PROP_INT),
    P("lunar-day",                "农历日",       "当前农历日份（1..30，修改自动换算公历）",             ALG_PROP_INT),
    P("lunar-leap",               "是否闰月",     "当前农历月是否为闰月",                               ALG_PROP_BOOL),
    P("format-text",              "格式化文本",   "自定义日期文本格式模板（%Y/%S/%M/%D/%y/%m/%d/%J/%F）", ALG_PROP_TEXT, kGroup, "%Y年(%S)%M%D %y-%m-%d"),
    P("text",                     "日期文本",     "按格式化文本生成的当前选中日期文本",                  ALG_PROP_TEXT,  kRO),
    P("show-lunar",               "显示农历",     "双行显示农历、节气与节日（默认开启）",                ALG_PROP_BOOL,  0,      "1"),
    P("lunar-year-text",          "农历年份",     "干支年份文本（如 丙午）",                            ALG_PROP_TEXT,  kROGroup),
    P("lunar-month-text",         "农历月份",     "中文农历月份文本（如 冬月 / 闰六月）",               ALG_PROP_TEXT,  kRO),
    P("lunar-day-text",           "农历日份",     "中文农历日份文本（如 初七）",                        ALG_PROP_TEXT,  kRO),
    P("zodiac",                   "属相",         "生肖属相（鼠牛虎兔龙蛇马羊猴鸡狗猪）",                ALG_PROP_TEXT,  kRO),
    P("solar-term",               "节气",         "当天二十四节气名称（非节气为空）",                   ALG_PROP_TEXT,  kRO),
    P("festival",                 "节日",         "当天传统/常用节日名称（非节日为空）",                 ALG_PROP_TEXT,  kRO),
    P("weekday",                  "星期",         "1=周一 .. 7=周日",                                  ALG_PROP_INT,   kRO),
    P("lunar-month-days",         "农历本月天数", "当前农历月份总天数（29 或 30）",                     ALG_PROP_INT,   kRO),
    P("lunar-year-days",          "农历本年天数", "当前农历年份总天数（353..385）",                     ALG_PROP_INT,   kRO),
    P("lunar-text",               "农历文本",     "完整干支生肖农历文本（如 丙午马年 冬月初七）",        ALG_PROP_TEXT,  kRO),
    P("class",                    "样式类",       "CSS 类名",                                          ALG_PROP_TEXT,  kDesign),
    P("visible",                  "可视",         "是否可见",                                          ALG_PROP_BOOL,  0,      "1"),
    P("style.cal-selected",       "选中底色",     "选中日期格子填充色",                                 ALG_PROP_COLOR, kSGroup),
    P("style.cal-today",          "今日底色",     "当天日期高亮底色",                                   ALG_PROP_COLOR, kStyle),
    P("style.cal-lunar-color",    "农历文字色",   "普通农历副标签文字色",                               ALG_PROP_COLOR, kStyle),
    P("style.cal-festival-color", "节气节日色",   "二十四节气与传统节日强调色",                         ALG_PROP_COLOR, kStyle),
    P("style.margin",             "外边距",       "外边距（像素）",                                     ALG_PROP_TEXT,  kStyle),
};

constexpr alg_prop_meta kHotkeyProps[] = {
    P("name",                        "名称",         "唯一组件名",                  ALG_PROP_TEXT,  kDesign),
    P("style.hotkey-allow-mod-only", "允许纯修饰键", "是否允许仅含 Ctrl/Shift/Alt", ALG_PROP_BOOL,  kStyle, "1"),
    P("style.hotkey-placeholder",    "显示占位提示", "未录入热键时显示提示",         ALG_PROP_BOOL,  kStyle, "1"),
    P("class",                       "样式类",       "CSS 类名",                   ALG_PROP_TEXT,  kDesign),
    P("visible",                     "可视",         "是否可见",                   ALG_PROP_BOOL,  0,      "1"),
    P("enabled",                     "可用",         "是否可用",                   ALG_PROP_BOOL,  0,      "1"),
    P("style.hotkey-bg",             "背景颜色",     "热键框底色",                  ALG_PROP_COLOR, kSGroup),
    P("style.hotkey-border",         "边框颜色",     "热键框边框色",                ALG_PROP_COLOR, kStyle),
    P("style.margin",                "外边距",       "外边距（像素）",              ALG_PROP_TEXT,  kStyle),
};

constexpr alg_prop_meta kIpAddressProps[] = {
    P("name",                   "名称",     "唯一组件名",         ALG_PROP_TEXT,  kDesign),
    P("ip",                     "IP地址",   "IPv4 地址文本",      ALG_PROP_TEXT,  0,      "127.0.0.1"),
    P("class",                  "样式类",   "CSS 类名",          ALG_PROP_TEXT,  kDesign),
    P("visible",                "可视",     "是否可见",          ALG_PROP_BOOL,  0,      "1"),
    P("enabled",                "可用",     "是否可用",          ALG_PROP_BOOL,  0,      "1"),
    P("style.background-color", "背景颜色", "底色",              ALG_PROP_COLOR, kSGroup),
    P("style.border-color",     "边框颜色", "边框颜色",          ALG_PROP_COLOR, kStyle),
    P("style.ipaddr-dot",       "分隔点色", "四段之间小数点颜色", ALG_PROP_COLOR, kStyle),
    P("style.margin",           "外边距",   "外边距（像素）",     ALG_PROP_TEXT,  kStyle),
};

constexpr alg_prop_meta kColorPickerProps[] = {
    P("name",                     "名称",       "唯一组件名",        ALG_PROP_TEXT,  kDesign),
    P("color",                    "当前颜色",   "选中的颜色值",      ALG_PROP_COLOR, 0,      "#3B82F6"),
    P("allow-none",               "允许无颜色", "是否允许清空为透明", ALG_PROP_BOOL,  0,      "0"),
    P("class",                    "样式类",     "CSS 类名",         ALG_PROP_TEXT,  kDesign),
    P("visible",                  "可视",       "是否可见",         ALG_PROP_BOOL,  0,      "1"),
    P("enabled",                  "可用",       "是否可用",         ALG_PROP_BOOL,  0,      "1"),
    P("style.colorpicker-border", "边框颜色",   "取色框描边色",      ALG_PROP_COLOR, kSGroup),
    P("style.margin",             "外边距",     "外边距（像素）",    ALG_PROP_TEXT,  kStyle),
};

constexpr alg_prop_meta kListViewProps[] = {
    P("name",                      "名称",         "唯一组件名",                                    ALG_PROP_TEXT,        kDesign),
    P("view-mode",                 "视图模式",     "报表 / 单列列表 / 图标 / 平铺",                 ALG_PROP_CHOICE,      0,       "0", kChoicesListMode),
    P("columns",                   "表头列",       "列标题列表（以 | 分隔）",                       ALG_PROP_STRING_LIST, 0,       "名称|状态|数值"),
    P("items",                     "行数据",       "行间以 | 分隔，单元格以 , 分隔",                ALG_PROP_STRING_LIST, 0,       "服务A,运行中,98|服务B,待机,64|服务C,正常,85"),
    P("selected",                  "现行选中",     "当前选中行索引（-1=未选）",                     ALG_PROP_INT,         0,       "0"),
    P("show-checkbox",             "显示复选框",   "首列显示复选框（等价选择列表框）",               ALG_PROP_BOOL,        0,       "0"),
    P("checked-rows",              "勾选行",       "已勾选行号列表（逗号分隔，如 0,2）",             ALG_PROP_TEXT,        0,       ""),
    P("cell-mode",                 "单元格模式",   "开启电子表格单元格选择、矩形多选与双击原地编辑", ALG_PROP_BOOL,        kGroup,  "0"),
    P("frozen-cols",               "冻结列数",     "左侧冻结不随横向滚动移动的列数",                ALG_PROP_INT,         0,       "0"),
    P("fill-handle",               "自动填充柄",   "选区右下角 7x7 拖拉序列填充柄（需单元格模式）", ALG_PROP_BOOL,        0,       "0"),
    P("tab-enter-edit",            "Tab连续录入",  "单元格编辑态按 Tab 自动提交并跳入下一格",       ALG_PROP_BOOL,        0,       "0"),
    P("undo-enabled",              "表格撤销",     "启用 Ctrl+Z / Ctrl+Y 单元格编辑撤销栈",        ALG_PROP_BOOL,        0,       "0"),
    P("class",                     "样式类",       "CSS 类名",                                     ALG_PROP_TEXT,        kDesign),
    P("visible",                   "可视",         "是否可见",                                     ALG_PROP_BOOL,        0,       "1"),
    P("style.list-row-height",     "行高",         "每行像素高度",                                  ALG_PROP_INT,         kSGroup, "30"),
    P("style.list-line-color",     "横向网格线",   "行分隔线颜色",                                  ALG_PROP_COLOR,       kStyle),
    P("style.list-col-line-color", "竖向网格线",   "列分隔线颜色（设为浅灰呈完整电子表格网格）",     ALG_PROP_COLOR,       kStyle),
    P("style.list-stripe",         "斑马纹色",     "奇数行交替底色",                                ALG_PROP_COLOR,       kStyle),
    P("style.list-select-color",   "选中底色",     "选中行高亮色",                                  ALG_PROP_COLOR,       kStyle),
    P("style.flex-grow",           "弹性占比",     "父级弹性容器权重",                              ALG_PROP_DOUBLE,      kSGroup),
    P("style.margin",              "外边距",       "外边距（像素）",                                ALG_PROP_TEXT,        kStyle),
};

constexpr alg_prop_meta kTreeProps[] = {
    P("name",                   "名称",     "唯一组件名",       ALG_PROP_TEXT,   kDesign),
    P("selected",               "现行选中", "当前选中节点 ID",  ALG_PROP_INT,    0,       "-1"),
    P("class",                  "样式类",   "CSS 类名",        ALG_PROP_TEXT,   kDesign),
    P("visible",                "可视",     "是否可见",        ALG_PROP_BOOL,   0,       "1"),
    P("style.background-color", "背景颜色", "树视图底色",       ALG_PROP_COLOR,  kSGroup),
    P("style.border-color",     "边框颜色", "边框颜色",         ALG_PROP_COLOR,  kStyle),
    P("style.flex-grow",        "弹性占比", "父级弹性容器权重", ALG_PROP_DOUBLE, kSGroup),
    P("style.margin",           "外边距",   "外边距（像素）",   ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kRichTextProps[] = {
    P("name",                   "名称",     "唯一组件名",       ALG_PROP_TEXT,   kDesign),
    P("text",                   "内容",     "富文本纯文本内容", ALG_PROP_TEXT,   0,       "富文本内容示例"),
    P("readonly",               "只读",     "禁止修改内容",     ALG_PROP_BOOL,   0,       "0"),
    P("class",                  "样式类",   "CSS 类名",        ALG_PROP_TEXT,   kDesign),
    P("visible",                "可视",     "是否可见",        ALG_PROP_BOOL,   0,       "1"),
    P("enabled",                "可用",     "是否可用",        ALG_PROP_BOOL,   0,       "1"),
    P("style.background-color", "背景颜色", "编辑区底色",       ALG_PROP_COLOR,  kSGroup, "#FFFFFF"),
    P("style.color",            "文字颜色", "默认文字颜色",     ALG_PROP_COLOR,  kStyle),
    P("style.border-color",     "边框颜色", "边框颜色",         ALG_PROP_COLOR,  kStyle,  "#CBD5E1"),
    P("style.flex-grow",        "弹性占比", "父级弹性容器权重", ALG_PROP_DOUBLE, kSGroup),
    P("style.margin",           "外边距",   "外边距（像素）",   ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kLineChartProps[] = {
    P("name",             "名称",     "唯一组件名",             ALG_PROP_TEXT,   kDesign),
    P("values",           "数据点",   "逗号分隔的数值序列",     ALG_PROP_TEXT,   0,       "28,46,35,68,54,82,76"),
    P("min",              "最小值",   "纵轴下界",              ALG_PROP_DOUBLE, 0,       "0"),
    P("max",              "最大值",   "纵轴上界",              ALG_PROP_DOUBLE, 0,       "100"),
    P("show-points",      "显示圆点", "是否在折线顶点画数据点", ALG_PROP_BOOL,   0,       "1"),
    P("class",            "样式类",   "CSS 类名",              ALG_PROP_TEXT,   kDesign),
    P("visible",          "可视",     "是否可见",              ALG_PROP_BOOL,   0,       "1"),
    P("style.line-color", "折线颜色", "主折线颜色",            ALG_PROP_COLOR,  kSGroup, "#3B82F6"),
    P("style.line-fill",  "填充颜色", "折线下方渐变填充色",     ALG_PROP_COLOR,  kStyle,  "#333B82F6"),
    P("style.line-grid",  "网格颜色", "横向参考网格线颜色",     ALG_PROP_COLOR,  kStyle,  "#E2E8F0"),
    P("style.line-width", "线宽",     "折线像素宽度",          ALG_PROP_INT,    kStyle,  "2"),
    P("style.flex-grow",  "弹性占比", "父级弹性容器权重",       ALG_PROP_DOUBLE, kSGroup),
    P("style.margin",     "外边距",   "外边距（像素）",        ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kBarChartProps[] = {
    P("name",            "名称",     "唯一组件名",                    ALG_PROP_TEXT,        kDesign),
    P("categories",      "分类标签", "X 轴分类名称（以 | 分隔）",      ALG_PROP_STRING_LIST, 0,       "一月|二月|三月|四月"),
    P("values",          "柱状数值", "逗号分隔的柱高数值",            ALG_PROP_TEXT,        0,       "42,68,55,86"),
    P("stacked",         "堆叠模式", "多系列是否堆叠显示",            ALG_PROP_BOOL,        0,       "0"),
    P("depth-3d",        "立体深度", "3D 透视挤压深度（像素，0=平面）", ALG_PROP_DOUBLE,     0,       "0"),
    P("show-values",     "显示数值", "柱顶显示数值标签",              ALG_PROP_BOOL,        0,       "1"),
    P("show-legend",     "显示图例", "顶部显示图例",                  ALG_PROP_BOOL,        0,       "0"),
    P("class",           "样式类",   "CSS 类名",                     ALG_PROP_TEXT,        kDesign),
    P("visible",         "可视",     "是否可见",                     ALG_PROP_BOOL,        0,       "1"),
    P("style.bar-color", "柱体颜色", "主柱体填充颜色",                ALG_PROP_COLOR,       kSGroup, "#3B82F6"),
    P("style.flex-grow", "弹性占比", "父级弹性容器权重",              ALG_PROP_DOUBLE,      kSGroup),
    P("style.margin",    "外边距",   "外边距（像素）",                ALG_PROP_TEXT,        kStyle),
};

constexpr alg_prop_meta kPieChartProps[] = {
    P("name",        "名称",     "唯一组件名",                ALG_PROP_TEXT,        kDesign),
    P("slices",      "扇区数据", "格式：名称1:值1|名称2:值2",  ALG_PROP_STRING_LIST, 0,       "桌面端:45|移动端:35|嵌入式:20"),
    P("donut-ratio", "环形内径", "0=实心饼图，0.5=环形图",     ALG_PROP_DOUBLE,      0,       "0.45"),
    P("depth-3d",    "立体深度", "3D 厚度像素（0=平面）",      ALG_PROP_DOUBLE,      0,       "0"),
    P("label-mode",  "标签模式", "扇区标签显示方式",           ALG_PROP_CHOICE,      0,       "2", kChoicesPieLabel),
    P("show-legend", "显示图例", "是否显示颜色图例",           ALG_PROP_BOOL,        0,       "1"),
    P("class",       "样式类",   "CSS 类名",                 ALG_PROP_TEXT,        kDesign),
    P("visible",     "可视",     "是否可见",                 ALG_PROP_BOOL,        0,       "1"),
    P("style.margin","外边距",   "外边距（像素）",            ALG_PROP_TEXT,        kStyle),
};

constexpr alg_prop_meta kArtTextProps[] = {
    P("name",            "名称",     "唯一组件名",                      ALG_PROP_TEXT,   kDesign),
    P("text",            "标题",     "艺术字文本",                     ALG_PROP_TEXT,   0,       "AlGUI"),
    P("arc-span",        "弧形张角", "0=水平直排，>0 上凸拱形，<0 下凹", ALG_PROP_DOUBLE, 0,       "0"),
    P("class",           "样式类",   "CSS 类名",                       ALG_PROP_TEXT,   kDesign),
    P("visible",         "可视",     "是否可见",                       ALG_PROP_BOOL,   0,       "1"),
    P("style.color",     "文字颜色", "艺术字主色",                     ALG_PROP_COLOR,  kSGroup, "#2563EB"),
    P("style.font-size", "字号",     "字号（像素）",                   ALG_PROP_INT,    kStyle,  "26"),
    P("style.margin",    "外边距",   "外边距（像素）",                 ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kSealStampProps[] = {
    P("name",        "名称",       "唯一组件名",         ALG_PROP_TEXT,   kDesign),
    P("shape",       "印章形状",   "圆形 / 椭圆 / 矩形", ALG_PROP_CHOICE, 0,       "0", kChoicesSealShape),
    P("top-text",    "上环文字",   "顶部弧形排布文字",    ALG_PROP_TEXT,   0,       "矢量电子印章示例"),
    P("center-text", "中心文字",   "印章中部文字",        ALG_PROP_TEXT,   0,       "审核通过"),
    P("bottom-text", "底部文字",   "印章底部编码或日期",  ALG_PROP_TEXT,   0,       "2026"),
    P("show-star",   "显示五角星", "中心是否绘制五角星",  ALG_PROP_BOOL,   0,       "1"),
    P("color",       "印泥颜色",   "印章整体颜色",        ALG_PROP_COLOR,  kGroup,  "#D62A2A"),
    P("class",       "样式类",     "CSS 类名",          ALG_PROP_TEXT,   kDesign),
    P("visible",     "可视",       "是否可见",          ALG_PROP_BOOL,   0,       "1"),
    P("style.margin","外边距",     "外边距（像素）",     ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kSlashTableProps[] = {
    P("name",            "名称",     "唯一组件名",                                 ALG_PROP_TEXT,        kDesign),
    P("diag-mode",       "斜线模式", "中文报表左上角斜线分区样式",                  ALG_PROP_CHOICE,      0,       "0", kChoicesDiagMode),
    P("diag-labels",     "斜线标题", "斜线表头各区标题（以 | 分隔）",               ALG_PROP_STRING_LIST, 0,       "部门|季度"),
    P("items",           "报表数据", "行间以 | 分隔，单元格以 , 分隔（首行表头）",  ALG_PROP_STRING_LIST, 0,       ",Q1,Q2,Q3|研发,128,156,184|产品,92,108,125|运营,76,88,104"),
    P("outer-border",    "外框线型", "报表外框复合边框线型（支持双线/三线拐角斜接）", ALG_PROP_CHOICE,      kGroup,  "6", kChoicesLineStyle),
    P("grid-border",     "网格线型", "内部网格线型",                               ALG_PROP_CHOICE,      0,       "1", kChoicesLineStyle),
    P("border-color",    "边框颜色", "外框与表头线颜色",                           ALG_PROP_COLOR,       0,       "#2A446C"),
    P("class",           "样式类",   "CSS 类名",                                  ALG_PROP_TEXT,        kDesign),
    P("visible",         "可视",     "是否可见",                                  ALG_PROP_BOOL,        0,       "1"),
    P("style.flex-grow", "弹性占比", "父级弹性容器权重",                           ALG_PROP_DOUBLE,      kSGroup),
    P("style.margin",    "外边距",   "外边距（像素）",                             ALG_PROP_TEXT,        kStyle),
};

constexpr alg_prop_meta kVectorCanvasProps[] = {
    P("name",            "名称",     "唯一组件名",                                     ALG_PROP_TEXT,        kDesign),
    P("show-grid",       "显示网格", "是否绘制辅助对齐网格",                            ALG_PROP_BOOL,        0,       "1"),
    P("grid-step",       "网格步长", "背景网格间距（像素）",                            ALG_PROP_DOUBLE,      0,       "20"),
    P("snap",            "吸附对齐", "拖动/缩放图元时自动吸附网格与参考线",              ALG_PROP_BOOL,        0,       "1"),
    P("shapes",          "预设图形", "格式：类型:x,y,w,h,文字,#填充,#描边（以 | 分隔）", ALG_PROP_STRING_LIST, 0,       "round_rect:18,24,84,42,开始,#DBEAFE,#2563EB|arrow:102,45,38,2,,#64748B,#64748B|diamond:140,18,92,54,判断,#FEF3C7,#D97706"),
    P("class",           "样式类",   "CSS 类名",                                      ALG_PROP_TEXT,        kDesign),
    P("visible",         "可视",     "是否可见",                                      ALG_PROP_BOOL,        0,       "1"),
    P("style.flex-grow", "弹性占比", "父级弹性容器权重",                               ALG_PROP_DOUBLE,      kSGroup),
    P("style.margin",    "外边距",   "外边距（像素）",                                 ALG_PROP_TEXT,        kStyle),
};

constexpr alg_prop_meta kSheetTabsProps[] = {
    P("name",            "名称",       "唯一组件名",                             ALG_PROP_TEXT,        kDesign),
    P("tabs",            "工作表列表", "格式：表名:#强调色（颜色可选，以 | 分隔）", ALG_PROP_STRING_LIST, 0,       "汇总表:#2563EB|明细表:#10B981|图表页:#F59E0B"),
    P("active",          "当前工作表", "当前激活页索引（0 基）",                  ALG_PROP_INT,         0,       "0"),
    P("split-ratio",     "分割比例",   "标签区与右侧滚动条的宽度占比（0.2..0.9）", ALG_PROP_DOUBLE,      0,       "0.65"),
    P("class",           "样式类",     "CSS 类名",                               ALG_PROP_TEXT,        kDesign),
    P("visible",         "可视",       "是否可见",                               ALG_PROP_BOOL,        0,       "1"),
    P("style.flex-grow", "弹性占比",   "父级弹性容器权重",                        ALG_PROP_DOUBLE,      kSGroup),
    P("style.margin",    "外边距",     "外边距（像素）",                          ALG_PROP_TEXT,        kStyle),
};

constexpr alg_prop_meta kRulerProps[] = {
    P("name",            "名称",     "唯一组件名",                      ALG_PROP_TEXT,   kDesign),
    P("orientation",     "标尺方向", "水平或竖直排布",                   ALG_PROP_CHOICE, 0,       "0", kChoicesOrient),
    P("unit",            "刻度单位", "像素 / 毫米 / 厘米 / 英寸 / 磅",   ALG_PROP_CHOICE, 0,       "0", kChoicesRulerUnit),
    P("scale",           "缩放倍率", "视图缩放比例（默认 1.0）",         ALG_PROP_DOUBLE, 0,       "1"),
    P("origin",          "原点偏移", "0 刻度起始像素偏移",               ALG_PROP_DOUBLE, 0,       "0"),
    P("cursor-pos",      "游标位置", "实时游标参考线像素位置（<0隐藏）", ALG_PROP_DOUBLE, 0,       "120"),
    P("class",           "样式类",   "CSS 类名",                       ALG_PROP_TEXT,   kDesign),
    P("visible",         "可视",     "是否可见",                       ALG_PROP_BOOL,   0,       "1"),
    P("style.flex-grow", "弹性占比", "父级弹性容器权重",                ALG_PROP_DOUBLE, kSGroup),
    P("style.margin",    "外边距",   "外边距（像素）",                  ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kScrollbarProps[] = {
    P("name",                        "名称",     "唯一组件名",            ALG_PROP_TEXT,   kDesign),
    P("vertical",                    "竖向排列", "真=竖向滚动条，假=横向", ALG_PROP_BOOL,   0,       "1"),
    P("maximum",                     "最大值",   "可滚动总范围",          ALG_PROP_DOUBLE, 0,       "100"),
    P("page",                        "页大小",   "滑块代表的可视长度",    ALG_PROP_DOUBLE, 0,       "25"),
    P("value",                       "当前位置", "当前滚动值",            ALG_PROP_DOUBLE, 0,       "20"),
    P("class",                       "样式类",   "CSS 类名",             ALG_PROP_TEXT,   kDesign),
    P("visible",                     "可视",     "是否可见",             ALG_PROP_BOOL,   0,       "1"),
    P("style.scrollbar-thumb-color", "滑块颜色", "滑块前景填充色",        ALG_PROP_COLOR,  kSGroup),
    P("style.scrollbar-track-color", "轨道颜色", "滚动槽背景色",          ALG_PROP_COLOR,  kStyle),
    P("style.scrollbar-radius",      "圆角半径", "滑块圆角（像素）",      ALG_PROP_INT,    kStyle,  "4"),
    P("style.margin",                "外边距",   "外边距（像素）",        ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kMatrixPickerProps[] = {
    P("name",        "名称",     "唯一组件名",          ALG_PROP_TEXT, kDesign),
    P("rows",        "初始行数", "网格初始显示行数",     ALG_PROP_INT,  0, "5"),
    P("cols",        "初始列数", "网格初始显示列数",     ALG_PROP_INT,  0, "6"),
    P("max-rows",    "最大行数", "可自动扩展的最大行数", ALG_PROP_INT,  0, "10"),
    P("max-cols",    "最大列数", "可自动扩展的最大列数", ALG_PROP_INT,  0, "10"),
    P("class",       "样式类",   "CSS 类名",           ALG_PROP_TEXT, kDesign),
    P("visible",     "可视",     "是否可见",           ALG_PROP_BOOL, 0, "1"),
    P("style.margin","外边距",   "外边距（像素）",      ALG_PROP_TEXT, kStyle),
};

constexpr alg_prop_meta kPaintBoxProps[] = {
    P("name",                   "名称",     "唯一组件名",                  ALG_PROP_TEXT,   kDesign),
    P("text",                   "占位标题", "设计期或未绑定绘制时显示的提示", ALG_PROP_TEXT,   0,       "自绘画布"),
    P("class",                  "样式类",   "CSS 类名",                   ALG_PROP_TEXT,   kDesign),
    P("visible",                "可视",     "是否可见",                   ALG_PROP_BOOL,   0,       "1"),
    P("style.background-color", "背景颜色", "画布底层填充色",              ALG_PROP_COLOR,  kSGroup, "#0F172A"),
    P("style.border-color",     "边框颜色", "画布外边框颜色",              ALG_PROP_COLOR,  kStyle,  "#334155"),
    P("style.border-radius",    "圆角半径", "画布裁剪与边框圆角（像素）",   ALG_PROP_INT,    kStyle,  "12"),
    P("style.border-width",     "边框宽度", "画布外边框线宽（像素）",       ALG_PROP_INT,    kStyle,  "1"),
    P("style.flex-grow",        "弹性占比", "父级弹性容器权重",            ALG_PROP_DOUBLE, kSGroup),
    P("style.margin",           "外边距",   "外边距（像素）",              ALG_PROP_TEXT,   kStyle),
};

constexpr alg_prop_meta kMenuBarProps[] = {
    P("name",                 "名称",       "唯一组件名",                                    ALG_PROP_TEXT,  kDesign),
    P("items",                "菜单定义",   "格式：分组:项1(Ctrl+N),项2,-,项3|分组2:项A",     ALG_PROP_TEXT,  0,       "文件:新建(Ctrl+N),打开(Ctrl+O),-,退出|编辑:撤销(Ctrl+Z),重做(Ctrl+Y)|帮助:关于"),
    P("last-id",              "最近菜单ID", "最近一次点击触发的菜单项序号（只读）",           ALG_PROP_INT,   ALG_PROP_FLAG_READONLY, "-1"),
    P("last-text",            "最近菜单项", "最近一次点击触发的菜单项标题（只读）",           ALG_PROP_TEXT,  ALG_PROP_FLAG_READONLY, ""),
    P("class",                "样式类",     "CSS 类名",                                      ALG_PROP_TEXT,  kDesign),
    P("visible",              "可视",       "是否可见",                                      ALG_PROP_BOOL,  0,       "1"),
    P("style.menu-bar-bg",    "背景颜色",   "菜单栏底色",                                    ALG_PROP_COLOR, kSGroup),
    P("style.menu-bar-text",  "文字颜色",   "菜单栏按钮文字色",                              ALG_PROP_COLOR, kStyle),
    P("style.menu-bar-hover", "悬停底色",   "鼠标悬停底色",                                  ALG_PROP_COLOR, kStyle),
    P("style.menu-bar-line",  "底部分隔线", "菜单栏底缘 1px 细线颜色",                       ALG_PROP_COLOR, kStyle),
    P("style.margin",         "外边距",     "外边距（像素）",                                ALG_PROP_TEXT,  kStyle),
};

constexpr alg_prop_meta kToolbarProps[] = {
    P("name",            "名称",       "唯一组件名",                                        ALG_PROP_TEXT,  kDesign),
    P("items",           "按钮项",     "以 | 分隔；- 为分隔线，> 为弹簧，*前缀为可勾选按钮", ALG_PROP_TEXT,  0,       "新建|打开|保存|-|撤销|重做|>|设置"),
    P("last-command",    "最近命令号", "最近一次点击触发的工具按钮命令号（只读）",           ALG_PROP_INT,   ALG_PROP_FLAG_READONLY, "0"),
    P("last-text",       "最近按钮",   "最近一次点击触发的工具按钮标题（只读）",             ALG_PROP_TEXT,  ALG_PROP_FLAG_READONLY, ""),
    P("class",           "样式类",     "CSS 类名",                                          ALG_PROP_TEXT,  kDesign),
    P("visible",         "可视",       "是否可见",                                          ALG_PROP_BOOL,  0,       "1"),
    P("style.bar-bg",    "背景颜色",   "工具条背景颜色",                                    ALG_PROP_COLOR, kSGroup),
    P("style.bar-text",  "文字颜色",   "工具按钮文字颜色",                                  ALG_PROP_COLOR, kStyle),
    P("style.bar-hover", "悬停底色",   "工具按钮悬停底色",                                  ALG_PROP_COLOR, kStyle),
    P("style.bar-line",  "底部分隔线", "工具条底边线颜色",                                  ALG_PROP_COLOR, kStyle),
    P("style.margin",    "外边距",     "外边距（像素）",                                    ALG_PROP_TEXT,  kStyle),
};

constexpr alg_prop_meta kStatusBarProps[] = {
    P("name",                      "名称",     "唯一组件名",                                    ALG_PROP_TEXT,  kDesign),
    P("panels",                    "面板项",   "以 | 分隔；“文字:宽度”定宽，省略宽度为弹性面板", ALG_PROP_TEXT,  0,       "就绪|UTF-8:72|100%:64"),
    P("simple-mode",               "单格模式", "开启后整条状态栏显示单格提示文本",               ALG_PROP_BOOL,  0,       "0"),
    P("simple-text",               "单格文本", "单格模式下显示的状态文本",                       ALG_PROP_TEXT,  0,       ""),
    P("last-panel",                "最近面板", "最近一次点击的状态栏面板索引（只读）",           ALG_PROP_INT,   ALG_PROP_FLAG_READONLY, "-1"),
    P("style.statusbar-size-grip", "缩放握把", "在右下角显示窗口缩放握把",                       ALG_PROP_BOOL,  kStyle,  "1"),
    P("class",                     "样式类",   "CSS 类名",                                      ALG_PROP_TEXT,  kDesign),
    P("visible",                   "可视",     "是否可见",                                      ALG_PROP_BOOL,  0,       "1"),
    P("style.bar-bg",              "背景颜色", "状态条背景颜色",                                ALG_PROP_COLOR, kSGroup),
    P("style.bar-text",            "文字颜色", "状态条文字颜色",                                ALG_PROP_COLOR, kStyle),
    P("style.bar-line",            "分隔线色", "面板间竖分隔线颜色",                            ALG_PROP_COLOR, kStyle),
    P("style.margin",              "外边距",   "外边距（像素）",                                ALG_PROP_TEXT,  kStyle),
};

template <size_t N>
constexpr PropSpan make_span(const alg_prop_meta (&arr)[N]) noexcept {
    return {arr, static_cast<int32_t>(N)};
}

} // namespace

PropSpan props_container() noexcept       { return make_span(kContainerProps); }
PropSpan props_label() noexcept           { return make_span(kLabelProps); }
PropSpan props_button() noexcept          { return make_span(kButtonProps); }
PropSpan props_edit() noexcept            { return make_span(kEditProps); }
PropSpan props_check() noexcept           { return make_span(kCheckProps); }
PropSpan props_switch() noexcept          { return make_span(kSwitchProps); }
PropSpan props_radio() noexcept           { return make_span(kRadioProps); }
PropSpan props_progress() noexcept        { return make_span(kProgressProps); }
PropSpan props_slider() noexcept          { return make_span(kSliderProps); }
PropSpan props_combo() noexcept           { return make_span(kComboProps); }
PropSpan props_number() noexcept          { return make_span(kNumberProps); }
PropSpan props_group() noexcept           { return make_span(kGroupProps); }
PropSpan props_hyperlink() noexcept       { return make_span(kHyperlinkProps); }
PropSpan props_image_view() noexcept      { return make_span(kImageViewProps); }
PropSpan props_icon_btn() noexcept        { return make_span(kIconBtnProps); }
PropSpan props_split_btn() noexcept       { return make_span(kSplitBtnProps); }
PropSpan props_page_host() noexcept       { return make_span(kPageHostProps); }
PropSpan props_scroll_view() noexcept     { return make_span(kScrollViewProps); }
PropSpan props_tab() noexcept             { return make_span(kTabProps); }
PropSpan props_segmented() noexcept       { return make_span(kSegmentedProps); }
PropSpan props_splitter() noexcept        { return make_span(kSplitterProps); }
PropSpan props_accordion() noexcept       { return make_span(kAccordionProps); }
PropSpan props_roll_menu() noexcept       { return make_span(kRollMenuProps); }
PropSpan props_circle_progress() noexcept { return make_span(kCircleProgressProps); }
PropSpan props_spinner() noexcept         { return make_span(kSpinnerProps); }
PropSpan props_date_box() noexcept        { return make_span(kDateBoxProps); }
PropSpan props_calendar() noexcept        { return make_span(kCalendarProps); }
PropSpan props_lunar_date_box() noexcept  { return make_span(kLunarDateBoxProps); }
PropSpan props_lunar_calendar() noexcept  { return make_span(kLunarCalendarProps); }
PropSpan props_hotkey() noexcept          { return make_span(kHotkeyProps); }
PropSpan props_ip_address() noexcept      { return make_span(kIpAddressProps); }
PropSpan props_color_picker() noexcept    { return make_span(kColorPickerProps); }
PropSpan props_list_view() noexcept       { return make_span(kListViewProps); }
PropSpan props_tree() noexcept            { return make_span(kTreeProps); }
PropSpan props_rich_text() noexcept       { return make_span(kRichTextProps); }
PropSpan props_line_chart() noexcept      { return make_span(kLineChartProps); }
PropSpan props_bar_chart() noexcept       { return make_span(kBarChartProps); }
PropSpan props_pie_chart() noexcept       { return make_span(kPieChartProps); }
PropSpan props_art_text() noexcept        { return make_span(kArtTextProps); }
PropSpan props_seal_stamp() noexcept      { return make_span(kSealStampProps); }
PropSpan props_slash_table() noexcept     { return make_span(kSlashTableProps); }
PropSpan props_vector_canvas() noexcept   { return make_span(kVectorCanvasProps); }
PropSpan props_sheet_tabs() noexcept      { return make_span(kSheetTabsProps); }
PropSpan props_ruler() noexcept           { return make_span(kRulerProps); }
PropSpan props_scrollbar() noexcept       { return make_span(kScrollbarProps); }
PropSpan props_matrix_picker() noexcept   { return make_span(kMatrixPickerProps); }
PropSpan props_paint_box() noexcept       { return make_span(kPaintBoxProps); }
PropSpan props_menu_bar() noexcept        { return make_span(kMenuBarProps); }
PropSpan props_toolbar() noexcept         { return make_span(kToolbarProps); }
PropSpan props_status_bar() noexcept      { return make_span(kStatusBarProps); }

} // namespace algui::reflect_detail
