#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "extras_components.h"
#include "shared/extras_draw.h"
#include "shared/extras_util.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

// 一、状态

static constexpr uint32_t kIpMagic = 0x49504121u;   // 'IPA!'

static constexpr int32_t kNumFields = 4;            // NUM_FIELDS
static constexpr int32_t kCharsPerField = 3;        // CHARS_PER_FIELD
static constexpr int32_t kMinFieldValue = 0;        // MIN_FIELD_VALUE
static constexpr int32_t kMaxFieldValue = 255;      // MAX_FIELD_VALUE
static constexpr float kLeadRoom = 3.0f;

struct IpField {
    int32_t low = kMinFieldValue;
    int32_t high = kMaxFieldValue;
};

struct IpAddressState {
    uint32_t magic = 0;
    IpField fields[kNumFields];
    alg_widget edits[kNumFields] = {0, 0, 0, 0};
    int32_t tried = 0;              ///< 孩子只尝试建一次
    int32_t focus_field = -1;       ///< 当前焦点在第几格（-1 = 不在本控件上）
    int32_t last4[kNumFields] = {-1, -1, -1, -1};   ///< 上次通知的值
    int32_t notified_ready = 0;     ///< 首次通知前填充 last4，避免误报
    algui_ip_address_change_fn on_change = nullptr;
    void* change_user = nullptr;
};

static IpAddressState* ip_of(alg_widget widget) {
    return static_cast<IpAddressState*>(state_of(widget, kIpMagic));
}

static float ip_pad(alg_widget self) {
    const float v = style_num(self, ALGUI_STYLE_IPADDR_PAD, 0.0f);
    return v > 0.0f ? v : 0.0f;
}

/// 第 n 格的矩形（控件局部）：绘制、命中、摆孩子共用这一处。
static alg_rect ip_field_rect(alg_widget self, int32_t index, float* gap_out = nullptr) {
    const alg_rect b = alg_widget_get_bounds(self);
    const float pad = ip_pad(self);
    const float lead = std::min(kLeadRoom + pad, std::max(0.0f, b.w - pad));
    const float usable = std::max(0.0f, b.w - lead - pad);
    const float gap = std::min(8.0f, usable / (2.0f * (kNumFields - 1)));
    // 为三个分隔点预留宽度后，将剩余空间均分给四个字段。
    const float fw = (usable - gap * (kNumFields - 1)) / kNumFields;
    const float x = lead + static_cast<float>(index) * (fw + gap);
    if (gap_out != nullptr) *gap_out = gap;
    return alg_rect{x, 0.0f, fw, b.h};
}

/// 第 n 个点（0..2）的矩形（控件局部）：落在第 n 格与第 n+1 格之间的空档里。
static alg_rect ip_dot_rect(alg_widget self, int32_t index) {
    float gap = 0.0f;
    const alg_rect field = ip_field_rect(self, index, &gap);
    return alg_rect{field.x + field.w, field.y, gap, field.h};
}

// 三、值与文本的互转

// -1 表示空字段。
static int32_t ip_parse_field(const char* text) {
    if (text == nullptr || text[0] == '\0') return -1;
    int32_t v = 0;
    for (const char* p = text; *p != '\0'; ++p) {
        if (*p < '0' || *p > '9') return -1;      // 非数字（不可能出现，防御）
        v = v * 10 + (*p - '0');
        if (v > 9999) return 9999;
    }
    return v;
}

/// 读第 n 格的原始值（不夹取；空 = -1）。
static int32_t ip_raw_field(IpAddressState& s, int32_t index) {
    if (index < 0 || index >= kNumFields) return -1;
    if (s.edits[index] == 0) return -1;
    return ip_parse_field(alg_widget_get_text(s.edits[index]));
}

// 将值限制在本字段的范围内。
static int32_t ip_clamp_field(const IpField& f, int32_t v) {
    if (v < f.low) return f.low;
    if (v > f.high) return f.high;
    return v;
}

/// 把值写进第 n 格（-1 ⇒ 清空）。
static void ip_write_field(alg_widget self, IpAddressState& s, int32_t index, int32_t value) {
    if (index < 0 || index >= kNumFields || s.edits[index] == 0) return;
    if (value < 0) {
        alg_widget_set_text(s.edits[index], "");
        return;
    }
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%d", ip_clamp_field(s.fields[index], value));
    alg_widget_set_text(s.edits[index], buf);
}

/// 把四个字段的值拷出来（空 = -1）。
static void ip_read_all(IpAddressState& s, int32_t* out4) {
    for (int32_t i = 0; i < kNumFields; ++i) out4[i] = ip_raw_field(s, i);
}

/// 仅在值发生变化时通知。
static void ip_notify_if_changed(alg_widget self, IpAddressState& s) {
    int32_t now[kNumFields];
    ip_read_all(s, now);
    if (s.notified_ready != 0 && std::memcmp(now, s.last4, sizeof(now)) == 0) return;
    std::memcpy(s.last4, now, sizeof(now));
    s.notified_ready = 1;
    if (s.on_change != nullptr) s.on_change(self, now, s.change_user);
}

// 四、焦点：哪一格"拥有"焦点，以及满格自动跳下一格

static void ip_on_field_focus(alg_widget self, alg_widget child, int32_t focused) {
    IpAddressState* s = ip_of(self);
    if (s == nullptr) return;
    int32_t which = -1;
    for (int32_t i = 0; i < kNumFields; ++i) {
        if (s->edits[i] == child) which = i;
    }
    if (which < 0) return;
    if (focused == 0) {
        if (s->focus_field == which) s->focus_field = -1;
        ip_notify_if_changed(self, *s);
        return;
    }
    s->focus_field = which;
    ip_notify_if_changed(self, *s);
}

/// 焦点钩子的 C 桥：alg_widget_on_focus 的签名是 void(widget, focused, user)，
/// 没有"父"参数 ⇒ 把父控件自己当 user 传进来，回调里遍历 edits[] 找是哪一个孩子。
static void ALG_CALL ip_on_focus_bridge(alg_widget child, int32_t focused, void* user);

static void ALG_CALL ip_on_focus_bridge(alg_widget child, int32_t focused, void* user) {
    ip_on_field_focus(alg_widget_from_user(user), child, focused);
}

static alg_rect ip_child_rect(alg_widget self, int32_t index) {
    const alg_rect body = alg_widget_get_bounds(self);
    alg_rect field = ip_field_rect(self, index);
    field.x += body.x;
    field.y += body.y;
    return field;
}

/// 首次绘制或首次使用值接口时建立四个 Edit。
static void ip_ensure_children(alg_widget self, IpAddressState& s) {
    if (s.tried != 0) return;
    s.tried = 1;
    for (int32_t i = 0; i < kNumFields; ++i) {
        const alg_rect r = ip_child_rect(self, i);
        alg_widget e = alg_widget_create_ex(self, ALGUI_CLASS_EDIT_BOX, &r);
        if (e == 0) continue;
        // 每个字段最多容纳三位数字。
        algui_edit_box_set_max_length(e, kCharsPerField);
        // 在子编辑框中限制数字输入。
        alg_widget_set_style_number(e, ALGUI_STYLE_EDIT_DIGITS_ONLY, 1.0f, ALG_STYLE_ANY_STATE);
        alg_widget_on_focus(e, &ip_on_focus_bridge, alg_widget_to_user(self));
        s.edits[i] = e;
    }
    // 建完先把 last4 同步一次（避免"开局就报一次变化"）
    ip_read_all(s, s.last4);
    s.notified_ready = 0;
}

// 五、控件过程

static int32_t ALG_CALL ip_proc(alg_widget self, int32_t event, const alg_widget_event_info* info,
                       void* /*user*/) {
    void* raw = alg_widget_user_data(self);
    if (raw == nullptr) return 0;
    auto* s = static_cast<IpAddressState*>(raw);
    if (event != ALG_WE_INIT && s->magic != kIpMagic) return 0;

    switch (event) {
        case ALG_WE_INIT:
            s->magic = kIpMagic;
            for (int32_t i = 0; i < kNumFields; ++i) {
                s->fields[i].low = kMinFieldValue;
                s->fields[i].high = kMaxFieldValue;
                s->edits[i] = 0;
                s->last4[i] = -1;
            }
            s->tried = 0;
            s->focus_field = -1;
            s->notified_ready = 0;
            s->on_change = nullptr;
            s->change_user = nullptr;
            return 1;

        case ALG_WE_PAINT: {
            alg_canvas* canvas = info->canvas;
            if (canvas == nullptr) return 0;
            // 父控件绘制在子树遍历之前，四格首帧就能绘制。
            ip_ensure_children(self, *s);
            for (int32_t i = 0; i < kNumFields; ++i) {
                if (s->edits[i] == 0) continue;
                const alg_rect r = ip_child_rect(self, i);
                alg_widget_set_bounds(s->edits[i], &r);
            }
            const alg_rect b = alg_widget_get_bounds(self);
            const alg_color dot_c = alg_widget_style_color(self, ALGUI_STYLE_IPADDR_DOT,
                                                           alg_color{90, 96, 106, 255},
                                                           ALG_STYLE_ANY_STATE);
            for (int32_t i = 0; i < kNumFields - 1; ++i) {
                const alg_rect dr = ip_dot_rect(self, i);
                const alg_rect wr{b.x + dr.x, b.y + dr.y, dr.w, dr.h};
                alg_canvas_draw_text(canvas, self, ".", &wr, dot_c, ALG_ALIGN_CENTER,
                                     ALG_VALIGN_MIDDLE);
            }
            return 1;
        }

        case ALG_WE_KEY_DOWN: {
            ip_ensure_children(self, *s);
            if (info->key == ALG_KEY_LEFT || info->key == ALG_KEY_RIGHT) {
                const int32_t step = info->key == ALG_KEY_LEFT ? -1 : 1;
                int32_t cur = s->focus_field;
                if (cur < 0) cur = 0;
                const int32_t next = cur + step;
                if (next >= 0 && next < kNumFields && s->edits[next] != 0) {
                    alg_widget_set_focus(s->edits[next]);
                    s->focus_field = next;
                }
                return 1;                    // 吃掉落键：不要让它落进格内编辑框移动光标
            }
            if (info->key == ALG_KEY_BACKSPACE) {
                // 在字段开头退格时移到上一字段。
                const int32_t cur = s->focus_field;
                if (cur > 0 && s->edits[cur] != 0 &&
                    algui_edit_box_length(s->edits[cur]) == 0) {
                    const int32_t prev = cur - 1;
                    alg_widget_set_focus(s->edits[prev]);
                    s->focus_field = prev;
                    // 退格移到上一格时保留该格内容。
                    return 1;
                }
            }
            return 0;
        }

        case ALG_WE_POINTER_DOWN: {
            ip_ensure_children(self, *s);
            for (int32_t i = 0; i < kNumFields; ++i) {
                const alg_rect r = ip_field_rect(self, i);
                // 指针坐标已相对控件原点。
                if (info->x >= r.x && info->x <= r.x + r.w && info->y >= r.y &&
                    info->y <= r.y + r.h) {
                    if (s->edits[i] != 0) {
                        alg_widget_set_focus(s->edits[i]);
                        s->focus_field = i;
                    }
                    return 1;
                }
            }
            return 0;
        }

        case ALG_WE_CURSOR_QUERY:
            return static_cast<int32_t>(ALG_CURSOR_TEXT);   // 文本光标（它是个文本域）

        default:
            return 0;
    }
}

// 公共接口。

alg_widget ALG_CALL algui_ip_address_create(alg_widget parent, const alg_rect* rect) {
    if (parent == 0 || rect == 0) return 0;
    return alg_widget_create_ex(parent, ALGUI_CLASS_IP_ADDRESS, rect);
}

int32_t ALG_CALL algui_ip_address_get(alg_widget widget, int32_t* out4) {
    IpAddressState* s = ip_of(widget);
    if (s == nullptr || out4 == nullptr) return 0;
    ip_read_all(*s, out4);
    return 1;
}

void ALG_CALL algui_ip_address_set(alg_widget widget, const int32_t* in4) {
    IpAddressState* s = ip_of(widget);
    if (s == nullptr || in4 == nullptr) return;
    ip_ensure_children(widget, *s);
    for (int32_t i = 0; i < kNumFields; ++i) ip_write_field(widget, *s, i, in4[i]);
    ip_notify_if_changed(widget, *s);
}

int32_t ALG_CALL algui_ip_address_is_blank(alg_widget widget) {
    IpAddressState* s = ip_of(widget);
    if (s == nullptr) return 1;
    for (int32_t i = 0; i < kNumFields; ++i) {
        if (ip_raw_field(*s, i) < 0) return 1;      // 任一项为空即返回真
    }
    return 0;
}

void ALG_CALL algui_ip_address_clear(alg_widget widget) {
    IpAddressState* s = ip_of(widget);
    if (s == nullptr) return;
    ip_ensure_children(widget, *s);
    for (int32_t i = 0; i < kNumFields; ++i) ip_write_field(widget, *s, i, -1);
    ip_notify_if_changed(widget, *s);
}

int32_t ALG_CALL algui_ip_address_field(alg_widget widget, int32_t index) {
    IpAddressState* s = ip_of(widget);
    if (s == nullptr || index < 0 || index >= kNumFields) return -1;
    return ip_raw_field(*s, index);
}

void ALG_CALL algui_ip_address_set_field(alg_widget widget, int32_t index, int32_t value) {
    IpAddressState* s = ip_of(widget);
    if (s == nullptr || index < 0 || index >= kNumFields) return;
    ip_ensure_children(widget, *s);
    ip_write_field(widget, *s, index, value);
    ip_notify_if_changed(widget, *s);
}

void ALG_CALL algui_ip_address_set_field_range(alg_widget widget, int32_t index, int32_t low,
                                               int32_t high) {
    IpAddressState* s = ip_of(widget);
    if (s == nullptr || index < 0 || index >= kNumFields) return;
    s->fields[index].low = low;
    s->fields[index].high = high;
    const int32_t cur = ip_raw_field(*s, index);
    if (cur >= 0) ip_write_field(widget, *s, index, cur);
    ip_notify_if_changed(widget, *s);
}

int32_t ALG_CALL algui_ip_address_field_low(alg_widget widget, int32_t index) {
    IpAddressState* s = ip_of(widget);
    if (s == nullptr || index < 0 || index >= kNumFields) return 0;
    return s->fields[index].low;
}

int32_t ALG_CALL algui_ip_address_field_high(alg_widget widget, int32_t index) {
    IpAddressState* s = ip_of(widget);
    if (s == nullptr || index < 0 || index >= kNumFields) return 0;
    return s->fields[index].high;
}

int32_t ALG_CALL algui_ip_address_set_focus_field(alg_widget widget, int32_t index) {
    IpAddressState* s = ip_of(widget);
    if (s == nullptr || index < 0 || index >= kNumFields) return 0;
    ip_ensure_children(widget, *s);
    // 空字段不参与数值范围校正。
    if (ip_raw_field(*s, index) < 0) return 0;
    if (s->edits[index] == 0) return 0;
    alg_widget_set_focus(s->edits[index]);
    return 1;
}

int32_t ALG_CALL algui_ip_address_focus_field(alg_widget widget) {
    IpAddressState* s = ip_of(widget);
    return s == nullptr ? -1 : s->focus_field;
}

alg_widget ALG_CALL algui_ip_address_field_widget(alg_widget widget, int32_t index) {
    IpAddressState* s = ip_of(widget);
    if (s == 0 || index < 0 || index >= kNumFields) return 0;
    return s->edits[index];
}

int32_t ALG_CALL algui_ip_address_field_rect(alg_widget widget, int32_t index,
                                             alg_rect* out_rect) {
    IpAddressState* s = ip_of(widget);
    if (s == nullptr || out_rect == nullptr || index < 0 || index >= kNumFields) return 0;
    *out_rect = ip_field_rect(widget, index);
    return 1;
}

int32_t ALG_CALL algui_ip_address_dot_rect(alg_widget widget, int32_t index, alg_rect* out_rect) {
    IpAddressState* s = ip_of(widget);
    if (s == nullptr || out_rect == nullptr || index < 0 || index >= kNumFields - 1) return 0;
    *out_rect = ip_dot_rect(widget, index);
    return 1;
}

void ALG_CALL algui_ip_address_on_change(alg_widget widget, algui_ip_address_change_fn fn,
                                         void* user) {
    IpAddressState* s = ip_of(widget);
    if (s == nullptr) return;
    s->on_change = fn;
    s->change_user = user;
}

int32_t algui_ip_address_ctl_register_self(alg_engine engine) {
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = ALGUI_CLASS_IP_ADDRESS;
    cls.user_data_size = static_cast<uint32_t>(sizeof(IpAddressState));
    // 可交互（点哪格给哪格焦点）+ 可聚焦（←/→ 切格要靠它）
    cls.flags = ALG_WCF_INTERACTIVE | ALG_WCF_FOCUSABLE;
    cls.cursor = ALG_CURSOR_ARROW;   // 默认箭头；正文处由 CURSOR_QUERY 回文本光标
    cls.proc = &ip_proc;
    cls.user = nullptr;
    return alg_widget_class_register(engine, &cls) ? 1 : 0;
}
