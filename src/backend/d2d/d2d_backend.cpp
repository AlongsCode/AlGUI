// Windows Direct2D 后端：D3D11/D2D 设备、恢复流程与 Surface 生命周期管理。
#include "backend/d2d/d2d_backend_internal.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

namespace alg {

#ifdef ALGUI_D2D_RECOVERY_TEST
// 独立静态构建可在实际绘制调用后模拟设备错误。
static thread_local unsigned bitmap_uploads = 0;
unsigned d2d_test_bitmap_uploads() { return bitmap_uploads; }
static thread_local HRESULT next_draw_error = S_OK;
static thread_local HRESULT next_readback_error = S_OK;
void d2d_test_fail_next_frame(HRESULT draw, HRESULT readback) {
    next_draw_error = draw;
    next_readback_error = readback;
}
#endif

namespace d2d_detail {
namespace {

bool equals_ascii_nocase(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

} // namespace

#ifdef ALGUI_D2D_RECOVERY_TEST
void note_test_bitmap_upload() noexcept {
    ++bitmap_uploads;
}

HRESULT take_test_draw_error() noexcept {
    const HRESULT hr = next_draw_error;
    next_draw_error = S_OK;
    return hr;
}

HRESULT take_test_readback_error() noexcept {
    const HRESULT hr = next_readback_error;
    next_readback_error = S_OK;
    return hr;
}
#endif

/// 后端内部的 UTF-8 → UTF-16（用于文件路径等平台参数）
std::wstring widen_utf8(std::string_view utf8) {
    if (utf8.empty()) return {};
    int n = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
                                  static_cast<int>(utf8.size()), nullptr, 0);
    UINT flags = MB_ERR_INVALID_CHARS;
    if (n <= 0) {                       // 含非法字节 → 容错模式，避免整条路径失败
        flags = 0;
        n = ::MultiByteToWideChar(CP_UTF8, flags, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
        if (n <= 0) return {};
    }
    std::wstring out(static_cast<size_t>(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, flags, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
    return out;
}

/// 后端内部的 UTF-16 → UTF-8（字体族名要从 DWrite 的 WCHAR 拿回内核的 UTF-8）
std::string narrow_utf8(std::wstring_view wide) {
    if (wide.empty()) return {};
    int n = ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                  nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                          out.data(), n, nullptr, nullptr);
    return out;
}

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

/// 经典点阵中文字体（宋体/新宋体）在 12~18px 1x DPI 下内嵌了逐像素 EBDT 点阵；
/// 使用 GDI 兼容排版与非抗锯齿光栅化，保留小字号点阵字形的清晰边缘。
bool is_classic_bitmap_cjk_font(std::string_view family_utf8, float size_px) noexcept {
    if (size_px <= 0.0f || size_px > 18.5f) return false;
    return equals_ascii_nocase(family_utf8, "SimSun") ||
           equals_ascii_nocase(family_utf8, "NSimSun") ||
           equals_ascii_nocase(family_utf8, "SimSun-ExtB") ||
           family_utf8 == "\xe5\xae\x8b\xe4\xbd\x93" ||       // 宋体
           family_utf8 == "\xe6\x96\xb0\xe5\xae\x8b\xe4\xbd\x93"; // 新宋体
}

// D2DBackend 设备与生命周期

bool D2DBackend::create_device(D3D_DRIVER_TYPE driver) {
    // 所有依赖都创建成功后再发布，硬件失败时可独立尝试 WARP。
    Device next;
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL levels11_1[] = {
        D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL levels11_0[] = {
        D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};

    D3D_FEATURE_LEVEL obtained = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = ::D3D11CreateDevice(nullptr, driver, nullptr, flags,
                                     levels11_1, ARRAYSIZE(levels11_1), D3D11_SDK_VERSION,
                                     &next.d3d, &obtained, &next.context);
    if (hr == E_INVALIDARG) {
        // 老系统没有 11.1 运行时，会返回 E_INVALIDARG —— 退到 11.0 重试
        hr = ::D3D11CreateDevice(nullptr, driver, nullptr, flags,
                                 levels11_0, ARRAYSIZE(levels11_0), D3D11_SDK_VERSION,
                                 &next.d3d, &obtained, &next.context);
    }
    ComPtr<IDXGIDevice> dxgi_device;
    if (FAILED(hr) || FAILED(next.d3d.As(&dxgi_device)) ||
        FAILED(d2d_factory_->CreateDevice(dxgi_device.Get(), &next.d2d)) ||
        FAILED(next.d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &next.loader))) {
        return false;
    }
    next.hardware = driver == D3D_DRIVER_TYPE_HARDWARE;
    device_ = std::move(next);
    return true;
}

bool D2DBackend::ensure_device() {
    if (device_.d2d) return true;
    // 驱动重置期间也可能建得出新设备、但第一帧就再次丢失，此时直接使用软件设备。
    if (consecutive_losses_ < 2 && create_device(D3D_DRIVER_TYPE_HARDWARE)) return true;
    return create_device(D3D_DRIVER_TYPE_WARP);
}

bool D2DBackend::check_device_result(HRESULT hr) {
    if (SUCCEEDED(hr)) return true;
    if (!device_.d3d) return false;
    if (hr != D2DERR_RECREATE_TARGET && hr != DXGI_ERROR_DEVICE_REMOVED &&
        hr != DXGI_ERROR_DEVICE_HUNG && hr != DXGI_ERROR_DEVICE_RESET &&
        hr != DXGI_ERROR_DRIVER_INTERNAL_ERROR && SUCCEEDED(device_.d3d->GetDeviceRemovedReason())) {
        return false;
    }

    // 所有窗口共用一个 D3D 设备。包括尚未收到 WM_PAINT 的窗口和离屏测量画布，
    // 都不能在重建后继续使用旧资源。重建放在下一次绘制或加载图像时。
    ++generation_;
    ++consecutive_losses_;
    for (D2DSurface* surface : surfaces_) {
        surface->discard_device_resources();
        // 软件设备同样不可用时，等待下一次外部重绘，防止内部 WM_PAINT 无限空转。
        if (surface->window_ && consecutive_losses_ <= 2) {
            ::InvalidateRect(static_cast<HWND>(surface->window_), nullptr, FALSE);
        }
    }
    for (D2DImage* image : images_) image->bitmap_.Reset();
    device_ = {};
    return false;
}

bool D2DBackend::init(std::string& err) {
    // D2D 工厂与设备
    D2D1_FACTORY_OPTIONS options{};
    void* factory_raw = nullptr;
    HRESULT hr = ::D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1),
                                     &options, &factory_raw);
    if (FAILED(hr)) { err = "D2D1CreateFactory 失败"; return false; }
    d2d_factory_.Attach(static_cast<ID2D1Factory1*>(factory_raw));

    if (!ensure_device()) { err = "D3D11/D2D 硬件及 WARP 设备初始化失败"; return false; }

    // DirectWrite（DWRITE_FACTORY_TYPE_SHARED：跨引擎实例共享字体缓存）
    hr = ::DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                               reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf()));
    if (FAILED(hr)) { err = "DWriteCreateFactory 失败"; return false; }
    (void)dwrite_->CreateCustomRenderingParams(
        1.8f, 0.5f, 0.0f, DWRITE_PIXEL_GEOMETRY_FLAT, DWRITE_RENDERING_MODE_ALIASED,
        &gdi_aliased_params_);

    // WIC（离屏位图、PNG 编码、图像解码）
    hr = ::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                            IID_PPV_ARGS(&wic_));
    if (FAILED(hr)) { err = "WIC 工厂创建失败"; return false; }

    return true;
}

void D2DBackend::shutdown() {
    layouts_.clear();
    formats_.clear();
    device_ = {};
    wic_.Reset();
    gdi_aliased_params_.Reset();
    dwrite_.Reset();
    d2d_factory_.Reset();
}

Surface* D2DBackend::create_window_surface(void* native_window, int w, int h) {
    return new D2DSurface(*this, native_window, w, h);
}

Surface* D2DBackend::create_offscreen_surface(int w, int h) {
    return new D2DSurface(*this, nullptr, w, h);
}

void D2DBackend::destroy_surface(Surface* s) {
    delete s;
}

Capabilities D2DBackend::capabilities() const {
    // D2D1.1 + DirectWrite：GPU 加速、能合成彩色字体（COLR/CPAL）
    // WIC 负责解码：PNG / JPEG / BMP / GIF / TIFF / ICO 都能开
    return Capabilities{"direct2d-1.1 + directwrite", device_.hardware, /*color_emoji*/ true,
                        /*frame_scheduling*/ false, /*dpi_awareness*/ true,
                        /*image_png*/ true, /*image_jpeg*/ true};
}

// D2DSurface 生命周期与呈现

D2DSurface::D2DSurface(D2DBackend& backend, void* native_window, int w, int h)
    : backend_(backend), window_(native_window), offscreen_(native_window == nullptr),
      width_(w > 0 ? w : 1), height_(h > 0 ? h : 1) {
    backend_.surfaces_.insert(this);
}

D2DSurface::~D2DSurface() {
    backend_.surfaces_.erase(this);
    discard_device_resources();
}

void D2DSurface::discard_device_resources() {
    while (!filter_stack_.empty()) {
        if (ctx_) ctx_->EndDraw();
        auto entry = std::move(filter_stack_.back());
        filter_stack_.pop_back();
        ctx_ = std::move(entry.prev_ctx);
        brush_ = std::move(entry.prev_brush);
    }
    if (ctx_ != nullptr) {
        while (clip_depth_ > 0) {
            --clip_depth_;
            if (clip_kinds_[clip_depth_] == 1) {
                ctx_->PopLayer();
                clip_geoms_[clip_depth_].Reset();
            } else if (clip_kinds_[clip_depth_] == 0) {
                ctx_->PopAxisAlignedClip();
            }
        }
        if (drawing_) ctx_->EndDraw();
        ctx_->SetTarget(nullptr);
    }
    drawing_ = false;
    last_hr_ = E_FAIL;
    transform_stack_.clear();
    backdrop_bmp_.Reset();
    backdrop_w_ = 0;
    backdrop_h_ = 0;
    target_.Reset();
    staging_.Reset();
    texture_.Reset();
    brush_.Reset();
    ctx_.Reset();
}

/// 窗口与离屏绘制都以 D3D11 纹理的 DXGI 表面为目标。
/// 从 WIC 创建的位图不会将绘制结果写回原对象。
bool D2DSurface::create_target_texture() {
    if (!backend_.ensure_device()) return false;
    if (!ctx_ && !backend_.check_device_result(
            backend_.device()->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &ctx_))) {
        return false;
    }

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = static_cast<UINT>(width_);
    desc.Height = static_cast<UINT>(height_);
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (!backend_.check_device_result(backend_.d3d_device()->CreateTexture2D(&desc, nullptr, &texture_))) {
        return false;
    }

    ComPtr<IDXGISurface> surface;
    if (!backend_.check_device_result(texture_.As(&surface))) return false;

    const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        // 渲染目标使用预乘 Alpha，与离屏图像格式保持一致。
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
    const HRESULT hr = ctx_->CreateBitmapFromDxgiSurface(surface.Get(), &props, &target_);
    return backend_.check_device_result(hr);
}

/// GPU → CPU 回读：CopyResource 到暂存纹理再 Map（窗口呈现与 PNG 导出共用）
bool D2DSurface::map_staging(D3D11_MAPPED_SUBRESOURCE& mapped) {
    ID3D11Device* device = backend_.d3d_device();
    ID3D11DeviceContext* context = backend_.d3d_context();
    if (device == nullptr || context == nullptr || texture_ == nullptr) return false;

    if (staging_ == nullptr) {
        D3D11_TEXTURE2D_DESC desc{};
        texture_->GetDesc(&desc);
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        desc.MiscFlags = 0;
        if (!backend_.check_device_result(device->CreateTexture2D(&desc, nullptr, &staging_))) return false;
    }
    context->CopyResource(staging_.Get(), texture_.Get());
    HRESULT hr = context->Map(staging_.Get(), 0, D3D11_MAP_READ, 0, &mapped);
#ifdef ALGUI_D2D_RECOVERY_TEST
    if (SUCCEEDED(hr)) {
        const HRESULT injected = take_test_readback_error();
        if (FAILED(injected)) {
            unmap_staging();
            hr = injected;
        }
    }
#endif
    if (!backend_.check_device_result(hr)) return false;
    backend_.consecutive_losses_ = 0;
    return true;
}

void D2DSurface::unmap_staging() {
    ID3D11DeviceContext* context = backend_.d3d_context();
    if (staging_ != nullptr && context != nullptr) context->Unmap(staging_.Get(), 0);
}

bool D2DSurface::resize(int w, int h) {
    if (w <= 0 || h <= 0) return false;
    if (w == width_ && h == height_ && target_ != nullptr) return true;

    width_ = w;
    height_ = h;
    if (ctx_ != nullptr) ctx_->SetTarget(nullptr);
    target_.Reset();                 // 必须先释放对旧纹理的引用才能重建
    texture_.Reset();
    staging_.Reset();

    wic_.Reset();
    if (create_target_texture()) return true;
    discard_device_resources();
    return false;
}

void D2DSurface::begin() {
    if (!target_ && !resize(width_, height_)) return;
    ctx_->SetTarget(target_.Get());
    last_hr_ = S_OK;
    transform_stack_.clear();
    ctx_->SetTransform(D2D1::Matrix3x2F::Scale(scale_, scale_));
    ctx_->SetUnitMode(D2D1_UNIT_MODE_PIXELS);     // 1 绘制单位 = 1 物理像素
    ctx_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    // ClearType 需要不透明目标；离屏是带 alpha 的位图，改用灰度抗锯齿
    ctx_->SetTextAntialiasMode(offscreen_ ? D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE
                                          : D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    ctx_->BeginDraw();
    drawing_ = true;
}

void D2DSurface::end() {
    if (!drawing_) return;
    drawing_ = false;
    last_hr_ = ctx_->EndDraw();
#ifdef ALGUI_D2D_RECOVERY_TEST
    if (SUCCEEDED(last_hr_)) {
        const HRESULT injected = take_test_draw_error();
        if (FAILED(injected)) {
            last_hr_ = injected;
        }
    }
#endif
    backend_.check_device_result(last_hr_);
}

/// 用 SetDIBitsToDevice 将脏区复制到窗口 DC。
/// 纹理的 RowPitch 可能带额外对齐，传给 DIB 前必须逐行紧密打包。
void D2DSurface::present() {
    present_physical(RectF{0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_)});
}

void D2DSurface::present_region(const RectF& region) {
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

void D2DSurface::present_physical(const RectF& region) {
    if (offscreen_ || window_ == nullptr || texture_ == nullptr || FAILED(last_hr_)) return;

    const RectF full{0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_)};
    const RectF area = clip_to(region, full);
    if (empty(area)) return;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (!map_staging(mapped)) return;

    const int x0 = static_cast<int>(area.x);
    const int y0 = static_cast<int>(area.y);
    const int x1 = static_cast<int>(area.x + area.w);
    const int y1 = static_cast<int>(area.y + area.h);
    const int band_w = x1 - x0;
    const int band_h = y1 - y0;
    if (band_w <= 0 || band_h <= 0) { unmap_staging(); return; }

    const size_t row_bytes = static_cast<size_t>(band_w) * 4u;
    const size_t needed = row_bytes * static_cast<size_t>(band_h);
    if (present_buffer_.size() < needed) present_buffer_.resize(needed);

    const auto* src = static_cast<const uint8_t*>(mapped.pData);
    for (int y = 0; y < band_h; ++y) {
        std::memcpy(present_buffer_.data() + static_cast<size_t>(y) * row_bytes,
                    src + static_cast<size_t>(y0 + y) * mapped.RowPitch +
                        static_cast<size_t>(x0) * 4u,
                    row_bytes);
    }
    unmap_staging();

    HDC hdc = ::GetDC(static_cast<HWND>(window_));
    if (hdc != nullptr) {
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = band_w;
        bmi.bmiHeader.biHeight = -band_h;          // 负数 = 自上而下
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        ::SetDIBitsToDevice(hdc, x0, y0, static_cast<UINT>(band_w), static_cast<UINT>(band_h),
                            0, 0, 0, static_cast<UINT>(band_h), present_buffer_.data(), &bmi,
                            DIB_RGB_COLORS);
        ::GdiFlush();
        ::ReleaseDC(static_cast<HWND>(window_), hdc);
    }
}

} // namespace d2d_detail

std::unique_ptr<RenderBackend> create_render_backend() {
    return std::make_unique<d2d_detail::D2DBackend>();
}

} // namespace alg
