#pragma once

#include <algui/algui.h>

#include <cmath>

namespace {

// 起点圆角、终点直角的进度填充。
void fill_round_start(alg_canvas* canvas, const alg_rect& r, float radius, alg_color c,
                      bool /*vertical*/) {
    // 用外框裁剪填充区域。直接给短填充条设置圆角会使半径随进度变化。
    alg_canvas_push_clip_round_rect(canvas, &r, radius);
    alg_canvas_fill_rect(canvas, &r, c);
    alg_canvas_pop_clip(canvas);
}

// 用内外两条轮廓组成可填充的勾号。
int tick_polygon(const alg_rect& box, int32_t& out_count, alg_point out[6], float stroke_points) {
    const float ax = 0.20f, ay = 0.50f;      // 起笔
    const float bx = 0.42f, by = 0.70f;      // 拐点
    const float cx = 0.80f, cy = 0.28f;      // 末端（长臂朝右上）
    const float half = stroke_points * 0.5f;

    auto normal = [](float dx, float dy, float half_width) {
        const float len = std::sqrt(dx * dx + dy * dy);
        if (len <= 0.0001f) return alg_point{0.0f, 0.0f};
        return alg_point{-dy / len * half_width, dx / len * half_width};
    };
    const alg_point n1 = normal(bx - ax, by - ay, half);
    const alg_point n2 = normal(cx - bx, cy - by, half);

    const alg_point local[6] = {
        {ax + n1.x, ay + n1.y}, {bx + n1.x, by + n1.y}, {cx + n2.x, cy + n2.y},
        {cx - n2.x, cy - n2.y}, {bx - n2.x, by - n2.y}, {ax - n1.x, ay - n1.y},
    };
    for (int i = 0; i < 6; ++i) {
        out[i].x = box.x + local[i].x * box.w;
        out[i].y = box.y + local[i].y * box.h;
    }
    out_count = 6;
    return 6;
}

/// 现代 Fluent 6 点勾选号（复用 tick_polygon，替换各控件的 3 点实心楔形）。
inline void draw_fluent_tick(alg_canvas* canvas, const alg_rect& box, alg_color color,
                             float stroke_norm = 0.14f) {
    if (canvas == nullptr || color.a == 0 || box.w <= 2.0f || box.h <= 2.0f) return;
    alg_point pts[6]{};
    int32_t count = 0;
    tick_polygon(box, count, pts, stroke_norm);
    alg_canvas_fill_polygon(canvas, pts, count, color);
}

/// 画一条带线宽的旋转线段（4 顶点矩形多边形，纯 alg_canvas_fill_polygon 实现）。
inline void draw_fluent_segment(alg_canvas* canvas, float x0, float y0, float x1, float y1,
                                float stroke_w, alg_color color) {
    if (canvas == nullptr || color.a == 0 || stroke_w <= 0.0f) return;
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len <= 0.001f) return;
    const float half = stroke_w * 0.5f;
    const float nx = -dy / len * half;
    const float ny = dx / len * half;
    const alg_point quad[4] = {
        {x0 + nx, y0 + ny},
        {x1 + nx, y1 + ny},
        {x1 - nx, y1 - ny},
        {x0 - nx, y0 - ny},
    };
    alg_canvas_fill_polygon(canvas, quad, 4, color);
}

/// 现代 Fluent 6 点抗锯齿空心折线箭头（dir: 0 左 ‹, 1 右 ›, 2 上 ∧, 3 下 ∨）。
inline void draw_fluent_chevron(alg_canvas* canvas, float cx, float cy, int32_t dir,
                                float arm, float stroke_w, alg_color color) {
    if (canvas == nullptr || color.a == 0 || arm <= 0.5f) return;
    const float hw = arm;
    const float hh = arm * 0.54f;
    const float th = stroke_w > 0.0f ? stroke_w : 1.3f;
    const float off = th * 0.70710678f;
    // 在局部坐标系定义朝下 ∨（顶点在下），再按 dir 旋转 0/90/180/270°
    const alg_point down_local[6] = {
        {-hw, -hh + th * 0.25f},
        {0.0f, hh + th * 0.25f},
        {hw, -hh + th * 0.25f},
        {hw - off, -hh - off + th * 0.25f},
        {0.0f, hh - th + th * 0.25f},
        {-hw + off, -hh - off + th * 0.25f},
    };
    alg_point pts[6]{};
    for (int i = 0; i < 6; ++i) {
        const float lx = down_local[i].x;
        const float ly = down_local[i].y;
        if (dir == 3) {          // 下 ∨
            pts[i] = {cx + lx, cy + ly};
        } else if (dir == 2) {   // 上 ∧
            pts[i] = {cx + lx, cy - ly};
        } else if (dir == 1) {   // 右 ›
            pts[i] = {cx + ly, cy + lx};
        } else {                 // 左 ‹ (dir == 0)
            pts[i] = {cx - ly, cy + lx};
        }
    }
    alg_canvas_fill_polygon(canvas, pts, 6, color);
}

/// 标签页和停靠栏共用的关闭图标。
inline void draw_fluent_cross(alg_canvas* canvas, float cx, float cy, float half_arm,
                              float stroke_w, alg_color color) {
    if (canvas == nullptr || color.a == 0 || half_arm <= 1.0f) return;
    const float sw = stroke_w > 0.0f ? stroke_w : 1.15f;
    const float x0 = cx - half_arm;
    const float y0 = cy - half_arm;
    const float x1 = cx + half_arm;
    const float y1 = cy + half_arm;
    draw_fluent_segment(canvas, x0, y0, x1, y1, sw, color);
    draw_fluent_segment(canvas, x1, y0, x0, y1, sw, color);
}

// 按固定状态绘制图钉。
inline void draw_fluent_pin(alg_canvas* canvas, float cx, float cy, bool pinned, alg_color color) {
    if (canvas == nullptr || color.a == 0) return;
    auto xf = [&](float lx, float ly) -> alg_point {
        return pinned ? alg_point{cx + lx, cy + ly} : alg_point{cx + ly, cy - lx};
    };
    auto seg = [&](float x0, float y0, float x1, float y1, float w) {
        const alg_point a = xf(x0, y0);
        const alg_point b = xf(x1, y1);
        draw_fluent_segment(canvas, a.x, a.y, b.x, b.y, w, color);
    };
    // 顶部横帽 + 两侧空心针筒壁 + 下沿横翼 + 底部针尖
    seg(-3.2f, -4.6f, 3.2f, -4.6f, 1.2f);
    seg(-2.3f, -4.6f, -2.3f, 0.8f, 1.15f);
    seg(2.3f, -4.6f, 2.3f, 0.8f, 1.15f);
    seg(-4.4f, 0.8f, 4.4f, 0.8f, 1.25f);
    seg(0.0f, 0.8f, 0.0f, 5.2f, 1.2f);
}

} // namespace
