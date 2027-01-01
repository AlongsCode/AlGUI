// Windows Direct2D 后端：Canvas 绘图、几何路径、变换栈、裁剪与滤镜图层。
#include "backend/d2d/d2d_backend_internal.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace alg::d2d_detail {
namespace {

ComPtr<ID2D1PathGeometry> build_d2d_path(ID2D1Factory1* factory, const PathCmd* cmds,
                                         int32_t count, FillRule rule, bool filled) {
    if (factory == nullptr || cmds == nullptr || count <= 0) return {};
    ComPtr<ID2D1PathGeometry> geom;
    if (FAILED(factory->CreatePathGeometry(&geom))) return {};
    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(geom->Open(&sink))) return {};

    sink->SetFillMode(rule == FillRule::EvenOdd ? D2D1_FILL_MODE_ALTERNATE
                                                : D2D1_FILL_MODE_WINDING);
    const D2D1_FIGURE_BEGIN fig_begin =
        filled ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW;
    bool in_figure = false;
    auto ensure_figure = [&](D2D1_POINT_2F pt) {
        if (!in_figure) {
            sink->BeginFigure(pt, fig_begin);
            in_figure = true;
        }
    };

    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
    for (int32_t i = 0; i < count; ++i) {
        const PathCmd& cmd = cmds[i];
        switch (static_cast<PathOp>(cmd.op)) {
            case PathOp::MoveTo:
                if (in_figure) sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->BeginFigure(D2D1::Point2F(cmd.x0, cmd.y0), fig_begin);
                in_figure = true;
                break;
            case PathOp::LineTo:
                ensure_figure(D2D1::Point2F(0.0f, 0.0f));
                sink->AddLine(D2D1::Point2F(cmd.x0, cmd.y0));
                break;
            case PathOp::QuadTo:
                ensure_figure(D2D1::Point2F(0.0f, 0.0f));
                sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(
                    D2D1::Point2F(cmd.x0, cmd.y0), D2D1::Point2F(cmd.x1, cmd.y1)));
                break;
            case PathOp::CubicTo:
                ensure_figure(D2D1::Point2F(0.0f, 0.0f));
                sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(cmd.x0, cmd.y0),
                                                    D2D1::Point2F(cmd.x1, cmd.y1),
                                                    D2D1::Point2F(cmd.x2, cmd.y2)));
                break;
            case PathOp::ArcTo: {
                if (cmd.x1 <= 0.0f || cmd.y1 <= 0.0f || std::fabs(cmd.y2) <= 1e-4f) break;
                const float rx = cmd.x1 * 0.5f;
                const float ry = cmd.y1 * 0.5f;
                const float cx = cmd.x0 + rx;
                const float cy = cmd.y0 + ry;
                const float a0 = cmd.x2 * kDegToRad;
                const D2D1_POINT_2F p0 = D2D1::Point2F(cx + rx * std::cos(a0), cy + ry * std::sin(a0));
                if (!in_figure) {
                    sink->BeginFigure(p0, fig_begin);
                    in_figure = true;
                } else {
                    sink->AddLine(p0);
                }
                const float sweep = std::clamp(cmd.y2, -359.99f, 359.99f);
                const float a1 = (cmd.x2 + sweep) * kDegToRad;
                const D2D1_POINT_2F p1 = D2D1::Point2F(cx + rx * std::cos(a1), cy + ry * std::sin(a1));
                const D2D1_SWEEP_DIRECTION dir = sweep >= 0.0f
                                                     ? D2D1_SWEEP_DIRECTION_CLOCKWISE
                                                     : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE;
                const D2D1_ARC_SIZE asz =
                    std::fabs(sweep) > 180.0f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL;
                sink->AddArc(D2D1::ArcSegment(p1, D2D1::SizeF(rx, ry), 0.0f, dir, asz));
                break;
            }
            case PathOp::Close:
                if (in_figure) {
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    in_figure = false;
                }
                break;
        }
    }
    if (in_figure) sink->EndFigure(D2D1_FIGURE_END_OPEN);
    if (FAILED(sink->Close())) return {};
    return geom;
}

} // namespace

bool D2DSurface::set_brush(Color c) {
    if (ctx_ == nullptr) return false;
    if (brush_ == nullptr) {
        if (!backend_.check_device_result(ctx_->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &brush_))) {
            return false;
        }
    }
    brush_->SetColor(to_d2d(c));
    return true;
}

void D2DSurface::clear(Color c) {
    if (ctx_ == nullptr) return;
    ctx_->Clear(to_d2d(c));
}

void D2DSurface::fill_rect(const RectF& r, Color c) {
    if (ctx_ == nullptr || !set_brush(c)) return;
    ctx_->FillRectangle(to_d2d(r), brush_.Get());
}

void D2DSurface::fill_round_rect(const RectF& r, float radius, Color c) {
    if (ctx_ == nullptr || !set_brush(c)) return;
    const float rad = radius > 0.0f ? radius : 0.0f;
    ctx_->FillRoundedRectangle(D2D1::RoundedRect(to_d2d(r), rad, rad), brush_.Get());
}

void D2DSurface::stroke_rect(const RectF& r, Color c, float width) {
    if (ctx_ == nullptr || !set_brush(c)) return;
    ctx_->DrawRectangle(to_d2d(r), brush_.Get(), width > 0.0f ? width : 1.0f);
}

void D2DSurface::stroke_round_rect(const RectF& r, float radius, Color c, float width) {
    if (ctx_ == nullptr || !set_brush(c)) return;
    const float rad = radius > 0.0f ? radius : 0.0f;
    ctx_->DrawRoundedRectangle(D2D1::RoundedRect(to_d2d(r), rad, rad), brush_.Get(),
                               width > 0.0f ? width : 1.0f);
}

void D2DSurface::fill_round_rect_gradient(const RectF& r, float radius, Color begin, Color end,
                                          bool horizontal) {
    if (ctx_ == nullptr) return;
    const D2D1_POINT_2F p0 = D2D1::Point2F(r.x, r.y);
    const D2D1_POINT_2F p1 = horizontal ? D2D1::Point2F(r.x + r.w, r.y)
                                        : D2D1::Point2F(r.x, r.y + r.h);

    D2D1_GRADIENT_STOP stops[2]{};
    stops[0].position = 0.0f;
    stops[0].color = to_d2d(begin);
    stops[1].position = 1.0f;
    stops[1].color = to_d2d(end);

    ComPtr<ID2D1GradientStopCollection> collection;
    if (!backend_.check_device_result(ctx_->CreateGradientStopCollection(stops, 2, &collection))) return;

    ComPtr<ID2D1LinearGradientBrush> gradient;
    if (!backend_.check_device_result(ctx_->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(p0, p1),
                                               collection.Get(), &gradient))) {
        return;
    }

    const float rad = radius > 0.0f ? radius : 0.0f;
    ctx_->FillRoundedRectangle(D2D1::RoundedRect(to_d2d(r), rad, rad), gradient.Get());
}

/// 按调用方提供的位置和颜色创建渐变色标集合。
void D2DSurface::fill_round_rect_gradient_stops(const RectF& r, float radius,
                                                const float* positions, const Color* colors,
                                                int32_t n_stops, float x0, float y0, float x1,
                                                float y1, bool extend_wrap) {
    if (ctx_ == nullptr || positions == nullptr || colors == nullptr || n_stops < 2) return;
    if (x0 == x1 && y0 == y1) return;      // 两点重合：没有轴，画不出渐变

    // 栈上放常见档数（2~8 足够覆盖按钮/hero 卡/柱），超了才上堆。
    // `D2D1_GRADIENT_STOP` 是 POD，直接 memcpy 语义构造，不必逐个字段赋值。
    D2D1_GRADIENT_STOP inline_stops[8];
    std::vector<D2D1_GRADIENT_STOP> heap_stops;
    D2D1_GRADIENT_STOP* stops = inline_stops;
    if (n_stops > 8) {
        heap_stops.resize(static_cast<size_t>(n_stops));
        stops = heap_stops.data();
    }
    for (int32_t i = 0; i < n_stops; ++i) {
        stops[i].position = positions[i];
        stops[i].color = to_d2d(colors[i]);
    }

    // 按 Gamma 2.2 插值，轴外按设置重复或夹取端点颜色。
    ComPtr<ID2D1GradientStopCollection> collection;
    if (!backend_.check_device_result(ctx_->CreateGradientStopCollection(
            stops, static_cast<UINT32>(n_stops), D2D1_GAMMA_2_2,
            extend_wrap ? D2D1_EXTEND_MODE_WRAP : D2D1_EXTEND_MODE_CLAMP, &collection))) {
        return;
    }

    ComPtr<ID2D1LinearGradientBrush> gradient;
    if (!backend_.check_device_result(ctx_->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(x0, y0), D2D1::Point2F(x1, y1)),
            collection.Get(), &gradient))) {
        return;
    }

    const float rad = radius > 0.0f ? radius : 0.0f;
    ctx_->FillRoundedRectangle(D2D1::RoundedRect(to_d2d(r), rad, rad), gradient.Get());
}

void D2DSurface::fill_ellipse(const RectF& r, Color c) {
    if (ctx_ == nullptr || !set_brush(c)) return;
    const D2D1_ELLIPSE ellipse = D2D1::Ellipse(
        D2D1::Point2F(r.x + r.w * 0.5f, r.y + r.h * 0.5f), r.w * 0.5f, r.h * 0.5f);
    ctx_->FillEllipse(ellipse, brush_.Get());
}

/// 径向渐变椭圆：软边涟漪 / 发光（内圈实、外圈透明）
void D2DSurface::fill_ellipse_gradient(const RectF& r, Color inner, Color outer) {
    if (ctx_ == nullptr) return;
    const D2D1_POINT_2F center = D2D1::Point2F(r.x + r.w * 0.5f, r.y + r.h * 0.5f);

    D2D1_GRADIENT_STOP stops[2]{};
    stops[0].position = 0.0f;
    stops[0].color = to_d2d(inner);
    stops[1].position = 1.0f;
    stops[1].color = to_d2d(outer);

    ComPtr<ID2D1GradientStopCollection> collection;
    if (!backend_.check_device_result(ctx_->CreateGradientStopCollection(stops, 2, &collection))) return;

    ComPtr<ID2D1RadialGradientBrush> gradient;
    const D2D1_RADIAL_GRADIENT_BRUSH_PROPERTIES props = D2D1::RadialGradientBrushProperties(
        center, D2D1::Point2F(0.0f, 0.0f), r.w * 0.5f, r.h * 0.5f);
    if (!backend_.check_device_result(ctx_->CreateRadialGradientBrush(props, collection.Get(), &gradient))) return;

    ctx_->FillEllipse(D2D1::Ellipse(center, r.w * 0.5f, r.h * 0.5f), gradient.Get());
}

void D2DSurface::fill_ring_sector(const RectF& r, float r_in, float start_deg, float sweep_deg,
                                  Color c) {
    if (ctx_ == nullptr || c.a == 0 || std::fabs(sweep_deg) <= 1e-4f || !set_brush(c)) return;
    ID2D1Factory1* factory = backend_.factory();
    if (factory == nullptr) return;
    const float rx = r.w * 0.5f;
    const float ry = r.h * 0.5f;
    const float min_r = std::min(rx, ry);
    if (min_r <= 0.0f) return;
    const float clamped_in = std::max(0.0f, r_in);
    if (clamped_in >= min_r - 1e-4f) return;
    const float cx = r.x + rx;
    const float cy = r.y + ry;
    const float ratio = clamped_in > 0.0f ? (clamped_in / min_r) : 0.0f;
    const float irx = rx * ratio;
    const float iry = ry * ratio;

    ComPtr<ID2D1PathGeometry> geom;
    if (FAILED(factory->CreatePathGeometry(&geom))) return;
    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(geom->Open(&sink))) return;

    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
    if (std::fabs(sweep_deg) >= 359.99f) {
        sink->SetFillMode(D2D1_FILL_MODE_ALTERNATE);
        sink->BeginFigure(D2D1::Point2F(cx + rx, cy), D2D1_FIGURE_BEGIN_FILLED);
        sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(cx - rx, cy), D2D1::SizeF(rx, ry), 0.0f,
                                      D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
        sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(cx + rx, cy), D2D1::SizeF(rx, ry), 0.0f,
                                      D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (clamped_in > 0.0f) {
            sink->BeginFigure(D2D1::Point2F(cx + irx, cy), D2D1_FIGURE_BEGIN_FILLED);
            sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(cx - irx, cy), D2D1::SizeF(irx, iry), 0.0f,
                                          D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(cx + irx, cy), D2D1::SizeF(irx, iry), 0.0f,
                                          D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        }
    } else {
        const float a0 = start_deg * kDegToRad;
        const float a1 = (start_deg + sweep_deg) * kDegToRad;
        const D2D1_POINT_2F o0 = D2D1::Point2F(cx + rx * std::cos(a0), cy + ry * std::sin(a0));
        const D2D1_POINT_2F o1 = D2D1::Point2F(cx + rx * std::cos(a1), cy + ry * std::sin(a1));
        const D2D1_SWEEP_DIRECTION dir = sweep_deg >= 0.0f ? D2D1_SWEEP_DIRECTION_CLOCKWISE
                                                           : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE;
        const D2D1_SWEEP_DIRECTION rev = sweep_deg >= 0.0f ? D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE
                                                           : D2D1_SWEEP_DIRECTION_CLOCKWISE;
        const D2D1_ARC_SIZE asz = std::fabs(sweep_deg) > 180.0f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL;
        if (clamped_in <= 0.0f) {
            sink->BeginFigure(D2D1::Point2F(cx, cy), D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine(o0);
            sink->AddArc(D2D1::ArcSegment(o1, D2D1::SizeF(rx, ry), 0.0f, dir, asz));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        } else {
            const D2D1_POINT_2F i0 = D2D1::Point2F(cx + irx * std::cos(a0), cy + iry * std::sin(a0));
            const D2D1_POINT_2F i1 = D2D1::Point2F(cx + irx * std::cos(a1), cy + iry * std::sin(a1));
            sink->BeginFigure(o0, D2D1_FIGURE_BEGIN_FILLED);
            sink->AddArc(D2D1::ArcSegment(o1, D2D1::SizeF(rx, ry), 0.0f, dir, asz));
            sink->AddLine(i1);
            sink->AddArc(D2D1::ArcSegment(i0, D2D1::SizeF(irx, iry), 0.0f, rev, asz));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        }
    }
    if (SUCCEEDED(sink->Close())) {
        ctx_->FillGeometry(geom.Get(), brush_.Get());
    }
}

/// 填充多边形：D2D 的 FillGeometry 需要一个几何对象，所以过一遍工厂建路径。
/// （和圆角裁剪那条路一样，工厂在 D2DBackend 上，这里只是借用。）
void D2DSurface::fill_polygon(const PointF* points, int count, Color c) {
    if (ctx_ == nullptr || points == nullptr || count < 3 || !set_brush(c)) return;
    ID2D1Factory1* factory = backend_.factory();
    if (factory == nullptr) return;

    ComPtr<ID2D1PathGeometry> geometry;
    if (FAILED(factory->CreatePathGeometry(&geometry))) return;
    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(geometry->Open(&sink))) return;

    sink->BeginFigure(D2D1::Point2F(points[0].x, points[0].y), D2D1_FIGURE_BEGIN_FILLED);
    for (int i = 1; i < count; ++i) {
        sink->AddLine(D2D1::Point2F(points[i].x, points[i].y));
    }
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    if (FAILED(sink->Close())) return;

    ctx_->FillGeometry(geometry.Get(), brush_.Get());
}

void D2DSurface::fill_path(const PathCmd* cmds, int32_t count, Color c, FillRule rule) {
    if (ctx_ == nullptr || c.a == 0 || !set_brush(c)) return;
    ComPtr<ID2D1PathGeometry> geom = build_d2d_path(backend_.factory(), cmds, count, rule, true);
    if (!geom) return;
    ctx_->FillGeometry(geom.Get(), brush_.Get());
}

void D2DSurface::stroke_path(const PathCmd* cmds, int32_t count, Color c,
                             const PathStrokeStyle& style) {
    if (ctx_ == nullptr || c.a == 0 || !set_brush(c)) return;
    if (style.trim_enable && !style.trim_inverted &&
        std::clamp(style.trim_end, 0.0f, 1.0f) <= std::clamp(style.trim_start, 0.0f, 1.0f) + 1e-6f) {
        return;
    }
    ComPtr<ID2D1PathGeometry> geom =
        build_d2d_path(backend_.factory(), cmds, count, FillRule::Winding, false);
    if (!geom) return;

    const float sw = style.width > 0.0f ? style.width : 1.0f;
    D2D1_STROKE_STYLE_PROPERTIES props{};
    const D2D1_CAP_STYLE cap = style.cap == StrokeCap::Round    ? D2D1_CAP_STYLE_ROUND
                               : style.cap == StrokeCap::Square ? D2D1_CAP_STYLE_SQUARE
                                                                : D2D1_CAP_STYLE_FLAT;
    props.startCap = cap;
    props.endCap = cap;
    props.dashCap = cap;
    props.lineJoin = style.join == StrokeJoin::Round   ? D2D1_LINE_JOIN_ROUND
                     : style.join == StrokeJoin::Bevel ? D2D1_LINE_JOIN_BEVEL
                                                       : D2D1_LINE_JOIN_MITER;
    props.miterLimit = style.miter_limit > 0.0f ? style.miter_limit : 4.0f;

    std::vector<FLOAT> dashes;
    if (style.dash_intervals != nullptr && style.dash_count >= 2) {
        const int32_t n = style.dash_count & ~1;
        dashes.reserve(static_cast<size_t>(n));
        for (int32_t i = 0; i < n; ++i) {
            dashes.push_back(std::max(0.0f, style.dash_intervals[i]) / sw);
        }
        props.dashStyle = D2D1_DASH_STYLE_CUSTOM;
        props.dashOffset = style.dash_phase / sw;
    } else {
        props.dashStyle = D2D1_DASH_STYLE_SOLID;
    }

    ComPtr<ID2D1StrokeStyle> stroke_style;
    (void)backend_.factory()->CreateStrokeStyle(
        props, dashes.empty() ? nullptr : dashes.data(), static_cast<UINT32>(dashes.size()),
        &stroke_style);

    // 路径截取（Trim）：按总弧长采样 [trim_start, trim_end] 子曲线
    ComPtr<ID2D1PathGeometry> draw_geom = geom;
    if (style.trim_enable) {
        FLOAT total_len = 0.0f;
        if (SUCCEEDED(geom->ComputeLength(nullptr, &total_len)) && total_len > 0.5f) {
            const float t0 = std::clamp(style.trim_start, 0.0f, 1.0f);
            const float t1 = std::clamp(style.trim_end, 0.0f, 1.0f);
            auto append_range = [&](ID2D1GeometrySink* sink, float a, float b) {
                if (b <= a + 1e-5f) return;
                const float d0 = a * total_len;
                const float d1 = b * total_len;
                const int steps = std::clamp(static_cast<int>(std::ceil((d1 - d0) / 2.5f)), 2, 1024);
                D2D1_POINT_2F pt{}, tan{};
                if (FAILED(geom->ComputePointAtLength(d0, nullptr, &pt, &tan))) return;
                sink->BeginFigure(pt, D2D1_FIGURE_BEGIN_HOLLOW);
                for (int i = 1; i <= steps; ++i) {
                    const float dist = d0 + (d1 - d0) * (static_cast<float>(i) / static_cast<float>(steps));
                    if (SUCCEEDED(geom->ComputePointAtLength(dist, nullptr, &pt, &tan))) {
                        sink->AddLine(pt);
                    }
                }
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
            };
            ComPtr<ID2D1PathGeometry> trimmed;
            ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(backend_.factory()->CreatePathGeometry(&trimmed)) &&
                SUCCEEDED(trimmed->Open(&sink))) {
                if (!style.trim_inverted) {
                    append_range(sink.Get(), std::min(t0, t1), std::max(t0, t1));
                } else {
                    append_range(sink.Get(), 0.0f, std::min(t0, t1));
                    append_range(sink.Get(), std::max(t0, t1), 1.0f);
                }
                if (SUCCEEDED(sink->Close())) draw_geom = std::move(trimmed);
            }
        }
    }

    // 柔和霓虹外辉光（多层递增半透明描边叠加）
    if (style.glow_sigma > 0.25f) {
        const float g = style.glow_sigma;
        const float widths[3] = {sw + g * 2.2f, sw + g * 1.25f, sw + g * 0.55f};
        const float alphas[3] = {0.14f, 0.24f, 0.36f};
        for (int pass = 0; pass < 3; ++pass) {
            Color gc = c;
            gc.a = static_cast<uint8_t>(std::clamp(static_cast<float>(c.a) * alphas[pass], 1.0f, 255.0f));
            if (set_brush(gc)) {
                ctx_->DrawGeometry(draw_geom.Get(), brush_.Get(), widths[pass], stroke_style.Get());
            }
        }
        if (!set_brush(c)) return;
    }

    ctx_->DrawGeometry(draw_geom.Get(), brush_.Get(), sw, stroke_style.Get());
}

void D2DSurface::push_clip_path(const PathCmd* cmds, int32_t count, FillRule rule) {
    if (ctx_ == nullptr || backend_.factory() == nullptr || clip_depth_ >= kMaxClipDepth) return;
    ComPtr<ID2D1PathGeometry> geom = build_d2d_path(backend_.factory(), cmds, count, rule, true);
    if (!geom) return;
    D2D1_LAYER_PARAMETERS1 params = D2D1::LayerParameters1(
        D2D1::InfiniteRect(), geom.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    params.layerOptions = D2D1_LAYER_OPTIONS1_INITIALIZE_FROM_BACKGROUND;
    D2D1_MATRIX_3X2_F xf{};
    ctx_->GetTransform(&xf);
    ctx_->PushLayer(params, nullptr);
    clip_kinds_[clip_depth_] = 1;
    clip_geoms_[clip_depth_] = std::move(geom);
    clip_rects_[clip_depth_] = D2D1::InfiniteRect();
    clip_xfs_[clip_depth_] = xf;
    clip_opacities_[clip_depth_] = 1.0f;
    ++clip_depth_;
}

/// 轴对齐裁剪仅支持矩形，圆角裁剪需使用几何蒙版。
void D2DSurface::push_clip_rect(const RectF& r) {
    if (ctx_ == nullptr) return;
    if (clip_depth_ >= kMaxClipDepth) return;
    D2D1_MATRIX_3X2_F xf{};
    ctx_->GetTransform(&xf);
    const D2D1_RECT_F dr = to_d2d(r);
    ctx_->PushAxisAlignedClip(dr, D2D1_ANTIALIAS_MODE_ALIASED);
    clip_kinds_[clip_depth_] = 0;
    clip_rects_[clip_depth_] = dr;
    clip_xfs_[clip_depth_] = xf;
    clip_opacities_[clip_depth_] = 1.0f;
    ++clip_depth_;
}

void D2DSurface::push_clip_round_rect(const RectF& r, float radius) {
    if (ctx_ == nullptr || backend_.factory() == nullptr) return;
    if (clip_depth_ >= kMaxClipDepth) return;
    const float rad = radius > 0.0f ? radius : 0.0f;
    ComPtr<ID2D1RoundedRectangleGeometry> geometry;
    if (FAILED(backend_.factory()->CreateRoundedRectangleGeometry(
            D2D1::RoundedRect(to_d2d(r), rad, rad), &geometry))) {
        return;
    }
    D2D1_LAYER_PARAMETERS1 params = D2D1::LayerParameters1(
        D2D1::InfiniteRect(), geometry.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    params.layerOptions = D2D1_LAYER_OPTIONS1_INITIALIZE_FROM_BACKGROUND;
    D2D1_MATRIX_3X2_F xf{};
    ctx_->GetTransform(&xf);
    ctx_->PushLayer(params, nullptr);
    clip_kinds_[clip_depth_] = 1;
    clip_geoms_[clip_depth_] = std::move(geometry);
    clip_rects_[clip_depth_] = D2D1::InfiniteRect();
    clip_xfs_[clip_depth_] = xf;
    clip_opacities_[clip_depth_] = 1.0f;
    ++clip_depth_;
}

void D2DSurface::pop_clip() {
    if (ctx_ == nullptr || clip_depth_ <= 0) return;
    --clip_depth_;
    const uint8_t kind = clip_kinds_[clip_depth_];
    if (kind == 2 && !filter_stack_.empty()) {
        // 结束离屏滤镜 CommandList，应用 Direct2D 1.1 GPU Effect 链后合成回父上下文
        (void)ctx_->EndDraw();
        auto entry = std::move(filter_stack_.back());
        filter_stack_.pop_back();
        if (entry.cmd_list) (void)entry.cmd_list->Close();
        ctx_ = std::move(entry.prev_ctx);
        brush_ = std::move(entry.prev_brush);

        if (ctx_ && entry.cmd_list) {
            ComPtr<ID2D1Effect> blur_fx;
            ComPtr<ID2D1Effect> cm_fx;
            ComPtr<ID2D1Effect> shadow_fx;
            ID2D1Image* cur = entry.cmd_list.Get();

            if ((entry.filter.flags & kFilterBlur) != 0 && entry.filter.blur_sigma_x > 0.01f) {
                if (SUCCEEDED(ctx_->CreateEffect(kClsidD2DGaussianBlur, &blur_fx))) {
                    blur_fx->SetInput(0, cur);
                    const float sigma = std::max(0.0f, entry.filter.blur_sigma_x * scale_);
                    (void)blur_fx->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, sigma);
                    (void)blur_fx->SetValue(D2D1_GAUSSIANBLUR_PROP_BORDER_MODE, D2D1_BORDER_MODE_SOFT);
                    blur_fx->GetOutput(&cur);
                }
            }
            if ((entry.filter.flags & kFilterColorMatrix) != 0) {
                if (SUCCEEDED(ctx_->CreateEffect(kClsidD2DColorMatrix, &cm_fx))) {
                    cm_fx->SetInput(0, cur);
                    const float* s = entry.filter.color_matrix;
                    // Skia 4x5 行优先矩阵转置为 D2D 5x4 列主矩阵（row 4 为偏移）
                    D2D1_MATRIX_5X4_F m{};
                    m._11 = s[0];  m._12 = s[5];  m._13 = s[10]; m._14 = s[15];
                    m._21 = s[1];  m._22 = s[6];  m._23 = s[11]; m._24 = s[16];
                    m._31 = s[2];  m._32 = s[7];  m._33 = s[12]; m._34 = s[17];
                    m._41 = s[3];  m._42 = s[8];  m._43 = s[13]; m._44 = s[18];
                    m._51 = s[4];  m._52 = s[9];  m._53 = s[14]; m._54 = s[19];
                    (void)cm_fx->SetValue(D2D1_COLORMATRIX_PROP_COLOR_MATRIX, m);
                    (void)cm_fx->SetValue(D2D1_COLORMATRIX_PROP_ALPHA_MODE, D2D1_COLORMATRIX_ALPHA_MODE_STRAIGHT);
                    (void)cm_fx->SetValue(D2D1_COLORMATRIX_PROP_CLAMP_OUTPUT, TRUE);
                    cm_fx->GetOutput(&cur);
                }
            }

            D2D1_MATRIX_3X2_F cur_xf{};
            ctx_->GetTransform(&cur_xf);
            // CommandList 已记录原始 scale_/平移，合成时设回单位矩阵对齐物理像素
            ctx_->SetTransform(D2D1::Matrix3x2F::Identity());

            const bool shadow_only = (entry.filter.flags & kFilterDropShadowOnly) != 0;
            const bool has_shadow = shadow_only || (entry.filter.flags & kFilterDropShadow) != 0;
            if (has_shadow && SUCCEEDED(ctx_->CreateEffect(kClsidD2DShadow, &shadow_fx))) {
                shadow_fx->SetInput(0, cur);
                (void)shadow_fx->SetValue(D2D1_SHADOW_PROP_BLUR_STANDARD_DEVIATION,
                                          std::max(0.0f, entry.filter.shadow_sigma_x * scale_));
                (void)shadow_fx->SetValue(D2D1_SHADOW_PROP_COLOR, to_d2d(entry.filter.shadow_color));
                ctx_->DrawImage(shadow_fx.Get(),
                                D2D1::Point2F(entry.filter.shadow_dx * scale_, entry.filter.shadow_dy * scale_),
                                D2D1_INTERPOLATION_MODE_LINEAR, D2D1_COMPOSITE_MODE_SOURCE_OVER);
            }
            if (!shadow_only) {
                ctx_->DrawImage(cur, D2D1::Point2F(0.0f, 0.0f),
                                D2D1_INTERPOLATION_MODE_LINEAR, D2D1_COMPOSITE_MODE_SOURCE_OVER);
            }
            ctx_->SetTransform(cur_xf);
        }
    } else if (kind == 1) {
        ctx_->PopLayer();
        clip_geoms_[clip_depth_].Reset();
    } else {
        ctx_->PopAxisAlignedClip();
    }
    clip_kinds_[clip_depth_] = 0;
}

void D2DSurface::push_translation(float x, float y) {
    if (ctx_ == nullptr) return;
    D2D1_MATRIX_3X2_F cur{};
    ctx_->GetTransform(&cur);
    transform_stack_.push_back(cur);
    ctx_->SetTransform(D2D1::Matrix3x2F::Translation(x, y) * cur);
}

void D2DSurface::pop_translation() {
    if (ctx_ == nullptr || transform_stack_.empty()) return;
    const D2D1_MATRIX_3X2_F prev = transform_stack_.back();
    transform_stack_.pop_back();
    ctx_->SetTransform(prev);
}

void D2DSurface::push_rotation(float angle_deg, float cx, float cy) {
    if (ctx_ == nullptr) return;
    D2D1_MATRIX_3X2_F cur{};
    ctx_->GetTransform(&cur);
    transform_stack_.push_back(cur);
    ctx_->SetTransform(D2D1::Matrix3x2F::Rotation(angle_deg, D2D1::Point2F(cx, cy)) * cur);
}

void D2DSurface::pop_rotation() {
    pop_translation();
}

void D2DSurface::push_scale(float sx, float sy, float cx, float cy) {
    if (ctx_ == nullptr) return;
    D2D1_MATRIX_3X2_F cur{};
    ctx_->GetTransform(&cur);
    transform_stack_.push_back(cur);
    ctx_->SetTransform(D2D1::Matrix3x2F::Scale(sx, sy, D2D1::Point2F(cx, cy)) * cur);
}

void D2DSurface::pop_scale() {
    pop_translation();
}

void D2DSurface::push_skew(float skew_x, float skew_y, float cx, float cy) {
    if (ctx_ == nullptr) return;
    constexpr float kRadToDeg = 180.0f / 3.14159265358979323846f;
    D2D1_MATRIX_3X2_F cur{};
    ctx_->GetTransform(&cur);
    transform_stack_.push_back(cur);
    ctx_->SetTransform(D2D1::Matrix3x2F::Skew(std::atan(skew_x) * kRadToDeg,
                                              std::atan(skew_y) * kRadToDeg,
                                              D2D1::Point2F(cx, cy)) *
                       cur);
}

void D2DSurface::pop_skew() {
    pop_translation();
}

void D2DSurface::push_perspective_3d(const Transform3D& desc) {
    if (ctx_ == nullptr) return;
    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
    // D2D 仅原生支持 3x2 仿射矩阵：按 3D 旋转投影压扁比例 + Z 旋转 + 平移做优雅近似
    const float sx = std::cos(desc.rotate_y_deg * kDegToRad);
    const float sy = std::cos(desc.rotate_x_deg * kDegToRad);
    D2D1_MATRIX_3X2_F cur{};
    ctx_->GetTransform(&cur);
    transform_stack_.push_back(cur);
    const D2D1_POINT_2F center = D2D1::Point2F(desc.cx, desc.cy);
    const D2D1::Matrix3x2F m = D2D1::Matrix3x2F::Scale(sx, sy, center) *
                               D2D1::Matrix3x2F::Rotation(desc.rotate_z_deg, center) *
                               D2D1::Matrix3x2F::Translation(desc.translate_x, desc.translate_y);
    ctx_->SetTransform(m * cur);
}

void D2DSurface::push_matrix_44(const float row_major_16[16]) {
    if (ctx_ == nullptr) return;
    D2D1_MATRIX_3X2_F cur{};
    ctx_->GetTransform(&cur);
    transform_stack_.push_back(cur);
    if (row_major_16 != nullptr) {
        const D2D1_MATRIX_3X2_F m = D2D1::Matrix3x2F(
            row_major_16[0], row_major_16[4], row_major_16[1], row_major_16[5],
            row_major_16[3], row_major_16[7]);
        ctx_->SetTransform(m * cur);
    }
}

void D2DSurface::pop_transform() {
    pop_translation();
}

void D2DSurface::push_opacity(float alpha, const RectF* bounds) {
    if (ctx_ == nullptr || clip_depth_ >= kMaxClipDepth) return;
    const D2D1_RECT_F b = bounds != nullptr ? to_d2d(*bounds) : D2D1::InfiniteRect();
    const float a = std::clamp(alpha, 0.0f, 1.0f);
    D2D1_LAYER_PARAMETERS1 params = D2D1::LayerParameters1(
        b, nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), a);
    params.layerOptions = D2D1_LAYER_OPTIONS1_INITIALIZE_FROM_BACKGROUND;
    D2D1_MATRIX_3X2_F xf{};
    ctx_->GetTransform(&xf);
    ctx_->PushLayer(params, nullptr);
    clip_kinds_[clip_depth_] = 1;
    clip_geoms_[clip_depth_].Reset();
    clip_rects_[clip_depth_] = b;
    clip_xfs_[clip_depth_] = xf;
    clip_opacities_[clip_depth_] = a;
    ++clip_depth_;
}

void D2DSurface::push_filter_layer(const RectF* bounds, const LayerFilterStyle& filter) {
    if (ctx_ == nullptr || clip_depth_ >= kMaxClipDepth) return;
    const bool is_backdrop = (filter.flags & kFilterBackdrop) != 0;

    if (is_backdrop) {
        // Backdrop 实时毛玻璃：临时落盘外层裁剪/图层到 target_，抓取实时像素经 GPU 高斯模糊回贴至当前裁剪区
        if (target_ && filter_stack_.empty() && width_ > 0 && height_ > 0) {
            D2D1_MATRIX_3X2_F cur_xf{};
            ctx_->GetTransform(&cur_xf);

            // 1) 自顶向下临时弹出当前上下文中的裁剪/图层，将既有画面合成到 target_
            const int saved_depth = clip_depth_;
            for (int i = saved_depth - 1; i >= 0; --i) {
                if (clip_kinds_[i] == 1) ctx_->PopLayer();
                else if (clip_kinds_[i] == 0) ctx_->PopAxisAlignedClip();
            }
            (void)ctx_->Flush();

            // 2) 抓取实时背景到可读取位图 backdrop_bmp_
            if (!backdrop_bmp_ || backdrop_w_ != width_ || backdrop_h_ != height_) {
                backdrop_bmp_.Reset();
                const D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(
                    D2D1_BITMAP_OPTIONS_NONE,
                    D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                    96.0f, 96.0f);
                if (SUCCEEDED(ctx_->CreateBitmap(D2D1::SizeU(static_cast<UINT32>(width_), static_cast<UINT32>(height_)),
                                                 nullptr, 0, bp, &backdrop_bmp_))) {
                    backdrop_w_ = width_;
                    backdrop_h_ = height_;
                }
            }
            const bool captured = backdrop_bmp_ &&
                                  SUCCEEDED(backdrop_bmp_->CopyFromBitmap(nullptr, target_.Get(), nullptr));

            // 3) 自底向上还原全部裁剪/图层（INITIALIZE_FROM_BACKGROUND 完整保留背景像素）
            for (int i = 0; i < saved_depth; ++i) {
                ctx_->SetTransform(clip_xfs_[i]);
                if (clip_kinds_[i] == 1) {
                    D2D1_LAYER_PARAMETERS1 lp = D2D1::LayerParameters1(
                        clip_rects_[i], clip_geoms_[i].Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                        D2D1::IdentityMatrix(), clip_opacities_[i]);
                    lp.layerOptions = D2D1_LAYER_OPTIONS1_INITIALIZE_FROM_BACKGROUND;
                    ctx_->PushLayer(lp, nullptr);
                } else if (clip_kinds_[i] == 0) {
                    ctx_->PushAxisAlignedClip(clip_rects_[i], D2D1_ANTIALIAS_MODE_ALIASED);
                }
            }

            // 4) 在已恢复的圆角裁剪内绘制 GPU 实时高斯模糊背景
            if (captured && (filter.flags & kFilterBlur) != 0 && filter.blur_sigma_x > 0.01f) {
                ComPtr<ID2D1Effect> blur_fx;
                if (SUCCEEDED(ctx_->CreateEffect(kClsidD2DGaussianBlur, &blur_fx))) {
                    blur_fx->SetInput(0, backdrop_bmp_.Get());
                    (void)blur_fx->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION,
                                            std::max(0.0f, filter.blur_sigma_x * scale_));
                    (void)blur_fx->SetValue(D2D1_GAUSSIANBLUR_PROP_BORDER_MODE, D2D1_BORDER_MODE_HARD);
                    ctx_->SetTransform(D2D1::Matrix3x2F::Identity());
                    ctx_->DrawImage(blur_fx.Get(), D2D1::Point2F(0.0f, 0.0f),
                                    D2D1_INTERPOLATION_MODE_LINEAR, D2D1_COMPOSITE_MODE_SOURCE_OVER);
                }
            }
            ctx_->SetTransform(cur_xf);
        }
        const float alpha = (filter.flags & kFilterOpacity) != 0 ? filter.opacity : 1.0f;
        push_opacity(alpha, bounds);
        return;
    }

    // 离屏滤镜图层（Gooey 液态融合 / 高斯模糊 / 投影）：切入独立 CommandList 上下文录制
    const bool need_fx = (filter.flags & (kFilterBlur | kFilterColorMatrix |
                                          kFilterDropShadow | kFilterDropShadowOnly)) != 0;
    if (need_fx && backend_.device()) {
        ComPtr<ID2D1DeviceContext> fctx;
        ComPtr<ID2D1CommandList> cmd_list;
        if (SUCCEEDED(backend_.device()->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &fctx)) &&
            SUCCEEDED(fctx->CreateCommandList(&cmd_list))) {
            D2D1_MATRIX_3X2_F cur_xf{};
            ctx_->GetTransform(&cur_xf);
            fctx->SetDpi(96.0f, 96.0f);
            fctx->SetTarget(cmd_list.Get());
            fctx->BeginDraw();
            fctx->SetTransform(cur_xf);

            FilterLayerEntry entry{};
            entry.prev_ctx = std::move(ctx_);
            entry.prev_brush = std::move(brush_);
            entry.cmd_list = std::move(cmd_list);
            entry.filter = filter;
            entry.saved_xf = cur_xf;
            filter_stack_.push_back(std::move(entry));

            ctx_ = std::move(fctx);
            brush_.Reset();
            clip_kinds_[clip_depth_] = 2;
            ++clip_depth_;
            return;
        }
    }

    const float alpha = (filter.flags & kFilterOpacity) != 0 ? filter.opacity : 1.0f;
    push_opacity(alpha, bounds);
}

void D2DSurface::pop_layer() {
    pop_clip();
}

void D2DSurface::stroke_round_rect_gradient(const RectF& r, float radius, float width,
                                            const float* positions, const Color* colors,
                                            int32_t n_stops, float angle_deg, float glow_sigma) {
    if (ctx_ == nullptr || empty(r) || colors == nullptr || n_stops < 2) return;
    const float sw = width > 0.0f ? width : 1.0f;
    const float half = sw * 0.5f;
    const RectF sr{r.x + half, r.y + half, std::max(0.0f, r.w - sw), std::max(0.0f, r.h - sw)};
    if (empty(sr)) return;
    const float rad = std::max(0.0f, radius - half);
    const float a_rad = (angle_deg - 90.0f) * 0.01745329252f;
    const float cx = sr.x + sr.w * 0.5f, cy = sr.y + sr.h * 0.5f;
    const float dx = std::cos(a_rad) * sr.w * 0.5f;
    const float dy = std::sin(a_rad) * sr.h * 0.5f;

    std::vector<D2D1_GRADIENT_STOP> stops(static_cast<size_t>(n_stops));
    for (int32_t i = 0; i < n_stops; ++i) {
        stops[static_cast<size_t>(i)].position = positions ? positions[i] : static_cast<float>(i) / static_cast<float>(n_stops - 1);
        stops[static_cast<size_t>(i)].color = to_d2d(colors[i]);
    }
    ComPtr<ID2D1GradientStopCollection> coll;
    ComPtr<ID2D1LinearGradientBrush> gb;
    if (!backend_.check_device_result(ctx_->CreateGradientStopCollection(stops.data(), static_cast<UINT32>(n_stops), &coll)) ||
        !backend_.check_device_result(ctx_->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(cx - dx, cy - dy), D2D1::Point2F(cx + dx, cy + dy)),
            coll.Get(), &gb))) {
        return;
    }
    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(to_d2d(sr), rad, rad);
    if (glow_sigma > 0.25f) {
        gb->SetOpacity(0.22f);
        ctx_->DrawRoundedRectangle(rr, gb.Get(), sw + glow_sigma * 1.8f);
        gb->SetOpacity(0.38f);
        ctx_->DrawRoundedRectangle(rr, gb.Get(), sw + glow_sigma * 0.8f);
        gb->SetOpacity(1.0f);
    }
    ctx_->DrawRoundedRectangle(rr, gb.Get(), sw);
}

void D2DSurface::stroke_round_rect_sweep(const RectF& r, float radius, float width,
                                         const float* positions, const Color* colors,
                                         int32_t n_stops, float angle_deg, float glow_sigma) {
    if (ctx_ == nullptr || empty(r) || colors == nullptr || n_stops < 2) return;
    const float sw = width > 0.0f ? width : 1.0f;
    const float half = sw * 0.5f;
    const RectF sr{r.x + half, r.y + half, std::max(0.0f, r.w - sw), std::max(0.0f, r.h - sw)};
    if (empty(sr)) return;
    const float rad = std::clamp(radius - half, 0.0f, std::min(sr.w, sr.h) * 0.5f);

    // 沿圆角矩形周长均匀采样闭合点列
    constexpr float kPi = 3.14159265358979323846f;
    std::vector<D2D1_POINT_2F> pts;
    pts.reserve(128);
    auto add_line = [&](float x0, float y0, float x1, float y1, int segs) {
        for (int i = 0; i < segs; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(segs);
            pts.push_back(D2D1::Point2F(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t));
        }
    };
    auto add_arc = [&](float cx, float cy, float a0, float a1, int segs) {
        if (rad <= 0.1f) return;
        for (int i = 0; i < segs; ++i) {
            const float a = a0 + (a1 - a0) * (static_cast<float>(i) / static_cast<float>(segs));
            pts.push_back(D2D1::Point2F(cx + std::cos(a) * rad, cy + std::sin(a) * rad));
        }
    };
    const float x0 = sr.x, y0 = sr.y, x1 = sr.x + sr.w, y1 = sr.y + sr.h;
    add_line(x0 + rad, y0, x1 - rad, y0, 20);
    add_arc(x1 - rad, y0 + rad, -kPi * 0.5f, 0.0f, 8);
    add_line(x1, y0 + rad, x1, y1 - rad, 14);
    add_arc(x1 - rad, y1 - rad, 0.0f, kPi * 0.5f, 8);
    add_line(x1 - rad, y1, x0 + rad, y1, 20);
    add_arc(x0 + rad, y1 - rad, kPi * 0.5f, kPi, 8);
    add_line(x0, y1 - rad, x0, y0 + rad, 14);
    add_arc(x0 + rad, y0 + rad, kPi, kPi * 1.5f, 8);
    if (pts.size() < 4) return;

    auto sample_stop = [&](float t) -> Color {
        t = t - std::floor(t);
        for (int32_t i = 0; i < n_stops - 1; ++i) {
            const float p0 = positions ? positions[i] : static_cast<float>(i) / static_cast<float>(n_stops - 1);
            const float p1 = positions ? positions[i + 1] : static_cast<float>(i + 1) / static_cast<float>(n_stops - 1);
            if (t <= p1 || i == n_stops - 2) {
                const float f = (p1 > p0 + 1e-6f) ? std::clamp((t - p0) / (p1 - p0), 0.0f, 1.0f) : 0.0f;
                const auto lerp_u8 = [f](uint8_t a, uint8_t b) {
                    return static_cast<uint8_t>(std::clamp(static_cast<float>(a) + (static_cast<float>(b) - static_cast<float>(a)) * f, 0.0f, 255.0f));
                };
                return Color{lerp_u8(colors[i].r, colors[i + 1].r),
                             lerp_u8(colors[i].g, colors[i + 1].g),
                             lerp_u8(colors[i].b, colors[i + 1].b),
                             lerp_u8(colors[i].a, colors[i + 1].a)};
            }
        }
        return colors[n_stops - 1];
    };

    D2D1_STROKE_STYLE_PROPERTIES sp{};
    sp.startCap = D2D1_CAP_STYLE_ROUND;
    sp.endCap = D2D1_CAP_STYLE_ROUND;
    ComPtr<ID2D1StrokeStyle> round_cap;
    (void)backend_.factory()->CreateStrokeStyle(sp, nullptr, 0, &round_cap);

    const float cx = sr.x + sr.w * 0.5f, cy = sr.y + sr.h * 0.5f;
    const float inv_rx = 2.0f / std::max(1.0f, sr.w);
    const float inv_ry = 2.0f / std::max(1.0f, sr.h);
    const float shift = angle_deg / 360.0f;

    auto draw_ring = [&](float stroke_w, float alpha_mul) {
        const size_t n = pts.size();
        for (size_t i = 0; i < n; ++i) {
            const D2D1_POINT_2F& a = pts[i];
            const D2D1_POINT_2F& b = pts[(i + 1) % n];
            const float mx = (a.x + b.x) * 0.5f - cx;
            const float my = (a.y + b.y) * 0.5f - cy;
            const float ang = std::atan2(my * inv_ry, mx * inv_rx) / (2.0f * kPi);
            Color col = sample_stop(ang - shift);
            col.a = static_cast<uint8_t>(std::clamp(static_cast<float>(col.a) * alpha_mul, 0.0f, 255.0f));
            if (col.a > 0 && set_brush(col)) {
                ctx_->DrawLine(a, b, brush_.Get(), stroke_w, round_cap.Get());
            }
        }
    };

    if (glow_sigma > 0.25f) {
        draw_ring(sw + glow_sigma * 2.1f, 0.16f);
        draw_ring(sw + glow_sigma * 1.0f, 0.30f);
    }
    draw_ring(sw, 1.0f);
}

void D2DSurface::draw_round_rect_shadow(const RectF& r, float radius, float dx, float dy,
                                        float blur_sigma, float spread, Color c) {
    if (ctx_ == nullptr || c.a == 0) return;
    const int rings = blur_sigma > 0.5f ? 4 : 1;
    for (int i = rings; i >= 1; --i) {
        const float t = static_cast<float>(i) / static_cast<float>(rings);
        const float expand = spread + blur_sigma * 1.4f * t;
        const RectF sr{r.x + dx - expand, r.y + dy - expand,
                       r.w + expand * 2.0f, r.h + expand * 2.0f};
        if (empty(sr)) continue;
        Color layer = c;
        layer.a = static_cast<uint8_t>(
            std::clamp(static_cast<float>(c.a) * (1.0f - t * 0.72f) / static_cast<float>(rings),
                       1.0f, 255.0f));
        fill_round_rect(sr, std::max(0.0f, radius + expand), layer);
    }
}

} // namespace alg::d2d_detail
