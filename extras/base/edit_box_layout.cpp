// 编辑框的布局计算、软折行、光标几何、命中测试与滚动条同步。
#include "edit_box_internal.h"
#include "edit_line.h"
#include "../shared/extras_util.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

namespace algui::edit_box {

namespace {

// A hard line is shaped in isolation. Keep only complete matching lines on either
// side of an edit. Soft wraps may change kerning and passwords have a different
// byte index, so neither uses this shortcut.
struct EditUnchangedRows {
    size_t first = 0, last = std::string_view::npos; // changed slice, in new bytes
    size_t head = 0, tail = 0;                       // reusable widths, in clusters
};

EditUnchangedRows edit_unchanged_rows(const EditBoxState& state, std::string_view next) {
    const std::string_view old = state.layout_cache_display;
    if (old.empty() || next.empty() ||
        state.layout_cache_widths.size() != state.text_clusters.offsets.size()) {
        return {};
    }
    EditUnchangedRows keep;
    const size_t n = std::min(old.size(), next.size());
    size_t match = 0;
    while (match < n && old[match] == next[match]) ++match;
    const size_t newline = match ? next.rfind('\n', match - 1) : std::string_view::npos;
    if (newline != std::string_view::npos) {
        keep.first = newline + 1;
        keep.head = state.text_clusters.before(keep.first);
    }
    size_t suffix = 0;
    while (suffix < n - keep.first &&
           old[old.size() - 1 - suffix] == next[next.size() - 1 - suffix]) {
        ++suffix;
    }
    keep.last = next.find('\n', next.size() - suffix);
    if (keep.last != std::string_view::npos) {
        const size_t start = old.size() - (next.size() - keep.last) + 1;
        keep.tail = state.layout_cache_widths.size() - state.text_clusters.before(start);
    }
    return keep;
}

std::vector<float> edit_cluster_widths(alg_widget widget, const EditBoxState& state,
                                       std::string_view display, EditUnchangedRows keep) {
    const size_t total = state.display_clusters().offsets.size();
    std::vector<float> widths;
    widths.reserve(total);
    const auto& old = state.layout_cache_widths;
    const size_t head_take = std::min(keep.head, old.size());
    widths.insert(widths.end(), old.begin(), old.begin() + head_take);
    const float pad = edit_inner_rect(widget).x;
    const auto changed = display.substr(keep.first, keep.last - keep.first);
    // The editor keeps at most kEditLineCap visual rows, so shaping megabytes of
    // invisible tail is wasted work. Shape a bounded prefix, then pad the remaining
    // cluster widths with the last value (cheap resize, no per-char shaping).
    constexpr size_t kShapeByteBudget = 2u * 1024u * 1024u;
    constexpr size_t kShapeLineBytes = 1024u * 1024u;
    size_t start = 0;
    size_t shaped_bytes = 0;
    int32_t lines_done = 0;
    while (lines_done < kEditLineCap) {
        if (shaped_bytes >= kShapeByteBudget && lines_done > 0) break;
        const size_t nl = changed.find('\n', start);
        const size_t line_len = (nl == std::string_view::npos ? changed.size() : nl) - start;
        size_t take = line_len;
        if (take > kShapeLineBytes) take = kShapeLineBytes;
        if (shaped_bytes < kShapeByteBudget && take > kShapeByteBudget - shaped_bytes) {
            take = kShapeByteBudget - shaped_bytes;
        }
        if (take < line_len) {
            while (take > 0 &&
                   (static_cast<unsigned char>(changed[start + take]) & 0xC0u) == 0x80u) {
                --take;
            }
        }
        const bool trim_cr = (take > 0 && changed[start + take - 1] == '\r');
        const auto line =
            edit_shape_line(widget, changed.substr(start, trim_cr ? (take - 1) : take));
        for (float x : line) widths.push_back(pad + x);
        if (trim_cr) widths.push_back(widths.back());
        shaped_bytes += take;
        ++lines_done;
        if (take < line_len || nl == std::string_view::npos) break;
        start = nl + 1;
    }
    const size_t tail_take = std::min(keep.tail, old.size());
    if (widths.size() + tail_take < total) {
        const float dummy = widths.empty() ? pad : widths.back();
        widths.resize(total - tail_take, dummy);
    }
    if (tail_take > 0) {
        widths.insert(widths.end(), old.end() - tail_take, old.end());
    }
    if (widths.size() > total) widths.resize(total);
    return widths;
}

// 将控件内的横坐标映射到原文的字符簇边界，结果为字节偏移。
size_t edit_bytes_at_x(const EditClusters& clusters, float x, float scroll_x,
                       const std::vector<float>& widths, int32_t c_begin, int32_t c_end,
                       bool sorted = false) {
    if (widths.empty()) return 0;
    const float target = x + scroll_x;      // 换算到"未滚动时"的控件局部坐标
    // 只搜索当前视觉行内的字符簇，以免命中相邻折行。
    if (c_end <= c_begin) return clusters.byte(c_begin);
    if (target <= widths[static_cast<size_t>(c_begin)]) return clusters.byte(c_begin);
    if (target >= widths[static_cast<size_t>(c_end)]) return clusters.byte(c_end);
    // 双向文字的坐标可能回退。只有确认排好序的单行才能用二分查找。
    const auto first = widths.begin() + c_begin + 1;
    const auto last = widths.begin() + c_end + 1;
    const auto right = sorted ? std::upper_bound(first, last, target)
                              : std::find_if(first, last, [target](float pos) { return target < pos; });
    if (right == last) return clusters.byte(c_end);
    const int32_t c = static_cast<int32_t>(right - widths.begin());
    // 取最近的簇边界，正中时优先左侧。
    return target - right[-1] <= *right - target ? clusters.byte(c - 1) : clusters.byte(c);
}

// 软换行将空格和制表符视为空白断点。
bool cluster_is_space(std::string_view s, size_t pos) {
    if (pos >= s.size()) return false;
    return s[pos] == ' ' || s[pos] == '\t';
}

// 中日韩文字与全角标点允许在字边界直接折行，避免中英混排时整段退回早前的西文空格。
bool cluster_is_cjk_breakable(std::string_view s, size_t pos) {
    if (pos >= s.size()) return false;
    const uint32_t cp = decode_codepoint(s, pos);
    return (cp >= 0x2E80u && cp <= 0x9FFFu) ||
           (cp >= 0xAC00u && cp <= 0xD7AFu) ||
           (cp >= 0xF900u && cp <= 0xFAFFu) ||
           (cp >= 0xFF00u && cp <= 0xFFEFu) ||
           (cp >= 0x20000u && cp <= 0x2FA1Fu);
}

// 根据原文和可用宽度重建视觉行表。
void edit_rebuild_lines(alg_widget widget, EditBoxState* state, std::string_view text,
                        const std::vector<float>& widths) {
    const alg_rect inner = edit_text_inner_rect(widget);
    const bool multiline = style_flag(widget, ALGUI_STYLE_MULTILINE) != 0;
    // 仅在启用折行的多行模式下执行软折行。
    const bool wrap = multiline && style_flag(widget, ALGUI_STYLE_WORD_WRAP) != 0;
    const float avail_w = inner.w;

    state->lines.clear();
    state->line_count = 0;
    state->lines_wrap = wrap ? 1 : 0;

    // 先按换行符分段，再分别执行软折行。
    const int32_t total_bytes = static_cast<int32_t>(text.size());
    int32_t hard_start = 0;
    bool overflow = false;
    for (;;) {
        int32_t hard_end = hard_start;
        while (hard_end < total_bytes && text[static_cast<size_t>(hard_end)] != '\n') ++hard_end;
        const bool has_newline = hard_end < total_bytes;
        const int32_t vis_end =
            (hard_end > hard_start && text[static_cast<size_t>(hard_end - 1)] == '\r')
                ? (hard_end - 1)
                : hard_end;
        int32_t row_start = hard_start;
        for (;;) {
            const int32_t row_end =
                wrap ? edit_wrap_row(text, state->text_clusters, widths, row_start, avail_w, vis_end)
                     : vis_end;
            EditLine line;
            line.start = row_start;
            line.end = row_end;
            line.wrapped = wrap && row_end < vis_end;
            if (static_cast<int32_t>(state->lines.size()) < kEditLineCap) {
                state->lines.push_back(line);
            } else {
                overflow = true;                 // 行数超上限：只保留前 kEditLineCap 行
                break;
            }
            if (row_end >= vis_end) break;
            row_start = row_end;
        }
        if (overflow || !has_newline) break;
        hard_start = hard_end + 1;               // 跳过 \n
        if (hard_start >= total_bytes) {
            // 末尾的换行符会产生一个可编辑空行。
            if (static_cast<int32_t>(state->lines.size()) < kEditLineCap) {
                EditLine tail;
                tail.start = hard_start;
                tail.end = hard_start;
                state->lines.push_back(tail);
            }
            break;
        }
    }
    if (state->lines.empty()) {                  // 空文本时仍保留至少一行
        state->lines.push_back(EditLine{});
    }
    state->line_count = static_cast<int32_t>(state->lines.size());
}

std::vector<float> edit_layout_uncached(alg_widget widget, EditBoxState* state, std::string_view text,
                                        std::string_view display, EditUnchangedRows keep) {
    auto widths = edit_cluster_widths(widget, *state, display, keep);
    edit_rebuild_lines(widget, state, text, widths);
    if (!state->lines_wrap) return widths;

    // 视觉行可能在字形段内部换行。按实际切片重新排版，使字距和连字边界与绘制一致。
    // 大文本最多会产生 kEditLineCap(4096) 个软折行，逐行 DirectWrite 整形要数秒；
    // 超过阈值直接沿用硬行宽度表（绘制仍按实际切片出字形），避免打开时卡顿。
    constexpr size_t kSkipRowReshapeBytes = 256u * 1024u;
    if (text.size() > kSkipRowReshapeBytes) return widths;
    for (int32_t i = 0; i < state->line_count; ++i) {
        const EditLine& row = state->lines[i];
        // 未被软折行切开的整条硬行：簇宽表本来就是按整行整形的，无需二次整形
        const bool starts_hard =
            row.start == 0 ||
            (row.start > 0 && static_cast<size_t>(row.start) <= text.size() &&
             text[static_cast<size_t>(row.start) - 1] == '\n');
        if (starts_hard && !row.wrapped) continue;
        const int32_t first = state->text_clusters.before(static_cast<size_t>(row.start));
        const int32_t last = state->text_clusters.before(static_cast<size_t>(row.end));
        const size_t start = state->display_clusters().byte(first);
        const size_t end = state->display_clusters().byte(last);
        const auto shaped = edit_shape_line(widget, display.substr(start, end - start));
        const float base = widths[static_cast<size_t>(first)];
        for (size_t n = 0; n < shaped.size(); ++n) {
            widths[static_cast<size_t>(first) + n] = base + shaped[n];
        }
    }
    return widths;
}

/// 某个"该行内的相对 x"对应的簇边界（吸附到最近的边界）。
///
/// 行表和返回值用原文字节坐标。掩码与原文按簇一一对应，宽度表按簇号读取。
/// 候选是含行尾在内的 n+1 个边界，保证竖向移动能落在短行末尾。
size_t edit_cluster_at_rel_x(const EditClusters& clusters, const std::vector<float>& widths,
                             int32_t row_start, int32_t row_end, float rel_x) {
    if (row_end <= row_start) return static_cast<size_t>(row_start);
    const int32_t base_c = clusters.before(static_cast<size_t>(row_start));
    // 行尾是开区间端点。查找最近边界时也要比较这个端点。
    const int32_t end_c = clusters.before(static_cast<size_t>(row_end));
    if (base_c >= end_c || base_c >= static_cast<int32_t>(widths.size())) {
        return static_cast<size_t>(row_end);
    }
    const float origin = widths[static_cast<size_t>(base_c)];
    const int32_t last = end_c < static_cast<int32_t>(widths.size())
                             ? end_c
                             : static_cast<int32_t>(widths.size()) - 1;
    float best_d = -1.0f;
    size_t best = static_cast<size_t>(row_start);
    for (int32_t c = base_c; c <= last; ++c) {
        const float x = widths[static_cast<size_t>(c)] - origin;   // 行内相对 x
        const float d = x >= rel_x ? x - rel_x : rel_x - x;
        if (best_d < 0.0f || d < best_d) {
            best_d = d;
            // c 是簇号；要返回的是真文本上的字节偏移
            best = (c >= end_c) ? static_cast<size_t>(row_end) : clusters.byte(c);
        }
    }
    return best;
}

} // namespace

bool edit_is_search_mode(alg_widget widget) {
    return alg_widget_style_number(widget, ALGUI_STYLE_SEARCH_MODE, 0.0f,
                                   ALG_STYLE_ANY_STATE) > 0.5f &&
           alg_widget_style_number(widget, ALGUI_STYLE_MULTILINE, 0.0f,
                                   ALG_STYLE_ANY_STATE) == 0.0f;
}

bool edit_clear_available(alg_widget widget) {
    if (!edit_is_search_mode(widget)) return false;
    if (alg_widget_style_number(widget, ALGUI_STYLE_READONLY, 0.0f,
                                ALG_STYLE_ANY_STATE) != 0.0f) {
        return false;
    }
    if (alg_widget_get_state(widget) == ALG_STATE_DISABLED) return false;
    const char* t = alg_widget_get_text(widget);
    return t != nullptr && t[0] != '\0';
}

alg_rect edit_clear_button_rect(alg_widget widget) {
    const alg_rect body = alg_widget_get_bounds(widget);
    const float pad_x = edit_pad_x(widget);
    const float sz = clamp_float(body.h - 6.0f, 14.0f, 16.0f);
    const float right_margin = clamp_float(pad_x * 0.55f, 3.0f, 6.0f);
    const float x = body.w - right_margin - sz;
    const float y = (body.h - sz) * 0.5f;
    return alg_rect{x, y, sz, sz};
}

bool edit_hit_clear_button(alg_widget widget, float x, float y) {
    if (!edit_clear_available(widget)) return false;
    const alg_rect r = edit_clear_button_rect(widget);
    return x >= r.x - 2.0f && x <= r.x + r.w + 2.0f &&
           y >= r.y - 2.0f && y <= r.y + r.h + 2.0f;
}

void edit_sync_clear_target(alg_widget widget, EditBoxState* state) {
    const float want = edit_clear_available(widget) ? 1.0f : 0.0f;
    if (state->clear_spring.target != want) {
        alg_spring_set_target(&state->clear_spring, want);
        alg_widget_request_frame(widget, 16.0f);
    }
}

void edit_invalidate_halo(alg_widget widget, float margin_x, float margin_y) {
    const alg_rect b = alg_widget_get_bounds(widget);
    const alg_rect expanded{-margin_x, -margin_y, b.w + margin_x * 2.0f, b.h + margin_y * 2.0f};
    alg_widget_invalidate_rect(widget, &expanded);
}

// 行高取字体度量值，单位为像素。
float edit_line_height(alg_widget widget) {
    const alg_size size =
        alg_window_measure_text(alg_widget_window(widget), widget, "\xE6\xB1\x86", 1.0e6f);
    float h = size.h;
    if (!(h > 0.0f)) {
        // 无法获取字体度量时按字号 × 1.4 估算经验行距（避免行高算成 0，
        // 否则所有按行算的 y 都会叠在同一个位置）
        const float font_size = alg_widget_style_number(widget, ALG_STYLE_FONT_SIZE, 13.0f,
                                                        ALG_STYLE_ANY_STATE);
        h = font_size * 1.4f;
    }
    return h > 1.0f ? h : 1.0f;
}

// 返回扣除内边距后的控件局部矩形。
alg_rect edit_inner_rect(alg_widget widget) {
    const alg_rect body = alg_widget_get_bounds(widget);
    const float pad_x = edit_pad_x(widget);
    float pad_y = edit_pad_y(widget);
    const bool multiline =
        alg_widget_style_number(widget, ALGUI_STYLE_MULTILINE, 0.0f, ALG_STYLE_ANY_STATE) != 0.0f;
    if (!multiline && body.h > 2.0f) {
        // 单行文字垂直居中，避免内边距挤占字体需要的高度。
        const float border_w =
            alg_widget_style_number(widget, ALG_STYLE_BORDER_WIDTH, 1.0f, ALG_STYLE_ANY_STATE);
        const float min_pad_y = std::max(1.0f, border_w);
        const float need_h = edit_line_height(widget) + 2.0f;
        const float max_pad_y = std::max(min_pad_y, (body.h - need_h) * 0.5f);
        if (pad_y > max_pad_y) pad_y = max_pad_y;
    }
    float left_inset = pad_x;
    float right_inset = pad_x;
    if (edit_is_search_mode(widget)) {
        left_inset = pad_x + 16.0f;
        const auto* st = edit_state_const_of(widget);
        const bool reserve_clear =
            edit_clear_available(widget) || (st != nullptr && st->clear_spring.value > 0.05f);
        if (reserve_clear) {
            right_inset = pad_x + 18.0f;
        }
    }
    alg_rect inner{left_inset, pad_y, body.w - left_inset - right_inset, body.h - pad_y * 2.0f};
    if (inner.w < 1.0f) inner.w = 1.0f;
    if (inner.h < 1.0f) inner.h = 1.0f;
    return inner;
}

alg_rect edit_text_inner_rect(alg_widget widget) {
    alg_rect inner = edit_inner_rect(widget);
    const bool multiline =
        alg_widget_style_number(widget, ALGUI_STYLE_MULTILINE, 0.0f, ALG_STYLE_ANY_STATE) != 0.0f;
    if (multiline) inner.w = std::max(1.0f, inner.w - kEditVScrollGutter);
    return inner;
}

// 密码模式下每个字符簇显示一个掩码符号。
// 测量和命中使用显示串，编辑使用原文，两者共享字符簇下标。
std::string edit_display_text(alg_widget widget, std::string_view text) {
    if (style_flag(widget, ALGUI_STYLE_PASSWORD) == 0) return std::string(text);
    std::string masked;
    masked.reserve(text.size());
    for (size_t pos = 0; pos < text.size(); pos = cluster_next(text, pos)) {
        masked += text[pos] == '\n' ? "\n" : kMaskGlyph;
    }
    return masked;
}

// 按可用像素宽度确定视觉行末尾。返回下一行起点的字节偏移，断点必须位于字符簇边界。
int32_t edit_wrap_row(std::string_view text, const EditClusters& clusters,
                      const std::vector<float>& widths, int32_t line_start,
                      float avail_w, int32_t hard_end) {
    if (line_start >= hard_end) return hard_end;
    const int32_t base_cluster = clusters.before(static_cast<size_t>(line_start));
    const float base_x = widths[static_cast<size_t>(base_cluster)];
    const int32_t hard_cluster = clusters.before(static_cast<size_t>(hard_end));
    // 按宽度贪心：能放下就继续放。last_fit = 最后一个放得下的簇边界。
    int32_t last_fit = line_start;
    int32_t last_break = -1;          ///< 最后经过的可断点位置（空白或 CJK 字符之后）
    int32_t c = base_cluster;
    while (c < hard_cluster) {
        const float x = widths[static_cast<size_t>(c) + 1] - base_x;
        if (x > avail_w && c > base_cluster) break;    // 放不下了（至少放一个，见下）
        const int32_t cur_byte = clusters.byte(c);
        last_fit = clusters.byte(c + 1);
        // 记录可断点：空白或 CJK 字符之后（折行时保留在当前行尾）
        if (cluster_is_space(text, static_cast<size_t>(cur_byte)) ||
            cluster_is_cjk_breakable(text, static_cast<size_t>(cur_byte))) {
            last_break = last_fit;
        }
        ++c;
    }
    if (last_fit >= hard_end) return hard_end;         // 整个硬行都放得下：不用折
    // 一个都放不下（超长的第一个簇）→ 至少要放一个，否则死循环
    if (last_fit <= line_start) {
        const int32_t one = clusters.byte(base_cluster + 1);
        return one < hard_end ? one : hard_end;
    }
    // 断点两侧都不是空白/CJK 时才回退到词边界（不在西文词中间断行）
    const bool break_right = cluster_is_space(text, static_cast<size_t>(last_fit)) ||
                             cluster_is_cjk_breakable(text, static_cast<size_t>(last_fit));
    const size_t before = cluster_prev(text, static_cast<size_t>(last_fit));
    const bool break_left = cluster_is_space(text, before) ||
                            cluster_is_cjk_breakable(text, before);
    if (!break_right && !break_left) {
        if (last_break > line_start && last_break < last_fit) return last_break;
        // 只找本行内的词头。长单词硬切时不必回扫前面已经排好的行。
        const auto row = text.substr(line_start, last_fit - line_start);
        const int32_t word = line_start + static_cast<int32_t>(word_prev_start(row, row.size()));
        // 找不到词边界（一个词比一整行还宽）→ 保持宽度位置硬切
        if (word > line_start && word < last_fit) return word;
    }
    return last_fit;
}

const std::vector<float>& edit_layout(alg_widget widget, EditBoxState* state, std::string_view text,
                                      std::string_view display) {
    const alg_rect inner = edit_inner_rect(widget);
    const int32_t flags = (style_flag(widget, ALGUI_STYLE_MULTILINE) ? 1 : 0) |
                          (style_flag(widget, ALGUI_STYLE_WORD_WRAP) ? 2 : 0) |
                          (style_flag(widget, ALGUI_STYLE_PASSWORD) ? 4 : 0) |
                          (edit_is_search_mode(widget) ? 8 : 0);
    // 测量固定字符串的宽高以识别字体变化。
    const alg_size probe =
        alg_window_measure_text(alg_widget_window(widget), widget, "\xE6\xB1\x86W", 1.0e6f);
    const auto number = [widget](const char* key) {
        return alg_widget_style_number(widget, key, 0, ALG_STYLE_ANY_STATE);
    };
    const char* family =
        alg_widget_style_string(widget, ALG_STYLE_FONT_FAMILY, "", ALG_STYLE_ANY_STATE);
    EditFontKey font_key{family ? family : "", number(ALG_STYLE_FONT_SIZE),
                         number(ALG_STYLE_FONT_WEIGHT), number(ALG_STYLE_FONT_ITALIC),
                         probe.w, probe.h, inner.x};
    // 相同的掩码可能对应不同的 UTF-8 边界。只比较偏移，不在布局里留存明文。
    // 掩码折行还取决于原文的空格、制表符，不能只按圆点串命中。
    const bool password = (flags & 4) != 0;
    const uint64_t text_rev = alg_widget_text_revision(widget);
    const bool large_text = text.size() > 256u * 1024u;
    const float layout_w = edit_text_inner_rect(widget).w;
    EditClusters raw;
    if (password) raw.build(text);
    const bool reusable = !password ||
                          ((flags & 3) != 3 && raw.offsets == state->text_clusters.offsets);
    const bool compatible = reusable && state->layout_cache_flags == flags &&
                            state->layout_cache_w == layout_w &&
                            state->layout_cache_font == font_key;

    // 大文本拖动窗口改宽度：只重算折行表，簇表/簇宽表/显示串缓存全部复用。
    const bool large_shape_ok = large_text && reusable &&
                                state->layout_cache_flags == flags &&
                                state->layout_cache_font == font_key &&
                                state->layout_cache_text_rev_valid &&
                                state->layout_cache_text_rev == text_rev &&
                                !state->layout_cache_widths.empty();
    if (large_shape_ok) {
        if (state->layout_cache_w != layout_w) {
            edit_rebuild_lines(widget, state, text, state->layout_cache_widths);
            state->layout_cache_w = layout_w;
        }
        return state->layout_cache_widths;
    }

    const bool cache_hit = compatible &&
        (large_text ? (state->layout_cache_text_rev_valid &&
                       state->layout_cache_text_rev == text_rev)
                    : (state->layout_cache_display == display));
    if (cache_hit) {
        return state->layout_cache_widths;
    }
    const auto keep = (!large_text && compatible && (flags & 7) == 1)
                          ? edit_unchanged_rows(*state, display)
                          : EditUnchangedRows{};
    // Publish the key only after the entire layout has been replaced.
    state->layout_cache_flags = -1;
    if (password) {
        state->text_clusters = std::move(raw);
        state->mask_clusters.build(display);
        state->clusters_text_rev_valid = false;
    } else if (!state->clusters_text_rev_valid || state->clusters_text_rev != text_rev) {
        state->text_clusters.build(text);
        state->mask_clusters.offsets.clear();
        state->clusters_text_rev = text_rev;
        state->clusters_text_rev_valid = true;
    } else {
        state->mask_clusters.offsets.clear();
    }
    state->layout_cache_widths = edit_layout_uncached(widget, state, text, display, keep);
    if (large_text) {
        std::string().swap(state->layout_cache_display);
    } else {
        state->layout_cache_display.assign(display.data(), display.size());
    }
    state->layout_cache_w = layout_w;
    state->layout_cache_font = std::move(font_key);
    state->layout_cache_text_rev = text_rev;
    state->layout_cache_text_rev_valid = true;
    state->single_line_sorted = !(flags & 1) &&
        std::is_sorted(state->layout_cache_widths.begin(), state->layout_cache_widths.end());
    state->layout_cache_flags = flags;
    return state->layout_cache_widths;
}

// No display-string copy for unmasked text. Only the layout owns a snapshot.
const std::vector<float>& edit_layout(alg_widget widget, EditBoxState* state, std::string_view text) {
    if (style_flag(widget, ALGUI_STYLE_PASSWORD)) {
        return edit_layout(widget, state, text, edit_display_text(widget, text));
    }
    return edit_layout(widget, state, text, text);
}

// 视觉行按起始字节排序，可以二分查找。
int32_t edit_line_of(const EditBoxState* state, int32_t at) {
    if (state->line_count <= 0) return 0;
    int32_t lo = 0, hi = state->line_count - 1, best = 0;
    while (lo <= hi) {
        const int32_t mid = lo + (hi - lo) / 2;
        if (state->lines[mid].start <= at) {
            best = mid;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return best;
}

// 软折行边界处根据插入符归属选择视觉行。
int32_t edit_caret_line(const EditBoxState* state, int32_t at) {
    const int32_t line = edit_line_of(state, at);
    if (line > 0 && state->lines[line].start == at && state->lines[line - 1].wrapped != 0 &&
        state->lines[line - 1].end == at) {
        // 同一个字节、两种画法：按 caret_affinity（由动作盖章）选一个
        return state->caret_affinity != 0 ? line : line - 1;
    }
    return line;
}

/// 光标当前的行内相对 x（相对该视觉行的行首，可为 0 = 贴行首）。
///
/// caret 和行首都要通过原文的簇号查显示串宽度，密码模式下两者字节偏移不同。
float edit_caret_rel_x(EditBoxState* state, const std::vector<float>& widths, size_t caret) {
    const int32_t line = edit_caret_line(state, static_cast<int32_t>(caret));
    const int32_t first = state->text_clusters.before(static_cast<size_t>(state->lines[line].start));
    const int32_t at = state->text_clusters.before(caret);
    return widths[static_cast<size_t>(at)] - widths[static_cast<size_t>(first)];
}

// 把局部坐标映射到原文中的字符簇边界。
size_t edit_bytes_at_xy(alg_widget widget, EditBoxState* state, float x,
                        float y, float scroll_x, const std::vector<float>& widths) {
    // 单行文本无需查找视觉行，起点和基础横坐标均为零。
    if (style_flag(widget, ALGUI_STYLE_MULTILINE) == 0) {
        return edit_bytes_at_x(state->text_clusters, x, scroll_x, widths, 0,
                               state->text_clusters.count(), state->single_line_sorted);
    }
    if (state->line_count <= 0) return 0;
    const alg_rect inner = edit_inner_rect(widget);
    const float line_h = edit_line_height(widget);
    // y → 视觉行（再加垂直滚动；支持触屏滑动后的小数行偏移）。负 y 自然落到第 0 行。
    const float local_y = y - inner.y;
    int32_t line = static_cast<int32_t>(std::floor(local_y / line_h + state->scroll_y));
    if (line < 0) line = 0;
    if (line >= state->line_count) line = state->line_count - 1;
    const int32_t row_start = state->lines[line].start;
    const int32_t row_end = state->lines[line].end;
    // 把行表中的起止字节偏移换算为簇下标。
    const int32_t base_c = state->text_clusters.before(static_cast<size_t>(row_start));
    const int32_t end_c = state->text_clusters.before(static_cast<size_t>(row_end));
    // 宽度表只在硬换行处归零，软折行需要扣除行首的累计宽度。
    const float origin = widths[static_cast<size_t>(base_c)];
    return edit_bytes_at_x(state->text_clusters, x + origin - inner.x, scroll_x, widths, base_c, end_c);
}

// 只调整水平滚动偏移，使插入符可见。
void edit_ensure_caret_visible(alg_widget widget, EditBoxState* state, std::string_view text,
                               std::string_view /*display*/, const std::vector<float>& widths) {
    // 折行与横向滚动互斥（edit_rebuild_lines 里同一条规则）：开了 word-wrap 之后
    // 每一行都不会超过可用宽度，横向滚动必须恒为 0。不早点返回的话，下面那句
    // "上界 = 整串宽度"会用到最后一行的右边界而算出一个假的 overflow，把整段文字推离左边。
    if (style_flag(widget, ALGUI_STYLE_MULTILINE) != 0 &&
        style_flag(widget, ALGUI_STYLE_WORD_WRAP) != 0) {
        state->scroll_x = 0.0f;
        return;
    }
    const alg_rect inner = edit_text_inner_rect(widget);
    const size_t caret = clamp_caret(text, static_cast<size_t>(state->caret_bytes));
    const int32_t caret_cluster = state->text_clusters.before(caret);
    const float caret_x = widths[static_cast<size_t>(caret_cluster)] - state->scroll_x;
    const float right_limit = inner.x + inner.w - 1.5f;
    if (caret_x > right_limit) state->scroll_x += caret_x - right_limit;
    if (caret_x < inner.x) state->scroll_x -= inner.x - caret_x;
    // 文本较短时靠左，滚动时不越过行尾。
    float text_w = widths.empty() ? 0.0f : widths.back();
    if (state->line_count > 0) {
        float widest = 0.0f;
        for (int32_t i = 0; i < state->line_count; ++i) {
            const int32_t a = state->text_clusters.before(static_cast<size_t>(state->lines[i].start));
            const int32_t b = state->text_clusters.before(static_cast<size_t>(state->lines[i].end));
            const float row_w = widths[static_cast<size_t>(b)] - widths[static_cast<size_t>(a)];
            if (row_w > widest) widest = row_w;
        }
        text_w = inner.x + widest;
    }
    const float overflow = text_w + 1.5f - inner.w;
    if (state->scroll_x > overflow) state->scroll_x = overflow;
    if (state->scroll_x < 0.0f) state->scroll_x = 0.0f;
}

/// 垂直移动 delta 个视觉行，按 goal_x 吸附到目标行的最近簇边界。
/// 返回新的光标偏移。
size_t edit_move_vertical(EditBoxState* state, const std::vector<float>& widths,
                          size_t caret, int32_t delta) {
    // 软折行边界处按当前插入符的归属定位。
    const int32_t line = edit_caret_line(state, static_cast<int32_t>(caret));
    int32_t target = line + delta;
    if (target < 0) target = 0;
    if (target >= state->line_count) target = state->line_count - 1;
    // 连续上下移动时沿用最初的目标列。
    if (state->goal_x < 0.0f || state->goal_caret != static_cast<int32_t>(caret)) {
        state->goal_x = edit_caret_rel_x(state, widths, caret);   // 记下当前列
        state->goal_caret = static_cast<int32_t>(caret);
    }
    // 到首行或末行后不再越界。
    if (target == line) return caret;
    const size_t moved = edit_cluster_at_rel_x(state->text_clusters, widths, state->lines[target].start,
                                               state->lines[target].end, state->goal_x);
    // 目标列跟着新的光标走：下一次垂直移动仍然属于同一次上下键行程
    state->goal_caret = static_cast<int32_t>(moved);
    return moved;
}

/// Ctrl+Home / Ctrl+End 之外的 Home/End：多行下是本视觉行的行首/行尾；
/// 单行下退化成整串首/尾（单行只有一行，两者等价）。
size_t edit_line_boundary(alg_widget widget, EditBoxState* state, std::string_view text,
                          std::string_view display, size_t caret, bool end) {
    edit_layout(widget, state, text, display);
    const EditLine& row = state->lines[edit_caret_line(state, static_cast<int32_t>(caret))];
    return static_cast<size_t>(end ? row.end : row.start);
}

/// 视口 ← 滚动真值（每次动条之前调一次）。scroll_y 是唯一的真值，vp 只是它的像 ——
/// 每次从 scroll_y 换算 vp.y，避免维护两份滚动状态。
void edit_bar_sync(alg_widget widget, EditBoxState* state, const alg_rect& inner) {
    const float lh = edit_line_height(widget);
    vp_style(widget, state->vp);
    state->vp.set_view(inner.w, inner.h);
    state->vp.set_content(inner.w, static_cast<float>(state->line_count) * lh);
    state->vp.y = state->scroll_y * lh;
    state->vp.clamp();
}

/// 视口 → 滚动真值（拖条 / 翻页 / 箭头之后写回；夹在 [0, line_count - rows_visible]）。
void edit_bar_to_scroll(alg_widget widget, EditBoxState* state) {
    const float lh = edit_line_height(widget);
    if (lh <= 0.0f) return;
    int32_t line = static_cast<int32_t>(state->vp.y / lh + 0.5f);
    const alg_rect inner = edit_inner_rect(widget);
    const int32_t rows = static_cast<int32_t>(inner.h / lh);
    const int32_t max_line = state->line_count - (rows > 0 ? rows : 1);
    if (line < 0 || max_line < 0) line = 0;
    else if (line > max_line) line = max_line;
    if (static_cast<float>(line) != state->scroll_y) {
        state->scroll_y = static_cast<float>(line);
        alg_widget_invalidate(widget);
    }
}

/// 视口 → 滚动真值（触屏平移/惯性滚动保留小数行偏移，确保低速慢滑逐像素平滑）。
void edit_pan_to_scroll(alg_widget widget, EditBoxState* state) {
    const float lh = edit_line_height(widget);
    if (lh <= 0.0f) return;
    const float max_scroll = state->vp.max_y() / lh;
    float next = state->vp.y / lh;
    if (next < 0.0f || max_scroll <= 0.0f) next = 0.0f;
    else if (next > max_scroll) next = max_scroll;
    state->caret_follow = 0;
    if (next != state->scroll_y) {
        state->scroll_y = next;
        alg_widget_invalidate(widget);
    }
}

// 滚动条命中优先于文本选择。
int32_t edit_bar_press(alg_widget widget, EditBoxState* state, float x, float y) {
    if (style_flag(widget, ALGUI_STYLE_MULTILINE) == 0) return 0;
    const alg_rect inner = edit_inner_rect(widget);
    edit_bar_sync(widget, state, inner);
    if (!state->vp.needs_v()) return 0;
    alg_rect thumb{};
    const int32_t hit = state->vp.hit_bar(true, inner, x, y, &thumb);
    if (hit == algui::extras::kVpHitThumb) {
        state->vp.begin_drag(1, y);
        return 1;
    }
    if (hit == algui::extras::kVpHitTrack) {
        state->vp.press_track(true, y > thumb.y ? 1 : -1);
        edit_bar_to_scroll(widget, state);
        return 1;
    }
    if (hit == algui::extras::kVpHitArrowBack || hit == algui::extras::kVpHitArrowFwd) {
        state->vp.press_arrow(true, hit == algui::extras::kVpHitArrowFwd ? 1 : -1);
        state->vp.set_hot(true);
        state->vp.poke();
        edit_bar_to_scroll(widget, state);
        alg_widget_request_frame(widget, 8.0f);   // 箭头的按住重复靠帧时钟（不新开定时器）
        return 1;
    }
    return 0;
}

} // namespace algui::edit_box
