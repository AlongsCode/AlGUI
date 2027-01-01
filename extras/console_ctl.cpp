// 控制台日志与气泡消息列表控件：事件分发、公共 C ABI 接口与类注册。
#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "console_internal.h"
#include "extras_components.h"
#include "shared/extras_util.h"
#include "shared/widget_access.h"

#include <algorithm>
#include <cstring>
#include <new>
#include <string>
#include <string_view>

namespace {

using namespace algui::console;

int32_t ALG_CALL console_proc(alg_widget self, int32_t event,
                              const alg_widget_event_info* info, void* /*user*/) {
    auto raw = alg_widget_user_data(self);
    if (raw == nullptr) return 0;

    if (event == ALG_WE_INIT) {
        // user_data 是零初始化原始内存：带 vector/string 的状态必须 placement new
        auto* fresh = new (raw) ConsoleState();
        fresh->magic = kConsoleMagic;
        fresh->head = 0;
        fresh->ring_cap = 0;
        fresh->count = 0;
        fresh->trimmed = 0;
        fresh->dead_bytes = 0;
        fresh->prefix_dirty = true;
        fresh->measure_done = false;
        fresh->cache_w = -1.0f;
        fresh->cache_line_h = -1.0f;
        fresh->cache_font = -1.0f;
        fresh->cache_row_h = -1.0f;
        fresh->cache_wrap = -1;
        // 使用负责实际绘制的控件样式决定折行。
        alg_widget_set_text_wrap(self, 1);
        fresh->hover = -1;
        fresh->sel_anchor = -1;
        fresh->sel_focus = -1;
        fresh->sel_dragged = false;
        fresh->sel_shift = false;
        fresh->hover_link = false;
        fresh->hover_link_row = -1;
        fresh->press_link = false;
        fresh->on_link = nullptr;
        fresh->link_user = nullptr;
        fresh->stick = 1;
        fresh->input = 0;
        fresh->input_tried = 0;
        fresh->font_size = 13.0f;
        fresh->on_submit = nullptr;
        fresh->submit_user = nullptr;
        fresh->on_activate = nullptr;
        fresh->activate_user = nullptr;
        fresh->on_stick = nullptr;
        fresh->stick_user = nullptr;
        return 1;
    }

    auto* state = static_cast<ConsoleState*>(raw);
    if (event == ALG_WE_DESTROY) {
        if (state->magic == kConsoleMagic) state->~ConsoleState();
        return 0;
    }
    if (state->magic != kConsoleMagic) return 0;

    switch (event) {
        // 只读面板失焦时保留选区颜色。Tab 聚焦后将焦点转给内嵌输入框。
        case ALG_WE_FOCUS_IN:
            if (state->input != 0 && style_num(self, ALGUI_STYLE_CONSOLE_INPUT, 0.0f) > 0.5f) {
                alg_widget_set_focus(state->input);
            }
            alg_widget_invalidate(self);
            return 1;
        case ALG_WE_FOCUS_OUT:
            alg_widget_invalidate(self);
            return 1;

        case ALG_WE_PAINT:
            return console_paint(self, *state, info->canvas);

        case ALG_WE_TICK: {
            // 帧回调可能连续执行，输入框按需在布局阶段创建。
            const bool busy = state->vp.tick(info->delta);
            bool drag_scrolled = false;
            if (state->sel_drag && state->sel_scroll_dir != 0) {
                const alg_rect body = alg_widget_get_bounds(self);
                ConsoleLayout geo{};
                console_layout(nullptr, self, *state, body, &geo);
                const float before = state->vp.y;
                // sel_ptr 是控件局部坐标，geo.log 是窗口坐标：比较前先换算到窗口坐标。
                const float ptr_wy = state->sel_ptr_y + body.y;
                // 越靠外滚得越快；16ms 一帧，约 10~26px/帧。
                float dist = 0.0f;
                if (state->sel_scroll_dir < 0) {
                    dist = geo.log.y - ptr_wy;
                } else {
                    dist = ptr_wy - (geo.log.y + geo.log.h);
                }
                const float speed = std::clamp(10.0f + dist * 0.35f, 10.0f, 26.0f);
                state->vp.y += static_cast<float>(state->sel_scroll_dir) * speed;
                state->vp.clamp();
                if (state->vp.y != before) {
                    int32_t hit_row = -1;
                    int32_t hit_off = 0;
                    if (console_hit_char(self, *state, geo, state->sel_ptr_x + body.x,
                                         state->sel_ptr_y + body.y, &hit_row, &hit_off)) {
                        if (hit_row != state->sel_focus || hit_off != state->sel_focus_off) {
                            state->sel_focus = hit_row;
                            state->sel_focus_off = hit_off;
                        }
                        state->sel_dragged = true;
                    }
                    drag_scrolled = true;
                    alg_widget_invalidate(self);
                }
                alg_widget_request_frame(self, 16.0f);
            }
            if (state->vp.arrow_dir != 0) {
                alg_widget_invalidate(self);
                console_sync_stick(self, *state);
            }
            if (!busy && !drag_scrolled && state->sel_scroll_dir == 0) return 0;
            alg_widget_invalidate(self);
            return 1;
        }

        case ALG_WE_POINTER_MOVE: {
            if (state->vp.bar(true) || state->vp.bar(false)) alg_widget_invalidate(self);
            const alg_rect body = alg_widget_get_bounds(self);
            // 滚动条命中使用控件局部坐标。
            ConsoleLayout geo{};
            console_layout(nullptr, self, *state, body, &geo);
            const alg_rect bar_local = console_bar_local(body, geo);
            if (state->vp.dragging != 0) {
                const bool vertical = state->vp.dragging == 1;
                state->vp.drag_to(vertical, bar_local, vertical ? info->y : info->x);
                console_sync_stick(self, *state);
                alg_widget_invalidate(self);
                return 1;
            }
            if (state->sel_drag) {
                state->sel_ptr_x = info->x;
                state->sel_ptr_y = info->y;
                // geo.log 是窗口坐标，info->y 是控件局部坐标；统一到窗口坐标再判断方向。
                const float py = info->y + body.y;
                const float top = geo.log.y;
                const float bottom = geo.log.y + geo.log.h;
                if (py < top) state->sel_scroll_dir = -1;
                else if (py > bottom) state->sel_scroll_dir = 1;
                else state->sel_scroll_dir = 0;
                int32_t hit_row = -1;
                int32_t hit_off = 0;
                if (console_hit_char(self, *state, geo, info->x + body.x, info->y + body.y, &hit_row,
                                     &hit_off)) {
                    if (hit_row != state->sel_focus || hit_off != state->sel_focus_off) {
                        state->sel_focus = hit_row;
                        state->sel_focus_off = hit_off;
                        state->sel_dragged = true;
                        alg_widget_invalidate(self);
                    }
                }
                if (state->sel_scroll_dir != 0) {
                    state->sel_dragged = true;
                    alg_widget_request_frame(self, 16.0f);
                }
                return 1;
            }
            bool redraw = false;
            const bool on_bar =
                state->vp.visible() && state->vp.in_bar_zone(true, bar_local, info->x, info->y);
            if (state->vp.set_hot(on_bar)) {
                alg_widget_request_frame(self, 8.0f);
                redraw = true;
            }
            state->vp.poke();          // AUTO：有交互就保持可见
            // 悬停行（指针是控件局部坐标，行矩形是窗口坐标，差一个控件原点）
            int32_t h = -1;
            const float lx = info->x + body.x;
            const float ly = info->y + body.y;
            if (geo.log.w > 0.0f && geo.log.h > 0.0f && lx >= geo.log.x &&
                lx <= geo.log.x + geo.log.w && ly >= geo.log.y && ly <= geo.log.y + geo.log.h) {
                const int32_t idx = console_index_at_y(*state, state->vp.y + (ly - geo.log.y));
                if (idx >= 0 && idx < state->count) h = idx;
            }
            if (h != state->hover) {
                state->hover = h;
                redraw = true;
            }
            // 链接悬停：记录目标与指针窗口坐标（提示框跟随鼠标）
            bool link_hit = false;
            int32_t link_row = -1;
            int32_t link_kind = 0;
            int32_t ls = 0, le = 0;
            std::string link_target;
            if (geo.log.w > 0.0f && geo.log.h > 0.0f && lx >= geo.log.x && lx <= geo.log.x + geo.log.w &&
                ly >= geo.log.y && ly <= geo.log.y + geo.log.h) {
                link_hit = console_link_at(self, *state, geo, lx, ly, &link_row, &link_kind, &link_target,
                                           &ls, &le);
            }
            if (link_hit) {
                if (!state->hover_link || state->hover_link_row != link_row ||
                    state->hover_link_start != ls || state->hover_link_end != le) {
                    redraw = true;
                }
                state->hover_link = true;
                state->hover_link_row = link_row;
                state->hover_link_start = ls;
                state->hover_link_end = le;
                state->hover_link_kind = link_kind;
                state->hover_wx = lx;
                state->hover_wy = ly;
                redraw = true;   // 提示框跟随鼠标
            } else if (state->hover_link) {
                state->hover_link = false;
                state->hover_link_row = -1;
                redraw = true;
            }
            if (redraw) alg_widget_invalidate(self);
            return 1;
        }

        case ALG_WE_POINTER_LEAVE:
            // 指针离开窗口时不会收到 PointerUp，需在此释放按住的滚动条箭头
            state->vp.release_bar_press();
            if (state->vp.set_hot(false)) {
                alg_widget_request_frame(self, 8.0f);
                alg_widget_invalidate(self);
            }
            if (state->hover != -1) {
                state->hover = -1;
                alg_widget_invalidate(self);
            }
            if (state->hover_link || state->press_link) {
                state->hover_link = false;
                state->hover_link_row = -1;
                state->press_link = false;
                state->press_link_target.clear();
                alg_widget_invalidate(self);
            }
            return 0;

        case ALG_WE_POINTER_DOWN_RIGHT: {
            // 右键：只报鼠标窗口坐标给应用弹菜单，不改选区、不触发激活。
            if (state->context_menu == nullptr) return 0;
            alg_widget_set_focus(self);
            const alg_rect body = alg_widget_get_bounds(self);
            state->context_menu(self, info->x + body.x, info->y + body.y, state->context_user);
            return 1;
        }

        case ALG_WE_POINTER_DOWN: {
            state->sel_drag = false;
            state->sel_dragged = false;
            state->sel_scroll_dir = 0;
            state->sel_ptr_x = info->x;
            state->sel_ptr_y = info->y;
            state->sel_shift = info->shift != 0;
            state->press_link = false;
            state->press_link_target.clear();
            const alg_rect body = alg_widget_get_bounds(self);
            ConsoleLayout geo{};
            console_layout(nullptr, self, *state, body, &geo);
            // 滚动条命中：滑块拖动、轨道翻页、两端箭头单步滚动
            alg_rect thumb{};
            const alg_rect bar_local = console_bar_local(body, geo);
            const int32_t hit = state->vp.hit_bar(true, bar_local, info->x, info->y, &thumb);
            if (hit == algui::extras::kVpHitThumb) {
                state->vp.begin_drag(1, info->y);
                return 1;
            }
            if (hit == algui::extras::kVpHitTrack) {
                state->vp.press_track(true, info->y > thumb.y ? 1 : -1);
                console_sync_stick(self, *state);
                alg_widget_invalidate(self);
                return 1;
            }
            if (hit == algui::extras::kVpHitArrowBack || hit == algui::extras::kVpHitArrowFwd) {
                state->vp.press_arrow(true, hit == algui::extras::kVpHitArrowFwd ? 1 : -1);
                state->vp.set_hot(true);
                console_sync_stick(self, *state);
                alg_widget_request_frame(self, 8.0f);
                alg_widget_invalidate(self);
                return 1;
            }
            const float lx = info->x + body.x;
            const float ly = info->y + body.y;
            // 链接优先：左键按在链接上松开时复制目标；Ctrl+左键打开
            {
                int32_t link_row = -1;
                int32_t link_kind = 0;
                int32_t ls = 0, le = 0;
                std::string link_target;
                if (geo.log.w > 0.0f && geo.log.h > 0.0f && lx >= geo.log.x &&
                    lx <= geo.log.x + geo.log.w && ly >= geo.log.y && ly <= geo.log.y + geo.log.h &&
                    console_link_at(self, *state, geo, lx, ly, &link_row, &link_kind, &link_target, &ls, &le)) {
                    state->press_link = true;
                    state->press_link_kind = link_kind;
                    state->press_link_ctrl = info->ctrl != 0 ? 1 : 0;
                    state->press_link_target = std::move(link_target);
                    state->hover_link = true;
                    state->hover_link_row = link_row;
                    state->hover_link_kind = link_kind;
                    state->hover_link_start = ls;
                    state->hover_link_end = le;
                    state->hover_wx = lx;
                    state->hover_wy = ly;
                    alg_widget_invalidate(self);
                    return 1;
                }
            }
            // 复制按钮优先于整行选择。
            {
                const bool on = style_num(self, ALGUI_STYLE_CONSOLE_COPY_BTN, 0.0f) > 0.5f;
                if (on && state->hover >= 0 && state->hover < state->count) {
                    const ConsoleRow& hr = console_row_at(*state, state->hover);
                    if (hr.separator == 0 && geo.log.w > 0.0f) {
                        const float top = geo.log.y + console_row_top(*state, state->hover) -
                                          state->vp.y;
                        const alg_rect hrow{geo.log.x, top < geo.log.y ? geo.log.y : top,
                                            geo.log.w, hr.height};
                        // 内容宽与绘制同一个算法（视口内容宽）
                        const float content_w = state->vp.view_w > 1.0f ? state->vp.view_w : hrow.w;
                        const alg_rect cr = console_copy_rect(self, hr, hrow, content_w);
                        if (lx >= cr.x && lx <= cr.x + cr.w && ly >= cr.y && ly <= cr.y + cr.h) {
                            // 复制这一条（与全选复制共用同一导出格式：临时借用选中区间）
                            const int32_t saved_a = state->sel_anchor;
                            const int32_t saved_f = state->sel_focus;
                            const int32_t saved_ao = state->sel_anchor_off;
                            const int32_t saved_fo = state->sel_focus_off;
                            state->sel_anchor = state->hover;
                            state->sel_focus = state->hover;
                            state->sel_anchor_off = 0;
                            state->sel_focus_off =
                                static_cast<int32_t>(console_text_view(*state, hr).size());
                            int32_t rows = 0;
                            const int32_t need =
                                console_build_sel_text(*state, nullptr, 0, &rows);
                            bool copied = false;
                            if (need > 0 && rows > 0) {
                                std::string out(static_cast<size_t>(need), '\0');
                                console_build_sel_text(*state, &out[0], need + 1, nullptr);
                                if (alg_window w = alg_widget_window(self)) {
                                    copied = alg_clipboard_set_text(w, out.c_str()) != 0;
                                }
                            }
                            state->sel_anchor = saved_a;      // 复制时保留选区。
                            state->sel_focus = saved_f;
                            state->sel_anchor_off = saved_ao;
                            state->sel_focus_off = saved_fo;
                            return copied ? 1 : 0;
                        }
                    }
                }
            }
            if (geo.log.w > 0.0f && geo.log.h > 0.0f && lx >= geo.log.x &&
                lx <= geo.log.x + geo.log.w && ly >= geo.log.y && ly <= geo.log.y + geo.log.h) {
                int32_t hit_row = -1;
                int32_t hit_off = 0;
                if (console_hit_char(self, *state, geo, lx, ly, &hit_row, &hit_off)) {
                    if (console_msg_style(self, *state).bubble) {
                        // 气泡行沿用整行选中，避免气泡内边距/头像偏移下的字符命中不准。
                        const int32_t len = static_cast<int32_t>(
                            console_text_view(*state, console_row_at(*state, hit_row)).size());
                        if (info->shift != 0 && state->sel_anchor >= 0) {
                            state->sel_focus = hit_row;
                            state->sel_focus_off = len;
                        } else {
                            state->sel_anchor = hit_row;
                            state->sel_focus = hit_row;
                            state->sel_anchor_off = 0;
                            state->sel_focus_off = len;
                        }
                    } else if (info->shift != 0 && state->sel_anchor >= 0) {
                        state->sel_focus = hit_row;
                        state->sel_focus_off = hit_off;
                    } else {
                        state->sel_anchor = hit_row;
                        state->sel_focus = hit_row;
                        state->sel_anchor_off = hit_off;
                        state->sel_focus_off = hit_off;
                    }
                    state->sel_drag = true;
                    alg_widget_invalidate(self);
                    return 1;
                }
            }
            return 0;
        }

        case ALG_WE_POINTER_UP:
            if (state->press_link) {
                state->press_link = false;
                const std::string target = state->press_link_target;
                const int32_t kind = state->press_link_kind;
                const bool ctrl = state->press_link_ctrl != 0 || info->ctrl != 0;
                state->press_link_target.clear();
                if (!target.empty()) {
                    if (ctrl) {
                        if (state->on_link != nullptr) state->on_link(self, kind, target.c_str(), state->link_user);
                    } else if (alg_window w = alg_widget_window(self)) {
                        alg_clipboard_set_text(w, target.c_str());
                    }
                }
                alg_widget_invalidate(self);
                return 1;
            }
            if (state->sel_drag) {
                state->sel_drag = false;
                state->sel_scroll_dir = 0;
                // 单击（没有拖动、没有按 Shift）= 整行选中
                if (!state->sel_dragged && !state->sel_shift && state->sel_anchor >= 0 &&
                    state->sel_anchor == state->sel_focus) {
                    const int32_t len = static_cast<int32_t>(
                        console_text_view(*state, console_row_at(*state, state->sel_anchor)).size());
                    state->sel_anchor_off = 0;
                    state->sel_focus_off = len;
                }
                alg_widget_invalidate(self);
                return 1;
            }
            state->vp.release_bar_press();
            if (state->vp.dragging != 0) {
                state->vp.dragging = 0;
                return 1;
            }
            return 0;

        case ALG_WE_DOUBLE_CLICK: {
            const alg_rect body = alg_widget_get_bounds(self);
            const int32_t idx = algui_console_line_at(self, info->x + body.x, info->y + body.y);
            if (idx < 0) return 0;
            if (state->on_activate != nullptr) state->on_activate(self, idx, state->activate_user);
            return 1;
        }

        case ALG_WE_WHEEL: {
            const alg_rect body = alg_widget_get_bounds(self);
            console_layout(nullptr, self, *state, body, nullptr);   // 先结算（顺带夹取滚动位置）
            state->vp.poke();                                       // AUTO：滚一下就让它露出来
            const bool horizontal = info->shift != 0 && state->vp.max_x() > 0.0f;
            if ((horizontal ? state->vp.max_x() : state->vp.max_y()) <= 0.0f) return 0;
            const float step = style_num(self, ALGUI_STYLE_SCROLL_STEP, 48.0f);
            const float before_x = state->vp.x;
            const float before_y = state->vp.y;
            state->vp.wheel(algui::extras::wheel_delta(info->delta, info->alt, info->ctrl), step, horizontal);
            if (state->vp.x == before_x && state->vp.y == before_y) return 0;   // 到头了就不吞事件
            console_sync_stick(self, *state);
            alg_widget_request_frame(self, 8.0f);      // AUTO 模式下让滚动条重新露出来
            alg_widget_invalidate(self);
            return 1;
        }

        case ALG_WE_TEXT_INPUT: {
            // Ctrl+A 和 Ctrl+C 由字符输入事件处理。
            if (info->ctrl == 0 || info->alt != 0 || info->text_utf8 == nullptr) return 0;
            const unsigned char lead = static_cast<unsigned char>(info->text_utf8[0]);
            if (lead == 0x01) {                     // Ctrl+A：全选
                algui_console_select_all(self);
                return 1;
            }
            if (lead == 0x03) {                     // Ctrl+C：复制选中行
                algui_console_copy(self);
                return 1;
            }
            return 0;
        }

        case ALG_WE_KEY_DOWN: {
            const int32_t k = info->key;
            if (k == ALG_KEY_ESCAPE) {          // Esc 清空选中
                if (state->sel_anchor < 0 && state->sel_focus < 0) return 0;
                state->sel_anchor = -1;
                state->sel_focus = -1;
                state->sel_anchor_off = 0;
                state->sel_focus_off = 0;
                state->sel_drag = false;
                alg_widget_invalidate(self);
                return 1;
            }
            const alg_rect body = alg_widget_get_bounds(self);
            console_layout(nullptr, self, *state, body, nullptr);   // 先结算几何（滚动/可见段）
            if (state->count <= 0) return 0;
            // 翻页步长为可见行数减去 console-page-overlap，部分可见的行也计入总数。
            int32_t page = algui_console_visible_count(self);
            page -= static_cast<int32_t>(style_num(self, ALGUI_STYLE_CONSOLE_PAGE_OVERLAP, 1.0f));
            if (page < 1) page = 1;
            const int32_t cur = state->sel_focus >= 0
                                    ? state->sel_focus
                                    : (state->sel_anchor >= 0 ? state->sel_anchor : -1);
            int32_t want = cur;
            switch (k) {
                case ALG_KEY_DOWN:
                    want = cur < 0 ? 0 : (cur + 1 < state->count ? cur + 1 : state->count - 1);
                    break;
                case ALG_KEY_UP:
                    want = cur <= 0 ? 0 : cur - 1;
                    break;
                case ALG_KEY_HOME:
                    want = 0;
                    break;
                case ALG_KEY_END:
                    want = state->count - 1;
                    break;
                case ALG_KEY_PAGE_DOWN:
                    want = cur < 0 ? 0 : cur + page;
                    if (want > state->count - 1) want = state->count - 1;
                    break;
                case ALG_KEY_PAGE_UP:
                    want = cur < 0 ? 0 : cur - page;
                    if (want < 0) want = 0;
                    break;
                case ALG_KEY_ENTER:
                    // 回车 = 激活当前选中行（与双击同一条回调）
                    if (cur < 0) return 0;
                    if (state->on_activate != nullptr) {
                        state->on_activate(self, cur, state->activate_user);
                    }
                    return 1;
                default:
                    return 0;
            }
            if (want == cur && cur >= 0) return 1;      // 已在边界：吃掉按键（不冒泡）
            if (state->sel_anchor < 0) {
                state->sel_anchor = want;
                state->sel_anchor_off = 0;
            }
            state->sel_focus = want;
            state->sel_focus_off = static_cast<int32_t>(
                console_text_view(*state, console_row_at(*state, want)).size());
            console_scroll_to_row(self, *state, want);
            alg_widget_invalidate(self);
            return 1;
        }

        case ALG_WE_CURSOR_QUERY: {
            const alg_rect body = alg_widget_get_bounds(self);
            ConsoleLayout geo{};
            console_layout(nullptr, self, *state, body, &geo);
            const float wx = info->x + body.x;
            const float wy = info->y + body.y;
            if (geo.log.w > 0.0f && geo.log.h > 0.0f && wx >= geo.log.x && wx <= geo.log.x + geo.log.w &&
                wy >= geo.log.y && wy <= geo.log.y + geo.log.h &&
                console_link_at(self, *state, geo, wx, wy, nullptr, nullptr, nullptr)) {
                return ALG_CURSOR_HAND;
            }
            return 0;
        }

        default:
            return 0;
    }
}

} // namespace

using namespace algui::console;

extern "C" {

int32_t ALG_CALL algui_console_add(alg_widget widget, int32_t level, const char* time_utf8,
                                   const char* text_utf8) {
    auto* s = console_of(widget);
    if (s == nullptr) return -1;
    return console_add_row(widget, *s, level, time_utf8, text_utf8);
}

void ALG_CALL algui_console_clear(alg_widget widget) {
    auto* s = console_of(widget);
    if (s == nullptr) return;
    s->rows.clear();
    s->ring_cap = 0;
    s->arena.clear();
    s->prefix.clear();
    s->head = 0;
    s->count = 0;
    s->trimmed = 0;      // 清空后恢复初始状态。
    s->dead_bytes = 0;
    s->prefix_dirty = true;
    s->measure_done = false;
    s->cache_w = -1.0f;
    s->cache_line_h = -1.0f;
    s->cache_font = -1.0f;
    s->cache_row_h = -1.0f;
    s->cache_wrap = -1;
    s->hover = -1;
    s->sel_anchor = -1;
    s->sel_focus = -1;
    s->sel_anchor_off = 0;
    s->sel_focus_off = 0;
    s->sel_drag = false;
    s->sel_dragged = false;
    s->hover_link = false;
    s->hover_link_row = -1;
    s->press_link = false;
    s->press_link_target.clear();
    s->vp.y = 0.0f;
    s->vp.content_h = 0.0f;
    console_sync_stick(widget, *s);
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_console_line_count(alg_widget widget) {
    const auto* s = console_const_of(widget);
    return s != nullptr ? s->count : 0;
}

int32_t ALG_CALL algui_console_trimmed(alg_widget widget) {
    const auto* s = console_const_of(widget);
    return s != nullptr ? s->trimmed : 0;
}

int32_t ALG_CALL algui_console_line_text(alg_widget widget, int32_t index, char* buf,
                                         int32_t cap) {
    auto* s = console_of(widget);
    if (s == nullptr || index < 0 || index >= s->count) return -1;
    return copy_console_field(console_text_view(*s, console_row_at(*s, index)), buf, cap);
}

int32_t ALG_CALL algui_console_add_ex(alg_widget widget, int32_t side, const char* sender_utf8,
                                      const char* time_utf8, const char* text_utf8) {
    auto* s = console_of(widget);
    if (s == nullptr) return -1;
    if (text_utf8 == nullptr) return -1;          // 正文必需；名字/时间可空
    // 日志模式也保留发送者名称。
    return console_add_row(widget, *s, ALG_CONSOLE_NORMAL, time_utf8, text_utf8, side, sender_utf8);
}

int32_t ALG_CALL algui_console_add_separator(alg_widget widget, const char* text_utf8) {
    auto* s = console_of(widget);
    if (s == nullptr) return -1;
    if (text_utf8 == nullptr) return -1;
    // 分隔条只导出标签文字。
    return console_add_row(widget, *s, ALG_CONSOLE_NORMAL, nullptr, text_utf8,
                           ALG_CONSOLE_SIDE_LEFT, nullptr, true);
}

int32_t ALG_CALL algui_console_copy_rect(alg_widget widget, int32_t index, alg_rect* out_rect) {
    auto* s = console_of(widget);
    if (s == nullptr || out_rect == nullptr) return 0;
    if (index < 0 || index >= s->count) return 0;
    if (style_num(widget, ALGUI_STYLE_CONSOLE_COPY_BTN, 0.0f) <= 0.5f) return 0;
    const ConsoleRow& r = console_row_at(*s, index);
    if (r.separator != 0) return 0;      // 分隔条没有可复制的正文。
    const alg_rect body = alg_widget_get_bounds(widget);
    ConsoleLayout geo{};
    console_layout(nullptr, widget, *s, body, &geo);
    const float top = geo.log.y + console_row_top(*s, index) - s->vp.y;
    const alg_rect row{geo.log.x, top < geo.log.y ? geo.log.y : top, geo.log.w, r.height};
    const float content_w = s->vp.view_w > 1.0f ? s->vp.view_w : row.w;
    *out_rect = console_copy_rect(widget, r, row, content_w);
    return 1;
}

int32_t ALG_CALL algui_console_line_side(alg_widget widget, int32_t index) {
    auto* s = console_of(widget);
    if (s == nullptr) return -1;
    if (index < 0 || index >= s->count) return -1;
    return console_row_at(*s, index).side;
}

int32_t ALG_CALL algui_console_line_sender(alg_widget widget, int32_t index, char* buf,
                                           int32_t cap) {
    auto* s = console_of(widget);
    if (s == nullptr || index < 0 || index >= s->count) return 0;
    return copy_console_field(console_sender_view(*s, console_row_at(*s, index)), buf, cap);
}

int32_t ALG_CALL algui_console_line_time(alg_widget widget, int32_t index, char* buf,
                                         int32_t cap) {
    auto* s = console_of(widget);
    if (s == nullptr || index < 0 || index >= s->count) return -1;
    return copy_console_field(console_time_view(*s, console_row_at(*s, index)), buf, cap);
}

int32_t ALG_CALL algui_console_text(alg_widget widget, char* buf, int32_t cap) {
    auto* s = console_of(widget);
    if (s == nullptr) return -1;
    if (s->count <= 0) {
        if (buf != nullptr && cap > 0) buf[0] = '\0';
        return 0;
    }
    // 整块导出与全选复制共用同一导出逻辑
    const int32_t saved_a = s->sel_anchor;
    const int32_t saved_f = s->sel_focus;
    const int32_t saved_ao = s->sel_anchor_off;
    const int32_t saved_fo = s->sel_focus_off;
    s->sel_anchor = 0;
    s->sel_focus = s->count - 1;
    s->sel_anchor_off = 0;
    s->sel_focus_off = static_cast<int32_t>(
        console_text_view(*s, console_row_at(*s, s->count - 1)).size());
    const int32_t need = console_build_sel_text(*s, buf, cap, nullptr);
    s->sel_anchor = saved_a;
    s->sel_focus = saved_f;
    s->sel_anchor_off = saved_ao;
    s->sel_focus_off = saved_fo;
    return need;
}

int32_t ALG_CALL algui_console_line_rect(alg_widget widget, int32_t index, alg_rect* out_rect) {
    auto* s = console_of(widget);
    if (s == nullptr || out_rect == nullptr) return 0;
    if (index < 0 || index >= s->count) return 0;
    const alg_rect body = alg_widget_get_bounds(widget);
    ConsoleLayout geo{};
    console_layout(nullptr, widget, *s, body, &geo);
    const float top = geo.log.y + console_row_top(*s, index) - s->vp.y;
    const float h = console_row_at(*s, index).height;
    // 为命中检测保留视口外的行矩形，裁剪范围限制在日志区。
    *out_rect = alg_rect{geo.log.x, top < geo.log.y ? geo.log.y : top, geo.log.w, h};
    return 1;
}

int32_t ALG_CALL algui_console_msg_rect(alg_widget widget, int32_t index, alg_rect* out_rect) {
    auto* s = console_of(widget);
    if (s == nullptr || out_rect == nullptr) return 0;
    if (index < 0 || index >= s->count) return 0;
    const alg_rect body = alg_widget_get_bounds(widget);
    ConsoleLayout geo{};
    console_layout(nullptr, widget, *s, body, &geo);
    const ConsoleMsgStyle msg = console_msg_style(widget, *s);
    if (!msg.bubble) return 0;
    const ConsoleRow& r = console_row_at(*s, index);
    if (r.separator != 0) return 0;      // 分隔条不参与气泡命中
    const float top = geo.log.y + console_row_top(*s, index) - s->vp.y;
    const float h = r.height;
    const alg_rect row{geo.log.x, top < geo.log.y ? geo.log.y : top, geo.log.w, h};
    // 用气泡绘制的几何信息计算命中范围。
    const float box_w = console_msg_box_w(nullptr, widget, *s, r, msg);
    const float name_h = r.show_name != 0 ? msg.name_h : 0.0f;
    *out_rect = console_msg_box_rect(row, r, msg, box_w, name_h);
    return 1;
}

int32_t ALG_CALL algui_console_line_at(alg_widget widget, float x, float y) {
    auto* s = console_of(widget);
    if (s == nullptr || s->count <= 0) return -1;
    const alg_rect body = alg_widget_get_bounds(widget);
    ConsoleLayout geo{};
    console_layout(nullptr, widget, *s, body, &geo);
    if (geo.log.w <= 0.0f || geo.log.h <= 0.0f) return -1;
    if (x < geo.log.x || x > geo.log.x + geo.log.w) return -1;
    if (y < geo.log.y || y > geo.log.y + geo.log.h) return -1;
    const int32_t idx = console_index_at_y(*s, s->vp.y + (y - geo.log.y));
    return (idx >= 0 && idx < s->count) ? idx : -1;
}

int32_t ALG_CALL algui_console_visible_first(alg_widget widget) {
    auto* s = console_of(widget);
    if (s == nullptr || s->count <= 0) return 0;
    const alg_rect body = alg_widget_get_bounds(widget);
    ConsoleLayout geo{};
    console_layout(nullptr, widget, *s, body, &geo);
    int32_t i = console_index_at_y(*s, s->vp.y);
    if (i >= s->count) i = s->count - 1;
    return i < 0 ? 0 : i;
}

int32_t ALG_CALL algui_console_visible_count(alg_widget widget) {
    auto* s = console_of(widget);
    if (s == nullptr || s->count <= 0) return 0;
    const alg_rect body = alg_widget_get_bounds(widget);
    ConsoleLayout geo{};
    console_layout(nullptr, widget, *s, body, &geo);
    if (geo.log.h <= 0.0f) return 0;
    int32_t first = console_index_at_y(*s, s->vp.y);
    if (first < 0) first = 0;
    const float end = s->vp.y + geo.log.h;
    int32_t n = 0;
    for (int32_t i = first; i < s->count; ++i) {
        if (console_row_top(*s, i) >= end) break;
        ++n;
    }
    return n;
}

float ALG_CALL algui_console_scroll(alg_widget widget) {
    const auto* s = console_const_of(widget);
    return s != nullptr ? s->vp.y : 0.0f;
}

void ALG_CALL algui_console_set_scroll(alg_widget widget, float offset) {
    auto* s = console_of(widget);
    if (s == nullptr) return;
    const alg_rect body = alg_widget_get_bounds(widget);
    console_layout(nullptr, widget, *s, body, nullptr);
    s->vp.y = offset;
    s->vp.clamp();
    console_sync_stick(widget, *s);
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_console_scroll_to_bottom(alg_widget widget) {
    auto* s = console_of(widget);
    if (s == nullptr) return;
    const alg_rect body = alg_widget_get_bounds(widget);
    console_layout(nullptr, widget, *s, body, nullptr);
    s->vp.y = s->vp.max_y();
    console_sync_stick(widget, *s);
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_console_at_bottom(alg_widget widget) {
    auto* s = console_of(widget);
    if (s == nullptr) return 0;
    const alg_rect body = alg_widget_get_bounds(widget);
    console_layout(nullptr, widget, *s, body, nullptr);
    return console_is_bottom(widget, *s) ? 1 : 0;
}

int32_t ALG_CALL algui_console_selected(alg_widget widget) {
    const auto* s = console_const_of(widget);
    return s != nullptr ? s->sel_focus : -1;
}

void ALG_CALL algui_console_selection(alg_widget widget, int32_t* lo, int32_t* hi) {
    if (lo == nullptr || hi == nullptr) return;
    const auto* s = console_const_of(widget);
    if (s == nullptr) {
        *lo = -1;
        *hi = -1;
        return;
    }
    int32_t a = 0;
    int32_t b = -1;
    if (!console_sel_range(*s, &a, &b)) {      // 未选中时两端均为 -1。
        *lo = -1;
        *hi = -1;
        return;
    }
    if (a < 0) a = 0;
    if (b >= s->count) b = s->count - 1;
    if (b < a) {
        *lo = -1;
        *hi = -1;
        return;
    }
    *lo = a;
    *hi = b;
}

void ALG_CALL algui_console_set_selected(alg_widget widget, int32_t index) {
    auto* s = console_of(widget);
    if (s == nullptr) return;
    if (index < -1 || index >= s->count) return;      // 越界索引被拒
    s->sel_anchor = index;
    s->sel_focus = index;
    s->sel_anchor_off = 0;
    s->sel_focus_off = index >= 0
                           ? static_cast<int32_t>(
                                 console_text_view(*s, console_row_at(*s, index)).size())
                           : 0;
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_console_select_all(alg_widget widget) {
    auto* s = console_of(widget);
    if (s == nullptr) return;
    if (s->count <= 0) {
        s->sel_anchor = -1;
        s->sel_focus = -1;
        s->sel_anchor_off = 0;
        s->sel_focus_off = 0;
    } else {
        s->sel_anchor = 0;
        s->sel_focus = s->count - 1;
        s->sel_anchor_off = 0;
        s->sel_focus_off = static_cast<int32_t>(
            console_text_view(*s, console_row_at(*s, s->count - 1)).size());
    }
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_console_on_link(alg_widget widget, algui_console_link_fn fn, void* user) {
    auto* s = console_of(widget);
    if (s == nullptr) return;
    s->on_link = fn;
    s->link_user = user;
}

int32_t ALG_CALL algui_console_link_at(alg_widget widget, float x, float y, char* buf, int32_t cap) {
    auto* s = console_of(widget);
    if (s == nullptr) return -1;
    const alg_rect body = alg_widget_get_bounds(widget);
    ConsoleLayout geo{};
    console_layout(nullptr, widget, *s, body, &geo);
    int32_t kind = 0;
    std::string target;
    if (!console_link_at(widget, *s, geo, x, y, nullptr, &kind, &target)) return -1;
    if (buf != nullptr && cap > 0) {
        const int32_t n = static_cast<int32_t>(target.size());
        if (cap > n) {
            std::memcpy(buf, target.data(), target.size());
            buf[n] = '\0';
        } else {
            buf[0] = '\0';
        }
    }
    return kind;
}

int32_t ALG_CALL algui_console_copy(alg_widget widget) {
    auto* s = console_of(widget);
    if (s == nullptr) return 0;
    int32_t rows = 0;
    const int32_t need = console_build_sel_text(*s, nullptr, 0, &rows);
    if (need <= 0 || rows <= 0) return 0;             // 未选中或选到空行返回 0
    std::string out(static_cast<size_t>(need), '\0');
    console_build_sel_text(*s, &out[0], need + 1, nullptr);
    alg_window win = alg_widget_window(widget);
    if (win == 0) return 0;
    return alg_clipboard_set_text(win, out.c_str()) != 0 ? rows : 0;
}

alg_widget ALG_CALL algui_console_input(alg_widget widget) {
    auto* s = console_of(widget);
    if (s == 0) return 0;
    // 输入行未启用或尚未创建时返回 0。
    if (style_num(widget, ALGUI_STYLE_CONSOLE_INPUT, 0.0f) <= 0.5f) return 0;
    // 允许首次绘制前查询输入框。
    console_input_ensure(widget, *s);
    return s->input;
}

int32_t ALG_CALL algui_console_submit(alg_widget widget) {
    auto* s = console_of(widget);
    if (s == nullptr) return 0;
    // 允许首次绘制前提交（先确保输入行创建）
    console_input_ensure(widget, *s);
    return console_do_submit(widget, *s);
}

void ALG_CALL algui_console_on_submit(alg_widget widget, algui_console_submit_fn fn, void* user) {
    auto* s = console_of(widget);
    if (s == nullptr) return;
    s->on_submit = fn;
    s->submit_user = user;
}

void ALG_CALL algui_console_on_activate(alg_widget widget, algui_console_activate_fn fn,
                                        void* user) {
    auto* s = console_of(widget);
    if (s == nullptr) return;
    s->on_activate = fn;
    s->activate_user = user;
}

void ALG_CALL algui_console_on_context_menu(alg_widget widget,
                                            algui_console_context_menu_fn fn, void* user) {
    auto* s = console_of(widget);
    if (s == nullptr) return;
    s->context_menu = fn;
    s->context_user = user;
}

void ALG_CALL algui_console_on_stick_change(alg_widget widget, algui_console_stick_fn fn,
                                            void* user) {
    auto* s = console_of(widget);
    if (s == nullptr) return;
    s->on_stick = fn;
    s->stick_user = user;
}

} // extern "C"

int32_t algui_console_ctl_register_self(alg_engine engine) {
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = ALGUI_CLASS_CONSOLE;
    cls.user_data_size = static_cast<uint32_t>(sizeof(ConsoleState));
    cls.flags = ALG_WCF_INTERACTIVE | ALG_WCF_FOCUSABLE;
    cls.cursor = ALG_CURSOR_ARROW;
    cls.proc = &console_proc;
    cls.user = nullptr;
    return algui_register_scroll_host(engine, &cls, &make_console_bar) != 0 ? 1 : 0;
}

alg_widget make_console_bar(alg_widget host, bool vertical) {
    auto* state = console_of(host);
    return state && vertical ? algui::extras::bind_scrollbar(host, state->vp, vertical) : 0;
}
