// Win32 窗口子类过程：将原生窗口消息转换为平台无关的 Event。
#include "backend/win32/win32_platform_internal.h"
#include "core/error.h"

#include <commctrl.h>
#include <imm.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <new>

namespace alg::win32_detail {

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
            case WM_NCHITTEST:
                if (!frameless || chrome_it == g_chrome.end()) break;
                return hit_test_frameless(hwnd, lparam, chrome_it->second, cb);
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
                // `GetKeyState` 在合成 WM_CHAR 下读不到按下的 Ctrl，所以再按 wParam 补判一次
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

            case WM_IME_COMPOSITION:
                handle_ime_composition_message(hwnd, lparam, cb);
                break;                       // 交给 DefSubclassProc（提交那一半要靠它）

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

} // namespace alg::win32_detail
