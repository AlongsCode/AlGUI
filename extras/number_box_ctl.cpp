#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "extras_components.h"
#include "shared/extras_draw.h"
#include "shared/extras_util.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

// 一、状态

constexpr int32_t kArrowNone = 0;
constexpr int32_t kArrowDown = 1;
constexpr int32_t kArrowUp = 2;

constexpr uint32_t kNumBoxMagic = 0x4E554D21u;   // 'NUM!'

constexpr int32_t kBaseDecimal = 10;
constexpr int32_t kBaseHex = 16;

// 长按时区分首次延迟和后续重复间隔。
constexpr float kNumFirstDelayMs = 530.0f;   // = Windows 的 CursorBlinkRate 缺省值
constexpr float kNumRepeatMs = 100.0f;

constexpr const char* kEditClass = ALGUI_CLASS_EDIT_BOX;

struct NumberBoxState {
    uint32_t magic = 0;

    // 允许最小值大于最大值，此时步进方向相反。
    int32_t min_v = 0;
    int32_t max_v = 100;
    int32_t value = 0;
    int32_t step = 1;

    // 形态
    int32_t wrap = 0;        ///< 1 = UDS_WRAP 语义（越界回绕）
    int32_t base = kBaseDecimal;
    int32_t grouping = 1;    ///< 1 = 十进制带千分位（UDS_NOTHOUSANDS 的取反）

    // 交互
    int32_t hover = kArrowNone;    ///< 当前悬停在哪块箭头（kArrowNone 表示都不在）
    int32_t pressed = kArrowNone;  ///< 当前按住哪块
    float hold_ms = 0.0f;          ///< 已经按住多久（攒到首延迟就开始自动重复）
    float repeat_acc = 0.0f;       ///< 自动重复的余量累加器
    int32_t repeating = 0;         ///< 1 = 已经进入"每 100ms 一次"的阶段

    // 孩子（"控件即部件"）
    alg_widget edit =  0;
    int32_t edit_tried = 0;        ///< 只尝试建一次

    // 回调
    algui_number_box_delta_fn on_delta = nullptr;
    void* delta_user = nullptr;
    algui_number_box_change_fn on_change = nullptr;
    void* change_user = nullptr;
};

NumberBoxState* numbox_of(alg_widget widget) {
    return static_cast<NumberBoxState*>(state_of(widget, kNumBoxMagic));
}

int32_t num_compare(int32_t x, int32_t y) {
    return x > y ? 1 : (x < y ? -1 : 0);
}

int32_t num_nudge(NumberBoxState& s) {
    int32_t lo = s.min_v;
    int32_t hi = s.max_v;
    if (num_compare(hi, lo) < 0) {          // 允许范围反向
        const int32_t t = lo;
        lo = hi;
        hi = t;
    }
    const int32_t was = s.value;
    if (s.wrap != 0) {
        // 环绕模式下越界时跳到另一端。
        if (num_compare(s.value, lo) < 0) s.value = hi;
        else if (num_compare(s.value, hi) > 0) s.value = lo;
    } else {
        if (num_compare(s.value, lo) < 0) s.value = lo;
        else if (num_compare(s.value, hi) > 0) s.value = hi;
    }
    return s.value != was ? 1 : 0;
}

// 反向值域会反转步进方向。应用可在值变化前修改增量或取消本次操作。
void num_bump(alg_widget self, NumberBoxState& s, int32_t arrow) {
    int32_t increment = s.step;
    if (increment == 0) return;                  // 零步长不更新

    int32_t direction = num_compare(s.max_v, s.min_v) < 0 ? -1 : 1;
    if (arrow == kArrowUp) { /* 保持方向 */ }
    if (arrow == kArrowDown) direction = -direction;

    int32_t delta = increment * direction;
    if (s.on_delta != nullptr && s.on_delta(self, &delta, s.delta_user) != 0) {
        return;                                  // 应用取消本次更改
    }
    const int32_t before = s.value;
    s.value += delta;
    // 按移动方向对齐到步长的整数倍。
    if (increment > 0) {
        for (;;) {
            if (s.value % increment == 0) break;
            s.value += direction;
        }
    }
    num_nudge(s);
    if (s.value != before && s.on_change != nullptr) {
        s.on_change(self, s.value, s.change_user);
    }
}

std::string num_format(int32_t value, int32_t base, int32_t grouping) {
    char buf[64];
    if (base == kBaseHex) {
        // 根据边界大小选择四位或八位十六进制格式。
        std::snprintf(buf, sizeof(buf), "0x%08X", static_cast<unsigned>(value));
        return buf;
    }
    // 十进制按绝对值分组。
    const int32_t v = value;
    const bool neg = v < 0;
    uint32_t abs_v = neg ? static_cast<uint32_t>(-(static_cast<int64_t>(v))) : static_cast<uint32_t>(v);
    char digits[32];
    int32_t n = 0;
    do {
        digits[n++] = static_cast<char>('0' + (abs_v % 10u));
        abs_v /= 10u;
    } while (abs_v != 0 && n < 31);
    std::string out;
    if (neg) out.push_back('-');
    for (int32_t i = n - 1; i >= 0; --i) {
        out.push_back(digits[i]);
        if (grouping != 0 && v >= 1000 && i > 0 && (i % 3) == 0) out.push_back(',');
    }
    return out;
}

// 把当前值同步到内嵌编辑框。
void num_setint(alg_widget self, NumberBoxState& s) {
    if (s.edit == 0) return;
    const std::string text = num_format(s.value, s.base, s.grouping);
    const char* cur = alg_widget_get_text(s.edit);
    if (cur != nullptr && text == cur) return;    // 防止回调重入
    alg_widget_set_text(s.edit, text.c_str());
}

// 四、几何（两块箭头）

int32_t num_arrow_w(alg_widget self) {
    const float w = style_num(self, ALGUI_STYLE_NUMBER_ARROW_W, 18.0f);
    return static_cast<int32_t>(w > 4.0f ? w : 4.0f);
}

// 右侧箭头区域上下均分，使用控件局部坐标。
alg_rect num_arrow_rect(alg_widget self, int32_t which) {
    const alg_rect body = alg_widget_get_bounds(self);
    const float aw = static_cast<float>(num_arrow_w(self));
    const float half_h = std::floor(body.h * 0.5f);
    if (which == kArrowUp) return alg_rect{body.w - aw, 0.0f, aw, body.h - half_h};
    return alg_rect{body.w - aw, body.h - half_h, aw, half_h};
}

int32_t num_hit_arrow(alg_widget self, float lx, float ly) {
    const alg_rect up = num_arrow_rect(self, kArrowUp);
    const alg_rect dn = num_arrow_rect(self, kArrowDown);
    if (lx >= up.x && lx <= up.x + up.w && ly >= up.y && ly <= up.y + up.h) return kArrowUp;
    if (lx >= dn.x && lx <= dn.x + dn.w && ly >= dn.y && ly <= dn.y + dn.h) return kArrowDown;
    return kArrowNone;
}

/// 通过逐行填充矩形绘制实心三角形。
void num_paint_triangle(alg_canvas* canvas, const alg_rect& box, bool up, const alg_color& c) {
    const float cx = box.x + box.w * 0.5f;
    const float cy = box.y + box.h * 0.5f;
    const float half = std::min(box.w, box.h) * 0.22f;   // 半宽
    const int32_t rows = static_cast<int32_t>(half * 2.0f);
    for (int32_t i = 0; i < rows; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(rows > 1 ? rows - 1 : 1);
        const float w = 2.0f * half * (up ? t : (1.0f - t));
        const float y = cy - half + static_cast<float>(i);
        const alg_rect line{cx - w * 0.5f, y, w < 1.0f ? 1.0f : w, 1.0f};
        alg_canvas_fill_rect(canvas, &line, c);
    }
}

// 五、内嵌编辑框孩子 —— "控件即部件"（与日期框/下拉框同一套路）

void num_sync_edit_style(alg_widget self, alg_widget edit) {
    if (edit == 0) return;
    const alg_color unset{0, 0, 0, 0};
    const alg_color bg = alg_widget_style_color(self, ALG_STYLE_BACKGROUND, unset, ALG_STYLE_ANY_STATE);
    if (bg.a > 0) alg_widget_set_style_color_all(edit, ALG_STYLE_BACKGROUND, bg);
    const alg_color fg = alg_widget_style_color(self, ALG_STYLE_TEXT_COLOR, unset, ALG_STYLE_ANY_STATE);
    if (fg.a > 0) alg_widget_set_style_color_all(edit, ALG_STYLE_TEXT_COLOR, fg);
    const alg_color bd = alg_widget_style_color(self, ALG_STYLE_BORDER_COLOR, unset, ALG_STYLE_ANY_STATE);
    if (bd.a > 0) alg_widget_set_style_color_all(edit, ALG_STYLE_BORDER_COLOR, bd);
    const alg_color caret = alg_widget_style_color(self, ALGUI_STYLE_CARET_COLOR, unset, ALG_STYLE_ANY_STATE);
    if (caret.a > 0) alg_widget_set_style_color_all(edit, ALGUI_STYLE_CARET_COLOR, caret);
    const alg_color sel = alg_widget_style_color(self, ALGUI_STYLE_SELECTION_COLOR, unset, ALG_STYLE_ANY_STATE);
    if (sel.a > 0) alg_widget_set_style_color_all(edit, ALGUI_STYLE_SELECTION_COLOR, sel);
    const float fs = alg_widget_style_number(self, ALG_STYLE_FONT_SIZE, 0.0f, ALG_STYLE_ANY_STATE);
    if (fs > 0.0f) alg_widget_set_font_size(edit, fs);
}

/// 首次绘制前建立 Edit，随后按数字框的窗口坐标更新它的位置。
void num_layout_edit(alg_widget self, NumberBoxState& s) {
    if (s.edit == 0 && s.edit_tried != 0) return;
    const alg_rect body = alg_widget_get_bounds(self);
    const float aw = static_cast<float>(num_arrow_w(self));
    const alg_rect er{body.x + 1.0f, body.y + 1.0f, std::max(8.0f, body.w - aw - 2.0f),
                      std::max(8.0f, body.h - 2.0f)};
    if (s.edit != 0) {
        alg_widget_set_bounds(s.edit, &er);
        num_sync_edit_style(self, s.edit);
        return;
    }
    s.edit_tried = 1;
    s.edit = alg_widget_create_ex(self, kEditClass, &er);
    num_sync_edit_style(self, s.edit);
    num_setint(self, s);
}

// 六、控件过程

int32_t ALG_CALL numbox_proc(alg_widget self, int32_t event, const alg_widget_event_info* info,
                    void* /*user*/) {
    // 初始化时状态块还没有类型标记，不能通过 numbox_of 查询。
    void* raw = alg_widget_user_data(self);
    if (raw == nullptr) return 0;
    auto* s = static_cast<NumberBoxState*>(raw);
    if (event != ALG_WE_INIT && s->magic != kNumBoxMagic) return 0;   // 不是数字框

    switch (event) {
        case ALG_WE_INIT:
            s->magic = kNumBoxMagic;
            s->min_v = 0;
            s->max_v = 100;
            s->value = 0;
            s->step = 1;
            s->wrap = 0;
            s->base = kBaseDecimal;
            s->grouping = 1;
            s->hover = kArrowNone;
            s->pressed = kArrowNone;
            s->hold_ms = 0.0f;
            s->repeat_acc = 0.0f;
            s->repeating = 0;
            s->edit = 0;
            s->edit_tried = 0;
            s->on_delta = nullptr;
            s->delta_user = nullptr;
            s->on_change = nullptr;
            s->change_user = nullptr;
            // 等首次绘制或交互再创建 Edit，以使用布局后的坐标和样式。
            return 1;

        case ALG_WE_PAINT: {
            alg_canvas* canvas = info->canvas;
            if (canvas == nullptr) return 0;
            // 内核先画父控件，再遍历它的孩子，首帧即可画出 Edit。
            num_layout_edit(self, *s);
            const alg_rect body = alg_widget_get_bounds(self);
            const alg_color bg = alg_widget_style_color(self, ALGUI_STYLE_NUMBER_ARROW_BG,
                                                        alg_color{238, 240, 244, 255},
                                                        ALG_STYLE_ANY_STATE);
            const alg_color fg = alg_widget_style_color(self, ALGUI_STYLE_NUMBER_ARROW_FG,
                                                        alg_color{60, 66, 76, 255},
                                                        ALG_STYLE_ANY_STATE);
            const alg_rect up = num_arrow_rect(self, kArrowUp);
            const alg_rect dn = num_arrow_rect(self, kArrowDown);
            const alg_rect up_w{body.x + up.x, body.y + up.y, up.w, up.h};
            const alg_rect dn_w{body.x + dn.x, body.y + dn.y, dn.w, dn.h};
            const alg_color up_bg = s->pressed == kArrowUp
                                        ? alg_color{static_cast<uint8_t>(bg.r * 0.86f),
                                                    static_cast<uint8_t>(bg.g * 0.86f),
                                                    static_cast<uint8_t>(bg.b * 0.86f), bg.a}
                                        : bg;
            const alg_color dn_bg = s->pressed == kArrowDown
                                        ? alg_color{static_cast<uint8_t>(bg.r * 0.86f),
                                                    static_cast<uint8_t>(bg.g * 0.86f),
                                                    static_cast<uint8_t>(bg.b * 0.86f), bg.a}
                                        : bg;
            alg_canvas_fill_rect(canvas, &up_w, up_bg);
            alg_canvas_fill_rect(canvas, &dn_w, dn_bg);
            const alg_color seam_c = alg_widget_style_color(self, ALG_STYLE_BORDER_COLOR,
                                                            alg_color{206, 210, 218, 255},
                                                            ALG_STYLE_ANY_STATE);
            const alg_rect seam{body.x + up.x, body.y + up.y + up.h - 1.0f, up.w, 1.0f};
            alg_canvas_fill_rect(canvas, &seam, seam_c);
            const alg_color outer_bd = alg_widget_style_color(self, ALG_STYLE_BORDER_COLOR,
                                                              alg_color{0, 0, 0, 0},
                                                              ALG_STYLE_ANY_STATE);
            if (outer_bd.a > 0) alg_canvas_stroke_rect(canvas, &body, outer_bd, 1.0f);
            num_paint_triangle(canvas, up_w, true, fg);
            num_paint_triangle(canvas, dn_w, false, fg);
            return 1;
        }

        case ALG_WE_POINTER_DOWN: {
            if (s->edit == 0) num_layout_edit(self, *s);
            const int32_t hit = num_hit_arrow(self, info->x, info->y);
            if (hit == kArrowNone) return 0;
            s->pressed = hit;
            s->hold_ms = 0.0f;
            s->repeat_acc = 0.0f;
            s->repeating = 0;
            num_bump(self, *s, hit);              // 按下时立即步进一次
            num_setint(self, *s);
            alg_widget_request_frame(self, 16.0f);   // 帧时钟起来才会自动重复
            alg_widget_invalidate(self);
            return 1;
        }

        case ALG_WE_POINTER_MOVE: {
            const int32_t hit = num_hit_arrow(self, info->x, info->y);
            if (hit != s->hover) {
                s->hover = hit;
                alg_widget_invalidate(self);
            }
            return hit != kArrowNone ? 1 : 0;
        }

        case ALG_WE_POINTER_UP:
            if (s->pressed != kArrowNone) {
                s->pressed = kArrowNone;
                s->repeating = 0;
                alg_widget_invalidate(self);
                return 1;
            }
            return 0;

        case ALG_WE_POINTER_LEAVE:
            if (s->hover != kArrowNone) {
                s->hover = kArrowNone;
                alg_widget_invalidate(self);
            }
            return 0;

        case ALG_WE_TICK: {
            // 长按超过首次延迟后按固定间隔重复步进。
            if (s->pressed == kArrowNone) return 0;
            const float dt = info->delta;
            s->hold_ms += dt;
            if (s->repeating == 0 && s->hold_ms >= kNumFirstDelayMs) {
                s->repeating = 1;
                // 帧间隔可能跨过触发时刻，保留多出的时间用于下一次计时。
                s->repeat_acc = s->hold_ms - kNumFirstDelayMs;
                s->hold_ms = kNumFirstDelayMs;      // 夹住，免得越攒越大
            }
            if (s->repeating != 0) {
                s->repeat_acc += dt;
                while (s->repeat_acc >= kNumRepeatMs) {
                    s->repeat_acc -= kNumRepeatMs;
                    num_bump(self, *s, s->pressed);
                }
                num_setint(self, *s);
                alg_widget_invalidate(self);
            }
            return 1;                             // 还在按：要下一帧
        }

        case ALG_WE_KEY_DOWN: {
            // 上下方向键每次移动一步。
            if (s->edit == 0) num_layout_edit(self, *s);
            if (info->key == ALG_KEY_UP) { num_bump(self, *s, kArrowUp); num_setint(self, *s); return 1; }
            if (info->key == ALG_KEY_DOWN) { num_bump(self, *s, kArrowDown); num_setint(self, *s); return 1; }
            if (info->key == ALG_KEY_PAGE_UP) {
                num_bump(self, *s, kArrowUp);
                num_bump(self, *s, kArrowUp);
                num_setint(self, *s);
                return 1;
            }
            if (info->key == ALG_KEY_PAGE_DOWN) {
                num_bump(self, *s, kArrowDown);
                num_bump(self, *s, kArrowDown);
                num_setint(self, *s);
                return 1;
            }
            return 0;
        }

        case ALG_WE_WHEEL: {
            if (s->edit == 0) num_layout_edit(self, *s);
            if (info->delta > 0.0f) num_bump(self, *s, kArrowUp);
            else if (info->delta < 0.0f) num_bump(self, *s, kArrowDown);
            else return 0;
            num_setint(self, *s);
            return 1;
        }

        case ALG_WE_CURSOR_QUERY:
            return num_hit_arrow(self, info->x, info->y) != kArrowNone
                       ? static_cast<int32_t>(ALG_CURSOR_ARROW)
                       : 0;

        default:
            return 0;
    }
}

} // namespace

alg_widget ALG_CALL algui_number_box_create(alg_widget parent, const alg_rect* rect) {
    if (parent == 0 || rect == 0) return 0;
    return alg_widget_create_ex(parent, ALGUI_CLASS_NUMBER_BOX, rect);
}

int32_t ALG_CALL algui_number_box_get(alg_widget widget) {
    NumberBoxState* s = numbox_of(widget);
    return s == nullptr ? 0 : s->value;
}

void ALG_CALL algui_number_box_set(alg_widget widget, int32_t value) {
    NumberBoxState* s = numbox_of(widget);
    if (s == nullptr) return;
    const int32_t before = s->value;
    s->value = value;
    num_nudge(*s);                        // 先限制范围，再更新文本
    num_setint(widget, *s);
    alg_widget_invalidate(widget);
    if (s->value != before && s->on_change != nullptr) {
        s->on_change(widget, s->value, s->change_user);
    }
}

void ALG_CALL algui_number_box_set_range(alg_widget widget, int32_t min_value, int32_t max_value) {
    NumberBoxState* s = numbox_of(widget);
    if (s == nullptr) return;
    s->min_v = min_value;
    s->max_v = max_value;                 // 范围变化后重新约束当前值
    const int32_t before = s->value;
    num_nudge(*s);
    // 用户回调可立即释放控件，在通知前同步显示。
    num_setint(widget, *s);
    alg_widget_invalidate(widget);
    if (s->value != before && s->on_change != nullptr) {
        s->on_change(widget, s->value, s->change_user);
    }
}

int32_t ALG_CALL algui_number_box_min(alg_widget widget) {
    NumberBoxState* s = numbox_of(widget);
    return s == nullptr ? 0 : s->min_v;
}

int32_t ALG_CALL algui_number_box_max(alg_widget widget) {
    NumberBoxState* s = numbox_of(widget);
    return s == nullptr ? 0 : s->max_v;
}

void ALG_CALL algui_number_box_set_step(alg_widget widget, int32_t step) {
    NumberBoxState* s = numbox_of(widget);
    if (s == nullptr) return;
    s->step = step;
}

int32_t ALG_CALL algui_number_box_step(alg_widget widget) {
    NumberBoxState* s = numbox_of(widget);
    return s == nullptr ? 0 : s->step;
}

void ALG_CALL algui_number_box_set_wrap(alg_widget widget, int32_t wrap) {
    NumberBoxState* s = numbox_of(widget);
    if (s == nullptr) return;
    s->wrap = wrap != 0 ? 1 : 0;
}

int32_t ALG_CALL algui_number_box_wrap(alg_widget widget) {
    NumberBoxState* s = numbox_of(widget);
    return s == nullptr ? 0 : s->wrap;
}

alg_widget ALG_CALL algui_number_box_edit(alg_widget widget) {
    NumberBoxState* s = numbox_of(widget);
    return s == 0 ? 0 : s->edit;
}

void ALG_CALL algui_number_box_on_delta(alg_widget widget, algui_number_box_delta_fn fn,
                                        void* user) {
    NumberBoxState* s = numbox_of(widget);
    if (s == nullptr) return;
    s->on_delta = fn;
    s->delta_user = user;
}

void ALG_CALL algui_number_box_on_change(alg_widget widget, algui_number_box_change_fn fn,
                                         void* user) {
    NumberBoxState* s = numbox_of(widget);
    if (s == nullptr) return;
    s->on_change = fn;
    s->change_user = user;
}

int32_t ALG_CALL algui_number_box_arrow_rect(alg_widget widget, int32_t which,
                                             alg_rect* out_rect) {
    NumberBoxState* s = numbox_of(widget);
    if (s == nullptr || out_rect == nullptr) return 0;
    if (which != kArrowUp && which != kArrowDown) return 0;
    *out_rect = num_arrow_rect(widget, which);   // 控件局部坐标
    return 1;
}

int32_t algui_number_box_ctl_register_self(alg_engine engine) {
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = ALGUI_CLASS_NUMBER_BOX;
    cls.user_data_size = static_cast<uint32_t>(sizeof(NumberBoxState));
    cls.flags = ALG_WCF_INTERACTIVE | ALG_WCF_FOCUSABLE;
    cls.cursor = ALG_CURSOR_ARROW;      // 默认箭头；箭头块上由 CURSOR_QUERY 回 ARROW
    cls.proc = &numbox_proc;
    cls.user = nullptr;
    return alg_widget_class_register(engine, &cls) ? 1 : 0;
}
