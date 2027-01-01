// 控制台日志行、气泡消息、字符级选区高亮、链接与悬停提示框的绘制实现。
#include "console_internal.h"
#include "shared/extras_util.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace algui::console {

namespace {

/// 级别 → 正文色（NORMAL 用控件的 text-color）
alg_color console_level_color(alg_widget self, int32_t level, int32_t state) {
    const alg_color base =
        alg_widget_style_color(self, ALG_STYLE_TEXT_COLOR, alg_color{220, 224, 232, 255}, state);
    switch (level) {
        case ALG_CONSOLE_INFO:
            return alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_INFO_FG,
                                          alg_color{110, 155, 255, 255}, state);
        case ALG_CONSOLE_WARN:
            return alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_WARN_FG,
                                          alg_color{224, 163, 60, 255}, state);
        case ALG_CONSOLE_ERROR:
            return alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_ERROR_FG,
                                          alg_color{229, 72, 77, 255}, state);
        default:
            return base;
    }
}

/// 日志行字符级选区的背景高亮（先铺底再画文字）。只覆盖被选中的字符范围。
void console_paint_char_selection(alg_canvas* canvas, alg_widget self, const ConsoleState& s,
                                  int32_t index, const alg_rect& row_rect, float wrap_w, float text_x,
                                  std::string_view body, alg_color sc) {
    if (sc.a == 0) return;
    int32_t lo_row = 0, lo_off = 0, hi_row = 0, hi_off = 0;
    if (!console_sel_get(s, &lo_row, &lo_off, &hi_row, &hi_off)) return;
    if (index < lo_row || index > hi_row) return;
    int32_t begin = index == lo_row ? lo_off : 0;
    int32_t end = index == hi_row ? hi_off : static_cast<int32_t>(body.size());
    begin = console_clamp_off(body, begin);
    end = console_clamp_off(body, end);
    if (begin >= end) return;
    const std::vector<ConsoleTextLine> lines = console_text_lines(canvas, self, body, wrap_w);
    if (lines.empty()) return;
    float text_lh = 0.0f;
    const int32_t engine_lines = console_wrapped_lines(canvas, self, body, wrap_w, &text_lh);
    const float per = text_lh > 0.0f ? text_lh
                                     : row_rect.h / static_cast<float>(engine_lines > 0 ? engine_lines : 1);
    if (per <= 0.0f) return;
    for (size_t k = 0; k < lines.size(); ++k) {
        const ConsoleTextLine& ln = lines[k];
        const int32_t a = std::max(begin, ln.start);
        const int32_t b = std::min(end, ln.end);
        if (a >= b) continue;
        const std::string_view pre = body.substr(static_cast<size_t>(ln.start),
                                                 static_cast<size_t>(a - ln.start));
        const std::string_view sel = body.substr(static_cast<size_t>(ln.start),
                                                 static_cast<size_t>(b - ln.start));
        const float x0 = text_x + console_part_w(canvas, self, pre);
        const float x1 = text_x + console_part_w(canvas, self, sel);
        if (x1 <= x0 + 0.5f) continue;
        const float y = row_rect.y + static_cast<float>(k) * per;
        const alg_rect sr{x0, y, x1 - x0, per};
        alg_canvas_fill_rect(canvas, &sr, sc);
    }
}

/// 含链接的行：按视觉行切段绘制，链接片段用链接色 + 下划线。
void console_paint_row_links(alg_canvas* canvas, alg_widget self, const ConsoleState& s, int32_t index,
                             const alg_rect& row_rect, float text_x, float text_w, std::string_view body,
                             alg_color base, const std::vector<ConsoleLinkSpan>& links, int32_t state) {
    const std::vector<ConsoleTextLine> lines = console_text_lines(canvas, self, body, text_w);
    if (lines.empty()) {
        const std::string tmp(body);
        alg_rect pr{text_x, row_rect.y, text_w, row_rect.h};
        alg_canvas_draw_text(canvas, self, tmp.c_str(), &pr, base, ALG_ALIGN_LEFT, ALG_VALIGN_TOP);
        return;
    }
    float text_lh = 0.0f;
    const int32_t engine_lines = console_wrapped_lines(canvas, self, body, text_w, &text_lh);
    const float per = text_lh > 0.0f ? text_lh
                                     : row_rect.h / static_cast<float>(engine_lines > 0 ? engine_lines : 1);
    const alg_color link_c = alg_widget_style_color(self, ALGUI_STYLE_HYPERLINK_COLOR,
                                                    alg_color{96, 165, 250, 255}, state);
    const alg_color link_hover = alg_widget_style_color(self, ALGUI_STYLE_HYPERLINK_HOVER_COLOR,
                                                        alg_color{132, 194, 255, 255}, state);
    for (size_t k = 0; k < lines.size(); ++k) {
        const ConsoleTextLine& ln = lines[k];
        const float ly = row_rect.y + static_cast<float>(k) * per;
        std::vector<int32_t> cuts;
        cuts.push_back(ln.start);
        cuts.push_back(ln.end);
        for (const auto& l : links) {
            if (l.end <= ln.start || l.start >= ln.end) continue;
            cuts.push_back(std::max(l.start, ln.start));
            cuts.push_back(std::min(l.end, ln.end));
        }
        std::sort(cuts.begin(), cuts.end());
        cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
        for (size_t ci = 0; ci + 1 < cuts.size(); ++ci) {
            const int32_t a = cuts[ci];
            const int32_t b = cuts[ci + 1];
            if (b <= a) continue;
            int link_idx = -1;
            for (size_t li = 0; li < links.size(); ++li) {
                if (links[li].start <= a && links[li].end >= b) {
                    link_idx = static_cast<int>(li);
                    break;
                }
            }
            const std::string part(body.substr(static_cast<size_t>(a), static_cast<size_t>(b - a)));
            const float x = text_x + console_part_w(canvas, self,
                                                    body.substr(static_cast<size_t>(ln.start),
                                                                static_cast<size_t>(a - ln.start)));
            const float w = console_part_w(canvas, self, part);
            const bool hovered = link_idx >= 0 && index == s.hover_link_row &&
                                 links[static_cast<size_t>(link_idx)].start == s.hover_link_start &&
                                 links[static_cast<size_t>(link_idx)].end == s.hover_link_end;
            alg_color c = base;
            if (link_idx >= 0) c = hovered ? link_hover : link_c;
            alg_rect pr{x, ly, w + 2.0f, per};
            alg_canvas_draw_text(canvas, self, part.c_str(), &pr, c, ALG_ALIGN_LEFT, ALG_VALIGN_TOP);
            if (link_idx >= 0) {
                alg_rect ur{x, ly + per - 1.5f, w, 1.0f};
                alg_canvas_fill_rect(canvas, &ur, c);
            }
        }
    }
}

/// 链接悬停提示：跟随指针，靠近底部时翻到指针上方，始终限制在控件范围内。
void console_paint_link_tooltip(alg_canvas* canvas, alg_widget self, const ConsoleState& s,
                                const alg_rect& body, int32_t state) {
    if (!s.hover_link || s.hover_link_row < 0 || s.hover_link_row >= s.count) return;
    const ConsoleRow& r = console_row_at(s, s.hover_link_row);
    const std::string_view bv = console_text_view(s, r);
    if (s.hover_link_start < 0 || s.hover_link_end > static_cast<int32_t>(bv.size()) ||
        s.hover_link_end <= s.hover_link_start) {
        return;
    }
    const std::string target(bv.substr(static_cast<size_t>(s.hover_link_start),
                                       static_cast<size_t>(s.hover_link_end - s.hover_link_start)));
    const std::string hint = (s.hover_link_kind == ALGUI_CONSOLE_LINK_PATH)
                                 ? std::string("左键复制路径  Ctrl+左键在资源管理器中打开")
                                 : std::string("左键复制链接  Ctrl+左键打开");
    const float fs = style_num(self, ALG_STYLE_FONT_SIZE, 13.0f);
    const float line_h = fs + 6.0f;
    const float box_w = std::max(console_part_w(canvas, self, target), console_part_w(canvas, self, hint)) +
                        22.0f;
    const float box_h = line_h * 2.0f + 12.0f;
    float x = s.hover_wx + 14.0f;
    float y = s.hover_wy + 18.0f;
    if (x + box_w > body.x + body.w - 4.0f) x = body.x + body.w - 4.0f - box_w;
    if (x < body.x + 4.0f) x = body.x + 4.0f;
    if (y + box_h > body.y + body.h - 4.0f) y = s.hover_wy - 8.0f - box_h;
    if (y < body.y + 4.0f) y = body.y + 4.0f;
    const alg_rect box{x, y, box_w, box_h};
    alg_canvas_push_clip_rect(canvas, &body);
    alg_canvas_fill_round_rect(canvas, &box, 6.0f, alg_color{43, 46, 56, 245});
    alg_canvas_stroke_round_rect(canvas, &box, 6.0f, alg_color{78, 86, 102, 255}, 1.0f);
    const alg_color c1 = alg_widget_style_color(self, ALG_STYLE_TEXT_COLOR, alg_color{232, 235, 242, 255}, state);
    const alg_color c2 = alg_color{148, 158, 174, 255};
    const alg_rect tr1{box.x + 11.0f, box.y + 6.0f, box.w - 22.0f, line_h};
    const alg_rect tr2{box.x + 11.0f, box.y + 6.0f + line_h, box.w - 22.0f, line_h};
    alg_canvas_draw_text(canvas, self, target.c_str(), &tr1, c1, ALG_ALIGN_LEFT, ALG_VALIGN_TOP);
    alg_canvas_draw_text(canvas, self, hint.c_str(), &tr2, c2, ALG_ALIGN_LEFT, ALG_VALIGN_TOP);
    alg_canvas_pop_clip(canvas);
}

/// 一行的绘制：底色（选中 > 悬停）→ 时间戳（右对齐到 gutter 右缘）→ 正文（级别色）。
void console_paint_row(alg_canvas* canvas, alg_widget self, ConsoleState& s, int32_t index,
                       const alg_rect& row_rect, float wrap_w, int32_t state) {
    const ConsoleRow& r = console_row_at(s, index);
    const float pad_x = style_num(self, ALGUI_STYLE_CONSOLE_PAD_X, 6.0f);
    const float gutter = style_num(self, ALGUI_STYLE_CONSOLE_GUTTER_W, 76.0f);
    const ConsoleMsgStyle msg = console_msg_style(self, s);
    int32_t lo = 0;
    int32_t hi = -1;
    const bool selected = console_sel_range(s, &lo, &hi) && index >= lo && index <= hi;
    // 气泡模式保持整行高亮；日志模式在下面按字符范围分段高亮。
    if (selected && msg.bubble) {
        const alg_color sc = alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_SELECT_BG,
                                                    alg_color{42, 53, 80, 255}, state);
        if (sc.a > 0) alg_canvas_fill_rect(canvas, &row_rect, sc);
    } else if (!selected && index == s.hover) {
        const alg_color hc = alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_HOVER_BG,
                                                    alg_color{0, 0, 0, 0}, state);
        if (hc.a > 0) alg_canvas_fill_rect(canvas, &row_rect, hc);
    }

    // 日期分隔条：整行居中标签（无气泡/无名字/无时间戳）
    if (r.separator != 0) {
        const std::string_view body = console_text_view(s, r);
        if (body.empty()) return;
        const float content_w = s.vp.view_w > 1.0f ? s.vp.view_w : row_rect.w;
        const alg_color sc = alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_SEP_FG,
                                                    alg_color{107, 114, 128, 255}, state);
        const alg_rect sr{row_rect.x, row_rect.y, content_w, row_rect.h};
        if (sr.w <= 1.0f) return;
        const std::string tmp(body);
        alg_canvas_push_clip_rect(canvas, &sr);
        alg_canvas_draw_text(canvas, self, tmp.c_str(), &sr, sc, ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE);
        alg_canvas_pop_clip(canvas);
        return;
    }

    // 悬停复制按钮。
    if (r.separator == 0 && style_num(self, ALGUI_STYLE_CONSOLE_COPY_BTN, 0.0f) > 0.5f &&
        index == s.hover) {
        const float content_w = s.vp.view_w > 1.0f ? s.vp.view_w : row_rect.w;
        const alg_rect cr = console_copy_rect(self, r, row_rect, content_w);
        if (cr.w > 1.0f && cr.h > 1.0f) {
            const alg_color cb = alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_COPY_BG,
                                                        alg_color{58, 65, 80, 255}, state);
            const alg_color cf = alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_COPY_FG,
                                                        alg_color{230, 233, 239, 255}, state);
            const float rad = style_num(self, ALGUI_STYLE_CONSOLE_COPY_R, 4.0f);
            if (cb.a > 0) alg_canvas_fill_round_rect(canvas, &cr, rad > 0.0f ? rad : 0.0f, cb);
            alg_canvas_push_clip_rect(canvas, &cr);
            alg_canvas_draw_text(canvas, self, "复制", &cr, cf, ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE);
            alg_canvas_pop_clip(canvas);
        }
    }

    if (msg.bubble) {
        const std::string_view body = console_text_view(s, r);
        const float name_h = r.show_name != 0 ? msg.name_h : 0.0f;
        const float box_w = console_msg_box_w(canvas, self, s, r, msg);
        const alg_rect box = console_msg_box_rect(row_rect, r, msg, box_w, name_h);
        if (name_h > 0.0f) {
            // 发送者和时间与正文同字号，仅颜色不同。
            const std::string_view sender = console_sender_view(s, r);
            const std::string_view stamp = console_time_view(s, r);
            std::string label(sender);
            if (!sender.empty() && !stamp.empty()) label += " · ";
            label.append(stamp);
            if (!label.empty()) {
                const alg_color nc = alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_MSG_NAME_FG,
                                                            alg_color{138, 147, 163, 255}, state);
                const alg_rect nr{box.x, row_rect.y, row_rect.x + row_rect.w - box.x, name_h};
                if (nr.w > 1.0f) {
                    alg_canvas_push_clip_rect(canvas, &nr);
                    alg_canvas_draw_text(canvas, self, label.c_str(), &nr, nc, ALG_ALIGN_LEFT,
                                         ALG_VALIGN_TOP);
                    alg_canvas_pop_clip(canvas);
                }
            }
        }
        if (body.empty() || box.w <= 1.0f || box.h <= 1.0f) return;
        const bool right = r.side == ALG_CONSOLE_SIDE_RIGHT;
        const alg_color bg = alg_widget_style_color(
            self, right ? ALGUI_STYLE_CONSOLE_BUBBLE_R_BG : ALGUI_STYLE_CONSOLE_BUBBLE_L_BG,
            right ? alg_color{46, 110, 78, 255} : alg_color{42, 48, 56, 255}, state);
        const alg_color fg = alg_widget_style_color(
            self, right ? ALGUI_STYLE_CONSOLE_BUBBLE_R_FG : ALGUI_STYLE_CONSOLE_BUBBLE_L_FG,
            right ? alg_color{255, 255, 255, 255} : alg_color{230, 233, 239, 255}, state);
        if (bg.a > 0) alg_canvas_fill_round_rect(canvas, &box, msg.radius, bg);
        const alg_rect tr{box.x + msg.pad, box.y + msg.pad, box.w - msg.pad * 2.0f,
                          box.h - msg.pad * 2.0f};
        if (tr.w > 1.0f && tr.h > 1.0f) {
            const std::string tmp(body);
            alg_canvas_push_clip_rect(canvas, &tr);
            alg_canvas_draw_text(canvas, self, tmp.c_str(), &tr, fg, ALG_ALIGN_LEFT, ALG_VALIGN_TOP);
            alg_canvas_pop_clip(canvas);
        }
        return;
    }

    float text_x = row_rect.x + pad_x;
    if (gutter > 0.0f) {
        const std::string_view stamp = console_time_view(s, r);
        if (!stamp.empty()) {
            const alg_rect tr{row_rect.x + pad_x, row_rect.y, gutter - pad_x, row_rect.h};
            if (tr.w > 1.0f) {
                const alg_color tc = alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_TIME_FG,
                                                            alg_color{107, 114, 128, 255}, state);
                const std::string tmp(stamp);
                alg_canvas_push_clip_rect(canvas, &tr);
                // 文字顶端与正文区域对齐。
                alg_canvas_draw_text(canvas, self, tmp.c_str(), &tr, tc, ALG_ALIGN_RIGHT,
                                     ALG_VALIGN_TOP);
                alg_canvas_pop_clip(canvas);
            }
        }
        text_x = row_rect.x + gutter;
    }
    const std::string_view body = console_text_view(s, r);
    if (body.empty()) return;
    // 正文宽度必须与行高测量时使用的宽度一致。
    float text_w = wrap_w > 0.0f ? wrap_w : (row_rect.x + row_rect.w - text_x);
    if (text_x + text_w > row_rect.x + row_rect.w) text_w = row_rect.x + row_rect.w - text_x;
    const alg_rect br{text_x, row_rect.y, text_w, row_rect.h};
    if (br.w <= 1.0f) return;
    if (!msg.bubble) {
        const alg_color sc = alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_SELECT_BG,
                                                    alg_color{42, 53, 80, 255}, state);
        console_paint_char_selection(canvas, self, s, index, row_rect, text_w, text_x, body, sc);
    }
    const alg_color bc = console_level_color(self, r.level, state);
    const std::vector<ConsoleLinkSpan> links = console_scan_links(body);
    alg_canvas_push_clip_rect(canvas, &br);
    if (links.empty()) {
        const std::string tmp(body);
        alg_canvas_draw_text(canvas, self, tmp.c_str(), &br, bc, ALG_ALIGN_LEFT, ALG_VALIGN_TOP);
    } else {
        console_paint_row_links(canvas, self, s, index, row_rect, text_x, text_w, body, bc, links,
                                state);
    }
    alg_canvas_pop_clip(canvas);
}

} // namespace

int32_t console_paint(alg_widget self, ConsoleState& state, alg_canvas* canvas) {
    if (canvas == nullptr) return 0;
    const alg_rect body = alg_widget_get_bounds(self);
    // 输入行子控件：按需创建并在每帧同步窗口坐标。
    console_input_ensure(self, state);
    ConsoleLayout geo{};
    console_layout(canvas, self, state, body, &geo);
    if (state.input != 0) {
        alg_widget_set_bounds(state.input, &geo.input);
    }

    const int32_t slot = alg_widget_get_state(self);
    const int32_t widx = (slot >= 0 && slot < ALG_STATE_COUNT) ? slot : ALG_STATE_NORMAL;
    // 缓存字号供输入框布局使用。
    const float want_font = style_num(self, ALG_STYLE_FONT_SIZE, 13.0f);
    if (want_font > 0.0f) state.font_size = want_font;
    const alg_color bg = alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_BG,
                                                alg_color{30, 30, 30, 255}, widx);
    if (bg.a > 0) alg_canvas_fill_rect(canvas, &body, bg);

    if (geo.log.h > 0.0f && state.count > 0) {
        alg_canvas_push_clip_rect(canvas, &geo.log);
        const float top_y = geo.log.y - state.vp.y;
        int32_t i = console_index_at_y(state, state.vp.y);
        if (i < 0) i = 0;
        for (; i < state.count; ++i) {
            const ConsoleRow& r = console_row_at(state, i);
            const float ry = top_y + console_row_top(state, i);
            if (ry > geo.log.y + geo.log.h) break;   // 到底后停止，只绘制可见行
            if (ry + r.height < geo.log.y) continue;
            const alg_rect rr{geo.log.x, ry, geo.log.w, r.height};
            console_paint_row(canvas, self, state, i, rr, geo.wrap_w, widx);
        }
        alg_canvas_pop_clip(canvas);
    }
    console_paint_link_tooltip(canvas, self, state, body, widx);

    // 滚动条限制在日志区内，避免覆盖输入行。布局按基准宽度预留空间，悬停时只改变绘制宽度。
    const alg_color bar_c = alg_widget_style_color(self, ALGUI_STYLE_SCROLLBAR_COLOR,
                                                   alg_color{255, 255, 255, 90}, widx);
    if (state.vp.needs_v()) {
        state.vp.paint_bar(canvas, true, geo.log, bar_c);
    }

    // 输入行上方的分隔线。
    if (geo.input.h > 0.0f) {
        const alg_color lc = alg_widget_style_color(self, ALGUI_STYLE_CONSOLE_INPUT_LINE,
                                                    alg_color{58, 62, 74, 255}, widx);
        if (lc.a > 0) {
            const alg_rect sep{body.x, body.y + geo.log.h, body.w, 1.0f};
            alg_canvas_fill_rect(canvas, &sep, lc);
        }
    }
    return 1;
}

} // namespace algui::console
