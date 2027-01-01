// Optional desktop Ganesh adapter. The drawing backend depends only on skia_port.h.
#include "skia_port.h"

#if !defined(ALGUI_SKIA_GPU)

namespace alg::skia_port {
std::unique_ptr<GpuDevice> make_gpu_device() { return {}; }
} // namespace alg::skia_port

#else

#include "backend/backend.h"

#include <cctype>
#include <cstdlib>
#include <string>

#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/GrTypes.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/gl/GrGLBackendSurface.h"
#include "include/gpu/ganesh/gl/GrGLDirectContext.h"
#include "include/gpu/ganesh/gl/GrGLInterface.h"
#include "include/gpu/ganesh/gl/GrGLTypes.h"
#if defined(_WIN32)
#  include <windows.h>
#  include <GL/gl.h>
#  include "include/gpu/ganesh/gl/win/GrGLMakeWinInterface.h"
#else
#  include "backend/x11/x11_present.h"
#  include "include/gpu/ganesh/gl/glx/GrGLMakeGLXInterface.h"
// Keep Xlib macros out of Skia's declarations.
#  include <X11/Xlib.h>
#  include <GL/gl.h>
#  include <GL/glx.h>
#  undef Status
#  undef None
#  undef Bool
#  undef True
#  undef False
#endif

namespace alg::skia_port {
namespace {

std::string read_env_lower(const char* name) {
    std::string out;
#if defined(_WIN32)
    char buf[128]{};
    const DWORD n = ::GetEnvironmentVariableA(name, buf, static_cast<DWORD>(sizeof(buf)));
    if (n > 0 && n < sizeof(buf)) out.assign(buf, n);
#else
    if (const char* v = std::getenv(name); v != nullptr) out = v;
#endif
    for (char& ch : out) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

#if defined(_WIN32)
PIXELFORMATDESCRIPTOR make_win32_gl_pfd() {
    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cAlphaBits = 8;
    pfd.cDepthBits = 24;
    pfd.cStencilBits = 8;
    pfd.iLayerType = PFD_MAIN_PLANE;
    return pfd;
}

bool ensure_win32_gl_pixel_format(HDC hdc) {
    if (hdc == nullptr) return false;
    int pf = ::GetPixelFormat(hdc);
    if (pf != 0) {
        PIXELFORMATDESCRIPTOR cur{};
        if (::DescribePixelFormat(hdc, pf, sizeof(cur), &cur) != 0 &&
            (cur.dwFlags & PFD_SUPPORT_OPENGL) != 0) {
            return true;
        }
        return false;
    }
    const PIXELFORMATDESCRIPTOR pfd = make_win32_gl_pfd();
    pf = ::ChoosePixelFormat(hdc, &pfd);
    if (pf == 0) return false;
    PIXELFORMATDESCRIPTOR actual{};
    if (::DescribePixelFormat(hdc, pf, sizeof(actual), &actual) == 0) return false;
    if ((actual.dwFlags & PFD_SUPPORT_OPENGL) == 0) return false;
    // 拒绝微软 GDI 纯软件 OpenGL 1.1 回退实现：既不满足 Ganesh 要求也比 Skia CPU 更慢
    if ((actual.dwFlags & PFD_GENERIC_FORMAT) != 0 &&
        (actual.dwFlags & PFD_GENERIC_ACCELERATED) == 0) {
        return false;
    }
    return ::SetPixelFormat(hdc, pf, &actual) != FALSE;
}

using WglSwapIntervalExtFn = BOOL(WINAPI*)(int);
#endif

class GlDevice final : public GpuDevice {
public:
    ~GlDevice() override;
    bool init();
    const char* name() const override { return backend_label_.c_str(); }
    std::unique_ptr<GpuTarget> create_target(void* native, int width, int height,
                                             const SkSurfaceProps& props) override;
    GrDirectContext* gr_context() const noexcept { return gr_ctx_.get(); }
    int              gl_stencil_bits() const noexcept { return gl_stencil_bits_; }
    bool             make_dummy_current();
#if defined(_WIN32)
    bool             make_current_window(HDC hdc);
    void             apply_vsync_current();
    void             notify_hdc_released(HDC hdc) noexcept {
        if (last_current_hdc_ == hdc) last_current_hdc_ = nullptr;
    }
#else
    bool             make_current_glx(::Window win);
    void             swap_buffers_glx(::Window win);
    void             notify_glx_released(::Window win) noexcept {
        if (last_glx_win_ == win) last_glx_win_ = 0;
    }
#endif
private:
    bool gpu_offscreen_enabled_ = false;
    int vsync_interval_ = 1;
    std::string backend_label_;
    sk_sp<GrDirectContext>                     gr_ctx_;
    int                                        gl_stencil_bits_ = 8;
#if defined(_WIN32)
    HWND                                       dummy_hwnd_ = nullptr;
    HDC                                        dummy_hdc_ = nullptr;
    HGLRC                                      glrc_ = nullptr;
    HDC                                        last_current_hdc_ = nullptr;
    WglSwapIntervalExtFn                       wgl_swap_interval_ = nullptr;
#else
    Display*                                   glx_dpy_ = nullptr;
    ::Window                                   glx_dummy_win_ = 0;
    GLXContext                                 glx_ctx_ = nullptr;
    Display*                                   last_glx_dpy_ = nullptr;
    ::Window                                   last_glx_win_ = 0;
#endif
};

class GlTarget final : public GpuTarget {
public:
    GlTarget(GlDevice& device, void* native) : device_(device), window_(native) {}
    ~GlTarget() override;
    bool init(int width, int height, const SkSurfaceProps& props);
    sk_sp<SkSurface> surface() const override { return backing_; }
    bool activate() override;
    GrDirectContext* flush() override;
    void present() override;

private:
    GlDevice& device_;
    void* window_;
    sk_sp<SkSurface> backing_;
    sk_sp<SkSurface> screen_;
#if defined(_WIN32)
    HDC win_hdc_ = nullptr;
#else
    ::Window glx_win_id_ = 0;
#endif
};

bool GlDevice::init() {
    const auto mode = read_env_lower("ALGUI_RENDERER");
    if (mode == "cpu" || mode == "raster") return false;
    vsync_interval_ = read_env_lower("ALGUI_VSYNC") == "0" ? 0 : 1;

#if defined(_WIN32)
    static constexpr wchar_t kDummyClass[] = L"AlGuiSkiaGlDummyWindow";
    HINSTANCE hinst = ::GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = ::DefWindowProcW;
    wc.hInstance = hinst;
    wc.lpszClassName = kDummyClass;
    ::RegisterClassExW(&wc);

    dummy_hwnd_ = ::CreateWindowExW(0, kDummyClass, L"", WS_POPUP, 0, 0, 1, 1,
                                    nullptr, nullptr, hinst, nullptr);
    if (dummy_hwnd_ == nullptr) return false;
    dummy_hdc_ = ::GetDC(dummy_hwnd_);
    if (!ensure_win32_gl_pixel_format(dummy_hdc_)) {
        return false;
    }
    glrc_ = ::wglCreateContext(dummy_hdc_);
    if (glrc_ == nullptr || !::wglMakeCurrent(dummy_hdc_, glrc_)) {
        return false;
    }
    last_current_hdc_ = dummy_hdc_;
    wgl_swap_interval_ =
        reinterpret_cast<WglSwapIntervalExtFn>(::wglGetProcAddress("wglSwapIntervalEXT"));

#else
    glx_dpy_ = XOpenDisplay(nullptr);
    if (glx_dpy_ == nullptr) return false;
    // Keep the visual compatible with 24-bit TrueColor windows.
    int attrs[] = {GLX_RGBA, GLX_DOUBLEBUFFER, GLX_RED_SIZE, 8, GLX_GREEN_SIZE, 8,
                   GLX_BLUE_SIZE, 8, GLX_STENCIL_SIZE, 8, 0};
    XVisualInfo* vi = glXChooseVisual(glx_dpy_, DefaultScreen(glx_dpy_), attrs);
    if (vi == nullptr) {
        return false;
    }
    XSetWindowAttributes swa{};
    swa.colormap = XCreateColormap(glx_dpy_, RootWindow(glx_dpy_, vi->screen), vi->visual, AllocNone);
    glx_dummy_win_ = XCreateWindow(glx_dpy_, RootWindow(glx_dpy_, vi->screen), 0, 0, 1, 1, 0,
                                   vi->depth, InputOutput, vi->visual, CWColormap, &swa);
    XFreeColormap(glx_dpy_, swa.colormap);
    glx_ctx_ = glXCreateContext(glx_dpy_, vi, nullptr, 1);
    XFree(vi);
    if (glx_dummy_win_ == 0 || glx_ctx_ == nullptr ||
        !glXMakeCurrent(glx_dpy_, glx_dummy_win_, glx_ctx_)) {
        return false;
    }
    last_glx_dpy_ = glx_dpy_;
    last_glx_win_ = glx_dummy_win_;
#endif

    GLint sb = 0;
    ::glGetIntegerv(GL_STENCIL_BITS, &sb);
    gl_stencil_bits_ = sb >= 16 ? 16 : (sb >= 8 ? 8 : 0);

    const char* renderer = reinterpret_cast<const char*>(::glGetString(GL_RENDERER));
    std::string gpu_name = renderer ? renderer : "";
#if defined(_WIN32)
    auto iface = GrGLInterfaces::MakeWin();
    backend_label_ = "skia-m153 (gl";
    const auto cut = gpu_name.find('/');
#else
    // Prefer raster to software GLX unless the caller explicitly selected GPU.
    if (mode != "gpu") {
        auto lower = gpu_name;
        for (char& ch : lower) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (lower.find("llvmpipe") != std::string::npos ||
            lower.find("softpipe") != std::string::npos ||
            lower.find("swrast") != std::string::npos) return false;
    }
    auto iface = GrGLInterfaces::MakeGLX();
    backend_label_ = "skia-m153 (glx";
    const auto cut = gpu_name.find('(');
#endif
    if (!iface) return false;
    gr_ctx_ = GrDirectContexts::MakeGL(std::move(iface));
    if (!gr_ctx_) return false;

    const auto offscreen = read_env_lower("ALGUI_GPU_OFFSCREEN");
    gpu_offscreen_enabled_ = offscreen == "1" || offscreen == "true" || offscreen == "on";
    if (cut != std::string::npos) gpu_name.resize(cut);
    while (!gpu_name.empty() && gpu_name.back() == ' ') gpu_name.pop_back();
    if (gpu_name.size() > 26) gpu_name.resize(26);
    if (!gpu_name.empty()) backend_label_ += ": " + gpu_name;
    backend_label_ += ")";
    return true;
}

GlDevice::~GlDevice() {
    if (gr_ctx_) {
        make_dummy_current();
        gr_ctx_->releaseResourcesAndAbandonContext();
        gr_ctx_.reset();
    }
#if defined(_WIN32)
    if (glrc_ != nullptr) {
        ::wglMakeCurrent(nullptr, nullptr);
        ::wglDeleteContext(glrc_);
        glrc_ = nullptr;
    }
    last_current_hdc_ = nullptr;
    wgl_swap_interval_ = nullptr;
    if (dummy_hdc_ != nullptr && dummy_hwnd_ != nullptr) {
        ::ReleaseDC(dummy_hwnd_, dummy_hdc_);
        dummy_hdc_ = nullptr;
    }
    if (dummy_hwnd_ != nullptr) {
        ::DestroyWindow(dummy_hwnd_);
        dummy_hwnd_ = nullptr;
    }
#else
    if (glx_dpy_ != nullptr) {
        glXMakeCurrent(glx_dpy_, 0, nullptr);
        if (glx_ctx_ != nullptr) {
            glXDestroyContext(glx_dpy_, glx_ctx_);
            glx_ctx_ = nullptr;
        }
        if (glx_dummy_win_ != 0) {
            XDestroyWindow(glx_dpy_, glx_dummy_win_);
            glx_dummy_win_ = 0;
        }
        XCloseDisplay(glx_dpy_);
        glx_dpy_ = nullptr;
    }
    last_glx_dpy_ = nullptr;
    last_glx_win_ = 0;
#endif
}

bool GlDevice::make_dummy_current() {
#if defined(_WIN32)
    if (dummy_hdc_ == nullptr || glrc_ == nullptr) return false;
    return make_current_window(dummy_hdc_);
#else
    if (glx_dpy_ == nullptr || glx_dummy_win_ == 0 || glx_ctx_ == nullptr) return false;
    return make_current_glx(glx_dummy_win_);
#endif
}

#if defined(_WIN32)
bool GlDevice::make_current_window(HDC hdc) {
    if (hdc == nullptr || glrc_ == nullptr) return false;
    if (last_current_hdc_ == hdc && ::wglGetCurrentContext() == glrc_ &&
        ::wglGetCurrentDC() == hdc) {
        return true;
    }
    if (!::wglMakeCurrent(hdc, glrc_)) return false;
    last_current_hdc_ = hdc;
    if (gr_ctx_) {
        gr_ctx_->resetContext(kRenderTarget_GrGLBackendState | kView_GrGLBackendState);
    }
    return true;
}

void GlDevice::apply_vsync_current() {
    if (wgl_swap_interval_ != nullptr) {
        wgl_swap_interval_(vsync_interval_);
    }
}
#else
bool GlDevice::make_current_glx(::Window win) {
    // GLX contexts and drawable swaps must use the same Display connection.
    if (glx_dpy_ == nullptr || win == 0 || glx_ctx_ == nullptr) return false;
    if (last_glx_dpy_ == glx_dpy_ && last_glx_win_ == win && glXGetCurrentContext() == glx_ctx_) {
        return true;
    }
    if (!glXMakeCurrent(glx_dpy_, win, glx_ctx_)) return false;
    last_glx_dpy_ = glx_dpy_;
    last_glx_win_ = win;
    if (gr_ctx_) {
        gr_ctx_->resetContext(kRenderTarget_GrGLBackendState | kView_GrGLBackendState);
    }
    return true;
}

void GlDevice::swap_buffers_glx(::Window win) {
    if (glx_dpy_ != nullptr && win != 0) {
        glXSwapBuffers(glx_dpy_, win);
    }
}
#endif

std::unique_ptr<GpuTarget> GlDevice::create_target(void* native, int width, int height,
                                                    const SkSurfaceProps& props) {
    if (!native && !gpu_offscreen_enabled_) return {};
    auto target = std::make_unique<GlTarget>(*this, native);
    if (!target->init(width, height, props)) return {};
    return target;
}

GlTarget::~GlTarget() {
    device_.make_dummy_current();
    screen_.reset();
    backing_.reset();
#if defined(_WIN32)
    if (win_hdc_) {
        device_.notify_hdc_released(win_hdc_);
        ::ReleaseDC(static_cast<HWND>(window_), win_hdc_);
    }
#else
    if (glx_win_id_) device_.notify_glx_released(glx_win_id_);
#endif
}

bool GlTarget::activate() {
    if (!window_) return device_.make_dummy_current();
#if defined(_WIN32)
    return device_.make_current_window(win_hdc_);
#else
    return device_.make_current_glx(glx_win_id_);
#endif
}

bool GlTarget::init(int width, int height, const SkSurfaceProps& props) {
    if (window_) {
#if defined(_WIN32)
        win_hdc_ = ::GetDC(static_cast<HWND>(window_));
        if (!ensure_win32_gl_pixel_format(win_hdc_) || !activate()) return false;
        device_.apply_vsync_current();
#else
        const auto handle = x11_window_handle(window_);
        if (!handle.display || !handle.handle) return false;
        glx_win_id_ = static_cast<::Window>(handle.handle);
        // Submit window creation on the X11 connection before binding it on the GLX one.
        XSync(reinterpret_cast<Display*>(handle.display), 0);
        if (!activate()) return false;
#endif
    } else if (!activate()) {
        return false;
    }

    // The backing texture survives page flips, preserving partial redraws.
    backing_ = SkSurfaces::RenderTarget(
        device_.gr_context(), skgpu::Budgeted::kNo,
        SkImageInfo::Make(width, height, kRGBA_8888_SkColorType, kPremul_SkAlphaType),
        0, window_ ? kBottomLeft_GrSurfaceOrigin : kTopLeft_GrSurfaceOrigin, &props);
    if (!backing_ || !window_) return backing_ != nullptr;

    GrGLFramebufferInfo fb{};
    fb.fFBOID = 0;
    fb.fFormat = 0x8058; // GL_RGBA8
    const auto rt = GrBackendRenderTargets::MakeGL(width, height, 0, device_.gl_stencil_bits(), fb);
    screen_ = SkSurfaces::WrapBackendRenderTarget(device_.gr_context(), rt,
        kBottomLeft_GrSurfaceOrigin, kRGBA_8888_SkColorType, nullptr, &props);
    return screen_ != nullptr;
}

GrDirectContext* GlTarget::flush() {
    if (!activate()) return nullptr;
    skgpu::ganesh::FlushAndSubmit(backing_.get());
    return device_.gr_context();
}

void GlTarget::present() {
    if (!screen_ || !activate()) return;
    SkPaint paint;
    paint.setBlendMode(SkBlendMode::kSrc);
    backing_->draw(screen_->getCanvas(), 0.0f, 0.0f, SkSamplingOptions(), &paint);
    skgpu::ganesh::FlushAndSubmit(screen_.get());
#if defined(_WIN32)
    ::SwapBuffers(win_hdc_);
#else
    device_.swap_buffers_glx(glx_win_id_);
#endif
}

} // namespace

std::unique_ptr<GpuDevice> make_gpu_device() {
    auto device = std::make_unique<GlDevice>();
    if (!device->init()) return {};
    return device;
}

} // namespace alg::skia_port

#endif
