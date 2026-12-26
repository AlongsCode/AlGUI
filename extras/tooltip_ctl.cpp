#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "extras_components.h"
#include "shared/extras_draw.h"
#include "shared/extras_util.h"
#include "shared/popup_layer.h"
#include "shared/utf8.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace {

constexpr uint32_t kTooltipMagic = 0x54544950u;   // 'TTIP'
constexpr int32_t  kTooltipHostCap = 192;
constexpr int32_t  kTooltipTextCap = 512;
constexpr int32_t  kTooltipLineCap = 16;          // 折行后的行数上限（超出截断，POD 定长）
constexpr int32_t  kTooltipWinCap = 8;
constexpr int32_t  kTooltipPollMs = 60;           // 轮询周期（人对 60ms 无感，远小于 500ms 延时）

struct TooltipHost {
    alg_widget target;
    char        text[kTooltipTextCap];
    bool        has_anchor;
    alg_rect    anchor;
};

/// 标题栏居中徽章（带背景色的 ALG_TITLE_LABEL）实际绘制区域小于整段空标题槽，
/// 命中与气泡锚点对齐到徽章本身，避免悬停空白拖拽区误弹提示。
bool tooltip_caption_badge_rect(alg_window win, alg_widget target, alg_rect* out_badge) {
    if (win == 0 || target == 0 || out_badge == nullptr) return false;
    if (alg_window_title_part(win, ALG_TITLE_LABEL) != target) return false;
    const alg_color bg = alg_widget_style_color(target, ALG_STYLE_BACKGROUND,
                                                alg_color{0, 0, 0, 0}, ALG_STYLE_ANY_STATE);
    if (bg.a == 0) return false;
    const char* text = alg_widget_get_text(target);
    if (text == nullptr || text[0] == '\0') return false;
    const alg_rect b = alg_widget_get_bounds(target);
    const float px = std::max(0.0f, alg_widget_style_number(target, ALG_STYLE_PADDING_X, 8.0f,
                                                            ALG_STYLE_ANY_STATE));
    const float py = std::max(0.0f, alg_widget_style_number(target, ALG_STYLE_PADDING_Y, 4.0f,
                                                            ALG_STYLE_ANY_STATE));
    const alg_size measured = alg_window_measure_text(win, target, text, 32768.0f);
    const float width = std::min(b.w, std::ceil(measured.w) + 2.0f * px);
    if (width < 2.0f * px + 8.0f || b.h <= 2.0f * py) return false;
    const alg_widget parent = alg_widget_parent(target);
    const float parent_w = parent != 0 ? alg_widget_get_bounds(parent).w : (b.x + b.w);
    const float x = std::clamp(std::floor((parent_w - width) * 0.5f), b.x, b.x + b.w - width);
    *out_badge = alg_rect{x, b.y + py, width, b.h - 2.0f * py};
    return true;
}

alg_rect tooltip_host_rect(alg_window win, const TooltipHost& h) {
    if (h.has_anchor) return h.anchor;
    alg_rect badge{};
    if (tooltip_caption_badge_rect(win, h.target, &badge)) return badge;
    return alg_widget_get_bounds(h.target);
}

/// 宿主自身及其所有祖先都必须可见，隐藏 Dock 页里的控件不应再触发提示。
bool tooltip_target_visible(alg_widget target) {
    if (target == 0) return false;
    for (alg_widget w = target; w != 0; w = alg_widget_parent(w)) {
        if (alg_widget_is_visible(w) == 0) return false;
    }
    return true;
}

bool tooltip_in_subtree(alg_widget w, alg_widget ancestor) {
    if (w == 0 || ancestor == 0) return false;
    for (alg_widget cur = w; cur != 0; cur = alg_widget_parent(cur)) {
        if (cur == ancestor) return true;
    }
    return false;
}

/// 控件处于按下态、自身弹层已展开，或同窗有弹层覆盖其上时，抑制气泡提示以免遮挡下拉/菜单。
bool tooltip_target_suppressed(alg_window win, alg_widget target) {
    if (target == 0) return true;
    if (alg_widget_get_state(target) == ALG_STATE_PRESSED) return true;
    if (algui_popup_is_open(target) != 0) return true;
    if (alg_widget top_popup = algui_popup_top()) {
        if (alg_widget_window(top_popup) == win && !tooltip_in_subtree(target, top_popup)) {
            return true;
        }
    }
    return false;
}

struct TooltipService {
    alg_window win;
    TooltipHost hosts[kTooltipHostCap];
    int32_t     host_count;
    alg_widget widget;          // 常驻控件（样式载体 + 轮询器）
    alg_widget hover_target;    // 当前指针下的宿主
    alg_widget shown_target;    // 正显示提示的宿主
    alg_widget popped_target;   // 自动收起后，指针离开宿主才能再次弹出
    float       hover_ms;        // 已悬停多久（对 hover_target）
    float       shown_ms;        // 提示已显示多久（autopop 用）
    float       left_ms;         // 刚从宿主移开多久（reshow 用；不够就立刻再弹）
    // 折行结果（几何与绘制同一份；只有 tooltip_wrap 往里写）
    char        lines[kTooltipLineCap][kTooltipTextCap];
    int32_t     line_count;
    float       line_h;
    float       line_w;
};

TooltipService g_tooltip_services[kTooltipWinCap];
int32_t g_tooltip_service_count = 0;

/// 控件的状态：只存"我属于哪个服务"（其余都在静态表里 —— 控件会被重建）
struct TooltipState {
    uint32_t         magic;
    TooltipService*  service;
};

struct TooltipStyleSnapshot {        // 重建时保住调用方设过的这一组属性
    alg_color bg, fg, border;
    float radius, pad_x, pad_y, off_x, off_y, initial_ms, autopop_ms, reshow_ms, max_w;
};

TooltipService* tooltip_state_of(alg_widget w) {
    auto* s = static_cast<TooltipState*>(alg_widget_user_data(w));
    if (s == nullptr || s->magic != kTooltipMagic) return nullptr;
    return s->service;
}

TooltipService* tooltip_service_for(alg_window win, bool create) {
    if (win == 0) return 0;
    TooltipService* unused = nullptr;
    for (int32_t i = 0; i < g_tooltip_service_count; ++i) {
        auto& service = g_tooltip_services[i];
        if (service.win == win) return &service;
        if (service.win == 0) unused = &service;
    }
    if (!create) return nullptr;
    if (!unused && g_tooltip_service_count < kTooltipWinCap)
        unused = &g_tooltip_services[g_tooltip_service_count++];
    if (!unused) return nullptr;
    TooltipService& s = *unused;
    s = TooltipService{};
    s.win = win;
    // 初始状态使用普通显示延迟，首次显示不应触发快速重显。
    s.left_ms = 1.0e9f;
    return &s;
}

TooltipHost* tooltip_find_host(TooltipService& s, alg_widget target) {
    for (int32_t i = 0; i < s.host_count; ++i) {
        if (s.hosts[i].target == target) return &s.hosts[i];
    }
    return nullptr;
}

void tooltip_capture_style(alg_widget w, TooltipStyleSnapshot& out) {
    out.bg = alg_widget_style_color(w, ALGUI_STYLE_TOOLTIP_BG, alg_color{0x22, 0x26, 0x2B, 255},
                                    ALG_STYLE_ANY_STATE);
    out.fg = alg_widget_style_color(w, ALGUI_STYLE_TOOLTIP_COLOR, alg_color{0xF2, 0xF4, 0xF8, 255},
                                    ALG_STYLE_ANY_STATE);
    out.border = alg_widget_style_color(w, ALGUI_STYLE_TOOLTIP_BORDER, alg_color{0, 0, 0, 0},
                                        ALG_STYLE_ANY_STATE);
    out.radius = alg_widget_style_number(w, ALGUI_STYLE_TOOLTIP_RADIUS, 6.0f, ALG_STYLE_ANY_STATE);
    out.pad_x = alg_widget_style_number(w, ALGUI_STYLE_TOOLTIP_PAD_X, 8.0f, ALG_STYLE_ANY_STATE);
    out.pad_y = alg_widget_style_number(w, ALGUI_STYLE_TOOLTIP_PAD_Y, 6.0f, ALG_STYLE_ANY_STATE);
    out.off_x = alg_widget_style_number(w, ALGUI_STYLE_TOOLTIP_OFFSET_X, 2.0f, ALG_STYLE_ANY_STATE);
    out.off_y = alg_widget_style_number(w, ALGUI_STYLE_TOOLTIP_OFFSET_Y, 12.0f, ALG_STYLE_ANY_STATE);
    out.initial_ms = alg_widget_style_number(w, ALGUI_STYLE_TOOLTIP_INITIAL_MS, 500.0f,
                                             ALG_STYLE_ANY_STATE);
    out.autopop_ms = alg_widget_style_number(w, ALGUI_STYLE_TOOLTIP_AUTOPOP_MS, 5000.0f,
                                             ALG_STYLE_ANY_STATE);
    out.reshow_ms = alg_widget_style_number(w, ALGUI_STYLE_TOOLTIP_RESHOW_MS, 100.0f,
                                            ALG_STYLE_ANY_STATE);
    out.max_w = alg_widget_style_number(w, ALGUI_STYLE_TOOLTIP_MAX_W, 320.0f,
                                        ALG_STYLE_ANY_STATE);
}

void tooltip_apply_style(alg_widget w, const TooltipStyleSnapshot& st) {
    alg_widget_set_style_color(w, ALGUI_STYLE_TOOLTIP_BG, st.bg, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(w, ALGUI_STYLE_TOOLTIP_COLOR, st.fg, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(w, ALGUI_STYLE_TOOLTIP_BORDER, st.border, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(w, ALGUI_STYLE_TOOLTIP_RADIUS, st.radius, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(w, ALGUI_STYLE_TOOLTIP_PAD_X, st.pad_x, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(w, ALGUI_STYLE_TOOLTIP_PAD_Y, st.pad_y, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(w, ALGUI_STYLE_TOOLTIP_OFFSET_X, st.off_x, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(w, ALGUI_STYLE_TOOLTIP_OFFSET_Y, st.off_y, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(w, ALGUI_STYLE_TOOLTIP_INITIAL_MS, st.initial_ms,
                                ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(w, ALGUI_STYLE_TOOLTIP_AUTOPOP_MS, st.autopop_ms,
                                ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(w, ALGUI_STYLE_TOOLTIP_RESHOW_MS, st.reshow_ms,
                                ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(w, ALGUI_STYLE_TOOLTIP_MAX_W, st.max_w,
                                ALG_STYLE_ANY_STATE);
}

/// 拿（必要时建/重建）服务控件。want_topmost 时若它不是父的最后一个孩子就重建
/// 提示层晚于其他控件创建，确保绘制在最上方。
alg_widget tooltip_ensure_widget(TooltipService& s, bool want_topmost) {
    alg_widget root = alg_window_root(s.win);
    if (root == 0) return 0;
    if (s.widget != 0 && want_topmost) {
        const int32_t n = alg_widget_child_count(root);
        const bool is_last = n > 0 && alg_widget_child_at(root, n - 1) == s.widget;
        if (!is_last) {
            TooltipStyleSnapshot st{};
            tooltip_capture_style(s.widget, st);
            alg_widget widget_to_rebuild = s.widget;
            // 先清除引用再销毁，以便销毁回调区分重建和最终释放。
            s.widget = 0;
            alg_widget_destroy(widget_to_rebuild);
            const alg_rect zr{0.0f, 0.0f, 0.0f, 0.0f};
            alg_widget w = alg_widget_create_ex(root, ALGUI_CLASS_TOOLTIP, &zr);
            if (w != 0) {
                if (auto* stt = static_cast<TooltipState*>(alg_widget_user_data(w))) {
                    stt->magic = kTooltipMagic;
                    stt->service = &s;
                }
                tooltip_apply_style(w, st);
                s.widget = w;
            }
        }
    }
    if (s.widget == 0) {
        const alg_rect zr{0.0f, 0.0f, 0.0f, 0.0f};
        alg_widget w = alg_widget_create_ex(root, ALGUI_CLASS_TOOLTIP, &zr);
        if (w == 0) return 0;
        if (auto* stt = static_cast<TooltipState*>(alg_widget_user_data(w))) {
            stt->magic = kTooltipMagic;
            stt->service = &s;
        }
        s.widget = w;
    }
    return s.widget;
}

// 按字符簇折行。
void tooltip_wrap(alg_widget w, const char* text, float max_w, TooltipService& s) {
    s.line_count = 0;
    s.line_h = 16.0f;
    s.line_w = 0.0f;
    alg_window win = alg_widget_window(w);
    if (text == 0 || win == 0 || max_w <= 0.0f) return;
    const std::string_view all(text);
    size_t i = 0;
    while (true) {
        size_t end = all.find('\n', i);
        if (end == std::string_view::npos) end = all.size();
        const std::string_view para = all.substr(i, end - i);
        size_t p = 0;
        while (p < para.size() && s.line_count < kTooltipLineCap) {
            size_t fit = p;                     // 最后一个放得下的簇边界（开区间）
            size_t last_space = std::string_view::npos;
            size_t q = p;
            while (q < para.size()) {
                const size_t nq = cluster_next(para, q);
                const std::string probe(para.substr(p, nq - p));
                const alg_size sz = alg_window_measure_text(win, w, probe.c_str(), 100000.0f);
                if (sz.h > 0.0f) s.line_h = sz.h;
                if (sz.w > max_w && fit > p) break;         // 再加就超了 ⇒ 用上一档
                fit = nq;
                if (para[q] == ' ') last_space = q;
                q = nq;
            }
            size_t cut = fit;
            if (cut < para.size() && last_space != std::string_view::npos && last_space > p) {
                cut = last_space;                            // 西文优先在空格断
            }
            if (cut == p) cut = cluster_next(para, p);       // 一个簇都放不下也要往前挪（防死循环）
            const std::string_view line = para.substr(p, cut - p);
            const alg_size sz = alg_window_measure_text(win, w,
                                                        std::string(line).c_str(), 100000.0f);
            if (sz.w > s.line_w) s.line_w = sz.w;
            copy_fit(line, s.lines[s.line_count], sizeof(s.lines[0]));
            ++s.line_count;
            p = cut;
            while (p < para.size() && para[p] == ' ') ++p;    // 吃掉断点处的空格
        }
        if (end == all.size()) break;
        i = end + 1;
    }
}

/// 几何只算一处：折行 ⇒ 提示的宽高 ⇒ 相对宿主的位置（超窗口就翻到上方/左侧）
void tooltip_layout(alg_widget w, alg_widget target, TooltipService& s, alg_rect* out_rect) {
    const TooltipHost* entry = tooltip_find_host(s, target);
    const alg_rect host = (entry != nullptr) ? tooltip_host_rect(s.win, *entry)
                                             : alg_widget_get_bounds(target);
    const float pad_x = alg_widget_style_number(w, ALGUI_STYLE_TOOLTIP_PAD_X, 8.0f,
                                                ALG_STYLE_ANY_STATE);
    const float pad_y = alg_widget_style_number(w, ALGUI_STYLE_TOOLTIP_PAD_Y, 6.0f,
                                                ALG_STYLE_ANY_STATE);
    const float off_x = alg_widget_style_number(w, ALGUI_STYLE_TOOLTIP_OFFSET_X, 2.0f,
                                                ALG_STYLE_ANY_STATE);
    const float off_y = alg_widget_style_number(w, ALGUI_STYLE_TOOLTIP_OFFSET_Y, 12.0f,
                                                ALG_STYLE_ANY_STATE);
    const float max_w = alg_widget_style_number(w, ALGUI_STYLE_TOOLTIP_MAX_W, 320.0f,
                                                ALG_STYLE_ANY_STATE);
    tooltip_wrap(w, alg_widget_get_text(w), max_w, s);
    const float tip_w = s.line_w + pad_x * 2.0f;
    const float tip_h = s.line_h * static_cast<float>(s.line_count > 0 ? s.line_count : 1) +
                        pad_y * 2.0f;
    alg_rect client{0.0f, 0.0f, 0.0f, 0.0f};
    if (alg_window_root(alg_widget_window(w)) != 0) {
        client = alg_widget_get_bounds(alg_window_root(alg_widget_window(w)));
    }
    const bool in_caption = client.h > 0.0f && host.y + host.h <= client.y + 0.5f;
    const float gap_y = in_caption ? std::min(off_y, 4.0f) : off_y;
    const bool center_under_host =
        in_caption && target == alg_window_title_part(s.win, ALG_TITLE_LABEL);
    float x = center_under_host ? (host.x + (host.w - tip_w) * 0.5f) : (host.x + off_x);
    float y = host.y + host.h + gap_y;              // 默认显示在宿主下方
    if (in_caption && y < client.y + 4.0f) y = client.y + 4.0f;
    // 靠近窗口边界时切换提示框的展开方向。
    if (client.h > 0.0f && y + tip_h > client.y + client.h) {
        y = host.y - gap_y - tip_h;                 // 翻到上方
        if (y < client.y) y = client.y;             // 上方也不够就贴顶
    }
    const float edge_pad = in_caption ? 4.0f : 0.0f;
    if (client.w > 0.0f && x + tip_w > client.x + client.w - edge_pad)
        x = client.x + client.w - edge_pad - tip_w;
    if (x < client.x + edge_pad) x = client.x + edge_pad;
    if (client.w > 0.0f && x + tip_w > client.x + client.w) x = client.x + client.w - tip_w;
    if (x < client.x) x = client.x;
    *out_rect = alg_rect{x, y, tip_w, tip_h};
}

/// 收起提示（保留控件与样式，只把它缩成 0 尺寸）
void tooltip_hide_service(TooltipService& s) {
    if (s.widget != 0) {
        const alg_rect zr{0.0f, 0.0f, 0.0f, 0.0f};
        alg_widget_set_bounds(s.widget, &zr);
        alg_widget_invalidate(s.widget);
    }
    s.shown_target = 0;
    s.shown_ms = 0.0f;
}

/// 弹出某个宿主的提示（立刻；延时由调用方/轮询器掌握）
void tooltip_show_host(TooltipService& s, TooltipHost& host) {
    if (!tooltip_target_visible(host.target)) return;
    alg_widget w = tooltip_ensure_widget(s, true);
    if (w == 0 || host.text[0] == '\0') return;
    alg_widget_set_text(w, host.text);
    alg_rect r{};
    tooltip_layout(w, host.target, s, &r);
    alg_widget_set_bounds(w, &r);
    alg_widget_invalidate(w);
    s.shown_target = host.target;
    s.shown_ms = 0.0f;
}

int32_t ALG_CALL tooltip_proc(alg_widget self, int32_t event, const alg_widget_event_info* info,
                              void* /*user*/) {
    auto* st = static_cast<TooltipState*>(alg_widget_user_data(self));
    if (st == nullptr) return 0;
    switch (event) {
        case ALG_WE_INIT:
            st->magic = kTooltipMagic;
            st->service = nullptr;
            return 1;

        case ALG_WE_DESTROY: {
            // 销毁时同时清除控件和窗口句柄，防止窗口地址被复用后关联到旧数据。
            if (st->service != nullptr) {
                if (st->service->widget == self) {
                    // 重建控件前会先清空 widget。仍命中当前控件时说明窗口已销毁，
                    // 此时需要清除窗口句柄。
                    st->service->widget = 0;
                    st->service->shown_target = 0;
                    st->service->win = 0;
                }
                // 重建控件也会收到销毁事件，需保留窗口记录。
                st->service = nullptr;
            }
            return 0;
        }

        case ALG_WE_TICK: {
            TooltipService* s = st->service;
            if (s == nullptr || s->host_count == 0) return 0;
            // ① 正显示着：到点/指针离开就收
            if (s->shown_target != 0) {
                s->shown_ms += info->delta;
                float px = 0.0f, py = 0.0f;
                const bool has_ptr = alg_window_pointer_pos(s->win, &px, &py) == 1;
                const TooltipHost* shown_entry = tooltip_find_host(*s, s->shown_target);
                const alg_rect host = (shown_entry != nullptr)
                                          ? tooltip_host_rect(s->win, *shown_entry)
                                          : alg_widget_get_bounds(s->shown_target);
                const bool inside = has_ptr && px >= host.x && px <= host.x + host.w &&
                                    py >= host.y && py <= host.y + host.h;
                const bool visible = tooltip_target_visible(s->shown_target);
                const bool suppressed = tooltip_target_suppressed(s->win, s->shown_target);
                const float autopop = alg_widget_style_number(self, ALGUI_STYLE_TOOLTIP_AUTOPOP_MS,
                                                              5000.0f, ALG_STYLE_ANY_STATE);
                if (!inside || !visible || suppressed || s->shown_ms >= autopop) {
                    if (suppressed) {
                        s->popped_target = s->shown_target;
                        s->hover_ms = 0.0f;
                    } else if (!inside || !visible) {
                        s->left_ms = 0.0f;                        // 交给 reshow 计时
                    } else {
                        s->popped_target = s->shown_target;       // 自动收：指针不离开就别再弹
                    }
                    tooltip_hide_service(*s);
                }
                alg_widget_request_frame(self, static_cast<float>(kTooltipPollMs));
                return 1;
            }
            // ② 没显示：找指针下的宿主，累计悬停时间
            s->left_ms += info->delta;
            float px = 0.0f, py = 0.0f;
            if (alg_window_pointer_pos(s->win, &px, &py) != 1) {
                alg_widget_request_frame(self, static_cast<float>(kTooltipPollMs));
                return 1;
            }
            TooltipHost* hit = nullptr;
            for (int32_t i = 0; i < s->host_count; ++i) {
                TooltipHost& h = s->hosts[i];
                if (h.target == 0 || h.text[0] == '\0') continue;
                if (!tooltip_target_visible(h.target)) continue;
                if (tooltip_target_suppressed(s->win, h.target)) continue;
                const alg_rect b = tooltip_host_rect(s->win, h);
                if (px >= b.x && px <= b.x + b.w && py >= b.y && py <= b.y + b.h) {
                    hit = &h;
                    break;
                }
            }
            if (hit == nullptr) {
                s->hover_target = 0;
                s->hover_ms = 0.0f;
                s->popped_target = 0;              // 指针离开了 ⇒ 下次回来可以再弹
            } else if (hit->target == s->popped_target) {
                // 自动收起后，指针移出并重新进入宿主才可再次显示。
            } else {
                if (s->hover_target != hit->target) {
                    s->hover_target = hit->target;
                    s->hover_ms = 0.0f;
                }
                s->hover_ms += info->delta;
                const float initial = alg_widget_style_number(self, ALGUI_STYLE_TOOLTIP_INITIAL_MS,
                                                              500.0f, ALG_STYLE_ANY_STATE);
                const float reshow = alg_widget_style_number(self, ALGUI_STYLE_TOOLTIP_RESHOW_MS,
                                                             100.0f, ALG_STYLE_ANY_STATE);
                const float need = (s->left_ms < initial && s->left_ms > 0.0f) ? reshow : initial;
                if (s->hover_ms >= need) tooltip_show_host(*s, *hit);
            }
            alg_widget_request_frame(self, static_cast<float>(kTooltipPollMs));
            return 1;
        }

        case ALG_WE_PAINT: {
            // 0 尺寸 = 没显示（也就不用画）—— 轮询器形态就是靠这个"不画"
            const alg_rect body = alg_widget_get_bounds(self);
            if (body.w <= 0.5f || body.h <= 0.5f) return 0;
            alg_canvas* canvas = info->canvas;
            if (canvas == nullptr) return 0;
            const alg_color bg = alg_widget_style_color(self, ALGUI_STYLE_TOOLTIP_BG,
                                                        alg_color{0x22, 0x26, 0x2B, 255},
                                                        ALG_STYLE_ANY_STATE);
            const alg_color fg = alg_widget_style_color(self, ALGUI_STYLE_TOOLTIP_COLOR,
                                                        alg_color{0xF2, 0xF4, 0xF8, 255},
                                                        ALG_STYLE_ANY_STATE);
            const float radius = alg_widget_style_number(self, ALGUI_STYLE_TOOLTIP_RADIUS, 6.0f,
                                                          ALG_STYLE_ANY_STATE);
            const float pad_x = alg_widget_style_number(self, ALGUI_STYLE_TOOLTIP_PAD_X, 8.0f,
                                                        ALG_STYLE_ANY_STATE);
            const float pad_y = alg_widget_style_number(self, ALGUI_STYLE_TOOLTIP_PAD_Y, 6.0f,
                                                        ALG_STYLE_ANY_STATE);
            alg_canvas_fill_round_rect(canvas, &body, radius, bg);
            const alg_color border = alg_widget_style_color(self, ALGUI_STYLE_TOOLTIP_BORDER,
                                                            alg_color{0, 0, 0, 0},
                                                            ALG_STYLE_ANY_STATE);
            if (border.a != 0) alg_canvas_stroke_round_rect(canvas, &body, radius, border, 1.0f);
            // 逐行画服务里折好的行（几何与绘制读同一份 —— 只有 tooltip_wrap 会排）
            TooltipService* svc = st->service;
            if (svc == nullptr) return 1;
            float y = body.y + pad_y;
            for (int32_t i = 0; i < svc->line_count; ++i) {
                const alg_rect lr{body.x + pad_x, y, body.w - pad_x * 2.0f, svc->line_h};
                if (svc->lines[i][0] != '\0') {
                    alg_canvas_draw_text(canvas, self, svc->lines[i], &lr, fg, ALG_ALIGN_LEFT,
                                         ALG_VALIGN_TOP);
                }
                y += svc->line_h;
            }
            return 1;
        }

        default:
            return 0;
    }
}

}  // namespace

} // namespace

// 气泡提示的公共 ABI

alg_widget ALG_CALL algui_tooltip_attach(alg_widget target, const char* text_utf8) {
    if (target == 0) return 0;
    TooltipService* s = tooltip_service_for(alg_widget_window(target), true);
    if (s == 0) return 0;
    TooltipHost* h = tooltip_find_host(*s, target);
    if (h == nullptr) {
        if (s->host_count >= kTooltipHostCap) return 0;
        h = &s->hosts[s->host_count++];
        h->target = target;
        h->text[0] = '\0';
        h->has_anchor = false;
        h->anchor = alg_rect{};
    }
    // 按字符簇边界截断。
    copy_fit(std::string_view(text_utf8 != nullptr ? text_utf8 : ""), h->text,
                   sizeof(h->text));
    alg_widget w = tooltip_ensure_widget(*s, false);
    // 轮询器靠 TICK 活着：这里要一帧，之后 TICK 里会一直续（请求帧 ≠ 重绘，代价很小）
    if (w != 0) alg_widget_request_frame(w, static_cast<float>(kTooltipPollMs));
    return w;
}

int32_t ALG_CALL algui_tooltip_detach(alg_widget target) {
    if (target == 0) return 0;
    TooltipService* s = tooltip_service_for(alg_widget_window(target), false);
    if (s == nullptr) return 0;
    for (int32_t i = 0; i < s->host_count; ++i) {
        if (s->hosts[i].target != target) continue;
        if (s->shown_target == target) tooltip_hide_service(*s);
        if (s->popped_target == target) s->popped_target = 0;
        if (s->hover_target == target) {
            s->hover_target = 0;
            s->hover_ms = 0.0f;
        }
        s->hosts[i] = s->hosts[s->host_count - 1];      // 交换删除（顺序不重要）
        --s->host_count;
        return 1;
    }
    return 0;
}

int32_t ALG_CALL algui_tooltip_set_text(alg_widget target, const char* text_utf8) {
    if (target == 0) return 0;
    TooltipService* s = tooltip_service_for(alg_widget_window(target), false);
    if (s == nullptr) return 0;
    TooltipHost* h = tooltip_find_host(*s, target);
    if (h == nullptr) return 0;
    if (text_utf8 == nullptr || text_utf8[0] == '\0') return algui_tooltip_detach(target);
    copy_fit(std::string_view(text_utf8), h->text, sizeof(h->text));
    if (s->shown_target == target && s->widget != 0) {
        // 正显示着就跟着更新（尺寸可能变 ⇒ 重新算一次几何 —— 几何仍只有 tooltip_layout 一处）
        alg_widget_invalidate(s->widget);  // Clear the old bounds if the new tooltip is narrower.
        alg_widget_set_text(s->widget, h->text);
        alg_rect r{};
        tooltip_layout(s->widget, target, *s, &r);
        alg_widget_set_bounds(s->widget, &r);
        alg_widget_invalidate(s->widget);
    }
    return 1;
}

const char* ALG_CALL algui_tooltip_text(alg_widget target) {
    if (target == 0) return 0;
    TooltipService* s = tooltip_service_for(alg_widget_window(target), false);
    if (s == nullptr) return nullptr;
    TooltipHost* h = tooltip_find_host(*s, target);
    return h != nullptr ? h->text : nullptr;
}

void ALG_CALL algui_tooltip_show(alg_widget target) {
    if (target == 0) return;
    TooltipService* s = tooltip_service_for(alg_widget_window(target), false);
    if (s == nullptr) return;
    TooltipHost* h = tooltip_find_host(*s, target);
    if (h == nullptr) return;
    tooltip_show_host(*s, *h);          // 立即显示
}

void ALG_CALL algui_tooltip_hide(alg_widget target) {
    if (target == 0) return;
    TooltipService* s = tooltip_service_for(alg_widget_window(target), false);
    if (s == nullptr) return;
    if (s->shown_target == target) tooltip_hide_service(*s);
}

int32_t ALG_CALL algui_tooltip_visible(alg_widget target) {
    if (target == 0) return 0;
    TooltipService* s = tooltip_service_for(alg_widget_window(target), false);
    if (s == nullptr) return 0;
    return s->shown_target == target ? 1 : 0;
}

alg_widget ALG_CALL algui_tooltip_widget(alg_widget target) {
    if (target == 0) return 0;
    TooltipService* s = tooltip_service_for(alg_widget_window(target), false);
    if (s == 0 || s->shown_target != target) return 0;
    return s->widget;
}

void algui_caption_tooltip_update(alg_widget target, const char* text, bool dismiss) {
    if (text == nullptr) {
        algui_tooltip_detach(target);
        return;
    }
    if (dismiss) {
        if (auto* service = tooltip_service_for(alg_widget_window(target), false)) {
            service->popped_target = target;
            algui_tooltip_hide(target);
        }
        return;
    }
    const char* current = algui_tooltip_text(target);
    if (current == nullptr) algui_tooltip_attach(target, text);
    else if (std::string_view(current) != text) algui_tooltip_set_text(target, text);
}

void algui_tooltip_update_part(alg_widget target, const char* text, const alg_rect* anchor_rect) {
    if (target == 0) return;
    if (text == nullptr || text[0] == '\0') {
        algui_tooltip_detach(target);
        return;
    }
    if (algui_tooltip_text(target) == nullptr) {
        if (algui_tooltip_attach(target, text) == 0) return;
    }
    TooltipService* s = tooltip_service_for(alg_widget_window(target), false);
    if (s == nullptr) return;
    TooltipHost* h = tooltip_find_host(*s, target);
    if (h == nullptr) return;
    const bool new_has = anchor_rect != nullptr;
    const alg_rect new_r = anchor_rect != nullptr ? *anchor_rect : alg_rect{};
    const bool anchor_changed =
        (h->has_anchor != new_has) ||
        (new_has && (std::fabs(h->anchor.x - new_r.x) > 0.5f ||
                     std::fabs(h->anchor.y - new_r.y) > 0.5f ||
                     std::fabs(h->anchor.w - new_r.w) > 0.5f ||
                     std::fabs(h->anchor.h - new_r.h) > 0.5f));
    const bool text_changed = std::string_view(h->text) != text;
    copy_fit(std::string_view(text), h->text, sizeof(h->text));
    h->has_anchor = new_has;
    h->anchor = new_r;
    if (s->shown_target == target && s->widget != 0) {
        if (text_changed || anchor_changed) {
            alg_widget_invalidate(s->widget);
            alg_widget_set_text(s->widget, h->text);
            alg_rect r{};
            tooltip_layout(s->widget, target, *s, &r);
            alg_widget_set_bounds(s->widget, &r);
            alg_widget_invalidate(s->widget);
        }
    } else if (anchor_changed) {
        if (s->popped_target == target) s->popped_target = 0;
        if (s->hover_target == target) s->hover_ms = 0.0f;
    }
    if (s->widget != 0) {
        alg_widget_request_frame(s->widget, static_cast<float>(kTooltipPollMs));
    }
}

int32_t algui_tooltip_ctl_register_self(alg_engine engine) {
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = ALGUI_CLASS_TOOLTIP;
    cls.user_data_size = static_cast<uint32_t>(sizeof(TooltipState));
    cls.flags = 0;
    cls.cursor = ALG_CURSOR_ARROW;
    cls.proc = &tooltip_proc;
    cls.user = nullptr;
    return alg_widget_class_register(engine, &cls) ? 1 : 0;
}
