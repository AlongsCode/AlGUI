// 编辑框的事件分发、公共 C ABI 接口与控件类注册。
#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "edit_box_internal.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>
#include <string>
#include <string_view>

namespace {

using namespace algui::edit_box;

int32_t ALG_CALL edit_box_proc(alg_widget self, int32_t event,
                               const alg_widget_event_info* info, void* /*user*/) {
    auto* state = static_cast<EditBoxState*>(alg_widget_user_data(self));
    if (state == nullptr) return 0;

    if (info != nullptr && event != ALG_WE_INIT && event != ALG_WE_DESTROY &&
        state->magic == kEditMagic) {
        if (style_flag(self, ALGUI_STYLE_MULTILINE) != 0) {
            if (event == ALG_WE_PAN_BEGIN || event == ALG_WE_PAN_UPDATE || event == ALG_WE_PAN_END) {
                edit_layout(self, state, widget_text_view(self));
            }
            edit_bar_sync(self, state, edit_inner_rect(self));
            state->motion.observe(self, state->vp, event, *info);
        } else if (event == ALG_WE_PAN_BEGIN || event == ALG_WE_PAN_CANCEL || event == ALG_WE_PAN_END) {
            state->motion.cancel();
        }
    }

    switch (event) {
        case ALG_WE_INIT:
            // 在内核清零的裸内存上 placement new，由 ALG_WE_DESTROY 显式析构。
            // 注意 INIT 里不读 widget_text(self)，text_seen_init 保持 false，待首次编辑同步。
            new (state) EditBoxState{};
            state->magic = kEditMagic;
            state->preedit[0] = '\0';
            alg_spring_init(&state->focus_spring, 0.0f, 0.18f, 0.95f);
            alg_spring_init(&state->clear_spring, 0.0f, 0.22f, 0.78f);
            alg_spring_init(&state->shake_spring, 0.0f, 0.20f, 0.28f);
            alg_spring_init(&state->shake_flash, 0.0f, 0.32f, 0.95f);
            // 光标形状：编辑框里是文本光标（I 型），不是手型
            alg_widget_set_cursor(self, ALG_CURSOR_TEXT);
            return 1;

        case ALG_WE_DESTROY:
            if (state->magic == kEditMagic) {
                state->magic = 0;
                state->~EditBoxState();
            }
            return 1;

        case ALG_WE_FOCUS_IN:
            state->focused = 1;
            state->caret_phase_ms = 0.0f;        // 一聚焦就先把光标点亮
            state->caret_on = 1;
            if (edit_is_search_mode(self)) {
                alg_spring_set_target(&state->focus_spring, 1.0f);
                alg_widget_request_frame(self, 16.0f);
                edit_invalidate_halo(self, 4.0f, 4.0f);
            } else {
                alg_spring_snap(&state->focus_spring, 1.0f);
                alg_widget_invalidate(self);
            }
            {
                const int32_t half = edit_blink_ms(self);
                if (half > 0) {
                    alg_widget_request_frame(self, std::clamp(static_cast<float>(half), 16.0f, 80.0f));
                }
            }
            return 1;

        case ALG_WE_FOCUS_OUT:
            state->focused = 0;
            state->caret_on = 1;                 // 下次聚焦时从亮开始
            state->dragging = 0;                 // 拖着的时候被拿走焦点：结束拖动态
            state->clear_pressed = 0;
            if (edit_is_search_mode(self)) {
                alg_spring_set_target(&state->focus_spring, 0.0f);
                alg_widget_request_frame(self, 16.0f);
                edit_invalidate_halo(self, 4.0f, 4.0f);
            } else {
                alg_spring_snap(&state->focus_spring, 0.0f);
                alg_widget_invalidate(self);
            }
            // 失焦时结束组字。
            if (state->preedit_active) {
                edit_clear_preedit(self, state);
                if (alg_window win = alg_widget_window(self)) alg_window_ime_notify(win, 0);
            }
            return 1;                            // 下次 tick 返回 0，停止帧时钟。

        case ALG_WE_CURSOR_QUERY:
            if (info != nullptr && edit_hit_clear_button(self, info->x, info->y)) {
                return ALG_CURSOR_HAND;
            }
            if (info != nullptr && style_flag(self, ALGUI_STYLE_MULTILINE) != 0) {
                const alg_rect inner = edit_inner_rect(self);
                edit_bar_sync(self, state, inner);
                if (state->vp.needs_v() &&
                    state->vp.hit_bar(true, inner, info->x, info->y) != algui::extras::kVpHitNone) {
                    return ALG_CURSOR_HAND;
                }
            }
            return 0;

        case ALG_WE_POINTER_LEAVE:
            if (state->clear_hovered != 0 || state->clear_pressed != 0) {
                state->clear_hovered = 0;
                state->clear_pressed = 0;
                alg_widget_invalidate(self);
            }
            if (state->vp.set_hot(false)) {
                alg_widget_request_frame(self, 8.0f);
                alg_widget_invalidate(self);
            }
            return 0;

        case ALG_WE_KEY_DOWN:
            if (state->preedit_active == 0 && state->key_code_filter &&
                state->key_code_filter(self, info->key, info->key_code,
                                       info->shift, info->ctrl, info->alt,
                                       state->key_code_filter_user)) {
                return 1;
            }
            return edit_key(self, state, info);

        case ALG_WE_TEXT_INPUT:
            if (state->text_filter &&
                state->text_filter(self, info->text_utf8 ? info->text_utf8 : "",
                                   info->shift, info->ctrl, info->alt, state->text_filter_user)) {
                return 1;
            }
            // 先判断是不是 Ctrl 组合键（Ctrl+A/C/X/V 没有对应的 alg_key，
            // 平台层是当控制字符送进来的）；不是控制字符才当普通插入。
            if (edit_control_char(self, state, info)) return 1;
            // 过滤 Ctrl 组合键附带的字符，保留 AltGr 输入。
            if (info->ctrl != 0 && info->alt == 0) return 0;
            return edit_insert(self, state, info->text_utf8);

        // 输入法组字事件。
        case ALG_WE_IME_START:
            // 插入符位置由 ALG_WE_CARET_RECT 提供。
            return 1;

        case ALG_WE_IME_COMPOSITION:
            edit_set_preedit(self, state, info->text_utf8, info->caret, info->ime_flags);
            return 1;

        case ALG_WE_IME_CANCEL:
            edit_clear_preedit(self, state);
            return 1;

        case ALG_WE_CARET_RECT: {
            // 问插入符在哪：填控件局部矩形（x/y = 左上角，h = 行高）。
            // 返回非 0 表示已填充；结构指针为空或不是编辑框则返回 0。
            if (info->rect == nullptr) return 0;
            alg_rect r{};
            if (algui_edit_box_caret_rect(self, &r) != 1) return 0;
            info->rect->x = r.x;
            info->rect->y = r.y;
            info->rect->w = r.w;
            info->rect->h = r.h;
            return 1;
        }

        case ALG_WE_PAN_UPDATE: {
            if (info == nullptr || style_flag(self, ALGUI_STYLE_MULTILINE) == 0) return 0;
            edit_layout(self, state, widget_text_view(self));
            edit_bar_sync(self, state, edit_inner_rect(self));
            if (state->vp.max_y() <= 0.0f) return 0;
            const float prev_y = state->vp.y;
            const bool consumed = state->motion.update(self, state->vp, *info);
            if (state->vp.y != prev_y) {
                edit_pan_to_scroll(self, state);
            }
            return consumed ? 1 : 0;
        }

        case ALG_WE_WHEEL: {
            if (style_flag(self, ALGUI_STYLE_MULTILINE) == 0) return 0;
            edit_layout(self, state, widget_text_view(self));
            const alg_rect inner = edit_inner_rect(self);
            const float lh = edit_line_height(self);
            const int32_t rows = lh > 0.0f ? static_cast<int32_t>(inner.h / lh) : 1;
            const int32_t max_line = state->line_count - rows;
            if (max_line <= 0) return 0;                       // 内容没超过视口：没得滚
            const float want =
                state->scroll_y - algui::extras::wheel_delta(info->delta, info->alt, info->ctrl);
            float clamped = want < 0.0f ? 0.0f : want;
            if (clamped > static_cast<float>(max_line)) clamped = static_cast<float>(max_line);
            if (clamped == state->scroll_y) return 0;           // 已在两端：交给父级
            state->scroll_y = clamped;
            // AUTO 模式（scrollbar-mode: auto）下：滚一下就唤醒滚动条
            state->vp.poke();
            alg_widget_invalidate(self);
            return 1;
        }

        case ALG_WE_POINTER_DOWN: {
            // 搜索模式右侧圆形 × 清除按钮优先命中：清空文本、触发变更回调、保持焦点
            if (info != nullptr && edit_hit_clear_button(self, info->x, info->y)) {
                state->clear_pressed = 1;
                state->clear_hovered = 0;
                state->dragging = 0;
                const std::string prev = widget_text(self);
                if (!prev.empty()) {
                    edit_undo_record(self, state, 0, prev, std::string_view{});
                    alg_widget_set_text(self, "");
                    state->caret_bytes = 0;
                    state->anchor_bytes = 0;
                    state->scroll_x = 0.0f;
                    state->scroll_y = 0.0f;
                    state->goal_x = -1.0f;
                    state->goal_caret = -1;
                    state->caret_affinity = 0;
                    ++state->edits;
                    alg_widget_set_focus(self);
                    edit_complete_change(self, state, true);
                    if (state->caret_change) state->caret_change(self, state->caret_change_user);
                }
                alg_spring_set_target(&state->clear_spring, 0.0f);
                alg_widget_request_frame(self, 16.0f);
                alg_widget_invalidate(self);
                return 1;
            }
            // 按下时定位插入符，按住 Shift 时保留原锚点。
            state->dragging = 1;
            state->goal_x = -1.0f;               // 鼠标挪光标不是上下键行程：目标列作废
            state->goal_caret = -1;
            // 点击折行边界时让光标留在指针所在行。
            state->caret_affinity = 1;
            const auto text = widget_text_view(self);
            // 密码模式按掩码宽度命中，再换算为原文偏移。
            const auto& widths = edit_layout(self, state, text);
            // 点击滚动条时保持文本选区。
            if (edit_bar_press(self, state, info->x, info->y) != 0) {
                state->dragging = 0;      // 这是拖条，不是拖选
                alg_widget_invalidate(self);
                return 1;
            }
            const size_t at = edit_bytes_at_xy(self, state, info->x, info->y, state->scroll_x,
                                               widths);
            state->caret_bytes = static_cast<int32_t>(at);
            if (info->shift == 0) state->anchor_bytes = state->caret_bytes;   // Shift+点击：锚点不动
            if (state->drag_hook) {
                state->drag_hook(self, 0, info->x, info->y, info->shift, info->ctrl, state->drag_hook_user);
            }
            edit_touch(self, state);
            if (state->caret_change) state->caret_change(self, state->caret_change_user);
            return 1;
        }

        case ALG_WE_POINTER_MOVE: {
            if (info != nullptr && style_flag(self, ALGUI_STYLE_MULTILINE) != 0) {
                const alg_rect bar_inner = edit_inner_rect(self);
                edit_bar_sync(self, state, bar_inner);
                const bool on_bar = state->vp.needs_v() &&
                    state->vp.hit_bar(true, bar_inner, info->x, info->y) != algui::extras::kVpHitNone;
                if (state->vp.set_hot(on_bar)) {
                    alg_widget_request_frame(self, 8.0f);
                    alg_widget_invalidate(self);
                }
            } else if (state->vp.hot) {
                state->vp.set_hot(false);
            }
            // 拖动期间即使指针离开控件也继续更新选区。
            if (state->vp.dragging != 0) {
                const alg_rect inner = edit_inner_rect(self);
                state->vp.drag_to(true, inner, info->y);
                edit_bar_to_scroll(self, state);
                return 1;
            }
            if (!state->dragging) {
                if (info != nullptr) {
                    const int32_t hov = edit_hit_clear_button(self, info->x, info->y) ? 1 : 0;
                    if (hov != state->clear_hovered) {
                        state->clear_hovered = hov;
                        alg_widget_invalidate(self);
                    }
                }
                if (state->drag_hook) {
                    state->drag_hook(self, 3, info->x, info->y, info->shift, info->ctrl, state->drag_hook_user);
                }
                return 0;      // 没按下：这是悬停，不是拖选
            }
            if (state->drag_hook &&
                state->drag_hook(self, 1, info->x, info->y, info->shift, info->ctrl, state->drag_hook_user) != 0) {
                return 1;
            }
            const auto text = widget_text_view(self);
            const auto& widths = edit_layout(self, state, text);
            const size_t at = edit_bytes_at_xy(self, state, info->x, info->y, state->scroll_x,
                                               widths);
            if (static_cast<int32_t>(at) == state->caret_bytes) return 0;   // 位置没变：不重绘
            state->caret_bytes = static_cast<int32_t>(at);   // 移动光标，保持锚点不变。
            edit_touch(self, state);
            if (state->caret_change) state->caret_change(self, state->caret_change_user);
            return 1;
        }

        case ALG_WE_POINTER_UP: {
            const int32_t was_dragging = state->dragging;
            const int32_t was_clear_pressed = state->clear_pressed;
            state->dragging = 0;                 // 结束拖动但保留选区
            state->clear_pressed = 0;
            state->vp.dragging = 0;              // 拖条也要收尾（否则 move 继续把条拖着走）
            state->vp.release_bar_press();       // 两端箭头的按住重复到此为止
            if (was_clear_pressed != 0) {
                alg_widget_invalidate(self);
                return 1;
            }
            if (was_dragging && state->drag_hook) {
                state->drag_hook(self, 2, info->x, info->y, info->shift, info->ctrl, state->drag_hook_user);
            }
            return 1;
        }

        case ALG_WE_DOUBLE_CLICK: {
            if (info != nullptr && edit_hit_clear_button(self, info->x, info->y)) {
                return 1;
            }
            // 双击按词选择，选区边界始终落在字符簇之间；phase=4 允许宿主先拦截处理。
            state->dragging = 0;
            if (state->drag_hook && info != nullptr &&
                state->drag_hook(self, 4, info->x, info->y, info->shift, info->ctrl, state->drag_hook_user) != 0) {
                return 1;
            }
            state->goal_x = -1.0f;               // 双击选词：目标列作废
            state->goal_caret = -1;
            state->caret_affinity = 1;           // 双击后将光标留在指针所在行。
            const auto text = widget_text_view(self);
            size_t lo = 0, hi = 0;
            const auto& widths = edit_layout(self, state, text);
            const size_t at = edit_bytes_at_xy(self, state, info->x, info->y, state->scroll_x,
                                               widths);
            word_range_at(text, at, lo, hi);
            if (info->shift != 0) {
                state->caret_bytes = static_cast<int32_t>(hi);
            } else {
                state->anchor_bytes = static_cast<int32_t>(lo);
                state->caret_bytes = static_cast<int32_t>(hi);
            }
            edit_touch(self, state);
            if (state->caret_change) state->caret_change(self, state->caret_change_user);
            return 1;
        }

        case ALG_WE_TICK: {
            const float dt = std::max(0.0f, info->delta);
            // 更新触屏惯性滚动、滚动条动画和箭头长按重复。
            bool pan_animating = false;
            if (style_flag(self, ALGUI_STYLE_MULTILINE) != 0) {
                edit_bar_sync(self, state, edit_inner_rect(self));
                if (state->motion.tick(state->vp, dt)) {
                    pan_animating = true;
                    edit_pan_to_scroll(self, state);
                    alg_widget_request_frame(self, 8.0f);
                    alg_widget_invalidate(self);
                }
            }
            const bool bar_animating = state->vp.tick(dt) || pan_animating;
            if (bar_animating) {
                alg_widget_request_frame(self, 8.0f);
                alg_widget_invalidate(self);
            }

            const bool search_mode = edit_is_search_mode(self);
            bool spring_animating = false;
            bool need_halo_inv = false;
            bool need_shake_inv = false;
            if (search_mode) {
                const float want_focus = state->focused ? 1.0f : 0.0f;
                if (state->focus_spring.target != want_focus) {
                    alg_spring_set_target(&state->focus_spring, want_focus);
                }
                if (alg_spring_is_active(&state->focus_spring) != 0) {
                    if (alg_spring_step(&state->focus_spring, dt) != 0) spring_animating = true;
                    need_halo_inv = true;
                }
                const float want_clear = edit_clear_available(self) ? 1.0f : 0.0f;
                if (state->clear_spring.target != want_clear) {
                    alg_spring_set_target(&state->clear_spring, want_clear);
                }
                if (alg_spring_is_active(&state->clear_spring) != 0) {
                    if (alg_spring_step(&state->clear_spring, dt) != 0) spring_animating = true;
                    alg_widget_invalidate(self);
                }
            }
            if (alg_spring_is_active(&state->shake_spring) != 0) {
                if (alg_spring_step(&state->shake_spring, dt) != 0) spring_animating = true;
                need_shake_inv = true;
            }
            if (alg_spring_is_active(&state->shake_flash) != 0) {
                if (alg_spring_step(&state->shake_flash, dt) != 0) spring_animating = true;
                need_shake_inv = true;
            }
            if (need_shake_inv) {
                edit_invalidate_halo(self, 8.0f, 4.0f);
            } else if (need_halo_inv) {
                edit_invalidate_halo(self, 4.0f, 4.0f);
            }
            if (spring_animating) {
                alg_widget_request_frame(self, 16.0f);
            }

            const bool any_anim = bar_animating || spring_animating;
            if (!state->focused) return any_anim ? 1 : 0;   // 不聚焦且弹簧收敛 = 零空闲 CPU
            const int32_t half = edit_blink_ms(self);
            if (half <= 0) return any_anim ? 1 : 0;         // caret-blink: 0 → 常亮
            const int32_t prev_on = state->caret_on;
            state->caret_phase_ms += dt;
            const float half_f = static_cast<float>(half);
            const float period = half_f * 2.0f;
            if (state->caret_phase_ms >= period) {
                state->caret_phase_ms = std::fmod(state->caret_phase_ms, period);
            }
            state->caret_on = state->caret_phase_ms < half_f ? 1 : 0;
            // 仅在光标明暗状态实际翻转时才触发重绘，避免高帧率空转重绘
            if (state->caret_on != prev_on) {
                alg_widget_invalidate(self);
            }
            const float next_edge = (state->caret_phase_ms < half_f)
                                        ? (half_f - state->caret_phase_ms)
                                        : (period - state->caret_phase_ms);
            const float want_delay = spring_animating ? 16.0f : std::clamp(next_edge, 16.0f, 80.0f);
            alg_widget_request_frame(self, want_delay);
            return any_anim ? 1 : 0;
        }

        case ALG_WE_POINTER_DOWN_RIGHT: {
            // 右键：只报给应用（就地弹菜单），库自己什么都不改 ——
            // 保留光标和选区，不触发激活。
            // 坐标给的是窗口坐标（应用拿它直接 algui_menu_popup）。
            // 没挂钩子返回 0，让窗口级右键接手。
            if (state->context_menu == nullptr) return 0;
            // 显示菜单前先获取焦点。
            if (!state->focused) algui_edit_box_focus(self);
            const alg_rect body = alg_widget_get_bounds(self);
            state->context_menu(self, info->x + body.x, info->y + body.y, state->context_user);
            return 1;      // 无论应用回调结果如何，控件均已处理右键事件。
        }

        case ALG_WE_PAINT:
            return edit_paint(self, state, info->canvas);

        default:
            return 0;
    }
}

} // namespace   // 公共 ABI 包装必须在文件作用域（避免内部链接导致无法链接）

using namespace algui::edit_box;

// 读光标/长度这类查询都从当前文本算，不信任控件里存着的字节偏移：
// 外部随时可能用 alg_widget_set_text（或 JSON 的 text）换掉整段文本。
int32_t ALG_CALL algui_edit_box_caret(alg_widget widget) {
    const auto* state = edit_state_const_of(widget);
    if (state == nullptr) return 0;
    const auto text = widget_text_view(widget);
    const auto caret = static_cast<size_t>(state->caret_bytes);
    // External replacement may leave the old byte position inside a new cluster.
    // Match the selection and the painted caret on both layout paths.
    if (state->layout_cache_flags >= 0 && !(state->layout_cache_flags & 4) &&
        text == state->layout_cache_display) {
        return state->text_clusters.caret_index(caret);
    }
    return clusters_before(text, clamp_caret(text, caret));
}

void ALG_CALL algui_edit_box_set_caret(alg_widget widget, int32_t cluster_index) {
    algui_edit_box_set_selection(widget, cluster_index, cluster_index);
}

int32_t ALG_CALL algui_edit_box_selection_utf8(alg_widget widget, int32_t* anchor, int32_t* caret) {
    const auto* state = edit_state_const_of(widget);
    const auto text = state ? widget_text_view(widget) : std::string_view{};
    if (anchor) *anchor = state ? edit_byte_position(text, state->anchor_bytes) : 0;
    if (caret) *caret = state ? edit_byte_position(text, state->caret_bytes) : 0;
    return state != nullptr;
}

int32_t ALG_CALL algui_edit_box_set_selection_utf8(alg_widget widget, int32_t anchor, int32_t caret) {
    auto* state = edit_state_of(widget);
    if (!state) return 0;
    const auto text = widget_text_view(widget);
    const auto a = edit_byte_position(text, anchor);
    edit_set_selection_bytes(widget, state, a, anchor == caret ? a : edit_byte_position(text, caret));
    return 1;
}

void ALG_CALL algui_edit_box_selection(alg_widget widget, int32_t* start, int32_t* end) {
    int32_t anchor = 0, caret = 0;
    const bool valid = algui_edit_box_selection_utf8(widget, &anchor, &caret) != 0;
    const auto text = valid ? widget_text_view(widget) : std::string_view{};
    if (start) *start = clusters_before(text, anchor);
    if (end) *end = clusters_before(text, caret);
}

void ALG_CALL algui_edit_box_set_selection(alg_widget widget, int32_t start, int32_t end) {
    auto* state = edit_state_of(widget);
    if (state == nullptr) return;
    const auto text = widget_text_view(widget);
    const auto a = static_cast<int32_t>(bytes_of_cluster(text, start));
    const auto c = start == end ? a : static_cast<int32_t>(bytes_of_cluster(text, end));
    edit_set_selection_bytes(widget, state, a, c);
}

void ALG_CALL algui_edit_box_clear_selection(alg_widget widget) {
    auto* state = edit_state_of(widget);
    if (state == nullptr) return;
    const std::string text = widget_text(widget);
    state->caret_bytes = static_cast<int32_t>(clamp_caret(text, static_cast<size_t>(state->caret_bytes)));
    state->anchor_bytes = state->caret_bytes;
    edit_touch(widget, state);
}

int32_t ALG_CALL algui_edit_box_selection_start(alg_widget widget) {
    const auto* state = edit_state_const_of(widget);
    if (state == nullptr) return 0;
    const std::string text = widget_text(widget);
    size_t lo = 0, hi = 0;
    edit_range(text, state->caret_bytes, state->anchor_bytes, lo, hi);
    return clusters_before(text, lo);
}

int32_t ALG_CALL algui_edit_box_length(alg_widget widget) {
    if (edit_state_const_of(widget) == nullptr) return 0;
    return cluster_count(widget_text(widget));
}

// 输入法候选窗使用控件局部坐标。插入符位置要与绘制时的行号和滚动偏移一致。
void ALG_CALL algui_edit_box_on_change(alg_widget widget, alg_click_fn fn, void* user) {
    auto* state = edit_state_of(widget);
    if (!state) return;
    state->change = fn;
    state->change_user = user;
}

// 上下文菜单回调使用窗口坐标。
void ALG_CALL algui_edit_box_on_context_menu(alg_widget widget,
                                             algui_edit_box_context_menu_fn fn, void* user) {
    auto* state = edit_state_of(widget);
    if (state == nullptr) return;
    state->context_menu = fn;
    state->context_user = user;
}

/// 无选区时保留剪贴板内容。
int32_t ALG_CALL algui_edit_box_copy(alg_widget widget) {
    auto* state = edit_state_of(widget);
    if (state == nullptr) return 0;
    return edit_copy_selection(widget, state) ? 1 : 0;
}

// 复制成功后才删除选区。
int32_t ALG_CALL algui_edit_box_cut(alg_widget widget) {
    auto* state = edit_state_of(widget);
    if (state == nullptr) return 0;
    if (style_flag(widget, ALGUI_STYLE_READONLY) != 0) return 0;
    if (!edit_copy_selection(widget, state)) return 0;
    std::string text = widget_text(widget);
    return edit_delete_selection(widget, state, text) ? 1 : 0;
}

/// 粘贴（只读框返回 0；剪贴板为空返回 0）。与 Ctrl+V 共用 edit_paste。
int32_t ALG_CALL algui_edit_box_paste(alg_widget widget) {
    auto* state = edit_state_of(widget);
    if (state == nullptr) return 0;
    if (style_flag(widget, ALGUI_STYLE_READONLY) != 0) return 0;
    std::string text = widget_text(widget);
    return edit_paste(widget, state, text) > 0 ? 1 : 0;
}

/// 删除选区（只读或无选区返回 0；保留撤销记录且不改写剪贴板）。
int32_t ALG_CALL algui_edit_box_delete(alg_widget widget) {
    auto* state = edit_state_of(widget);
    if (state == nullptr) return 0;
    if (style_flag(widget, ALGUI_STYLE_READONLY) != 0) return 0;
    std::string text = widget_text(widget);
    return edit_delete_selection(widget, state, text) ? 1 : 0;
}

/// 全选（与 Ctrl+A 同一套：锚点 0、光标到末尾；只读也能全选，便于复制）。
int32_t ALG_CALL algui_edit_box_select_all(alg_widget widget) {
    auto* state = edit_state_of(widget);
    if (state == nullptr) return 0;
    state->anchor_bytes = 0;
    state->caret_bytes = static_cast<int32_t>(widget_text(widget).size());
    state->goal_x = -1.0f;                 // 同 Ctrl+A：程序化改选区 → 目标列作废
    state->goal_caret = -1;
    edit_touch(widget, state);
    return 1;
}

int32_t ALG_CALL algui_edit_box_caret_rect(alg_widget widget, alg_rect* out) {
    auto* state = edit_state_of(widget);
    if (state == nullptr || out == nullptr) return 0;
    const auto& widths = edit_layout(widget, state, widget_text_view(widget));
    const alg_rect inner = edit_inner_rect(widget);
    const float line_h = edit_line_height(widget);
    const size_t caret = state->text_clusters.clamp(static_cast<size_t>(state->caret_bytes));
    // 与绘制使用相同的折行归属。
    const int32_t line = edit_caret_line(state, static_cast<int32_t>(caret));
    // 返回控件局部坐标，不叠加窗口偏移。
    out->x = inner.x + edit_caret_rel_x(state, widths, caret) - state->scroll_x;
    // 单行模式垂直居中，多行模式计入滚动偏移。
    const bool multi = alg_widget_style_number(widget, ALGUI_STYLE_MULTILINE, 0.0f,
                                               ALG_STYLE_ANY_STATE) > 0.5f;
    out->y = multi ? inner.y + (static_cast<float>(line) - state->scroll_y) * line_h
                   : inner.y + (inner.h - line_h) * 0.5f;
    out->w = 1.5f;
    out->h = line_h;
    return 1;
}

/// 当前未提交的组字串（见头文件里的说明）。out == NULL 时返回所需容量（含 NUL）。
int32_t ALG_CALL algui_edit_box_preedit(alg_widget widget, char* out, int32_t capacity) {
    const auto* state = edit_state_const_of(widget);
    if (state == nullptr || state->preedit_active == 0) return 0;
    const int32_t len = state->preedit_len;
    if (out == nullptr) return len + 1;                    // 问容量
    if (capacity <= 0) return 0;
    const int32_t copy = (len < capacity - 1) ? len : capacity - 1;
    if (copy > 0) std::memcpy(out, state->preedit, static_cast<size_t>(copy));
    out[copy] = '\0';
    return copy;
}

int32_t ALG_CALL algui_edit_box_edit_count(alg_widget widget) {
    const auto* state = edit_state_const_of(widget);
    return state != nullptr ? state->edits : 0;
}

int32_t ALG_CALL algui_edit_box_caret_visible(alg_widget widget) {
    const auto* state = edit_state_const_of(widget);
    return state != nullptr ? state->caret_on : 0;
}

// 编辑历史接口。
int32_t ALG_CALL algui_edit_box_can_undo(alg_widget widget) {
    auto* state = edit_state_of(widget);
    if (state == nullptr) return 0;
    edit_sync_external_edit(widget, state);   // 外部刚 set_text 的话，栈此刻就该是空的
    // 只读时不谎报能撤销：与 edit_undo 的拒绝保持一致，否则 UI 会把菜单项点亮却点不动。
    if (style_flag(widget, ALGUI_STYLE_READONLY)) return 0;
    return !state->undo.empty() ? 1 : 0;
}

int32_t ALG_CALL algui_edit_box_can_redo(alg_widget widget) {
    auto* state = edit_state_of(widget);
    if (state == nullptr) return 0;
    edit_sync_external_edit(widget, state);
    if (style_flag(widget, ALGUI_STYLE_READONLY)) return 0;
    return !state->redo.empty() ? 1 : 0;
}

int32_t ALG_CALL algui_edit_box_undo(alg_widget widget) {
    auto* state = edit_state_of(widget);
    if (state == nullptr) return 0;
    edit_sync_external_edit(widget, state);   // 先排除外部改文本（否则会搬一条失效的记录）
    return edit_undo(widget, state);
}

int32_t ALG_CALL algui_edit_box_redo(alg_widget widget) {
    auto* state = edit_state_of(widget);
    if (state == nullptr) return 0;
    edit_sync_external_edit(widget, state);
    return edit_redo(widget, state);
}

void ALG_CALL algui_edit_box_empty_undo(alg_widget widget) {
    auto* state = edit_state_of(widget);
    if (state == nullptr) return;
    state->undo.clear();
    state->redo.clear();
    state->text_seen.clear();
    state->text_seen_init = false;  // 下次进编辑路径时重新同步（不把清栈本身当成外部改动）
}

void ALG_CALL algui_edit_box_set_readonly(alg_widget widget, int32_t readonly) {
    if (edit_state_const_of(widget) == nullptr) return;
    alg_widget_set_style_number(widget, ALGUI_STYLE_READONLY, readonly ? 1.0f : 0.0f,
                                ALG_STYLE_ANY_STATE);
}

void ALG_CALL algui_edit_box_set_password(alg_widget widget, int32_t password) {
    if (edit_state_const_of(widget) == nullptr) return;
    alg_widget_set_style_number(widget, ALGUI_STYLE_PASSWORD, password ? 1.0f : 0.0f,
                                ALG_STYLE_ANY_STATE);
}

void ALG_CALL algui_edit_box_set_max_length(alg_widget widget, int32_t clusters) {
    if (edit_state_const_of(widget) == nullptr) return;
    alg_widget_set_style_number(widget, ALGUI_STYLE_MAX_LENGTH,
                                clusters > 0 ? static_cast<float>(clusters) : 0.0f,
                                ALG_STYLE_ANY_STATE);
}

void ALG_CALL algui_edit_box_set_multiline(alg_widget widget, int32_t multiline) {
    if (edit_state_const_of(widget) == nullptr) return;
    alg_widget_set_style_number(widget, ALGUI_STYLE_MULTILINE, multiline ? 1.0f : 0.0f,
                                ALG_STYLE_ANY_STATE);
}

void ALG_CALL algui_edit_box_set_placeholder(alg_widget widget, const char* text_utf8) {
    if (edit_state_const_of(widget) == nullptr) return;
    alg_widget_set_style_string(widget, ALGUI_STYLE_PLACEHOLDER,
                                text_utf8 != nullptr ? text_utf8 : "", ALG_STYLE_ANY_STATE);
}

void ALG_CALL algui_edit_box_focus(alg_widget widget) {
    if (edit_state_const_of(widget) == nullptr) return;
    alg_widget_set_focus(widget);      // 聚焦事件 → 光标开始闪（不需要在这里碰私有状态）
}

void ALG_CALL algui_edit_box_shake(alg_widget widget) {
    auto* state = edit_state_of(widget);
    if (state == nullptr) return;
    alg_spring_snap(&state->shake_spring, 0.0f);
    alg_spring_set_target(&state->shake_spring, 0.0f);
    alg_spring_impulse(&state->shake_spring, 220.0f);
    alg_spring_snap(&state->shake_flash, 1.0f);
    alg_spring_set_target(&state->shake_flash, 0.0f);
    alg_widget_request_frame(widget, 16.0f);
    edit_invalidate_halo(widget, 8.0f, 4.0f);
}

// 编辑框在引擎创建时注册，类名与公共宏保持一致。
const char* algui_edit_box_class_name() {
    static_assert(sizeof(ALGUI_CLASS_EDIT_BOX) == sizeof("algui.edit_box"),
                  "公共宏 ALGUI_CLASS_EDIT_BOX 的值变了 —— 内核的 kind 标签映射要跟着改");
    return ALGUI_CLASS_EDIT_BOX;
}

int32_t algui_edit_box_register_builtin(alg_engine engine) {
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = ALGUI_CLASS_EDIT_BOX;
    cls.user_data_size = static_cast<uint32_t>(sizeof(EditBoxState));
    cls.flags = ALG_WCF_INTERACTIVE | ALG_WCF_FOCUSABLE;
    cls.cursor = ALG_CURSOR_TEXT;          // 文本光标（I 型）
    cls.proc = &edit_box_proc;
    cls.user = nullptr;
    return algui_register_scroll_host(engine, &cls, &make_edit_bar);
}

alg_widget make_edit_bar(alg_widget host, bool vertical) {
    auto* state = edit_state_of(host);
    return state && vertical ? algui::extras::bind_scrollbar(host, state->vp, vertical) : 0;
}

void algui_edit_box_on_text_filter(alg_widget widget, algui_edit_box_text_filter_fn fn, void* user) {
    auto* state = edit_state_of(widget);
    if (!state) return;
    state->text_filter = fn;
    state->text_filter_user = user;
}

void algui_edit_box_on_key_code(alg_widget widget, algui_edit_box_key_code_fn fn, void* user) {
    auto* state = edit_state_of(widget);
    if (!state) return;
    state->key_code_filter = fn;
    state->key_code_filter_user = user;
}

void algui_edit_box_on_drag(alg_widget widget, algui_edit_box_drag_fn fn, void* user) {
    auto* state = edit_state_of(widget);
    if (!state) return;
    state->drag_hook = fn;
    state->drag_hook_user = user;
}

void algui_edit_box_on_caret_change(alg_widget widget, alg_click_fn fn, void* user) {
    auto* state = edit_state_of(widget);
    if (!state) return;
    state->caret_change = fn;
    state->caret_change_user = user;
}

int32_t algui_edit_box_insert_text(alg_widget widget, const char* text_utf8) {
    auto* state = edit_state_of(widget);
    if (!state || !text_utf8) return 0;
    return edit_insert(widget, state, text_utf8);
}

std::string algui_edit_box_clipboard_get(alg_widget widget) {
    return clipboard_get(widget);
}

void algui_edit_box_clipboard_put(alg_widget widget, std::string_view text) {
    clipboard_put(widget, text);
}
