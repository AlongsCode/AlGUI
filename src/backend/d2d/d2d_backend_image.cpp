// Windows Direct2D 后端：WIC 图像编解码、位图缓存上传与离屏 PNG 导出。
#include "backend/d2d/d2d_backend_internal.h"

#include <cstring>
#include <new>

namespace alg::d2d_detail {

// 图像资源与 WIC 解码

ID2D1Bitmap1* D2DBackend::bitmap_for(const D2DImage& image) {
    if (&image.owner_ != this || !device_.loader) return nullptr;
    if (!image.bitmap_) {
        const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_NONE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
#ifdef ALGUI_D2D_RECOVERY_TEST
        note_test_bitmap_upload();
#endif
        const HRESULT hr = device_.loader->CreateBitmap(
            D2D1::SizeU(image.width_, image.height_), image.pixels_.get(), image.width_ * 4u,
            &props, &image.bitmap_);
        if (!check_device_result(hr)) return nullptr;
    }
    return image.bitmap_.Get();
}

Image* D2DBackend::cache_image(UINT width, UINT height, std::unique_ptr<BYTE[]> pixels, std::string& err) {
    // 解码时保留可用于设备恢复的像素。未绘制的图像不在 D3D 队列中创建纹理。
    // 首次绘制和设备重建后都由 bitmap_for 上传，避免每次销毁都强制 Flush。
    if (!ensure_device() || width > device_.loader->GetMaximumBitmapSize() ||
        height > device_.loader->GetMaximumBitmapSize()) {
        err = "D2D 设备不可用或图像尺寸超出限制";
        return nullptr;
    }
    auto image = std::make_unique<D2DImage>(*this, width, height, std::move(pixels));
    images_.insert(image.get());
    return image.release();
}

Image* D2DBackend::wrap_wic_source(IWICBitmapSource* source, std::string& err) {
    if (wic_ == nullptr) {
        err = "解码上下文未初始化";
        return nullptr;
    }
    // 统一转成 32bpp 预乘 BGRA：与 D2D 目标的像素格式一致，省一次绘制期转换
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(wic_->CreateFormatConverter(&converter))) {
        err = "创建格式转换器失败";
        return nullptr;
    }
    if (FAILED(converter->Initialize(source, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                     nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        err = "像素格式转换失败";
        return nullptr;
    }

    UINT width = 0;
    UINT height = 0;
    if (FAILED(converter->GetSize(&width, &height)) || width == 0 || height == 0 ||
        width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) {
        err = "图像尺寸无效或超出 D3D11 限制";
        return nullptr;
    }
    const UINT bytes = width * height * 4u;
    std::unique_ptr<BYTE[]> pixels(new (std::nothrow) BYTE[bytes]);
    if (!pixels || FAILED(converter->CopyPixels(nullptr, width * 4u, bytes, pixels.get()))) {
        err = "读取位图像素失败";
        return nullptr;
    }
    return cache_image(width, height, std::move(pixels), err);
}

Image* D2DBackend::load_image_from_file(const std::string& utf8_path, std::string& err) {
    const std::wstring path = widen_utf8(utf8_path);
    if (path.empty()) {
        err = "路径为空";
        return nullptr;
    }
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(wic_->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                               WICDecodeMetadataCacheOnLoad, &decoder))) {
        err = "打不开文件或格式不支持";
        return nullptr;
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) {
        err = "读取首帧失败";
        return nullptr;
    }
    return wrap_wic_source(frame.Get(), err);
}

Image* D2DBackend::load_image_from_memory(const void* data, size_t size, std::string& err) {
    if (wic_ == nullptr || data == nullptr || size == 0 || size > MAXDWORD) {
        err = "参数无效";
        return nullptr;
    }
    ComPtr<IWICStream> stream;
    if (FAILED(wic_->CreateStream(&stream))) {
        err = "创建流失败";
        return nullptr;
    }
    if (FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(static_cast<const BYTE*>(data)),
                                            static_cast<DWORD>(size)))) {
        err = "初始化内存流失败（大小超过 4GB？）";
        return nullptr;
    }
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(wic_->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad,
                                             &decoder))) {
        err = "解码失败或格式不支持";
        return nullptr;
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) {
        err = "读取首帧失败";
        return nullptr;
    }
    return wrap_wic_source(frame.Get(), err);
}

Image* D2DBackend::create_image_bgra(int32_t width, int32_t height, const void* bgra_pixels,
                                     int32_t stride, std::string& err) {
    if (!bgra_pixels || width <= 0 || height <= 0 ||
        width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
        stride < width * 4 || static_cast<size_t>(stride) > SIZE_MAX / static_cast<size_t>(height)) {
        err = "参数无效";
        return nullptr;
    }
    const size_t row_bytes = static_cast<size_t>(width) * 4u;
    std::unique_ptr<BYTE[]> pixels(new (std::nothrow) BYTE[row_bytes * height]);
    if (!pixels) {
        err = "分配 BGRA 像素缓冲失败";
        return nullptr;
    }
    for (int32_t y = 0; y < height; ++y) {
        std::memcpy(pixels.get() + y * row_bytes,
                    static_cast<const BYTE*>(bgra_pixels) + static_cast<size_t>(y) * stride, row_bytes);
    }
    return cache_image(width, height, std::move(pixels), err);
}

void D2DBackend::destroy_image(Image* image) {
    images_.erase(static_cast<D2DImage*>(image));
    delete image;                     // Image 有虚析构，D2DImage 的 ComPtr 会释放位图
}

// 离屏 PNG 编码与图像绘制

/// PNG 编码与 CPU 回读用的 WIC 位图（不是渲染目标）
bool D2DSurface::create_encoding_bitmap() {
    if (backend_.wic() == nullptr) return false;
    wic_.Reset();
    return SUCCEEDED(backend_.wic()->CreateBitmap(
        static_cast<UINT>(width_), static_cast<UINT>(height_),
        GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &wic_));
}

bool D2DSurface::save_png(const std::string& path_utf8) {
    if (!offscreen_ || !backend_.wic()) return false;
    if (FAILED(last_hr_)) return false;      // 这一帧本来就没画成功，不要导出误导性的图
    if (!wic_ && !create_encoding_bitmap()) return false;

    // GPU → CPU 回读 → 写入 WIC 位图（与窗口呈现共用同一套回读）
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (!map_staging(mapped)) return false;

    const UINT row_bytes = static_cast<UINT>(width_) * 4u;
    bool copied = false;
    {
        WICRect rc{0, 0, width_, height_};
        ComPtr<IWICBitmapLock> lock;
        if (SUCCEEDED(wic_->Lock(&rc, WICBitmapLockWrite, &lock))) {
            UINT  stride = 0;
            UINT  capacity = 0;
            BYTE* dst = nullptr;
            if (SUCCEEDED(lock->GetStride(&stride)) &&
                SUCCEEDED(lock->GetDataPointer(&capacity, &dst)) && dst != nullptr) {
                const auto* src = static_cast<const BYTE*>(mapped.pData);
                for (int y = 0; y < height_; ++y) {
                    std::memcpy(dst + static_cast<size_t>(y) * stride,
                                src + static_cast<size_t>(y) * mapped.RowPitch, row_bytes);
                }
                copied = true;
            }
        }
    }
    unmap_staging();
    if (!copied) return false;

    const std::wstring path = widen_utf8(path_utf8);
    if (path.empty()) return false;

    ComPtr<IWICStream> stream;
    if (FAILED(backend_.wic()->CreateStream(&stream))) return false;
    if (FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE))) return false;

    ComPtr<IWICBitmapEncoder> encoder;
    if (FAILED(backend_.wic()->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder))) return false;
    if (FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))) return false;

    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2>         props;
    if (FAILED(encoder->CreateNewFrame(&frame, &props))) return false;
    if (FAILED(frame->Initialize(props.Get()))) return false;
    if (FAILED(frame->SetSize(static_cast<UINT>(width_), static_cast<UINT>(height_)))) return false;

    WICPixelFormatGUID format = GUID_WICPixelFormat32bppPBGRA;
    if (FAILED(frame->SetPixelFormat(&format))) return false;
    if (FAILED(frame->WriteSource(wic_.Get(), nullptr))) return false;
    if (FAILED(frame->Commit())) return false;
    return SUCCEEDED(encoder->Commit());
}

void D2DSurface::draw_image(const Image& image, const RectF& dst, uint8_t opacity) {
    const SizeF size = image.size();
    draw_image_rect(image, dst, RectF{0.0f, 0.0f, size.w, size.h}, opacity);
}

void D2DSurface::draw_image_rect(const Image& image, const RectF& dst, const RectF& src,
                                 uint8_t opacity) {
    if (ctx_ == nullptr) return;
    // dynamic_cast 而非 static_cast：万一跨后端传了图像（比如 cairo 的图给 D2D 画），
    // 这里会得到 nullptr 而不是崩掉
    const auto* d2d_image = dynamic_cast<const D2DImage*>(&image);
    if (!d2d_image || empty(dst) || empty(src)) return;
    ID2D1Bitmap1* bitmap = backend_.bitmap_for(*d2d_image);
    if (!bitmap) return;

    const D2D1_RECT_F dst_rect = to_d2d(dst);
    const D2D1_RECT_F src_rect = to_d2d(src);
    ctx_->DrawBitmap(bitmap, &dst_rect, static_cast<float>(opacity) / 255.0f,
                     D2D1_INTERPOLATION_MODE_LINEAR, &src_rect);
}

} // namespace alg::d2d_detail
