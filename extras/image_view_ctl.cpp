#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "extras_components.h"
#include "shared/extras_draw.h"
#include "shared/extras_util.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

static constexpr uint32_t kImageViewMagic = 0x49564D21u;   // 'IVM!'
static constexpr int32_t kMaxSlides = 64;                  // 幻灯片上限（POD 数组）

struct ImageViewState {
    uint32_t magic = 0;
    alg_image single =  0;                  ///< 单图模式的那张（非空 = 单图模式）
    alg_image slides[kMaxSlides] = {};           ///< 幻灯片模式的那些
    int32_t count = 0;
    int32_t index = 0;
    int32_t hover = -1;                           ///< -2 左箭头 / -3 右箭头 / >=0 圆点
    algui_image_view_change_fn on_change = nullptr;
    void* change_user = nullptr;
};

static ImageViewState* iv_of(alg_widget widget) {
    return static_cast<ImageViewState*>(state_of(widget, kImageViewMagic));
}

// 一、几何（绘制 / 命中 / 对外查询共用这一处）

static int32_t iv_fit(alg_widget self) {
    const float v = style_num(self, ALGUI_STYLE_IMAGE_FIT,
                              static_cast<float>(ALGUI_IMAGE_FIT_CONTAIN));
    int32_t m = static_cast<int32_t>(v + 0.5f);
    if (m < ALGUI_IMAGE_FIT_NONE || m > ALGUI_IMAGE_FIT_STRETCH) m = ALGUI_IMAGE_FIT_CONTAIN;
    return m;
}

static alg_image iv_current(ImageViewState& s) {
    if (s.single != 0) return s.single;
    if (s.count <= 0) return 0;
    if (s.index < 0 || s.index >= s.count) return 0;
    return s.slides[s.index];
}

/// 幻灯片模式吗？（单图模式 = single != nullptr 或 count == 0）
static bool iv_is_slides(const ImageViewState& s) { return s.single == 0 && s.count > 0; }

/// 图片实际画在哪（窗口坐标）。这是"值→几何"的唯一一处：
/// PAINT / image_rect 查询 / 命中都调它。
static int32_t iv_image_rect(alg_widget self, ImageViewState& s, alg_rect* out) {
    alg_image img = iv_current(s);
    if (img == 0 || out == 0) return 0;
    const alg_rect b = alg_widget_get_bounds(self);
    const alg_size sz = alg_image_size(img);
    if (sz.w <= 0.0f || sz.h <= 0.0f) return 0;
    const int32_t mode = iv_fit(self);
    float w = sz.w, h = sz.h;
    if (mode == ALGUI_IMAGE_FIT_STRETCH) {
        // 非等比：直接铺满（会变形）
        w = b.w;
        h = b.h;
    } else if (mode != ALGUI_IMAGE_FIT_NONE) {
        // 等比：一个用 max（cover）、一个用 min（contain）
        const float sx = b.w / sz.w;
        const float sy = b.h / sz.h;
        const float k = (mode == ALGUI_IMAGE_FIT_COVER) ? std::fmax(sx, sy) : std::fmin(sx, sy);
        w = sz.w * k;
        h = sz.h * k;
    }
    // 居中
    out->x = b.x + (b.w - w) * 0.5f;
    out->y = b.y + (b.h - h) * 0.5f;
    out->w = w;
    out->h = h;
    return 1;
}

/// 圆点排布（底部居中，直径 6、间距 4）。
static void iv_dots_layout(alg_widget self, ImageViewState& s, float* out_total) {
    const alg_rect b = alg_widget_get_bounds(self);
    const float d = 6.0f, gap = 4.0f;
    const float total = static_cast<float>(s.count) * d + static_cast<float>(s.count - 1) * gap;
    if (out_total != nullptr) *out_total = total;
    (void)b;
}

static int32_t iv_dot_rect(alg_widget self, ImageViewState& s, int32_t i, alg_rect* out) {
    if (out == nullptr || !iv_is_slides(s) || i < 0 || i >= s.count) return 0;
    if (style_num(self, ALGUI_STYLE_IMAGE_DOTS, 1.0f) == 0.0f) return 0;
    const alg_rect b = alg_widget_get_bounds(self);
    float total = 0.0f;
    iv_dots_layout(self, s, &total);
    const float d = 6.0f, gap = 4.0f;
    const float x0 = b.x + (b.w - total) * 0.5f;
    out->x = x0 + static_cast<float>(i) * (d + gap);
    out->y = b.y + b.h - d - 6.0f;
    out->w = d;
    out->h = d;
    return 1;
}

static int32_t iv_arrow_rect(alg_widget self, ImageViewState& s, int32_t which, alg_rect* out) {
    if (out == nullptr || !iv_is_slides(s) || (which != 0 && which != 1)) return 0;
    if (style_num(self, ALGUI_STYLE_IMAGE_ARROWS, 1.0f) == 0.0f) return 0;
    if (s.count < 2) return 0;                    // 只有一张就不给箭头
    const alg_rect b = alg_widget_get_bounds(self);
    const float w = 22.0f;
    if (b.w < w * 3.0f) return 0;                 // 太窄就不给（否则把图挤没）
    out->x = (which == 0) ? b.x : (b.x + b.w - w);
    out->y = b.y + (b.h - 32.0f) * 0.5f;
    out->w = w;
    out->h = 32.0f;
    return 1;
}

// 二、绘制

/// 一个实心三角（箭头用）；画布没有三角原语 ⇒ 逐行小矩形叠（与号码框同一手法）。
static void iv_triangle(alg_canvas* canvas, const alg_rect& box, bool left, const alg_color& c) {
    const float cx = box.x + box.w * 0.5f;
    const float cy = box.y + box.h * 0.5f;
    const float half = std::fmin(box.w, box.h) * 0.28f;
    const int32_t rows = static_cast<int32_t>(half * 2.0f);
    for (int32_t i = 0; i < rows; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(rows > 1 ? rows - 1 : 1);
        const float w = 2.0f * half * (left ? t : (1.0f - t));
        const float y = cy - half + static_cast<float>(i);
        const alg_rect line{cx - half + (left ? (half - w * 0.5f) : (half - w * 0.5f)), y,
                            w < 1.0f ? 1.0f : w, 1.0f};
        alg_canvas_fill_rect(canvas, &line, c);
    }
}

/// 一个圆点（fill_ellipse 就够）。
static void iv_dot(alg_canvas* canvas, const alg_rect& box, const alg_color& c) {
    alg_canvas_fill_ellipse(canvas, &box, c);
}

static int32_t ALG_CALL iv_proc(alg_widget self, int32_t event, const alg_widget_event_info* info,
                       void* /*user*/) {
    void* raw = alg_widget_user_data(self);
    if (raw == nullptr) return 0;
    auto* s = static_cast<ImageViewState*>(raw);
    if (event != ALG_WE_INIT && s->magic != kImageViewMagic) return 0;

    switch (event) {
        case ALG_WE_INIT:
            s->magic = kImageViewMagic;
            alg_widget_on_measure(self, [](alg_widget widget, float width, void*) -> alg_size {
                auto size = alg_image_size(algui_image_view_image(widget));
                if (width > 0 && width < size.w) {
                    size.h *= width / size.w;
                    size.w = width;
                }
                return size;
            }, nullptr);
            s->single = 0;
            for (int32_t i = 0; i < kMaxSlides; ++i) s->slides[i] = 0;
            s->count = 0;
            s->index = 0;
            s->hover = -1;
            s->on_change = nullptr;
            s->change_user = nullptr;
            return 1;

        case ALG_WE_PAINT: {
            alg_canvas* canvas = info->canvas;
            if (canvas == nullptr) return 0;
            const alg_rect b = alg_widget_get_bounds(self);
            const alg_color bg = alg_widget_style_color(self, ALGUI_STYLE_IMAGE_BG,
                                                        alg_color{0, 0, 0, 0}, ALG_STYLE_ANY_STATE);
            if (bg.a > 0) alg_canvas_fill_rect(canvas, &b, bg);
            alg_rect ir{};
            if (iv_image_rect(self, *s, &ir) != 0) {
                // 裁剪超出控件矩形的图像。
                const bool need_clip = ir.x < b.x || ir.y < b.y || ir.x + ir.w > b.x + b.w ||
                                       ir.y + ir.h > b.y + b.h;
                if (need_clip) alg_canvas_push_clip_rect(canvas, &b);
                alg_canvas_draw_image_rect(canvas, iv_current(*s), &ir, nullptr, 255);
                if (need_clip) alg_canvas_pop_clip(canvas);
            }
            // 单图模式的边框
            const alg_color bd = alg_widget_style_color(self, ALGUI_STYLE_IMAGE_BORDER,
                                                        alg_color{0, 0, 0, 0}, ALG_STYLE_ANY_STATE);
            if (bd.a > 0 && !iv_is_slides(*s)) {
                const alg_rect t{b.x, b.y, b.w, 1.0f};
                const alg_rect bo{b.x, b.y + b.h - 1.0f, b.w, 1.0f};
                const alg_rect l{b.x, b.y, 1.0f, b.h};
                const alg_rect r{b.x + b.w - 1.0f, b.y, 1.0f, b.h};
                alg_canvas_fill_rect(canvas, &t, bd);
                alg_canvas_fill_rect(canvas, &bo, bd);
                alg_canvas_fill_rect(canvas, &l, bd);
                alg_canvas_fill_rect(canvas, &r, bd);
            }
            // 幻灯片模式的箭头 + 圆点
            if (iv_is_slides(*s)) {
                const alg_color mk = alg_widget_style_color(self, ALGUI_STYLE_IMAGE_MARK,
                                                            alg_color{120, 126, 136, 200},
                                                            ALG_STYLE_ANY_STATE);
                const alg_color mk_on = alg_widget_style_color(self, ALGUI_STYLE_IMAGE_MARK_ON,
                                                               alg_color{58, 123, 213, 255},
                                                               ALG_STYLE_ANY_STATE);
                for (int32_t k = 0; k < 2; ++k) {
                    alg_rect ar{};
                    if (iv_arrow_rect(self, *s, k, &ar) != 0) {
                        iv_triangle(canvas, ar, k == 0, s->hover == (k == 0 ? -2 : -3) ? mk_on : mk);
                    }
                }
                for (int32_t i = 0; i < s->count; ++i) {
                    alg_rect dr{};
                    if (iv_dot_rect(self, *s, i, &dr) != 0) {
                        iv_dot(canvas, dr, (i == s->index || s->hover == i) ? mk_on : mk);
                    }
                }
            }
            return 1;
        }

        case ALG_WE_KEY_DOWN:
            // ←/→ 翻页（只有幻灯片模式有意义）；与选择夹同一套键位
            if (!iv_is_slides(*s)) return 0;
            if (info->key == ALG_KEY_LEFT) {
                algui_image_view_prev(self);
                return 1;
            }
            if (info->key == ALG_KEY_RIGHT) {
                algui_image_view_next(self);
                return 1;
            }
            return 0;

        case ALG_WE_POINTER_DOWN: {
            if (!iv_is_slides(*s)) return 0;
            const alg_rect b = alg_widget_get_bounds(self);
            const int32_t h = algui_image_view_hit(self, b.x + info->x, b.y + info->y);
            if (h == -2) {
                algui_image_view_prev(self);
                return 1;
            }
            if (h == -3) {
                algui_image_view_next(self);
                return 1;
            }
            if (h >= 0) {
                // 点圆点 = 直接跳（用户动作 ⇒ 发回调）
                if (h != s->index) {
                    s->index = h;
                    alg_widget_invalidate(self);
                    if (s->on_change != nullptr) s->on_change(self, s->index, s->change_user);
                }
                return 1;
            }
            return 0;
        }

        case ALG_WE_POINTER_MOVE: {
            if (!iv_is_slides(*s)) return 0;
            const alg_rect b = alg_widget_get_bounds(self);
            const int32_t h = algui_image_view_hit(self, b.x + info->x, b.y + info->y);
            if (h != s->hover) {
                s->hover = h;
                alg_widget_invalidate(self);
            }
            return h >= -3 && h != -1 ? 1 : 0;
        }

        case ALG_WE_POINTER_LEAVE:
            if (s->hover != -1) {
                s->hover = -1;
                alg_widget_invalidate(self);
            }
            return 0;

        case ALG_WE_CURSOR_QUERY: {
            // 箭头和圆点区域使用手形光标。
            if (!iv_is_slides(*s)) return 0;
            const alg_rect b = alg_widget_get_bounds(self);
            const int32_t h = algui_image_view_hit(self, b.x + info->x, b.y + info->y);
            return (h >= -3 && h != -1) ? static_cast<int32_t>(ALG_CURSOR_HAND) : 0;
        }

        default:
            return 0;
    }
}

alg_widget ALG_CALL algui_image_view_create(alg_widget parent, const alg_rect* rect) {
    if (parent == 0 || rect == 0) return 0;
    return alg_widget_create_ex(parent, ALGUI_CLASS_IMAGE_VIEW, rect);
}

void ALG_CALL algui_image_view_set(alg_widget widget, alg_image image) {
    ImageViewState* s = iv_of(widget);
    if (s == nullptr) return;
    // 切回单图模式（并把幻灯片清掉 —— 两模式互斥）
    s->single = image;
    s->count = 0;
    s->index = 0;
    s->hover = -1;
    alg_widget_invalidate(widget);
}

alg_image ALG_CALL algui_image_view_image(alg_widget widget) {
    ImageViewState* s = iv_of(widget);
    return s == 0 ? 0 : s->single;
}

int32_t ALG_CALL algui_image_view_set_images(alg_widget widget, alg_image const* images,
                                             int32_t n) {
    ImageViewState* s = iv_of(widget);
    if (s == nullptr) return 0;
    s->single = 0;                       // 切幻灯片模式
    if (images == nullptr || n <= 0) {
        s->count = 0;
        s->index = 0;
        alg_widget_invalidate(widget);
        return 0;
    }
    if (n > kMaxSlides) n = kMaxSlides;        // 上限就是状态块里的数组大小
    for (int32_t i = 0; i < n; ++i) s->slides[i] = images[i];
    for (int32_t i = n; i < kMaxSlides; ++i) s->slides[i] = 0;
    s->count = n;
    if (s->index >= n) s->index = n - 1;
    if (s->index < 0) s->index = 0;
    s->hover = -1;
    alg_widget_invalidate(widget);
    return n;
}

int32_t ALG_CALL algui_image_view_count(alg_widget widget) {
    ImageViewState* s = iv_of(widget);
    return s == nullptr ? 0 : s->count;
}

int32_t ALG_CALL algui_image_view_index(alg_widget widget) {
    ImageViewState* s = iv_of(widget);
    return s == nullptr ? -1 : s->index;
}

void ALG_CALL algui_image_view_set_index(alg_widget widget, int32_t index) {
    ImageViewState* s = iv_of(widget);
    if (s == nullptr || index < 0 || index >= s->count) return;
    if (index == s->index) return;             // 同值不重绘
    s->index = index;
    alg_widget_invalidate(widget);
    // 程序化切换图片时不触发用户操作回调。
}

void ALG_CALL algui_image_view_next(alg_widget widget) {
    ImageViewState* s = iv_of(widget);
    if (s == nullptr || s->count <= 1) return;
    s->index = (s->index + 1) % s->count;      // 循环
    alg_widget_invalidate(widget);
    if (s->on_change != nullptr) s->on_change(widget, s->index, s->change_user);
}

void ALG_CALL algui_image_view_prev(alg_widget widget) {
    ImageViewState* s = iv_of(widget);
    if (s == nullptr || s->count <= 1) return;
    s->index = (s->index + s->count - 1) % s->count;
    alg_widget_invalidate(widget);
    if (s->on_change != nullptr) s->on_change(widget, s->index, s->change_user);
}

int32_t ALG_CALL algui_image_view_image_rect(alg_widget widget, alg_rect* out_rect) {
    ImageViewState* s = iv_of(widget);
    if (s == nullptr || out_rect == nullptr) return 0;
    return iv_image_rect(widget, *s, out_rect);
}

int32_t ALG_CALL algui_image_view_dot_rect(alg_widget widget, int32_t index, alg_rect* out_rect) {
    ImageViewState* s = iv_of(widget);
    if (s == nullptr || out_rect == nullptr) return 0;
    return iv_dot_rect(widget, *s, index, out_rect);
}

int32_t ALG_CALL algui_image_view_arrow_rect(alg_widget widget, int32_t which,
                                             alg_rect* out_rect) {
    ImageViewState* s = iv_of(widget);
    if (s == nullptr || out_rect == nullptr) return 0;
    return iv_arrow_rect(widget, *s, which, out_rect);
}

int32_t ALG_CALL algui_image_view_hit(alg_widget widget, float x, float y) {
    ImageViewState* s = iv_of(widget);
    if (s == nullptr || !iv_is_slides(*s)) return -1;
    // 箭头优先于分页指示器。
    for (int32_t k = 0; k < 2; ++k) {
        alg_rect ar{};
        if (iv_arrow_rect(widget, *s, k, &ar) == 0) continue;
        if (x >= ar.x && x <= ar.x + ar.w && y >= ar.y && y <= ar.y + ar.h) {
            return k == 0 ? -2 : -3;
        }
    }
    for (int32_t i = 0; i < s->count; ++i) {
        alg_rect dr{};
        if (iv_dot_rect(widget, *s, i, &dr) == 0) continue;
        if (x >= dr.x && x <= dr.x + dr.w && y >= dr.y && y <= dr.y + dr.h) return i;
    }
    return -1;
}

void ALG_CALL algui_image_view_on_change(alg_widget widget, algui_image_view_change_fn fn,
                                         void* user) {
    ImageViewState* s = iv_of(widget);
    if (s == nullptr) return;
    s->on_change = fn;
    s->change_user = user;
}

int32_t algui_image_view_ctl_register_self(alg_engine engine) {
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = ALGUI_CLASS_IMAGE_VIEW;
    cls.user_data_size = static_cast<uint32_t>(sizeof(ImageViewState));
    // 可交互（点箭头/圆点）+ 可聚焦（←→ 翻页）
    cls.flags = ALG_WCF_INTERACTIVE | ALG_WCF_FOCUSABLE;
    cls.cursor = ALG_CURSOR_ARROW;   // 默认箭头；箭头/圆点上由 CURSOR_QUERY 回 HAND
    cls.proc = &iv_proc;
    cls.user = nullptr;
    return alg_widget_class_register(engine, &cls) ? 1 : 0;
}
