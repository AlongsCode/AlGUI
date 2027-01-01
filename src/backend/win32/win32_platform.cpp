// Win32 窗口生命周期、消息泵、DPI 和帧调度。
#include "backend/win32/win32_platform_internal.h"
#include "core/error.h"

#include <commctrl.h>
#include <ole2.h>          // OleInitialize / OleUninitialize（WIN32_LEAN_AND_MEAN 不含 OLE）
#include <mmsystem.h>      // timeBeginPeriod / timeEndPeriod（帧调度精度）
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "imm32.lib")   // 链接 Imm32 输入法接口。

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

// 启用 comctl32 v6：SetWindowSubclass / TrackMouseEvent 等行为的现代实现
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' " \
                        "version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace alg {
namespace win32_detail {

std::unordered_map<HWND, std::unique_ptr<FrameState>> g_frames;
std::unordered_map<HWND, ChromeState> g_chrome;
HWND g_releasing_capture = nullptr;

namespace {

/// 进程级 DPI 感知：Per-Monitor V2（Win10 1703+ 才有，动态取函数指针避免硬依赖）
void enable_per_monitor_dpi() {
    using SetPdaFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    const HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
    if (user32 == nullptr) return;
    const auto fn = reinterpret_cast<SetPdaFn>(::GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
    if (fn != nullptr) {
        fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }
}

} // namespace

/// 定时器回调：跑在定时器线程上 —— 这里只投带代次令牌的消息，绝不碰 UI 状态
void CALLBACK frame_timer_callback(PVOID param, BOOLEAN /*fired*/) {
    auto* state = static_cast<FrameState*>(param);
    const uint32_t gen = state->generation.load(std::memory_order_acquire);
    ::PostMessage(state->hwnd, kFrameMessage, static_cast<WPARAM>(gen), 0);
}

/// 按实际时间计算帧间隔。已取消或过期的定时器消息返回 false。
/// ALGUI_FRAME_LOG=1 时记录帧间隔。
bool take_frame_dt(HWND hwnd, bool from_wm_timer, WPARAM wparam, float& out_dt) {
    const auto it = g_frames.find(hwnd);
    if (it == g_frames.end() || !it->second || !it->second->pending) return false;
    FrameState& st = *it->second;
    if (!from_wm_timer &&
        static_cast<uint32_t>(wparam) != st.generation.load(std::memory_order_acquire)) {
        return false;
    }
    st.pending = false;
    // MSDN: 即使带 WT_EXECUTEONLYONCE，触发后仍必须调用 DeleteTimerQueueTimer 释放内核对象；
    // 回调只做非阻塞 PostMessage，INVALID_HANDLE_VALUE 同步收尾绝不死锁且保证生命周期安全。
    if (st.timer != nullptr) {
        const HANDLE done = st.timer;
        st.timer = nullptr;
        ::DeleteTimerQueueTimer(nullptr, done, INVALID_HANDLE_VALUE);
    }
    if (from_wm_timer) {
        ::KillTimer(hwnd, kFrameTimerId);
    }
    const auto now = std::chrono::steady_clock::now();
    const float measured =
        st.has_last_tick
            ? std::chrono::duration<float, std::milli>(now - st.last_tick_at).count()
            : st.delay_ms;
    st.last_tick_at = now;
    st.has_last_tick = true;
    out_dt = (measured > 0.0f && measured < 200.0f) ? measured : st.delay_ms;
    if (std::getenv("ALGUI_FRAME_LOG") != nullptr) {
        std::fprintf(stderr, "[frame] dt=%.2fms (req=%.1fms)\n", static_cast<double>(out_dt),
                     static_cast<double>(st.delay_ms));
    }
    return true;
}

/// 删掉该窗口还没触发的帧定时器（定时器队列 + 退路的 USER 定时器都清）
void drop_frame_timer(HWND hwnd, FrameState& state) {
    if (state.timer != nullptr) {
        // INVALID_HANDLE_VALUE 等待在途回调退出；回调只调非阻塞 PostMessage，绝不死锁。
        ::DeleteTimerQueueTimer(nullptr, state.timer, INVALID_HANDLE_VALUE);
        state.timer = nullptr;
    }
    ::KillTimer(hwnd, kFrameTimerId);
    state.pending = false;
}

/// 销毁模态窗口前，先恢复父窗口的启用状态，隐藏模态窗口并归还激活权。
void release_modal_owner(HWND hwnd) {
    const auto it = g_chrome.find(hwnd);
    if (it == g_chrome.end()) return;
    ChromeState& cs = it->second;
    if (!cs.modal || !cs.modal_active || cs.modal_released) return;
    cs.modal_released = true;
    HWND owner = cs.owner_hwnd;
    const bool was_active = (::GetActiveWindow() == hwnd);
    if (owner != nullptr && ::IsWindow(owner)) {
        if (!cs.owner_was_disabled) ::EnableWindow(owner, TRUE);
        ::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                       SWP_HIDEWINDOW | SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
        if (was_active) ::SetActiveWindow(owner);
    }
}

/// 使用 Windows 11 的 DWM 圆角偏好，避免为窗口边角引入透明表面而影响文字渲染。
void set_dwm_attribute(HWND hwnd, DWORD attribute, DWORD value) {
    const HMODULE dwm = ::LoadLibraryW(L"dwmapi.dll");
    if (dwm == nullptr) return;
    using SetAttrFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    const auto set_attr = reinterpret_cast<SetAttrFn>(::GetProcAddress(dwm, "DwmSetWindowAttribute"));
    if (set_attr != nullptr) {
        set_attr(hwnd, attribute, &value, sizeof(value));
    }
    ::FreeLibrary(dwm);
}

/// 最大化区域要按工作区算：无边框窗口带 WS_THICKFRAME 时，系统默认会让它盖住任务栏
/// （经典坑：最大化后底下一半被任务栏压住、或者内容溢出屏幕几个像素）。
void adjust_maximized_rect(HWND hwnd, MINMAXINFO* info) {
    const HMONITOR monitor = ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!::GetMonitorInfoW(monitor, &mi)) return;
    const RECT work = mi.rcWork;
    const RECT full = mi.rcMonitor;
    info->ptMaxPosition.x = work.left - full.left;
    info->ptMaxPosition.y = work.top - full.top;
    info->ptMaxSize.x = work.right - work.left;
    info->ptMaxSize.y = work.bottom - work.top;
    // 也限制最大跟踪尺寸，免得"拖到屏幕上方自动最大化"时算错
    info->ptMaxTrackSize.x = info->ptMaxSize.x;
    info->ptMaxTrackSize.y = info->ptMaxSize.y;
}

/// UTF-16 → UTF-8（平台边界转换；内核一律 UTF-8）
std::string narrow_utf16(std::wstring_view utf16) {
    if (utf16.empty()) return {};
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, utf16.data(), static_cast<int>(utf16.size()),
                                        nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, utf16.data(), static_cast<int>(utf16.size()), out.data(), n,
                          nullptr, nullptr);
    return out;
}

/// UTF-8 → UTF-16（平台边界的转换；内核一律 UTF-8）
/// 严格模式失败时退到容错模式，避免一个非法字节让整条路径失败
std::wstring widen_utf8(std::string_view utf8) {
    if (utf8.empty()) return {};
    UINT flags = MB_ERR_INVALID_CHARS;
    int n = ::MultiByteToWideChar(CP_UTF8, flags, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (n <= 0) {
        flags = 0;
        n = ::MultiByteToWideChar(CP_UTF8, flags, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
        if (n <= 0) return {};
    }
    std::wstring out(static_cast<size_t>(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, flags, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
    return out;
}

float hwnd_dpi_scale(HWND hwnd) {
    UINT dpi = 96;
    if (hwnd != nullptr) {
        const UINT got = ::GetDpiForWindow(hwnd);
        if (got > 0) dpi = got;
    }
    return std::clamp(static_cast<float>(dpi) / 96.0f, 0.5f, 4.0f);
}

float system_dpi_scale() {
    const UINT got = ::GetDpiForSystem();
    const UINT dpi = got > 0 ? got : 96u;
    return std::clamp(static_cast<float>(dpi) / 96.0f, 0.5f, 4.0f);
}

void post(WindowCallbacks* cb, const Event& ev) {
    // Return to the message handler so BeginPaint is always paired with EndPaint.
    if (cb) invoke_callback("Win32.on_event", [&] { cb->on_event(ev); });
}

bool Win32Platform::init(std::string& err) {
    enable_per_monitor_dpi();

    // 申请 1 ms 定时器分辨率，减小帧调度抖动。退出时配对调用 timeEndPeriod。
    ::timeBeginPeriod(1);
    timer_period_raised_ = true;   // 只有真的调过才在 shutdown 里 timeEndPeriod

    // OLE 初始化：WIC 需要 COM；同时为将来的拖放/剪贴板留好门
    const HRESULT hr = ::OleInitialize(nullptr);
    if (SUCCEEDED(hr)) {
        ole_initialized_ = true;
    } else if (hr != RPC_E_CHANGED_MODE) {      // 已被别人改成 MTA 之类：不致命
        err = "OleInitialize 失败";
        return false;
    }

    instance_ = ::GetModuleHandleW(nullptr);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS | CS_OWNDC;
    wc.lpfnWndProc = ::DefWindowProcW;         // 真正的过程由子类化挂上
    wc.hInstance = instance_;
    wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;                // 自绘
    wc.lpszClassName = kWindowClassName;

    if (::RegisterClassExW(&wc) == 0) {
        const DWORD last = ::GetLastError();
        if (last != ERROR_CLASS_ALREADY_EXISTS) {
            err = "RegisterClassExW 失败, GetLastError=" + std::to_string(last);
            return false;
        }
    }

    WNDCLASSEXW hwc{};
    hwc.cbSize = sizeof(hwc);
    hwc.style = CS_DBLCLKS;
    hwc.lpfnWndProc = NativeHostWndProc;
    hwc.hInstance = instance_;
    hwc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    hwc.hbrBackground = nullptr;
    hwc.lpszClassName = kNativeHostClassName;
    if (::RegisterClassExW(&hwc) == 0) {
        const DWORD last = ::GetLastError();
        if (last != ERROR_CLASS_ALREADY_EXISTS) {
            err = "RegisterClassExW(NativeHost) 失败, GetLastError=" + std::to_string(last);
            return false;
        }
    }
    class_registered_ = true;
    wake_event_ = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!wake_event_) {
        err = "CreateEventW failed";
        shutdown();
        return false;
    }
    return true;
}

void Win32Platform::shutdown() {
    if (wake_event_) {
        ::CloseHandle(wake_event_);
        wake_event_ = nullptr;
    }
    if (timer_period_raised_) {
        ::timeEndPeriod(1);        // 与 init 里的 timeBeginPeriod(1) 配对
        timer_period_raised_ = false;
    }
    // Window destruction normally removes its own frame. A fallback sweep
    // must leave other engines' pending frames on this UI thread intact.
    std::erase_if(g_frames, [this](const auto& entry) {
        if (!entry.second || entry.second->owner != this) return false;
        drop_frame_timer(entry.first, *entry.second);
        return true;
    });
    if (ole_initialized_) {
        ::OleUninitialize();
        ole_initialized_ = false;
    }
}

void* Win32Platform::create_window(const std::string& title_utf8, int w, int h,
                                   const WindowStyle& style, WindowCallbacks& cb, std::string& err) {
    const std::wstring title = widen_utf8(title_utf8);

    // 自绘标题栏使用 WS_POPUP，保留系统缩放边框与最大化、最小化行为。
    // WS_CLIPCHILDREN 避免父窗口重绘时覆盖原生子窗口。
    DWORD style_bits = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    DWORD ex_style = 0;
    if (style.popup) {
        style_bits = WS_POPUP | WS_CLIPCHILDREN;
        ex_style = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST;
    } else if (style.frameless) {
        style_bits = WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_CLIPCHILDREN;
    }
    if (!style.resizable) style_bits &= ~(WS_THICKFRAME | WS_MAXIMIZEBOX);
    if (!style.frameless && !style.resizable) style_bits &= ~WS_SIZEBOX;
    if (style.modal) style_bits &= ~WS_MINIMIZEBOX;

    HWND owner_hwnd = nullptr;
    if (!style.popup && style.owner_native != nullptr) {
        HWND raw_owner = static_cast<HWND>(style.owner_native);
        if (::IsWindow(raw_owner) && raw_owner != ::GetDesktopWindow()) {
            owner_hwnd = ::GetAncestor(raw_owner, GA_ROOT);
            if (owner_hwnd == nullptr || owner_hwnd == ::GetDesktopWindow()) owner_hwnd = raw_owner;
        }
    }

    const int logical_w = w > 0 ? w : 800;
    const int logical_h = h > 0 ? h : 600;
    const float init_scale = system_dpi_scale();
    RECT rc{0, 0,
            std::max(1, static_cast<int>(std::lround(static_cast<float>(logical_w) * init_scale))),
            std::max(1, static_cast<int>(std::lround(static_cast<float>(logical_h) * init_scale)))};
    if (!style.frameless && !style.popup) {
        ::AdjustWindowRectEx(&rc, style_bits, FALSE, ex_style);   // 让"客户区"等于请求尺寸
    }

    HWND hwnd = ::CreateWindowExW(ex_style, kWindowClassName, title.c_str(), style_bits,
                                  CW_USEDEFAULT, CW_USEDEFAULT,
                                  rc.right - rc.left, rc.bottom - rc.top,
                                  owner_hwnd, nullptr, instance_, nullptr);
    if (hwnd == nullptr) {
        err = "CreateWindowExW 失败, GetLastError=" + std::to_string(::GetLastError());
        return nullptr;
    }

    if (!::SetWindowSubclass(hwnd, WindowSubclassProc, 1, reinterpret_cast<DWORD_PTR>(&cb))) {
        err = "SetWindowSubclass 失败";
        ::DestroyWindow(hwnd);
        return nullptr;
    }
    auto fs = std::make_unique<FrameState>();
    fs->owner = this;
    fs->hwnd = hwnd;
    g_frames[hwnd] = std::move(fs);
    ChromeState chrome{};
    chrome.frameless = style.frameless || style.popup;
    chrome.popup = style.popup;
    chrome.touch_input = style.touch_input;
    if (style.popup || !style.resizable) chrome.resize_border = 0;
    chrome.owner_hwnd = owner_hwnd;
    chrome.modal = style.modal && (owner_hwnd != nullptr);
    g_chrome[hwnd] = chrome;

    // 窗口可能落在不同 DPI 的显示器上：用实际 HWND DPI 重新计算目标物理尺寸
    const float actual_scale = hwnd_dpi_scale(owner_hwnd != nullptr ? owner_hwnd : hwnd);
    RECT actual_rc{
        0, 0,
        std::max(1, static_cast<int>(std::lround(static_cast<float>(logical_w) * actual_scale))),
        std::max(1, static_cast<int>(std::lround(static_cast<float>(logical_h) * actual_scale)))};
    if (!style.frameless) {
        ::AdjustWindowRectEx(&actual_rc, style_bits, FALSE, 0);
    }

    const int phys_w = actual_rc.right - actual_rc.left;
    const int phys_h = actual_rc.bottom - actual_rc.top;
    bool has_center = false;
    int center_x = 0, center_y = 0;
    if (owner_hwnd != nullptr && !style.popup) {
        RECT orc{};
        if (::GetWindowRect(owner_hwnd, &orc)) {
            center_x = orc.left + ((orc.right - orc.left) - phys_w) / 2;
            center_y = orc.top + ((orc.bottom - orc.top) - phys_h) / 2;
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            if (HMONITOR mon = ::MonitorFromWindow(owner_hwnd, MONITOR_DEFAULTTONEAREST);
                mon != nullptr && ::GetMonitorInfoW(mon, &mi)) {
                const int max_x = std::max<int>(mi.rcWork.left, mi.rcWork.right - phys_w);
                const int max_y = std::max<int>(mi.rcWork.top, mi.rcWork.bottom - phys_h);
                center_x = std::clamp<int>(center_x, mi.rcWork.left, max_x);
                center_y = std::clamp<int>(center_y, mi.rcWork.top, max_y);
            }
            has_center = true;
        }
    }

    if (style.frameless) {
        set_dwm_attribute(hwnd, 33, 2); // DWMWA_WINDOW_CORNER_PREFERENCE = DWMWCP_ROUND
        // 子类化在创建窗口后生效，需重新触发非客户区计算。
        const UINT swp_flags =
            (has_center ? 0u : SWP_NOMOVE) | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED;
        ::SetWindowPos(hwnd, nullptr, center_x, center_y, phys_w, phys_h, swp_flags);
    } else if (actual_scale != init_scale || has_center) {
        const UINT swp_flags = (has_center ? 0u : SWP_NOMOVE) | SWP_NOZORDER | SWP_NOACTIVATE;
        ::SetWindowPos(hwnd, nullptr, center_x, center_y, phys_w, phys_h, swp_flags);
    }
    return hwnd;
}

void Win32Platform::destroy_window(void* native) {
    if (native == nullptr) return;
    HWND hwnd = static_cast<HWND>(native);
    release_modal_owner(hwnd);
    if (const auto it = g_frames.find(hwnd); it != g_frames.end() && it->second) {
        drop_frame_timer(hwnd, *it->second);
    }
    g_frames.erase(hwnd);
    g_chrome.erase(hwnd);
    ::RemoveWindowSubclass(hwnd, WindowSubclassProc, 1);
    ::RemovePropW(hwnd, kCursorProp);
    ::DestroyWindow(hwnd);
}

void Win32Platform::set_drag_band(void* native, const RectF& band) {
    if (native == nullptr) return;
    HWND hwnd = static_cast<HWND>(native);
    ChromeState& chrome = g_chrome[hwnd];
    if (empty(band)) {
        chrome.has_band = false;
        return;
    }
    chrome.has_band = true;
    chrome.drag_band = band;
}

void Win32Platform::set_resize_border(void* native, int pixels) {
    if (native == nullptr) return;
    g_chrome[static_cast<HWND>(native)].resize_border = pixels > 0 ? pixels : 0;
}

int Win32Platform::window_action(void* native, WindowAction action) {
    if (native == nullptr) return 0;
    HWND hwnd = static_cast<HWND>(native);
    switch (action) {
        case WindowAction::Minimize:
            ::ShowWindow(hwnd, SW_MINIMIZE);
            return 0;
        case WindowAction::ToggleMaximize:
            ::ShowWindow(hwnd, ::IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
            return ::IsZoomed(hwnd) ? 1 : 0;
        case WindowAction::RequestClose:
            // 程序已确认，仍走消息队列，避免在按钮回调中同步销毁。
            ::PostMessageW(hwnd, kConfirmedCloseMessage, 0, 0);
            return 0;
        case WindowAction::ToggleTopmost: {
            const bool topmost = (::GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
            ::SetWindowPos(hwnd, topmost ? HWND_NOTOPMOST : HWND_TOPMOST, 0, 0, 0, 0,
                           SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            return topmost ? 0 : 1;
        }
    }
    return 0;
}

bool Win32Platform::is_maximized(void* native) {
    if (native == nullptr) return false;
    return ::IsZoomed(static_cast<HWND>(native)) != 0;
}

bool Win32Platform::is_topmost(void* native) const {
    if (native == nullptr) return false;
    return (::GetWindowLongPtrW(static_cast<HWND>(native), GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
}

void Win32Platform::show_window(void* native, bool activate) {
    if (native == nullptr) return;
    HWND hwnd = static_cast<HWND>(native);
    bool is_modal = false;
    if (const auto it = g_chrome.find(hwnd); it != g_chrome.end()) {
        ChromeState& cs = it->second;
        if (cs.modal && !cs.modal_active && cs.owner_hwnd != nullptr && ::IsWindow(cs.owner_hwnd)) {
            if (::GetCapture() == cs.owner_hwnd) {
                const HWND prev = g_releasing_capture;
                g_releasing_capture = cs.owner_hwnd;
                ::ReleaseCapture();
                g_releasing_capture = prev;
            }
            // 禁用父窗口前记录其原有启用状态。
            cs.owner_was_disabled = !::IsWindowEnabled(cs.owner_hwnd);
            ::EnableWindow(cs.owner_hwnd, FALSE);
            cs.modal_active = true;
            cs.modal_released = false;
            is_modal = true;
        }
    }
    ::ShowWindow(hwnd, activate ? SW_SHOW : SW_SHOWNOACTIVATE);
    ::UpdateWindow(hwnd);
    if (is_modal && activate) ::SetForegroundWindow(hwnd);
}

void Win32Platform::invalidate(void* native) {
    if (native == nullptr) return;
    ::InvalidateRect(static_cast<HWND>(native), nullptr, FALSE);
}

void Win32Platform::invalidate_rect(void* native, const RectF& region) {
    if (native == nullptr) return;
    HWND hwnd = static_cast<HWND>(native);
    const float scale = hwnd_dpi_scale(hwnd);
    RECT rc{static_cast<LONG>(std::floor(region.x * scale)),
            static_cast<LONG>(std::floor(region.y * scale)),
            static_cast<LONG>(std::ceil((region.x + region.w) * scale)),
            static_cast<LONG>(std::ceil((region.y + region.h) * scale))};
    ::InvalidateRect(hwnd, &rc, FALSE);   // FALSE：背景自绘
}

void Win32Platform::set_cursor(void* native, int cursor) {
    if (native == nullptr) return;
    HWND hwnd = static_cast<HWND>(native);
    HCURSOR handle = load_cursor(cursor);
    // 存成窗口属性：WM_SETCURSOR 时用它维持光标，窗口销毁自动清理
    ::SetPropW(hwnd, kCursorProp, reinterpret_cast<HANDLE>(handle));
    ::SetCursor(handle);
}

SizeF Win32Platform::client_size(void* native) {
    if (native == nullptr) return SizeF{};
    HWND hwnd = static_cast<HWND>(native);
    RECT rc{};
    if (!::GetClientRect(hwnd, &rc)) return SizeF{};
    const float scale = hwnd_dpi_scale(hwnd);
    const int pw = rc.right - rc.left;
    const int ph = rc.bottom - rc.top;
    return SizeF{
        pw > 0 ? static_cast<float>(std::max(1, static_cast<int>(std::lround(static_cast<float>(pw) / scale)))) : 0.0f,
        ph > 0 ? static_cast<float>(std::max(1, static_cast<int>(std::lround(static_cast<float>(ph) / scale)))) : 0.0f};
}

PointF Win32Platform::client_origin_on_screen(void* native) {
    HWND hwnd = static_cast<HWND>(native);
    POINT point{};
    if (!hwnd || !::ClientToScreen(hwnd, &point)) return {};
    const float scale = hwnd_dpi_scale(hwnd);
    return {static_cast<float>(point.x) / scale, static_cast<float>(point.y) / scale};
}

bool Win32Platform::move_client_origin(void* native, PointF screen) {
    auto hwnd = static_cast<HWND>(native);
    RECT frame{};
    POINT origin{};
    if (!hwnd || !::GetWindowRect(hwnd, &frame) || !::ClientToScreen(hwnd, &origin)) return false;
    const float scale = hwnd_dpi_scale(hwnd);
    const int sx = static_cast<int>(std::lround(screen.x * scale));
    const int sy = static_cast<int>(std::lround(screen.y * scale));
    return ::SetWindowPos(hwnd, nullptr, sx + frame.left - origin.x,
                          sy + frame.top - origin.y, 0, 0,
                          SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER) != 0;
}

void Win32Platform::activate_window(void* native) {
    if (native) ::SetForegroundWindow(static_cast<HWND>(native));
}

void Win32Platform::raise_window(void* native) {
    if (native)
        ::SetWindowPos(static_cast<HWND>(native), HWND_TOP, 0, 0, 0, 0,
                       SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

void Win32Platform::request_frame(void* native, float delay_ms) {
    if (native == nullptr) return;
    HWND hwnd = static_cast<HWND>(native);
    auto& slot = g_frames[hwnd];
    if (!slot) {
        slot = std::make_unique<FrameState>();
        slot->owner = this;
        slot->hwnd = hwnd;
    }
    FrameState& state = *slot;
    const float want_delay = delay_ms > 0.0f ? delay_ms : 1.0f;
    // 去重合并：已挂着一个不慢于 want_delay 的待触发帧时直接复用，
    // 避免悬停/WM_PAINT 重绘反复同步拆建内核定时器与吞掉已流逝时间。
    if (state.pending && state.delay_ms <= want_delay + 0.5f) {
        return;
    }
    // 需要缩短等待时同步拆旧定时器（回调只做非阻塞 PostMessage，绝不死锁）
    drop_frame_timer(hwnd, state);
    const auto now = std::chrono::steady_clock::now();
    float wait_ms = want_delay;
    if (!state.has_last_tick) {
        state.last_tick_at = now;
        state.has_last_tick = true;
    } else {
        // 扣掉上一帧渲染 + GPU VSync 已经占用的墙钟时间，同时至少保留 1ms 让出消息循环
        const float elapsed =
            std::chrono::duration<float, std::milli>(now - state.last_tick_at).count();
        if (elapsed >= std::max(want_delay * 2.0f, 100.0f)) {
            state.last_tick_at = now;
            wait_ms = want_delay;
        } else {
            wait_ms = std::max(1.0f, want_delay - elapsed);
        }
    }
    state.delay_ms = want_delay;
    state.pending = true;
    state.generation.fetch_add(1, std::memory_order_acq_rel);
    const DWORD due_ms = static_cast<DWORD>(wait_ms + 0.5f);
    // 优先使用定时器队列以减小调度抖动。回调只负责向 UI 线程投递消息。
    if (!::CreateTimerQueueTimer(&state.timer, nullptr, frame_timer_callback, &state,
                                 due_ms > 0 ? due_ms : 1u, 0,
                                 WT_EXECUTEONLYONCE | WT_EXECUTEINTIMERTHREAD)) {
        state.timer = nullptr;
        // 退路：定时器队列建不出来时退回 USER 定时器（精度差，但不至于没有动画）
        ::SetTimer(hwnd, kFrameTimerId, due_ms > 0 ? due_ms : 1u, nullptr);
    }
}

void Win32Platform::cancel_frame(void* native) {
    if (native == nullptr) return;
    HWND hwnd = static_cast<HWND>(native);
    if (const auto it = g_frames.find(hwnd); it != g_frames.end() && it->second) {
        drop_frame_timer(hwnd, *it->second);
        it->second->has_last_tick = false;
        it->second->generation.fetch_add(1, std::memory_order_acq_rel);
    } else {
        ::KillTimer(hwnd, kFrameTimerId);
    }
}

bool Win32Platform::dispatch_messages(Dispatcher& dispatcher, int* exit_code) {
    MSG msg{};
    for (unsigned i = 0; i < 64; ++i) {
        HWND target = nullptr;
        if (!exit_code) {
            // A host owns thread messages and any foreign HWND. Let its loop
            // consume those before processing later input, preserving order.
            if (!dispatcher.attached() || !::PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE) ||
                !msg.hwnd || !dispatcher.attached()) break;
            const auto frame = g_frames.find(msg.hwnd);
            if (frame == g_frames.end() || !frame->second || frame->second->owner != this) break;
            target = msg.hwnd;
        }
        if (!::PeekMessageW(&msg, target, 0, 0, PM_REMOVE)) break;
        if (msg.message == WM_QUIT) {
            // A synchronous message handler may have quit between peeks.
            if (exit_code) *exit_code = static_cast<int>(msg.wParam);
            else ::PostQuitMessage(static_cast<int>(msg.wParam));
            return false;
        }
        if (msg_filter_ != nullptr && msg_filter_(&msg, msg_filter_user_)) continue;
        ::TranslateMessage(&msg);
        ::DispatchMessageW(&msg);
    }
    return true;
}

int Win32Platform::pump(Dispatcher& dispatcher) {
    dispatch_messages(dispatcher, nullptr);
    if (!dispatcher.attached()) return -1;
    // Consume a stale signal before examining the queue. A post racing
    // dispatch either joins this batch or leaves the event signalled.
    ::ResetEvent(wake_event_);
    return dispatcher.dispatch();
}

int Win32Platform::pump_modal(Dispatcher& dispatcher, bool& quit_received) {
    quit_received = false;
    int quit_code = 0;
    if (!dispatch_messages(dispatcher, &quit_code)) {
        ::PostQuitMessage(quit_code);
        quit_received = true;
        return 0;
    }
    if (!dispatcher.attached()) return -1;
    ::ResetEvent(wake_event_);
    return dispatcher.dispatch();
}

int Win32Platform::run(Dispatcher& dispatcher) {
    int exit_code = 0;
    for (;;) {
        if (!dispatch_messages(dispatcher, &exit_code)) return exit_code;
        if (!wait_events(dispatcher.dispatch())) return -1;
    }
}

void Win32Platform::quit() {
    ::PostQuitMessage(0);
}

uint32_t Win32Platform::thread_id() const {
    return static_cast<uint32_t>(::GetCurrentThreadId());
}

Capabilities Win32Platform::capabilities() const {
    // Win10+ + Per-Monitor V2 DPI；帧调度用 SetTimer（一次一帧语义）
    return Capabilities{"win32 + comctl32 v6", /*gpu*/ false, /*color_emoji*/ false,
                        /*frame_scheduling*/ true, /*dpi_awareness*/ true};
}

void Win32Platform::set_native_message_filter(NativeMessageFilter fn, void* user) {
    msg_filter_ = fn;
    msg_filter_user_ = user;
}

} // namespace win32_detail

std::unique_ptr<Platform> create_platform() {
    return std::make_unique<win32_detail::Win32Platform>();
}

} // namespace alg
