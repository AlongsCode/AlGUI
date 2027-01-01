// 富文本框控件的字体管理、排版布局、视口/光标几何与绘制实现。
#include "rich_text_ctl_internal.h"
#include "../shared/extras_util.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace algui::rich_text {

namespace {

void rich_paint_text(alg_widget widget, RichTextState* state, alg_canvas* canvas,
                     const alg_rect& inner, alg_color sel_bg, const RichPreeditGeometry& preedit) {
    const std::string& text = state->doc.text();
    const float ox = inner.x;
    const float oy = inner.y - state->viewport.y;
    const int32_t first_line = state->layout.line_index_at_y(state->viewport.y);
    const int32_t last_line = state->layout.line_index_at_y(state->viewport.y + inner.h);
    const float avail_w = inner.w;      // 段落对齐算偏移要用它
    const int32_t slot = edit_slot(widget);
    const float line_h = state->layout.line_height();

    // 先绘制选中背景，再绘制文字。
    if (rich_has_sel(state)) {
        const int32_t smin = rich_sel_min(state);
        const int32_t smax = rich_sel_max(state);
        for (int32_t li = first_line; li <= last_line; ++li) {
            const algrich::RichLine& ln = state->layout.line(li);
            const int32_t a = smin > ln.start ? smin : ln.start;
            const int32_t b = smax < ln.end ? smax : ln.end;
            if (a >= b) continue;
            // 选中背景也需要叠加段落的对齐偏移。
            const float dx = rich_line_align_dx(state, li, avail_w);
            const float shift = li == preedit.line && a >= state->caret ? preedit.width : 0.0f;
            const float x0 = ox + dx + rich_line_x(state, ln, a) + shift;
            float x1 = ox + dx + rich_line_x(state, ln, b) + shift;
            if (x1 <= x0) x1 = x0 + line_h * 0.5f;   // 行尾选中：给个可见块
            const alg_rect r{x0, oy + ln.y, x1 - x0, ln.h};
            alg_canvas_fill_rect(canvas, &r, sel_bg);
        }
    }

    for (int32_t ri = 0; ri < state->doc.run_count(); ++ri) {
        int32_t rs = 0, re = 0;
        state->doc.run_range(ri, &rs, &re);
        if (rs >= re) continue;
        const RichFormat& f = state->doc.run_format(ri);
        const alg_color fg = rich_effective_fg(widget, f, slot);

        const int32_t begin = std::max(first_line, state->layout.line_index_at(rs));
        for (int32_t li = begin; li <= last_line; ++li) {
            const algrich::RichLine& ln = state->layout.line(li);
            if (ln.start >= re) break;
            const int32_t seg_start = std::max(rs, ln.start);
            const int32_t seg_end = std::min(re, ln.end);
            if (seg_start >= seg_end) continue;
            const float line_x = ox + rich_line_align_dx(state, li, avail_w);
            const float y = oy + ln.y + (ln.h - ln.text_h);
            const bool ul = RichFormat::eff_flag(f.underline) != 0;
            const bool so = RichFormat::eff_flag(f.strike) != 0;
            rich_apply_format(widget, state, f);
            const auto draw_text_span = [&](int32_t from, int32_t to, float offset) {
                if (from >= to) return;
                const std::string piece = text.substr(static_cast<size_t>(from),
                                                      static_cast<size_t>(to - from));
                const float x = line_x + rich_line_x(state, ln, from) + offset;
                const alg_rect box{x, y, 1.0e6f, ln.text_h};
                alg_canvas_draw_text(canvas, widget, piece.c_str(), &box, fg, ALG_ALIGN_LEFT,
                                     ALG_VALIGN_TOP);
                if (ul || so) {
                    const float width = rich_line_x(state, ln, to) - rich_line_x(state, ln, from);
                    if (ul) {
                        const alg_rect r{x, y + ln.text_h - 2.0f, width, 1.0f};
                        alg_canvas_fill_rect(canvas, &r, fg);
                    }
                    if (so) {
                        const alg_rect r{x, y + ln.text_h * 0.5f, width, 1.0f};
                        alg_canvas_fill_rect(canvas, &r, fg);
                    }
                }
            };
            const auto draw_span = [&](int32_t from, int32_t to, float offset) {
                const auto& images = state->doc.images();
                auto image = std::lower_bound(images.begin(), images.end(), from,
                    [](const algrich::RichImageRun& run, int32_t at) { return run.start < at; });
                for (; image != images.end() && image->start < to; ++image) {
                    draw_text_span(from, image->start, offset);
                    const auto& asset = *image->image;
                    const float scale = std::min(1.0f, std::max(1.0f, avail_w) / asset.width);
                    const float h = asset.height * scale;
                    const float x = line_x + rich_line_x(state, ln, image->start) + offset;
                    const alg_rect box{x, oy + ln.y + ln.h - h, asset.width * scale, h};
                    const auto cached = state->images.find(&asset);
                    if (cached != state->images.end() && cached->second.handle) {
                        alg_canvas_draw_image(canvas, cached->second.handle, &box, 255);
                    }
                    from = image->start + static_cast<int32_t>(algrich::kInlineObject.size());
                }
                draw_text_span(from, to, offset);
            };

            // Reserve space in the painted line for the uncommitted IME text.
            if (li == preedit.line) {
                const int32_t split = std::clamp(state->caret, seg_start, seg_end);
                draw_span(seg_start, split, 0.0f);
                draw_span(split, seg_end, preedit.width);
            } else {
                draw_span(seg_start, seg_end, 0.0f);
            }
        }
    }
    rich_restore_base_font(widget, state);
}

void rich_paint_caret(alg_widget widget, RichTextState* state, alg_canvas* canvas,
                      const alg_rect& inner, float preedit_advance) {
    if (!state->focused || rich_has_sel(state) ||
        !alg_window_is_active(alg_widget_window(widget))) {
        return;
    }
    const float half = rich_blink_ms(widget);
    if (half > 0.0f && state->caret_phase_ms >= half) return;
    alg_rect caret = rich_caret_geometry(state, inner);
    caret.x += preedit_advance;
    const alg_color color = alg_widget_style_color(widget, ALGUI_STYLE_CARET_COLOR,
                                                   kRichCaret, edit_slot(widget));
    alg_canvas_fill_rect(canvas, &caret, color);
}

RichPreeditGeometry rich_measure_preedit(alg_widget widget, RichTextState* state) {
    if (state->ime_preedit.empty() || (state->ime_flags & ALG_IME_SYSTEM_DRAWN)) return {};
    const alg_window win = alg_widget_window(widget);
    if (!win) return {};

    rich_apply_format(widget, state, rich_insertion_format(state, state->caret));
    const float width =
        alg_window_measure_text(win, widget, state->ime_preedit.c_str(), 1.0e6f).w;
    const std::string prefix = state->ime_preedit.substr(0, static_cast<size_t>(state->ime_caret));
    const float advance = prefix.empty() ? 0.0f
                                         : alg_window_measure_text(win, widget, prefix.c_str(), 1.0e6f).w;
    rich_restore_base_font(widget, state);
    return {rich_caret_line(state), width, advance};
}

void rich_paint_preedit(alg_widget widget, RichTextState* state, alg_canvas* canvas,
                        const alg_rect& inner, const RichPreeditGeometry& preedit) {
    if (preedit.width <= 0.0f) return;
    const alg_rect caret = rich_caret_geometry(state, inner);
    const RichFormat& format = rich_insertion_format(state, state->caret);
    const alg_color fg = rich_effective_fg(widget, format, edit_slot(widget));
    rich_apply_format(widget, state, format);

    const alg_rect box{caret.x, caret.y, 1.0e6f, caret.h};
    alg_canvas_draw_text(canvas, widget, state->ime_preedit.c_str(), &box, fg,
                         ALG_ALIGN_LEFT, ALG_VALIGN_TOP);
    const alg_rect underline{caret.x, caret.y + caret.h - 1.0f, preedit.width, 1.0f};
    alg_canvas_fill_rect(canvas, &underline, fg);
    rich_restore_base_font(widget, state);
}

} // namespace

alg_rect rich_inner_rect(alg_widget widget) {
    const alg_rect body = alg_widget_get_bounds(widget);
    const float px = style_num(widget, ALG_STYLE_PADDING_X, 10.0f);
    const float py = style_num(widget, ALG_STYLE_PADDING_Y, 6.0f);
    return alg_rect{px, py, std::max(1.0f, body.w - px * 2.0f),
                    std::max(1.0f, body.h - py * 2.0f)};
}

void rich_capture_base_font(alg_widget widget, RichTextState* state) {
    const uint32_t rev = alg_widget_style_revision(widget);
    if (rev == state->base_style_rev) return;
    state->base_style_rev = rev;
    state->base_size = style_num(widget, ALG_STYLE_FONT_SIZE, 15.0f);
    state->base_weight =
        static_cast<int32_t>(style_num(widget, ALG_STYLE_FONT_WEIGHT, 400.0f) + 0.5f);
    state->base_italic = style_on(widget, ALG_STYLE_FONT_ITALIC, false) ? 1 : 0;
    const char* fam =
        alg_widget_style_string(widget, ALG_STYLE_FONT_FAMILY, "", ALG_STYLE_ANY_STATE);
    state->base_family = (fam != nullptr && fam[0] != '\0') ? std::string(fam) : std::string();
}

void rich_apply_format(alg_widget widget, RichTextState* state, const RichFormat& f) {
    const float size = (f.font_size == static_cast<float>(algrich::kFormatInherit))
                           ? state->base_size
                           : f.font_size;
    const char* family = f.font_family.empty() ? state->base_family.c_str() : f.font_family.c_str();
    algui_rich_text_set_run_font(widget, size > 0.0f ? size : state->base_size,
                                 algrich::RichFormat::eff_flag(f.bold) ? 700 : state->base_weight,
                                 algrich::RichFormat::eff_flag(f.italic) || state->base_italic != 0,
                                 family);
}

void rich_restore_base_font(alg_widget widget, RichTextState* state) {
    algui_rich_text_set_run_font(widget, state->base_size, state->base_weight,
                                 state->base_italic != 0, state->base_family.c_str());
    state->base_style_rev = alg_widget_style_revision(widget);
}

alg_color rich_effective_fg(alg_widget widget, const RichFormat& f, int32_t slot) {
    if (f.fg.a != 0) return f.fg;
    return alg_widget_style_color(widget, ALG_STYLE_TEXT_COLOR, kRichFg[slot], slot);
}

void rich_ensure_layout(alg_widget widget, RichTextState* state) {
    if (state->base_style_rev != alg_widget_style_revision(widget)) {
        rich_capture_base_font(widget, state);
        state->layout.invalidate();
    }
    const alg_rect inner = rich_inner_rect(widget);
    const float avail = inner.w > 0.0f ? inner.w : 1.0f;
    const bool wrap = true;      // 富文本框默认折行。
    if (state->layout.valid() && state->layout.key_revision == state->doc.revision &&
        state->layout.key_width == avail && state->layout.key_wrap == wrap) {
        return;
    }
    // 测量前启用与实际绘制相同的折行选项。
    alg_widget_set_text_wrap(widget, 1);

    alg_window win = alg_widget_window(widget);
    if (win == 0) {
        state->layout.invalidate();
        return;
    }
    std::unordered_map<std::string_view, alg_size> short_measurements;
    auto measure = [win, widget, &short_measurements](std::string_view text, float max_width,
                                                      float* w, float* h) {
        alg_size size{};
        if (text.size() <= 24) {
            const auto cached = short_measurements.find(text);
            if (cached != short_measurements.end()) {
                size = cached->second;
            } else {
                size = alg_window_measure_text(win, widget, std::string(text).c_str(), max_width);
                short_measurements.emplace(text, size);
            }
        } else {
            size = alg_window_measure_text(win, widget, std::string(text).c_str(), max_width);
        }
        if (w != nullptr) *w = size.w;
        if (h != nullptr) *h = size.h;
    };
    auto line_height = [win, widget]() -> float {
        // 使用汉字测量行高。
        const alg_rect inner2 = rich_inner_rect(widget);
        const float avail2 = inner2.w > 0.0f ? inner2.w : 1.0f;
        const alg_size lh = alg_window_measure_text(win, widget, "\xE6\xB1\x89", avail2);
        if (lh.h > 0.0f) return lh.h;
        return style_num(widget, ALG_STYLE_FONT_SIZE, 15.0f) * 1.4f;
    };
    // 以文本引擎返回的行数决定是否折行。
    auto measure_lines = [win, widget](std::string_view text, float max_width, int32_t* lines,
                                       float* widest) -> bool {
        const std::string buf(text);
        return alg_window_measure_text_lines(win, widget, buf.c_str(), max_width, lines,
                                             widest) == 1;
    };
    // 先应用当前文本段的字体和字号，再测量宽度。
    int32_t measured_format = -1;
    auto prepare = [widget, state, &short_measurements, &measured_format](
                       std::string_view, size_t byte_at) {
        const int32_t format = state->doc.format_index_at(static_cast<int32_t>(byte_at));
        if (format == measured_format) return;
        measured_format = format;
        short_measurements.clear();
        rich_apply_format(widget, state, state->doc.formats()[static_cast<size_t>(format)]);
    };
    std::vector<algrich::RichInlineSize> inline_sizes;
    if (!state->images.empty() || !state->doc.images().empty()) {
        RichImageCache current;
        const alg_engine engine = alg_widget_engine(widget);
        for (const auto& run : state->doc.images()) {
            auto image = state->images.extract(run.image.get());
            if (!image.empty()) current.insert(std::move(image));
            else current.try_emplace(run.image.get(), engine, run.image);
            const float scale = std::min(1.0f, avail / run.image->width);
            inline_sizes.push_back({run.start, run.image->width * scale, run.image->height * scale});
        }
        state->images.swap(current);
    }
    state->layout.rebuild(state->doc.text(), avail, wrap, measure, line_height, measure_lines,
                          prepare, inline_sizes);
    // 量完必须恢复基础排版（绘制路径自己也会按 run 换，但别把状态留脏）
    rich_restore_base_font(widget, state);
    state->layout.key_revision = state->doc.revision;
    state->layout.key_width = avail;
    state->layout.key_wrap = wrap;
}

/// 某一行因为段落对齐要加的 x 偏移（相对内容区左边界）
float rich_line_align_dx(const RichTextState* state, int32_t line_index, float avail_w) {
    const algrich::RichLine& ln = state->layout.line(line_index);
    const algrich::RichParaFormat& pf = state->doc.para_format_at(ln.start);
    const float slack = avail_w - ln.width;
    if (slack <= 0.0f) return 0.0f;              // 行比可用宽还宽（长词/窄控件）时不加偏移
    switch (pf.align) {
        case algrich::RichAlign::Center: return slack * 0.5f;
        case algrich::RichAlign::Right:  return slack;
        default:                         return 0.0f;   // Left 与 Justify
    }
}

/// 光标所在行下标（含折行归属）。
int32_t rich_caret_line(const RichTextState* state) {
    int32_t li = state->layout.line_index_at(state->caret);
    if (state->caret_affinity != 0 && li > 0 && state->layout.line(li).start == state->caret &&
        state->layout.line(li - 1).end == state->caret) {
        li -= 1;
    }
    return li;
}

float rich_blink_ms(alg_widget widget) {
    return std::max(0.0f, style_num(widget, ALGUI_STYLE_CARET_BLINK, 500.0f));
}

void rich_reset_caret_blink(alg_widget widget, RichTextState* state) {
    state->caret_phase_ms = 0.0f;
    const float half = rich_blink_ms(widget);
    if (state->focused && half > 0.0f) {
        alg_widget_request_frame(widget, std::clamp(half, 16.0f, 80.0f));
    }
}

void rich_sync_viewport(alg_widget widget, RichTextState* state, const alg_rect& inner) {
    rich_ensure_layout(widget, state);
    auto& viewport = state->viewport;
    vp_style(widget, viewport);
    viewport.step = state->layout.line_height();
    viewport.set_view(inner.w, inner.h);
    viewport.set_content(inner.w, state->layout.height());
    if (state->reveal_caret && state->layout.valid()) {
        const auto& line = state->layout.line(rich_caret_line(state));
        if (line.y < viewport.y) viewport.y = line.y;
        else if (line.y + line.h > viewport.y + inner.h) viewport.y = line.y + line.h - inner.h;
        state->reveal_caret = false;
        rich_reset_caret_blink(widget, state);
    }
    viewport.clamp();
}

alg_rect rich_caret_geometry(const RichTextState* state, const alg_rect& inner) {
    const int32_t li = rich_caret_line(state);
    const auto& line = state->layout.line(li);
    const float dx = rich_line_align_dx(state, li, inner.w);
    return {inner.x + dx + rich_line_x(state, line, state->caret),
            inner.y + line.y - state->viewport.y, 1.5f, line.h};
}

// 控件局部坐标转换为文档字节偏移。
int32_t rich_pos_at(alg_widget widget, RichTextState* state, float lx, float ly) {
    const alg_rect inner = rich_inner_rect(widget);
    const float rel_y = ly - inner.y + state->viewport.y;
    const int32_t li = state->layout.line_index_at_y(rel_y);
    const float dx = rich_line_align_dx(state, li, inner.w);
    return state->layout.pos_at(lx - inner.x - dx, rel_y);
}

int32_t rich_line_home(const RichTextState* s, int32_t pos) {
    return s->layout.line(s->layout.line_index_at(pos)).start;
}

int32_t rich_line_end(const RichTextState* s, int32_t pos) {
    return s->layout.line(s->layout.line_index_at(pos)).end;
}

int32_t rich_paint(alg_widget widget, RichTextState* state, alg_canvas* canvas) {
    if (canvas == nullptr) return 0;
    rich_settle(widget, state);

    const int32_t slot = edit_slot(widget);
    const alg_rect body = alg_widget_get_bounds(widget);
    const alg_color bg = alg_widget_style_color(widget, ALG_STYLE_BACKGROUND, kRichBg[slot], slot);
    const alg_color border =
        alg_widget_style_color(widget, ALG_STYLE_BORDER_COLOR, kRichBorder[slot], slot);
    const float radius = style_num(widget, ALG_STYLE_BORDER_RADIUS, 6.0f);
    const float border_w = style_num(widget, ALG_STYLE_BORDER_WIDTH, 1.0f);

    alg_canvas_fill_round_rect(canvas, &body, radius, bg);
    if (border_w > 0.0f && border.a > 0) {
        alg_canvas_stroke_round_rect(canvas, &body, radius, border, border_w);
    }

    alg_rect inner = rich_inner_rect(widget);
    rich_sync_viewport(widget, state, inner);
    inner.x += body.x;
    inner.y += body.y;
    const RichPreeditGeometry preedit = rich_measure_preedit(widget, state);
    alg_canvas_push_clip_rect(canvas, &inner);
    rich_paint_text(widget, state, canvas, inner, state->focused ? kRichSelBg : kRichSelBgBlur, preedit);
    rich_paint_preedit(widget, state, canvas, inner, preedit);
    rich_paint_caret(widget, state, canvas, inner, preedit.caret_advance);
    if (state->viewport.needs_v()) {
        const alg_color bar = alg_widget_style_color(widget, ALGUI_STYLE_SCROLLBAR_COLOR,
                                                     alg_color{120, 131, 152, 180}, ALG_STYLE_ANY_STATE);
        state->viewport.paint_bar(canvas, true, inner, bar);
    }
    alg_canvas_pop_clip(canvas);
    return 1;
}

} // namespace algui::rich_text
