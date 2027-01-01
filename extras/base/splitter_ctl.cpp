#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "../extras_components.h"
#include "../shared/extras_draw.h"
#include "../shared/extras_util.h"
#include "../shared/popup_layer.h"
#include "../shared/scroll_layer.h"
#include "../shared/console_layer.h"
#include "../shared/utf8.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>
#include <string_view>
#include <vector>

namespace {

// N 个面板之间有 N-1 个分隔手柄。

constexpr uint32_t kSplitterMagic = 0x53504C54u;      // 'SPLT'

struct SplitterState {
    uint32_t magic = 0;
    int32_t  orientation = ALGUI_SPLITTER_HORIZONTAL;
    std::vector<alg_widget> panes;
    std::vector<float> sizes;        // 像素（唯一真相）
    std::vector<float> mins;         // 每个面板的下限（默认 24）
    std::vector<float> maxs;         // 每个面板的上限（0 = 无限）
    std::vector<float> stretch;      // 分摊权重（默认 1；0 = 尺寸固定）
    std::vector<int32_t> locked;     // 每条手柄（N-1 条）
    int32_t  drag = -1;              // 正在拖的手柄序号（-1 = 没拖）
    int32_t  hover = -1;
    int32_t  focus = 0;              // 键盘操作最近按下的手柄，默认为第一个
    float    drag_p0 = 0.0f;         // 按下时指针在主轴上的位置（控件局部）
    float    drag_e0 = 0.0f;         // 按下时的边界位置，使用控件局部坐标
    float    laid_avail = -1.0f;     // 上次布局时的主轴可用长度（尺寸变化才分摊）
};

float splitter_handle_size(alg_widget self) {
    const float h = style_num(self, ALGUI_STYLE_SPLITTER_HANDLE_SIZE, 4.0f);
    return h < 1.0f ? 1.0f : h;
}

bool splitter_is_vertical(const SplitterState& s) {
    return s.orientation == ALGUI_SPLITTER_VERTICAL;
}

float splitter_main_len(alg_widget self, const alg_rect& body) {
    auto* s = static_cast<SplitterState*>(alg_widget_user_data(self));
    return (s != nullptr && splitter_is_vertical(*s)) ? body.h : body.w;
}

/// 主轴可用长 = 容器主轴长 − (N−1) 条手柄
float splitter_avail(alg_widget self, const SplitterState& s, const alg_rect& body) {
    const int32_t n = static_cast<int32_t>(s.panes.size());
    if (n <= 0) return 0.0f;
    return splitter_main_len(self, body) - static_cast<float>(n - 1) * splitter_handle_size(self);
}

float splitter_min_of(const SplitterState& s, size_t i) {
    return i < s.mins.size() ? s.mins[i] : 24.0f;
}
float splitter_max_of(const SplitterState& s, size_t i) {
    return (i < s.maxs.size() && s.maxs[i] > 0.0f) ? s.maxs[i] : 1.0e9f;
}
float splitter_stretch_of(const SplitterState& s, size_t i) {
    return i < s.stretch.size() ? s.stretch[i] : 1.0f;
}

/// 成对分割：把 delta 加给第 i 个面板、从第 i+1 个扣掉，保持两者之和不变。
/// 夹取顺序（三条都必要）：先按左的 min/max → 再按右的 min/max 反推 → 再按左的夹一次。
/// 无解时（两侧 min 之和 > 总量）以左的 min 为准（宁可右面板被压到下方也不出负数宽）。
void splitter_pair_split(SplitterState& s, int32_t i, float delta) {
    const size_t a = static_cast<size_t>(i), b = static_cast<size_t>(i) + 1;
    const float total = s.sizes[a] + s.sizes[b];
    float na = s.sizes[a] + delta;
    const float amin = splitter_min_of(s, a), amax = splitter_max_of(s, a);
    const float bmin = splitter_min_of(s, b), bmax = splitter_max_of(s, b);
    if (na < amin) na = amin;
    if (na > amax) na = amax;
    if (total - na < bmin) na = total - bmin;          // 右邻居要够 min
    if (total - na > bmax) na = total - bmax;          // 右邻居不能超 max
    if (na < amin) na = amin;                          // 再夹回来（无解时以左的 min 为准）
    if (na < 0.0f) na = 0.0f;
    s.sizes[a] = na;
    s.sizes[b] = total - na;
    if (s.sizes[b] < 0.0f) s.sizes[b] = 0.0f;
}

/// 布局：算尺寸 → 摆每个面板的孩子矩形 → （手柄是画出来的，不用摆）
void splitter_layout(alg_widget self, SplitterState& s, const alg_rect& body) {
    const int32_t n = static_cast<int32_t>(s.panes.size());
    if (n <= 0) return;
    const float handle = splitter_handle_size(self);
    const float avail = splitter_avail(self, s, body);
    if (s.sizes.size() != static_cast<size_t>(n)) {
        // 首次布局按伸缩权重分配可用空间。
        s.sizes.assign(static_cast<size_t>(n), 0.0f);
        float sum = 0.0f;
        for (int32_t i = 0; i < n; ++i) sum += splitter_stretch_of(s, static_cast<size_t>(i));
        for (int32_t i = 0; i < n; ++i) {
            const size_t k = static_cast<size_t>(i);
            const float w = sum > 0.0f ? splitter_stretch_of(s, k) / sum : 1.0f / static_cast<float>(n);
            s.sizes[k] = avail * w;
        }
        s.laid_avail = avail;
    } else if (s.laid_avail < 0.0f) {
        s.laid_avail = avail;
    } else if (std::fabs(avail - s.laid_avail) > 0.01f) {
        // 容器尺寸变了：把差额按 stretch 分摊（stretch = 0 的面板尺寸不动）
        float delta = avail - s.laid_avail;
        float wsum = 0.0f;
        for (int32_t i = 0; i < n; ++i) wsum += splitter_stretch_of(s, static_cast<size_t>(i));
        for (int32_t i = 0; i < n && wsum > 0.0f; ++i) {
            const size_t k = static_cast<size_t>(i);
            const float w = splitter_stretch_of(s, k);
            if (w <= 0.0f) continue;
            s.sizes[k] += delta * (w / wsum);
        }
        s.laid_avail = avail;
    }
    // 每个面板独立应用最小和最大尺寸限制。
    float used = 0.0f;
    for (int32_t i = 0; i < n; ++i) {
        const size_t k = static_cast<size_t>(i);
        float v = s.sizes[k];
        const float lo = splitter_min_of(s, k), hi = splitter_max_of(s, k);
        if (v < lo) v = lo;
        if (v > hi) v = hi;
        if (v < 0.0f) v = 0.0f;
        s.sizes[k] = v;
        used += v;
    }
    // 摆孩子：主轴依次排开，交叉轴铺满容器
    float cursor = 0.0f;
    for (int32_t i = 0; i < n; ++i) {
        const size_t k = static_cast<size_t>(i);
        alg_rect r{};
        if (splitter_is_vertical(s)) {
            r = alg_rect{body.x, body.y + cursor, body.w, s.sizes[k]};
        } else {
            r = alg_rect{body.x + cursor, body.y, s.sizes[k], body.h};
        }
        if (s.panes[k] != 0) alg_widget_set_bounds(s.panes[k], &r);
        cursor += s.sizes[k] + handle;
    }
}

/// 第 handle 条手柄的中心（主轴局部坐标）：前面所有面板 + 前 (handle+1) 条手柄的一半
float splitter_handle_center(alg_widget self, const SplitterState& s, int32_t handle) {
    const float handle_w = splitter_handle_size(self);
    float pos = 0.0f;
    for (int32_t i = 0; i <= handle && i < static_cast<int32_t>(s.sizes.size()); ++i) {
        pos += s.sizes[static_cast<size_t>(i)];
        if (i < handle) pos += handle_w;
    }
    pos += handle_w * 0.5f;
    return pos;
}

/// 命中：哪条手柄在指针下（控件局部坐标）。锁住的手柄不命中（拖动无效、光标也不变）。
int32_t splitter_hit_handle(alg_widget self, const SplitterState& s, const alg_rect& body,
                            float lx, float ly) {
    const float handle_w = splitter_handle_size(self);
    const float cross = splitter_is_vertical(s) ? lx : ly;      // 交叉轴坐标
    const float along = splitter_is_vertical(s) ? ly : lx;      // 主轴坐标
    const float cross_len = splitter_is_vertical(s) ? body.w : body.h;
    if (cross < 0.0f || cross > cross_len) return -1;
    for (int32_t h = 0; h < static_cast<int32_t>(s.panes.size()) - 1; ++h) {
        if (h < static_cast<int32_t>(s.locked.size()) && s.locked[static_cast<size_t>(h)] != 0) {
            continue;
        }
        const float c = splitter_handle_center(self, s, h);
        // 手柄两侧各扩展 2 像素的命中范围。
        const float pad = 2.0f;
        if (along >= c - handle_w * 0.5f - pad && along <= c + handle_w * 0.5f + pad) return h;
    }
    return -1;
}

int32_t ALG_CALL splitter_proc(alg_widget self, int32_t event, const alg_widget_event_info* info,
                               void* /*user*/) {
    auto* state = static_cast<SplitterState*>(alg_widget_user_data(self));
    if (state == nullptr) return 0;

    switch (event) {
        case ALG_WE_INIT:
            new (state) SplitterState{};
            state->magic = kSplitterMagic;
            return 1;

        case ALG_WE_DESTROY:
            if (state->magic == kSplitterMagic) {
                state->magic = 0;
                state->~SplitterState();
            }
            return 1;

        case ALG_WE_RESIZE:
            splitter_layout(self, *state, alg_widget_get_bounds(self));
            return 1;

        case ALG_WE_PAINT: {
            alg_canvas* canvas = info->canvas;
            if (canvas == nullptr) return 0;
            const alg_rect body = alg_widget_get_bounds(self);
            splitter_layout(self, *state, body);
            const int32_t slot = edit_slot(self);
            const float handle_w = splitter_handle_size(self);
            const int32_t grip = static_cast<int32_t>(
                style_num(self, ALGUI_STYLE_SPLITTER_GRIP_STYLE, 1.0f));
            const float grip_gap = style_num(self, ALGUI_STYLE_SPLITTER_GRIP_SIZE, 3.0f);
            const alg_color idle = alg_widget_style_color(
                self, ALGUI_STYLE_SPLITTER_HANDLE_COLOR, kSplitterHandle, slot);
            const alg_color hover_c = alg_widget_style_color(
                self, ALGUI_STYLE_SPLITTER_HOVER_COLOR, kSplitterHover, slot);
            const alg_color pressed_c = alg_widget_style_color(
                self, ALGUI_STYLE_SPLITTER_PRESSED_COLOR, kSplitterPressed, slot);
            const alg_color grip_c = alg_widget_style_color(
                self, ALGUI_STYLE_SPLITTER_GRIP_COLOR, kSplitterGrip, slot);
            const bool vertical = splitter_is_vertical(*state);
            for (int32_t h = 0; h + 1 < static_cast<int32_t>(state->panes.size()); ++h) {
                const float c = splitter_handle_center(self, *state, h);
                const alg_rect strip = vertical
                                           ? alg_rect{body.x, body.y + c - handle_w * 0.5f,
                                                      body.w, handle_w}
                                           : alg_rect{body.x + c - handle_w * 0.5f, body.y,
                                                      handle_w, body.h};
                const alg_color bg = (state->drag == h)     ? pressed_c
                                     : (state->hover == h)  ? hover_c
                                                            : idle;
                alg_canvas_fill_rect(canvas, &strip, bg);
                // 手柄圆点沿长轴排列。
                if (grip > 0 && handle_w >= 3.0f) {
                    const float cx = strip.x + strip.w * 0.5f;
                    const float cy = strip.y + strip.h * 0.5f;
                    const float long_len = vertical ? strip.w : strip.h;      // 条的长轴长度
                    if (grip == 2) {
                        // 双线：两条线沿短轴各偏 1px，长度 = 长轴的 80%
                        const float half = long_len * 0.4f;
                        if (half > 2.0f) {
                            for (int32_t k = -1; k <= 1; k += 2) {
                                // 线宽 1px ⇒ 坐标必须落在整数像素上，否则被抗锯齿摊成半透明
                                const alg_rect line =
                                    vertical
                                        ? alg_rect{cx - half, std::floor(cy + k - 0.5f), half * 2.0f, 1.0f}
                                        : alg_rect{std::floor(cx + k - 0.5f), cy - half, 1.0f, half * 2.0f};
                                alg_canvas_fill_rect(canvas, &line, grip_c);
                            }
                        }
                    } else {
                        const float gap = grip_gap * 2.0f;
                        // 点距 × 个数要放得下：两端各留 2px，免得首尾的点落到条外被裁
                        int32_t dots = static_cast<int32_t>((long_len - 4.0f) / gap);
                        if (dots < 1) dots = 1;
                        for (int32_t d = 0; d < dots; ++d) {
                            const float off = (static_cast<float>(d) - (dots - 1) * 0.5f) * gap;
                            // 1px 的点同样要整数像素（半像素会被摊成"淡淡的点"，看着脏）
                            const alg_rect dot =
                                vertical
                                    ? alg_rect{cx + off, std::floor(cy - 0.5f), 1.0f, 1.0f}
                                    : alg_rect{std::floor(cx - 0.5f), cy + off, 1.0f, 1.0f};
                            alg_canvas_fill_rect(canvas, &dot, grip_c);
                        }
                    }
                }
            }
            return 1;
        }

        case ALG_WE_CURSOR_QUERY: {
            const alg_rect body = alg_widget_get_bounds(self);
            splitter_layout(self, *state, body);
            if (splitter_hit_handle(self, *state, body, info->x, info->y) >= 0) {
                return splitter_is_vertical(*state) ? ALG_CURSOR_SIZE_NS : ALG_CURSOR_SIZE_WE;
            }
            return -1;      // 没意见 ⇒ 窗口退回类光标
        }

        case ALG_WE_POINTER_MOVE: {
            const alg_rect body = alg_widget_get_bounds(self);
            splitter_layout(self, *state, body);
            if (state->drag >= 0) {
                const bool vertical = splitter_is_vertical(*state);
                // info->x/y 已经是控件局部坐标（内核投递时就减掉了控件原点）⇒ 直接用
                const float along = vertical ? info->y : info->x;
                const float delta = along - state->drag_e0;                            // 边界该移多少
                splitter_pair_split(*state, state->drag, delta);
                state->drag_e0 = along;
                alg_widget_invalidate(self);
                return 1;
            }
            const int32_t h = splitter_hit_handle(self, *state, body, info->x, info->y);
            if (h != state->hover) {
                state->hover = h;
                alg_widget_invalidate(self);
            }
            return h >= 0 ? 1 : 0;
        }

        case ALG_WE_POINTER_DOWN: {
            const alg_rect body = alg_widget_get_bounds(self);
            splitter_layout(self, *state, body);
            const int32_t h = splitter_hit_handle(self, *state, body, info->x, info->y);
            if (h < 0) return 0;
            state->drag = h;
            state->focus = h;
            state->drag_p0 = splitter_is_vertical(*state) ? info->y : info->x;
            state->drag_e0 = state->drag_p0;
            alg_widget_invalidate(self);
            return 1;
        }

        case ALG_WE_POINTER_LEAVE:
            // 指针离开容器 ⇒ 清掉悬停（否则手柄一直停在"悬停色"上：验收场第一条状态图就抓到过）
            if (state->hover >= 0) {
                state->hover = -1;
                alg_widget_invalidate(self);
            }
            return 0;

        case ALG_WE_KEY_DOWN: {
            const alg_rect body = alg_widget_get_bounds(self);
            splitter_layout(self, *state, body);
            const int32_t n = static_cast<int32_t>(state->panes.size());
            if (n < 2) return 0;
            int32_t h = state->focus;
            if (h < 0 || h + 1 >= n) h = 0;
            if (h < static_cast<int32_t>(state->locked.size()) &&
                state->locked[static_cast<size_t>(h)] != 0) {
                return 0;                                   // 锁住的分隔线：键盘也不动
            }
            const float step = style_num(self, ALGUI_STYLE_SPLITTER_STEP, 8.0f);
            float delta = 0.0f;
            if (info->key == ALG_KEY_LEFT || info->key == ALG_KEY_UP) {
                delta = -step;
            } else if (info->key == ALG_KEY_RIGHT || info->key == ALG_KEY_DOWN) {
                delta = step;
            } else if (info->key == ALG_KEY_HOME) {
                delta = -1.0e9f;
            } else if (info->key == ALG_KEY_END) {
                delta = 1.0e9f;
            } else {
                return 0;
            }
            splitter_pair_split(*state, h, delta);
            alg_widget_invalidate(self);
            return 1;
        }

        case ALG_WE_POINTER_UP: {
            if (state->drag < 0) return 0;
            state->drag = -1;
            alg_widget_invalidate(self);
            const alg_rect body = alg_widget_get_bounds(self);
            splitter_layout(self, *state, body);
            return 1;
        }

        default:
            return 0;
    }
}

SplitterState* splitter_of(alg_widget widget) {
    auto* s = static_cast<SplitterState*>(alg_widget_user_data(widget));
    return (s != nullptr && s->magic == kSplitterMagic) ? s : nullptr;
}

} // namespace

alg_widget ALG_CALL algui_splitter_create(alg_widget parent, const alg_rect* rect) {
    if (parent == 0 || rect == 0) return 0;
    return alg_widget_create_ex(parent, ALGUI_CLASS_SPLITTER, rect);
}

int32_t ALG_CALL algui_splitter_add(alg_widget widget, alg_widget pane) {
    SplitterState* s = splitter_of(widget);
    if (s == 0 || pane == 0) return -1;
    s->panes.push_back(pane);
    s->sizes.clear();                    // 尺寸表作废 ⇒ 下次布局按 stretch 重新分
    s->mins.push_back(24.0f);
    s->maxs.push_back(0.0f);
    s->stretch.push_back(1.0f);
    if (s->panes.size() >= 2 && s->locked.size() < s->panes.size() - 1) {
        s->locked.resize(s->panes.size() - 1, 0);
    }
    s->laid_avail = -1.0f;
    alg_widget_invalidate(widget);
    return static_cast<int32_t>(s->panes.size()) - 1;
}

int32_t ALG_CALL algui_splitter_count(alg_widget widget) {
    SplitterState* s = splitter_of(widget);
    return s == nullptr ? 0 : static_cast<int32_t>(s->panes.size());
}

alg_widget ALG_CALL algui_splitter_pane(alg_widget widget, int32_t index) {
    SplitterState* s = splitter_of(widget);
    if (s == 0 || index < 0 || index >= static_cast<int32_t>(s->panes.size())) return 0;
    return s->panes[static_cast<size_t>(index)];
}

int32_t ALG_CALL algui_splitter_set_orientation(alg_widget widget, int32_t orientation) {
    SplitterState* s = splitter_of(widget);
    if (s == nullptr) return 0;
    s->orientation = orientation == ALGUI_SPLITTER_VERTICAL ? ALGUI_SPLITTER_VERTICAL
                                                            : ALGUI_SPLITTER_HORIZONTAL;
    s->laid_avail = -1.0f;               // 主轴变了：按 stretch 重分一次
    alg_widget_invalidate(widget);
    return 1;
}

int32_t ALG_CALL algui_splitter_orientation(alg_widget widget) {
    SplitterState* s = splitter_of(widget);
    return s == nullptr ? -1 : s->orientation;
}

int32_t ALG_CALL algui_splitter_set_sizes(alg_widget widget, const float* sizes, int32_t count) {
    SplitterState* s = splitter_of(widget);
    if (s == nullptr || sizes == nullptr || count <= 0) return 0;
    const int32_t n = static_cast<int32_t>(s->panes.size());
    if (n <= 0) return 0;
    const int32_t use = count < n ? count : n;
    // 先按调用值写前 use 个（夹取交给布局），其余清 0 ⇒ 由 stretch 补充
    if (s->sizes.size() != static_cast<size_t>(n)) s->sizes.assign(static_cast<size_t>(n), 0.0f);
    for (int32_t i = 0; i < n; ++i) s->sizes[static_cast<size_t>(i)] = 0.0f;
    float used = 0.0f;
    for (int32_t i = 0; i < use; ++i) {
        s->sizes[static_cast<size_t>(i)] = sizes[i] < 0.0f ? 0.0f : sizes[i];
        used += s->sizes[static_cast<size_t>(i)];
    }
    // 余量按 stretch 补给后面那些（count < n 的常见用法："前两栏给死，剩下的自适应"）
    const alg_rect body = alg_widget_get_bounds(widget);
    const float avail = splitter_avail(widget, *s, body);
    float rest = avail - used;
    float wsum = 0.0f;
    for (int32_t i = use; i < n; ++i) wsum += splitter_stretch_of(*s, static_cast<size_t>(i));
    if (wsum <= 0.0f) wsum = static_cast<float>(n - use > 0 ? n - use : 1);
    for (int32_t i = use; i < n; ++i) {
        const size_t k = static_cast<size_t>(i);
        const float w = splitter_stretch_of(*s, k) > 0.0f ? splitter_stretch_of(*s, k) : 1.0f;
        s->sizes[k] = rest > 0.0f ? rest * (w / wsum) : 0.0f;
    }
    s->laid_avail = avail;
    alg_widget_invalidate(widget);
    return use;
}

int32_t ALG_CALL algui_splitter_get_sizes(alg_widget widget, float* out, int32_t cap) {
    SplitterState* s = splitter_of(widget);
    if (s == nullptr || out == nullptr || cap <= 0) return 0;
    const alg_rect body = alg_widget_get_bounds(widget);
    splitter_layout(widget, *s, body);          // 读之前先保证是最新布局
    const int32_t n = static_cast<int32_t>(s->sizes.size());
    const int32_t use = cap < n ? cap : n;
    for (int32_t i = 0; i < use; ++i) out[i] = s->sizes[static_cast<size_t>(i)];
    return use;
}

int32_t ALG_CALL algui_splitter_set_min(alg_widget widget, int32_t index, float px) {
    SplitterState* s = splitter_of(widget);
    if (s == nullptr || index < 0 || index >= static_cast<int32_t>(s->mins.size())) return 0;
    s->mins[static_cast<size_t>(index)] = px < 0.0f ? 0.0f : px;
    alg_widget_invalidate(widget);
    return 1;
}

int32_t ALG_CALL algui_splitter_set_max(alg_widget widget, int32_t index, float px) {
    SplitterState* s = splitter_of(widget);
    if (s == nullptr || index < 0 || index >= static_cast<int32_t>(s->maxs.size())) return 0;
    s->maxs[static_cast<size_t>(index)] = px < 0.0f ? 0.0f : px;
    alg_widget_invalidate(widget);
    return 1;
}

int32_t ALG_CALL algui_splitter_set_stretch(alg_widget widget, int32_t index, float factor) {
    SplitterState* s = splitter_of(widget);
    if (s == nullptr || index < 0 || index >= static_cast<int32_t>(s->stretch.size())) return 0;
    s->stretch[static_cast<size_t>(index)] = factor < 0.0f ? 0.0f : factor;
    return 1;
}

int32_t ALG_CALL algui_splitter_set_handle_locked(alg_widget widget, int32_t handle,
                                                  int32_t locked) {
    SplitterState* s = splitter_of(widget);
    if (s == nullptr || handle < 0) return 0;
    if (s->locked.size() < s->panes.size()) s->locked.resize(s->panes.size(), 0);
    if (handle >= static_cast<int32_t>(s->locked.size())) return 0;
    s->locked[static_cast<size_t>(handle)] = locked != 0 ? 1 : 0;
    if (locked != 0 && s->drag == handle) s->drag = -1;
    alg_widget_invalidate(widget);
    return 1;
}

int32_t ALG_CALL algui_splitter_handle_locked(alg_widget widget, int32_t handle) {
    SplitterState* s = splitter_of(widget);
    if (s == nullptr || handle < 0 || handle >= static_cast<int32_t>(s->locked.size())) return -1;
    return s->locked[static_cast<size_t>(handle)] != 0 ? 1 : 0;
}

float ALG_CALL algui_splitter_handle_pos(alg_widget widget, int32_t handle) {
    SplitterState* s = splitter_of(widget);
    if (s == nullptr || handle < 0 || handle + 1 >= static_cast<int32_t>(s->panes.size())) {
        return -1.0f;
    }
    const alg_rect body = alg_widget_get_bounds(widget);
    splitter_layout(widget, *s, body);
    return splitter_handle_center(widget, *s, handle);
}

int32_t ALG_CALL algui_splitter_set_handle_pos(alg_widget widget, int32_t handle, float px) {
    SplitterState* s = splitter_of(widget);
    if (s == nullptr || handle < 0 || handle + 1 >= static_cast<int32_t>(s->panes.size())) return 0;
    // 锁定状态同样限制程序化调整。
    if (handle < static_cast<int32_t>(s->locked.size()) &&
        s->locked[static_cast<size_t>(handle)] != 0) {
        return 0;
    }
    const alg_rect body = alg_widget_get_bounds(widget);
    splitter_layout(widget, *s, body);
    const float cur = splitter_handle_center(widget, *s, handle);
    splitter_pair_split(*s, handle, px - cur);
    alg_widget_invalidate(widget);
    return 1;
}

int32_t ALG_CALL algui_splitter_handle_rect(alg_widget widget, int32_t handle, alg_rect* out) {
    SplitterState* s = splitter_of(widget);
    if (s == nullptr || out == nullptr || handle < 0 ||
        handle + 1 >= static_cast<int32_t>(s->panes.size())) {
        return 0;
    }
    const alg_rect body = alg_widget_get_bounds(widget);
    splitter_layout(widget, *s, body);
    const float w = splitter_handle_size(widget);
    const float c = splitter_handle_center(widget, *s, handle);
    *out = splitter_is_vertical(*s) ? alg_rect{0.0f, c - w * 0.5f, body.w, w}
                                    : alg_rect{c - w * 0.5f, 0.0f, w, body.h};
    return 1;                                   // 控件局部坐标
}

int32_t algui_splitter_settle_self(alg_widget widget) {
    SplitterState* s = splitter_of(widget);
    if (s == nullptr) return 0;
    splitter_layout(widget, *s, alg_widget_get_bounds(widget));
    return 1;
}

int32_t algui_splitter_ctl_register_self(alg_engine engine) {
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = ALGUI_CLASS_SPLITTER;
    cls.user_data_size = static_cast<uint32_t>(sizeof(SplitterState));
    cls.flags = ALG_WCF_INTERACTIVE | ALG_WCF_FOCUSABLE;
    cls.cursor = ALG_CURSOR_SIZE_WE;
    cls.proc = &splitter_proc;
    cls.user = nullptr;
    return alg_widget_class_register(engine, &cls) ? 1 : 0;
}
