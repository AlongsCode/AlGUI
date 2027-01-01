#include "x11_clipboard.h"
//  Linux platform: Xlib windows, events, input, clipboard and raster presentation.
//  Native windows are realized on show, so offscreen rendering requires no DISPLAY.
#include "backend/backend.h"
#include "core/error.h"
#include "backend/x11/x11_present.h"
#include "backend/x11/x11_desktop.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xlocale.h>   // XIM 的区域设置
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>

#include <cerrno>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <clocale>     // setlocale 与 LC_ALL
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace alg {
namespace {

/// 从 X11 的 state 掩码提取修饰键，同时适用于鼠标和键盘事件。
void fill_mods(Event& out, unsigned int state) {
    out.shift = (state & ShiftMask) != 0;
    out.ctrl = (state & ControlMask) != 0;
    out.alt = (state & Mod1Mask) != 0;
}


double now_ms() {
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double, std::milli>(clock::now().time_since_epoch()).count();
}

/// 平台层与渲染层共享的窗口句柄（就是给 core 的那个 void* native 所指之物）
struct X11Window {
    desktop::X11Desktop* desktop = nullptr;
    int initial_x = 0, initial_y = 0;
    bool has_initial_position = false;
    Display*          display = nullptr;
    ::Window          id = 0;
    Visual*           visual = nullptr;
    WindowCallbacks*  cb = nullptr;
    X11Clipboard::DropTarget drop;
    std::string       title_utf8;        ///< `create_window` 存的标题（`show_window` 用）
    ::Cursor          x_cursor = 0;      ///< 当前 X 光标（XID，与 alg::Cursor 无关）
    int               width = 800;
    int               height = 600;
    bool              realized = false;
    bool              alive = true;

    // 帧调度（一次一帧：触发后由 core 决定是否续帧）
    bool   frame_pending = false;
    float  frame_delay_ms = 16.0f;
    double frame_at_ms = 0.0;
    double frame_requested_ms = 0.0;     ///< 记录实际帧间隔
    // Expose 累积：X11 一次失效可能拆成多个 Expose，count==0 时才算齐
    RectF  pending_expose{};
    bool   has_expose = false;

    // 无边框窗口（自绘标题栏）
    bool   frameless = false;
    bool   has_drag_band = false;
    RectF  drag_band{};              ///< 客户区坐标
    int    resize_border = 8;
    bool   dragging = false;         ///< 无窗口管理器时的手动拖动（Xvfb 里就靠它）
    int    drag_start_x = 0;         ///< 拖动起点（根窗口坐标）
    int    drag_start_y = 0;
    int    drag_win_x = 0;           ///< 拖动开始时窗口的位置
    int    drag_width = 0, drag_height = 0;
    int    drag_direction = 8;
    int    drag_win_y = 0;

    // X11 不提供独立双击事件。按同一窗口内两次按下的时间和位置判定，保留普通按下事件。
    ::Time last_button1_time = 0;
    int    last_button1_x = 0;
    int    last_button1_y = 0;
    bool   dbl_click_pending = false;   ///< 这一下是"第二下"（ButtonPress 里判定，投递后清）

    // XIM 输入上下文。创建失败时仍可处理普通按键。
    XIC         ic = nullptr;
    /// 组字串的本端镜像（UTF-8）。XIM 的 preedit 回调给的是"增量修改"
    /// （`chg_first`/`chg_length`/`text`），要自己维护一份当前串才能交给内核。
    std::string preedit;
    /// 组字串内的光标（字符数，XIM 的计数单位；交给内核前换算成字节）
    int         preedit_caret = 0;
    /// preedit 回调是不是正处在一段组字里（`done` 之后清零）
    bool        in_preedit = false;
    /// "刚有一段组字结束" —— 下一条未被 XFilterEvent 吃掉的 KeyPress 上，
    /// 提交串要用 `Xutf8LookupString` 取（见 KeyPress 分支的说明）。
    bool        commit_pending = false;
    ::Window    owner = 0;
    bool        modal = false;
};

// 按 keysym 取得 Unicode 码点并编码为 UTF-8，避免将 XLookupString 的区域编码误作 UTF-8。
uint32_t keysym_to_codepoint(KeySym keysym) {
    const uint32_t value = static_cast<uint32_t>(keysym);
    if (value >= 0x20u && value <= 0x7Eu) return value;
    if (value >= 0x01000000u) {
        const uint32_t codepoint = value & 0x1FFFFFu;
        // 代理区与超范围直接拒绝：宁可丢一个字符，也不产出非法 UTF-8 让渲染层去猜
        if (codepoint >= 0xD800u && codepoint <= 0xDFFFu) return 0;
        if (codepoint > 0x10FFFFu) return 0;
        return codepoint;
    }
    return 0;
}

std::string codepoint_to_utf8(uint32_t cp) {
    std::string out;
    if (cp < 0x80u) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800u) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp < 0x10000u) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
    return out;
}

/// 字符输入的暂存区：Event::text_utf8 要活到 on_event 返回，而 X 事件是逐条处理的，
/// 所以放一个线程局部的 string 复用，不为每个字符去分配堆内存。
std::string& text_input_buffer() {
    static thread_local std::string buffer;
    return buffer;
}

// XIM 回调维护未提交文本，将组字串转交焦点控件内联绘制。

/// 字符数 → UTF-8 字节偏移。XIM 的位置一律是字符数，而内核与控件一律按字节算。
size_t utf8_bytes_for_chars(std::string_view s, int chars) {
    if (chars <= 0) return 0;
    size_t i = 0;
    int n = 0;
    while (i < s.size() && n < chars) {
        const unsigned char lead = static_cast<unsigned char>(s[i]);
        size_t len = 1;
        if ((lead & 0xE0u) == 0xC0u) len = 2;
        else if ((lead & 0xF0u) == 0xE0u) len = 3;
        else if ((lead & 0xF8u) == 0xF0u) len = 4;
        i += len;
        ++n;
    }
    return i > s.size() ? s.size() : i;
}

/// 把当前组字状态投给控件。`ime_flags = 0`：没有 SYSTEM_DRAWN，控件要自己画。
void deliver_ime_composition(X11Window& w) {
    if (w.cb == nullptr) return;
    Event ev;
    ev.kind = EventKind::ImeComposition;
    ev.text_utf8 = w.preedit.c_str();       // 文本有效期至当前回调结束。
    ev.caret = static_cast<int32_t>(utf8_bytes_for_chars(w.preedit, w.preedit_caret));
    ev.ime_flags = 0;
    w.cb->on_event(ev);
}

// Xlib calls these directly. Preedit conversion may allocate before delivery.
template<auto handler>
auto xim_callback(XIC ic, XPointer client, XPointer data) noexcept {
    return invoke_callback("XIM.preedit", [&] { return handler(ic, client, data); });
}

/// 返回 -1 表示不限制组字长度。
int xim_preedit_start(XIC /*ic*/, XPointer client, XPointer /*call*/) {
    auto* w = reinterpret_cast<X11Window*>(client);
    if (w == nullptr) return -1;
    w->in_preedit = true;
    w->preedit.clear();
    w->preedit_caret = 0;
    if (w->cb != nullptr) {
        Event ev;
        ev.kind = EventKind::ImeStart;
        w->cb->on_event(ev);      // 内核会借这一条问插入符位置并摆 spot
    }
    return -1;
}

/// 组字结束（提交或取消都走这一条）。提交的那段字符会另外经
/// `Xutf8LookupString` 回来（走 TextInput），所以这里只负责把控件里的组字状态清掉。
void xim_preedit_done(XIC /*ic*/, XPointer client, XPointer /*call*/) {
    auto* w = reinterpret_cast<X11Window*>(client);
    if (w == nullptr) return;
    const bool had = w->in_preedit;
    w->in_preedit = false;
    w->preedit.clear();
    w->preedit_caret = 0;
    if (had) w->commit_pending = true;   // 下一条 KeyPress 上取提交串（见 KeyPress 分支）
    if (w->cb != nullptr) {
        Event ev;
        ev.kind = EventKind::ImeCancel;
        w->cb->on_event(ev);
    }
}

/// 组字串变更：XIM 给的是增量修改（`chg_first`/`chg_length`/`text`），要自己维护一份串。
void xim_preedit_draw(XIC /*ic*/, XPointer client, XPointer call) {
    auto* w = reinterpret_cast<X11Window*>(client);
    auto* data = reinterpret_cast<XIMPreeditDrawCallbackStruct*>(call);
    if (w == nullptr || data == nullptr) return;
    if (data->text != nullptr && !data->text->encoding_is_wchar &&
        data->text->string.multi_byte != nullptr) {
        // 按 encoding_is_wchar 读取 XIMText 的宽字符或多字节成员。
        const char* rep = data->text->string.multi_byte;
        const size_t rep_len = std::strlen(rep);
        // 位置单位是字符数（XIM 的约定），换算成字节偏移
        const size_t first = utf8_bytes_for_chars(w->preedit, data->chg_first);
        const size_t last = utf8_bytes_for_chars(w->preedit, data->chg_first + data->chg_length);
        if (first <= w->preedit.size() && last >= first && last <= w->preedit.size()) {
            w->preedit.replace(first, last - first, rep, rep_len);
        } else {
            w->preedit.assign(rep, rep_len);   // 越界：整串换掉（防御）
        }
    } else if (data->text != nullptr && data->text->encoding_is_wchar) {
        // 宽字符（fontset）路径：这一轮不做（缺口记在 §8.1）
        w->preedit.clear();
    }
    w->preedit_caret = data->caret;
    w->in_preedit = true;
    deliver_ime_composition(*w);
}

/// 组字串内光标移动
void xim_preedit_caret(XIC /*ic*/, XPointer client, XPointer call) {
    auto* w = reinterpret_cast<X11Window*>(client);
    auto* data = reinterpret_cast<XIMPreeditCaretCallbackStruct*>(call);
    if (w == nullptr || data == nullptr) return;
    w->preedit_caret = data->position;
    deliver_ime_composition(*w);
}

class X11Platform final : public Platform {
public:
    bool chinese_ui() const override {
        for (const char* name : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
            const char* locale = std::getenv(name);
            if (locale && *locale) return std::string_view(locale).substr(0, 2) == "zh";
        }
        return false;
    }
    bool init(std::string& err) override;
    void shutdown() override;

    void* create_window(const std::string& title_utf8, int w, int h,
                        const WindowStyle& style, WindowCallbacks& cb, std::string& err) override;
    void destroy_window(void* native) override;
    void show_window(void* native, bool activate) override;
    void invalidate(void* native) override;
    void invalidate_rect(void* native, const RectF& region) override;
    void set_cursor(void* native, int cursor) override;
    SizeF client_size(void* native) override;
    PointF client_origin_on_screen(void* native) override;
    bool move_client_origin(void* native, PointF screen) override;
    void activate_window(void* native) override;
    void raise_window(void* native) override;
    void request_frame(void* native, float delay_ms) override;
    void cancel_frame(void* native) override;
    void set_drag_band(void* native, const RectF& band) override;
    void set_resize_border(void* native, int pixels) override;
    int  window_action(void* native, WindowAction action) override;
    bool is_maximized(void* native) override;
    bool is_topmost(void* native) const override {
        return is_topmost_impl(static_cast<X11Window*>(native));
    }

    bool wake() override;
    int  pump(Dispatcher& dispatcher) override;
    WaitSources wait_sources() const override;
    std::array<pollfd, 5> poll_sources() const;
    bool wait_events(int timeout_ms) override {
        auto fds = poll_sources();
        return ::poll(fds.data(), fds.size(), timeout_ms) >= 0 || errno == EINTR;
    }
    int  run(Dispatcher& dispatcher) override;
    void quit() override;
    uint32_t thread_id() const override;

    Capabilities capabilities() const override;

    NativeHandle window_native_handle(void* native) const override {
        return x11_window_handle(native);
    }

    void ime_set_spot(void* native, float x, float y, float line_h,
                      const char* font_family_utf8, float font_size) override;
    void ime_notify(void* native, bool commit) override;
    bool ime_available(void* native) const override;

    bool clipboard_get_text(std::string& out) override { return clipboard_.get_text(out); }
    bool clipboard_set_text(void*, const std::string& text) override {
        return clipboard_.set_data({{"text/plain", text}});
    }
    bool clipboard_get_data(const std::string& mime, std::string& out) override {
        return clipboard_.get_data(mime, out);
    }
    bool clipboard_set_data(void*, ClipboardData data) override {
        return clipboard_.set_data(std::move(data));
    }
    bool set_drop_files_handler(void* native, FileDropHandler handler) override {
        auto* w = static_cast<X11Window*>(native);
        if (!w || clipboard_.fd() < 0) return false;
        if (w->realized && !clipboard_.set_drop_enabled(w->id, static_cast<bool>(handler))) return false;
        w->drop = {std::move(handler)};
        return true;
    }
private:
    bool realize(X11Window& w, std::string& err);
    void dispatch(XEvent& ev);
    /// 有没有窗口管理器？有就用 _NET_WM_MOVERESIZE 交给它，没有就自己 XMoveWindow
    bool has_window_manager() const;
    /// 给根窗口发一条 _NET_WM_STATE / _NET_WM_MOVERESIZE 请求（WM 负责执行）
    void send_wm_message(X11Window& w, Atom message_type, long a0, long a1, long a2 = 0, long a3 = 1, long a4 = 0) const;
    /// 窗口是否置顶（_NET_WM_STATE_ABOVE）
    bool is_topmost_impl(X11Window* w) const;

    Display* display_ = nullptr;
    int      screen_ = 0;
    Time     last_input_time_ = CurrentTime;
    /// 输入法（XIM）。`XOpenIM` 失败 = 这台机器没有输入法（服务器/Xvfb 就是这种），
    /// 此时一切照旧：事件走 `XLookupString` 那条老路，组字事件一条都不发。
    XIM      im_ = nullptr;
    Atom     wm_delete_ = 0;
    Atom     confirmed_close_ = 0;
    Atom     utf8_string_ = 0;
    X11Clipboard clipboard_;
    desktop::X11Desktop desktop_;
    Atom     net_wm_name_ = 0;
    Atom     net_wm_state_ = 0;
    Atom     net_wm_state_above_ = 0;
    Atom     net_wm_state_max_h_ = 0;
    Atom     net_wm_state_max_v_ = 0;
    Atom     net_wm_moveresize_ = 0;
    Atom     motif_wm_hints_ = 0;
    Atom     supporting_wm_check_ = 0;
    std::array<::Cursor, static_cast<size_t>(Cursor::Count)> cursors_{};
    std::vector<std::unique_ptr<X11Window>> windows_;
    bool     quit_ = false;
    int      wake_fd_ = -1;
};

bool X11Platform::init(std::string& err) {
    wake_fd_ = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (wake_fd_ < 0) {
        err = "eventfd failed";
        return false;
    }
    // 延迟语义：没有 DISPLAY 也能建引擎（无头离屏渲染/自检需要）
    display_ = XOpenDisplay(nullptr);
    desktop_.display = display_;
    if (display_ != nullptr) {
        screen_ = DefaultScreen(display_);
        wm_delete_ = XInternAtom(display_, "WM_DELETE_WINDOW", False);
        confirmed_close_ = XInternAtom(display_, "_ALGUI_CONFIRMED_CLOSE", False);
        utf8_string_ = XInternAtom(display_, "UTF8_STRING", False);
        clipboard_.open(DisplayString(display_));
        net_wm_name_ = XInternAtom(display_, "_NET_WM_NAME", False);
        // 无边框窗口这一套：装饰由窗口管理器去掉，拖动/最大化/置顶都靠 EWMH 消息请它代劳
        net_wm_state_ = XInternAtom(display_, "_NET_WM_STATE", False);
        net_wm_state_above_ = XInternAtom(display_, "_NET_WM_STATE_ABOVE", False);
        net_wm_state_max_h_ = XInternAtom(display_, "_NET_WM_STATE_MAXIMIZED_HORZ", False);
        net_wm_state_max_v_ = XInternAtom(display_, "_NET_WM_STATE_MAXIMIZED_VERT", False);
        net_wm_moveresize_ = XInternAtom(display_, "_NET_WM_MOVERESIZE", False);
        motif_wm_hints_ = XInternAtom(display_, "_MOTIF_WM_HINTS", False);
        supporting_wm_check_ = XInternAtom(display_, "_NET_SUPPORTING_WM_CHECK", False);
        // 与 alg::Cursor 一一对应。X11 核心光标字体用角标表示斜向缩放。
        constexpr unsigned shapes[] = {
            XC_left_ptr, XC_hand2, XC_xterm, XC_sb_v_double_arrow, XC_sb_h_double_arrow,
            XC_fleur, XC_right_ptr, XC_bottom_right_corner, XC_bottom_left_corner, XC_crosshair
        };
        static_assert(std::size(shapes) == static_cast<size_t>(Cursor::Count));
        for (size_t i = 0; i < cursors_.size(); ++i)
            cursors_[i] = XCreateFontCursor(display_, shapes[i]);

        // 打开 XIM 前先初始化区域设置和 XSetLocaleModifiers，保留应用已选定的区域设置。
        XSetLocaleModifiers("");
        const char* loc = std::setlocale(LC_ALL, nullptr);
        if (loc == nullptr || loc[0] == '\0' || std::strcmp(loc, "C") == 0 ||
            std::strcmp(loc, "POSIX") == 0) {
            std::setlocale(LC_ALL, "");
            XSetLocaleModifiers("");     // setlocale 之后要再设一次（XIM 的规矩）
        }
        im_ = XOpenIM(display_, nullptr, nullptr, nullptr);
    } else {
        err = "无 X display（DISPLAY 未设置）：仅离屏渲染可用";
    }
    return true;
}

void X11Platform::shutdown() {
    if (wake_fd_ >= 0) {
        ::close(wake_fd_);
        wake_fd_ = -1;
    }
    // 输入上下文与输入法要在窗口与 display 之前拆（XIC 依赖它们）
    for (auto& w : windows_) {
        if (w->ic != nullptr) {
            XDestroyIC(w->ic);
            w->ic = nullptr;
        }
        w->preedit.clear();
    }
    if (im_ != nullptr) {
        XCloseIM(im_);
        im_ = nullptr;
    }
    windows_.clear();
    clipboard_.close();
    if (display_ != nullptr) {
        XCloseDisplay(display_);
        display_ = nullptr;
    }
    // RandR 注册了 Xlib Display 清理钩子，必须等 XCloseDisplay 返回后才能卸载动态库。
    desktop_.reset();
}

void* X11Platform::create_window(const std::string& title_utf8, int w, int h,
                                 const WindowStyle& style, WindowCallbacks& cb, std::string& err) {
    (void)err;
    auto win = std::make_unique<X11Window>();
    win->desktop = &desktop_;
    win->cb = &cb;
    // 延迟创建 X11 窗口时仍需原始标题。
    win->title_utf8 = title_utf8;
    win->width = w > 0 ? w : 800;
    win->height = h > 0 ? h : 600;
    win->frameless = style.frameless;
    if (auto* owner = static_cast<const X11Window*>(style.owner_native)) {
        win->owner = owner->id;
        win->modal = style.modal;
    }
    X11Window* raw = win.get();
    windows_.push_back(std::move(win));
    return raw;
}

/// 有没有窗口管理器：EWMH 规定 WM 会在根窗口上设 _NET_SUPPORTING_WM_CHECK。
/// 没有 WM（Xvfb 默认就是这样）时，拖动只能自己 XMoveWindow —— 这一条让无头验证也能测拖动。
bool X11Platform::has_window_manager() const {
    if (display_ == nullptr) return false;
    return XGetSelectionOwner(display_, supporting_wm_check_) != None;
}

/// 给根窗口发一条 EWMH 请求（客户消息），由窗口管理器执行
void X11Platform::send_wm_message(X11Window& w, Atom message_type, long a0, long a1, long a2, long a3, long a4) const {
    if (display_ == nullptr || w.id == 0) return;
    XEvent ev{};
    ev.xclient.type = ClientMessage;
    ev.xclient.window = w.id;
    ev.xclient.message_type = message_type;
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = a0;                                    // 动作 / 方向
    ev.xclient.data.l[1] = a1;                                    // 属性 / 保留
    ev.xclient.data.l[2] = a2;
    ev.xclient.data.l[3] = a3;
    ev.xclient.data.l[4] = a4;                                     // source indication: 普通应用
    XSendEvent(display_, DefaultRootWindow(display_), False,
               SubstructureNotifyMask | SubstructureRedirectMask, &ev);
    XFlush(display_);
}

/// 无边框：告诉窗口管理器"不要装饰"。Win32 那边靠 WM_NCCALCSIZE 自己撑满客户区，
/// X11 这边是两件事：去掉装饰（`_MOTIF_WM_HINTS` 的 decorations=0）+ 窗口边框宽度归零。
void apply_frameless_hints(Display* display, ::Window id, Atom motif_hints) {
    if (display == nullptr || id == 0) return;
    struct MotifHints {
        unsigned long flags;
        unsigned long functions;
        unsigned long decorations;
        long          input_mode;
        unsigned long status;
    } hints{};
    hints.flags = 2;          // MWM_HINTS_DECORATIONS
    hints.decorations = 0;    // 无装饰
    XChangeProperty(display, id, motif_hints, motif_hints, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(&hints), 5);
    XSetWindowBorderWidth(display, id, 0);
    XFlush(display);
}

bool X11Platform::realize(X11Window& w, std::string& err) {
    if (display_ == nullptr) {
        err = "无 X display，无法创建可见窗口";
        return false;
    }
    w.display = display_;
    w.visual = DefaultVisual(display_, screen_);
    w.id = XCreateSimpleWindow(display_, RootWindow(display_, screen_), w.initial_x, w.initial_y,
                               static_cast<unsigned>(w.width), static_cast<unsigned>(w.height),
                               0, BlackPixel(display_, screen_), BlackPixel(display_, screen_));
    if (w.id == 0) {
        err = "XCreateSimpleWindow 失败";
        return false;
    }
    if (w.has_initial_position) {
        XSizeHints hints{};
        hints.flags = USPosition;
        hints.x = w.initial_x;
        hints.y = w.initial_y;
        XSetWMNormalHints(display_, w.id, &hints);
    }
    XSelectInput(display_, w.id,
                 ExposureMask | StructureNotifyMask | FocusChangeMask | PropertyChangeMask | ButtonPressMask |
                 ButtonReleaseMask | PointerMotionMask | EnterWindowMask | LeaveWindowMask |
                 KeyPressMask | KeyReleaseMask);
    XSetWMProtocols(display_, w.id, &wm_delete_, 1);
    if (w.owner) {
        XSetTransientForHint(display_, w.id, w.owner);
        if (w.modal) {
            const Atom modal = XInternAtom(display_, "_NET_WM_STATE_MODAL", False);
            XChangeProperty(display_, w.id, net_wm_state_, XA_ATOM, 32, PropModeAppend,
                            reinterpret_cast<const unsigned char*>(&modal), 1);
        }
    }
    if (cursors_[0] != 0) XDefineCursor(display_, w.id, cursors_[0]);
    if (w.frameless) apply_frameless_hints(display_, w.id, motif_wm_hints_);

    // XNClientWindow 依赖实际窗口 ID，故在创建原生窗口后初始化 XIC。
    if (im_ != nullptr) {
        XIMCallback start_cb{reinterpret_cast<XPointer>(&w),
                             reinterpret_cast<XIMProc>(&xim_callback<xim_preedit_start>)};
        XIMCallback done_cb{reinterpret_cast<XPointer>(&w),
                            reinterpret_cast<XIMProc>(&xim_callback<xim_preedit_done>)};
        XIMCallback draw_cb{reinterpret_cast<XPointer>(&w),
                            reinterpret_cast<XIMProc>(&xim_callback<xim_preedit_draw>)};
        XIMCallback caret_cb{reinterpret_cast<XPointer>(&w),
                             reinterpret_cast<XIMProc>(&xim_callback<xim_preedit_caret>)};
        w.ic = XCreateIC(im_, XNInputStyle, XIMPreeditCallbacks | XIMStatusNothing,
                         XNClientWindow, w.id, XNFocusWindow, w.id,
                         XNPreeditStartCallback, &start_cb, XNPreeditDoneCallback, &done_cb,
                         XNPreeditDrawCallback, &draw_cb, XNPreeditCaretCallback, &caret_cb,
                         nullptr);
    }
    if (w.drop.handler) {
        XSync(display_, False);  // advertise via the separate clipboard connection after creation
        clipboard_.set_drop_enabled(w.id, true);
    }
    w.realized = true;
    return true;
}

// 输入法位置与可用性
void X11Platform::ime_set_spot(void* native, float x, float y, float line_h,
                               const char* /*font_family_utf8*/, float /*font_size*/) {    auto* w = static_cast<X11Window*>(native);
    if (w == nullptr || w->ic == nullptr) return;      // 没有输入法：安全空操作
    // 控件自行绘制组字串并使用控件字体，XIM 仅需更新位置。
    XPoint spot{static_cast<short>(x), static_cast<short>(y + line_h)};
    XSetICValues(w->ic, XNSpotLocation, &spot, nullptr);
    XFlush(display_);
}

bool X11Platform::ime_available(void* native) const {
    const auto* w = static_cast<const X11Window*>(native);
    return w != nullptr && w->ic != nullptr;
}

/// 应用侧清除组字缓存，提交文本由 Xutf8LookupString 提供。
void X11Platform::ime_notify(void* native, bool /*commit*/) {
    auto* w = static_cast<X11Window*>(native);
    if (w == nullptr || w->ic == nullptr) return;
    // 清掉本端镜像：下一次 preedit 回调会从零开始重建（等价于"这段不拼了"）
    w->preedit.clear();
    w->preedit_caret = 0;
    w->in_preedit = false;
    w->commit_pending = false;
}

void X11Platform::set_drag_band(void* native, const RectF& band) {    auto* w = static_cast<X11Window*>(native);
    if (w == nullptr) return;
    if (empty(band)) {
        w->has_drag_band = false;
        return;
    }
    w->has_drag_band = true;
    w->drag_band = band;
}

void X11Platform::set_resize_border(void* native, int pixels) {
    auto* w = static_cast<X11Window*>(native);
    if (w == nullptr) return;
    w->resize_border = pixels > 0 ? pixels : 0;
}

/// 窗口动作：有窗口管理器就请它代劳（EWMH），没有就只做"自己能做的"。
/// Xvfb 里没有 WM，所以最小化/最大化/置顶都是空操作 —— 这是环境限制，不是没实现。
int X11Platform::window_action(void* native, WindowAction action) {
    auto* w = static_cast<X11Window*>(native);
    if (w == nullptr || display_ == nullptr || !w->realized) return 0;
    const bool wm = has_window_manager();
    switch (action) {
        case WindowAction::Minimize:
            if (wm) XIconifyWindow(display_, w->id, screen_);
            return 0;
        case WindowAction::ToggleMaximize:
            if (wm) {
                // _NET_WM_STATE 的 data[0] = 0 移除 / 1 添加 / 2 切换；data[1]/[2] 是两个属性
                send_wm_message(*w, net_wm_state_, 2, static_cast<long>(net_wm_state_max_h_),
                                static_cast<long>(net_wm_state_max_v_));
            }
            return is_maximized(native) ? 1 : 0;
        case WindowAction::RequestClose:
            // 已确认的关闭通过自己的消息排队，避免再次向应用询问。
            {
                XEvent ev{};
                ev.xclient.type = ClientMessage;
                ev.xclient.window = w->id;
                ev.xclient.message_type = confirmed_close_;
                ev.xclient.format = 32;
                XSendEvent(display_, w->id, False, NoEventMask, &ev);
                XFlush(display_);
            }
            return 0;
        case WindowAction::ToggleTopmost: {
            const bool on = is_topmost_impl(w);
            if (wm) {
                send_wm_message(*w, net_wm_state_, on ? 0 : 1,
                                static_cast<long>(net_wm_state_above_));
            }
            return on ? 0 : 1;
        }
    }
    return 0;
}

bool X11Platform::is_maximized(void* native) {
    auto* w = static_cast<X11Window*>(native);
    if (w == nullptr || display_ == nullptr || !w->realized) return false;
    Atom type = 0;
    int format = 0;
    unsigned long count = 0, after = 0;
    Atom* states = nullptr;
    bool maximized = false;
    if (XGetWindowProperty(display_, w->id, net_wm_state_, 0, 16, False, XA_ATOM, &type, &format,
                           &count, &after, reinterpret_cast<unsigned char**>(&states)) == Success) {
        for (unsigned long i = 0; i < count; ++i) {
            if (states[i] == net_wm_state_max_v_) maximized = true;
        }
        if (states != nullptr) XFree(states);
    }
    return maximized;
}

/// 窗口当前是否置顶（_NET_WM_STATE_ABOVE）—— 也用来把 ToggleTopmost 的返回值算对
bool X11Platform::is_topmost_impl(X11Window* w) const {
    if (w == nullptr || display_ == nullptr || !w->realized) return false;
    Atom type = 0;
    int format = 0;
    unsigned long count = 0, after = 0;
    Atom* states = nullptr;
    bool above = false;
    if (XGetWindowProperty(display_, w->id, net_wm_state_, 0, 16, False, XA_ATOM, &type, &format,
                           &count, &after, reinterpret_cast<unsigned char**>(&states)) == Success) {
        for (unsigned long i = 0; i < count; ++i) {
            if (states[i] == net_wm_state_above_) above = true;
        }
        if (states != nullptr) XFree(states);
    }
    return above;
}

void X11Platform::destroy_window(void* native) {
    auto* w = static_cast<X11Window*>(native);
    if (w == nullptr) return;
    desktop_.forget(native);
    // XIC 持有指向 X11Window 的 preedit 回调，不能留到 Display 关闭时再释放。
    w->cb = nullptr;
    if (w->ic) {
        XDestroyIC(w->ic);
        w->ic = nullptr;
    }
    if (w->display != nullptr && w->id != 0 && w->realized) {
        XDestroyWindow(w->display, w->id);
        XFlush(w->display);
    }
    w->alive = false;
    if (w->id) for (auto& child : windows_)
        if (child->owner == w->id) child->owner = 0;
    for (auto it = windows_.begin(); it != windows_.end(); ++it) {
        if (it->get() == w) { windows_.erase(it); break; }
    }
}

void X11Platform::show_window(void* native, bool) {
    auto* w = static_cast<X11Window*>(native);
    if (w == nullptr) return;
    if (!w->realized) {
        std::string err;
        if (!realize(*w, err)) return;      // 无 display：静默降级为"逻辑窗口"
    }
    if (utf8_string_ != 0 && net_wm_name_ != 0) {
        // 用窗口自己的标题（`create_window` 存下来的）；空标题才回落 "AlGUI"
        const std::string& shown = w->title_utf8.empty() ? std::string("AlGUI") : w->title_utf8;
        // EWMH 的 _NET_WM_NAME（UTF-8，现代 WM 看这个）
        XChangeProperty(w->display, w->id, net_wm_name_, utf8_string_, 8, PropModeReplace,
                        reinterpret_cast<const unsigned char*>(shown.data()),
                        static_cast<int>(shown.size()));
        // 老式的 WM_NAME（`xwininfo` / `xprop` 默认看这个）也给一份，
        // 免得工具里到处只显示 "AlGUI"（harness 靠它按标题找窗口）
        XStoreName(w->display, w->id, shown.c_str());
    }
    XMapWindow(w->display, w->id);
    XFlush(w->display);
}

void X11Platform::invalidate(void* native) {
    auto* w = static_cast<X11Window*>(native);
    if (w == nullptr || !w->realized) return;
    XClearArea(w->display, w->id, 0, 0, 0, 0, True);   // exposures=True -> Expose -> 重绘
}
void X11Platform::set_cursor(void* native, int cursor) {
    auto* w = static_cast<X11Window*>(native);
    if (w == nullptr || !w->realized || w->display == nullptr) return;
    const auto index = static_cast<size_t>(cursor_or_arrow(cursor));
    if (cursors_[index] == 0) return;
    w->x_cursor = cursors_[index];
    XDefineCursor(w->display, w->id, w->x_cursor);
    XFlush(w->display);
}

SizeF X11Platform::client_size(void* native) {
    auto* w = static_cast<X11Window*>(native);
    if (w == nullptr) return SizeF{};
    return SizeF{static_cast<float>(w->width), static_cast<float>(w->height)};
}

PointF X11Platform::client_origin_on_screen(void* native) {
    auto* w = static_cast<X11Window*>(native);
    if (!w) return {};
    int x = w->initial_x, y = w->initial_y;
    ::Window child{};
    if (w->realized)
        XTranslateCoordinates(w->display, w->id, RootWindow(w->display, screen_), 0, 0, &x, &y, &child);
    return {static_cast<float>(x), static_cast<float>(y)};
}

bool X11Platform::move_client_origin(void* native, PointF screen) {
    auto* w = static_cast<X11Window*>(native);
    if (!w) return false;
    w->initial_x = static_cast<int>(screen.x);
    w->initial_y = static_cast<int>(screen.y);
    w->has_initial_position = true;
    if (w->realized) {
        XMoveWindow(w->display, w->id, w->initial_x, w->initial_y);
        XFlush(w->display);
    }
    return true;
}

void X11Platform::activate_window(void* native) {
    auto* w = static_cast<X11Window*>(native);
    if (!w || !w->realized) return;
    XWindowAttributes root{};
    XGetWindowAttributes(w->display, RootWindow(w->display, screen_), &root);
    if ((root.all_event_masks & SubstructureRedirectMask) != 0) {
        const Atom active = XInternAtom(w->display, "_NET_ACTIVE_WINDOW", False);
        send_wm_message(*w, active, 1, last_input_time_, 0, 0, 0);
    } else {
        XWindowAttributes window{};
        if (!XGetWindowAttributes(w->display, w->id, &window) || window.map_state != IsViewable) return;
        XRaiseWindow(w->display, w->id);
        XSetInputFocus(w->display, w->id, RevertToParent, CurrentTime);
    }
    XFlush(w->display);
}

void X11Platform::raise_window(void* native) {
    auto* w = static_cast<X11Window*>(native);
    if (!w || !w->realized) return;
    XRaiseWindow(w->display, w->id);
    XFlush(w->display);
}

void X11Platform::invalidate_rect(void* native, const RectF& region) {
    auto* w = static_cast<X11Window*>(native);
    if (w == nullptr || !w->realized) return;
    XClearArea(w->display, w->id, static_cast<int>(region.x), static_cast<int>(region.y),
               static_cast<unsigned>(region.w), static_cast<unsigned>(region.h), True);
}

void X11Platform::request_frame(void* native, float delay_ms) {
    auto* w = static_cast<X11Window*>(native);
    if (w == nullptr) return;
    const double now = now_ms();
    const float delay = delay_ms > 0.0f ? delay_ms : 1.0f;
    if (w->frame_pending && w->frame_at_ms <= now + delay) return;
    w->frame_delay_ms = delay;
    w->frame_pending = true;
    w->frame_requested_ms = now;
    w->frame_at_ms = now + delay;
}

void X11Platform::cancel_frame(void* native) {
    auto* w = static_cast<X11Window*>(native);
    if (w == nullptr) return;
    w->frame_pending = false;
}

void X11Platform::dispatch(XEvent& ev) {
    if (desktop_.dispatch(ev)) return;
    if (ev.type == ButtonPress || ev.type == ButtonRelease) last_input_time_ = ev.xbutton.time;
    if (ev.type == KeyPress || ev.type == KeyRelease) last_input_time_ = ev.xkey.time;
    for (auto& up : windows_) {
        X11Window& w = *up;
        if (!w.realized || w.id != ev.xany.window) continue;
        // Some X11 sessions have no window manager to enforce modal hints.
        // Still deliver painting, timers and confirmed programmatic closes.
        if (ev.type == KeyPress || ev.type == KeyRelease || ev.type == ButtonPress ||
            ev.type == ButtonRelease || ev.type == MotionNotify ||
            (ev.type == ClientMessage && ev.xclient.message_type != confirmed_close_ &&
             static_cast<Atom>(ev.xclient.data.l[0]) == wm_delete_)) {
            for (const auto& child : windows_)
                if (child->realized && child->modal && child->owner == w.id) return;
        }

        Event out;
        // 每次派发都同步 Shift、Ctrl 和 Alt，避免事件沿用过期的修饰键状态。
        fill_mods(out, ev.xkey.state);
        switch (ev.type) {
            case Expose: {
                const RectF r{static_cast<float>(ev.xexpose.x), static_cast<float>(ev.xexpose.y),
                              static_cast<float>(ev.xexpose.width),
                              static_cast<float>(ev.xexpose.height)};
                if (ev.xexpose.count != 0) {
                    w.pending_expose = unite(w.pending_expose, r);   // 还有后续，先累积
                    w.has_expose = true;
                    return;
                }
                const RectF area = w.has_expose ? unite(w.pending_expose, r) : r;
                w.pending_expose = RectF{};
                w.has_expose = false;
                out.kind = EventKind::Paint;
                out.x = area.x;
                out.y = area.y;
                out.width = static_cast<int>(area.w);
                out.height = static_cast<int>(area.h);
                break;
            }
            case ConfigureNotify:
                if (ev.xconfigure.width == w.width && ev.xconfigure.height == w.height) return;
                w.width = ev.xconfigure.width;
                w.height = ev.xconfigure.height;
                out.kind = EventKind::Resize;
                out.width = w.width;
                out.height = w.height;
                break;
            case MotionNotify:
                if (w.dragging) {
                    // 手动拖动（没有窗口管理器时）：窗口位置 = 起点 + 指针位移
                    const int dx = ev.xmotion.x_root - w.drag_start_x;
                    const int dy = ev.xmotion.y_root - w.drag_start_y;
                    const int dir = w.drag_direction;
                    const bool left = dir == 0 || dir == 6 || dir == 7;
                    const bool top = dir <= 2;
                    const bool right = dir >= 2 && dir <= 4;
                    const bool bottom = dir >= 4 && dir <= 6;
                    const int width = std::max(100, w.drag_width + (left ? -dx : right ? dx : 0));
                    const int height = std::max(60, w.drag_height + (top ? -dy : bottom ? dy : 0));
                    const int x = w.drag_win_x + (dir == 8 ? dx : left ? w.drag_width - width : 0);
                    const int y = w.drag_win_y + (dir == 8 ? dy : top ? w.drag_height - height : 0);
                    XMoveResizeWindow(display_, w.id, x, y,
                                      static_cast<unsigned>(width), static_cast<unsigned>(height));
                    XFlush(display_);
                    return;
                }
                out.kind = EventKind::PointerMove;
                out.x = static_cast<float>(ev.xmotion.x);
                out.y = static_cast<float>(ev.xmotion.y);
                fill_mods(out, ev.xmotion.state);
                break;
            case LeaveNotify:
                out.kind = EventKind::PointerLeave;
                break;
            case EnterNotify:
                out.kind = EventKind::PointerMove;
                out.x = static_cast<float>(ev.xcrossing.x);
                out.y = static_cast<float>(ev.xcrossing.y);
                fill_mods(out, ev.xcrossing.state);
                break;
            case ButtonPress: {
                if (ev.xbutton.button == 8) {
                    out.kind = EventKind::NavigateBack;
                    out.x = static_cast<float>(ev.xbutton.x);
                    out.y = static_cast<float>(ev.xbutton.y);
                    break;
                }
                // 4/5 号按钮为纵向滚轮，6/7 号按钮为横向滚轮：
                // X11 把滚轮当按钮发，所以必须在"只认 Button1"那道判断之前处理，
                // 并同步填充 Shift/Ctrl/Alt（Mod1Mask）修饰键，确保 Shift 横滚与 Alt 5× 快滚一致生效。
                if (ev.xbutton.button == 4 || ev.xbutton.button == 5 ||
                    ev.xbutton.button == 6 || ev.xbutton.button == 7) {
                    out.kind = EventKind::Wheel;
                    out.x = static_cast<float>(ev.xbutton.x);
                    out.y = static_cast<float>(ev.xbutton.y);
                    fill_mods(out, ev.xbutton.state);
                    if (ev.xbutton.button == 6 || ev.xbutton.button == 7) {
                        out.shift = true;
                        out.delta = (ev.xbutton.button == 6) ? 1.0f : -1.0f;
                    } else {
                        out.delta = (ev.xbutton.button == 4) ? 1.0f : -1.0f;   // 正 = 向上/向前
                    }
                    break;
                }
                if (ev.xbutton.button == Button3) {          // 右键 → 单独的事件种类
                    out.kind = EventKind::PointerDownRight;
                    out.x = static_cast<float>(ev.xbutton.x);
                    out.y = static_cast<float>(ev.xbutton.y);
                    break;
                }
                if (ev.xbutton.button != Button1) return;
                // 无边框窗口的拖拽带：有 WM 就发 _NET_WM_MOVERESIZE 请它拖（平稳、带吸附），
                // 没有 WM（Xvfb）就自己记下起点，靠 MotionNotify 手动 XMoveWindow。
                const int x = ev.xbutton.x, y = ev.xbutton.y;
                int direction = -1;
                if (w.frameless && w.resize_border > 0 && !is_maximized(&w)) {
                    const int border = w.resize_border;
                    const bool left = x < border, right = x >= w.width - border;
                    const bool top = y < border, bottom = y >= w.height - border;
                    if (top) direction = left ? 0 : right ? 2 : 1;
                    else if (bottom) direction = left ? 6 : right ? 4 : 5;
                    else if (left || right) direction = left ? 7 : 3;
                }
                if (direction < 0 && w.frameless && w.has_drag_band &&
                    contains(w.drag_band, static_cast<float>(x), static_cast<float>(y)) &&
                    (w.cb == nullptr || w.cb->caption_drag_at(static_cast<float>(x), static_cast<float>(y))))
                    direction = 8;
                if (direction >= 0) {
                    if (has_window_manager()) {
                        XUngrabPointer(display_, CurrentTime);
                        send_wm_message(w, net_wm_moveresize_, ev.xbutton.x_root, ev.xbutton.y_root,
                                        direction, Button1, 1);
                    } else {
                        w.dragging = true;
                        w.drag_direction = direction;
                        w.drag_width = w.width;
                        w.drag_height = w.height;
                        w.drag_start_x = ev.xbutton.x_root;
                        w.drag_start_y = ev.xbutton.y_root;
                        ::Window child = None;
                        int wx = 0, wy = 0;
                        XTranslateCoordinates(display_, w.id, DefaultRootWindow(display_),
                                              0, 0, &wx, &wy, &child);
                        w.drag_win_x = wx;
                        w.drag_win_y = wy;
                    }
                    return;                    // 拖动不传给 core（否则会点到底下的按钮）
                }
                out.kind = EventKind::PointerDown;
                out.x = static_cast<float>(ev.xbutton.x);
                out.y = static_cast<float>(ev.xbutton.y);
                fill_mods(out, ev.xbutton.state);
                // 双击判定（见 X11Window 里那段注释）：间隔够短 + 位移够小 = 这是第二下。
                // 门限用 400ms（与 Windows 默认 500ms 同量级，X11 侧没有系统值可问）。
                {
                    const bool near_same = std::abs(ev.xbutton.x - w.last_button1_x) <= 4 &&
                                           std::abs(ev.xbutton.y - w.last_button1_y) <= 4;
                    const bool quick = w.last_button1_time != 0 &&
                                       ev.xbutton.time > w.last_button1_time &&
                                       (ev.xbutton.time - w.last_button1_time) <= 400;
                    if (near_same && quick) w.dbl_click_pending = true;
                    w.last_button1_time = ev.xbutton.time;
                    w.last_button1_x = ev.xbutton.x;
                    w.last_button1_y = ev.xbutton.y;
                }
                break;
            }
            case ButtonRelease:
                // 右键松开也要收：否则 core 的 pressed_ 一直挂着（左键那条同理）
                if (ev.xbutton.button != Button1 && ev.xbutton.button != Button3) return;
                if (w.dragging) {
                    w.dragging = false;
                    return;
                }
                out.kind = EventKind::PointerUp;
                out.x = static_cast<float>(ev.xbutton.x);
                out.y = static_cast<float>(ev.xbutton.y);
                fill_mods(out, ev.xbutton.state);
                break;
            case KeyPress: {
                // XLookupString 一次给出"归一化键"和"字符"，并且已经算进 Shift/CapsLock
                // （XLookupKeysym(ev,0) 给的是无修饰的键，Shift+2 会变成 '2' 而不是 '@'）。
                char buffer[32] = {};
                KeySym keysym = NoSymbol;
                // preedit 结束后的提交需要 Xutf8LookupString 才能取得输入法产生的文本。
                if (w.ic != nullptr && w.commit_pending) {
                    Status status = XLookupNone;
                    int n = Xutf8LookupString(w.ic, &ev.xkey, buffer, sizeof(buffer), &keysym,
                                              &status);
                    std::string& text = text_input_buffer();
                    if (status == XBufferOverflow && n > 0) {
                        text.resize(static_cast<size_t>(n));
                        n = Xutf8LookupString(w.ic, &ev.xkey, text.data(), n, &keysym, &status);
                    } else if (n > 0 && (status == XLookupChars || status == XLookupBoth)) {
                        text.assign(buffer, static_cast<size_t>(n));
                    }
                    w.commit_pending = false;
                    if (n > 0 && (status == XLookupChars || status == XLookupBoth)) {
                        text.resize(static_cast<size_t>(n));
                        out.kind = EventKind::TextInput;
                        out.text_utf8 = text.c_str();
                        break;               // 这一条按键已经被输入法用掉了
                    }
                }
                XLookupString(&ev.xkey, buffer, sizeof(buffer) - 1, &keysym, nullptr);
                // 回退处理：XKB 没起来时 XLookupString 可能给不出 keysym，那就退到"按 Shift 选层级"
                if (keysym == NoSymbol) {
                    keysym = XLookupKeysym(&ev.xkey, (ev.xkey.state & ShiftMask) ? 1 : 0);
                }

                const bool ctrl = (ev.xkey.state & ControlMask) != 0;
                const bool alt = (ev.xkey.state & Mod1Mask) != 0;

                Key key = Key::Unknown;
                switch (keysym) {
                    case XK_Tab:      key = Key::Tab; break;
                    case XK_space:    key = Key::Space; break;
                    case XK_Return:
                    case XK_KP_Enter: key = Key::Enter; break;
                    case XK_Escape:   key = Key::Escape; break;
                    case XK_Left:     key = Key::Left; break;
                    case XK_Right:    key = Key::Right; break;
                    case XK_Up:       key = Key::Up; break;
                    case XK_Down:     key = Key::Down; break;
                    case XK_BackSpace: key = Key::Backspace; break;
                    case XK_Delete:
                    case XK_KP_Delete: key = Key::Delete; break;
                    case XK_Home:
                    case XK_KP_Home:  key = Key::Home; break;
                    case XK_End:
                    case XK_KP_End:   key = Key::End; break;
                    // X11 翻页键为 Prior 和 Next。
                    case XK_Prior:
                    case XK_KP_Prior: key = Key::PageUp; break;
                    case XK_Next:
                    case XK_KP_Next:  key = Key::PageDown; break;
                    // 热键控件也接收单独按下的修饰键。
                    case XK_Shift_L:
                    case XK_Shift_R:   key = Key::Shift; break;
                    case XK_Control_L:
                    case XK_Control_R: key = Key::Control; break;
                    case XK_Alt_L:
                    case XK_Alt_R:     key = Key::Menu; break;
                    default: break;
                }

                const uint32_t codepoint = keysym_to_codepoint(keysym);

                // 无对应语义键的字母、数字和功能键仍通过 keysym 派发。
                if (key != Key::Unknown || keysym != 0) {
                    // 键事件立刻投递（下面还要可能再投一条字符事件，而 out 只有一份）
                    Event key_ev;
                    key_ev.kind = EventKind::KeyDown;
                    key_ev.key = key;
                    key_ev.shift = out.shift;
                    key_ev.ctrl = ctrl;
                    key_ev.alt = alt;
                    // X11 的原生码为 keysym，与 Win32 虚拟键码的编号不同。
                    key_ev.key_code = static_cast<int32_t>(keysym);
                    if (w.cb != nullptr) w.cb->on_event(key_ev);

                    // 空格既触发按键事件，也可输入字符。
                    if (codepoint == 0) return;
                }
                if (ctrl || alt) {
                    // Ctrl 加字母在不同键盘映射下可能返回控制码或可打印字符。
                    // 保留已有控制码，将可打印的 A 至 Z 映射至 0x01 至 0x1A。
                    const uint32_t upper = (codepoint >= 'a' && codepoint <= 'z')
                                               ? codepoint - 'a' + 'A'
                                               : codepoint;
                    const bool ctrl_letter =
                        ctrl && !alt && ((upper >= 'A' && upper <= 'Z') ||
                                         (codepoint >= 0x01 && codepoint <= 0x1A));
                    if (std::getenv("ALGUI_XKB_DEBUG") != nullptr) {
                        std::fprintf(stderr, "[xk] keysym=0x%lx cp=0x%x ctrl=%d letter=%d\n",
                                     static_cast<unsigned long>(keysym), codepoint, ctrl ? 1 : 0,
                                     ctrl_letter ? 1 : 0);
                    }
                    if (ctrl_letter) {
                        // 控制字符在 UTF-8 里就是单字节（0x00..0x1F 与 ASCII 同码），
                        // 所以直接构造，不走 `codepoint_to_utf8`（它会把这些码位当控制字符丢掉）。
                        const uint32_t code =
                            (upper >= 'A' && upper <= 'Z') ? (upper - 'A' + 1) : codepoint;
                        text_input_buffer().assign(
                            1, static_cast<char>(static_cast<unsigned char>(code)));
                        out.kind = EventKind::TextInput;
                        out.text_utf8 = text_input_buffer().c_str();
                        break;
                    }
                    // 其余带修饰键的组合不是文本，别把 'a' 插进编辑框
                    return;
                }

                if (codepoint == 0) return;
                std::string& text = text_input_buffer();
                text = codepoint_to_utf8(codepoint);
                if (text.empty()) return;
                out.kind = EventKind::TextInput;
                out.text_utf8 = text.c_str();
                break;
            }
            case FocusIn:
                out.kind = EventKind::FocusGained;
                if (w.ic != nullptr) XSetICFocus(w.ic);      // 输入法要知道焦点在谁身上
                break;
            case FocusOut:
                out.kind = EventKind::FocusLost;
                if (w.ic != nullptr) XUnsetICFocus(w.ic);
                break;
            case PropertyNotify:
                if (ev.xproperty.atom != net_wm_state_) return;
                out.kind = EventKind::WindowStateChanged;
                break;
            case ClientMessage:
                if (ev.xclient.format == 32 && clipboard_.drop_event(w.id, w.drop,
                        ev.xclient.message_type, ev.xclient.data.l)) return;
                if (ev.xclient.message_type != confirmed_close_) {
                    if (static_cast<Atom>(ev.xclient.data.l[0]) != wm_delete_) return;
                    if (w.cb && !w.cb->accept_close_request()) return;
                }
                out.kind = EventKind::Close;
                break;
            case DestroyNotify:
                w.realized = false;
                return;
            default:
                return;
        }

        const bool double_click = w.dbl_click_pending && out.kind == EventKind::PointerDown;
        w.dbl_click_pending = false;
        const ::Window event_window = w.id;
        if (w.cb != nullptr) w.cb->on_event(out);
        // 双击事件紧随第二次按下事件。
        if (double_click) {
            for (auto& candidate : windows_) {
                if (candidate->id != event_window || candidate->cb == nullptr) continue;
                Event dbl = out;
                dbl.kind = EventKind::PointerDoubleClick;
                candidate->cb->on_event(dbl);
                break;
            }
        }
        return;
    }
}

bool X11Platform::wake() {
    int result;
    do { result = eventfd_write(wake_fd_, 1); } while (result < 0 && errno == EINTR);
    return result == 0 || errno == EAGAIN;
}

std::array<pollfd, 5> X11Platform::poll_sources() const {
    return {{{wake_fd_, POLLIN, 0}, {display_ ? ConnectionNumber(display_) : -1, POLLIN, 0},
             {clipboard_.fd(), POLLIN, 0}, desktop_.system_events(), desktop_.user_events()}};
}

WaitSources X11Platform::wait_sources() const {
    WaitSources result;
    for (const auto& fd : poll_sources()) {
        if (fd.fd >= 0)
            result.entries[result.count++] = {static_cast<uintptr_t>(fd.fd), static_cast<uint32_t>(fd.events)};
    }
    return result;
}

int X11Platform::pump(Dispatcher& dispatcher) {
    // The eventfd is non-blocking. Clear it before checking the task queue,
    // even if the host called pump without first polling the descriptors.
    eventfd_t count;
    while (eventfd_read(wake_fd_, &count) < 0 && errno == EINTR) {}
    if (!display_) return dispatcher.dispatch();

    for (int i = 0; i < 64 && dispatcher.attached() && XPending(display_) > 0; ++i) {
        XEvent ev{};
        XNextEvent(display_, &ev);
        if (im_ != nullptr && XFilterEvent(&ev, None) == True) continue;
        dispatch(ev);
    }
    if (!dispatcher.attached()) return -1;
    clipboard_.pump();
    desktop_.pump();
    if (!dispatcher.attached()) return -1;

    const double now = now_ms();
    for (auto& w : windows_) {
        if (!w->realized || !w->frame_pending || now < w->frame_at_ms) continue;
        w->frame_pending = false;
        Event ev;
        ev.kind = EventKind::Timer;
        const double measured = now - w->frame_requested_ms;
        ev.delta = (measured > 0.0 && measured < 200.0) ? static_cast<float>(measured)
                                                        : w->frame_delay_ms;
        if (w->cb != nullptr) w->cb->on_event(ev);
        // A callback can invalidate the window list. Other due frames
        // force a zero timeout and are delivered on the next turn.
        break;
    }
    double wait_ms = dispatcher.dispatch();
    if (!dispatcher.attached()) return -1;
    if (XPending(display_) > 0) return 0;
    for (const auto& w : windows_) {
        if (!w->realized || !w->frame_pending) continue;
        const double left = std::max(0.0, w->frame_at_ms - now_ms());
        if (wait_ms < 0.0 || left < wait_ms) wait_ms = left;
    }
    const int clip_wait = clipboard_.next_timeout_ms();
    if (clip_wait >= 0 && (wait_ms < 0 || wait_ms > clip_wait)) wait_ms = clip_wait;
    return static_cast<int>(std::ceil(std::min(wait_ms, 2147483647.0)));
}

int X11Platform::run(Dispatcher& dispatcher) {
    if (!display_) return 0;
    while (!quit_) {
        const int timeout = pump(dispatcher);
        if (quit_) break;
        if (!wait_events(timeout)) return -1;
    }
    return 0;
}

void X11Platform::quit() {
    quit_ = true;
    // 消息循环在处理完当前批次或 select 返回后检查退出标志。
    if (display_ != nullptr) XSync(display_, False);
}

uint32_t X11Platform::thread_id() const {
    return static_cast<uint32_t>(::syscall(SYS_gettid));
}

Capabilities X11Platform::capabilities() const {
    // Xlib + 软件光栅；没有 SetTimer 那种系统定时器，靠 select 超时驱动
    return Capabilities{"xlib", /*gpu*/ false, /*color_emoji*/ false,
                        /*frame_scheduling*/ true, /*dpi_awareness*/ false};
}

// Scale each byte channel to the corresponding TrueColor pixel field.
unsigned long x11_color_channel(uint8_t channel, unsigned long mask) {
    if (mask == 0) return 0;
    const unsigned long low_bit = mask & (0UL - mask);
    const unsigned long channel_max = mask / low_bit;
    return ((static_cast<uint64_t>(channel) * channel_max + 127) / 255) * low_bit;
}

} // namespace

#if ALGUI_DESKTOP_SERVICES
desktop::X11Desktop& desktop::desktop_for(void* native) {
    return *static_cast<X11Window*>(native)->desktop;
}

bool desktop::get_bounds(void* native, Rect& rect) {
    auto& w = *static_cast<X11Window*>(native);
    if (!w.desktop->display) return false;
    rect = {w.initial_x, w.initial_y, w.width, w.height};
    if (!w.realized) return true;
    ::Window child{};
    XWindowAttributes attr{};
    if (!XGetWindowAttributes(w.display, w.id, &attr)) return false;
    rect.w = attr.width;
    rect.h = attr.height;
    return XTranslateCoordinates(w.display, w.id, attr.root, 0, 0, &rect.x, &rect.y, &child);
}

bool desktop::set_bounds(void* native, Rect rect) {
    auto& w = *static_cast<X11Window*>(native);
    if (w.realized) {
        XMoveResizeWindow(w.display, w.id, rect.x, rect.y, rect.w, rect.h);
        XFlush(w.display);
    } else {
        w.initial_x = rect.x;
        w.initial_y = rect.y;
        w.has_initial_position = true;
        w.width = rect.w;
        w.height = rect.h;
        // ConfigureNotify 会用 w.width / w.height 过滤重复消息，需在首次 show 前同步布局。
        alg::Event resize{};
        resize.kind = EventKind::Resize;
        resize.width = rect.w;
        resize.height = rect.h;
        w.cb->on_event(resize);
    }
    return true;
}

void desktop::present_icon(Display* display, ::Window id, const uint8_t* bgra, int width, int height) {
    X11Window icon{};
    icon.display = display;
    icon.visual = DefaultVisual(display, DefaultScreen(display));
    icon.id = id;
    icon.realized = true;
    icon.width = width;
    icon.height = height;
    present_x11_bgra(&icon, bgra, width, height, width * 4, {0, 0, float(width), float(height)});
}
#endif

NativeHandle x11_window_handle(void* native_window) {
    const auto* w = static_cast<const X11Window*>(native_window);
    if (!w || !w->realized || !w->display || !w->id) return {};
    return {NativeKind::X11, static_cast<uintptr_t>(w->id), reinterpret_cast<uintptr_t>(w->display)};
}

void present_x11_bgra(void* native_window, const void* pixels, int width, int height,
                      size_t row_bytes, const RectF& region) {
    const auto* w = static_cast<const X11Window*>(native_window);
    if (w == nullptr || !w->realized || !w->alive || pixels == nullptr ||
        width <= 0 || height <= 0 || row_bytes < static_cast<size_t>(width) * 4 ||
        region.w <= 0.0f || region.h <= 0.0f) return;

    const float limit_x = static_cast<float>(std::clamp(w->width, 0, width));
    const float limit_y = static_cast<float>(std::clamp(w->height, 0, height));
    const int left = static_cast<int>(std::floor(std::clamp(region.x, 0.0f, limit_x)));
    const int top = static_cast<int>(std::floor(std::clamp(region.y, 0.0f, limit_y)));
    const int right = static_cast<int>(std::ceil(std::clamp(region.x + region.w, 0.0f, limit_x)));
    const int bottom = static_cast<int>(std::ceil(std::clamp(region.y + region.h, 0.0f, limit_y)));
    if (right <= left || bottom <= top) return;

    Display* display = w->display;
    const int screen = DefaultScreen(display);
    const auto depth = static_cast<unsigned>(DefaultDepth(display, screen));
    const GC gc = DefaultGC(display, screen);
    const auto area_w = static_cast<unsigned>(right - left);
    const auto area_h = static_cast<unsigned>(bottom - top);
    const auto* bgra = static_cast<const uint8_t*>(pixels);

    // Standard 24-bit TrueColor windows use 32 bits per pixel. Borrow Skia's
    // buffer for this synchronous upload, then detach it before XDestroyImage.
    if (row_bytes <= static_cast<size_t>(std::numeric_limits<int>::max()) &&
        w->visual->red_mask == 0x00ff0000 && w->visual->green_mask == 0x0000ff00 &&
        w->visual->blue_mask == 0x000000ff && depth == 24) {
        XImage* image = XCreateImage(display, w->visual, depth, ZPixmap, 0, nullptr,
                                     static_cast<unsigned>(width), static_cast<unsigned>(height),
                                     32, static_cast<int>(row_bytes));
        if (image != nullptr) {
            const bool compatible = image->bits_per_pixel == 32 && image->byte_order == LSBFirst;
            if (compatible) {
                image->data = reinterpret_cast<char*>(const_cast<uint8_t*>(bgra));
                XPutImage(display, w->id, gc, image, left, top, left, top, area_w, area_h);
                image->data = nullptr;
            }
            XDestroyImage(image);
            if (compatible) {
                XFlush(display);
                return;
            }
        }
    }

    // Other TrueColor formats, such as RGB565 or big-endian X11, need channel packing.
    if (w->visual->c_class != TrueColor && w->visual->c_class != DirectColor) return;
    XImage* image = XCreateImage(display, w->visual, depth, ZPixmap, 0, nullptr,
                                 area_w, area_h, BitmapPad(display), 0);
    if (image == nullptr) return;
    image->data = static_cast<char*>(std::calloc(area_h, static_cast<size_t>(image->bytes_per_line)));
    if (image->data != nullptr) {
        for (int y = top; y < bottom; ++y) {
            const auto* pixel = bgra + static_cast<size_t>(y) * row_bytes + static_cast<size_t>(left) * 4;
            for (int x = left; x < right; ++x, pixel += 4) {
                const unsigned long color = x11_color_channel(pixel[2], image->red_mask) |
                                            x11_color_channel(pixel[1], image->green_mask) |
                                            x11_color_channel(pixel[0], image->blue_mask);
                XPutPixel(image, x - left, y - top, color);
            }
        }
        XPutImage(display, w->id, gc, image, 0, 0, left, top, area_w, area_h);
        XFlush(display);
    }
    XDestroyImage(image);
}

std::unique_ptr<Platform> create_platform() {
    return std::make_unique<X11Platform>();
}

} // namespace alg
