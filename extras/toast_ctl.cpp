#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "extras_components.h"
#include "shared/extras_draw.h"
#include "shared/extras_util.h"
#include "shared/utf8.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr alg_color kToastBg      {23, 26, 33, 240};
constexpr alg_color kToastFg      {255, 255, 255, 255};

// 浮动提示（toast）
struct ToastState {
    uint32_t magic;
    float    elapsed;      ///< 已经活了多久（ms）
    int32_t  closing;      ///< 已经进入"淡出"
    int32_t  closed;       ///< 已经销毁（销毁后句柄失效，这里只是防重入）
    int32_t  kind;         ///< 0=信息 1=成功 2=警告 3=错误
    alg_spring slide_x;    ///< 弹性水平滑入/退场位移
    alg_spring alpha;      ///< 透明度过渡
    algui_toast_close_fn on_close;
    void*    close_user;
};

constexpr uint32_t kToastMagic = 0x54535421u;   // 'TST!'

void toast_invalidate_shadow(alg_widget self) {
    alg_widget parent = alg_widget_parent(self);
    if (parent != 0) {
        const alg_rect b = alg_widget_get_bounds(self);
        const alg_rect exp{b.x - 16.0f, b.y - 12.0f, b.w + 56.0f, b.h + 32.0f};
        alg_widget_invalidate_rect(parent, &exp);
    } else {
        alg_widget_invalidate(self);
    }
}

void toast_begin(alg_widget self, ToastState* state) {
    state->closing = 1;
    state->elapsed = 0.0f;
    alg_spring_set_target(&state->slide_x, 18.0f);
    alg_spring_set_target(&state->alpha, 0.0f);
    alg_widget_request_frame(self, 16.0f);
    if (state->on_close != nullptr) state->on_close(self, state->close_user);
}

int32_t ALG_CALL toast_proc(alg_widget self, int32_t event,
                            const alg_widget_event_info* info, void* /*user*/) {
    auto* state = static_cast<ToastState*>(alg_widget_user_data(self));
    if (state == nullptr) return 0;
    switch (event) {
        case ALG_WE_INIT:
            state->magic = kToastMagic;
            state->elapsed = 0.0f;
            state->closing = 0;
            state->closed = 0;
            state->kind = 0;
            alg_spring_init(&state->slide_x, 20.0f, 0.22f, 0.86f);
            alg_spring_set_target(&state->slide_x, 0.0f);
            alg_spring_init(&state->alpha, 0.15f, 0.16f, 1.0f);
            alg_spring_set_target(&state->alpha, 1.0f);
            state->on_close = nullptr;
            state->close_user = nullptr;
            return 1;

        case ALG_WE_TICK: {
            if (state->closed) return 0;
            const float raw_dt = (info != nullptr && info->delta > 0.0f) ? info->delta : 16.0f;
            const float spring_dt = clamp_float(raw_dt, 1.0f, 100.0f);
            state->elapsed += raw_dt;
            const bool slide_was_active = alg_spring_is_active(&state->slide_x) != 0;
            const bool alpha_was_active = alg_spring_is_active(&state->alpha) != 0;
            const bool slide_still = slide_was_active && (alg_spring_step(&state->slide_x, spring_dt) != 0);
            const bool alpha_still = alpha_was_active && (alg_spring_step(&state->alpha, spring_dt) != 0);
            const bool springs_moved = slide_was_active || alpha_was_active;
            const float hold = style_num(self, ALGUI_STYLE_TOAST_DURATION, 2600.0f);
            const float anim = style_num(self, ALGUI_STYLE_TOAST_ANIM, 200.0f);
            bool started_closing = false;
            if (!state->closing && state->elapsed >= hold) {
                toast_begin(self, state);
                started_closing = true;
            }
            if (state->closing && state->elapsed >= (anim > 0.0f ? anim : 1.0f)) {
                toast_invalidate_shadow(self);
                state->closed = 1;
                alg_widget_destroy(self);        // 到点了自己销毁：调用方不用记着一堆提示控件
                return 0;
            }
            if (state->closing) {
                toast_invalidate_shadow(self);
                return 1;
            }
            if (springs_moved || started_closing) {
                toast_invalidate_shadow(self);
            }
            if (slide_still || alpha_still) {
                return 1;
            }
            // 入场弹簧已收敛：仅在到达停留时长时唤醒进入退场，静止停留期间零重绘。
            const float rem_ms = hold - state->elapsed;
            if (rem_ms > 0.0f) {
                alg_widget_request_frame(self, rem_ms);
            }
            return 0;
        }

        case ALG_WE_POINTER_DOWN:
            if (!state->closing) toast_begin(self, state);   // 点一下就提前收走
            return 1;

        case ALG_WE_PAINT: {
            alg_canvas* canvas = info->canvas;
            if (canvas == nullptr) return 0;
            const alg_rect body = alg_widget_get_bounds(self);
            const float anim = style_num(self, ALGUI_STYLE_TOAST_ANIM, 200.0f);
            float t = clamp_float(state->alpha.value, 0.0f, 1.0f);
            if (state->closing && anim > 0.0f) {
                const float rem = 1.0f - clamp_float(state->elapsed / anim, 0.0f, 1.0f);
                if (rem < t) t = rem;
            }
            const float slide = state->slide_x.value;
            const alg_rect box{body.x + slide, body.y, body.w, body.h};
            const alg_color bg = alg_widget_style_color(self, ALG_STYLE_BACKGROUND, kToastBg,
                                                        ALG_STYLE_ANY_STATE);
            const alg_color fg = alg_widget_style_color(self, ALG_STYLE_TEXT_COLOR, kToastFg,
                                                        ALG_STYLE_ANY_STATE);
            const alg_color bd_base = alg_widget_style_color(self, ALG_STYLE_BORDER_COLOR,
                                                             alg_color{255, 255, 255, 34},
                                                             ALG_STYLE_ANY_STATE);
            const float radius = style_num(self, ALG_STYLE_BORDER_RADIUS, 10.0f);

            // 投影随悬浮提示同步淡出。
            const uint8_t sh_a = static_cast<uint8_t>(clamp_float(84.0f * t, 0.0f, 255.0f));
            if (sh_a > 2u) {
                alg_canvas_draw_round_rect_shadow(canvas, &box, radius, 0.0f, 4.0f, 12.0f, 0.0f,
                                                  alg_color{0, 0, 0, sh_a});
            }

            alg_color fill = bg;
            fill.a = static_cast<uint8_t>(clamp_float(static_cast<float>(bg.a) * t, 0.0f, 255.0f));
            alg_color border = bd_base;
            border.a = static_cast<uint8_t>(clamp_float(static_cast<float>(bd_base.a) * t, 0.0f, 255.0f));
            alg_color text = fg;
            text.a = static_cast<uint8_t>(clamp_float(static_cast<float>(fg.a) * t, 0.0f, 255.0f));

            alg_canvas_fill_round_rect(canvas, &box, radius, fill);
            if (border.a > 0u) {
                alg_canvas_stroke_round_rect(canvas, &box, radius, border, 1.0f);
            }

            // 左侧 3px 语义强调竖条（中性底用鲜明语义色，彩色底用克制半透白）
            const int32_t rg_diff = bg.r > bg.g ? static_cast<int32_t>(bg.r - bg.g) : static_cast<int32_t>(bg.g - bg.r);
            const int32_t gb_diff = bg.g > bg.b ? static_cast<int32_t>(bg.g - bg.b) : static_cast<int32_t>(bg.b - bg.g);
            const bool neutral_bg = (rg_diff < 24 && gb_diff < 24);
            static const alg_color kSemanticAccents[4] = {
                {129, 140, 248, 255},  // 0: 信息紫蓝
                {34, 197, 94, 255},    // 1: 成功绿
                {245, 158, 11, 255},   // 2: 警告琥珀
                {239, 68, 68, 255},    // 3: 错误红
            };
            const int32_t k = (state->kind >= 0 && state->kind < 4) ? state->kind : 0;
            alg_color bar_col = neutral_bg ? kSemanticAccents[k] : alg_color{255, 255, 255, 195};
            bar_col.a = static_cast<uint8_t>(clamp_float(static_cast<float>(bar_col.a) * t, 0.0f, 255.0f));
            const alg_rect bar{box.x + 5.0f, box.y + 7.0f, 3.0f, std::max(8.0f, box.h - 14.0f)};
            alg_canvas_fill_round_rect(canvas, &bar, 1.5f, bar_col);

            const char* message = alg_widget_get_text(self);
            if (message != nullptr && message[0] != '\0') {
                const alg_rect inner{box.x + 15.0f, box.y, std::max(0.0f, box.w - 26.0f), box.h};
                alg_canvas_draw_text(canvas, self, message, &inner, text, ALG_ALIGN_LEFT,
                                     ALG_VALIGN_MIDDLE);
            }
            return 1;
        }

        default:
            return 0;
    }
}

} // namespace

// 浮动提示：弹一条 + 往上叠
alg_widget ALG_CALL algui_toast_show(alg_widget parent, const char* text_utf8, int32_t kind) {
    if (parent == 0 || text_utf8 == 0) return 0;
    const alg_rect body = alg_widget_get_bounds(parent);
    const float w = 280.0f;
    const float h = 44.0f;
    const float margin = 20.0f;
    const float gap = 8.0f;

    // 往上叠：已有的提示（同父、同类）都往上顶一格。
    int32_t stacked = 0;
    const int32_t count = alg_widget_child_count(parent);
    for (int32_t i = 0; i < count; ++i) {
        alg_widget child = alg_widget_child_at(parent, i);
        if (state_of(child, kToastMagic) == nullptr) continue;
        toast_invalidate_shadow(child);
        alg_rect r = alg_widget_get_bounds(child);
        r.y -= (h + gap);
        alg_widget_set_bounds(child, &r);
        toast_invalidate_shadow(child);
        ++stacked;
    }

    const alg_rect rect{body.x + body.w - w - margin, body.y + body.h - h - margin, w, h};
    alg_widget toast = alg_widget_create_ex(parent, ALGUI_CLASS_TOAST, &rect);
    if (toast == 0) return 0;
    alg_widget_set_text(toast, text_utf8);
    // kind 只影响底色：0=深色 1=绿 2=橙 3=红
    static const alg_color kinds[4] = {{23, 26, 33, 240},
                                       {22, 163, 74, 240},
                                       {217, 119, 6, 240},
                                       {220, 38, 38, 240}};
    const int32_t k = (kind >= 0 && kind < 4) ? kind : 0;
    if (auto* st = static_cast<ToastState*>(state_of(toast, kToastMagic))) {
        st->kind = k;
    }
    alg_widget_set_style_color_all(toast, ALG_STYLE_BACKGROUND, kinds[k]);
    alg_widget_set_style_color_all(toast, ALG_STYLE_TEXT_COLOR, kToastFg);
    alg_widget_set_style_number(toast, ALG_STYLE_BORDER_RADIUS, 10.0f, ALG_STYLE_ANY_STATE);
    alg_widget_request_frame(toast, 16.0f);
    (void)stacked;
    return toast;
}

void ALG_CALL algui_toast_dismiss(alg_widget widget) {
    auto* state = static_cast<ToastState*>(state_of(widget, kToastMagic));
    if (state == nullptr || state->closing || state->closed) return;
    toast_begin(widget, state);
}

void ALG_CALL algui_toast_on_close(alg_widget widget, algui_toast_close_fn fn, void* user) {
    auto* state = static_cast<ToastState*>(state_of(widget, kToastMagic));
    if (state == nullptr) return;
    state->on_close = fn;
    state->close_user = user;
}

int32_t ALG_CALL algui_toast_count(alg_widget parent) {
    if (parent == 0) return 0;
    int32_t live = 0;
    const int32_t count = alg_widget_child_count(parent);
    for (int32_t i = 0; i < count; ++i) {
        alg_widget child = alg_widget_child_at(parent, i);
        if (state_of(child, kToastMagic) != nullptr) ++live;
    }
    return live;
}

int32_t algui_toast_ctl_register_self(alg_engine engine) {
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = ALGUI_CLASS_TOAST;
    cls.user_data_size = static_cast<uint32_t>(sizeof(ToastState));
    cls.flags = ALG_WCF_INTERACTIVE;
    cls.cursor = ALG_CURSOR_HAND;
    cls.proc = &toast_proc;
    cls.user = nullptr;
    return alg_widget_class_register(engine, &cls) ? 1 : 0;
}
