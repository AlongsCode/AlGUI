#include "core/window.h"

#include "core/error.h"
#include "core/widget.h"

#include <cstdio>
#include <vector>

namespace alg {
namespace {
int32_t unambiguous_key_to_vk(Key key) noexcept {
    switch (key) {
        case Key::Backspace: return 0x08;
        case Key::Tab:       return 0x09;
        case Key::Enter:     return 0x0D;
        case Key::Escape:    return 0x1B;
        case Key::Space:     return 0x20;
        default:             return 0;
    }
}
} // namespace

int32_t Window::normalize_raw_key_code(int32_t raw_key_code) noexcept {
    int32_t kc = raw_key_code;
#ifndef _WIN32
    // X11 KeySym: 仅在非 Win32 上把小写字母 'a'..'z' (0x61..0x7A) 折为 'A'..'Z'；
    // Win32 上 0x70..0x7B 是 VK_F1..VK_F12（与 'p'..'z' 重叠），绝不可折叠。
    if (kc >= 'a' && kc <= 'z') return kc - 'a' + 'A';
#endif
    if (kc >= 0xFFBE && kc <= 0xFFC9) return 0x70 + (kc - 0xFFBE); // X11 XK_F1..XK_F12 -> 0x70..0x7B
    if (kc >= 0xFFCA && kc <= 0xFFD5) return 0x7C + (kc - 0xFFCA); // X11 XK_F13..XK_F24 -> 0x7C..0x87
    if (kc == 0xFF63 || kc == 0xFF9E) return 0x2D;                 // X11 XK_Insert/XK_KP_Insert -> 0x2D
    if (kc == 0xBF || kc == 0x1F) return '/';                      // VK_OEM_2 / Ctrl+/ -> '/'
    return kc;
}

int32_t Window::normalize_entry_key_code(int32_t key_code) noexcept {
    // 快捷键表项的 key_code 已经是跨平台规范码（'A'..'Z'、'0'..'9'、0x70..0x87 F1..F24 等）。
    // 严禁对表项做 'a'..'z' 折叠（否则 Linux 下 0x70..0x7A 的 F1..F11 会被误转成 'P'..'Z'），
    // 只做无歧义的 X11 功能键 / Insert / 斜杠规范化。
    if (key_code >= 0xFFBE && key_code <= 0xFFC9) return 0x70 + (key_code - 0xFFBE);
    if (key_code >= 0xFFCA && key_code <= 0xFFD5) return 0x7C + (key_code - 0xFFCA);
    if (key_code == 0xFF63 || key_code == 0xFF9E) return 0x2D;
    if (key_code == 0xBF || key_code == 0x1F) return '/';
    return key_code;
}

std::string Window::format_accel_hint(const AccelEntry& entry) {
    const char* key_name = nullptr;
    char dyn_buf[24] = {};

    switch (entry.key) {
        case Key::Tab:       key_name = "Tab"; break;
        case Key::Space:     key_name = "Space"; break;
        case Key::Enter:     key_name = "Enter"; break;
        case Key::Escape:    key_name = "Esc"; break;
        case Key::Left:      key_name = "Left"; break;
        case Key::Right:     key_name = "Right"; break;
        case Key::Up:        key_name = "Up"; break;
        case Key::Down:      key_name = "Down"; break;
        case Key::Backspace: key_name = "Backspace"; break;
        case Key::Delete:    key_name = "Delete"; break;
        case Key::Home:      key_name = "Home"; break;
        case Key::End:       key_name = "End"; break;
        case Key::PageUp:    key_name = "PageUp"; break;
        case Key::PageDown:  key_name = "PageDown"; break;
        case Key::Shift:     key_name = "Shift"; break;
        case Key::Control:   key_name = "Ctrl"; break;
        case Key::Menu:      key_name = "Alt"; break;
        case Key::Unknown:
        default:
            break;
    }

    if (key_name == nullptr && entry.key_code != 0) {
        const int32_t kc = normalize_entry_key_code(entry.key_code);
        if ((kc >= 'A' && kc <= 'Z') || (kc >= '0' && kc <= '9')) {
            dyn_buf[0] = static_cast<char>(kc);
            dyn_buf[1] = '\0';
            key_name = dyn_buf;
        } else if (kc >= 0x70 && kc <= 0x87) {
            std::snprintf(dyn_buf, sizeof(dyn_buf), "F%d", kc - 0x70 + 1);
            key_name = dyn_buf;
        } else if (kc >= 0x60 && kc <= 0x69) {
            std::snprintf(dyn_buf, sizeof(dyn_buf), "NumPad%d", kc - 0x60);
            key_name = dyn_buf;
        } else {
            switch (kc) {
                case 0x08: key_name = "Backspace"; break;
                case 0x09: key_name = "Tab"; break;
                case 0x0D: key_name = "Enter"; break;
                case 0x10: key_name = "Shift"; break;
                case 0x11: key_name = "Ctrl"; break;
                case 0x12: key_name = "Alt"; break;
                case 0x13: key_name = "Pause"; break;
                case 0x14: key_name = "CapsLock"; break;
                case 0x1B: key_name = "Esc"; break;
                case 0x20: key_name = "Space"; break;
                case 0x21: key_name = "PageUp"; break;
                case 0x22: key_name = "PageDown"; break;
                case 0x23: key_name = "End"; break;
                case 0x24: key_name = "Home"; break;
                case 0x25: key_name = "Left"; break;
                case 0x26: key_name = "Up"; break;
                case 0x27: key_name = "Right"; break;
                case 0x28: key_name = "Down"; break;
                case 0x2C: key_name = "PrintScreen"; break;
                case 0x2D: key_name = "Insert"; break;
                case 0x2E: key_name = "Delete"; break;
                case '/':  key_name = "/"; break;
                case 0x6A: key_name = "NumPad*"; break;
                case 0x6B: key_name = "NumPad+"; break;
                case 0x6D: key_name = "NumPad-"; break;
                case 0x6E: key_name = "NumPad."; break;
                case 0x6F: key_name = "NumPad/"; break;
                case 0xBA: case ';': key_name = ";"; break;
                case 0xBB: case '=': key_name = "="; break;
                case 0xBC:           key_name = ","; break;
                case 0xBD:           key_name = "-"; break;
                case 0xBE:           key_name = "."; break;
                case 0xC0:           key_name = "`"; break;
                case 0xDB:           key_name = "["; break;
                case 0xDC:           key_name = "\\"; break;
                case 0xDD:           key_name = "]"; break;
                case 0xDE:           key_name = "'"; break;
                default:
                    if (kc >= 0x21 && kc <= 0x7E) {
                        dyn_buf[0] = static_cast<char>(kc);
                        dyn_buf[1] = '\0';
                        key_name = dyn_buf;
                    } else {
                        std::snprintf(dyn_buf, sizeof(dyn_buf), "0x%02X",
                                      static_cast<unsigned>(kc));
                        key_name = dyn_buf;
                    }
                    break;
            }
        }
    }

    if (key_name == nullptr || key_name[0] == '\0') return {};

    std::string out;
    if ((entry.flags & kAccelCtrl) != 0)  out += "Ctrl+";
    if ((entry.flags & kAccelShift) != 0) out += "Shift+";
    if ((entry.flags & kAccelAlt) != 0)   out += "Alt+";
    out += key_name;
    return out;
}

void Window::set_accelerators(const AccelEntry* entries, size_t count) {
    accelerators_.clear();
    if (entries == nullptr || count == 0) return;
    accelerators_.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        AccelEntry e = entries[i];
        e.key_code = normalize_entry_key_code(e.key_code);
        if (e.key == Key::Unknown && e.key_code == 0) continue;
        accelerators_.push_back(e);
    }
}

void Window::clear_accelerators() {
    accelerators_.clear();
}

bool Window::try_dispatch_accelerators(Key key, int32_t norm_key_code, bool shift, bool ctrl,
                                       bool alt, bool fallback_pass) {
    if (destroyed_ || !command_hook_ || accelerators_.empty()) return false;

    const int32_t fallback_vk = (norm_key_code == 0) ? unambiguous_key_to_vk(key) : 0;

    uint32_t stack_cmds[8];
    size_t stack_count = 0;
    std::vector<uint32_t> overflow_cmds;

    for (const AccelEntry& e : accelerators_) {
        const bool is_fallback = (e.flags & kAccelFallback) != 0;
        if (is_fallback != fallback_pass) continue;

        const bool want_shift = (e.flags & kAccelShift) != 0;
        const bool want_ctrl  = (e.flags & kAccelCtrl) != 0;
        const bool want_alt   = (e.flags & kAccelAlt) != 0;
        if (shift != want_shift || ctrl != want_ctrl || alt != want_alt) continue;

        bool matched = false;
        if (e.key != Key::Unknown) {
            matched = (key == e.key);
            if (!matched && norm_key_code != 0) {
                if (e.key_code != 0) {
                    matched = (norm_key_code == e.key_code);
                } else {
                    const int32_t evk = unambiguous_key_to_vk(e.key);
                    if (evk != 0) matched = (norm_key_code == evk);
                }
            }
        } else if (e.key_code != 0) {
            if (norm_key_code != 0) {
                matched = (norm_key_code == e.key_code);
            } else if (fallback_vk != 0) {
                matched = (fallback_vk == e.key_code);
            }
        }
        if (!matched) continue;

        if (stack_count < 8 && overflow_cmds.empty()) {
            stack_cmds[stack_count++] = e.command_id;
        } else {
            if (overflow_cmds.empty()) {
                overflow_cmds.assign(stack_cmds, stack_cmds + stack_count);
            }
            overflow_cmds.push_back(e.command_id);
        }
    }

    const uint32_t* cmds = overflow_cmds.empty() ? stack_cmds : overflow_cmds.data();
    const size_t n = overflow_cmds.empty() ? stack_count : overflow_cmds.size();
    for (size_t i = 0; i < n; ++i) {
        if (destroyed_ || !command_hook_) return false;
        const auto hook = command_hook_;
        if (hook(cmds[i])) return true;
    }
    return false;
}

void Window::arm_accel_text_suppress(Key key, int32_t norm_key_code, bool shift, bool ctrl,
                                     bool alt) noexcept {
    suppress_accel_text_ = {};
    const bool is_space = (key == Key::Space || norm_key_code == 0x20);
    const bool is_letter = (norm_key_code >= 'A' && norm_key_code <= 'Z');
    const bool is_digit = (norm_key_code >= '0' && norm_key_code <= '9');
    const bool is_slash = (norm_key_code == '/');
    const bool is_oem =
        (norm_key_code >= 0xBA && norm_key_code <= 0xC0) ||
        (norm_key_code >= 0xDB && norm_key_code <= 0xDE);
    const bool is_f_or_nav =
        (key != Key::Unknown && key != Key::Space) ||
        (norm_key_code >= 0x70 && norm_key_code <= 0x87) ||
        (norm_key_code == 0x2D && !ctrl && !alt);
    const bool is_ascii_punct =
        !is_f_or_nav && !is_letter && !is_digit && !is_space && !is_slash &&
        norm_key_code >= 0x21 && norm_key_code <= 0x7E;

    if (!is_space && !is_letter && !is_digit && !is_slash && !is_oem && !is_ascii_punct) {
        return;
    }
    suppress_accel_text_.active = true;
    suppress_accel_text_.key = key;
    suppress_accel_text_.norm_key_code = norm_key_code;
    suppress_accel_text_.shift = shift;
    suppress_accel_text_.ctrl = ctrl;
    suppress_accel_text_.alt = alt;
}

bool Window::matches_suppressed_accel_text(const AccelTextSuppress& sup,
                                           const char* text_utf8) noexcept {
    if (!sup.active || text_utf8 == nullptr || text_utf8[0] == '\0' || text_utf8[1] != '\0') {
        return false;
    }
    const unsigned char ch = static_cast<unsigned char>(text_utf8[0]);
    if (sup.key == Key::Space || sup.norm_key_code == 0x20) {
        return ch == ' ';
    }
    const int32_t kc = sup.norm_key_code;
    if (kc >= 'A' && kc <= 'Z') {
        if (ch == static_cast<unsigned char>(kc)) return true;
        if (ch == static_cast<unsigned char>(kc - 'A' + 'a')) return true;
        if (sup.ctrl && ch == static_cast<unsigned char>(kc - 'A' + 1)) return true;
        return false;
    }
    if (kc >= '0' && kc <= '9') {
        if (ch == static_cast<unsigned char>(kc)) return true;
        if (sup.shift) {
            static constexpr char kShiftedDigits[10] = {
                ')', '!', '@', '#', '$', '%', '^', '&', '*', '('
            };
            if (ch == static_cast<unsigned char>(kShiftedDigits[kc - '0'])) return true;
        }
        if (sup.ctrl && ch >= 0x01u && ch <= 0x1Fu) return true;
        return false;
    }
    if (kc == '/') {
        return ch == '/' || ch == '?' || (sup.ctrl && ch == 0x1Fu);
    }
    switch (kc) {
        case 0xBA: return ch == ';' || ch == ':';
        case 0xBB: return ch == '=' || ch == '+';
        case 0xBC: return ch == ',' || ch == '<';
        case 0xBD: return ch == '-' || ch == '_' || (sup.ctrl && ch == 0x1Fu);
        case 0xBE: return ch == '.' || ch == '>';
        case 0xC0: return ch == '`' || ch == '~';
        case 0xDB: return ch == '[' || ch == '{' || (sup.ctrl && ch == 0x1Bu);
        case 0xDC: return ch == '\\' || ch == '|' || (sup.ctrl && ch == 0x1Cu);
        case 0xDD: return ch == ']' || ch == '}' || (sup.ctrl && ch == 0x1Du);
        case 0xDE: return ch == '\'' || ch == '"';
        default: break;
    }
    if (kc >= 0x21 && kc <= 0x7E) {
        if (ch == static_cast<unsigned char>(kc)) return true;
        if (sup.ctrl && kc == '-' && (ch == '_' || ch == 0x1Fu)) return true;
        if (sup.ctrl && ch >= 0x01u && ch <= 0x1Fu) return true;
    }
    return false;
}

bool Window::handle_back(Widget* target) {
    // The deepest host under the pointer or keyboard focus owns this request.
    // Without a target follow the unique visible branch. At a fork let the
    // common host decide, never pick one sibling by paint order.
    Widget* found = nullptr;
    for (auto* w = target; w; w = w->parent()) {
        if (!w->visible() || !w->enabled() || w->destroy_pending()) {
            found = nullptr;
            break;
        }
        if (!found && w->back_handler()) found = w;
    }
    const auto unique = [](auto&& visit, Widget* w, Widget*& candidate) -> bool {
        if (!w || !w->visible() || !w->enabled() || w->destroy_pending()) return true;
        Widget* child = nullptr;
        for (const auto& c : w->children()) {
            if (!visit(visit, c.get(), child)) {
                if (!w->back_handler()) return false;
                child = nullptr;
                break;
            }
        }
        if (child || w->back_handler()) {
            if (candidate) return false;
            candidate = child ? child : w;
        }
        return true;
    };
    if (!found && (!unique(unique, body_, found) || !found)) return false;
    invoke_callback("navigate_back", [found] { found->back_handler()(found->handle()); });
    return true;
}

void Window::handle_key_down(Key key, bool shift, bool ctrl, int32_t key_code) {
    const bool alt = mod_alt_;
    // 1) 清除上一击残留的快捷键 follow-up TextInput 抑制态
    suppress_accel_text_ = {};

    const int32_t norm_kc = normalize_raw_key_code(key_code);

    // 组字期间跳过快捷键，其他时候优先于焦点控件的 KeyDown 处理。
    if (!ime_composing_ &&
        try_dispatch_accelerators(key, norm_kc, shift, ctrl, alt, /*fallback_pass=*/false)) {
        if (!destroyed_) {
            arm_accel_text_suppress(key, norm_kc, shift, ctrl, alt);
        }
        return;
    }
    if (destroyed_) return;

    // 3) 应用级按键钩子（沿焦点控件父链）+ 焦点控件自身 KeyDown
    Widget* active_focus = (focus_ != nullptr && focus_->visible() && focus_->enabled() &&
                            !focus_->destroy_pending())
                               ? focus_
                               : nullptr;
    for (Widget* w = (active_focus != nullptr ? active_focus : body_); w != nullptr; w = w->parent()) {
        const Widget::KeyHandler& hook = w->key_hook();
        if (!hook) continue;
        if (hook(*w, key, shift, ctrl, alt)) return;
        if (destroyed_) return;
    }
    active_focus = (focus_ != nullptr && focus_->visible() && focus_->enabled() &&
                    !focus_->destroy_pending())
                       ? focus_
                       : nullptr;
    // Editors consume bare arrow keys. Give the host the chord after application hooks.
    if (!ime_composing_ && alt && !ctrl && !shift && key == Key::Left && handle_back(active_focus)) return;
    if (active_focus != nullptr) {
        WidgetEventInfo info;
        info.kind = WidgetEventKind::KeyDown;
        info.key = key;
        info.key_code = key_code;
        info.shift = shift;
        info.ctrl = ctrl;
        info.alt = alt;
        if (active_focus->on_widget_event(info)) return;
    }
    if (destroyed_) return;

    // 4) ALG_ACCEL_FALLBACK 后置快捷键派发（焦点控件未消费时才触发，让弹层/IntelliSense/EditBox 优先）
    if (!ime_composing_ &&
        try_dispatch_accelerators(key, norm_kc, shift, ctrl, alt, /*fallback_pass=*/true)) {
        if (!destroyed_) {
            arm_accel_text_suppress(key, norm_kc, shift, ctrl, alt);
        }
        return;
    }
    if (destroyed_) return;

    // 5) 窗口默认键盘行为（Tab / Space / Enter / Escape）
    switch (key) {
        case Key::Tab:
            focus_step(shift);
            break;
        case Key::Space:
        case Key::Enter:
            if (focus_ != nullptr && focus_->visible() && focus_->enabled() &&
                !focus_->destroy_pending()) {
                Widget* const target = focus_;
                target->set_pressed(true);        // 视觉上模拟一次按下
                target->activate();
                target->set_pressed(false);
                invalidate();
            }
            break;
        case Key::Escape:
            set_focus(nullptr);
            break;
        default:
            break;
    }
}

} // namespace alg
