// Skia 后端：Canvas 绘图原语、渐变、路径、变换栈、裁剪与滤镜图层。
#include "backend/skia/skia_backend_internal.h"

#include "include/core/SkBlurTypes.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkImageFilter.h"
#include "include/core/SkM44.h"
#include "include/core/SkMaskFilter.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkPathEffect.h"
#include "include/effects/SkDashPathEffect.h"
#include "include/effects/SkGradient.h"
#include "include/effects/SkImageFilters.h"
#include "include/effects/SkTrimPathEffect.h"

namespace alg::skia_detail {
namespace {

SkPath build_sk_path(const PathCmd* cmds, int32_t count, FillRule rule) {
    SkPathBuilder builder;
    builder.setFillType(rule == FillRule::EvenOdd ? SkPathFillType::kEvenOdd
                                                  : SkPathFillType::kWinding);
    for (int32_t i = 0; i < count; ++i) {
        const PathCmd& cmd = cmds[i];
        switch (static_cast<PathOp>(cmd.op)) {
            case PathOp::MoveTo:
                builder.moveTo(cmd.x0, cmd.y0);
                break;
            case PathOp::LineTo:
                builder.lineTo(cmd.x0, cmd.y0);
                break;
            case PathOp::QuadTo:
                builder.quadTo(cmd.x0, cmd.y0, cmd.x1, cmd.y1);
                break;
            case PathOp::CubicTo:
                builder.cubicTo(cmd.x0, cmd.y0, cmd.x1, cmd.y1, cmd.x2, cmd.y2);
                break;
            case PathOp::ArcTo:
                if (cmd.x1 > 0.0f && cmd.y1 > 0.0f) {
                    builder.arcTo(SkRect::MakeXYWH(cmd.x0, cmd.y0, cmd.x1, cmd.y1),
                                  cmd.x2, cmd.y2, /*forceMoveTo=*/false);
                }
                break;
            case PathOp::Close:
                builder.close();
                break;
        }
    }
    return builder.snapshot();
}

} // namespace

void SkiaSurface::clear(Color c) {
    if (!surface_) return;
    surface_->getCanvas()->clear(to_sk(c));
}

void SkiaSurface::fill_rect(const RectF& r, Color c) {
    if (!surface_ || empty(r)) return;
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(to_sk(c));
    surface_->getCanvas()->drawRect(to_sk(r), p);
}

void SkiaSurface::fill_round_rect(const RectF& r, float radius, Color c) {
    if (!surface_ || empty(r)) return;
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(to_sk(c));
    surface_->getCanvas()->drawRRect(to_rrect(r, radius), p);
}

void SkiaSurface::stroke_rect(const RectF& r, Color c, float width) {
    if (!surface_ || empty(r)) return;
    SkPaint p;
    p.setAntiAlias(true);
    p.setStyle(SkPaint::kStroke_Style);
    p.setStrokeWidth(width > 0.0f ? width : 1.0f);
    p.setColor(to_sk(c));
    // 与 D2D 的 DrawRectangle 一致：线以矩形边为中心铺
    surface_->getCanvas()->drawRect(to_sk(r), p);
}

void SkiaSurface::stroke_round_rect(const RectF& r, float radius, Color c, float width) {
    if (!surface_ || empty(r)) return;
    SkPaint p;
    p.setAntiAlias(true);
    p.setStyle(SkPaint::kStroke_Style);
    p.setStrokeWidth(width > 0.0f ? width : 1.0f);
    p.setColor(to_sk(c));
    surface_->getCanvas()->drawRRect(to_rrect(r, radius), p);
}

void SkiaSurface::fill_round_rect_gradient(const RectF& r, float radius, Color begin, Color end,
                                           bool horizontal) {
    if (!surface_ || empty(r)) return;
    const SkColor4f colors[2] = {to_sk4f(begin), to_sk4f(end)};
    const float positions[2] = {0.0f, 1.0f};
    const SkPoint pts[2] = {
        SkPoint::Make(r.x, r.y),
        horizontal ? SkPoint::Make(r.x + r.w, r.y) : SkPoint::Make(r.x, r.y + r.h)};

    const SkGradient grad(
        SkGradient::Colors(SkSpan<const SkColor4f>(colors, 2), SkSpan<const float>(positions, 2),
                           SkTileMode::kClamp),
        SkGradient::Interpolation{});
    sk_sp<SkShader> shader = SkShaders::LinearGradient(pts, grad);
    if (!shader) return;

    SkPaint p;
    p.setAntiAlias(true);
    p.setShader(std::move(shader));
    surface_->getCanvas()->drawRRect(to_rrect(r, radius), p);
}

/// 末色标位置取 1.0。Skia 直接按位置插值，末色标提前结束时与 Direct2D 的结果可能不同。
void SkiaSurface::fill_round_rect_gradient_stops(const RectF& r, float radius,
                                                 const float* positions, const Color* colors,
                                                 int32_t n_stops, float x0, float y0, float x1,
                                                 float y1, bool extend_wrap) {
    if (!surface_ || empty(r) || positions == nullptr || colors == nullptr || n_stops < 2) return;
    if (x0 == x1 && y0 == y1) return;      // 两点重合：没有轴

    std::vector<SkColor4f> sk_colors;
    sk_colors.reserve(static_cast<size_t>(n_stops));
    for (int32_t i = 0; i < n_stops; ++i) sk_colors.push_back(to_sk4f(colors[i]));

    const SkPoint pts[2] = {SkPoint::Make(x0, y0), SkPoint::Make(x1, y1)};
    const SkGradient grad(
        SkGradient::Colors(SkSpan<const SkColor4f>(sk_colors.data(), sk_colors.size()),
                           SkSpan<const float>(positions, static_cast<size_t>(n_stops)),
                           extend_wrap ? SkTileMode::kRepeat : SkTileMode::kClamp),
        SkGradient::Interpolation{});
    sk_sp<SkShader> shader = SkShaders::LinearGradient(pts, grad);
    if (!shader) return;

    SkPaint p;
    p.setAntiAlias(true);
    p.setShader(std::move(shader));
    surface_->getCanvas()->drawRRect(to_rrect(r, radius), p);
}

void SkiaSurface::stroke_round_rect_gradient(const RectF& r, float radius, float width,
                                             const float* positions, const Color* colors,
                                             int32_t n_stops, float angle_deg, float glow_sigma) {
    if (!surface_ || empty(r) || colors == nullptr || n_stops < 2) return;
    const float sw = width > 0.0f ? width : 1.0f;
    const float half = sw * 0.5f;
    const RectF sr{r.x + half, r.y + half, std::max(0.0f, r.w - sw), std::max(0.0f, r.h - sw)};
    if (empty(sr)) return;
    const float rad = std::max(0.0f, radius - half);

    std::vector<SkColor4f> sk_colors;
    std::vector<float> sk_pos;
    sk_colors.reserve(static_cast<size_t>(n_stops));
    sk_pos.reserve(static_cast<size_t>(n_stops));
    for (int32_t i = 0; i < n_stops; ++i) {
        sk_colors.push_back(to_sk4f(colors[i]));
        sk_pos.push_back(positions != nullptr
                             ? positions[i]
                             : static_cast<float>(i) / static_cast<float>(n_stops - 1));
    }

    // CSS linear-gradient 角度约定：0deg = 下→上，90deg = 左→右，45deg = 左下→右上
    constexpr float kPi = 3.14159265358979323846f;
    const float theta = (angle_deg - 90.0f) * (kPi / 180.0f);
    const float dx = std::cos(theta);
    const float dy = std::sin(theta);
    const float half_len = std::fabs(dx) * (r.w * 0.5f) + std::fabs(dy) * (r.h * 0.5f);
    const float cx = r.x + r.w * 0.5f;
    const float cy = r.y + r.h * 0.5f;
    const SkPoint pts[2] = {
        SkPoint::Make(cx - dx * half_len, cy - dy * half_len),
        SkPoint::Make(cx + dx * half_len, cy + dy * half_len)};

    const SkGradient grad(
        SkGradient::Colors(SkSpan<const SkColor4f>(sk_colors.data(), sk_colors.size()),
                           SkSpan<const float>(sk_pos.data(), sk_pos.size()),
                           SkTileMode::kClamp),
        SkGradient::Interpolation{});
    sk_sp<SkShader> shader = SkShaders::LinearGradient(pts, grad);
    if (!shader) return;

    const SkRRect rrect = to_rrect(sr, rad);
    if (glow_sigma > 0.0f) {
        SkPaint glow;
        glow.setAntiAlias(true);
        glow.setStyle(SkPaint::kStroke_Style);
        glow.setStrokeWidth(sw + glow_sigma * 0.85f);
        glow.setShader(shader);
        glow.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, glow_sigma));
        glow.setAlphaf(0.75f);
        surface_->getCanvas()->drawRRect(rrect, glow);
    }

    SkPaint p;
    p.setAntiAlias(true);
    p.setStyle(SkPaint::kStroke_Style);
    p.setStrokeWidth(sw);
    p.setShader(std::move(shader));
    surface_->getCanvas()->drawRRect(rrect, p);
}

void SkiaSurface::stroke_round_rect_sweep(const RectF& r, float radius, float width,
                                          const float* positions, const Color* colors,
                                          int32_t n_stops, float angle_deg, float glow_sigma) {
    if (!surface_ || empty(r) || colors == nullptr || n_stops < 2) return;
    const float sw = width > 0.0f ? width : 1.0f;
    const float half = sw * 0.5f;
    const RectF sr{r.x + half, r.y + half, std::max(0.0f, r.w - sw), std::max(0.0f, r.h - sw)};
    if (empty(sr)) return;
    const float rad = std::max(0.0f, radius - half);

    std::vector<SkColor4f> sk_colors;
    std::vector<float> sk_pos;
    sk_colors.reserve(static_cast<size_t>(n_stops));
    sk_pos.reserve(static_cast<size_t>(n_stops));
    for (int32_t i = 0; i < n_stops; ++i) {
        sk_colors.push_back(to_sk4f(colors[i]));
        sk_pos.push_back(positions != nullptr
                             ? positions[i]
                             : static_cast<float>(i) / static_cast<float>(n_stops - 1));
    }

    const SkGradient grad(
        SkGradient::Colors(SkSpan<const SkColor4f>(sk_colors.data(), sk_colors.size()),
                           SkSpan<const float>(sk_pos.data(), sk_pos.size()),
                           SkTileMode::kClamp),
        SkGradient::Interpolation{});

    // 长宽比补偿 + 顺时针旋转：让宽按钮的四条边都能被流光均匀扫过
    const float cx = r.x + r.w * 0.5f;
    const float cy = r.y + r.h * 0.5f;
    const float base = std::max(1.0f, std::min(r.w, r.h));
    SkMatrix lm;
    lm.setRotate(angle_deg);
    lm.postScale(r.w / base, r.h / base);
    lm.postTranslate(cx, cy);

    sk_sp<SkShader> shader = SkShaders::SweepGradient(SkPoint::Make(0.0f, 0.0f), 0.0f, 360.0f,
                                                      grad, &lm);
    if (!shader) return;

    const SkRRect rrect = to_rrect(sr, rad);
    if (glow_sigma > 0.0f) {
        SkPaint glow;
        glow.setAntiAlias(true);
        glow.setStyle(SkPaint::kStroke_Style);
        glow.setStrokeWidth(sw + glow_sigma * 0.85f);
        glow.setShader(shader);
        glow.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, glow_sigma));
        glow.setAlphaf(0.75f);
        surface_->getCanvas()->drawRRect(rrect, glow);
    }

    SkPaint p;
    p.setAntiAlias(true);
    p.setStyle(SkPaint::kStroke_Style);
    p.setStrokeWidth(sw);
    p.setShader(std::move(shader));
    surface_->getCanvas()->drawRRect(rrect, p);
}

void SkiaSurface::fill_ellipse(const RectF& r, Color c) {
    if (!surface_ || empty(r)) return;
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(to_sk(c));
    surface_->getCanvas()->drawOval(to_sk(r), p);
}

/// 径向渐变椭圆：Skia 只有正圆径向渐变，椭圆靠 local matrix 把 y 轴压扁
void SkiaSurface::fill_ellipse_gradient(const RectF& r, Color inner, Color outer) {
    if (!surface_ || empty(r)) return;
    const float rx = r.w * 0.5f;
    const float ry = r.h * 0.5f;
    if (rx <= 0.0f || ry <= 0.0f) return;
    const SkPoint center = SkPoint::Make(r.x + rx, r.y + ry);

    const SkColor4f colors[2] = {to_sk4f(inner), to_sk4f(outer)};
    const float positions[2] = {0.0f, 1.0f};
    const SkGradient grad(
        SkGradient::Colors(SkSpan<const SkColor4f>(colors, 2), SkSpan<const float>(positions, 2),
                           SkTileMode::kClamp),
        SkGradient::Interpolation{});

    // scale(1, ry/rx) 绕椭圆中心做 ⇒ 圆半径 rx 的径向渐变被压成 rx×ry 的椭圆
    SkMatrix lm;
    lm.setAll(1.0f, 0.0f, 0.0f, 0.0f, ry / rx, center.y() * (1.0f - ry / rx), 0.0f, 0.0f, 1.0f);

    sk_sp<SkShader> shader = SkShaders::RadialGradient(center, rx, grad, &lm);
    if (!shader) return;

    SkPaint p;
    p.setAntiAlias(true);
    p.setShader(std::move(shader));
    surface_->getCanvas()->drawOval(to_sk(r), p);
}

void SkiaSurface::fill_ring_sector(const RectF& r, float r_in, float start_deg, float sweep_deg,
                                   Color c) {
    if (!surface_ || empty(r) || c.a == 0 || std::fabs(sweep_deg) <= 1e-4f) return;
    const float rx = r.w * 0.5f;
    const float ry = r.h * 0.5f;
    const float min_r = std::min(rx, ry);
    if (min_r <= 0.0f) return;

    const float clamped_in = std::max(0.0f, r_in);
    if (clamped_in >= min_r - 1e-4f) return;

    const float cx = r.x + rx;
    const float cy = r.y + ry;
    const SkRect outer = to_sk(r);
    const float ratio = clamped_in > 0.0f ? (clamped_in / min_r) : 0.0f;
    const float irx = rx * ratio;
    const float iry = ry * ratio;
    const SkRect inner = SkRect::MakeLTRB(cx - irx, cy - iry, cx + irx, cy + iry);

    SkPathBuilder builder;
    if (std::fabs(sweep_deg) >= 359.99f) {
        builder.addOval(outer, SkPathDirection::kCW);
        if (clamped_in > 0.0f) {
            builder.addOval(inner, SkPathDirection::kCCW);
            builder.setFillType(SkPathFillType::kEvenOdd);
        }
    } else if (clamped_in <= 0.0f) {
        builder.moveTo(cx, cy);
        builder.arcTo(outer, start_deg, sweep_deg, false);
        builder.close();
    } else {
        builder.arcTo(outer, start_deg, sweep_deg, true);
        builder.arcTo(inner, start_deg + sweep_deg, -sweep_deg, false);
        builder.close();
    }

    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(to_sk(c));
    surface_->getCanvas()->drawPath(builder.snapshot(), p);
}

void SkiaSurface::fill_polygon(const PointF* points, int count, Color c) {
    if (!surface_ || points == nullptr || count < 3) return;
    // m153：SkPath 是只读对象，构建要走 SkPathBuilder（moveTo/lineTo 在 builder 上）
    SkPathBuilder builder;
    builder.moveTo(points[0].x, points[0].y);
    for (int i = 1; i < count; ++i) builder.lineTo(points[i].x, points[i].y);
    builder.close();
    const SkPath path = builder.snapshot();

    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(to_sk(c));
    surface_->getCanvas()->drawPath(path, p);
}

void SkiaSurface::fill_path(const PathCmd* cmds, int32_t count, Color c, FillRule rule) {
    if (!surface_ || cmds == nullptr || count <= 0 || c.a == 0) return;
    const SkPath path = build_sk_path(cmds, count, rule);
    if (path.isEmpty()) return;

    SkPaint p;
    p.setAntiAlias(true);
    p.setStyle(SkPaint::kFill_Style);
    p.setColor(to_sk(c));
    surface_->getCanvas()->drawPath(path, p);
}

void SkiaSurface::stroke_path(const PathCmd* cmds, int32_t count, Color c,
                              const PathStrokeStyle& style) {
    if (!surface_ || cmds == nullptr || count <= 0 || c.a == 0) return;
    const SkPath path = build_sk_path(cmds, count, FillRule::Winding);
    if (path.isEmpty()) return;

    sk_sp<SkPathEffect> trim_fx;
    if (style.trim_enable) {
        float t0 = std::clamp(style.trim_start, 0.0f, 1.0f);
        float t1 = std::clamp(style.trim_end, 0.0f, 1.0f);
        if (t0 > t1) std::swap(t0, t1);
        if (!style.trim_inverted) {
            if (t1 - t0 <= 1e-6f) return;
            if (t0 > 1e-6f || t1 < 1.0f - 1e-6f) {
                trim_fx = SkTrimPathEffect::Make(t0, t1, SkTrimPathEffect::Mode::kNormal);
            }
        } else {
            if (t0 <= 1e-6f && t1 >= 1.0f - 1e-6f) return;
            if (t1 - t0 > 1e-6f) {
                trim_fx = SkTrimPathEffect::Make(t0, t1, SkTrimPathEffect::Mode::kInverted);
            }
        }
    }

    sk_sp<SkPathEffect> dash_fx;
    if (style.dash_intervals != nullptr && style.dash_count >= 2) {
        const int32_t n = style.dash_count & ~1;
        float sum = 0.0f;
        bool valid = n >= 2;
        for (int32_t i = 0; i < n && valid; ++i) {
            if (!std::isfinite(style.dash_intervals[i]) || style.dash_intervals[i] < 0.0f) {
                valid = false;
            } else {
                sum += style.dash_intervals[i];
            }
        }
        if (valid && sum > 0.0f) {
            dash_fx = SkDashPathEffect::Make(
                SkSpan<const SkScalar>(style.dash_intervals, static_cast<size_t>(n)),
                style.dash_phase);
        }
    }

    sk_sp<SkPathEffect> combined_fx;
    if (dash_fx && trim_fx) {
        combined_fx = SkPathEffect::MakeCompose(std::move(dash_fx), std::move(trim_fx));
    } else if (dash_fx) {
        combined_fx = std::move(dash_fx);
    } else if (trim_fx) {
        combined_fx = std::move(trim_fx);
    }

    const float sw = style.width > 0.0f ? style.width : 1.0f;
    const SkPaint::Cap cap = style.cap == StrokeCap::Round    ? SkPaint::kRound_Cap
                             : style.cap == StrokeCap::Square ? SkPaint::kSquare_Cap
                                                              : SkPaint::kButt_Cap;
    const SkPaint::Join join = style.join == StrokeJoin::Round   ? SkPaint::kRound_Join
                               : style.join == StrokeJoin::Bevel ? SkPaint::kBevel_Join
                                                                 : SkPaint::kMiter_Join;
    const float miter = style.miter_limit > 0.0f ? style.miter_limit : 4.0f;

    if (style.glow_sigma > 0.0f) {
        SkPaint glow;
        glow.setAntiAlias(true);
        glow.setStyle(SkPaint::kStroke_Style);
        glow.setStrokeWidth(sw + style.glow_sigma * 0.85f);
        glow.setStrokeCap(cap);
        glow.setStrokeJoin(join);
        glow.setStrokeMiter(miter);
        glow.setColor(to_sk(c));
        glow.setAlphaf((static_cast<float>(c.a) / 255.0f) * 0.75f);
        glow.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, style.glow_sigma));
        if (combined_fx) glow.setPathEffect(combined_fx);
        surface_->getCanvas()->drawPath(path, glow);
    }

    SkPaint p;
    p.setAntiAlias(true);
    p.setStyle(SkPaint::kStroke_Style);
    p.setStrokeWidth(sw);
    p.setStrokeCap(cap);
    p.setStrokeJoin(join);
    p.setStrokeMiter(miter);
    p.setColor(to_sk(c));
    if (combined_fx) p.setPathEffect(std::move(combined_fx));
    surface_->getCanvas()->drawPath(path, p);
}

void SkiaSurface::push_clip_path(const PathCmd* cmds, int32_t count, FillRule rule) {
    if (!surface_) return;
    SkCanvas* canvas = surface_->getCanvas();
    canvas->save();
    if (cmds != nullptr && count > 0) {
        const SkPath path = build_sk_path(cmds, count, rule);
        canvas->clipPath(path, SkClipOp::kIntersect, /*doAntiAlias=*/true);
    }
    ++clip_depth_;
}

// 裁剪栈：Skia 的 `save/restore` 天然 LIFO，不需要 D2D 那套"两套 API 一个栈"的记账。
void SkiaSurface::push_clip_rect(const RectF& r) {
    if (!surface_) return;
    SkCanvas* canvas = surface_->getCanvas();
    canvas->save();
    // 与 D2D 的 `D2D1_ANTIALIAS_MODE_ALIASED` 一致：正文/矩形裁剪是硬边
    canvas->clipRect(to_sk(r), SkClipOp::kIntersect, /*doAntiAlias=*/false);
    ++clip_depth_;
}

void SkiaSurface::push_clip_round_rect(const RectF& r, float radius) {
    if (!surface_) return;
    SkCanvas* canvas = surface_->getCanvas();
    canvas->save();
    canvas->clipRRect(to_rrect(r, radius), SkClipOp::kIntersect, /*doAntiAlias=*/true);
    ++clip_depth_;
}

void SkiaSurface::push_translation(float x, float y) {
    if (!surface_) return;
    SkCanvas* canvas = surface_->getCanvas();
    canvas->save();
    canvas->translate(x, y);
    ++clip_depth_;
}

void SkiaSurface::push_rotation(float angle_deg, float cx, float cy) {
    if (!surface_) return;
    SkCanvas* canvas = surface_->getCanvas();
    canvas->save();
    canvas->rotate(angle_deg, cx, cy);
    ++clip_depth_;
}

void SkiaSurface::push_scale(float sx, float sy, float cx, float cy) {
    if (!surface_) return;
    SkCanvas* canvas = surface_->getCanvas();
    canvas->save();
    if (cx != 0.0f || cy != 0.0f) canvas->translate(cx, cy);
    canvas->scale(sx, sy);
    if (cx != 0.0f || cy != 0.0f) canvas->translate(-cx, -cy);
    ++clip_depth_;
}

void SkiaSurface::push_skew(float skew_x, float skew_y, float cx, float cy) {
    if (!surface_) return;
    SkCanvas* canvas = surface_->getCanvas();
    canvas->save();
    if (cx != 0.0f || cy != 0.0f) canvas->translate(cx, cy);
    canvas->skew(skew_x, skew_y);
    if (cx != 0.0f || cy != 0.0f) canvas->translate(-cx, -cy);
    ++clip_depth_;
}

void SkiaSurface::push_perspective_3d(const Transform3D& desc) {
    if (!surface_) return;
    SkCanvas* canvas = surface_->getCanvas();
    canvas->save();

    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
    // Skia 右手系：+X 右、+Y 下、+Z 指向屏幕里面（远离观察者）。
    // 透视矩阵令 w' = 1 + z/d：z > 0（越远）投影缩小，与 CSS perspective(d) 视觉一致。
    SkM44 persp;
    if (desc.perspective > 0.0f && std::isfinite(desc.perspective)) {
        persp.setRC(3, 2, 1.0f / std::max(desc.perspective, 1.0f));
    }

    // 符号与 CSS rotateX / rotateY / rotateZ / translateZ 保持一致：
    //   rotate_x > 0：顶边向屏内后仰、底边前翘
    //   rotate_y > 0：右边向屏内后转、左边前转
    //   rotate_z > 0：顺时针旋转
    //   translate_z > 0：向观察者靠近（放大）
    const SkM44 rx = SkM44::Rotate({1.0f, 0.0f, 0.0f}, -desc.rotate_x_deg * kDegToRad);
    const SkM44 ry = SkM44::Rotate({0.0f, 1.0f, 0.0f}, -desc.rotate_y_deg * kDegToRad);
    const SkM44 rz = SkM44::Rotate({0.0f, 0.0f, 1.0f}, desc.rotate_z_deg * kDegToRad);
    const SkM44 tr = SkM44::Translate(desc.translate_x, desc.translate_y, -desc.translate_z);
    const SkM44 total = SkM44::Translate(desc.cx, desc.cy, 0.0f) * persp * tr * rz * ry * rx *
                        SkM44::Translate(-desc.cx, -desc.cy, 0.0f);
    canvas->concat(total);
    ++clip_depth_;
}

void SkiaSurface::push_matrix_44(const float row_major_16[16]) {
    if (!surface_) return;
    SkCanvas* canvas = surface_->getCanvas();
    canvas->save();
    if (row_major_16 != nullptr) {
        canvas->concat(SkM44::RowMajor(row_major_16));
    }
    ++clip_depth_;
}

void SkiaSurface::push_opacity(float alpha, const RectF* bounds) {
    if (!surface_) return;
    SkCanvas* canvas = surface_->getCanvas();
    SkRect sk_bounds;
    const SkRect* bp = nullptr;
    if (bounds != nullptr) {
        sk_bounds = to_sk(*bounds);
        bp = &sk_bounds;
    }
    canvas->saveLayerAlphaf(bp, std::clamp(alpha, 0.0f, 1.0f));
    ++clip_depth_;
}

void SkiaSurface::push_filter_layer(const RectF* bounds, const LayerFilterStyle& filter) {
    if (!surface_) return;
    SkCanvas* canvas = surface_->getCanvas();
    const bool is_backdrop = (filter.flags & kFilterBackdrop) != 0;

    sk_sp<SkImageFilter> chain;
    if ((filter.flags & kFilterBlur) != 0) {
        const float sx = std::max(0.0f, filter.blur_sigma_x);
        const float sy = filter.blur_sigma_y > 0.0f ? filter.blur_sigma_y : sx;
        if (sx > 0.0f || sy > 0.0f) {
            chain = SkImageFilters::Blur(
                sx, sy, is_backdrop ? SkTileMode::kClamp : SkTileMode::kDecal, std::move(chain));
        }
    }
    if ((filter.flags & kFilterColorMatrix) != 0) {
        if (sk_sp<SkColorFilter> cf = SkColorFilters::Matrix(filter.color_matrix)) {
            chain = SkImageFilters::ColorFilter(std::move(cf), std::move(chain));
        }
    }
    if (!is_backdrop) {
        if ((filter.flags & kFilterDropShadowOnly) != 0) {
            const float sx = std::max(0.0f, filter.shadow_sigma_x);
            const float sy = filter.shadow_sigma_y > 0.0f ? filter.shadow_sigma_y : sx;
            chain = SkImageFilters::DropShadowOnly(filter.shadow_dx, filter.shadow_dy, sx, sy,
                                                   to_sk(filter.shadow_color), std::move(chain));
        } else if ((filter.flags & kFilterDropShadow) != 0) {
            const float sx = std::max(0.0f, filter.shadow_sigma_x);
            const float sy = filter.shadow_sigma_y > 0.0f ? filter.shadow_sigma_y : sx;
            chain = SkImageFilters::DropShadow(filter.shadow_dx, filter.shadow_dy, sx, sy,
                                               to_sk(filter.shadow_color), std::move(chain));
        }
    }

    SkRect sk_bounds;
    const SkRect* bp = nullptr;
    if (bounds != nullptr) {
        sk_bounds = to_sk(*bounds);
        bp = &sk_bounds;
    }

    SkPaint layer_paint;
    const bool has_alpha = (filter.flags & kFilterOpacity) != 0;
    if (has_alpha) {
        layer_paint.setAlphaf(std::clamp(filter.opacity, 0.0f, 1.0f));
    }

    if (is_backdrop) {
        const SkCanvas::SaveLayerRec rec(bp, has_alpha ? &layer_paint : nullptr, chain.get(),
                                         SkTileMode::kClamp, nullptr, 0);
        canvas->saveLayer(rec);
    } else {
        const bool has_filter = (chain != nullptr);
        if (has_filter) layer_paint.setImageFilter(std::move(chain));
        canvas->saveLayer(bp, (has_filter || has_alpha) ? &layer_paint : nullptr);
    }
    ++clip_depth_;
}

void SkiaSurface::draw_round_rect_shadow(const RectF& r, float radius, float dx, float dy,
                                         float blur_sigma, float spread, Color c) {
    if (!surface_ || c.a == 0) return;
    const RectF sr{r.x + dx - spread, r.y + dy - spread, r.w + spread * 2.0f, r.h + spread * 2.0f};
    if (empty(sr)) return;
    const float rad = std::max(0.0f, radius + spread);

    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(to_sk(c));
    if (blur_sigma > 0.0f) {
        p.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, blur_sigma));
    }
    surface_->getCanvas()->drawRRect(to_rrect(sr, rad), p);
}

void SkiaSurface::pop_clip() {
    if (!surface_ || clip_depth_ <= 0) return;
    surface_->getCanvas()->restore();
    --clip_depth_;
}

} // namespace alg::skia_detail
