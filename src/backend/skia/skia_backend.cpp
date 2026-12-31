// Skia 绘制和 SkParagraph 排版与窗口系统无关。平台资源通过 skia_port 接入。
#include "backend/backend.h"
#include "skia_port.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "include/codec/SkCodec.h"
#include "include/core/SkBitmap.h"
#include "include/core/SkBlurTypes.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkData.h"
#include "include/core/SkFont.h"
#include "include/core/SkFontMgr.h"
#include "include/core/SkFontStyle.h"
#include "include/core/SkFontTypes.h"
#include "include/core/SkImage.h"
#include "include/core/SkImageFilter.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkM44.h"
#include "include/core/SkMaskFilter.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkPathEffect.h"
#include "include/core/SkRRect.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/core/SkSurfaceProps.h"
#include "include/encode/SkPngEncoder.h"
#include "include/effects/SkDashPathEffect.h"
#include "include/effects/SkGradient.h"
#include "include/effects/SkImageFilters.h"
#include "include/effects/SkTrimPathEffect.h"
#include "modules/skparagraph/include/FontCollection.h"
#include "modules/skparagraph/include/Paragraph.h"
#include "modules/skparagraph/include/ParagraphBuilder.h"
#include "modules/skparagraph/include/ParagraphPainter.h"
#include "modules/skparagraph/include/ParagraphStyle.h"
#include "modules/skparagraph/include/TextStyle.h"
#include "modules/skunicode/include/SkUnicode_icu.h"

namespace alg {
namespace {

namespace tlp = skia::textlayout;

// Edit lines have no decorations or shadows. Substituting the foreground paint
// at draw time keeps the shaped glyph blobs and preserves intrinsic emoji colors.
class EditLinePainter final : public tlp::ParagraphPainter {
public:
    EditLinePainter(SkCanvas& canvas, SkColor color) : canvas_(canvas), color_(color) {}
    void drawTextBlob(const sk_sp<SkTextBlob>& blob, SkScalar x, SkScalar y,
                      const SkPaintOrID& source) override {
        SkPaint paint;
        if (const auto* original = std::get_if<SkPaint>(&source)) paint = *original;
        paint.setColor(color_);
        canvas_.drawTextBlob(blob, x, y, paint);
    }
    void drawTextShadow(const sk_sp<SkTextBlob>&, SkScalar, SkScalar, SkColor, SkScalar) override {}
    void drawRect(const SkRect&, const SkPaintOrID&) override {}
    void drawFilledRect(const SkRect&, const DecorationStyle&) override {}
    void drawPath(const SkPath&, const DecorationStyle&) override {}
    void drawLine(SkScalar, SkScalar, SkScalar, SkScalar, const DecorationStyle&) override {}
    void clipRect(const SkRect& rect) override { canvas_.clipRect(rect); }
    void translate(SkScalar x, SkScalar y) override { canvas_.translate(x, y); }
    void save() override { canvas_.save(); }
    void restore() override { canvas_.restore(); }

private:
    SkCanvas& canvas_;
    SkColor color_;
};

// 小工具

uint64_t hash_bytes(std::string_view s) noexcept {
    uint64_t h = 1469598103934665603ull;   // FNV-1a
    for (const char c : s) {
        h ^= static_cast<uint64_t>(static_cast<unsigned char>(c));
        h *= 1099511628211ull;
    }
    return h;
}

uint64_t hash_mix(uint64_t h, uint64_t v) noexcept {
    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
    return h;
}

/// AlGUI 对外是 RGBA 非预乘；SkColor 也是非预乘（Skia 内部自己预乘）
SkColor to_sk(Color c) noexcept {
    return SkColorSetARGB(c.a, c.r, c.g, c.b);
}

SkColor4f to_sk4f(Color c) noexcept {
    return SkColor4f{static_cast<float>(c.r) / 255.0f, static_cast<float>(c.g) / 255.0f,
                     static_cast<float>(c.b) / 255.0f, static_cast<float>(c.a) / 255.0f};
}

SkRect to_sk(const RectF& r) noexcept {
    return SkRect::MakeXYWH(r.x, r.y, r.w, r.h);
}

/// 圆角矩形：Skia 的 `MakeRectXY` 自己会把半径夹到半边长，与 D2D 的归一化等价
SkRRect to_rrect(const RectF& r, float radius) noexcept {
    const float rad = radius > 0.0f ? radius : 0.0f;
    return SkRRect::MakeRectXY(to_sk(r), rad, rad);
}

std::filesystem::path native_path(std::string_view utf8_path) {
    return std::filesystem::path(std::u8string(utf8_path.begin(), utf8_path.end()));
}

bool read_file(const std::string& utf8_path, std::vector<uint8_t>& out) {
    std::ifstream file(native_path(utf8_path), std::ios::binary | std::ios::ate);
    const std::streamoff size = file.tellg();
    if (size <= 0 || size > (1ll << 30)) return false;
    out.resize(static_cast<size_t>(size));
    file.seekg(0);
    return static_cast<bool>(file.read(reinterpret_cast<char*>(out.data()), size));
}

/// 按制表符拆分行，记录每段相对行首的位置与整行推进宽度。
/// SkParagraph 给制表符固定宽度，这里按下一个制表位对齐。
struct TabLine {
    std::vector<std::pair<size_t, size_t>> segs;   ///< 非 tab 段（行内字节偏移）
    std::vector<float>                     xs;     ///< 每段起点 x（相对行首）
    float                                  width = 0.0f;
};

TabLine layout_tab_line(SkFont& font, std::string_view line, float tab_w) {
    TabLine out;
    if (!(tab_w > 0.0f)) tab_w = 1.0f;
    float  pen = 0.0f;
    size_t i = 0;
    while (true) {
        const size_t tab = line.find('\t', i);
        const size_t end = (tab == std::string_view::npos) ? line.size() : tab;
        if (end > i) {
            out.segs.emplace_back(i, end);
            out.xs.push_back(pen);
            pen += font.measureText(line.data() + i, end - i, SkTextEncoding::kUTF8);
        }
        if (tab == std::string_view::npos) break;
        // 推进到下一个格点。+1e-3 兜住浮点：刚好落在格点上时也走下一格
        pen = std::floor(pen / tab_w + 1e-3f) * tab_w + tab_w;
        i = tab + 1;
    }
    out.width = pen;
    return out;
}

} // namespace

class SkiaBackend;


//  图像：包一层 SkImage（解码走 SkCodec，统一成 N32 预乘）

class SkiaImage final : public Image {
public:
    SkiaImage(sk_sp<SkImage> image, SizeF size) : image_(std::move(image)), size_(size) {}

    SizeF size() const noexcept override { return size_; }
    const sk_sp<SkImage>& image() const noexcept { return image_; }

private:
    sk_sp<SkImage> image_;
    SizeF          size_{};
};


//  表面：同时实现 Surface 与 Canvas，窗口/离屏共用（与 D2D 后端同一套骨架）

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
    int                 clip_depth_ = 0;       ///< 只用于"帧末兜底 restore"，不参与绘制决策
};


//  后端：字体、排版缓存、图像解码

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
    /// 制表位的网格宽度（见 `surface_tab_width` 附近的说明）。按族+字号缓存。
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


//  SkiaBackend

bool SkiaBackend::init(std::string& err) {
    if (!fonts_.init(err)) return false;

    font_collection_ = sk_make_sp<tlp::FontCollection>();
    font_collection_->setDefaultFontManager(fonts_.manager());   // 默认族由 TextStyle 指定
    font_collection_->enableFontFallback();               // 缺字回退（CJK/emoji）

    unicode_ = SkUnicodes::ICU::Make();
    if (!unicode_) {
        err = "SkUnicodes::ICU::Make() 失败（icudtl.dat 版本不匹配？）";
        return false;
    }

    gpu_ = skia_port::make_gpu_device();
    return true;
}

void SkiaBackend::shutdown() {
    layouts_.clear();
    typefaces_.clear();
    font_collection_.reset();
    unicode_.reset();
    tab_widths_.clear();
    font_families_.clear();
    font_families_loaded_ = false;
    fonts_.reset();
    gpu_.reset();
}

Surface* SkiaBackend::create_window_surface(void* native_window, int w, int h) {
    return new SkiaSurface(*this, native_window, w, h);
}

Surface* SkiaBackend::create_offscreen_surface(int w, int h) {
    return new SkiaSurface(*this, nullptr, w, h);
}

void SkiaBackend::destroy_surface(Surface* s) { delete s; }

Capabilities SkiaBackend::capabilities() const {
    return Capabilities{gpu_ ? gpu_->name() : "skia-m153 (raster)", /*gpu*/ gpu_ != nullptr,
                        /*color_emoji*/ false,
                        /*frame_scheduling*/ false, /*dpi_awareness*/ false,
                        /*image_png*/ true, /*image_jpeg*/ true};
}

// 缓存字体族与可用样式，避免每次打开字体对话框都重新枚举。
void SkiaBackend::ensure_font_families() {
    if (font_families_loaded_) return;
    font_families_loaded_ = true;
    if (!fonts_.manager()) return;

    const int count = fonts_.manager()->countFamilies();
    font_families_.reserve(static_cast<size_t>(count > 0 ? count : 0));

    for (int i = 0; i < count; ++i) {
        SkString name;
        fonts_.manager()->getFamilyName(i, &name);
        if (name.isEmpty()) continue;

        FontFamilyInfo info;
        info.name_utf8 = name.c_str();
        info.type = kFontTypeTrueType;

        if (sk_sp<SkFontStyleSet> set = fonts_.manager()->createStyleSet(i)) {
            const int styles = set->count();
            for (int k = 0; k < styles; ++k) {
                SkFontStyle style;
                SkString    face_name;
                set->getStyle(k, &style, &face_name);   // m153：返回 void
                const bool bold = style.weight() >= SkFontStyle::kBold_Weight;
                const bool italic = style.slant() != SkFontStyle::kUpright_Slant;
                if (bold && italic)   info.faces |= kFontFaceBoldItalic;
                else if (bold)        info.faces |= kFontFaceBold;
                else if (italic)      info.faces |= kFontFaceItalic;
                else                  info.faces |= kFontFaceRegular;
            }
        }

        font_families_.push_back(std::move(info));
    }
}

int32_t SkiaBackend::font_family_count() {
    ensure_font_families();
    return static_cast<int32_t>(font_families_.size());
}

bool SkiaBackend::font_family_at(int32_t index, FontFamilyInfo& out) {
    ensure_font_families();
    if (index < 0 || static_cast<size_t>(index) >= font_families_.size()) return false;
    out = font_families_[static_cast<size_t>(index)];
    return true;
}

// 字体
sk_sp<SkTypeface> SkiaBackend::typeface(const TextStyle& style) {
    uint64_t key = hash_bytes(style.font_family_utf8);
    key = hash_mix(key, static_cast<uint64_t>(style.weight));
    key = hash_mix(key, style.italic ? 1u : 0u);

    if (const auto it = typefaces_.find(key); it != typefaces_.end()) return it->second;

    const SkFontStyle fs(style.weight, SkFontStyle::kNormal_Width,
                         style.italic ? SkFontStyle::kItalic_Slant : SkFontStyle::kUpright_Slant);
    sk_sp<SkTypeface> tf = fonts_.manager()->matchFamilyStyle(style.font_family_utf8.c_str(), fs);
    if (!tf) tf = fonts_.manager()->matchFamilyStyle(nullptr, fs);   // 回退到系统默认族
    if (!tf) return nullptr;
    return typefaces_.emplace(key, std::move(tf)).first->second;
}

/// 制表位网格宽度：向引擎要（排一个 `"\t"` 量它的宽度），按族+字号缓存。
/// 语义（"推进到下一个格点"）由 `layout_tab_line` 补，不在这里。
float SkiaBackend::tab_width(const TextStyle& style) {
    uint64_t key = hash_bytes(style.font_family_utf8);
    key = hash_mix(key, static_cast<uint64_t>(style.size * 4.0f));
    key = hash_mix(key, static_cast<uint64_t>(style.weight));
    key = hash_mix(key, style.italic ? 1u : 0u);
    if (const auto it = tab_widths_.find(key); it != tab_widths_.end()) return it->second;

    float w = 0.0f;
    if (unicode_ && font_collection_) {
        tlp::ParagraphStyle ps;
        tlp::TextStyle ts;
        ts.setColor(SK_ColorWHITE);
        ts.setFontSize(style.size > 0.0f ? style.size : 14.0f);
        ts.setFontFamilies({SkString(style.font_family_utf8.c_str())});
        if (auto b = tlp::ParagraphBuilder::make(ps, font_collection_, unicode_)) {
            b->pushStyle(ts);
            b->addText("\t", 1);
            if (auto p = b->Build()) {
                p->layout(1.0e6f);
                w = p->getLongestLine();
            }
        }
    }
    if (!(w > 0.0f)) w = (style.size > 0.0f ? style.size : 14.0f) * 4.0f;   // 兜底 4em
    return tab_widths_.emplace(key, w).first->second;
}

// 测量保留行尾空白的推进宽度。SkParagraph 的可见行宽会排除尾随空格，
// 不折行的文本使用保留空白的度量，保证光标位置与排版一致。
static bool is_crisp_bitmap_font(const TextStyle& style) {
    const float sz = style.size > 0.0f ? style.size : 14.0f;
    if (sz > 18.5f) return false;
    const std::string& f = style.font_family_utf8;
    return f == "SimSun" || f == "NSimSun" || f == "simsun" || f == "nsimsun" ||
           f == "宋体" || f == "新宋体";
}

static void configure_sk_font(SkFont& font, const TextStyle& style) {
    if (is_crisp_bitmap_font(style)) {
        font.setSubpixel(false);
        font.setEdging(SkFont::Edging::kAlias);
        font.setHinting(SkFontHinting::kFull);
        font.setEmbeddedBitmaps(true);
    } else {
        font.setSubpixel(true);
        font.setEdging(skia_port::font_edging());
    }
}

const SkiaBackend::Layout* SkiaBackend::layout_text(const TextRun& run, float max_width,
                                                    SkColor color, bool edit_line) {
    if (run.text == nullptr || run.style == nullptr || run.text->empty()) return nullptr;
    if (!unicode_) return nullptr;

    const TextStore& text = *run.text;
    const TextStyle& style = *run.style;

    uint64_t key = hash_bytes(text.utf8());
    key = hash_mix(key, text.revision());
    key = hash_mix(key, std::hash<float>{}(max_width));
    key = hash_mix(key, std::hash<float>{}(style.size));
    key = hash_mix(key, static_cast<uint64_t>(style.weight));
    key = hash_mix(key, hash_bytes(style.font_family_utf8));
    key = hash_mix(key, style.wrap ? 1u : 0u);
    key = hash_mix(key, style.ellipsis ? 1u : 0u);
    key = hash_mix(key, style.italic ? 1u : 0u);
    key = hash_mix(key, edit_line ? 1u : 0u);
    key = hash_mix(key, static_cast<uint64_t>(color));   // 颜色烘进 paragraph，必须进键

    if (const auto it = layouts_.find(key); it != layouts_.end()) return &it->second;
    if (layouts_.size() > 4096) layouts_.clear();   // 上限 4096，避免几千行代码页反复清缓存

    tlp::ParagraphStyle ps;
    ps.setTextAlign(tlp::TextAlign::kLeft);
    if (edit_line) ps.setApplyRoundingHack(false);
    if (style.ellipsis) {
        // 省略号是段落上的属性（m153 起不在 TextStyle 上），且必须配 maxLines=1
        ps.setMaxLines(1);
        ps.setEllipsis(SkString("\xE2\x80\xA6"));   // U+2026 …
    }

    tlp::TextStyle ts;
    ts.setColor(color);
    ts.setFontSize(style.size > 0.0f ? style.size : 14.0f);
    ts.setFontFamilies({SkString(style.font_family_utf8.c_str())});
    ts.setFontStyle(SkFontStyle(style.weight, SkFontStyle::kNormal_Width,
                                style.italic ? SkFontStyle::kItalic_Slant
                                             : SkFontStyle::kUpright_Slant));
    if (is_crisp_bitmap_font(style)) {
        ts.setFontEdging(SkFont::Edging::kAlias);
        ts.setSubpixel(false);
        ts.setFontHinting(SkFontHinting::kFull);
    } else {
        ts.setFontEdging(skia_port::font_edging());
    }

    auto builder = tlp::ParagraphBuilder::make(ps, font_collection_, unicode_);
    if (!builder) return nullptr;
    builder->pushStyle(ts);
    builder->addText(text.utf8().data(), text.utf8().size());
    std::unique_ptr<tlp::Paragraph> para = builder->Build();
    if (!para) return nullptr;

    // 不折行：给一个极大的宽度让引擎不折（相当于 DWrite 的 NO_WRAP）
    const float layout_width = style.wrap || (style.ellipsis && max_width > 0.0f)
        ? std::max(max_width, 1.0f) : 1.0e6f;
    para->layout(layout_width);

    Layout out;
    out.width = para->getLongestLine();
    out.height = para->getHeight();
    out.lines = static_cast<int32_t>(para->lineNumber());
    float widest = 0.0f;
    std::vector<tlp::LineMetrics> lines;
    para->getLineMetrics(lines);
    for (const auto& lm : lines) {
        if (lm.fWidth > widest) widest = static_cast<float>(lm.fWidth);
    }
    out.widest = widest > 0.0f ? widest : out.width;
    out.paragraph = std::move(para);
    return &layouts_.emplace(key, std::move(out)).first->second;
}

bool SkiaBackend::edit_line_positions(const TextRun& run, const size_t* offsets, size_t count,
                                      float* positions) {
    const std::string& utf8 = run.text->utf8();
    if (utf8.empty() || utf8.find('\t') != std::string::npos) return false;
    const Layout* layout = layout_text(run, 0.0f, SK_ColorBLACK, true);
    if (layout == nullptr) return false;

    // Only take the bulk path for one complete, unadjusted ASCII run. Painted
    // glyph origins can differ from caret boundaries (e.g. kerned AV pairs).
    const size_t n = utf8.size();
    if (layout->lines == 1 && count == n + 1 &&
        std::all_of(utf8.begin(), utf8.end(), [](unsigned char c) { return c >= 32 && c < 127; })) {
        bool complete = false;
        layout->paragraph->visit([&](int, const tlp::Paragraph::VisitorInfo* run) {
            if (!run || static_cast<size_t>(run->count) != n || run->origin.x() != 0 ||
                run->utf8Starts[n] != n) return;
            run->font.getXPos({run->glyphs, n}, {positions, n});
            for (size_t i = 0; i < n; ++i) {
                if (run->utf8Starts[i] != offsets[i] || run->positions[i].x() != positions[i]) return;
            }
            positions[n] = run->advanceX;
            complete = true;
        });
        if (complete) return true;
    }

    // SkParagraph 的选取接口使用 UTF-16；外层仍用 UTF-8 字符簇边界。
    size_t byte = 0;
    size_t units = 0;
    positions[0] = 0.0f;
    for (size_t i = 1; i < count; ++i) {
        const size_t start = units;
        for (; byte < offsets[i]; ++byte) {
            const auto ch = static_cast<unsigned char>(utf8[byte]);
            if ((ch & 0xc0u) != 0x80u) units += ch >= 0xf0u ? 2u : 1u;
        }
        float advance = 0.0f;
        for (size_t at = start; at < units;) {
            tlp::Paragraph::GlyphInfo glyph{};
            if (!layout->paragraph->getGlyphInfoAtUTF16Offset(at, &glyph)) {
                ++at;
                continue;
            }
            const auto& range = glyph.fGraphemeClusterTextRange;
            // ICU can attach a zero-width character to the previous editor cluster.
            // Attribute its shared box once, at the start of the shaped cluster.
            if (range.start >= start) advance += glyph.fGraphemeLayoutBounds.width();
            at = std::max(at + 1, range.end);
        }
        positions[i] = positions[i - 1] + advance;
    }
    return true;
}

// 图像
Image* SkiaBackend::decode(const void* data, size_t size, std::string& err) {
    if (data == nullptr || size == 0) {
        err = "参数无效";
        return nullptr;
    }
    sk_sp<SkData> blob = SkData::MakeWithCopy(data, size);
    if (!blob) {
        err = "内存分配失败";
        return nullptr;
    }
    std::unique_ptr<SkCodec> codec = SkCodec::MakeFromData(blob);
    if (!codec) {
        err = "解码失败或格式不支持";
        return nullptr;
    }
    const SkImageInfo src = codec->getInfo();
    const SkImageInfo info = src.makeColorType(kN32_SkColorType).makeAlphaType(kPremul_SkAlphaType);
    SkBitmap bitmap;
    if (!bitmap.tryAllocPixels(info)) {
        err = "位图分配失败（图片过大？）";
        return nullptr;
    }
    const SkCodec::Result r = codec->getPixels(info, bitmap.getPixels(), bitmap.rowBytes());
    if (r != SkCodec::kSuccess && r != SkCodec::kIncompleteInput) {
        err = "解码失败（result=" + std::to_string(static_cast<int>(r)) + "）";
        return nullptr;
    }
    sk_sp<SkImage> image = SkImages::RasterFromBitmap(bitmap);
    if (!image) {
        err = "创建 SkImage 失败";
        return nullptr;
    }
    return new SkiaImage(std::move(image),
                         SizeF{static_cast<float>(src.width()), static_cast<float>(src.height())});
}

Image* SkiaBackend::load_image_from_file(const std::string& utf8_path, std::string& err) {
    if (utf8_path.empty()) {
        err = "路径为空";
        return nullptr;
    }
    std::vector<uint8_t> bytes;
    if (!read_file(utf8_path, bytes)) {
        err = "打不开文件";
        return nullptr;
    }
    return decode(bytes.data(), bytes.size(), err);
}

Image* SkiaBackend::load_image_from_memory(const void* data, size_t size, std::string& err) {
    return decode(data, size, err);
}

Image* SkiaBackend::create_image_bgra(int32_t width, int32_t height, const void* bgra_pixels,
                                      int32_t stride, std::string& err) {
    if (width <= 0 || height <= 0 || bgra_pixels == nullptr || stride < width * 4) {
        err = "BGRA 参数无效";
        return nullptr;
    }
    const SkImageInfo info =
        SkImageInfo::Make(width, height, kBGRA_8888_SkColorType, kPremul_SkAlphaType);
    SkPixmap pix(info, bgra_pixels, static_cast<size_t>(stride));
    sk_sp<SkImage> image = SkImages::RasterFromPixmapCopy(pix);
    if (!image) {
        err = "创建 SkImage (BGRA) 失败";
        return nullptr;
    }
    return new SkiaImage(std::move(image),
                         SizeF{static_cast<float>(width), static_cast<float>(height)});
}

void SkiaBackend::destroy_image(Image* image) { delete image; }


//  SkiaSurface

SkiaSurface::SkiaSurface(SkiaBackend& backend, void* native_window, int w, int h)
    : backend_(backend), window_(native_window),
      width_(w > 0 ? w : 1), height_(h > 0 ? h : 1) {
    recreate(width_, height_);
}

bool SkiaSurface::recreate(int w, int h) {
    if (w <= 0 || h <= 0) return false;
    const auto props = skia_port::surface_props();
    surface_.reset();
    gpu_target_.reset();
    if (auto* gpu = backend_.gpu()) {
        gpu_target_ = gpu->create_target(window_, w, h, props);
        if (gpu_target_) surface_ = gpu_target_->surface();
    }
    if (!surface_) {
        gpu_target_.reset();
        surface_ = SkSurfaces::Raster(
            SkImageInfo::Make(w, h, kBGRA_8888_SkColorType, kPremul_SkAlphaType), &props);
        if (!surface_) return false;
    }
    width_ = w;
    height_ = h;
    clip_depth_ = 0;
    scale_pushed_ = false;
    return true;
}

bool SkiaSurface::resize(int w, int h) {
    if (w <= 0 || h <= 0) return false;
    if (w == width_ && h == height_ && surface_) return true;
    return recreate(w, h);
}

void SkiaSurface::reset_clip_stack() {
    if (!surface_) return;
    while (clip_depth_ > 0) {
        surface_->getCanvas()->restore();
        --clip_depth_;
    }
}

void SkiaSurface::begin() {
    // Restore any unbalanced transforms from the previous frame.
    if (!surface_ && !recreate(width_, height_)) return;
    if (gpu_target_) (void)gpu_target_->activate();
    reset_clip_stack();
    if (scale_pushed_ && surface_) {
        surface_->getCanvas()->restore();
        scale_pushed_ = false;
    }
    if (surface_ && scale_ != 1.0f) {
        surface_->getCanvas()->save();
        surface_->getCanvas()->scale(scale_, scale_);
        scale_pushed_ = true;
    }
}

void SkiaSurface::end() {
    if (gpu_target_) (void)gpu_target_->activate();
    reset_clip_stack();
    if (scale_pushed_ && surface_) {
        surface_->getCanvas()->restore();
        scale_pushed_ = false;
    }
    if (gpu_target_ && !window_) (void)gpu_target_->flush();
}

void SkiaSurface::present() {
    present_physical(RectF{0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_)});
}

/// 只向窗口上传脏区（region 为逻辑 DIP，按 scale_ 外扩到物理像素后上传），复用整帧的 Skia 光栅表面。
void SkiaSurface::present_region(const RectF& region) {
    if (gpu_target_) {
        present_physical(RectF{0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_)});
        return;
    }
    if (scale_ == 1.0f) {
        present_physical(region);
        return;
    }
    const float x0 = std::floor(region.x * scale_);
    const float y0 = std::floor(region.y * scale_);
    const float x1 = std::ceil((region.x + region.w) * scale_);
    const float y1 = std::ceil((region.y + region.h) * scale_);
    present_physical(RectF{x0, y0, x1 - x0, y1 - y0});
}

void SkiaSurface::present_physical(const RectF& region) {
    if (!window_ || !surface_) return;
    if (gpu_target_) {
        gpu_target_->present();
        return;
    }

    SkPixmap pixmap;
    if (!surface_->peekPixels(&pixmap)) return;

    const RectF full{0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_)};
    const RectF area = clip_to(region, full);
    if (empty(area)) return;

    skia_port::present_bgra(window_, pixmap, area, present_buffer_);
}

bool SkiaSurface::save_png(const std::string& path_utf8) {
    if (!surface_) return false;
    GrDirectContext* enc_ctx = nullptr;
    if (gpu_target_) {
        enc_ctx = gpu_target_->flush();
        if (!enc_ctx) return false;
    }
    sk_sp<SkImage> image = surface_->makeImageSnapshot();
    if (!image) return false;
    sk_sp<SkData> data = SkPngEncoder::Encode(enc_ctx, image.get(), SkPngEncoder::Options{});
    if (!data || data->isEmpty()) return false;
    if (path_utf8.empty()) return false;
    std::ofstream file(native_path(path_utf8), std::ios::binary);
    file.write(static_cast<const char*>(data->data()), static_cast<std::streamsize>(data->size()));
    file.close();
    return static_cast<bool>(file);
}

// 绘制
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

// 文本
SizeF SkiaSurface::measure_text(const TextRun& run, float max_width) {
    if (run.text == nullptr || run.style == nullptr || run.text->empty()) return SizeF{};
    const TextStyle& style = *run.style;

    // 不折行、不省略 ⇒ 用 SkFont 的 advance（含行尾空白），这才是编辑框逐簇宽度表要的口径。
    //
    // `\t` 由 `layout_tab_line` 补上"推进到下一个制表位"的语义（SkParagraph 只有固定宽度、
    // 而且会把尾随 tab 裁掉 ⇒ 前缀相减会把它算成 0）。draw_text 走同一个函数，两边自洽。
    const bool has_tab = run.text->utf8().find('\t') != std::string::npos;
    if (!style.wrap && !style.ellipsis) {
        sk_sp<SkTypeface> tf = backend_.typeface(style);
        if (!tf) return SizeF{};
        SkFont font(tf, style.size > 0.0f ? style.size : 14.0f);
        configure_sk_font(font, style);

        SkFontMetrics fm{};
        if (!font.getMetrics(&fm)) return SizeF{};
        const float line_h = -fm.fAscent + fm.fDescent + fm.fLeading;
        const float tab_w = has_tab ? backend_.tab_width(style) : 0.0f;

        float widest = 0.0f;
        int   lines = 0;
        const std::string& utf8 = run.text->utf8();
        size_t start = 0;
        while (true) {
            const size_t nl = utf8.find('\n', start);
            const size_t end = (nl == std::string::npos) ? utf8.size() : nl;
            const std::string_view line(utf8.data() + start, end - start);
            const float w = has_tab
                                ? layout_tab_line(font, line, tab_w).width
                                : font.measureText(line.data(), line.size(), SkTextEncoding::kUTF8);
            if (w > widest) widest = w;
            ++lines;
            if (nl == std::string::npos) break;
            start = nl + 1;
        }
        return SizeF{widest, line_h * static_cast<float>(lines)};
    }

    const SkiaBackend::Layout* layout =
        backend_.layout_text(run, max_width, to_sk(rgba(255, 255, 255, 255)));
    if (layout == nullptr) return SizeF{};
    return SizeF{layout->width, layout->height};
}

TextLineMetrics SkiaSurface::measure_text_lines(const TextRun& run, float max_width) {
    if (run.text == nullptr || run.style == nullptr || run.text->empty()) {
        return TextLineMetrics{0, 0.0f};
    }
    const SkiaBackend::Layout* layout =
        backend_.layout_text(run, max_width, to_sk(rgba(255, 255, 255, 255)));
    if (layout == nullptr) return TextLineMetrics{0, 0.0f};
    return TextLineMetrics{layout->lines, layout->widest};
}

std::vector<int32_t> SkiaSurface::text_line_starts(const TextRun& run, float max_width) {
    std::vector<int32_t> out;
    if (run.text == nullptr || run.style == nullptr || run.text->empty()) return out;
    const SkiaBackend::Layout* layout =
        backend_.layout_text(run, max_width, to_sk(rgba(255, 255, 255, 255)));
    if (layout == nullptr || !layout->paragraph) return out;
    std::vector<tlp::LineMetrics> lines;
    layout->paragraph->getLineMetrics(lines);
    if (lines.empty()) return out;
    std::vector<size_t> starts;
    starts.reserve(lines.size());
    for (const auto& lm : lines) starts.push_back(static_cast<size_t>(lm.fStartIndex));
    return alg::utf16_starts_to_utf8_offsets(run.text->utf8(), starts);
}

void SkiaSurface::draw_edit_line(const TextRun& run, const RectF& rect, Color color) {
    if (!surface_) return;
    if (run.text->utf8().find('\t') != std::string::npos) {
        draw_text(run, rect, color, HAlign::Left, VAlign::Middle);
        return;
    }
    const auto* layout = backend_.layout_text(run, 0.0f, SK_ColorBLACK, true);
    if (layout == nullptr) return;
    EditLinePainter painter(*surface_->getCanvas(), to_sk(color));
    const float draw_x = (run.style && is_crisp_bitmap_font(*run.style)) ? std::round(rect.x) : rect.x;
    layout->paragraph->paint(&painter, draw_x,
                             std::round(rect.y + (rect.h - layout->height) * 0.5f));
}

void SkiaSurface::draw_text(const TextRun& run, const RectF& rect, Color c, HAlign h, VAlign v) {
    if (!surface_ || run.text == nullptr || run.style == nullptr || run.text->empty()) return;
    SkCanvas* canvas = surface_->getCanvas();

    // 含 `\t`：与 `measure_text` 走同一个 `layout_tab_line` ⇒ 量到的与画出来的一致。
    // （SkParagraph 的 tab 是固定宽度且会裁掉尾随 tab，用它画就会与光标位置脱节）
    if (run.text->utf8().find('\t') != std::string::npos) {
        sk_sp<SkTypeface> tf = backend_.typeface(*run.style);
        if (!tf) return;
        SkFont font(tf, run.style->size > 0.0f ? run.style->size : 14.0f);
        configure_sk_font(font, *run.style);
        SkFontMetrics fm{};
        if (!font.getMetrics(&fm)) return;
        const float line_h = -fm.fAscent + fm.fDescent + fm.fLeading;
        const float tab_w = backend_.tab_width(*run.style);
        const SizeF size = measure_text(run, rect.w);

        float x = rect.x;
        float y = rect.y;
        switch (h) {
            case HAlign::Center: x += (rect.w - size.w) * 0.5f; break;
            case HAlign::Right:  x += rect.w - size.w; break;
            case HAlign::Left:   break;
        }
        switch (v) {
            case VAlign::Middle: y += (rect.h - size.h) * 0.5f; break;
            case VAlign::Bottom: y += rect.h - size.h; break;
            case VAlign::Top:    break;
        }
        y = std::round(y);

        SkPaint p;
        p.setAntiAlias(true);
        p.setColor(to_sk(c));

        canvas->save();
        canvas->clipRect(to_sk(rect), SkClipOp::kIntersect, false);
        const std::string& utf8 = run.text->utf8();
        float  baseline = std::round(y - fm.fAscent);
        size_t start = 0;
        while (true) {
            const size_t nl = utf8.find('\n', start);
            const size_t end = (nl == std::string::npos) ? utf8.size() : nl;
            const std::string_view line(utf8.data() + start, end - start);
            const TabLine tl = layout_tab_line(font, line, tab_w);
            for (size_t k = 0; k < tl.segs.size(); ++k) {
                const size_t from = tl.segs[k].first;
                const size_t len = tl.segs[k].second - tl.segs[k].first;
                canvas->drawString(SkString(line.data() + from, len), x + tl.xs[k], baseline, font,
                                   p);
            }
            if (nl == std::string::npos) break;
            start = nl + 1;
            baseline += line_h;
        }
        canvas->restore();
        return;
    }

    const SkiaBackend::Layout* layout = backend_.layout_text(run, rect.w, to_sk(c));
    if (layout != nullptr && layout->paragraph) {
        float x = rect.x;
        float y = rect.y;
        switch (h) {
            case HAlign::Center: x += (rect.w - layout->width) * 0.5f; break;
            case HAlign::Right:  x += rect.w - layout->width; break;
            case HAlign::Left:   break;
        }
        switch (v) {
            case VAlign::Middle: y += (rect.h - layout->height) * 0.5f; break;
            case VAlign::Bottom: y += rect.h - layout->height; break;
            case VAlign::Top:    break;
        }
        y = std::round(y);
        if (is_crisp_bitmap_font(*run.style)) x = std::round(x);
        canvas->save();
        canvas->clipRect(to_sk(rect), SkClipOp::kIntersect, false);   // 与 D2D 的 layout 边界等价
        layout->paragraph->paint(canvas, x, y);
        canvas->restore();
        return;
    }

    // 兜底：没有 SkParagraph（ICU 数据缺失）时用 SkFont 直接画，不折行、不省略
    sk_sp<SkTypeface> tf = backend_.typeface(*run.style);
    if (!tf) return;
    SkFont font(tf, run.style->size > 0.0f ? run.style->size : 14.0f);
    configure_sk_font(font, *run.style);
    SkFontMetrics fm{};
    if (!font.getMetrics(&fm)) return;
    const float line_h = -fm.fAscent + fm.fDescent + fm.fLeading;
    const SizeF size = measure_text(run, rect.w);

    float x = rect.x;
    float y = rect.y;
    switch (h) {
        case HAlign::Center: x += (rect.w - size.w) * 0.5f; break;
        case HAlign::Right:  x += rect.w - size.w; break;
        case HAlign::Left:   break;
    }
    switch (v) {
        case VAlign::Middle: y += (rect.h - size.h) * 0.5f; break;
        case VAlign::Bottom: y += rect.h - size.h; break;
        case VAlign::Top:    break;
    }
    y = std::round(y);

    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(to_sk(c));
    const std::string& utf8 = run.text->utf8();
    size_t start = 0;
    float  baseline = std::round(y - fm.fAscent);
    while (true) {
        const size_t nl = utf8.find('\n', start);
        const size_t end = (nl == std::string::npos) ? utf8.size() : nl;
        canvas->drawString(SkString(utf8.data() + start, end - start), x, baseline, font, p);
        if (nl == std::string::npos) break;
        start = nl + 1;
        baseline += line_h;
    }
}

/// 指定字号绘制：只换字号，其余排版属性照 owner 的样式（与 D2D 实现同义）
bool SkiaSurface::draw_text_sized(const TextRun& run, const RectF& rect, Color c, HAlign h,
                                  VAlign v, float size_pt) {
    if (size_pt <= 0.0f || run.style == nullptr) {
        draw_text(run, rect, c, h, v);
        return false;
    }
    TextStyle sized = *run.style;
    sized.size = size_pt;
    const TextRun sized_run{run.text, &sized};
    draw_text(sized_run, rect, c, h, v);
    return true;
}

/// 指定字重绘制：只换 weight（100..900），其余排版属性照 owner 样式，不污染控件状态
bool SkiaSurface::draw_text_weighted(const TextRun& run, const RectF& rect, Color c, HAlign h,
                                     VAlign v, int32_t weight) {
    if (weight <= 0 || run.style == nullptr) {
        draw_text(run, rect, c, h, v);
        return false;
    }
    TextStyle weighted = *run.style;
    weighted.weight = std::clamp(weight, 100, 900);
    const TextRun w_run{run.text, &weighted};
    draw_text(w_run, rect, c, h, v);
    return true;
}

bool SkiaSurface::draw_text_effect(const TextRun& run, const RectF& rect, HAlign h, VAlign v,
                                   const TextEffectStyle& fx) {
    if (!surface_ || run.text == nullptr || run.style == nullptr || run.text->empty()) return false;
    TextStyle st = *run.style;
    if (fx.size_pt > 0.0f) st.size = fx.size_pt;
    if (fx.weight > 0) st.weight = std::clamp(fx.weight, 100, 900);
    if (fx.italic) st.italic = true;

    // 普通模式直接走 SkParagraph（具备完整多脚本/CJK/Emoji 回退链，避免移动端中文变方块）
    if (fx.kind == 0) {
        const TextRun plain_run{run.text, &st};
        draw_text(plain_run, rect, fx.fill, h, v);
        return true;
    }

    sk_sp<SkTypeface> tf = backend_.typeface(st);
    const std::string& utf8 = run.text->utf8();
    // 若当前字体缺少非 ASCII 字形（例如拉丁字体画中文），优先按码点查系统回退字体（Android NotoSansCJK 等）
    for (size_t i = 0; i < utf8.size(); ++i) {
        const unsigned char b = static_cast<unsigned char>(utf8[i]);
        if (b >= 0x80u) {
            SkUnichar cp = 0;
            if ((b & 0xE0u) == 0xC0u && i + 1 < utf8.size()) {
                cp = ((b & 0x1Fu) << 6) | (static_cast<unsigned char>(utf8[i + 1]) & 0x3Fu);
            } else if ((b & 0xF0u) == 0xE0u && i + 2 < utf8.size()) {
                cp = ((b & 0x0Fu) << 12) |
                     ((static_cast<unsigned char>(utf8[i + 1]) & 0x3Fu) << 6) |
                     (static_cast<unsigned char>(utf8[i + 2]) & 0x3Fu);
            } else if ((b & 0xF8u) == 0xF0u && i + 3 < utf8.size()) {
                cp = ((b & 0x07u) << 18) |
                     ((static_cast<unsigned char>(utf8[i + 1]) & 0x3Fu) << 12) |
                     ((static_cast<unsigned char>(utf8[i + 2]) & 0x3Fu) << 6) |
                     (static_cast<unsigned char>(utf8[i + 3]) & 0x3Fu);
            }
            if (cp != 0 && (!tf || tf->unicharToGlyph(cp) == 0)) {
                const SkFontStyle fs(st.weight, SkFontStyle::kNormal_Width,
                                     st.italic ? SkFontStyle::kItalic_Slant : SkFontStyle::kUpright_Slant);
                if (SkFontMgr* mgr = backend_.font_manager()) {
                    if (auto matched = mgr->matchFamilyStyleCharacter(nullptr, fs, nullptr, 0, cp)) {
                        tf = std::move(matched);
                    }
                }
                if (!tf || tf->unicharToGlyph(cp) == 0) {
                    TextStyle fb = st;
                    fb.font_family_utf8 = default_font_family;
                    if (auto cjk = backend_.typeface(fb)) tf = std::move(cjk);
                }
            }
            break;
        }
    }
    if (!tf) return false;

    const float fsize = st.size > 0.0f ? st.size : 14.0f;
    SkFont font(tf, fsize);
    font.setSubpixel(true);
    font.setEdging(SkFont::Edging::kAntiAlias);
    SkFontMetrics fm{};
    if (!font.getMetrics(&fm)) return false;

    const float text_w = font.measureText(utf8.data(), utf8.size(), SkTextEncoding::kUTF8);
    const float text_h = -fm.fAscent + fm.fDescent;
    float x = rect.x;
    float y = rect.y;
    switch (h) {
        case HAlign::Center: x += (rect.w - text_w) * 0.5f; break;
        case HAlign::Right:  x += rect.w - text_w; break;
        case HAlign::Left:   break;
    }
    switch (v) {
        case VAlign::Middle: y += (rect.h - text_h) * 0.5f; break;
        case VAlign::Bottom: y += rect.h - text_h; break;
        case VAlign::Top:    break;
    }
    const float baseline = y - fm.fAscent;
    const SkString str(utf8.data(), utf8.size());
    SkCanvas* canvas = surface_->getCanvas();

    auto make_stroke_paint = [&](Color sc, float sw) {
        SkPaint p;
        p.setAntiAlias(true);
        p.setStyle(SkPaint::kStroke_Style);
        p.setStrokeWidth(sw > 0.0f ? sw : 1.5f);
        p.setStrokeJoin(SkPaint::kRound_Join);
        p.setStrokeCap(SkPaint::kRound_Cap);
        p.setColor(to_sk(sc));
        return p;
    };
    auto make_fill_paint = [&](Color fc) {
        SkPaint p;
        p.setAntiAlias(true);
        p.setStyle(SkPaint::kFill_Style);
        p.setColor(to_sk(fc));
        return p;
    };

    switch (fx.kind) {
        case 1: { // OUTLINE / HOLLOW
            if (fx.fill.a > 0) {
                canvas->drawString(str, x, baseline, font, make_fill_paint(fx.fill));
            }
            const Color sc = fx.stroke.a > 0 ? fx.stroke : Color{32, 36, 44, 255};
            canvas->drawString(str, x, baseline, font, make_stroke_paint(sc, fx.stroke_width));
            break;
        }
        case 2: { // SHADOW
            if (fx.shadow.a > 0) {
                SkPaint sp = make_fill_paint(fx.shadow);
                sp.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, 1.4f));
                canvas->drawString(str, x + fx.shadow_dx, baseline + fx.shadow_dy, font, sp);
            }
            if (fx.stroke.a > 0 && fx.stroke_width > 0.0f) {
                canvas->drawString(str, x, baseline, font, make_stroke_paint(fx.stroke, fx.stroke_width));
            }
            canvas->drawString(str, x, baseline, font, make_fill_paint(fx.fill));
            break;
        }
        case 3: { // CUBE3D (extruded steps)
            const int32_t steps = std::clamp(fx.extrude_steps > 0 ? fx.extrude_steps : 5, 1, 20);
            const float step_x = (fx.shadow_dx != 0.0f ? fx.shadow_dx : 1.0f) / static_cast<float>(steps) *
                                 static_cast<float>(std::min(steps, 6));
            const float step_y = (fx.shadow_dy != 0.0f ? fx.shadow_dy : 1.0f) / static_cast<float>(steps) *
                                 static_cast<float>(std::min(steps, 6));
            const Color base_s = fx.shadow.a > 0 ? fx.shadow : Color{40, 56, 84, 255};
            for (int32_t k = steps; k >= 1; --k) {
                const float t = static_cast<float>(k) / static_cast<float>(steps);
                const float shade = 0.65f + 0.35f * (1.0f - t);
                Color layer{
                    static_cast<uint8_t>(std::clamp(base_s.r * shade, 0.0f, 255.0f)),
                    static_cast<uint8_t>(std::clamp(base_s.g * shade, 0.0f, 255.0f)),
                    static_cast<uint8_t>(std::clamp(base_s.b * shade, 0.0f, 255.0f)),
                    base_s.a,
                };
                const float ox = step_x * (static_cast<float>(k) / static_cast<float>(steps)) * 2.4f;
                const float oy = step_y * (static_cast<float>(k) / static_cast<float>(steps)) * 2.4f;
                canvas->drawString(str, x + ox, baseline + oy, font, make_fill_paint(layer));
            }
            if (fx.stroke.a > 0 && fx.stroke_width > 0.0f) {
                canvas->drawString(str, x, baseline, font, make_stroke_paint(fx.stroke, fx.stroke_width));
            }
            canvas->drawString(str, x, baseline, font, make_fill_paint(fx.fill));
            break;
        }
        case 4: { // GRADIENT
            if (fx.shadow.a > 0 && (fx.shadow_dx != 0.0f || fx.shadow_dy != 0.0f)) {
                SkPaint sp = make_fill_paint(fx.shadow);
                sp.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, 1.2f));
                canvas->drawString(str, x + fx.shadow_dx, baseline + fx.shadow_dy, font, sp);
            }
            constexpr float kPi = 3.14159265358979323846f;
            const float theta = (fx.gradient_angle_deg - 90.0f) * (kPi / 180.0f);
            const float dx = std::cos(theta);
            const float dy = std::sin(theta);
            const float cx = x + text_w * 0.5f;
            const float cy = y + text_h * 0.5f;
            const float hl = std::max(1.0f, std::fabs(dx) * text_w * 0.5f + std::fabs(dy) * text_h * 0.5f);
            const SkPoint pts[2] = {SkPoint::Make(cx - dx * hl, cy - dy * hl),
                                    SkPoint::Make(cx + dx * hl, cy + dy * hl)};
            const SkColor4f cols[2] = {to_sk4f(fx.fill), to_sk4f(fx.fill_end)};
            const float pos[2] = {0.0f, 1.0f};
            const SkGradient grad(
                SkGradient::Colors(SkSpan<const SkColor4f>(cols, 2), SkSpan<const float>(pos, 2),
                                   SkTileMode::kClamp),
                SkGradient::Interpolation{});
            SkPaint gp;
            gp.setAntiAlias(true);
            gp.setShader(SkShaders::LinearGradient(pts, grad));
            if (fx.stroke.a > 0 && fx.stroke_width > 0.0f) {
                canvas->drawString(str, x, baseline, font, make_stroke_paint(fx.stroke, fx.stroke_width));
            }
            canvas->drawString(str, x, baseline, font, gp);
            break;
        }
        case 5:   // EMBOSS (Sunrise: top-left highlight, bottom-right dark)
        case 6: { // ENGRAVE (Sunset: top-left dark, bottom-right highlight)
            const Color hi{255, 255, 255, 230};
            const Color lo = fx.shadow.a > 0 ? fx.shadow : Color{40, 48, 60, 210};
            const Color tl = (fx.kind == 5) ? hi : lo;
            const Color br = (fx.kind == 5) ? lo : hi;
            canvas->drawString(str, x - 1.2f, baseline - 1.2f, font, make_fill_paint(tl));
            canvas->drawString(str, x + 1.2f, baseline + 1.2f, font, make_fill_paint(br));
            canvas->drawString(str, x, baseline, font, make_fill_paint(fx.fill));
            break;
        }
        default: { // PLAIN
            canvas->drawString(str, x, baseline, font, make_fill_paint(fx.fill));
            break;
        }
    }
    return true;
}

// 图像
void SkiaSurface::draw_image(const Image& image, const RectF& dst, uint8_t opacity) {
    const SizeF size = image.size();
    draw_image_rect(image, dst, RectF{0.0f, 0.0f, size.w, size.h}, opacity);
}

void SkiaSurface::draw_image_rect(const Image& image, const RectF& dst, const RectF& src,
                                  uint8_t opacity) {
    if (!surface_ || empty(dst) || empty(src)) return;
    const SkiaImage* sk_image = backend_.as_skia_image(image);
    if (sk_image == nullptr || !sk_image->image()) return;

    SkPaint p;
    p.setAntiAlias(true);
    p.setAlphaf(static_cast<float>(opacity) / 255.0f);
    surface_->getCanvas()->drawImageRect(
        sk_image->image(), to_sk(src), to_sk(dst),
        SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kNone), &p,
        SkCanvas::kStrict_SrcRectConstraint);
}


std::unique_ptr<RenderBackend> create_render_backend() {
    return std::make_unique<SkiaBackend>();
}

} // namespace alg
