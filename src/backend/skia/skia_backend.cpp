// Skia 后端：生命周期、表面呈现、图像编解码与后端工厂。
#include "backend/skia/skia_backend_internal.h"

#include <fstream>

#include "include/codec/SkCodec.h"
#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurfaceProps.h"
#include "include/encode/SkPngEncoder.h"

namespace alg {
namespace skia_detail {
namespace {

bool read_file(const std::string& utf8_path, std::vector<uint8_t>& out) {
    std::ifstream file(native_path(utf8_path), std::ios::binary | std::ios::ate);
    const std::streamoff size = file.tellg();
    if (size <= 0 || size > (1ll << 30)) return false;
    out.resize(static_cast<size_t>(size));
    file.seekg(0);
    return static_cast<bool>(file.read(reinterpret_cast<char*>(out.data()), size));
}

} // namespace

// SkiaBackend 生命周期与图像资源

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

// SkiaSurface 生命周期、呈现与图像绘制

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

} // namespace skia_detail

std::unique_ptr<RenderBackend> create_render_backend() {
    return std::make_unique<skia_detail::SkiaBackend>();
}

} // namespace alg
