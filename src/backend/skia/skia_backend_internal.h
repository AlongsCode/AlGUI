// Internal declarations shared by the Skia backend translation units.
#pragma once

#include "backend/backend.h"
#include "backend/skia/skia_port.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "include/core/SkColor.h"
#include "include/core/SkFont.h"
#include "include/core/SkImage.h"
#include "include/core/SkRRect.h"
#include "include/core/SkRect.h"
#include "include/core/SkSurface.h"
#include "include/core/SkTypeface.h"
#include "modules/skparagraph/include/FontCollection.h"
#include "modules/skparagraph/include/Paragraph.h"
#include "modules/skunicode/include/SkUnicode_icu.h"

namespace alg::skia_detail {

namespace tlp = skia::textlayout;

inline uint64_t hash_bytes(std::string_view s) noexcept {
    uint64_t h = 1469598103934665603ull;   // FNV-1a
    for (const char c : s) {
        h ^= static_cast<uint64_t>(static_cast<unsigned char>(c));
        h *= 1099511628211ull;
    }
    return h;
}

inline uint64_t hash_mix(uint64_t h, uint64_t v) noexcept {
    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
    return h;
}

/// AlGUI 对外是 RGBA 非预乘；SkColor 也是非预乘（Skia 内部自己预乘）
inline SkColor to_sk(Color c) noexcept {
    return SkColorSetARGB(c.a, c.r, c.g, c.b);
}

inline SkColor4f to_sk4f(Color c) noexcept {
    return SkColor4f{static_cast<float>(c.r) / 255.0f, static_cast<float>(c.g) / 255.0f,
                     static_cast<float>(c.b) / 255.0f, static_cast<float>(c.a) / 255.0f};
}

inline SkRect to_sk(const RectF& r) noexcept {
    return SkRect::MakeXYWH(r.x, r.y, r.w, r.h);
}

/// 圆角矩形：Skia 的 `MakeRectXY` 自己会把半径夹到半边长，与 D2D 的归一化等价
inline SkRRect to_rrect(const RectF& r, float radius) noexcept {
    const float rad = radius > 0.0f ? radius : 0.0f;
    return SkRRect::MakeRectXY(to_sk(r), rad, rad);
}

inline std::filesystem::path native_path(std::string_view utf8_path) {
    return std::filesystem::path(std::u8string(utf8_path.begin(), utf8_path.end()));
}

class SkiaBackend;

// 图像：包一层 SkImage（解码走 SkCodec，统一成 N32 预乘）
class SkiaImage final : public Image {
public:
    SkiaImage(sk_sp<SkImage> image, SizeF size) : image_(std::move(image)), size_(size) {}

    SizeF size() const noexcept override { return size_; }
    const sk_sp<SkImage>& image() const noexcept { return image_; }

private:
    sk_sp<SkImage> image_;
    SizeF          size_{};
};

// 表面：同时实现 Surface 与 Canvas，窗口/离屏共用（与 D2D 后端同一套骨架）
class SkiaSurface final : public Surface, public Canvas {
public:
    SkiaSurface(SkiaBackend& backend, void* native_window, int w, int h);

    SkiaSurface(const SkiaSurface&) = delete;
    SkiaSurface& operator=(const SkiaSurface&) = delete;

    // Surface
    bool  resize(int w, int h) override;
    SizeF size() const override {
        return SizeF{static_cast<float>(width_), static_cast<float>(height_)};
    }
    void  set_scale(float scale) override {
        scale_ = (scale > 0.0f && std::isfinite(scale)) ? std::clamp(scale, 0.5f, 4.0f) : 1.0f;
    }
    float scale() const override { return scale_; }
    void  begin() override;
    Canvas& canvas() override { return *this; }
    void  end() override;
    void  present() override;
    void  present_region(const RectF& region) override;
    bool  save_png(const std::string& path_utf8) override;

    // Canvas
    void clear(Color c) override;
    void fill_rect(const RectF& r, Color c) override;
    void fill_round_rect(const RectF& r, float radius, Color c) override;
    void stroke_rect(const RectF& r, Color c, float width) override;
    void stroke_round_rect(const RectF& r, float radius, Color c, float width) override;
    void fill_round_rect_gradient(const RectF& r, float radius, Color begin, Color end,
                                  bool horizontal) override;
    void fill_round_rect_gradient_stops(const RectF& r, float radius, const float* positions,
                                        const Color* colors, int32_t n_stops, float x0, float y0,
                                        float x1, float y1, bool extend_wrap) override;
    void fill_ellipse(const RectF& r, Color c) override;
    void fill_ellipse_gradient(const RectF& r, Color inner, Color outer) override;
    void fill_ring_sector(const RectF& r, float r_in, float start_deg, float sweep_deg,
                          Color c) override;
    void fill_polygon(const PointF* points, int count, Color c) override;
    void fill_path(const PathCmd* cmds, int32_t count, Color c, FillRule rule) override;
    void stroke_path(const PathCmd* cmds, int32_t count, Color c,
                     const PathStrokeStyle& style) override;
    void push_clip_path(const PathCmd* cmds, int32_t count, FillRule rule) override;
    void push_clip_rect(const RectF& r) override;
    void push_clip_round_rect(const RectF& r, float radius) override;
    void pop_clip() override;
    void push_translation(float x, float y) override;
    void pop_translation() override { pop_clip(); }
    void push_rotation(float angle_deg, float cx, float cy) override;
    void pop_rotation() override { pop_clip(); }
    void push_scale(float sx, float sy, float cx, float cy) override;
    void pop_scale() override { pop_clip(); }
    void push_skew(float skew_x, float skew_y, float cx, float cy) override;
    void pop_skew() override { pop_clip(); }
    void push_perspective_3d(const Transform3D& desc) override;
    void push_matrix_44(const float row_major_16[16]) override;
    void pop_transform() override { pop_clip(); }
    void push_opacity(float alpha, const RectF* bounds) override;
    void push_filter_layer(const RectF* bounds, const LayerFilterStyle& filter) override;
    void pop_layer() override { pop_clip(); }
    void draw_round_rect_shadow(const RectF& r, float radius, float dx, float dy,
                                float blur_sigma, float spread, Color c) override;
    SizeF measure_text(const TextRun& run, float max_width) override;
    TextLineMetrics measure_text_lines(const TextRun& run, float max_width) override;
    std::vector<int32_t> text_line_starts(const TextRun& run, float max_width) override;
    void  draw_text(const TextRun& run, const RectF& rect, Color c, HAlign h, VAlign v) override;
    void  draw_edit_line(const TextRun& run, const RectF& rect, Color color) override;
    bool  draw_text_sized(const TextRun& run, const RectF& rect, Color c, HAlign h, VAlign v,
                          float size_pt) override;
    bool  draw_text_weighted(const TextRun& run, const RectF& rect, Color c, HAlign h, VAlign v,
                             int32_t weight) override;
    bool  draw_text_effect(const TextRun& run, const RectF& rect, HAlign h, VAlign v,
                           const TextEffectStyle& fx) override;
    void  stroke_round_rect_gradient(const RectF& r, float radius, float width,
                                     const float* positions, const Color* colors, int32_t n_stops,
                                     float angle_deg, float glow_sigma) override;
    void  stroke_round_rect_sweep(const RectF& r, float radius, float width,
                                  const float* positions, const Color* colors, int32_t n_stops,
                                  float angle_deg, float glow_sigma) override;
    void  draw_image(const Image& image, const RectF& dst, uint8_t opacity) override;
    void  draw_image_rect(const Image& image, const RectF& dst, const RectF& src,
                          uint8_t opacity) override;

private:
    bool recreate(int w, int h);
    void reset_clip_stack();
    void present_physical(const RectF& physical_region);

    SkiaBackend&        backend_;
    // Release the drawing reference before the GPU target tears down its context.
    std::unique_ptr<skia_port::GpuTarget> gpu_target_;
    sk_sp<SkSurface>    surface_;
    void*               window_ = nullptr;
    std::vector<uint8_t> present_buffer_;
    int                 width_ = 1;
    int                 height_ = 1;
    float               scale_ = 1.0f;
    bool                scale_pushed_ = false;
    int                 clip_depth_ = 0;       ///< 只用于帧末自动恢复未配对的 save，不参与绘制决策
};

// 后端：字体、排版缓存、图像解码
class SkiaBackend final : public RenderBackend {
public:
    bool edit_line_positions(const TextRun& run, const size_t* offsets, size_t count,
                             float* positions) override;
    bool     init(std::string& err) override;
    void     shutdown() override;
    Surface* create_window_surface(void* native_window, int w, int h) override;
    Surface* create_offscreen_surface(int w, int h) override;
    void     destroy_surface(Surface* s) override;
    Image*   load_image_from_file(const std::string& utf8_path, std::string& err) override;
    Image*   load_image_from_memory(const void* data, size_t size, std::string& err) override;
    Image*   create_image_bgra(int32_t width, int32_t height, const void* bgra_pixels,
                               int32_t stride, std::string& err) override;
    void     destroy_image(Image* image) override;
    int32_t  font_family_count() override;
    bool     font_family_at(int32_t index, FontFamilyInfo& out) override;
    Capabilities capabilities() const override;

    /// 一次排版的结果（缓存持有者，指针只在本次调用内有效）
    struct Layout {
        std::unique_ptr<tlp::Paragraph> paragraph;
        float width = 0.0f;     ///< 最宽一行的推进宽度
        float height = 0.0f;
        int32_t lines = 0;
        float widest = 0.0f;
    };

    /// `max_width <= 0` = 不折行（layout 用一个极大的宽度）
    const Layout* layout_text(const TextRun& run, float max_width, SkColor color,
                              bool edit_line = false);
    sk_sp<SkTypeface> typeface(const TextStyle& style);
    /// 制表位的网格宽度（见 `tab_width` 附近的说明）。按族+字号缓存。
    float tab_width(const TextStyle& style);
    const SkiaImage* as_skia_image(const Image& image) const {
        return dynamic_cast<const SkiaImage*>(&image);
    }
    bool has_paragraph_support() const noexcept { return unicode_ != nullptr; }
    SkFontMgr* font_manager() const noexcept { return fonts_.manager().get(); }
    skia_port::GpuDevice* gpu() const noexcept { return gpu_.get(); }

private:
    void ensure_font_families();
    Image* decode(const void* data, size_t size, std::string& err);

    std::unique_ptr<skia_port::GpuDevice>      gpu_;
    skia_port::SystemFonts                     fonts_;
    sk_sp<tlp::FontCollection>                 font_collection_;
    sk_sp<SkUnicode>                           unicode_;
    std::unordered_map<uint64_t, Layout>       layouts_;
    std::unordered_map<uint64_t, sk_sp<SkTypeface>> typefaces_;
    std::unordered_map<uint64_t, float>        tab_widths_;
    std::vector<FontFamilyInfo>                font_families_;
    bool                                       font_families_loaded_ = false;
};

} // namespace alg::skia_detail
