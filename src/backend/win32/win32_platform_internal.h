// Internal declarations shared by the Win32 platform translation units.
#pragma once

#include "backend/backend.h"

#include <windows.h>
#include "backend/win32/win32_transfer.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

namespace alg::win32_detail {

inline constexpr wchar_t kWindowClassName[] = L"AlGUI.Window.v1";
inline constexpr wchar_t kNativeHostClassName[] = L"AlGUI.NativeHost.v1";
inline constexpr wchar_t kNativeHostProp[] = L"AlGUI.NativeHostPtr";
inline constexpr wchar_t kCursorProp[] = L"AlGUI.WantCursor";
inline constexpr UINT_PTR kFrameTimerId = 1;
/// 帧到期后投给自己的消息（定时器回调在另一个线程，不能直接跑 UI 逻辑）
inline constexpr UINT kFrameMessage = WM_APP + 0x51;
inline constexpr UINT kConfirmedCloseMessage = WM_APP + 0x52;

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

extern std::unordered_map<HWND, std::unique_ptr<FrameState>> g_frames;
extern std::unordered_map<HWND, ChromeState> g_chrome;
extern HWND g_releasing_capture;

void fill_mods(Event& ev);
void post(WindowCallbacks* cb, const Event& ev);
std::string narrow_utf16(std::wstring_view utf16);
std::wstring widen_utf8(std::string_view utf8);
float hwnd_dpi_scale(HWND hwnd);
float system_dpi_scale();
void set_dwm_attribute(HWND hwnd, DWORD attribute, DWORD value);
void adjust_maximized_rect(HWND hwnd, MINMAXINFO* info);
void release_modal_owner(HWND hwnd);
void CALLBACK frame_timer_callback(PVOID param, BOOLEAN fired);
bool take_frame_dt(HWND hwnd, bool from_wm_timer, WPARAM wparam, float& out_dt);
void drop_frame_timer(HWND hwnd, FrameState& state);

Key map_vk(WPARAM vk);
std::string char_message_to_utf8(wchar_t unit);
bool char_message_has_ctrl(WPARAM unit);
HCURSOR load_cursor(int cursor);
bool post_pointer(HWND hwnd, UINT msg, WPARAM wp, WindowCallbacks& cb);
LRESULT hit_test_frameless(HWND hwnd, LPARAM lparam, const ChromeState& chrome,
                           WindowCallbacks* cb);
void handle_ime_composition_message(HWND hwnd, LPARAM lparam, WindowCallbacks* cb);

LRESULT CALLBACK NativeHostWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
LRESULT CALLBACK WindowSubclassProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam,
                                    UINT_PTR subclass_id, DWORD_PTR ref_data);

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
                          color ? RGB(color->r, color->g, color->b) : 0xFFFFFFFFu);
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

} // namespace alg::win32_detail
