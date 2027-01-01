// Win32 输入、光标、命中测试与输入法支持。
#include "backend/win32/win32_platform_internal.h"

#include <imm.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cwchar>

namespace alg::win32_detail {
namespace {

/// WM_CHAR 传递 UTF-16 码元，补充平面字符需要合并连续的高、低代理项。
thread_local wchar_t g_pending_high_surrogate = 0;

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

} // namespace

/// 把 Shift/Ctrl/Alt 的当前状态填进事件。
/// 鼠标也要它们（多选、框选、编辑器都依赖），所以统一放在一处，避免每个分支重复调用 GetKeyState。
void fill_mods(Event& ev) {
    ev.shift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
    ev.ctrl = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
    ev.alt = (::GetKeyState(VK_MENU) & 0x8000) != 0;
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

LRESULT hit_test_frameless(HWND hwnd, LPARAM lparam, const ChromeState& chrome,
                           WindowCallbacks* cb) {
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

void handle_ime_composition_message(HWND hwnd, LPARAM lparam, WindowCallbacks* cb) {
    // 此处只读取未提交的组字串，交给控件内联绘制。
    // 已提交的 GCS_RESULTSTR 由默认窗口过程转换为 WM_IME_CHAR 和 WM_CHAR，
    // 再次读取并插入结果串会导致字符重复。
    Event ev;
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

bool Win32Platform::ime_available(void* native) const {
    if (native == nullptr) return false;
    // 检查当前键盘布局是否为输入法。
    return ::ImmIsIME(::GetKeyboardLayout(0)) != FALSE;
}

} // namespace alg::win32_detail
