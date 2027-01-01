#include "access.h"
#include "core/image.h"
#include "core/style_names.h"
#include "core/widget.h"
#include "core/window.h"
#include <cstdio>
#include <string>
#include <string_view>

using namespace algui::abi;

// 命名样式属性的值变化时，由内核请求重绘。

namespace {

/// 状态下标校验：-1（任意）或 0..ALG_STATE_COUNT-1 都接受，其余当作"任意"
int32_t style_state(int32_t state) noexcept {
    return (state >= 0 && state < ALG_STATE_COUNT) ? state : ALG_STYLE_ANY_STATE;
}

void style_write_changed(alg::Widget* w, bool changed, std::string_view key = {}) {
    if (changed) {
        if (w->window()) w->window()->title_style_changed(w, key);
        w->invalidate();
    }
}

} // namespace

extern "C" {

void ALG_CALL alg_widget_set_style_number(alg_widget widget, const char* name_utf8, float value,
                                          int32_t state) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr || name_utf8 == nullptr) return;
    style_write_changed(w, w->style_values().set_number(name_utf8, value, style_state(state)), name_utf8);
}

void ALG_CALL alg_widget_set_style_color(alg_widget widget, const char* name_utf8,
                                         alg_color color, int32_t state) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr || name_utf8 == nullptr) return;
    style_write_changed(w, w->style_values().set_color(name_utf8, to_color(color),
                                                      style_state(state)), name_utf8);
}

void ALG_CALL alg_widget_set_style_string(alg_widget widget, const char* name_utf8,
                                          const char* value_utf8, int32_t state) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr || name_utf8 == nullptr) return;
    style_write_changed(w, w->style_values().set_string(name_utf8,
                                                       value_utf8 != nullptr ? value_utf8 : "",
                                                       style_state(state)));
}

void ALG_CALL alg_widget_set_style_color_all(alg_widget widget, const char* name_utf8,
                                             alg_color color) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr || name_utf8 == nullptr) return;
    style_write_changed(w, w->style_values().set_color_all(name_utf8, to_color(color)), name_utf8);
}

float ALG_CALL alg_widget_style_number(alg_widget widget, const char* name_utf8,
                                       float fallback, int32_t state) {
    const auto* w = reinterpret_cast<const alg::Widget*>(
        alg::widget_handles().get(static_cast<alg::Handle>(widget), alg::HandleTag::Widget));
    if (w == nullptr || name_utf8 == nullptr) return fallback;
    return w->style_values().number(name_utf8, fallback, style_state(state));
}

alg_color ALG_CALL alg_widget_style_color(alg_widget widget, const char* name_utf8,
                                          alg_color fallback, int32_t state) {
    const auto* w = reinterpret_cast<const alg::Widget*>(
        alg::widget_handles().get(static_cast<alg::Handle>(widget), alg::HandleTag::Widget));
    if (w == nullptr || name_utf8 == nullptr) return fallback;
    const alg::Color c = w->style_values().color(name_utf8, to_color(fallback), style_state(state));
    return alg_color{c.r, c.g, c.b, c.a};
}

const char* ALG_CALL alg_widget_style_string(alg_widget widget, const char* name_utf8,
                                             const char* fallback_utf8, int32_t state) {
    const auto* w = reinterpret_cast<const alg::Widget*>(
        alg::widget_handles().get(static_cast<alg::Handle>(widget), alg::HandleTag::Widget));
    const char* fallback = fallback_utf8 != nullptr ? fallback_utf8 : "";
    if (w == nullptr || name_utf8 == nullptr) return fallback;
    const std::string_view view =
        w->style_values().string(name_utf8, fallback, style_state(state));
    // 视图指向内核里的 std::string，生命周期与"下次改该属性"绑定，调用方不需要释放
    return view.data() == nullptr ? fallback : view.data();
}

void ALG_CALL alg_widget_set_style_image(alg_widget widget, const char* name_utf8,
                                         alg_image image, int32_t state) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr || name_utf8 == nullptr) return;
    // 图像句柄先过句柄表：类型不对/已销毁就当"清空"，绝不把无效句柄存进样式值
    alg::ImageResource* res = image != 0 ? as_image(image) : 0;
    const alg::Handle handle = res != nullptr ? res->handle() : alg::kInvalidHandle;
    style_write_changed(w, w->style_values().set_image(name_utf8, handle, style_state(state)));
}

alg_image ALG_CALL alg_widget_style_image(alg_widget widget, const char* name_utf8,
                                           alg_image fallback, int32_t state) {
    const auto* w = reinterpret_cast<const alg::Widget*>(
        alg::widget_handles().get(static_cast<alg::Handle>(widget), alg::HandleTag::Widget));
    if (w == nullptr || name_utf8 == nullptr) return fallback;
    const alg::Handle handle =
        w->style_values().image(name_utf8, alg::kInvalidHandle, style_state(state));
    if (handle == alg::kInvalidHandle) return fallback;
    // 句柄可能因为图像被销毁而失效 → 查表确认；查不到就给 fallback（这正是存句柄的意义）
    auto* res = reinterpret_cast<alg::ImageResource*>(
        alg::image_handles().get(handle, alg::HandleTag::Image));
    return res != nullptr ? image_handle(res) : fallback;
}

int ALG_CALL alg_widget_style_has(alg_widget widget, const char* name_utf8, int32_t state) {
    const auto* w = reinterpret_cast<const alg::Widget*>(
        alg::widget_handles().get(static_cast<alg::Handle>(widget), alg::HandleTag::Widget));
    if (w == nullptr || name_utf8 == nullptr) return 0;
    return w->style_values().has(name_utf8, style_state(state)) ? 1 : 0;
}

void ALG_CALL alg_widget_reset_style(alg_widget widget, const char* name_utf8) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr || name_utf8 == nullptr) return;
    style_write_changed(w, w->style_values().reset(name_utf8));
}

void ALG_CALL alg_widget_clear_style(alg_widget widget) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr) return;
    style_write_changed(w, w->style_values().clear());
}

uint32_t ALG_CALL alg_widget_style_revision(alg_widget widget) {
    const auto* w = reinterpret_cast<const alg::Widget*>(
        alg::widget_handles().get(static_cast<alg::Handle>(widget), alg::HandleTag::Widget));
    return w == nullptr ? 0u : w->style_values().revision();
}
} // extern "C"

namespace {
std::string format_border_gradient_expr(const char* kind_fn, const alg_color* colors,
                                        int32_t n_stops, float angle_deg) {
    std::string out = kind_fn;
    out += "(";
    char abuf[32];
    std::snprintf(abuf, sizeof(abuf), "%.2fdeg", static_cast<double>(angle_deg));
    out += abuf;
    for (int32_t i = 0; i < n_stops; ++i) {
        char cbuf[24];
        std::snprintf(cbuf, sizeof(cbuf), ", #%02X%02X%02X%02X",
                      colors[i].r, colors[i].g, colors[i].b, colors[i].a);
        out += cbuf;
    }
    out += ")";
    return out;
}
} // namespace

extern "C" {

void ALG_CALL alg_widget_set_border_gradient(alg_widget widget, const alg_color* colors,
                                             int32_t n_stops, float angle_deg, int32_t state) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr || colors == nullptr || n_stops < 2) return;
    const std::string expr = format_border_gradient_expr("linear", colors, n_stops, angle_deg);
    style_write_changed(w, w->style_values().set_string(alg::style_names::kBorderGradient, expr,
                                                        style_state(state)));
}

void ALG_CALL alg_widget_set_border_sweep(alg_widget widget, const alg_color* colors,
                                          int32_t n_stops, float start_angle_deg,
                                          float spin_deg_per_sec, float glow_sigma, int32_t state) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr || colors == nullptr || n_stops < 2) return;
    const int32_t st = style_state(state);
    const std::string expr = format_border_gradient_expr("sweep", colors, n_stops, start_angle_deg);
    bool changed = false;
    changed |= w->style_values().set_string(alg::style_names::kBorderGradient, expr, st);
    changed |= w->style_values().set_number(alg::style_names::kBorderSpin, spin_deg_per_sec, st);
    changed |= w->style_values().set_number(alg::style_names::kBorderGlow, glow_sigma, st);
    style_write_changed(w, changed);
    if (spin_deg_per_sec != 0.0f) w->request_frame(16.0f);
}

void ALG_CALL alg_widget_clear_border_effect(alg_widget widget) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr) return;
    bool changed = false;
    changed |= w->style_values().reset(alg::style_names::kBorderGradient);
    changed |= w->style_values().reset(alg::style_names::kBorderGlow);
    changed |= w->style_values().reset(alg::style_names::kBorderSpin);
    style_write_changed(w, changed);
}
} // extern "C"

namespace {
alg::Widget::FrameAnimMode to_frame_anim_mode(alg_frame_anim_mode mode) noexcept {
    switch (mode) {
        case ALG_FRAME_ANIM_ONCE:           return alg::Widget::FrameAnimMode::Once;
        case ALG_FRAME_ANIM_HOVER_PINGPONG: return alg::Widget::FrameAnimMode::HoverPingPong;
        case ALG_FRAME_ANIM_LOOP:
        default:                            return alg::Widget::FrameAnimMode::Loop;
    }
}
} // namespace

extern "C" {

int32_t ALG_CALL alg_widget_add_anim_frame(alg_widget widget, alg_image image, float duration_ms) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr) return 0;
    alg::ImageResource* res = image != 0 ? as_image(image) : 0;
    if (res == nullptr) return 0;
    return w->add_anim_frame(res->handle(), duration_ms);
}

void ALG_CALL alg_widget_set_sprite_anim(alg_widget widget, alg_image sheet, int32_t frame_count,
                                         float fps, alg_frame_anim_mode mode) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr || frame_count < 2) return;
    alg::ImageResource* res = sheet != 0 ? as_image(sheet) : 0;
    if (res == nullptr) return;
    w->set_sprite_anim(res->handle(), frame_count, fps, to_frame_anim_mode(mode));
}

void ALG_CALL alg_widget_set_anim_mode(alg_widget widget, alg_frame_anim_mode mode, int32_t playing) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr) return;
    w->set_anim_mode(to_frame_anim_mode(mode), playing != 0);
}

void ALG_CALL alg_widget_clear_anim_frames(alg_widget widget) {
    alg::Widget* w = as_widget(widget);
    if (w == nullptr) return;
    w->clear_anim_frames();
}

int32_t ALG_CALL alg_widget_anim_frame_index(alg_widget widget) {
    const auto* w = reinterpret_cast<const alg::Widget*>(
        alg::widget_handles().get(static_cast<alg::Handle>(widget), alg::HandleTag::Widget));
    return w == nullptr ? -1 : w->anim_frame_index();
}

} // extern "C"
