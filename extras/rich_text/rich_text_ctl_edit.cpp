// 富文本框控件的文档同步、URL 识别、编辑与撤销历史、光标导航及事件分发。
#include "rich_text_ctl_internal.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace algui::rich_text {

namespace {

void rich_restore_formats(RichTextState* s, const RichUndoEntry& entry) {
    for (const auto& image : entry.images) s->doc.set_inline_image(image.start, image.image);
    for (const RichFmtSpan& span : entry.char_formats) {
        s->doc.set_format_bytes(span.start, span.end, rich_patch_from_format(span.format));
    }
    for (const RichParaSpan& span : entry.para_formats) {
        RichParaFormatPatch patch;
        patch.has_align = patch.has_indent_left = patch.has_indent_right = true;
        patch.align = span.format.align;
        patch.indent_left = span.format.indent_left;
        patch.indent_right = span.format.indent_right;
        s->doc.set_para_format(span.start, span.start, patch);
    }
}

void rich_apply_fragment(RichDoc& doc, int32_t offset, const RichDoc& fragment) {
    for (const auto& image : fragment.images()) doc.set_inline_image(offset + image.start, image.image);
    for (int32_t i = 0; i < fragment.run_count(); ++i) {
        int32_t from = 0, to = 0;
        fragment.run_range(i, &from, &to);
        doc.set_format_bytes(offset + from, offset + to, rich_patch_from_format(fragment.run_format(i)));
    }
    for (int32_t i = 0; i < fragment.para_count(); ++i) {
        const auto& format = fragment.para_format(i);
        const int32_t from = fragment.para_start(i);
        if (from >= fragment.size()) break;
        RichParaFormatPatch patch;
        patch.has_align = patch.has_indent_left = patch.has_indent_right = true;
        patch.align = format.align;
        patch.indent_left = format.indent_left;
        patch.indent_right = format.indent_right;
        doc.set_para_format(offset + from, offset + from, patch);
    }
}

void rich_move_horizontal(alg_widget widget, RichTextState* state, bool left, bool by_word,
                          bool extend) {
    int32_t pos = state->caret;
    const std::string& t = state->doc.text();
    if (!extend && rich_has_sel(state)) {
        // 非扩展移动时按方向将选区收起到对应端点。
        pos = left ? rich_sel_min(state) : rich_sel_max(state);
        rich_set_selection(state, pos, pos);
        alg_widget_invalidate(widget);
        return;
    }
    if (left) {
        if (by_word) {
            pos = static_cast<int32_t>(word_prev_start(t, static_cast<size_t>(pos)));
        } else if (pos > 0) {
            const size_t p = static_cast<size_t>(pos);
            if (p >= 2 && t[p - 1] == '\n' && t[p - 2] == '\r') pos -= 2;
            else pos = static_cast<int32_t>(cluster_prev(t, p));
        }
        state->caret_affinity = 0;
    } else {
        if (by_word) {
            pos = static_cast<int32_t>(word_next_start(t, static_cast<size_t>(pos)));
        } else if (pos < state->doc.size()) {
            const size_t p = static_cast<size_t>(pos);
            size_t n = p;
            if (p + 1 < t.size() && t[p] == '\r' && t[p + 1] == '\n') n = p + 2;
            else n = cluster_next(t, p);
            pos = static_cast<int32_t>(n);
        }
        state->caret_affinity = extend ? 1 : 0;
    }
    if (extend) {
        rich_move_selection(state, state->anchor, pos);
    } else {
        rich_set_selection(state, pos, pos);
    }
    alg_widget_invalidate(widget);
}

void rich_move_vertical(alg_widget widget, RichTextState* state, int32_t rows, bool extend) {
    const auto inner = rich_inner_rect(widget);
    rich_sync_viewport(widget, state, inner);
    const int32_t li = rich_caret_line(state);
    const auto& line = state->layout.line(li);
    float goal = state->goal_x;
    if (goal < 0.0f || state->goal_caret != state->caret) {
        goal = rich_line_x(state, line, state->caret) + rich_line_align_dx(state, li, inner.w);
    }
    const int32_t target = std::clamp(li + rows, 0, state->layout.line_count() - 1);
    if (target != li) {
        const auto& next = state->layout.line(target);
        const float local_x = goal - rich_line_align_dx(state, target, inner.w);
        const int32_t pos = state->layout.pos_at(local_x, next.y + next.h * 0.5f);
        rich_move_selection(state, extend ? state->anchor : pos, pos);
        state->caret_affinity = pos > next.start && pos == next.end ? 1 : 0;
        state->goal_x = goal;
        state->goal_caret = state->caret;
    }
    alg_widget_invalidate(widget);
}

bool rich_toggle_flag(alg_widget widget, RichTextState* state, RichFlagKind kind) {
    const int32_t from = rich_sel_min(state);
    const int32_t to = rich_sel_max(state);
    const RichFormat& format = from == to ? rich_insertion_format(state, from)
                                          : state->doc.format_at(from);
    const int32_t flag = kind == RichFlagKind::Bold ? format.bold
                         : kind == RichFlagKind::Italic ? format.italic : format.underline;
    const bool on = RichFormat::eff_flag(flag);
    RichFormatPatch p;
    const int32_t want = on ? 0 : 1;
    if (kind == RichFlagKind::Bold) {
        p.has_bold = true;
        p.bold = want;
    } else if (kind == RichFlagKind::Italic) {
        p.has_italic = true;
        p.italic = want;
    } else {
        p.has_underline = true;
        p.underline = want;
    }
    return rich_format_range(widget, state, from, to, p);
}

} // namespace

// 仅识别显式协议或 www. 前缀，忽略裸域名。
// 去掉链接末尾属于句子的标点和括号，命中范围包含端点。

bool rich_url_starts_at(std::string_view t, size_t i, size_t* len) {
    auto eq_ci = [&](size_t at, const char* lit) {
        const size_t n = std::strlen(lit);
        if (at + n > t.size()) return false;
        for (size_t k = 0; k < n; ++k) {
            char a = t[at + k];
            char b = lit[k];
            if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
            if (a != b) return false;
        }
        return true;
    };
    static const char* kPrefixes[] = {"http://", "https://", "ftp://", "file://",
                                      "mailto:", "www."};
    for (const char* p : kPrefixes) {
        const size_t n = std::strlen(p);
        if (!eq_ci(i, p)) continue;
        // 前缀后面必须有内容（单独的 "http://" 不算 URL）
        if (i + n >= t.size()) continue;
        // 前缀出现在单词内部时不识别为链接。
        if (i > 0) {
            const unsigned char prev = static_cast<unsigned char>(t[i - 1]);
            const bool word_char = (prev >= 'a' && prev <= 'z') || (prev >= 'A' && prev <= 'Z') ||
                                   (prev >= '0' && prev <= '9') || prev == '_';
            if (word_char) continue;
        }
        // 扫到不可能出现在 URL 中的字符为止
        size_t j = i;
        while (j < t.size()) {
            const unsigned char ch = static_cast<unsigned char>(t[j]);
            if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r') break;
            if (ch == '<' || ch == '>' || ch == '"') break;
            if (ch >= 0x80) break;                 // CJK / 全角标点（UTF-8 首字节 >= 0x80）
            ++j;
        }
        // 尾部修剪
        static const char* kTrail = ".,;:!?)]}>'\"";
        while (j > i && std::strchr(kTrail, t[j - 1]) != nullptr) --j;
        // 修剪之后前缀后面仍需有内容
        if (j <= i + n) continue;
        *len = j - i;
        return true;
    }
    return false;
}

/// 找 pos 所在的 URL。命中返回 true 并写回 [start, end)。
bool rich_url_at(std::string_view t, int32_t pos, int32_t* start, int32_t* end) {
    size_t i = 0;
    while (i < t.size()) {
        size_t len = 0;
        if (rich_url_starts_at(t, i, &len)) {
            const int32_t s = static_cast<int32_t>(i);
            const int32_t e = static_cast<int32_t>(i + len);
            // 包含链接端点。
            if (pos >= s && pos <= e) {
                if (start != nullptr) *start = s;
                if (end != nullptr) *end = e;
                return true;
            }
            i += len;
            continue;
        }
        // 往前跳过一个字符簇（URL 只含 ASCII 前缀，但正文里有 CJK）
        const size_t n = cluster_next(t, i);
        i = n > i ? n : i + 1;
    }
    return false;
}

// 与内核纯文本保持同步

void rich_reset_document(RichTextState* state, std::string_view text, bool reset_format) {
    state->doc.assign(text, reset_format);
    rich_clear_preedit(state);
    state->viewport.y = 0.0f;
    state->reveal_caret = true;
    state->caret = state->anchor = 0;
    state->insertion_format.reset();
    state->group_typing = false;
    state->caret_affinity = 0;
    state->goal_caret = -1;
    state->goal_x = -1.0f;
    state->undo.clear();
    state->redo.clear();
    state->layout.invalidate();
}

bool rich_settle(alg_widget widget, RichTextState* state) {
    const uint64_t rev = alg_widget_text_revision(widget);
    if (rev == state->seen_revision) return false;
    const char* incoming = alg_widget_get_text(widget);
    const std::string_view sv =
        incoming != nullptr ? std::string_view(incoming) : std::string_view{};
    if (sv.size() == state->seen_text.size() &&
        std::memcmp(sv.data(), state->seen_text.data(), sv.size()) == 0) {
        // 内容与上次同步时一致。
        state->seen_revision = rev;
        return false;
    }
    rich_reset_document(state, sv, false);
    state->seen_text = sv;
    state->seen_revision = rev;
    return true;
}

void rich_publish(alg_widget widget, RichTextState* state) {
    alg_widget_set_text(widget, state->doc.text().c_str());
    state->seen_text = state->doc.text();
    state->seen_revision = alg_widget_text_revision(widget);
    state->layout.invalidate();
    alg_widget_invalidate(widget);
}

void rich_move_selection(RichTextState* s, int32_t anchor, int32_t caret) {
    anchor = rich_clamp(s, anchor);
    caret = rich_clamp(s, caret);
    if (s->anchor != anchor || s->caret != caret) {
        s->insertion_format.reset();
        s->group_typing = false;
    }
    s->anchor = anchor;
    s->caret = caret;
    s->reveal_caret = true;
}

void rich_set_selection(RichTextState* s, int32_t cp_min, int32_t cp_most) {
    rich_move_selection(s, cp_min, cp_most);
    s->caret_affinity = 0;
    s->goal_caret = -1;
    s->goal_x = -1.0f;
}

RichUndoEntry rich_capture_edit(const RichTextState* s, RichEditKind kind,
                                int32_t from, int32_t to) {
    RichUndoEntry entry{kind, from, to - from, s->anchor, s->caret};
    if (kind == RichEditKind::Text) {
        entry.text = s->doc.text().substr(static_cast<size_t>(from), static_cast<size_t>(to - from));
        for (const auto& image : s->doc.images()) {
            if (image.start >= to) break;
            if (image.start >= from) entry.images.push_back(image);
        }
    }
    if (kind != RichEditKind::ParagraphFormat && from < to) {
        for (int32_t i = 0; i < s->doc.run_count(); ++i) {
            int32_t start = 0, end = 0;
            s->doc.run_range(i, &start, &end);
            if (start >= to) break;
            if (end > from) {
                entry.char_formats.push_back({std::max(start, from), std::min(end, to),
                                              s->doc.run_format(i)});
            }
        }
    }
    if (kind != RichEditKind::CharacterFormat) {
        int32_t first = 0;
        s->doc.para_range_at(from, &first, nullptr);
        const int32_t last = kind == RichEditKind::ParagraphFormat && from < to ? to - 1 : to;
        for (int32_t i = 0; i < s->doc.para_count(); ++i) {
            const int32_t start = s->doc.para_start(i);
            if (start > last) break;
            if (start >= first) entry.para_formats.push_back({start, s->doc.para_format(i)});
        }
    }
    return entry;
}

void rich_record_edit(RichTextState* s, RichUndoEntry entry) {
    s->redo.clear();
    if (static_cast<int32_t>(s->undo.size()) >= kRichUndoCap) s->undo.erase(s->undo.begin());
    s->undo.push_back(std::move(entry));
    s->group_typing = false;
}

RichFormatPatch rich_patch_from_format(const RichFormat& f) {
    RichFormatPatch p;
    const auto flag = [](int32_t v, bool* has, int32_t* dst) {
        *has = true;
        *dst = v;                                // 0 / 1 / kFormatInherit 原样写回
    };
    flag(f.bold, &p.has_bold, &p.bold);
    flag(f.italic, &p.has_italic, &p.italic);
    flag(f.underline, &p.has_underline, &p.underline);
    flag(f.strike, &p.has_strike, &p.strike);
    p.has_font_size = true;
    p.font_size = f.font_size;                   // kFormatInherit 原样写回 = 恢复继承
    p.has_font_family = true;
    p.font_family = f.font_family;
    p.has_fg = true;
    p.fg = f.fg;                                 // a == 0 原样写回 = 恢复继承
    return p;
}

int32_t rich_replay_edit(alg_widget widget, RichTextState* state,
                         std::vector<RichUndoEntry>& source, std::vector<RichUndoEntry>& target) {
    if (source.empty()) return 0;
    RichUndoEntry& entry = source.back();
    RichUndoEntry inverse = rich_capture_edit(state, entry.kind, entry.at, entry.at + entry.length);
    if (entry.kind == RichEditKind::Text) {
        inverse.length = state->doc.replace_bytes(entry.at, entry.at + entry.length, entry.text);
    }
    rich_restore_formats(state, entry);
    rich_set_selection(state, entry.anchor, entry.caret);
    state->insertion_format.reset();
    state->group_typing = false;
    target.push_back(std::move(inverse));
    source.pop_back();
    rich_publish(widget, state);
    return 1;
}

int32_t rich_apply_replace(alg_widget widget, RichTextState* state, int32_t from, int32_t to,
                           std::string_view text, bool typing, const RichDoc* fragment) {
    if (state->readonly || (from == to && text.empty())) return 0;
    if (fragment && !fragment->images().empty()) {
        RichImageCache decoded;
        const alg_engine engine = alg_widget_engine(widget);
        for (const auto& run : fragment->images()) {
            if (state->images.contains(run.image.get())) continue;
            const auto slot = decoded.try_emplace(run.image.get(), engine, run.image).first;
            if (!slot->second.handle) return 0;
        }
        state->images.merge(decoded);
    }
    const RichFormat* format = nullptr;
    if (from == to && state->insertion_format && state->insertion_pos == from) {
        format = &*state->insertion_format;
    }
    RichUndoEntry entry = rich_capture_edit(state, RichEditKind::Text, from, to);
    const int32_t added = state->doc.replace_bytes(from, to, text, format);
    if (fragment && added > 0) rich_apply_fragment(state->doc, from, *fragment);
    entry.length = added;
    RichUndoEntry* previous = state->group_typing && !state->undo.empty()
                                  ? &state->undo.back() : nullptr;
    // Consecutive typing can extend its undo record. Backspace within that text can shrink it.
    if (typing && previous && from == to && from == previous->at + previous->length) {
        previous->length += added;
        state->redo.clear();
    } else if (typing && previous && added == 0 && from >= previous->at &&
               to == previous->at + previous->length) {
        previous->length -= to - from;
        if (previous->length == 0 && previous->text.empty()) state->undo.pop_back();
        state->redo.clear();
    } else {
        rich_record_edit(state, std::move(entry));
    }
    state->group_typing = typing && !state->undo.empty();
    state->caret = rich_clamp(state, from + added);
    state->anchor = state->caret;
    if (format) {
        state->insertion_pos = state->caret;
    } else {
        state->insertion_format.reset();
    }
    state->caret_affinity = 0;
    state->goal_caret = -1;
    state->reveal_caret = true;
    rich_publish(widget, state);
    return added;
}

// 输入文字替换当前选区。
void rich_insert_text(alg_widget widget, RichTextState* state, std::string_view text, bool typing) {
    if (text.empty() || text.size() > static_cast<size_t>(kRichTextCap)) return;
    const int32_t sel = rich_has_sel(state) ? rich_sel_max(state) - rich_sel_min(state) : 0;
    if (!rich_can_insert(state, static_cast<int32_t>(text.size()), sel)) return;
    const int32_t from = rich_has_sel(state) ? rich_sel_min(state) : state->caret;
    const int32_t to = rich_has_sel(state) ? rich_sel_max(state) : state->caret;
    rich_apply_replace(widget, state, from, to, text, typing);
}

void rich_backspace(alg_widget widget, RichTextState* state, bool by_word, bool typing) {
    const bool extend_group = typing && state->group_typing && !rich_has_sel(state) && !by_word;
    int32_t from = 0, to = 0;
    if (rich_has_sel(state)) {
        from = rich_sel_min(state);
        to = rich_sel_max(state);
    } else {
        to = state->caret;
        if (to <= 0) return;
        const std::string& t = state->doc.text();
        if (by_word) {
            from = static_cast<int32_t>(word_prev_start(t, static_cast<size_t>(to)));
        } else {
            // 退格删除前一个字符簇，CRLF 作为整体处理。
            size_t p = static_cast<size_t>(to);
            if (p >= 2 && t[p - 1] == '\n' && t[p - 2] == '\r') p -= 2;
            else p = cluster_prev(t, p);
            from = static_cast<int32_t>(p);
        }
        if (from >= to) return;
    }
    rich_apply_replace(widget, state, from, to, {}, extend_group);
}

void rich_delete_forward(alg_widget widget, RichTextState* state, bool by_word) {
    int32_t from = 0, to = 0;
    if (rich_has_sel(state)) {
        from = rich_sel_min(state);
        to = rich_sel_max(state);
    } else {
        from = state->caret;
        if (from >= state->doc.size()) return;
        const std::string& t = state->doc.text();
        if (by_word) {
            to = static_cast<int32_t>(word_next_start(t, static_cast<size_t>(from)));
        } else {
            size_t p = static_cast<size_t>(from);
            if (p + 1 < t.size() && t[p] == '\r' && t[p + 1] == '\n') p += 2;
            else p = cluster_next(t, p);
            to = static_cast<int32_t>(p);
        }
        if (to <= from) return;
    }
    rich_apply_replace(widget, state, from, to, {});
}

void rich_insert_para(alg_widget widget, RichTextState* state) {
    rich_insert_text(widget, state, "\n");
}

bool rich_format_range(alg_widget widget, RichTextState* state, int32_t from, int32_t to,
                       const RichFormatPatch& patch) {
    if (state->readonly || patch.empty()) return false;
    state->group_typing = false;
    if (from == to) {
        RichFormat format = rich_insertion_format(state, from);
        patch.apply_to(format);
        state->insertion_format = std::move(format);
        state->insertion_pos = from;
        return true;
    }
    RichUndoEntry entry = rich_capture_edit(state, RichEditKind::CharacterFormat, from, to);
    if (!state->doc.set_format(from, to, patch)) return false;
    rich_record_edit(state, std::move(entry));
    rich_publish(widget, state);
    return true;
}

int32_t ALG_CALL rich_text_proc(alg_widget self, int32_t event,
                                const alg_widget_event_info* info, void* /*user*/) {
    auto* raw = static_cast<RichTextState*>(alg_widget_user_data(self));
    if (raw == nullptr) return 0;

    // 生命周期两条必须在 magic 检查之前
    if (event == ALG_WE_INIT) {
        auto* fresh = new (raw) RichTextState();
        fresh->magic = kRichMagic;
        alg_widget_set_cursor(self, ALG_CURSOR_TEXT);
        alg_widget_set_text_wrap(self, 1);
        return 1;
    }
    if (event == ALG_WE_DESTROY) {
        auto* s = static_cast<RichTextState*>(raw);
        if (s->magic == kRichMagic) {
            s->~RichTextState();
            s->magic = 0;
        }
        return 0;
    }

    RichTextState* state = rich_state(self);
    if (state == nullptr) return 0;

    switch (event) {
        case ALG_WE_PAINT:
            return rich_paint(self, state, info->canvas);

        case ALG_WE_FOCUS_IN:
            state->focused = 1;
            rich_reset_caret_blink(self, state);
            alg_widget_invalidate(self);
            return 1;

        case ALG_WE_FOCUS_OUT:
            state->focused = 0;
            state->group_typing = false;
            state->dragging = 0;
            state->viewport.dragging = 0;
            state->viewport.release_bar_press();
            if (!state->ime_preedit.empty()) {
                rich_clear_preedit(state);
                if (alg_window win = alg_widget_window(self)) alg_window_ime_notify(win, 0);
            }
            alg_widget_invalidate(self);
            return 1;

        case ALG_WE_TEXT_INPUT: {
            rich_settle(self, state);
            const std::string_view text = info->text_utf8 ? info->text_utf8 : "";
            if (info->ctrl && !info->alt) {
                switch (text.size() == 1 ? text.front() : '\0') {
                    case 0x01: algui_rich_text_select_all(self); return 1;
                    case 0x03: algui_rich_text_copy(self); return 1;
                    case 0x18: algui_rich_text_cut(self); return 1;
                    case 0x16: algui_rich_text_paste(self); return 1;
                    case 0x1a:
                        if (info->shift) algui_rich_text_redo(self);
                        else algui_rich_text_undo(self);
                        return 1;
                    case 0x19: algui_rich_text_redo(self); return 1;
                    default: return 0;
                }
            }
            if (!text.empty()) rich_clear_preedit(state);
            rich_insert_text(self, state, text, true);
            alg_widget_invalidate(self);
            return 1;
        }

        case ALG_WE_KEY_DOWN: {
            rich_settle(self, state);
            const bool shift = info->shift != 0;
            const bool ctrl = info->ctrl != 0;
            const bool alt = info->alt != 0;

            if (!state->ime_preedit.empty()) {
                if (info->key == ALG_KEY_BACKSPACE) {
                    const size_t end = static_cast<size_t>(state->ime_caret);
                    const size_t start = cluster_prev(state->ime_preedit, end);
                    state->ime_preedit.erase(start, end - start);
                    state->ime_caret = static_cast<int32_t>(start);
                    alg_widget_invalidate(self);
                    return 1;
                }
                if (info->key == ALG_KEY_ESCAPE) {
                    rich_clear_preedit(state);
                    if (alg_window win = alg_widget_window(self)) alg_window_ime_notify(win, 0);
                    alg_widget_invalidate(self);
                    return 1;
                }
            }
            // Formatting shortcuts are handled by key-down. Win32 filters Ctrl+I's Tab character.
            if (ctrl && !alt) {
                switch (alg_accel_normalize_key_code(info->key_code)) {
                    case 'B':   // Ctrl+B 切换粗体
                        return rich_toggle_flag(self, state, RichFlagKind::Bold);
                    case 'I':   // Ctrl+I 斜体
                        return rich_toggle_flag(self, state, RichFlagKind::Italic);
                    case 'U':   // Ctrl+U 下划线
                        return rich_toggle_flag(self, state, RichFlagKind::Underline);
                    default:
                        break;
                }
            }

            switch (info->key) {
                case ALG_KEY_LEFT:
                    rich_move_horizontal(self, state, true, ctrl, shift);
                    return 1;
                case ALG_KEY_RIGHT:
                    rich_move_horizontal(self, state, false, ctrl, shift);
                    return 1;
                case ALG_KEY_UP:
                    rich_move_vertical(self, state, -1, shift);
                    return 1;
                case ALG_KEY_DOWN:
                    rich_move_vertical(self, state, 1, shift);
                    return 1;
                case ALG_KEY_PAGE_UP:
                case ALG_KEY_PAGE_DOWN: {
                    rich_ensure_layout(self, state);
                    const float height = std::max(1.0f, state->layout.line_height());
                    const int32_t rows =
                        std::max(1, static_cast<int32_t>(rich_inner_rect(self).h / height) - 1);
                    rich_move_vertical(self, state, info->key == ALG_KEY_PAGE_UP ? -rows : rows, shift);
                    return 1;
                }
                case ALG_KEY_HOME: {
                    rich_ensure_layout(self, state);
                    const int32_t p = ctrl ? 0 : rich_line_home(state, state->caret);
                    if (shift) rich_move_selection(state, state->anchor, p);
                    else rich_set_selection(state, p, p);
                    state->caret_affinity = 0;
                    alg_widget_invalidate(self);
                    return 1;
                }
                case ALG_KEY_END: {
                    rich_ensure_layout(self, state);
                    const int32_t p =
                        ctrl ? state->doc.size() : rich_line_end(state, state->caret);
                    if (shift) rich_move_selection(state, state->anchor, p);
                    else rich_set_selection(state, p, p);
                    alg_widget_invalidate(self);
                    return 1;
                }
                case ALG_KEY_BACKSPACE:
                    rich_backspace(self, state, ctrl, true);
                    alg_widget_invalidate(self);
                    return 1;
                case ALG_KEY_DELETE:
                    rich_delete_forward(self, state, ctrl);
                    alg_widget_invalidate(self);
                    return 1;
                case ALG_KEY_ENTER:
                    rich_insert_para(self, state);
                    alg_widget_invalidate(self);
                    return 1;
                default:
                    break;
            }
            return 0;   // 其余键不认领（Tab/Escape 之类让内核继续处理）
        }

        case ALG_WE_IME_START:
            // 组字开始时需要提供当前插入符位置。
            state->ime_preedit.clear();
            state->ime_caret = 0;
            state->ime_flags = info->ime_flags;
            alg_widget_invalidate(self);
            return 1;

        case ALG_WE_IME_COMPOSITION:
            state->ime_preedit = info->text_utf8 != nullptr ? info->text_utf8 : "";
            state->ime_caret = static_cast<int32_t>(clamp_caret(
                state->ime_preedit, static_cast<size_t>(std::max(0, info->caret))));
            state->ime_flags = info->ime_flags;
            alg_widget_invalidate(self);
            return 1;

        case ALG_WE_IME_CANCEL:
            // 丢弃未提交的组字内容。
            rich_clear_preedit(state);
            alg_widget_invalidate(self);
            return 1;

        case ALG_WE_WHEEL: {
            rich_settle(self, state);
            rich_sync_viewport(self, state, rich_inner_rect(self));
            const float previous = state->viewport.y;
            state->viewport.y -= info->delta * state->viewport.step;
            state->viewport.clamp();
            if (previous == state->viewport.y) return 0;
            state->viewport.poke();
            alg_widget_request_frame(self, 8.0f);
            alg_widget_invalidate(self);
            return 1;
        }

        case ALG_WE_POINTER_DOWN: {
            alg_widget_set_focus(self);
            rich_settle(self, state);
            const auto inner = rich_inner_rect(self);
            rich_sync_viewport(self, state, inner);
            auto& viewport = state->viewport;
            if (viewport.needs_v()) {
                alg_rect thumb{};
                const int32_t hit = viewport.hit_bar(true, inner, info->x, info->y, &thumb);
                using namespace algui::extras;
                if (hit != kVpHitNone) {
                    if (hit == kVpHitThumb) viewport.begin_drag(1, info->y);
                    else if (hit == kVpHitTrack) viewport.press_track(true, info->y > thumb.y ? 1 : -1);
                    else viewport.press_arrow(true, hit == kVpHitArrowFwd ? 1 : -1);
                    alg_widget_request_frame(self, 8.0f);
                    alg_widget_invalidate(self);
                    return 1;
                }
            }
            const int32_t pos = rich_pos_at(self, state, info->x, info->y);
            state->dragging = 1;
            rich_set_selection(state, info->shift ? state->anchor : pos, pos);
            alg_widget_invalidate(self);
            return 1;
        }

        case ALG_WE_POINTER_MOVE: {
            auto& viewport = state->viewport;
            const auto inner = rich_inner_rect(self);
            if (viewport.dragging) {
                viewport.drag_to(true, inner, info->y);
                alg_widget_invalidate(self);
                return 1;
            }
            if (viewport.set_hot(viewport.needs_v() && viewport.in_bar_zone(true, inner, info->x, info->y))) {
                alg_widget_request_frame(self, 8.0f);
                alg_widget_invalidate(self);
            }
            if (!state->dragging) return 0;
            rich_sync_viewport(self, state, inner);
            rich_move_selection(state, state->anchor, rich_pos_at(self, state, info->x, info->y));
            alg_widget_invalidate(self);
            return 1;
        }

        case ALG_WE_CURSOR_QUERY: {
            // 在光标查询事件中设置形状。
            rich_settle(self, state);
            const auto inner = rich_inner_rect(self);
            rich_sync_viewport(self, state, inner);
            if (state->viewport.needs_v() &&
                state->viewport.in_bar_zone(true, inner, info->x, info->y)) {
                return ALG_CURSOR_ARROW;
            }
            const int32_t pos = rich_pos_at(self, state, info->x, info->y);
            int32_t us = 0, ue = 0;
            return rich_url_at(state->doc.text(), pos, &us, &ue) ? ALG_CURSOR_HAND : -1;
        }

        case ALG_WE_POINTER_UP: {
            const bool handled = state->dragging || state->viewport.dragging ||
                                 state->viewport.arrow_dir || state->viewport.track_press_axis;
            state->dragging = 0;
            state->viewport.dragging = 0;
            state->viewport.release_bar_press();
            if (handled) alg_widget_invalidate(self);
            return handled ? 1 : 0;
        }

        case ALG_WE_TICK: {
            if (state->viewport.tick(info->delta)) {
                alg_widget_request_frame(self, 8.0f);
                alg_widget_invalidate(self);
            }
            const float half = rich_blink_ms(self);
            if (state->focused && half > 0.0f) {
                const bool was_visible = state->caret_phase_ms < half;
                const float period = half * 2.0f;
                state->caret_phase_ms = std::fmod(state->caret_phase_ms +
                                                  std::max(0.0f, info->delta), period);
                if (was_visible != (state->caret_phase_ms < half)) alg_widget_invalidate(self);
                const float next_edge = (state->caret_phase_ms < half ? half : period) -
                                        state->caret_phase_ms;
                alg_widget_request_frame(self, std::clamp(next_edge, 16.0f, 80.0f));
            }
            return 0;
        }

        case ALG_WE_DOUBLE_CLICK: {
            rich_settle(self, state);
            rich_sync_viewport(self, state, rich_inner_rect(self));
            state->dragging = 0;
            const int32_t pos = rich_clamp(state, rich_pos_at(self, state, info->x, info->y));
            size_t a = 0, b = 0;
            word_range_at(state->doc.text(), static_cast<size_t>(pos), a, b);
            rich_set_selection(state, info->shift ? state->anchor : static_cast<int32_t>(a),
                               static_cast<int32_t>(b));
            alg_widget_invalidate(self);
            return 1;
        }

        case ALG_WE_CARET_RECT: {
            if (info->rect == nullptr) return 0;
            alg_rect r{};
            if (algui_rich_text_caret_rect(self, &r) != 1) return 0;
            info->rect->x = r.x;
            info->rect->y = r.y;
            info->rect->w = r.w;
            info->rect->h = r.h;
            return 1;
        }

        default:
            return 0;
    }
}

} // namespace algui::rich_text
