// Win32 窗口生命周期、消息派发、DPI 和帧调度。
// 窗口子类过程将原生消息转换为平台无关的 Event。
#include "backend/backend.h"
#include "core/error.h"

#include <windows.h>
#include <commctrl.h>
#include <imm.h>           // 输入法上下文与组字窗口
#include <ole2.h>          // OleInitialize / OleUninitialize（WIN32_LEAN_AND_MEAN 不含 OLE）
#include <windowsx.h>
#include "backend/win32/win32_transfer.h"
#include <mmsystem.h>      // timeBeginPeriod / timeEndPeriod（帧调度精度）
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "imm32.lib")   // 链接 Imm32 输入法接口。

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// 启用 comctl32 v6：SetWindowSubclass / TrackMouseEvent 等行为的现代实现
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' " \
                        "version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace alg {
namespace {

constexpr wchar_t kWindowClassName[] = L"AlGUI.Window.v1";
constexpr wchar_t kNativeHostClassName[] = L"AlGUI.NativeHost.v1";
constexpr wchar_t kNativeHostProp[] = L"AlGUI.NativeHostPtr";

struct Win32NativeHost {
    HWND                parent_hwnd = nullptr;
    HWND                host_hwnd = nullptr;
    NativeHostCallbacks cb{};
    Color               bg{0, 0, 0, 0};

    bool              has_synced = false;
    int               last_x = 0;
    int               last_y = 0;
    int               last_w = 0;
    int               last_h = 0;
    bool              last_visible = false;
    HWND              last_after = nullptr;
    bool              has_rgn = false;
    std::vector<RECT> last_occluders;
    int               last_off_x = 0;
    int               last_off_y = 0;
    int               last_full_w = 0;
    int               last_full_h = 0;
    bool              activating = false;

    HWND     attached_hwnd = nullptr;
    uint32_t attach_flags = 0;
    bool     is_cross_process = false;
    bool     orig_saved = false;
    HWND     orig_parent = nullptr;
    LONG_PTR orig_style = 0;
    LONG_PTR orig_exstyle = 0;
    RECT     orig_rect{};
    int      free_x = 0;
    int      free_y = 0;

    void notify_activate() {
        if (activating || cb.on_activate == nullptr) return;
        activating = true;
        cb.on_activate(cb.user);
        activating = false;
    }
};

LRESULT CALLBACK NativeHostWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    auto* host = reinterpret_cast<Win32NativeHost*>(::GetPropW(hwnd, kNativeHostProp));
    switch (msg) {
        case WM_ERASEBKGND: {
            if (host != nullptr) {
                HDC hdc = reinterpret_cast<HDC>(wparam);
                RECT rc{};
                ::GetClientRect(hwnd, &rc);
                if (host->bg.a > 0) {
                    HBRUSH br = ::CreateSolidBrush(RGB(host->bg.r, host->bg.g, host->bg.b));
                    ::FillRect(hdc, &rc, br);
                    ::DeleteObject(br);
                } else {
                    ::FillRect(hdc, &rc, ::GetSysColorBrush(COLOR_APPWORKSPACE));
                }
                return 1;
            }
            break;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = ::BeginPaint(hwnd, &ps);
            if (host != nullptr) {
                if (host->bg.a > 0) {
                    HBRUSH br = ::CreateSolidBrush(RGB(host->bg.r, host->bg.g, host->bg.b));
                    ::FillRect(hdc, &ps.rcPaint, br);
                    ::DeleteObject(br);
                } else {
                    ::FillRect(hdc, &ps.rcPaint, ::GetSysColorBrush(COLOR_APPWORKSPACE));
                }
            }
            ::EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEACTIVATE:
            if (host != nullptr) host->notify_activate();
            break;
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN:
            if (host != nullptr) host->notify_activate();
            break;
        case WM_PARENTNOTIFY: {
            const UINT ev = LOWORD(wparam);
            if (host != nullptr) {
                if (ev == WM_LBUTTONDOWN || ev == WM_RBUTTONDOWN ||
                    ev == WM_MBUTTONDOWN || ev == WM_XBUTTONDOWN) {
                    host->notify_activate();
                } else if (ev == WM_DESTROY &&
                           reinterpret_cast<HWND>(lparam) == host->attached_hwnd) {
                    host->attached_hwnd = nullptr;
                    host->orig_saved = false;
                    if (host->cb.on_attached_destroyed != nullptr) {
                        host->cb.on_attached_destroyed(host->cb.user);
                    }
                }
            }
            break;
        }
        case WM_NCDESTROY:
            ::RemovePropW(hwnd, kNativeHostProp);
            break;
        default:
            break;
    }
    return ::DefWindowProcW(hwnd, msg, wparam, lparam);
}

/// 把 Shift/Ctrl/Alt 的当前状态填进事件。
/// 鼠标也要它们（多选、框选、编辑器都依赖），所以收成一处 —— 而不是每个分支各写三行 GetKeyState。
void fill_mods(Event& ev) {
    ev.shift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
    ev.ctrl = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
    ev.alt = (::GetKeyState(VK_MENU) & 0x8000) != 0;
}constexpr wchar_t kCursorProp[] = L"AlGUI.WantCursor";
constexpr UINT_PTR kFrameTimerId = 1;
/// 帧到期后投给自己的消息（定时器回调在另一个线程，不能直接跑 UI 逻辑）
constexpr UINT kFrameMessage = WM_APP + 0x51;
constexpr UINT kConfirmedCloseMessage = WM_APP + 0x52;

/// 每个窗口独立调度单帧，是否续帧由内核决定。
/// 定时器队列回调只向 UI 线程投递消息，不直接操作窗口。
struct FrameState {
    const Platform* owner = nullptr;
    HWND  hwnd = nullptr;
    float delay_ms = 16.0f;
    bool  pending = false;
    bool  has_last_tick = false;
    HANDLE timer = nullptr;                                 ///< CreateTimerQueueTimer 的句柄
    std::atomic<uint32_t> generation{0};                    ///< 每次重武装递增，屏蔽陈旧 kFrameMessage
    std::chrono::steady_clock::time_point last_tick_at{};   ///< 上帧 tick 起跳时间戳（含渲染+VSync 耗时）
};

std::unordered_map<HWND, std::unique_ptr<FrameState>> g_frames;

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

/// 无边框窗口（自绘标题栏）的额外状态。
/// 拖拽带与缩放边宽度由 core 给（逻辑客户区 DIP 坐标），在 WM_NCHITTEST 时按窗口 DPI 换算。
struct ChromeState {
    bool  frameless = false;
    bool  popup = false;
    bool  touch_input = false;
    bool  has_band = false;
    RectF drag_band{};
    int   resize_border = 8;
    HWND  owner_hwnd = nullptr;
    bool  modal = false;
    bool  modal_active = false;
    bool  owner_was_disabled = false;
    bool  modal_released = false;
    bool  close_sent = false;
    bool  alt_wheel_used = false;
    FileDropHandler file_drop;
};

std::unordered_map<HWND, ChromeState> g_chrome;
HWND g_releasing_capture = nullptr;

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

/// 归一化按键：VK_* → alg::Key（core 只认归一化后的键）
Key map_vk(WPARAM vk) {
    switch (vk) {
        case VK_TAB:      return Key::Tab;
        case VK_SPACE:    return Key::Space;
        case VK_RETURN:   return Key::Enter;
        case VK_ESCAPE:   return Key::Escape;
        case VK_LEFT:     return Key::Left;
        case VK_RIGHT:    return Key::Right;
        case VK_UP:       return Key::Up;
        case VK_DOWN:     return Key::Down;
        // 退格键同时产生 VK_BACK 与 WM_CHAR。删除动作只在 KeyDown 路径处理一次。
        case VK_BACK:     return Key::Backspace;
        case VK_DELETE:   return Key::Delete;
        case VK_HOME:     return Key::Home;
        case VK_END:      return Key::End;
        // 多行编辑翻页键
        case VK_PRIOR:    return Key::PageUp;
        case VK_NEXT:     return Key::PageDown;
        // 单独按下的修饰键也需传给热键控件。
        case VK_SHIFT:    return Key::Shift;
        case VK_CONTROL:  return Key::Control;
        case VK_MENU:     return Key::Menu;
        default:          return Key::Unknown;
    }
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

/// WM_CHAR 传递 UTF-16 码元，补充平面字符需要合并连续的高、低代理项。
thread_local wchar_t g_pending_high_surrogate = 0;

/// 将 WM_CHAR 转成 UTF-8。未完成的代理对或不作为文本处理的控制键返回空串。
/// 保留 Ctrl 组合键的控制码供编辑命令使用。
std::string char_message_to_utf8(wchar_t unit) {
    // 退格、Tab 和换行由 KeyDown 处理，避免再次作为控制字符输入。
    const bool keydown_control = (unit == 0x08 || unit == 0x09 || unit == 0x0A || unit == 0x0D);
    const bool c0_command = (unit >= 0x01 && unit <= 0x1A && !keydown_control);
    if ((unit < 0x20 && !c0_command) || unit == 0x7F) {
        g_pending_high_surrogate = 0;
        return {};
    }

    if (unit >= 0xD800 && unit <= 0xDBFF) {          // 高位代理：先存着，等配对
        g_pending_high_surrogate = unit;
        return {};
    }
    if (unit >= 0xDC00 && unit <= 0xDFFF) {          // 低位代理
        const wchar_t high = g_pending_high_surrogate;
        g_pending_high_surrogate = 0;
        if (high == 0) return {};                    // 落单的低位代理：丢弃（不产生非法 UTF-8）
        const wchar_t pair[2] = {high, unit};
        return narrow_utf16(std::wstring_view(pair, 2));
    }
    g_pending_high_surrogate = 0;
    const wchar_t one[1] = {unit};
    return narrow_utf16(std::wstring_view(one, 1));
}

/// Ctrl 加字母可产生 0x01 至 0x1A 的控制码，合成消息未必能查询到按键状态。
/// 与 Tab 和换行等键重码时，需额外检查 Ctrl 状态。
bool char_message_has_ctrl(WPARAM unit) {
    if (unit == static_cast<WPARAM>(VK_CONTROL)) return true;   // 显式"我这一条是 Ctrl+键"
    if (unit < 0x01u || unit > 0x1Au) return false;             // 不在 C0 控制字符区间
    switch (unit) {                                             // 这几个是"按键"不是"Ctrl 组合"
        case 0x08u:                                             // Backspace（绝不可误判为 Ctrl+H）
        case 0x09u:                                             // Tab
        case 0x0Au:                                             // LF
        case 0x0Du:                                             // CR（回车）
        case 0x1Bu:                                             // ESC
            break;
        default:
            return true;                                        // Ctrl+A/C/V/X 等
    }
    return (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
}

HCURSOR load_right_arrow_cursor() {
    static HCURSOR cached = []() -> HCURSOR {
        // 行号栏的选行光标使用 32×32 单色箭头，热点位于右上角 (31, 0)。
        static constexpr BYTE kAndMask[128] = {
            0xFF, 0xFF, 0xFF, 0xFC, 0xFF, 0xFF, 0xFF, 0xF8, 0xFF, 0xFF, 0xFF, 0xF0, 0xFF, 0xFF, 0xFF, 0xE0,
            0xFF, 0xFF, 0xFF, 0xC0, 0xFF, 0xFF, 0xFF, 0x80, 0xFF, 0xFF, 0xFF, 0x00, 0xFF, 0xFF, 0xFE, 0x00,
            0xFF, 0xFF, 0xFC, 0x00, 0xFF, 0xFF, 0xF8, 0x00, 0xFF, 0xFF, 0xF0, 0x00, 0xFF, 0xFF, 0xFF, 0x00,
            0xFF, 0xFF, 0xFF, 0x00, 0xFF, 0xFF, 0xFE, 0x18, 0xFF, 0xFF, 0xFE, 0x1C, 0xFF, 0xFF, 0xFC, 0x3E,
            0xFF, 0xFF, 0xFC, 0x3F, 0xFF, 0xFF, 0xF8, 0x7F, 0xFF, 0xFF, 0xF8, 0x7F, 0xFF, 0xFF, 0xFE, 0xFF,
            0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
            0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
            0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        };
        static constexpr BYTE kXorMask[128] = {
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x0E,
            0x00, 0x00, 0x00, 0x1E, 0x00, 0x00, 0x00, 0x3E, 0x00, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x00, 0xFE,
            0x00, 0x00, 0x01, 0xFE, 0x00, 0x00, 0x03, 0xFE, 0x00, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x00, 0x7E,
            0x00, 0x00, 0x00, 0x66, 0x00, 0x00, 0x00, 0xC2, 0x00, 0x00, 0x00, 0xC0, 0x00, 0x00, 0x01, 0x80,
            0x00, 0x00, 0x01, 0x80, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        };
        HCURSOR cur = ::CreateCursor(::GetModuleHandleW(nullptr), 31, 0, 32, 32, kAndMask, kXorMask);
        return cur != nullptr ? cur : ::LoadCursorW(nullptr, IDC_ARROW);
    }();
    return cached;
}

HCURSOR load_cursor(int cursor) {
    switch (cursor) {
        case static_cast<int>(Cursor::Hand):       return ::LoadCursorW(nullptr, IDC_HAND);
        case static_cast<int>(Cursor::Text):       return ::LoadCursorW(nullptr, IDC_IBEAM);
        // 用于分割条、列宽边界和缩放角的尺寸光标。
        case static_cast<int>(Cursor::SizeNS):     return ::LoadCursorW(nullptr, IDC_SIZENS);
        case static_cast<int>(Cursor::SizeWE):     return ::LoadCursorW(nullptr, IDC_SIZEWE);
        case static_cast<int>(Cursor::SizeAll):    return ::LoadCursorW(nullptr, IDC_SIZEALL);
        case static_cast<int>(Cursor::RightArrow): return load_right_arrow_cursor();
        case static_cast<int>(Cursor::SizeNWSE):   return ::LoadCursorW(nullptr, IDC_SIZENWSE);
        case static_cast<int>(Cursor::SizeNESW):   return ::LoadCursorW(nullptr, IDC_SIZENESW);
        case static_cast<int>(Cursor::Cross):      return ::LoadCursorW(nullptr, IDC_CROSS);
        default:                                   return ::LoadCursorW(nullptr, IDC_ARROW);
    }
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

// Handle the entire touch/pen sequence on opted-in windows. Passing only some
// contact messages to DefSubclassProc can also generate compatibility clicks.
bool post_pointer(HWND hwnd, UINT msg, WPARAM wp, WindowCallbacks& cb) {
    const UINT32 id = GET_POINTERID_WPARAM(wp);
    POINTER_INFO info{};
    if (!::GetPointerInfo(id, &info)) {
        if (msg == WM_POINTERCAPTURECHANGED || msg == WM_POINTERUP) cb.cancel_contacts();
        return true;
    }
    if (info.pointerType != PT_TOUCH && info.pointerType != PT_PEN) return false;
    PointerSample sample{};
    sample.id = id;
    sample.device = info.pointerType == PT_PEN ? PointerDevice::Pen : PointerDevice::Touch;
    if (msg == WM_POINTERCAPTURECHANGED || (info.pointerFlags & POINTER_FLAG_CANCELED))
        sample.phase = PointerPhase::Cancel;
    else if (msg == WM_POINTERDOWN)
        sample.phase = PointerPhase::Down;
    else if (msg == WM_POINTERUP)
        sample.phase = PointerPhase::Up;
    else if (info.pointerFlags & POINTER_FLAG_INCONTACT)
        sample.phase = PointerPhase::Move;
    else return true; // Out-of-contact pen hover.

    POINT client = info.ptPixelLocation;
    if (!::ScreenToClient(hwnd, &client)) {
        cb.cancel_contacts();
        return true;
    }
    const float scale = hwnd_dpi_scale(hwnd);
    sample.x = static_cast<float>(client.x) / scale;
    sample.y = static_cast<float>(client.y) / scale;
    // Expand the 32-bit message clock across GetTickCount wraparound.
    const ULONGLONG now = ::GetTickCount64();
    sample.time_ms = now - (static_cast<DWORD>(now) - info.dwTime);
    if (info.pointerFlags & POINTER_FLAG_FIRSTBUTTON) sample.buttons |= MouseButtonLeft;
    if (info.pointerFlags & POINTER_FLAG_SECONDBUTTON) sample.buttons |= MouseButtonRight;
    if (info.pointerType == PT_PEN) {
        POINTER_PEN_INFO pen{};
        if (::GetPointerPenInfo(id, &pen) && (pen.penMask & PEN_MASK_PRESSURE))
            sample.pressure = static_cast<float>(pen.pressure) / 1024.f;
    } else {
        POINTER_TOUCH_INFO touch{};
        if (::GetPointerTouchInfo(id, &touch) && (touch.touchMask & TOUCH_MASK_PRESSURE))
            sample.pressure = static_cast<float>(touch.pressure) / 1024.f;
    }
    cb.on_pointer(sample);
    return true;
}

LRESULT CALLBACK WindowSubclassProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam,
                                    UINT_PTR subclass_id, DWORD_PTR ref_data) try {
    auto* cb = reinterpret_cast<WindowCallbacks*>(ref_data);
    const auto chrome_it = g_chrome.find(hwnd);
    const bool frameless = chrome_it != g_chrome.end() && chrome_it->second.frameless;
    if (cb != nullptr) {
        Event ev;
        switch (msg) {
            // 无边框窗口（自绘标题栏）的四条消息
            // 配方就是一句：客户区撑满整个窗口（WM_NCCALCSIZE 返回 0），
            // 圆角/投影交给 DWM，拖拽与缩放在 WM_NCHITTEST 里按 core 给的带子回答。
            case WM_NCCALCSIZE:
                if (frameless && wparam == TRUE) {
                    // 客户区撑满整窗；但最大化时不能用"窗口矩形"当客户区：
                    // WS_THICKFRAME 的窗口在最大化时会比工作区大一圈（四周各多一个边框厚度），
                    // 直接用就会顶到屏幕外面去。所以最大化时干脆把客户区设成显示器工作区 ——
                    // 这比"减掉边框厚度"稳（不用猜 SM_CXSIZEFRAME/CXPADDEDBORDER 的组合，
                    // 那笔减法在 125% DPI 下还会跟任务栏位置打架）。
                    auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lparam);
                    if (::IsZoomed(hwnd)) {
                        MONITORINFO mi{};
                        mi.cbSize = sizeof(mi);
                        if (::GetMonitorInfoW(::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST),
                                              &mi)) {
                            params->rgrc[0] = mi.rcWork;
                        }
                    }
                    return 0;
                }
                break;
            case WM_MOUSEACTIVATE:
                if (chrome_it != g_chrome.end() && chrome_it->second.popup) {
                    return MA_NOACTIVATE;
                }
                break;
            case WM_NCHITTEST: {
                if (!frameless || chrome_it == g_chrome.end()) break;
                const ChromeState& chrome = chrome_it->second;
                if (chrome.popup) return HTCLIENT;
                const float scale = hwnd_dpi_scale(hwnd);
                RECT window_rect{};
                ::GetWindowRect(hwnd, &window_rect);
                const int w = window_rect.right - window_rect.left;
                const int h = window_rect.bottom - window_rect.top;
                const int x = GET_X_LPARAM(lparam) - window_rect.left;
                const int y = GET_Y_LPARAM(lparam) - window_rect.top;

                // 1) 边缘缩放带（最大化时不给：贴着屏幕边缘拖会误触）
                const int border = chrome.resize_border > 0
                    ? std::max(1, static_cast<int>(std::lround(static_cast<float>(chrome.resize_border) * scale)))
                    : 0;
                if (border > 0 && !::IsZoomed(hwnd)) {
                    const bool left = x < border, right = x >= w - border;
                    const bool top = y < border, bottom = y >= h - border;
                    if (top && left) return HTTOPLEFT;
                    if (top && right) return HTTOPRIGHT;
                    if (bottom && left) return HTBOTTOMLEFT;
                    if (bottom && right) return HTBOTTOMRIGHT;
                    if (left) return HTLEFT;
                    if (right) return HTRIGHT;
                    if (top) return HTTOP;
                    if (bottom) return HTBOTTOM;
                }
                // 2) 拖拽带：按住这里 = 拖窗口（对应系统标题栏的行为：双击最大化也照搬）
                if (chrome.has_band) {
                    POINT pt{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
                    ::ScreenToClient(hwnd, &pt);
                    const float lx = static_cast<float>(pt.x) / scale;
                    const float ly = static_cast<float>(pt.y) / scale;
                    if (contains(chrome.drag_band, lx, ly) &&
                        (cb == nullptr || cb->caption_drag_at(lx, ly))) {
                        return HTCAPTION;
                    }
                }
                return HTCLIENT;
            }
            case WM_DPICHANGED: {
                const UINT new_dpi = HIWORD(wparam);
                const float new_scale = new_dpi > 0
                    ? std::clamp(static_cast<float>(new_dpi) / 96.0f, 0.5f, 4.0f)
                    : hwnd_dpi_scale(hwnd);
                ev.kind = EventKind::DpiChanged;
                ev.delta = new_scale;
                post(cb, ev);
                if (const auto* suggested = reinterpret_cast<const RECT*>(lparam)) {
                    ::SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                                   suggested->right - suggested->left,
                                   suggested->bottom - suggested->top,
                                   SWP_NOZORDER | SWP_NOACTIVATE);
                }
                return 0;
            }
            case WM_NCACTIVATE:
                if (frameless) return TRUE;  // 不要系统去画非客户区（激活时闪一下标题栏）
                break;
            case WM_NCPAINT:
                if (frameless) return 0;
                break;
            case WM_GETMINMAXINFO:
                if (frameless) adjust_maximized_rect(hwnd, reinterpret_cast<MINMAXINFO*>(lparam));
                break;
            case WM_ERASEBKGND:
                return 1;                                  // 全自绘，禁止系统擦背景（防闪烁）
            case WM_PAINT: {
                // 用系统给的更新区（rcPaint）当脏区：系统会自动合并重叠的失效区域，
                // 物理像素外扩换算回逻辑 DIP 交给 core 重绘。
                PAINTSTRUCT ps{};
                ::BeginPaint(hwnd, &ps);
                const int pw = ps.rcPaint.right - ps.rcPaint.left;
                const int ph = ps.rcPaint.bottom - ps.rcPaint.top;
                if (pw > 0 && ph > 0) {
                    const float scale = hwnd_dpi_scale(hwnd);
                    const float lx0 = std::floor(static_cast<float>(ps.rcPaint.left) / scale);
                    const float ly0 = std::floor(static_cast<float>(ps.rcPaint.top) / scale);
                    const float lx1 = std::ceil(static_cast<float>(ps.rcPaint.right) / scale);
                    const float ly1 = std::ceil(static_cast<float>(ps.rcPaint.bottom) / scale);
                    ev.kind = EventKind::Paint;
                    ev.x = lx0;
                    ev.y = ly0;
                    ev.width = std::max(1, static_cast<int>(lx1 - lx0));
                    ev.height = std::max(1, static_cast<int>(ly1 - ly0));
                    post(cb, ev);
                }
                ::EndPaint(hwnd, &ps);
                return 0;
            }
            case WM_SIZE: {
                if (wparam == SIZE_MINIMIZED) return 0;
                const float scale = hwnd_dpi_scale(hwnd);
                const int pw = static_cast<int>(LOWORD(lparam));
                const int ph = static_cast<int>(HIWORD(lparam));
                ev.kind = EventKind::Resize;
                ev.width = pw > 0 ? std::max(1, static_cast<int>(std::lround(static_cast<float>(pw) / scale))) : 0;
                ev.height = ph > 0 ? std::max(1, static_cast<int>(std::lround(static_cast<float>(ph) / scale))) : 0;
                post(cb, ev);
                return 0;
            }
            case WM_POINTERDOWN:
            case WM_POINTERUPDATE:
            case WM_POINTERUP:
            case WM_POINTERCAPTURECHANGED:
                if (chrome_it != g_chrome.end() && chrome_it->second.touch_input &&
                    post_pointer(hwnd, msg, wparam, *cb)) return 0;
                break;
            case WM_MOUSEMOVE: {
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                ::TrackMouseEvent(&tme);
                const float scale = hwnd_dpi_scale(hwnd);
                ev.kind = EventKind::PointerMove;
                ev.x = static_cast<float>(GET_X_LPARAM(lparam)) / scale;
                ev.y = static_cast<float>(GET_Y_LPARAM(lparam)) / scale;
                fill_mods(ev);
                post(cb, ev);
                return 0;
            }
            case WM_MOUSELEAVE: {
                if (frameless && chrome_it != g_chrome.end() && chrome_it->second.has_band) {
                    POINT spt{};
                    if (::GetCursorPos(&spt) && ::WindowFromPoint(spt) == hwnd) {
                        POINT cpt = spt;
                        ::ScreenToClient(hwnd, &cpt);
                        const float scale = hwnd_dpi_scale(hwnd);
                        const float lx = static_cast<float>(cpt.x) / scale;
                        const float ly = static_cast<float>(cpt.y) / scale;
                        if (contains(chrome_it->second.drag_band, lx, ly)) {
                            ev.kind = EventKind::PointerMove;
                            ev.x = lx;
                            ev.y = ly;
                            fill_mods(ev);
                            post(cb, ev);
                            return 0;
                        }
                    }
                }
                ev.kind = EventKind::PointerLeave;
                post(cb, ev);
                return 0;
            }
            case WM_NCMOUSEMOVE: {
                if (frameless) {
                    TRACKMOUSEEVENT tme{};
                    tme.cbSize = sizeof(tme);
                    tme.dwFlags = TME_LEAVE | TME_NONCLIENT;
                    tme.hwndTrack = hwnd;
                    ::TrackMouseEvent(&tme);
                    POINT pt{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
                    ::ScreenToClient(hwnd, &pt);
                    const float scale = hwnd_dpi_scale(hwnd);
                    ev.kind = EventKind::PointerMove;
                    ev.x = static_cast<float>(pt.x) / scale;
                    ev.y = static_cast<float>(pt.y) / scale;
                    fill_mods(ev);
                    post(cb, ev);
                }
                break;
            }
            case WM_NCMOUSELEAVE: {
                if (frameless) {
                    POINT spt{};
                    bool still_inside = false;
                    if (::GetCursorPos(&spt) && ::WindowFromPoint(spt) == hwnd) {
                        POINT cpt = spt;
                        ::ScreenToClient(hwnd, &cpt);
                        RECT cr{};
                        if (::GetClientRect(hwnd, &cr) && ::PtInRect(&cr, cpt)) {
                            still_inside = true;
                        }
                    }
                    if (!still_inside) {
                        ev.kind = EventKind::PointerLeave;
                        post(cb, ev);
                    }
                }
                break;
            }
            case WM_NCLBUTTONDOWN:
            case WM_NCRBUTTONDOWN: {
                if (frameless) {
                    ev.kind = EventKind::PointerLeave;
                    post(cb, ev);
                }
                break;
            }
            case WM_XBUTTONDOWN:
                if (GET_XBUTTON_WPARAM(wparam) == XBUTTON1) {
                    const float scale = hwnd_dpi_scale(hwnd);
                    ev.kind = EventKind::NavigateBack;
                    ev.x = static_cast<float>(GET_X_LPARAM(lparam)) / scale;
                    ev.y = static_cast<float>(GET_Y_LPARAM(lparam)) / scale;
                    post(cb, ev);
                    return TRUE;
                }
                break;
            case WM_LBUTTONDOWN:
            case WM_LBUTTONDBLCLK:
            case WM_RBUTTONDOWN: {
                if (::GetFocus() != hwnd) ::SetFocus(hwnd);
                ::SetCapture(hwnd);
                const float scale = hwnd_dpi_scale(hwnd);
                ev.kind = msg == WM_RBUTTONDOWN ? EventKind::PointerDownRight
                        : msg == WM_LBUTTONDBLCLK ? EventKind::PointerDoubleClick
                        : EventKind::PointerDown;
                ev.x = static_cast<float>(GET_X_LPARAM(lparam)) / scale;
                ev.y = static_cast<float>(GET_Y_LPARAM(lparam)) / scale;
                fill_mods(ev);
                post(cb, ev);
                return 0;
            }
            case WM_RBUTTONUP:
            case WM_LBUTTONUP: {
                if (::GetCapture() == hwnd) {
                    const HWND prev = g_releasing_capture;
                    g_releasing_capture = hwnd;
                    ::ReleaseCapture();
                    g_releasing_capture = prev;
                }
                const float scale = hwnd_dpi_scale(hwnd);
                ev.kind = EventKind::PointerUp;
                ev.x = static_cast<float>(GET_X_LPARAM(lparam)) / scale;
                ev.y = static_cast<float>(GET_Y_LPARAM(lparam)) / scale;
                fill_mods(ev);
                post(cb, ev);
                return 0;
            }
            case WM_CAPTURECHANGED:
                if (reinterpret_cast<HWND>(lparam) != hwnd && g_releasing_capture != hwnd) {
                    ev.kind = EventKind::CaptureLost;
                    fill_mods(ev);
                    post(cb, ev);
                }
                return 0;
            case WM_MOUSEWHEEL:
                // 滚轮消息里的坐标是屏幕坐标（其它鼠标消息是客户区坐标）——
                // 必须转成客户区，否则"滚轮投给指针下的控件"会投错人（嵌套滚动区直接失效）
                {
                    POINT pt{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
                    ::ScreenToClient(hwnd, &pt);
                    const float scale = hwnd_dpi_scale(hwnd);
                    ev.kind = EventKind::Wheel;
                    ev.x = static_cast<float>(pt.x) / scale;
                    ev.y = static_cast<float>(pt.y) / scale;
                    ev.delta = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wparam)) / WHEEL_DELTA;
                    fill_mods(ev);
                    if (ev.alt) {
                        if (const auto it = g_chrome.find(hwnd); it != g_chrome.end()) {
                            it->second.alt_wheel_used = true;
                        }
                    }
                    post(cb, ev);
                }
                return 0;
            case WM_MOUSEHWHEEL:
                // 横向倾角滚轮 / 触控板横向滚动：复用 Shift+滚轮横向通道并保留 Alt/Ctrl 修饰键
                // （Win32 WM_MOUSEHWHEEL 正值向右滚，与 Viewport::wheel 约定符号相反，故取反）
                {
                    POINT pt{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
                    ::ScreenToClient(hwnd, &pt);
                    const float scale = hwnd_dpi_scale(hwnd);
                    ev.kind = EventKind::Wheel;
                    ev.x = static_cast<float>(pt.x) / scale;
                    ev.y = static_cast<float>(pt.y) / scale;
                    ev.delta = -static_cast<float>(GET_WHEEL_DELTA_WPARAM(wparam)) / WHEEL_DELTA;
                    fill_mods(ev);
                    ev.shift = true;
                    if (ev.alt) {
                        if (const auto it = g_chrome.find(hwnd); it != g_chrome.end()) {
                            it->second.alt_wheel_used = true;
                        }
                    }
                    post(cb, ev);
                }
                return 0;
            case WM_KEYDOWN:
            // Alt 组合键通过 WM_SYSKEYDOWN 传递，需与普通按键一起派发。
            case WM_SYSKEYDOWN: {
                if (msg == WM_SYSKEYDOWN && wparam == VK_MENU && (lparam & 0x40000000) == 0) {
                    if (const auto it = g_chrome.find(hwnd); it != g_chrome.end()) {
                        it->second.alt_wheel_used = false;
                    }
                }
                const Key key = map_vk(wparam);
                // 字母、数字和功能键可能没有语义枚举值，保留原生键码供热键控件识别。
                ev.kind = EventKind::KeyDown;
                ev.key = key;
                // 原生码原样带上：热键框要靠它显示/回存字母、数字、F1-F24
                ev.key_code = static_cast<int32_t>(wparam);
                fill_mods(ev);      // 键盘与鼠标共用一处（Shift/Ctrl/Alt）
                post(cb, ev);
                return 0;
            }
            case WM_SYSKEYUP: {
                // Alt+滚轮快速滚动后松开 Alt：吞掉本次 VK_MENU 抬起，防止 DefWindowProc 误发
                // SC_KEYMENU 进入系统菜单焦点陷阱（常规 Alt+Space / Alt+F4 不受影响）。
                if (wparam == VK_MENU) {
                    if (const auto it = g_chrome.find(hwnd);
                        it != g_chrome.end() && it->second.alt_wheel_used) {
                        it->second.alt_wheel_used = false;
                        return 0;
                    }
                }
                break;
            }
            case WM_SYSCOMMAND: {
                if ((wparam & 0xFFF0u) == SC_KEYMENU && lparam == 0) {
                    if (const auto it = g_chrome.find(hwnd);
                        it != g_chrome.end() && it->second.alt_wheel_used) {
                        it->second.alt_wheel_used = false;
                        return 0;
                    }
                }
                break;
            }
            case WM_CHAR: {
                // 字符输入。WM_CHAR 由 TranslateMessage 从 WM_KEYDOWN 派生（消息循环里已经调过），
                // 所以这里拿到的就是"最终该插入的字符"——粘字符、输入法、Alt 码都走这一条。
                const std::string utf8 = char_message_to_utf8(static_cast<wchar_t>(wparam));
                if (utf8.empty()) return 0;              // 该丢的控制字符/半个代理对：不是文本
                ev.kind = EventKind::TextInput;
                ev.text_utf8 = utf8.c_str();             // 生命周期到 post() 返回为止（同步调用）
                // WM_CHAR 也需传递修饰键状态，以区分字符输入和编辑命令。
                fill_mods(ev);
                // `GetKeyState` 在合成 WM_CHAR 下读不到按下的 Ctrl，所以再按 wParam 兜一层
                // （真实键盘两条都成立，见 `char_message_has_ctrl` 的说明）。
                if (char_message_has_ctrl(wparam)) ev.ctrl = true;
                post(cb, ev);
                return 0;
            }
            // 输入法组字
            case WM_IME_SETCONTEXT:
                // 控件在文本流中绘制组字串，只屏蔽系统的组字窗口。
                // 保留候选窗口等其他显示标志，由默认窗口过程管理。
                lparam = static_cast<LPARAM>(static_cast<DWORD>(lparam) &
                                             ~static_cast<DWORD>(ISC_SHOWUICOMPOSITIONWINDOW));
                break;

            case WM_IME_STARTCOMPOSITION: {
                // 组字开始（还没有内容）：内核借这一条问一次插入符位置，并回调
                // `ime_set_spot` 把组字窗摆好 —— 所以先发事件。
                ev.kind = EventKind::ImeStart;
                // `ime_flags` 传 0 = "组字串由控件自己画"（理由见上面
                // `WM_IME_SETCONTEXT` 那段）。
                ev.ime_flags = 0;
                post(cb, ev);
                // 组字开始由控件处理，避免默认窗口过程再显示系统组字窗口。
                return 0;
            }

            case WM_IME_COMPOSITION: {
                // 此处只读取未提交的组字串，交给控件内联绘制。
                // 已提交的 GCS_RESULTSTR 由默认窗口过程转换为 WM_IME_CHAR 和 WM_CHAR，
                // 再次读取并插入结果串会导致字符重复。
                if ((static_cast<DWORD>(lparam) & (GCS_COMPSTR | GCS_CURSORPOS)) != 0) {
                    HIMC himc = ::ImmGetContext(hwnd);
                    if (himc != nullptr) {
                        const LONG bytes =
                            ::ImmGetCompositionStringW(himc, GCS_COMPSTR, nullptr, 0);
                        std::wstring wide(
                            bytes > 0 ? static_cast<size_t>(bytes) / sizeof(wchar_t) : 0, L'\0');
                        if (bytes > 0) {
                            ::ImmGetCompositionStringW(himc, GCS_COMPSTR, wide.data(), bytes);
                        }
                        // GCS_CURSORPOS 返回 UTF-16 码元位置，派发前需换算为 UTF-8 字节偏移。
                        const LONG units = ::ImmGetCompositionStringW(himc, GCS_CURSORPOS, nullptr, 0);
                        const size_t take = (units >= 0 && static_cast<size_t>(units) < wide.size())
                                                ? static_cast<size_t>(units)
                                                : wide.size();
                        const std::string utf8 = narrow_utf16(wide);
                        const int32_t caret_bytes = static_cast<int32_t>(
                            narrow_utf16(std::wstring_view(wide.data(), take)).size());
                        ::ImmReleaseContext(hwnd, himc);      // 与 ImmGetContext 严格配对
                        ev.kind = EventKind::ImeComposition;
                        ev.text_utf8 = utf8.c_str();
                        ev.caret = caret_bytes;
                        // 0 = "控件内联画组字串"（见 `WM_IME_SETCONTEXT` 那段）
                        ev.ime_flags = 0;
                        post(cb, ev);
                    }
                } else if (lparam == 0) {
                    // MSDN WM_IME_COMPOSITION: lParam == 0 表示当前组字串已被输入法取消/清空
                    ev.kind = EventKind::ImeCancel;
                    post(cb, ev);
                }
                break;                       // 交给 DefSubclassProc（提交那一半要靠它）
            }

            case WM_IME_ENDCOMPOSITION:
                // 组字结束。提交已经在上面的 `GCS_RESULTSTR` 里送过了（那时候控件的
                // 组字状态就被清掉），所以这一条对控件而言是幂等的"收尾"：
                // 取消/放弃的场合正是靠它把那段未提交状态丢掉。
                ev.kind = EventKind::ImeCancel;
                post(cb, ev);
                break;

            // 切换输入语言或输入法后重新同步插入符位置和字体。
            case WM_INPUTLANGCHANGE:
            case WM_IME_SELECT:
                ev.kind = EventKind::ImeStart;
                // 0 = "控件内联画组字串"（见 `WM_IME_SETCONTEXT` 那段）
                ev.ime_flags = 0;
                post(cb, ev);
                break;

            // 未提供再转换所需的上下文文本，IMR_RECONVERTSTRING 返回零。
            case WM_IME_REQUEST:
                return 0;

            case WM_ACTIVATE: {
                const WORD state = LOWORD(wparam);
                if (state == WA_INACTIVE) {
                    if (const auto it = g_chrome.find(hwnd); it != g_chrome.end()) {
                        it->second.alt_wheel_used = false;
                    }
                }
                ev.kind = (state == WA_INACTIVE) ? EventKind::FocusLost : EventKind::FocusGained;
                post(cb, ev);
                break;
            }
            case WM_SETFOCUS:
                ev.kind = EventKind::FocusGained;
                post(cb, ev);
                return 0;
            case WM_KILLFOCUS: {
                // 焦点移入本窗口内的原生子窗（如 MDI 原生客户区）时顶层窗口仍处于激活态，不灰掉标题栏。
                HWND gained = reinterpret_cast<HWND>(wparam);
                if (gained != nullptr && (gained == hwnd || ::IsChild(hwnd, gained))) {
                    return 0;
                }
                if (const auto it = g_chrome.find(hwnd); it != g_chrome.end()) {
                    it->second.alt_wheel_used = false;
                }
                ev.kind = EventKind::FocusLost;
                post(cb, ev);
                return 0;
            }
            case kFrameMessage:
            case WM_TIMER: {
                // 正常路径是定时器队列消息（kFrameMessage）；WM_TIMER 只是"定时器队列
                // 建不出来"时的退路 —— 两者共用 take_frame_dt，测量不会漂移
                if (msg == WM_TIMER && wparam != kFrameTimerId) break;
                float dt = 16.0f;
                if (!take_frame_dt(hwnd, msg == WM_TIMER, wparam, dt)) return 0;
                ev.kind = EventKind::Timer;
                ev.delta = dt;
                post(cb, ev);
                return 0;
            }
            case WM_SETCURSOR: {
                // 仅在客户区内维持控件光标，避免覆盖无边框窗口边缘（HTLEFT 等）的系统缩放箭头
                if (LOWORD(lparam) == HTCLIENT) {
                    const auto want = reinterpret_cast<HCURSOR>(::GetPropW(hwnd, kCursorProp));
                    if (want != nullptr) {
                        ::SetCursor(want);
                        return TRUE;
                    }
                }
                break;
            }
            case WM_DROPFILES: {
                auto drop = reinterpret_cast<HDROP>(wparam);
                struct Finish { HDROP handle; ~Finish() { ::DragFinish(handle); } } finish{drop};
                if (chrome_it == g_chrome.end() || !chrome_it->second.file_drop ||
                    !::IsWindowEnabled(hwnd)) return 0;
                try {
                    // A callback can unregister itself or close this window.
                    auto deliver = chrome_it->second.file_drop;
                    POINT point{};
                    ::DragQueryPoint(drop, &point);
                    const auto paths = win_drop_files(drop);
                    const float scale = hwnd_dpi_scale(hwnd);
                    if (!paths.empty()) deliver(paths, point.x / scale, point.y / scale);
                } catch (...) { /* never unwind through the native window procedure */ }
                return 0;
            }
            case WM_CLOSE:
                // 用户可以取消，确认前不能解除模态或标记为已关闭。
                if (!::IsWindowEnabled(hwnd) || !cb->accept_close_request()) return 0;
                [[fallthrough]];
            case kConfirmedCloseMessage: {
                // 在原生窗口销毁前派发关闭通知。模态窗口先恢复父窗口状态与激活权。
                release_modal_owner(hwnd);
                if (const auto it = g_chrome.find(hwnd); it != g_chrome.end()) {
                    it->second.close_sent = true;
                }
                ev.kind = EventKind::Close;
                post(cb, ev);
                return 0;
            }
            case WM_DESTROY: {
                release_modal_owner(hwnd);
                bool already_closed = false;
                if (const auto cit = g_chrome.find(hwnd); cit != g_chrome.end()) {
                    already_closed = cit->second.close_sent;
                }
                if (const auto it = g_frames.find(hwnd); it != g_frames.end() && it->second) {
                    drop_frame_timer(hwnd, *it->second);  // 定时器回调会朝这个窗口 PostMessage，
                }                                         // 窗口没了必须先把定时器拆掉
                g_frames.erase(hwnd);
                g_chrome.erase(hwnd);
                ::RemovePropW(hwnd, kCursorProp);
                if (!already_closed) {
                    ev.kind = EventKind::Close;
                    post(cb, ev);
                }
                // 窗口销毁不直接退出消息循环。退出时机由引擎根据存活窗口数决定。
                return 0;
            }
            case WM_NCDESTROY:
                ::RemoveWindowSubclass(hwnd, WindowSubclassProc, subclass_id);
                break;                                     // 交给 DefSubclassProc 收尾
            default:
                break;
        }
    }
    return ::DefSubclassProc(hwnd, msg, wparam, lparam);
} catch (const std::bad_alloc&) {
    report_error(ErrorCode::out_of_memory, "WindowSubclassProc");
    return 0;
} catch (...) {
    report_error(ErrorCode::internal, "WindowSubclassProc");
    return 0;
}

class Win32Platform final : public Platform {
public:
    bool chinese_ui() const override { return PRIMARYLANGID(::GetUserDefaultUILanguage()) == LANG_CHINESE; }
    bool init(std::string& err) override;
    void shutdown() override;

    void* create_window(const std::string& title_utf8, int w, int h,
                        const WindowStyle& style, WindowCallbacks& cb, std::string& err) override;
    void destroy_window(void* native) override;
    void show_window(void* native, bool activate) override;
    void invalidate(void* native) override;
    void invalidate_rect(void* native, const RectF& region) override;
    void set_cursor(void* native, int cursor) override;
    float window_dpi_scale(void* native) const override {
        return hwnd_dpi_scale(static_cast<HWND>(native));
    }
    SizeF client_size(void* native) override;
    PointF client_origin_on_screen(void* native) override;
    bool move_client_origin(void* native, PointF screen) override;
    void activate_window(void* native) override;
    void raise_window(void* native) override;
    void ime_set_spot(void* native, float x, float y, float line_h,
                      const char* font_family_utf8, float font_size) override;
    void ime_notify(void* native, bool commit) override;
    bool ime_available(void* native) const override;
    void request_frame(void* native, float delay_ms) override;
    void cancel_frame(void* native) override;
    void set_drag_band(void* native, const RectF& band) override;
    /// 系统剪贴板（P2）：Win32 的 `CF_UNICODETEXT`
    bool clipboard_get_text(std::string& out_utf8) override;
    bool clipboard_set_text(void* native, const std::string& utf8) override;
    bool clipboard_get_data(const std::string& mime, std::string& out) override {
        return win_clipboard_get(mime, out);
    }
    bool clipboard_set_data(void* native, ClipboardData data) override {
        return win_clipboard_set(static_cast<HWND>(native), data);
    }
    bool set_drop_files_handler(void* native, FileDropHandler handler) override {
        const HWND hwnd = static_cast<HWND>(native);
        const auto it = g_chrome.find(hwnd);
        if (it == g_chrome.end()) return false;
        it->second.file_drop = std::move(handler);
        ::DragAcceptFiles(hwnd, it->second.file_drop ? TRUE : FALSE);
        return true;
    }
    void set_resize_border(void* native, int pixels) override;
    void set_frame_border_color(void* native, const Color* color) override {
        // DWMWA_BORDER_COLOR, or DWMWA_COLOR_DEFAULT to restore the system preference.
        set_dwm_attribute(static_cast<HWND>(native), 34,
                          color ? RGB(color->r,color->g,color->b) : 0xFFFFFFFFu);
    }
    int  window_action(void* native, WindowAction action) override;
    bool is_maximized(void* native) override;
    bool is_topmost(void* native) const override;

    bool wake() override { return ::SetEvent(wake_event_) != FALSE; }
    int  pump(Dispatcher& dispatcher) override;
    int  pump_modal(Dispatcher& dispatcher, bool& quit_received) override;
    bool wait_events(int timeout_ms) override {
        return ::MsgWaitForMultipleObjectsEx(1, &wake_event_,
            timeout_ms < 0 ? INFINITE : static_cast<DWORD>(timeout_ms),
            QS_ALLINPUT, MWMO_INPUTAVAILABLE) != WAIT_FAILED;
    }
    WaitSources wait_sources() const override {
        return {{{reinterpret_cast<uintptr_t>(wake_event_), 0}}, 1};
    }
    int  run(Dispatcher& dispatcher) override;
    void quit() override;
    uint32_t thread_id() const override;

    Capabilities capabilities() const override;

    NativeHandle window_native_handle(void* native) const override;
    void* create_native_host(void* parent_window, const NativeHostCallbacks& cb,
                             NativeHandle& out_handle) override;
    void destroy_native_host(void* host) override;
    void sync_native_host(void* host, const NativeHostSyncState& state) override;
    bool native_host_attach(void* host, const NativeHandle& child, uint32_t flags) override;
    void native_host_detach(void* host, bool restore_original) override;
    NativeHandle native_host_attached(void* host) const override;
    void native_host_focus(void* host) override;
    void set_native_message_filter(NativeMessageFilter fn, void* user) override;

private:
    bool dispatch_messages(Dispatcher& dispatcher, int* exit_code);
    HINSTANCE instance_ = nullptr;
    bool      ole_initialized_ = false;
    bool      class_registered_ = false;
    HANDLE    wake_event_ = nullptr;
    bool      timer_period_raised_ = false;   ///< timeBeginPeriod(1) 是否已调用（shutdown 里配对还回）
    NativeMessageFilter msg_filter_ = nullptr;
    void*     msg_filter_user_ = nullptr;
};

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

// 剪贴板使用 CF_UNICODETEXT，读写时在 LF 和 CRLF 间转换。
namespace {
/// 剪贴板由进程独占。短暂重试后返回失败，避免 UI 线程长时间等待。
bool open_clipboard_retry(HWND owner = nullptr) {
    for (int i = 0; i < 25; ++i) {
        if (::OpenClipboard(owner)) return true;
        ::Sleep(5);
    }
    return false;
}
}  // namespace

bool Win32Platform::clipboard_get_text(std::string& out_utf8) {
    out_utf8.clear();
    if (!open_clipboard_retry()) return false;
    bool ok = false;
    if (HANDLE h = ::GetClipboardData(CF_UNICODETEXT)) {
        if (const wchar_t* w = static_cast<const wchar_t*>(::GlobalLock(h))) {
            const int need = ::WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
            if (need > 1) {
                std::string utf8(static_cast<size_t>(need - 1), '\0');
                ::WideCharToMultiByte(CP_UTF8, 0, w, -1, utf8.data(), need, nullptr, nullptr);
                out_utf8.reserve(utf8.size());
                for (size_t i = 0; i < utf8.size(); ++i) {          // CRLF → LF（顺带吃掉孤立 CR）
                    if (utf8[i] == '\r') {
                        out_utf8.push_back('\n');
                        if (i + 1 < utf8.size() && utf8[i + 1] == '\n') ++i;
                    } else {
                        out_utf8.push_back(utf8[i]);
                    }
                }
                ok = !out_utf8.empty();
            }
            ::GlobalUnlock(h);
        }
    }
    ::CloseClipboard();
    return ok;
}

bool Win32Platform::clipboard_set_text(void* native, const std::string& utf8) {
    // LF → CRLF（Win32 惯例；编辑框那边读回来时会再转回 LF）
    std::string crlf;
    crlf.reserve(utf8.size() + 8);
    for (size_t i = 0; i < utf8.size(); ++i) {
        if (utf8[i] == '\n' && (i == 0 || utf8[i - 1] != '\r')) crlf.push_back('\r');
        crlf.push_back(utf8[i]);
    }
    const int need = ::MultiByteToWideChar(CP_UTF8, 0, crlf.c_str(), -1, nullptr, 0);
    if (need <= 0) return false;
    HGLOBAL mem = ::GlobalAlloc(GMEM_MOVEABLE, static_cast<SIZE_T>(need) * sizeof(wchar_t));
    if (mem == nullptr) return false;
    if (wchar_t* dst = static_cast<wchar_t*>(::GlobalLock(mem))) {
        ::MultiByteToWideChar(CP_UTF8, 0, crlf.c_str(), -1, dst, need);
        ::GlobalUnlock(mem);
    } else {
        ::GlobalFree(mem);
        return false;
    }
    const HWND owner = static_cast<HWND>(native);
    if (!owner || !open_clipboard_retry(owner)) { ::GlobalFree(mem); return false; }
    // SetClipboardData 成功后所有权转移给系统，失败时由调用方释放。
    const bool ok = ::EmptyClipboard() && ::SetClipboardData(CF_UNICODETEXT, mem) != nullptr;
    if (!ok) ::GlobalFree(mem);
    ::CloseClipboard();
    return ok;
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

// 将客户区内的插入符位置和控件字体同步给输入法。
void Win32Platform::ime_set_spot(void* native, float x, float y, float /*line_h*/,
                                 const char* font_family_utf8, float font_size) {
    if (native == nullptr) return;
    HWND hwnd = static_cast<HWND>(native);
    HIMC himc = ::ImmGetContext(hwnd);
    if (himc == nullptr) return;      // 没装输入法 / 没关联上下文：必须是安全空操作

    // COMPOSITIONFORM 使用拥有输入上下文的窗口客户区坐标，不能转换为屏幕坐标。
    const float scale = hwnd_dpi_scale(hwnd);
    COMPOSITIONFORM comp{};
    comp.dwStyle = CFS_POINT;          // 指定组字串起点。
    comp.ptCurrentPos = POINT{static_cast<LONG>(std::lround(x * scale)),
                              static_cast<LONG>(std::lround(y * scale))};

    // 位置未变时跳过位置更新，仍需处理字体或 DPI 变化。
    COMPOSITIONFORM cur{};
    const bool pos_same = ::ImmGetCompositionWindow(himc, &cur) != FALSE &&
                          cur.dwStyle == comp.dwStyle &&
                          cur.ptCurrentPos.x == comp.ptCurrentPos.x &&
                          cur.ptCurrentPos.y == comp.ptCurrentPos.y;
    if (!pos_same) {
        ::ImmSetCompositionWindow(himc, &comp);
    }
    // 候选窗口由输入法根据组字位置自行安排。

    // 组字和候选窗口沿用焦点控件的字体，按当前 DPI 换算高度。
    if (font_family_utf8 != nullptr && font_family_utf8[0] != '\0' && font_size > 0.0f) {
        LOGFONTW lf{};
        const std::wstring family = widen_utf8(font_family_utf8);
        if (!family.empty() && family.size() < LF_FACESIZE) {
            std::wmemcpy(lf.lfFaceName, family.c_str(), family.size());
            lf.lfCharSet = DEFAULT_CHARSET;      // 交给字体名去决定（CJK 字体必须这样）
            lf.lfQuality = CLEARTYPE_QUALITY;
            UINT dpi = 96;
            const UINT got_dpi = ::GetDpiForWindow(hwnd);
            if (got_dpi > 0) dpi = got_dpi;
            lf.lfHeight = -static_cast<LONG>(::MulDiv(static_cast<int>(font_size + 0.5f),
                                                      static_cast<int>(dpi), 72));
            LOGFONTW cur_lf{};
            const bool font_same = ::ImmGetCompositionFontW(himc, &cur_lf) != FALSE &&
                                   cur_lf.lfHeight == lf.lfHeight &&
                                   std::wcscmp(cur_lf.lfFaceName, lf.lfFaceName) == 0;
            if (!font_same) {
                ::ImmSetCompositionFontW(himc, &lf);
            }
        }
    }
    ::ImmReleaseContext(hwnd, himc);
}

/// 应用可主动提交或取消组字，用于 Esc 取消及控件失焦时的收尾。
void Win32Platform::ime_notify(void* native, bool commit) {
    if (native == nullptr) return;
    HWND hwnd = static_cast<HWND>(native);
    HIMC himc = ::ImmGetContext(hwnd);
    if (himc == nullptr) return;                 // 没装输入法：安全空操作
    ::ImmNotifyIME(himc, NI_COMPOSITIONSTR, commit ? CPS_COMPLETE : CPS_CANCEL, 0);
    ::ImmReleaseContext(hwnd, himc);
}

bool Win32Platform::ime_available(void* native) const {    if (native == nullptr) return false;
    // 检查当前键盘布局是否为输入法。
    return ::ImmIsIME(::GetKeyboardLayout(0)) != FALSE;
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

NativeHandle Win32Platform::window_native_handle(void* native) const {
    if (native == nullptr) return NativeHandle{};
    return NativeHandle{NativeKind::Win32, reinterpret_cast<uintptr_t>(native), 0};
}

void* Win32Platform::create_native_host(void* parent_window, const NativeHostCallbacks& cb,
                                        NativeHandle& out_handle) {
    out_handle = {};
    if (parent_window == nullptr) return nullptr;
    HWND parent = static_cast<HWND>(parent_window);
    if (!::IsWindow(parent)) return nullptr;
    // 确保顶层宿主窗启用 WS_CLIPCHILDREN（防御外部/旧样式改动）
    const LONG_PTR pstyle = ::GetWindowLongPtrW(parent, GWL_STYLE);
    if ((pstyle & WS_CLIPCHILDREN) == 0) {
        ::SetWindowLongPtrW(parent, GWL_STYLE, pstyle | WS_CLIPCHILDREN);
    }
    auto* host = new Win32NativeHost{};
    host->parent_hwnd = parent;
    host->cb = cb;
    host->host_hwnd = ::CreateWindowExW(
        0, kNativeHostClassName, L"",
        WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
        0, 0, 0, 0, parent, nullptr, instance_, nullptr);
    if (host->host_hwnd == nullptr) {
        delete host;
        return nullptr;
    }
    ::SetPropW(host->host_hwnd, kNativeHostProp, host);
    out_handle = NativeHandle{NativeKind::Win32, reinterpret_cast<uintptr_t>(host->host_hwnd), 0};
    return host;
}

void Win32Platform::destroy_native_host(void* raw) {
    auto* host = static_cast<Win32NativeHost*>(raw);
    if (host == nullptr) return;
    if (host->attached_hwnd != nullptr) {
        const bool restore = (host->attach_flags & kNativeAttachRestoreOnDetach) != 0;
        native_host_detach(host, restore);
    }
    if (host->host_hwnd != nullptr && ::IsWindow(host->host_hwnd)) {
        ::RemovePropW(host->host_hwnd, kNativeHostProp);
        ::DestroyWindow(host->host_hwnd);
    }
    delete host;
}

void Win32Platform::sync_native_host(void* raw, const NativeHostSyncState& state) {
    auto* host = static_cast<Win32NativeHost*>(raw);
    if (host == nullptr || host->host_hwnd == nullptr || !::IsWindow(host->host_hwnd)) return;

    if (host->attached_hwnd != nullptr && !::IsWindow(host->attached_hwnd)) {
        host->attached_hwnd = nullptr;
        host->orig_saved = false;
        if (host->cb.on_attached_destroyed != nullptr) {
            host->cb.on_attached_destroyed(host->cb.user);
        }
    }

    const bool bg_changed = host->bg.r != state.background.r || host->bg.g != state.background.g ||
                            host->bg.b != state.background.b || host->bg.a != state.background.a;
    if (bg_changed) {
        host->bg = state.background;
        ::InvalidateRect(host->host_hwnd, nullptr, TRUE);
    }

    const int cx = static_cast<int>(std::lround(state.pixel_clip.x));
    const int cy = static_cast<int>(std::lround(state.pixel_clip.y));
    const int cw = std::max(0, static_cast<int>(std::lround(state.pixel_clip.w)));
    const int ch = std::max(0, static_cast<int>(std::lround(state.pixel_clip.h)));

    bool want_visible = state.visible && cw > 0 && ch > 0;

    // 整理并裁剪遮挡矩形（相对 host_hwnd 自身 [0,0,cw,ch]）
    std::vector<RECT> occ;
    if (want_visible && state.occluders != nullptr && state.occluder_count > 0) {
        occ.reserve(static_cast<size_t>(state.occluder_count));
        for (int32_t i = 0; i < state.occluder_count; ++i) {
            const RectF& r = state.occluders[i];
            const int x0 = std::clamp(static_cast<int>(std::floor(r.x)), 0, cw);
            const int y0 = std::clamp(static_cast<int>(std::floor(r.y)), 0, ch);
            const int x1 = std::clamp(static_cast<int>(std::ceil(r.x + r.w)), 0, cw);
            const int y1 = std::clamp(static_cast<int>(std::ceil(r.y + r.h)), 0, ch);
            if (x1 <= x0 || y1 <= y0) continue;
            if (x0 == 0 && y0 == 0 && x1 == cw && y1 == ch) {
                // 单块完全遮挡 → 直接隐藏宿主（对独立合成器如 WebView2/DX 同样 100% 生效）
                want_visible = false;
                occ.clear();
                break;
            }
            occ.push_back(RECT{x0, y0, x1, y1});
        }
    }

    const bool size_changed = !host->has_synced || host->last_w != cw || host->last_h != ch;
    const bool occ_changed = [&]() {
        if (occ.size() != host->last_occluders.size()) return true;
        for (size_t i = 0; i < occ.size(); ++i) {
            const RECT& a = occ[i];
            const RECT& b = host->last_occluders[i];
            if (a.left != b.left || a.top != b.top || a.right != b.right || a.bottom != b.bottom) {
                return true;
            }
        }
        return false;
    }();

    // 使用 SetWindowRgn 扣除被上层 MDI 窗口或弹层遮挡的区域。
    if (want_visible && (occ_changed || (size_changed && !occ.empty()))) {
        if (occ.empty()) {
            if (host->has_rgn) {
                ::SetWindowRgn(host->host_hwnd, nullptr, TRUE);
                host->has_rgn = false;
            }
        } else {
            HRGN rgn = ::CreateRectRgn(0, 0, cw, ch);
            int region_type = SIMPLEREGION;
            for (const RECT& rc : occ) {
                HRGN cut = ::CreateRectRgn(rc.left, rc.top, rc.right, rc.bottom);
                region_type = ::CombineRgn(rgn, rgn, cut, RGN_DIFF);
                ::DeleteObject(cut);
                if (region_type == NULLREGION) break;
            }
            if (region_type == NULLREGION) {
                // 多块叠加后整体完全遮挡 → 隐藏宿主
                ::DeleteObject(rgn);
                want_visible = false;
                if (host->has_rgn) {
                    ::SetWindowRgn(host->host_hwnd, nullptr, TRUE);
                    host->has_rgn = false;
                }
            } else {
                if (::SetWindowRgn(host->host_hwnd, rgn, TRUE) == 0) {
                    ::DeleteObject(rgn);
                } else {
                    host->has_rgn = true;
                }
            }
        }
        host->last_occluders = std::move(occ);
    } else if (!want_visible && host->has_rgn) {
        ::SetWindowRgn(host->host_hwnd, nullptr, FALSE);
        host->has_rgn = false;
        host->last_occluders.clear();
    }

    HWND desired_after = HWND_TOP;
    if (state.higher_native_host != nullptr) {
        auto* higher = static_cast<Win32NativeHost*>(state.higher_native_host);
        if (higher->host_hwnd != nullptr && ::IsWindow(higher->host_hwnd)) {
            desired_after = higher->host_hwnd;
        }
    }

    const bool pos_changed = !host->has_synced || host->last_x != cx || host->last_y != cy;
    const bool vis_changed = !host->has_synced || host->last_visible != want_visible;
    const bool z_changed = !host->has_synced || host->last_after != desired_after;

    if (pos_changed || size_changed || vis_changed || z_changed) {
        UINT flags = SWP_NOACTIVATE;
        if (!pos_changed) flags |= SWP_NOMOVE;
        if (!size_changed) flags |= SWP_NOSIZE;
        if (!z_changed) flags |= SWP_NOZORDER;
        if (vis_changed) flags |= want_visible ? SWP_SHOWWINDOW : SWP_HIDEWINDOW;
        ::SetWindowPos(host->host_hwnd, desired_after, cx, cy, cw, ch, flags);
        host->last_x = cx;
        host->last_y = cy;
        host->last_w = cw;
        host->last_h = ch;
        host->last_visible = want_visible;
        host->last_after = desired_after;
        host->has_synced = true;
    }

    // 同步已挂载子窗（视口被左/上裁剪时平移子窗坐标，铺满模式同步完整逻辑宽高）
    if (host->attached_hwnd != nullptr && ::IsWindow(host->attached_hwnd)) {
        const int off_x = static_cast<int>(std::lround(state.pixel_rect.x)) - cx;
        const int off_y = static_cast<int>(std::lround(state.pixel_rect.y)) - cy;
        const int full_w = std::max(0, static_cast<int>(std::lround(state.pixel_rect.w)));
        const int full_h = std::max(0, static_cast<int>(std::lround(state.pixel_rect.h)));
        const bool async_flag = host->is_cross_process;
        const UINT base_swp = SWP_NOZORDER | SWP_NOACTIVATE |
                              (async_flag ? SWP_ASYNCWINDOWPOS : 0u);
        if ((host->attach_flags & kNativeAttachFill) != 0) {
            if (off_x != host->last_off_x || off_y != host->last_off_y ||
                full_w != host->last_full_w || full_h != host->last_full_h) {
                ::SetWindowPos(host->attached_hwnd, nullptr, off_x, off_y, full_w, full_h, base_swp);
                host->last_off_x = off_x;
                host->last_off_y = off_y;
                host->last_full_w = full_w;
                host->last_full_h = full_h;
            }
        } else {
            if (off_x != host->last_off_x || off_y != host->last_off_y) {
                ::SetWindowPos(host->attached_hwnd, nullptr,
                               host->free_x + off_x, host->free_y + off_y, 0, 0,
                               base_swp | SWP_NOSIZE);
                host->last_off_x = off_x;
                host->last_off_y = off_y;
            }
        }
    }
}

bool Win32Platform::native_host_attach(void* raw, const NativeHandle& child, uint32_t flags) {
    auto* host = static_cast<Win32NativeHost*>(raw);
    if (host == nullptr || host->host_hwnd == nullptr || !::IsWindow(host->host_hwnd)) return false;
    if (child.kind != NativeKind::Win32 || child.handle == 0) return false;
    HWND target = reinterpret_cast<HWND>(child.handle);
    if (!::IsWindow(target) || target == host->host_hwnd || target == host->parent_hwnd) {
        return false;
    }

    if (host->attached_hwnd != nullptr && host->attached_hwnd != target) {
        const bool restore = (host->attach_flags & kNativeAttachRestoreOnDetach) != 0;
        native_host_detach(host, restore);
    }

    DWORD target_pid = 0;
    ::GetWindowThreadProcessId(target, &target_pid);
    host->is_cross_process = (target_pid != 0 && target_pid != ::GetCurrentProcessId());

    host->orig_parent = ::GetParent(target);
    host->orig_style = ::GetWindowLongPtrW(target, GWL_STYLE);
    host->orig_exstyle = ::GetWindowLongPtrW(target, GWL_EXSTYLE);
    ::GetWindowRect(target, &host->orig_rect);
    host->orig_saved = true;

    LONG_PTR new_style = host->orig_style;
    new_style &= ~static_cast<LONG_PTR>(WS_POPUP);
    if ((flags & kNativeAttachStripFrame) != 0) {
        new_style &= ~static_cast<LONG_PTR>(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX |
                                            WS_MAXIMIZEBOX | WS_SYSMENU | WS_DLGFRAME | WS_BORDER);
    }
    new_style |= static_cast<LONG_PTR>(WS_CHILD | WS_CLIPSIBLINGS);
    ::SetWindowLongPtrW(target, GWL_STYLE, new_style);
    ::SetParent(target, host->host_hwnd);

    host->attached_hwnd = target;
    host->attach_flags = flags;
    host->last_off_x = 0x7fffffff;
    host->last_off_y = 0x7fffffff;
    host->last_full_w = -1;
    host->last_full_h = -1;

    UINT swp = SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_SHOWWINDOW |
               (host->is_cross_process ? SWP_ASYNCWINDOWPOS : 0u);
    if ((flags & kNativeAttachFill) != 0) {
        RECT hrc{};
        ::GetClientRect(host->host_hwnd, &hrc);
        const int w = std::max(0, static_cast<int>(hrc.right - hrc.left));
        const int h = std::max(0, static_cast<int>(hrc.bottom - hrc.top));
        ::SetWindowPos(target, nullptr, 0, 0, w, h, swp);
        host->last_off_x = 0;
        host->last_off_y = 0;
        host->last_full_w = w;
        host->last_full_h = h;
    } else {
        // 自由画布模式：保留子窗原本宽高（如设计器窗体），默认落位 (10, 10) 或保持客户区坐标
        RECT trc{};
        ::GetWindowRect(target, &trc);
        POINT pt{trc.left, trc.top};
        ::ScreenToClient(host->host_hwnd, &pt);
        if (host->orig_parent != host->host_hwnd) {
            pt.x = 10;
            pt.y = 10;
        }
        host->free_x = pt.x;
        host->free_y = pt.y;
        ::SetWindowPos(target, nullptr, host->free_x, host->free_y, 0, 0, swp | SWP_NOSIZE);
        host->last_off_x = 0;
        host->last_off_y = 0;
    }
    return true;
}

void Win32Platform::native_host_detach(void* raw, bool restore_original) {
    auto* host = static_cast<Win32NativeHost*>(raw);
    if (host == nullptr || host->attached_hwnd == nullptr) return;
    HWND target = host->attached_hwnd;
    const uint32_t flags = host->attach_flags;
    const bool cross_proc = host->is_cross_process;
    const bool saved = host->orig_saved;
    const HWND orig_parent = host->orig_parent;
    const LONG_PTR orig_style = host->orig_style;
    const LONG_PTR orig_exstyle = host->orig_exstyle;
    const RECT orig_rect = host->orig_rect;

    host->attached_hwnd = nullptr;
    host->orig_saved = false;

    if (!::IsWindow(target)) return;
    if (restore_original && saved) {
        ::SetParent(target, orig_parent);
        ::SetWindowLongPtrW(target, GWL_STYLE, orig_style);
        ::SetWindowLongPtrW(target, GWL_EXSTYLE, orig_exstyle);
        const UINT swp = SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED |
                         (cross_proc ? SWP_ASYNCWINDOWPOS : 0u);
        ::SetWindowPos(target, nullptr, orig_rect.left, orig_rect.top,
                       orig_rect.right - orig_rect.left, orig_rect.bottom - orig_rect.top, swp);
    } else if ((flags & kNativeAttachDestroyOnClose) != 0) {
        if (cross_proc) {
            ::PostMessageW(target, WM_CLOSE, 0, 0);
        } else {
            ::DestroyWindow(target);
        }
    }
}

NativeHandle Win32Platform::native_host_attached(void* raw) const {
    auto* host = static_cast<const Win32NativeHost*>(raw);
    if (host == nullptr || host->attached_hwnd == nullptr || !::IsWindow(host->attached_hwnd)) {
        return NativeHandle{};
    }
    return NativeHandle{NativeKind::Win32, reinterpret_cast<uintptr_t>(host->attached_hwnd), 0};
}

void Win32Platform::native_host_focus(void* raw) {
    auto* host = static_cast<Win32NativeHost*>(raw);
    if (host == nullptr || host->host_hwnd == nullptr || !::IsWindow(host->host_hwnd)) return;
    HWND target = (host->attached_hwnd != nullptr && ::IsWindow(host->attached_hwnd))
                      ? host->attached_hwnd
                      : host->host_hwnd;
    if (::IsWindowVisible(target)) {
        ::SetFocus(target);
    }
}

void Win32Platform::set_native_message_filter(NativeMessageFilter fn, void* user) {
    msg_filter_ = fn;
    msg_filter_user_ = user;
}

} // namespace

std::unique_ptr<Platform> create_platform() {
    return std::make_unique<Win32Platform>();
}

} // namespace alg
