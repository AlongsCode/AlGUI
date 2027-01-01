// Win32 剪贴板与原生子窗宿主容器。
#include "backend/win32/win32_platform_internal.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace alg::win32_detail {
namespace {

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

/// 剪贴板由进程独占。短暂重试后返回失败，避免 UI 线程长时间等待。
bool open_clipboard_retry(HWND owner = nullptr) {
    for (int i = 0; i < 25; ++i) {
        if (::OpenClipboard(owner)) return true;
        ::Sleep(5);
    }
    return false;
}

} // namespace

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

// 剪贴板使用 CF_UNICODETEXT，读写时在 LF 和 CRLF 间转换。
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

} // namespace alg::win32_detail
