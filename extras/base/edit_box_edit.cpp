// 编辑框的文档修改、撤销/重做、剪贴板、IME 组字与键盘输入处理。
#include "edit_box_internal.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <string_view>

namespace algui::edit_box {

namespace {

// 优先使用系统剪贴板，不可用时回退到进程内缓冲区。
std::string g_edit_clipboard;
bool g_edit_clipboard_ours = false;

/// 撤销容量：undo-limit 样式属性。0 或负数 = 不限（但受 kEditUndoCap 的硬上限约束）。
/// 撤销栈满时淘汰最旧记录。
int32_t edit_undo_limit(alg_widget widget) {
    const float raw =
        alg_widget_style_number(widget, ALGUI_STYLE_UNDO_LIMIT,
                                static_cast<float>(kEditUndoLimitDefault), ALG_STYLE_ANY_STATE);
    int32_t limit = (raw > 0.0f) ? static_cast<int32_t>(raw + 0.5f) : kEditUndoCap;
    if (limit > kEditUndoCap) limit = kEditUndoCap;
    if (limit < 1) limit = 1;
    return limit;
}

bool edit_undo_mergeable(const EditUndoEntry& top, int32_t at, std::string_view before,
                         std::string_view after) {
    if (top.before.empty() && top.after.empty()) return false;
    const int32_t top_end = top.at + static_cast<int32_t>(top.after.size());
    // 正向延长：接在旧记录后面写（且新改动本身必须是纯插入，否则会把替换合并歪）
    if (before.empty() && !after.empty() && at == top_end) return true;
    // 反向延长：接在旧记录前面删
    if (after.empty() && !before.empty()) {
        const int32_t at_end = at + static_cast<int32_t>(before.size());
        if (at_end == top.at) return true;
    }
    return false;
}

void edit_undo_apply(alg_widget widget, EditBoxState* state, int32_t at, std::string_view before,
                     std::string_view after) {
    std::string text = widget_text(widget);
    size_t pos = static_cast<size_t>(at < 0 ? 0 : at);
    if (pos > text.size()) pos = text.size();
    size_t len = before.size();
    if (pos + len > text.size()) len = text.size() - pos;
    std::string next = text.substr(0, pos) + std::string(after) + text.substr(pos + len);
    alg_widget_set_text(widget, next.c_str());
    state->text_seen = next;
    state->text_seen_init = true;
    state->anchor_bytes = static_cast<int32_t>(pos);
    state->caret_bytes = static_cast<int32_t>(pos + after.size());
    state->goal_x = -1.0f;
    state->goal_caret = -1;
    edit_complete_change(widget, state, std::string_view(text).substr(pos, len) != after);
}

/// 对键入和粘贴使用同一上限，并把将被替换的选区计回余量。
void edit_limit_insertion(alg_widget widget, std::string_view text, size_t lo, size_t hi,
                          std::string& insert) {
    const float limit = alg_widget_style_number(widget, ALGUI_STYLE_MAX_LENGTH, 0.0f,
                                                ALG_STYLE_ANY_STATE);
    if (!(limit >= 1.0f)) return;
    const int32_t selected = clusters_before(text, hi) - clusters_before(text, lo);
    const double room = std::floor(static_cast<double>(limit) + 0.5) -
                        (cluster_count(text) - selected);
    size_t cut = 0;
    for (int32_t taken = 0; cut < insert.size() && taken < room; ++taken) {
        cut = cluster_next(insert, cut);
    }
    insert.resize(cut);
}

} // namespace

void edit_touch(alg_widget widget, EditBoxState* state) {
    // 文本变化后立即显示插入符，重置闪烁周期。
    state->caret_phase_ms = 0.0f;
    state->caret_on = 1;
    // 光标或文本改变后只跟随一次，避免用户滚动时视口被拉回。
    state->caret_follow = 1;
    if (edit_is_search_mode(widget)) {
        edit_sync_clear_target(widget, state);
    }
    if (state->focused) {
        const int32_t half = edit_blink_ms(widget);
        if (half > 0) {
            alg_widget_request_frame(widget, std::clamp(static_cast<float>(half), 16.0f, 80.0f));
        }
    }
    alg_widget_invalidate(widget);
}

void edit_set_selection_bytes(alg_widget widget, EditBoxState* state, int32_t anchor, int32_t caret) {
    state->anchor_bytes = anchor;
    state->caret_bytes = caret;
    state->goal_x = -1.0f;
    state->goal_caret = -1;
    state->caret_affinity = 0;
    edit_touch(widget, state);
}

void edit_complete_change(alg_widget widget, EditBoxState* state, bool changed) {
    edit_touch(widget, state);
    if (changed && state->change) state->change(widget, state->change_user);
}

/// 有没有选区（两端按当前文本夹过之后）
bool edit_selected(alg_widget widget, const EditBoxState* state) {
    return edit_has_selection(widget_text(widget), state);
}

/// 记一次文本改动（所有改文本的地方都要走这里，否则那段改动就撤不回来）。
/// at 是改动前的字节偏移，before 是原内容，after 是新内容。
void edit_undo_record(alg_widget widget, EditBoxState* state, int32_t at, std::string_view before,
                      std::string_view after) {
    if (before == after) return;          // 没变就不记（值没变的回调也不该发）
    // 先排除"外部刚改过文本"（那种情况下旧栈已经失效，不能拿来合并）
    edit_sync_external_edit(widget, state);

    if (state->text_seen_init) {
        const size_t seen = state->text_seen.size();
        if (at >= 0 && static_cast<size_t>(at) <= seen &&
            static_cast<size_t>(at) + before.size() <= seen) {
            state->text_seen.replace(static_cast<size_t>(at), before.size(), after);
        }
    } else {
        std::string cur = widget_text(widget);
        if (at >= 0 && static_cast<size_t>(at) + before.size() <= cur.size()) {
            cur.replace(static_cast<size_t>(at), before.size(), after);
            state->text_seen = std::move(cur);
            state->text_seen_init = true;
        }
    }

    state->redo.clear();                  // 新的编辑 = 分叉：重做历史丢弃
    if (!state->undo.empty() &&
        edit_undo_mergeable(state->undo.back(), at, before, after)) {
        EditUndoEntry& top = state->undo.back();
        if (before.empty() && at == top.at + static_cast<int32_t>(top.after.size())) {
            if (top.after.size() + after.size() <= static_cast<size_t>(kEditUndoTextCap)) {
                top.after.append(after);
                return;
            }
        } else {
            if (before.size() + top.before.size() <= static_cast<size_t>(kEditUndoTextCap)) {
                top.at = at;
                top.before.insert(0, before.data(), before.size());
                return;
            }
        }
    }
    const int32_t limit = edit_undo_limit(widget);
    if (static_cast<int32_t>(state->undo.size()) >= kEditUndoCap) {
        state->undo.erase(state->undo.begin());
    }
    EditUndoEntry slot;
    slot.at = at;
    slot.before.assign(before.data(), before.size());
    slot.after.assign(after.data(), after.size());
    state->undo.push_back(std::move(slot));

    while (static_cast<int32_t>(state->undo.size()) > limit) {
        state->undo.erase(state->undo.begin());
    }
}

void edit_sync_external_edit(alg_widget widget, EditBoxState* state) {
    const std::string now = widget_text(widget);
    if (state->text_seen_init && state->text_seen == now) {
        return;
    }
    state->text_seen = now;
    state->text_seen_init = true;
    state->undo.clear();
    state->redo.clear();
    state->goal_x = -1.0f;
    state->goal_caret = -1;
    state->caret_follow = 1;
}

int32_t edit_undo(alg_widget widget, EditBoxState* state) {
    if (state->undo.empty()) return 0;
    if (style_flag(widget, ALGUI_STYLE_READONLY)) return 0;   // 只读时禁止撤销
    EditUndoEntry entry = std::move(state->undo.back());
    state->undo.pop_back();
    const int32_t at = entry.at;
    const std::string before = entry.before;
    const std::string after = entry.after;
    if (static_cast<int32_t>(state->redo.size()) < kEditUndoCap) {
        state->redo.push_back(std::move(entry));
    }
    edit_undo_apply(widget, state, at, after, before);        // 反向
    return 1;
}

int32_t edit_redo(alg_widget widget, EditBoxState* state) {
    if (state->redo.empty()) return 0;
    if (style_flag(widget, ALGUI_STYLE_READONLY)) return 0;
    EditUndoEntry entry = std::move(state->redo.back());
    state->redo.pop_back();
    const int32_t at = entry.at;
    const std::string before = entry.before;
    const std::string after = entry.after;
    if (static_cast<int32_t>(state->undo.size()) < kEditUndoCap) {
        state->undo.push_back(std::move(entry));
    }
    edit_undo_apply(widget, state, at, before, after);        // 正向
    return 1;
}

void clipboard_put(alg_widget widget, std::string_view text) {
    g_edit_clipboard.assign(text);
    g_edit_clipboard_ours = false;                      // 先当没写进去，下面成功才置真
    if (alg_window win = alg_widget_window(widget)) {
        const std::string copy(text);
        g_edit_clipboard_ours = alg_clipboard_set_text(win, copy.c_str()) == 1;
    }
}

std::string clipboard_get(alg_widget widget) {
    if (alg_window win = alg_widget_window(widget)) {
        const int32_t need = alg_clipboard_get_text(win, nullptr, 0);
        if (need > 0) {
            std::string buf(static_cast<size_t>(need) + 1, '\0');
            const int32_t got = alg_clipboard_get_text(win, buf.data(), need + 1);
            if (got > 0) {
                // 系统剪贴板写入失败时优先使用进程内副本。
                // 其余情况一律以系统剪贴板为准（这样才能粘到别的程序复制的东西）。
                if (!g_edit_clipboard_ours && !g_edit_clipboard.empty()) return g_edit_clipboard;
                buf.resize(static_cast<size_t>(got));
                return buf;
            }
        }
    }
    return g_edit_clipboard;                            // 退回进程内缓冲
}

// 复制和剪切共用选区提取逻辑。
bool edit_copy_selection(alg_widget widget, const EditBoxState* state) {
    // 密码框不向剪贴板写入选区。
    if (style_flag(widget, ALGUI_STYLE_PASSWORD)) return false;
    const std::string text = widget_text(widget);
    size_t lo = 0, hi = 0;
    edit_range(text, state->caret_bytes, state->anchor_bytes, lo, hi);
    if (lo == hi) return false;                  // 没有选区：不碰剪贴板内容（与 Windows 一致）
    clipboard_put(widget, std::string_view(text).substr(lo, hi - lo));
    return true;
}

/// 粘贴：替换选区，单行只接收剪贴板的首行。
/// 返回插入的字节数（0 = 什么都没插，比如只读或剪贴板为空）。
size_t edit_paste(alg_widget widget, EditBoxState* state, std::string_view text) {
    std::string pasted = clipboard_get(widget);
    if (pasted.empty()) return 0;

    size_t lo = 0, hi = 0;
    edit_range(text, state->caret_bytes, state->anchor_bytes, lo, hi);
    const bool multiline = style_flag(widget, ALGUI_STYLE_MULTILINE) != 0;
    std::string cleaned;
    for (size_t i = 0; i < pasted.size();) {
        const size_t next = next_codepoint(pasted, i);
        const uint32_t cp = decode_codepoint(pasted, i);
        if (!multiline && (cp == '\r' || cp == '\n')) break;
        if (cp == '\r') {
            cleaned.push_back('\n');
            if (next < pasted.size() && pasted[next] == '\n') i = next + 1;
            else i = next;
            continue;
        }
        if (cp == '\n') {
            if (multiline) cleaned.push_back('\n');
        } else if ((multiline && cp == '\t') || (cp >= 0x20u && cp != 0x7Fu)) {
            cleaned.append(pasted, i, next - i);
        }
        i = next;
    }
    if (cleaned.empty()) return 0;
    edit_limit_insertion(widget, text, lo, hi, cleaned);
    if (cleaned.empty()) return 0;

    std::string next_text(text);
    next_text.erase(lo, hi - lo);
    next_text.insert(lo, cleaned);
    // 撤销时恢复被替换区间的原文。
    edit_undo_record(widget, state, static_cast<int32_t>(lo),
                     std::string_view(text).substr(lo, hi - lo), cleaned);
    const bool changed = text.substr(lo, hi - lo) != cleaned;
    alg_widget_set_text(widget, next_text.c_str());
    state->caret_bytes = static_cast<int32_t>(lo + cleaned.size());
    state->anchor_bytes = state->caret_bytes;    // 粘完选区塌陷到插入点之后
    ++state->edits;
    edit_complete_change(widget, state, changed);
    return cleaned.size();
}

/// 删除选区并将光标移至删除点。返回是否删除了文本。
bool edit_delete_selection(alg_widget widget, EditBoxState* state, std::string& text) {
    size_t lo = 0, hi = 0;
    edit_range(text, state->caret_bytes, state->anchor_bytes, lo, hi);
    if (lo == hi) return false;
    // 撤销记录：纯删除（after 为空）。连续退格/Delete 会按位置相邻合并成一条。
    edit_undo_record(widget, state, static_cast<int32_t>(lo),
                     std::string_view(text).substr(lo, hi - lo), std::string_view{});
    text.erase(lo, hi - lo);
    state->caret_bytes = static_cast<int32_t>(lo);
    state->anchor_bytes = state->caret_bytes;
    alg_widget_set_text(widget, text.c_str());
    ++state->edits;
    edit_complete_change(widget, state, true);
    return true;
}

int32_t edit_insert(alg_widget widget, EditBoxState* state, const char* utf8) {
    if (utf8 == nullptr || utf8[0] == '\0') return 0;
    if (style_flag(widget, ALGUI_STYLE_READONLY)) return 1;   // 认领但不动：字符不该跑到别处
    const bool multiline = style_flag(widget, ALGUI_STYLE_MULTILINE) != 0;
    // 数字模式只接受 ASCII 数字。
    const bool digits_only =
        alg_widget_style_number(widget, ALGUI_STYLE_EDIT_DIGITS_ONLY, 0.0f, ALG_STYLE_ANY_STATE) !=
        0.0f;

    // 单行模式过滤控制字符。
    const std::string_view incoming(utf8);
    std::string insert;
    for (size_t i = 0; i < incoming.size();) {
        const size_t next = next_codepoint(incoming, i);
        const uint32_t cp = decode_codepoint(incoming, i);
        if (cp == '\r') {
            // 将 CRLF 和独立的 CR 都规范为 LF。
            if (multiline) insert.push_back('\n');
            if (next < incoming.size() && incoming[next] == '\n') i = next + 1;
            else i = next;
            continue;
        }
        if (cp == '\n') {
            if (multiline) insert.push_back('\n');
        } else if (cp == '\t') {
            // 只有多行模式保留制表符。
            if (multiline) insert.push_back('\t');
        } else if (cp >= 0x20u && cp != 0x7Fu) {
            // 数字模式只接受 ASCII 数字。
            if (digits_only && (cp < '0' || cp > '9')) {
                i = next;
                continue;
            }
            insert.append(incoming.substr(i, next - i));
        }
        i = next;
    }
    if (insert.empty()) return 1;

    // 有一批字符进来了：组字结束（提交就是把未提交内容转为已提交内容）。
    // 放在这里而不是只靠 ALG_WE_IME_CANCEL：Win32 的提交是 WM_IME_CHAR→WM_CHAR
    // （晚于 WM_IME_COMPOSITION），中间隔着几帧，组字串会与刚插入的字重叠显示。
    edit_clear_preedit(widget, state);

    std::string text = widget_text(widget);
    size_t lo = 0, hi = 0;
    edit_range(text, state->caret_bytes, state->anchor_bytes, lo, hi);

    edit_limit_insertion(widget, text, lo, hi, insert);
    if (insert.empty()) return 1;

    // 替换选区只更新一次文档。
    std::string merged = text.substr(0, lo) + insert + text.substr(hi);
    const int32_t caret_clusters = clusters_before(merged, lo + insert.size());
    // 写入前保存被替换区间的偏移和内容，替换选区只产生一条撤销记录。
    edit_undo_record(widget, state, static_cast<int32_t>(lo),
                     std::string_view(text).substr(lo, hi - lo), insert);
    alg_widget_set_text(widget, merged.c_str());
    state->caret_bytes = static_cast<int32_t>(bytes_of_cluster(merged, caret_clusters));
    state->anchor_bytes = state->caret_bytes;   // 插完选区塌陷
    // 打字不是上下键行程：目标列作废（否则向下到短行再打字，再向下会跳到旧列）
    state->goal_x = -1.0f;
    state->goal_caret = -1;
    // 在折行边界输入后，光标停在上一行末尾。
    state->caret_affinity = 0;
    ++state->edits;
    edit_complete_change(widget, state, std::string_view(text).substr(lo, hi - lo) != insert);
    return 1;
}

// 输入法组字状态。

/// 缓存组字文本，截断和光标定位都以字符簇为单位。
void edit_set_preedit(alg_widget widget, EditBoxState* state, const char* text_utf8,
                      int32_t caret_bytes, int32_t flags) {
    const std::string_view in(text_utf8 != nullptr ? text_utf8 : "");
    size_t n = 0;
    while (n < in.size()) {
        const size_t next = cluster_next(in, n);
        if (next > static_cast<size_t>(kEditPreeditCap)) break;   // 再加一个簇就超上限
        n = next;
    }
    std::memcpy(state->preedit, in.data(), n);
    state->preedit[n] = '\0';
    // 某些输入法在组字串删空时只发送空串。
    if (n == 0) {
        edit_clear_preedit(widget, state);
        return;
    }
    state->preedit_len = static_cast<int32_t>(n);
    const int32_t clamped =
        caret_bytes < 0 ? 0 : (caret_bytes > static_cast<int32_t>(n) ? static_cast<int32_t>(n)
                                                                     : caret_bytes);
    state->preedit_caret =
        static_cast<int32_t>(clamp_caret(std::string_view(state->preedit, n),
                                         static_cast<size_t>(clamped)));
    state->preedit_active = 1;
    state->preedit_system_drawn = (flags & ALG_IME_SYSTEM_DRAWN) != 0 ? 1 : 0;
    edit_touch(widget, state);
}

/// 清组字状态（幂等：本来就没在组字时不重绘，免得每次 ENDCOMPOSITION 都白刷一帧）
void edit_clear_preedit(alg_widget widget, EditBoxState* state) {
    if (state->preedit_active == 0 && state->preedit_len == 0) return;
    state->preedit_active = 0;
    state->preedit_system_drawn = 0;
    state->preedit_len = 0;
    state->preedit_caret = 0;
    state->preedit[0] = '\0';
    edit_touch(widget, state);
}

/// 组字期间按退格：删掉串内光标前的一个簇（返回 1 = 认领）。
/// 删空了就等于组字结束（与各输入法的行为一致）。
int32_t edit_preedit_backspace(alg_widget widget, EditBoxState* state) {
    if (state->preedit_active == 0) return 0;
    if (state->preedit_caret <= 0) return 1;      // 处理该键并保留正文
    const std::string_view s(state->preedit, static_cast<size_t>(state->preedit_len));
    const size_t caret = static_cast<size_t>(state->preedit_caret);
    const size_t from = cluster_prev(s, caret);
    std::memmove(state->preedit + from, state->preedit + caret,
                 static_cast<size_t>(state->preedit_len) - caret);
    state->preedit_len -= static_cast<int32_t>(caret - from);
    state->preedit[state->preedit_len] = '\0';
    state->preedit_caret = static_cast<int32_t>(from);
    if (state->preedit_len == 0) {
        state->preedit_active = 0;
        state->preedit_system_drawn = 0;
    }
    edit_touch(widget, state);
    return 1;
}

void edit_move(alg_widget widget, EditBoxState* state, EditMove how, bool word, bool extend) {
    std::string text = widget_text(widget);
    size_t caret = clamp_caret(text, static_cast<size_t>(state->caret_bytes));
    const bool multiline = style_flag(widget, ALGUI_STYLE_MULTILINE) != 0;
    // 垂直移动要宽度表（吸附目标列）—— 只有真用到那些分支时才量，避免每次左右键都白算。
    const std::string display = edit_display_text(widget, text);
    auto widths_now = [&]() -> const auto& { return edit_layout(widget, state, text, display); };
    // 任何非垂直移动都清掉目标列（标准的 goal-column 语义：只有上下键保留它）
    const bool vertical = (how == EditMove::Up || how == EditMove::Down ||
                           how == EditMove::PageUp || how == EditMove::PageDown);
    // 按移动方向确定折行边界的归属。
    if (!vertical) state->goal_x = -1.0f;
    switch (how) {
        case EditMove::Start:
            // 按住 Ctrl 时 Home 和 End 作用于整篇文本。
            caret = word ? 0 : edit_line_boundary(widget, state, text, display, caret, false);
            break;
        case EditMove::End:
            caret = word ? text.size()
                         : edit_line_boundary(widget, state, text, display, caret, true);
            break;
        case EditMove::Up:
        case EditMove::Down: {
            if (!multiline) break;                       // 单行模式忽略上下键
            const int32_t d = (how == EditMove::Up) ? -1 : 1;
            caret = edit_move_vertical(state, widths_now(), caret, d);
            break;
        }
        case EditMove::PageUp:
        case EditMove::PageDown: {
            if (!multiline) break;
            // 翻页时保留一行作为上下文。
            const alg_rect inner = edit_inner_rect(widget);
            const float lh = edit_line_height(widget);
            int32_t page = 1;
            if (lh > 0.0f) page = static_cast<int32_t>(inner.h / lh) - 1;
            if (page < 1) page = 1;
            const int32_t d = (how == EditMove::PageUp) ? -page : page;
            caret = edit_move_vertical(state, widths_now(), caret, d);
            break;
        }
        case EditMove::Back:
            if (caret == 0) break;
            if (word) {
                caret = word_prev_start(text, caret);
            } else if (edit_selected(widget, state) && !extend) {
                // 没按 Shift 时按左键：光标跳到选区左端而不是左移一格
                size_t lo = 0, hi = 0;
                edit_range(text, state->caret_bytes, state->anchor_bytes, lo, hi);
                caret = lo;
            } else {
                caret = cluster_prev(text, caret);
            }
            break;
        case EditMove::Forward:
            if (caret >= text.size()) break;
            if (word) {
                caret = word_next_start(text, caret);
            } else if (edit_selected(widget, state) && !extend) {
                size_t lo = 0, hi = 0;
                edit_range(text, state->caret_bytes, state->anchor_bytes, lo, hi);
                caret = hi;                      // 按右键：跳到选区右端
            } else {
                caret = cluster_next(text, caret);
            }
            break;
    }
    state->caret_bytes = static_cast<int32_t>(caret);
    if (!extend) state->anchor_bytes = state->caret_bytes;
    // 按移动方向确定折行边界的归属。
    state->caret_affinity = (how == EditMove::Down || how == EditMove::PageDown ||
                             how == EditMove::Start) ? 1 : 0;
    edit_touch(widget, state);
    if (state->caret_change) state->caret_change(widget, state->caret_change_user);
}

int32_t edit_key(alg_widget widget, EditBoxState* state, const alg_widget_event_info* info) {
    // 组字期间优先处理退格和 Esc。
    if (state->preedit_active) {
        if (info->key == ALG_KEY_BACKSPACE) return edit_preedit_backspace(widget, state);
        if (info->key == ALG_KEY_ESCAPE) {
            // 清空控件内的组字状态，同时通知输入法取消组字。
            edit_clear_preedit(widget, state);
            if (alg_window win = alg_widget_window(widget)) alg_window_ime_notify(win, 0);
            return 1;
        }
    }
    const bool readonly = style_flag(widget, ALGUI_STYLE_READONLY) != 0;
    const bool multiline = style_flag(widget, ALGUI_STYLE_MULTILINE) != 0;
    std::string text = widget_text(widget);

    // 通过键盘打开上下文菜单。
    {
        // ALG_KEY_MENU 对应 Alt，VK_APPS 才是菜单键。
        // 只响应 VK_APPS、XK_Menu 或 Shift+F10，避免 AltGr 触发菜单。
        const bool apps_key = (info->key == ALG_KEY_NONE) &&
                              (info->key_code == 0x5D /*VK_APPS*/ || info->key_code == 0xFF67 /*XK_Menu*/) &&
                              info->shift == 0 && info->ctrl == 0 && info->alt == 0;
        const bool shift_f10 = (info->key == ALG_KEY_NONE) && (info->shift != 0) &&
                               info->ctrl == 0 && info->alt == 0 &&
                               (info->key_code == 0x79 /*VK_F10*/ || info->key_code == 0xFFC7 /*XK_F10*/);
        if ((apps_key || shift_f10) && state->context_menu != nullptr) {
            state->context_menu(widget, -1.0f, -1.0f, state->context_user);
            return 1;                       // 认领：别让它继续当普通键走
        }
    }

    // Insert 通过现有原生键码到达，保持平台键码及公共 alg_key 枚举原样。
#if defined(_WIN32)
    const bool insert_key = info->key_code == 0x2D;  // VK_INSERT
#else
    const bool insert_key = info->key_code == 0xFF63 || info->key_code == 0xFF9E;  // X11 Insert
#endif
    if (info->key == ALG_KEY_NONE && insert_key && info->alt == 0 &&
        (info->ctrl != 0) != (info->shift != 0)) {
        if (info->ctrl != 0) edit_copy_selection(widget, state);
        else if (!readonly) edit_paste(widget, state, text);
        return 1;
    }

    switch (info->key) {
        case ALG_KEY_LEFT:
            edit_move(widget, state, EditMove::Back, info->ctrl != 0, info->shift != 0);
            return 1;
        case ALG_KEY_RIGHT:
            edit_move(widget, state, EditMove::Forward, info->ctrl != 0, info->shift != 0);
            return 1;
        case ALG_KEY_HOME:
            // 按住 Ctrl 时移动到文档边界，否则移动到行边界。
            edit_move(widget, state, EditMove::Start, info->ctrl != 0, info->shift != 0);
            return 1;
        case ALG_KEY_END:
            edit_move(widget, state, EditMove::End, info->ctrl != 0, info->shift != 0);
            return 1;
        case ALG_KEY_UP:
            edit_move(widget, state, EditMove::Up, false, info->shift != 0);
            return 1;
        case ALG_KEY_DOWN:
            edit_move(widget, state, EditMove::Down, false, info->shift != 0);
            return 1;
        case ALG_KEY_PAGE_UP:
            edit_move(widget, state, EditMove::PageUp, false, info->shift != 0);
            return 1;
        case ALG_KEY_PAGE_DOWN:
            edit_move(widget, state, EditMove::PageDown, false, info->shift != 0);
            return 1;
        case ALG_KEY_BACKSPACE:
        case ALG_KEY_DELETE: {
            if (readonly) return 1;
            const bool del = info->key == ALG_KEY_DELETE;
            if (del && (info->alt != 0 || (info->ctrl != 0 && info->shift != 0))) return 0;
            // Shift+Delete 在有选区时执行剪切。
            if (del && info->shift != 0 && state->anchor_bytes != state->caret_bytes) {
                algui_edit_box_cut(widget);
                return 1;
            }
            if (edit_delete_selection(widget, state, text)) return 1;
            const size_t caret = clamp_caret(text, static_cast<size_t>(state->caret_bytes));
            size_t from = caret;
            size_t to = caret;
            if (!del || info->shift != 0) {
                if (!del && info->ctrl != 0 && info->alt == 0) {
                    from = word_prev_start(text, caret);
                } else {
                    from = cluster_prev(text, caret);
                }
            } else if (info->ctrl == 0) {
                to = cluster_next(text, caret);
            } else if (multiline) {
                to = edit_line_boundary(widget, state, text, edit_display_text(widget, text), caret, true);
            } else {
                to = text.size();
            }
            if (to <= from) return 1;
            edit_undo_record(widget, state, static_cast<int32_t>(from),
                             std::string_view(text).substr(from, to - from), std::string_view{});
            text.erase(from, to - from);
            state->caret_bytes = static_cast<int32_t>(from);
            state->anchor_bytes = state->caret_bytes;
            alg_widget_set_text(widget, text.c_str());
            ++state->edits;
            edit_complete_change(widget, state, true);
            return 1;
        }
        // 消费空格和回车，避免触发窗口的默认按钮。
        case ALG_KEY_ENTER:
            return multiline ? edit_insert(widget, state, "\n") : 1;
        case ALG_KEY_TAB:
            // 多行模式允许插入制表符。
            if (!multiline) return 0;
            return edit_insert(widget, state, "\t");     // 只读时 edit_insert 自己认领不动
        case ALG_KEY_SPACE:
            return 1;
        // 放行 Escape，由窗口清除焦点。
        default:
            return 0;                       // 含 Tab：放行 → 走焦点导航
    }
}

// 字符输入事件中的控制字符对应编辑快捷键。
int32_t edit_control_char(alg_widget widget, EditBoxState* state,
                          const alg_widget_event_info* info) {
    if (info->ctrl == 0 || info->alt != 0) return 0;
    const unsigned char lead = static_cast<unsigned char>(info->text_utf8[0]);
    // 一次输入可能包含多个码点。只检查首字节即可区分 ASCII 控制字符和多字节输入。
    if (lead >= 0x20u) return 0;
    const bool readonly = style_flag(widget, ALGUI_STYLE_READONLY) != 0;

    switch (lead) {
        case 0x01:                                   // Ctrl+A：全选（只读也能全选，便于复制）
            state->anchor_bytes = 0;
            state->caret_bytes = static_cast<int32_t>(widget_text(widget).size());
            edit_touch(widget, state);
            if (state->caret_change) state->caret_change(widget, state->caret_change_user);
            return 1;

        case 0x03:                                   // Ctrl+C：复制选中（没选区 = 空操作）
            edit_copy_selection(widget, state);
            return 1;

        case 0x18: {                                 // Ctrl+X：剪切 = 复制 + 删掉
            if (readonly) return 1;                  // 只读：认领但不改值（Ctrl+C 仍可用）
            if (!edit_copy_selection(widget, state)) return 1;
            std::string text = widget_text(widget);
            edit_delete_selection(widget, state, text);
            return 1;
        }

        case 0x16: {                                 // Ctrl+V：粘贴
            if (readonly) return 1;
            std::string text = widget_text(widget);
            edit_paste(widget, state, text);
            return 1;
        }

        case 0x1A: {                                 // Ctrl+Z（Ctrl+Shift+Z 同码 → 重做）
            if (info->shift != 0) {
                edit_redo(widget, state);
            } else {
                edit_undo(widget, state);
            }
            return 1;                                // 认领：即使没得撤也不能当普通字符插进去
        }
        case 0x19: {                                 // Ctrl+Y：重做
            edit_redo(widget, state);
            return 1;
        }

        default:
            return 0;                                // 其余控制字符（Ctrl+K 之类）不认领
    }
}

} // namespace algui::edit_box
