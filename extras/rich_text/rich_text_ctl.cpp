// 富文本框控件的内置类注册、公共 C ABI 接口与富文本剪贴板。
#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "../shared/abi_size.h"
#include "rich_rtf.h"
#include "rich_text_ctl.h"
#include "rich_text_ctl_internal.h"
#ifdef _WIN32
#include "rich_win32.h"
#endif

#include <algorithm>
#include <cstring>
#include <string>
#include <string_view>

using namespace algui::rich_text;

namespace {

/// 对选区应用格式，返回是否有改动。
bool rich_apply_patch(alg_widget widget, RichTextState* state, const alg_rich_format_patch& p) {
    const int32_t a = rich_has_sel(state) ? rich_sel_min(state) : state->caret;
    const int32_t b = rich_has_sel(state) ? rich_sel_max(state) : state->caret;
    return algui_rich_text_range_set_format(widget, a, b, &p, nullptr, nullptr) == 1;
}

thread_local RichDoc rich_clipboard;
#ifdef _WIN32
thread_local uint32_t rich_clipboard_sequence = 0;
thread_local bool rich_clipboard_published = false;
#endif

void rich_copy_fragment(const RichTextState* state, int32_t from, int32_t to, RichDoc& fragment) {
    const RichUndoEntry selection = rich_capture_edit(state, RichEditKind::Text, from, to);
    fragment.assign(selection.text, true);
    for (const auto& image : selection.images) {
        fragment.set_inline_image(image.start - from, image.image);
    }
    for (const auto& span : selection.char_formats) {
        fragment.set_format_bytes(span.start - from, span.end - from,
                                  rich_patch_from_format(span.format));
    }
    for (const auto& span : selection.para_formats) {
        const int32_t at = std::max(0, span.start - from);
        if (at >= fragment.size()) break;
        RichParaFormatPatch patch;
        patch.has_align = patch.has_indent_left = patch.has_indent_right = true;
        patch.align = span.format.align;
        patch.indent_left = span.format.indent_left;
        patch.indent_right = span.format.indent_right;
        fragment.set_para_format(at, at, patch);
    }
}

} // namespace

const char* algui_rich_text_class_name() {
    static_assert(sizeof(ALGUI_CLASS_RICH_TEXT) == sizeof("algui.rich_text"),
                  "公共宏 ALGUI_CLASS_RICH_TEXT 的值变了 —— 内核的 kind 标签映射要跟着改");
    return ALGUI_CLASS_RICH_TEXT;
}

int32_t algui_rich_text_register_builtin(alg_engine engine) {
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = ALGUI_CLASS_RICH_TEXT;
    cls.user_data_size = static_cast<uint32_t>(sizeof(RichTextState));
    cls.flags = ALG_WCF_INTERACTIVE | ALG_WCF_FOCUSABLE;
    cls.cursor = ALG_CURSOR_TEXT;
    cls.proc = &rich_text_proc;
    cls.user = nullptr;
    return alg_widget_class_register(engine, &cls) ? 1 : 0;
}

// 文本

void ALG_CALL algui_rich_text_set_text(alg_widget widget, const char* text_utf8) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return;
    rich_reset_document(state, text_utf8 != nullptr ? text_utf8 : "", true);
    rich_publish(widget, state);
}

void ALG_CALL algui_rich_text_sync(alg_widget widget) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return;
    if (rich_settle(widget, state)) alg_widget_invalidate(widget);
}

const char* ALG_CALL algui_rich_text_get_text(alg_widget widget) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return "";
    rich_settle(widget, state);
    return state->doc.text().c_str();
}

int32_t ALG_CALL algui_rich_text_length(alg_widget widget) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return 0;
    rich_settle(widget, state);
    return state->doc.size();
}

uint32_t ALG_CALL algui_rich_text_revision(alg_widget widget) {
    RichTextState* state = rich_state(widget);
    return state == nullptr ? 0u : state->doc.revision;
}

int32_t ALG_CALL algui_rich_text_capacity(void) { return kRichTextCap; }

int32_t ALG_CALL algui_rich_text_serialize(alg_widget widget, char* buf, int32_t cap) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) {
        if (buf != nullptr && cap > 0) buf[0] = '\0';
        return 0;
    }
    rich_settle(widget, state);
    return state->doc.serialize(buf, cap);
}

int32_t ALG_CALL algui_rich_text_deserialize(alg_widget widget, const char* buf, int32_t len) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr || buf == nullptr || len < 0) return 0;
    const std::string text(buf, static_cast<size_t>(len));
    algui_rich_text_set_text(widget, text.c_str());
    return 1;
}

// 选择与光标

int32_t ALG_CALL algui_rich_text_caret(alg_widget widget) {
    RichTextState* state = rich_state(widget);
    return state == nullptr ? 0 : state->caret;
}

void ALG_CALL algui_rich_text_set_caret(alg_widget widget, int32_t pos) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return;
    rich_settle(widget, state);
    rich_set_selection(state, pos, pos);
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_rich_text_selection(alg_widget widget, int32_t* out_anchor,
                                        int32_t* out_caret) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) {
        if (out_anchor != nullptr) *out_anchor = 0;
        if (out_caret != nullptr) *out_caret = 0;
        return;
    }
    if (out_anchor != nullptr) *out_anchor = state->anchor;
    if (out_caret != nullptr) *out_caret = state->caret;
}

void ALG_CALL algui_rich_text_set_selection(alg_widget widget, int32_t cp_min, int32_t cp_most) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return;
    rich_settle(widget, state);
    rich_set_selection(state, cp_min, cp_most);
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_rich_text_caret_rect(alg_widget widget, alg_rect* out) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr || out == nullptr) return 0;
    rich_settle(widget, state);
    const auto inner = rich_inner_rect(widget);
    rich_sync_viewport(widget, state, inner);
    if (!state->layout.valid()) return 0;
    *out = rich_caret_geometry(state, inner);
    return 1;
}

int32_t ALG_CALL algui_rich_text_range_get_text(alg_widget widget, int32_t from, int32_t to,
                                                char* buf, int32_t cap) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) {
        if (buf != nullptr && cap > 0) buf[0] = '\0';
        return 0;
    }
    rich_settle(widget, state);
    int32_t a = 0, b = 0;
    rich_range(state, from, to, &a, &b);
    const int32_t len = b - a;
    // buf == nullptr 或缓冲区容量不足时只返回所需字节数，避免写入不完整的 UTF-8 字符。
    if (buf == nullptr || cap <= len) return len;
    if (len > 0) std::memcpy(buf, state->doc.text().data() + a, static_cast<size_t>(len));
    buf[len] = '\0';
    return len;
}

int32_t ALG_CALL algui_rich_text_range_get_format(alg_widget widget, int32_t from, int32_t to,
                                                  alg_rich_format* out) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr || !algui::abi::output_fits(out)) return 0;
    rich_settle(widget, state);
    int32_t a = 0, b = 0;
    rich_range(state, from, to, &a, &b);
    const RichFormat& f = a == b ? rich_insertion_format(state, a) : state->doc.format_at(a);
    out->struct_size = sizeof(alg_rich_format);
    out->font_size = (f.font_size == static_cast<float>(algrich::kFormatInherit)) ? 0.0f
                                                                                  : f.font_size;
    out->bold = f.bold;
    out->italic = f.italic;
    out->underline = f.underline;
    out->strike = f.strike;
    out->fg = f.fg;
    return 1;
}

int32_t ALG_CALL algui_rich_text_range_set_format(alg_widget widget, int32_t from, int32_t to,
                                                  const alg_rich_format_patch* fmt,
                                                  int32_t* out_from, int32_t* out_to) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr || fmt == nullptr) return 0;
    rich_settle(widget, state);
    if (state->readonly) return 0;
    int32_t a = 0, b = 0;
    rich_range(state, from, to, &a, &b);
    if (out_from != nullptr) *out_from = a;
    if (out_to != nullptr) *out_to = b;

    RichFormatPatch p;
    // has_X 写入属性值，remove_X 恢复控件默认值。两者都要传递。
    if (fmt->has_bold) {
        p.has_bold = true;
        // 正值表示开启，零和负值表示继承。
        p.bold = (fmt->bold > 0) ? 1 : algrich::kFormatInherit;
    }
    if (fmt->has_italic) {
        p.has_italic = true;
        p.italic = (fmt->italic > 0) ? 1 : algrich::kFormatInherit;
    }
    if (fmt->has_underline) {
        p.has_underline = true;
        p.underline = (fmt->underline > 0) ? 1 : algrich::kFormatInherit;
    }
    if (fmt->has_strike) {
        p.has_strike = true;
        p.strike = (fmt->strike > 0) ? 1 : algrich::kFormatInherit;
    }
    if (fmt->has_font_size) {
        p.has_font_size = true;
        // 字号为零表示继承控件的默认字号。
        p.font_size = (fmt->font_size > 0.0f) ? fmt->font_size
                                              : static_cast<float>(algrich::kFormatInherit);
    }
    if (fmt->has_fg) {
        p.has_fg = true;
        p.fg = fmt->fg;   // a == 0 表示继承，原样透传
    }
    if (fmt->remove_bold) p.remove_bold = true;
    if (fmt->remove_italic) p.remove_italic = true;
    if (fmt->remove_underline) p.remove_underline = true;
    if (fmt->remove_strike) p.remove_strike = true;
    if (fmt->remove_font_size) p.remove_font_size = true;
    if (fmt->remove_fg) p.remove_fg = true;
    if (p.empty()) return 0;
    return rich_format_range(widget, state, a, b, p) ? 1 : 0;
}

int32_t ALG_CALL algui_rich_text_range_get_para_format(alg_widget widget, int32_t from,
                                                       alg_rich_para_format* out) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr || !algui::abi::output_fits(out)) return 0;
    rich_settle(widget, state);
    const int32_t pos = rich_clamp(state, from);
    const algrich::RichParaFormat& pf = state->doc.para_format_at(pos);
    out->struct_size = sizeof(alg_rich_para_format);
    out->align = static_cast<alg_rich_align>(static_cast<int32_t>(pf.align));
    out->indent_left = pf.indent_left;
    out->indent_right = pf.indent_right;
    return 1;
}

int32_t ALG_CALL algui_rich_text_range_set_align(alg_widget widget, int32_t from, int32_t to,
                                                 int32_t align) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr || state->readonly) return 0;
    if (align < 0 || align > 3) return 0;
    rich_settle(widget, state);
    int32_t a = 0, b = 0;
    rich_range(state, from, to, &a, &b);
    RichParaFormatPatch p;
    p.has_align = true;
    p.align = static_cast<algrich::RichAlign>(align);
    RichUndoEntry entry = rich_capture_edit(state, RichEditKind::ParagraphFormat, a, b);
    if (!state->doc.set_para_format(a, b, p)) return 0;
    rich_record_edit(state, std::move(entry));
    rich_publish(widget, state);
    alg_widget_invalidate(widget);
    return 1;
}

void ALG_CALL algui_rich_text_set_bold(alg_widget widget, int32_t on) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return;
    alg_rich_format_patch p{};
    p.has_bold = 1;
    p.bold = on ? 1 : 0;
    rich_apply_patch(widget, state, p);
}

void ALG_CALL algui_rich_text_set_italic(alg_widget widget, int32_t on) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return;
    alg_rich_format_patch p{};
    p.has_italic = 1;
    p.italic = on ? 1 : 0;
    rich_apply_patch(widget, state, p);
}

void ALG_CALL algui_rich_text_set_underline(alg_widget widget, int32_t on) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return;
    alg_rich_format_patch p{};
    p.has_underline = 1;
    p.underline = on ? 1 : 0;
    rich_apply_patch(widget, state, p);
}

void ALG_CALL algui_rich_text_set_strike(alg_widget widget, int32_t on) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return;
    alg_rich_format_patch p{};
    p.has_strike = 1;
    p.strike = on ? 1 : 0;
    rich_apply_patch(widget, state, p);
}

void ALG_CALL algui_rich_text_set_font_size(alg_widget widget, float px) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr || px <= 0.0f) return;
    alg_rich_format_patch p{};
    p.has_font_size = 1;
    p.font_size = px;
    rich_apply_patch(widget, state, p);
}

void ALG_CALL algui_rich_text_set_color(alg_widget widget, alg_color color) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return;
    alg_rich_format_patch p{};
    p.has_fg = 1;
    p.fg = color;
    rich_apply_patch(widget, state, p);
}

void ALG_CALL algui_rich_text_clear_format(alg_widget widget) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr || state->readonly || !rich_has_sel(state)) return;
    alg_rich_format_patch p{};
    // 清除显式格式，使选区继承默认值。
    p.remove_bold = p.remove_italic = p.remove_underline = p.remove_strike = 1;
    p.remove_font_size = 1;
    p.remove_fg = 1;
    rich_apply_patch(widget, state, p);
}

void ALG_CALL algui_rich_text_set_align(alg_widget widget, int32_t align) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return;
    const int32_t a = rich_has_sel(state) ? rich_sel_min(state) : state->caret;
    const int32_t b = rich_has_sel(state) ? rich_sel_max(state) : state->caret;
    algui_rich_text_range_set_align(widget, a, b, align);
}

// 编辑动作

void ALG_CALL algui_rich_text_insert(alg_widget widget, const char* text_utf8) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr || text_utf8 == nullptr) return;
    rich_settle(widget, state);
    rich_insert_text(widget, state, text_utf8, true);
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_rich_text_insert_rtf(alg_widget widget, const char* rtf, size_t rtf_size) {
    RichTextState* state = rich_state(widget);
    if (!state || state->readonly || !rtf || rtf_size > algrich::kRtfLimit) return 0;
    RichDoc fragment;
    if (!algrich::read_rtf({rtf, rtf_size}, fragment, kRichTextCap) || fragment.empty()) return 0;
    rich_settle(widget, state);
    const int32_t from = rich_sel_min(state), to = rich_sel_max(state);
    if (!rich_can_insert(state, fragment.size(), to - from)) return 0;
    return rich_apply_replace(widget, state, from, to, fragment.text(), false, &fragment) > 0;
}

int32_t ALG_CALL algui_rich_text_insert_image(alg_widget widget, const void* encoded, size_t size,
                                              float width, float height) {
    RichTextState* state = rich_state(widget);
    if (!state || state->readonly || !encoded || size > algrich::kRichImageLimit) return 0;
    auto image = algrich::make_rich_image(std::string(static_cast<const char*>(encoded), size),
                                          width, height);
    if (!image) return 0;
    rich_settle(widget, state);
    const int32_t from = rich_sel_min(state), to = rich_sel_max(state);
    RichDoc fragment;
    fragment.assign(algrich::kInlineObject);
    if (!rich_can_insert(state, fragment.size(), to - from)) return 0;
    fragment.set_inline_image(0, std::move(image));
    return rich_apply_replace(widget, state, from, to, fragment.text(), false, &fragment) > 0;
}

void ALG_CALL algui_rich_text_backspace(alg_widget widget, int32_t by_word) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return;
    rich_settle(widget, state);
    rich_backspace(widget, state, by_word != 0, true);
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_rich_text_delete_forward(alg_widget widget, int32_t by_word) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return;
    rich_settle(widget, state);
    rich_delete_forward(widget, state, by_word != 0);
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_rich_text_insert_paragraph(alg_widget widget) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return;
    rich_settle(widget, state);
    rich_insert_para(widget, state);
    alg_widget_invalidate(widget);
}

// 撤销 / 重做

int32_t ALG_CALL algui_rich_text_can_undo(alg_widget widget) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return 0;
    rich_settle(widget, state);
    return !state->undo.empty();
}

int32_t ALG_CALL algui_rich_text_can_redo(alg_widget widget) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return 0;
    rich_settle(widget, state);
    return !state->redo.empty();
}

int32_t ALG_CALL algui_rich_text_undo(alg_widget widget) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr || state->readonly) return 0;
    rich_settle(widget, state);
    return rich_replay_edit(widget, state, state->undo, state->redo);
}

int32_t ALG_CALL algui_rich_text_redo(alg_widget widget) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr || state->readonly) return 0;
    rich_settle(widget, state);
    return rich_replay_edit(widget, state, state->redo, state->undo);
}

void ALG_CALL algui_rich_text_clear_undo(alg_widget widget) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return;
    state->undo.clear();
    state->redo.clear();
    state->group_typing = false;
}

// 剪贴板

int32_t ALG_CALL algui_rich_text_copy(alg_widget widget) {
    RichTextState* state = rich_state(widget);
    if (!state) return 0;
    rich_settle(widget, state);
    if (!rich_has_sel(state)) return 0;
    rich_copy_fragment(state, rich_sel_min(state), rich_sel_max(state), rich_clipboard);
    const alg_window window = alg_widget_window(widget);
    const auto& text = rich_clipboard.text();
    const auto rtf = algrich::write_rtf(rich_clipboard);
    const alg_clipboard_item formats[] = {
        {sizeof(alg_clipboard_item), ALG_MIME_RTF, rtf.data(), static_cast<int32_t>(rtf.size())},
        {sizeof(alg_clipboard_item), ALG_MIME_TEXT, text.data(), static_cast<int32_t>(text.size())},
    };
    bool published = window && alg_clipboard_set_data(window, formats, 2);
    if (!published && window) published = alg_clipboard_set_text(window, text.c_str()) == 1;
#ifdef _WIN32
    rich_clipboard_published = published;
    rich_clipboard_sequence = algrich::win32::clipboard_sequence();
#endif
    return 1;
}

int32_t ALG_CALL algui_rich_text_cut(alg_widget widget) {
    RichTextState* state = rich_state(widget);
    if (!state || state->readonly || !algui_rich_text_copy(widget)) return 0;
    rich_apply_replace(widget, state, rich_sel_min(state), rich_sel_max(state), {});
    return 1;
}

int32_t ALG_CALL algui_rich_text_paste(alg_widget widget) {
    RichTextState* state = rich_state(widget);
    if (!state || state->readonly) return 0;
    rich_settle(widget, state);
    const int32_t from = rich_sel_min(state);
    const int32_t to = rich_sel_max(state);
    const int32_t capacity = kRichTextCap - state->doc.size() + to - from;
    if (capacity <= 0) return 0;
    const alg_window window = alg_widget_window(widget);
    bool use_local = !rich_clipboard.empty();
    bool read_system = window != 0;
#ifdef _WIN32
    use_local = use_local && algrich::win32::clipboard_sequence() == rich_clipboard_sequence;
    read_system = read_system && (!use_local || rich_clipboard_published);
#endif
    std::string rtf;
    if (read_system && algrich::clipboard_get_rtf(window, rtf)) {
#ifndef _WIN32
        // An accessible X11 selection supersedes the process-local copy even
        // if the new owner only supplies text.
        use_local = false;
#endif
        RichDoc formatted;
        if (algrich::read_rtf(rtf, formatted, capacity) && !formatted.empty()) {
            if (rich_apply_replace(widget, state, from, to, formatted.text(), false, &formatted) > 0) {
                return 1;
            }
#ifdef _WIN32
            return 0;
#endif
        }
    }
    std::string plain;
    if (read_system) {
        const int32_t need = alg_clipboard_get_text(window, nullptr, 0);
        if (need > capacity) return 0;
        if (need > 0) {
            plain.resize(static_cast<size_t>(need) + 1);
            const int32_t length = alg_clipboard_get_text(window, plain.data(), need + 1);
            plain.resize(length > 0 ? static_cast<size_t>(length) : 0);
        }
    }
    if (use_local && (plain.empty() || plain == rich_clipboard.text())) {
        if (rich_clipboard.size() > capacity) return 0;
        return rich_apply_replace(widget, state, from, to, rich_clipboard.text(), false,
                                  &rich_clipboard) > 0;
    }
    if (plain.empty()) return 0;
    return rich_apply_replace(widget, state, from, to, plain) > 0;
}

void ALG_CALL algui_rich_text_select_all(alg_widget widget) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return;
    rich_settle(widget, state);
    rich_set_selection(state, 0, state->doc.size());
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_rich_text_set_readonly(alg_widget widget, int32_t on) {
    RichTextState* state = rich_state(widget);
    if (state != nullptr) state->readonly = on != 0;
}

int32_t ALG_CALL algui_rich_text_readonly(alg_widget widget) {
    RichTextState* state = rich_state(widget);
    return state == nullptr ? 0 : state->readonly;
}

void ALG_CALL algui_rich_text_focus(alg_widget widget) {
    if (rich_state(widget) == nullptr) return;
    alg_widget_set_focus(widget);
}

// 几何读数

int32_t ALG_CALL algui_rich_text_measure(alg_widget widget, alg_size* out) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr || out == nullptr) {
        if (out != nullptr) *out = alg_size{0.0f, 0.0f};
        return 0;
    }
    rich_settle(widget, state);
    rich_ensure_layout(widget, state);
    if (!state->layout.valid()) {
        *out = alg_size{0.0f, 0.0f};
        return 0;
    }
    *out = alg_size{state->layout.width(), state->layout.height()};
    return 1;
}

int32_t ALG_CALL algui_rich_text_line_count(alg_widget widget) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return 0;
    rich_ensure_layout(widget, state);
    return state->layout.line_count();
}

int32_t ALG_CALL algui_rich_text_ime_preedit(alg_widget widget, char* buf, int32_t cap) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) {
        if (buf != nullptr && cap > 0) buf[0] = '\0';
        return 0;
    }
    const int32_t need = static_cast<int32_t>(state->ime_preedit.size());
    // 缓冲区不足时不写入。
    if (buf == nullptr || cap <= need) return need;
    if (need > 0) std::memcpy(buf, state->ime_preedit.data(), static_cast<size_t>(need));
    buf[need] = '\0';
    return need;
}

int32_t ALG_CALL algui_rich_text_ime_caret(alg_widget widget) {
    RichTextState* state = rich_state(widget);
    return state == nullptr ? 0 : state->ime_caret;
}

int32_t ALG_CALL algui_rich_text_ime_flags(alg_widget widget) {
    RichTextState* state = rich_state(widget);
    return state == nullptr ? 0 : state->ime_flags;
}

int32_t ALG_CALL algui_rich_text_url_at(alg_widget widget, int32_t pos, int32_t* out_start,
                                        int32_t* out_end) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return 0;
    rich_settle(widget, state);
    int32_t s = 0, e = 0;
    if (!rich_url_at(state->doc.text(), pos, &s, &e)) return 0;
    if (out_start != nullptr) *out_start = s;
    if (out_end != nullptr) *out_end = e;
    return 1;
}

int32_t ALG_CALL algui_rich_text_url_count(alg_widget widget) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return 0;
    rich_settle(widget, state);
    const std::string_view t = state->doc.text();
    int32_t n = 0;
    size_t i = 0;
    while (i < t.size()) {
        size_t len = 0;
        if (rich_url_starts_at(t, i, &len)) {
            ++n;
            i += len;
            continue;
        }
        const size_t nx = cluster_next(t, i);
        i = nx > i ? nx : i + 1;
    }
    return n;
}

int32_t ALG_CALL algui_rich_text_url_enum(alg_widget widget, int32_t index, int32_t* out_start,
                                         int32_t* out_end) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr || index < 0) return 0;
    rich_settle(widget, state);
    const std::string_view t = state->doc.text();
    int32_t n = 0;
    size_t i = 0;
    while (i < t.size()) {
        size_t len = 0;
        if (rich_url_starts_at(t, i, &len)) {
            if (n == index) {
                if (out_start != nullptr) *out_start = static_cast<int32_t>(i);
                if (out_end != nullptr) *out_end = static_cast<int32_t>(i + len);
                return 1;
            }
            ++n;
            i += len;
            continue;
        }
        const size_t nx = cluster_next(t, i);
        i = nx > i ? nx : i + 1;
    }
    return 0;
}

int32_t ALG_CALL algui_rich_text_a11y_role(alg_widget widget) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return ALG_RICH_A11Y_ROLE_TEXT;
    // 只读内容按文本公开，可编辑内容按文档公开。
    return state->readonly ? ALG_RICH_A11Y_ROLE_TEXT : ALG_RICH_A11Y_ROLE_DOCUMENT;
}

int32_t ALG_CALL algui_rich_text_a11y_state(alg_widget widget) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) return 0;
    int32_t bits = ALG_RICH_A11Y_MULTILINE;      // 本控件恒支持多段
    if (state->readonly == 0) bits |= ALG_RICH_A11Y_EDITABLE;
    if (rich_has_sel(state)) bits |= ALG_RICH_A11Y_HAS_SEL;
    // 从窗口查询实际焦点。
    if (state->focused != 0 && alg_window_focused_widget(alg_widget_window(widget)) == widget) {
        bits |= ALG_RICH_A11Y_FOCUSED;
    }
    if (algui_rich_text_url_count(widget) > 0) bits |= ALG_RICH_A11Y_HAS_URL;
    return bits;
}

int32_t ALG_CALL algui_rich_text_a11y_value(alg_widget widget, char* buf, int32_t cap) {
    RichTextState* state = rich_state(widget);
    if (state == nullptr) {
        if (buf != nullptr && cap > 0) buf[0] = '\0';
        return 0;
    }
    rich_settle(widget, state);
    return state->doc.serialize(buf, cap);      // 缓冲区不足时不写入。
}
