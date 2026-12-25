#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "extras_components.h"
#include "shared/extras_draw.h"
#include "shared/extras_util.h"
#include "shared/item_model.h"
#include "shared/popup_layer.h"
#include "shared/surface_color.h"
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

// 下拉框

constexpr uint32_t kComboMagic = 0x434D424Fu;   // 'CMBO'
constexpr alg_color kComboPopupBg {255, 255, 255, 255};

struct ComboState {
    uint32_t magic;
    std::vector<std::string> items;      ///< 固定项（库替调用方存字符串；项多请用模型）
    alg_item_model model{};              ///< 外部模型副本（row_count != nullptr = 有效）
    int32_t  selected = -1;              ///< 条目 id（与 list_view 的 selected 同一套语义）
    alg_widget popup =  0;         ///< 弹层内容容器（关掉之后这个句柄就失效了）
    alg_widget list =  0;          ///< 弹层里那个列表
    std::string find_buf;                ///< 输入前缀（type-ahead）；开/关弹层时清空
    algui_combo_box_change_fn on_change = nullptr;
    void* change_user = nullptr;
    algui_combo_box_dropdown_fn on_dropdown = nullptr;
    void* dropdown_user = nullptr;
    // 可编辑组合框。
    int32_t     editable = 0;            ///< 0 = CBS_DROPDOWNLIST（默认）；1 = CBS_DROPDOWN
    int32_t     suppress_edit = 0;       ///< 回填编辑框时抑制重复 on_text_change
    int32_t     opening = 0;             ///< 展开期间切换焦点至子编辑框时，避免 FOCUS_OUT 误关弹层
    alg_widget edit =  0;          ///< 内嵌单行编辑框（懒建）
    std::string custom_text;             ///< 可编辑模式当前文本真源
    algui_combo_box_text_fn on_text_change = nullptr;
    void*       text_change_user = nullptr;
    float       laid_x = 0, laid_y = 0, laid_w = 0, laid_h = 0;
};

constexpr float kComboArrowZone = 24.0f;
constexpr float kComboPopupExtraH = 6.0f;
constexpr float kComboPopupMaxH = 130.0f;
constexpr int32_t kComboPopupMinRows = 5;

/// 取第 id 条的显示文字（第 0 列）。返回"写进去的字节数"（不含 NUL）
int32_t combo_text(const ComboState& s, int32_t id, char* buf, int32_t cap);

// 前缀匹配只折叠 ASCII 字母的大小写。
bool combo_starts_with(const std::string& text, const std::string& prefix) {
    if (prefix.size() > text.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        char a = text[i];
        char b = prefix[i];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

int32_t combo_find(const ComboState& s, const std::string& prefix, int32_t from) {
    const int32_t n = s.model.row_count != nullptr ? s.model.row_count(s.model.user)
                                                   : static_cast<int32_t>(s.items.size());
    if (n <= 0 || prefix.empty()) return -1;
    if (from < 0 || from >= n) from = 0;
    char buf[256];
    for (int32_t k = 0; k < n; ++k) {
        const int32_t id = (from + k) % n;
        const int32_t len = combo_text(s, id, buf, static_cast<int32_t>(sizeof(buf)));
        if (len > 0 && combo_starts_with(std::string(buf, static_cast<size_t>(len)), prefix)) {
            return id;
        }
    }
    return -1;
}

int32_t combo_count(const ComboState& s) {
    if (s.model.row_count != nullptr) return s.model.row_count(s.model.user);
    return static_cast<int32_t>(s.items.size());
}

/// 取第 id 条的显示文字（第 0 列）。返回"写进去的字节数"（不含 NUL）
int32_t combo_text(const ComboState& s, int32_t id, char* buf, int32_t cap) {
    if (id < 0) return 0;
    if (s.model.cell_text != nullptr) {
        return s.model.cell_text(s.model.user, id, 0, buf, cap);
    }
    if (id >= static_cast<int32_t>(s.items.size())) return 0;
    const std::string& t = s.items[static_cast<size_t>(id)];
    const int32_t n = static_cast<int32_t>(t.size());
    if (buf != nullptr && cap > n) {
        std::memcpy(buf, t.data(), static_cast<size_t>(n));
        buf[n] = '\0';
    }
    return n;
}

/// 弹层里那个列表还活着吗（句柄过魔数校验，所以关掉之后这里自然为假）
alg_widget combo_live_list(ComboState& s) {
    if (s.list == 0 || state_of(s.list, kListMagic) == 0) {
        s.list = 0;
        s.popup = 0;
        return 0;
    }
    return s.list;
}

void combo_open(alg_widget self, ComboState& s);
void combo_close(alg_widget self, ComboState& s);

enum class EventBadgeKind {
    Header,
    Handled,
    Unhandled,
    Separator,
};

bool combo_event_badges_enabled(alg_widget self) {
    return style_num(self, "combo-event-badges", 0.0f) > 0.5f;
}

EventBadgeKind classify_event_combo_item(std::string_view raw, std::string_view& out_label) {
    if (raw.starts_with("\xE2\x94\x80\xE2\x94\x80") || raw.starts_with("---")) {
        out_label = {};
        return EventBadgeKind::Separator;
    }
    if (raw.starts_with("\xE2\x88\x9A ")) { // "√ "
        out_label = raw.substr(4);
        return EventBadgeKind::Handled;
    }
    if (raw.starts_with("\xE2\x9C\x93 ")) { // "✓ "
        out_label = raw.substr(4);
        return EventBadgeKind::Handled;
    }
    if (raw.starts_with("   ")) {
        out_label = raw.substr(3);
        return EventBadgeKind::Unhandled;
    }
    out_label = raw;
    return EventBadgeKind::Header;
}

bool combo_item_is_separator(alg_widget self, const ComboState& s, int32_t id) {
    if (!combo_event_badges_enabled(self) || id < 0) return false;
    char buf[64]{};
    const int32_t len = combo_text(s, id, buf, static_cast<int32_t>(sizeof(buf)));
    if (len <= 0) return false;
    std::string_view lbl;
    return classify_event_combo_item(std::string_view(buf, static_cast<size_t>(len)), lbl) ==
           EventBadgeKind::Separator;
}

int32_t ALG_CALL combo_event_draw_cell(alg_widget list, alg_canvas* canvas, int32_t id,
                                       int32_t /*column*/, const alg_rect* cell_rect, void* user) {
    if (canvas == nullptr || cell_rect == nullptr) return 0;
    alg_widget self = alg_widget_from_user(user);
    auto* s = static_cast<ComboState*>(state_of(self, kComboMagic));
    if (s == nullptr) return 0;

    char buf[256]{};
    const int32_t len = combo_text(*s, id, buf, static_cast<int32_t>(sizeof(buf)));
    if (len <= 0) return 0;

    std::string_view label_sv;
    const EventBadgeKind kind = classify_event_combo_item(
        std::string_view(buf, static_cast<size_t>(len)), label_sv);

    const alg_color pop_bg = alg_widget_style_color(
        self, ALGUI_STYLE_COMBO_POPUP_BG,
        alg_widget_style_color(self, ALG_STYLE_BACKGROUND, kComboPopupBg, ALG_STATE_NORMAL),
        ALG_STYLE_ANY_STATE);
    const auto colors = algui::extras::semantic_colors(self, pop_bg);
    const bool dark = algui::extras::is_dark_surface(colors.surface);
    const alg_rect r = *cell_rect;

    if (kind == EventBadgeKind::Separator) {
        // 用弹层底色覆盖悬停背景后绘制居中的分隔线。
        alg_canvas_fill_rect(canvas, &r, pop_bg);
        const float line_y = std::floor(r.y + r.h * 0.5f);
        const alg_rect line{r.x + 8.0f, line_y, std::max(0.0f, r.w - 16.0f), 1.0f};
        const alg_color sep_col = dark ? alg_color{68, 70, 78, 255} : alg_color{212, 217, 226, 255};
        if (line.w > 0.0f) alg_canvas_fill_rect(canvas, &line, sep_col);
        return 1;
    }

    const std::string label(label_sv);
    if (kind == EventBadgeKind::Header) {
        const alg_color hdr_col = dark ? alg_color{150, 156, 168, 255} : alg_color{106, 114, 128, 255};
        const alg_rect tr{r.x + 8.0f, r.y, std::max(0.0f, r.w - 16.0f), r.h};
        if (tr.w > 0.0f) {
            alg_canvas_push_clip_rect(canvas, &tr);
            alg_canvas_draw_text(canvas, list, label.c_str(), &tr, hdr_col, ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
            alg_canvas_pop_clip(canvas);
        }
        return 1;
    }

    constexpr float kTextIndent = 24.0f;
    if (kind == EventBadgeKind::Handled) {
        // 1) 淡翠绿微高亮底纹（与暗/亮色主题及悬停紫高亮和谐叠加）
        const alg_rect row_bg{r.x + 2.0f, r.y + 1.0f, std::max(0.0f, r.w - 4.0f), std::max(0.0f, r.h - 2.0f)};
        const alg_color tint = dark ? alg_color{34, 197, 94, 28} : alg_color{22, 163, 74, 24};
        if (row_bg.w > 2.0f && row_bg.h > 2.0f) {
            alg_canvas_fill_round_rect(canvas, &row_bg, 3.0f, tint);
        }
        // 2) 左侧 Fluent 抗锯齿矢量勾选号
        const float tick_sz = 13.0f;
        const alg_rect tick_box{r.x + 6.0f, r.y + (r.h - tick_sz) * 0.5f, tick_sz, tick_sz};
        const alg_color tick_col = dark ? alg_color{74, 222, 128, 255} : alg_color{22, 163, 74, 255};
        draw_fluent_tick(canvas, tick_box, tick_col, 0.16f);

        // 3) 右侧紧凑「已存在」圆角胶囊徽章（留足与右侧滚动条间距）
        constexpr float kBadgeW = 42.0f;
        constexpr float kBadgeH = 16.0f;
        constexpr float kBadgeRightPad = 10.0f;
        float text_right = r.x + r.w - 8.0f;
        if (r.w >= 120.0f) {
            const alg_rect badge{r.x + r.w - kBadgeW - kBadgeRightPad,
                                 r.y + (r.h - kBadgeH) * 0.5f,
                                 kBadgeW, kBadgeH};
            const alg_color b_bg  = dark ? alg_color{20, 83, 45, 175} : alg_color{220, 252, 231, 255};
            const alg_color b_bd  = dark ? alg_color{74, 222, 128, 125} : alg_color{134, 239, 172, 255};
            const alg_color b_txt = dark ? alg_color{167, 243, 208, 255} : alg_color{21, 128, 61, 255};
            alg_canvas_fill_round_rect(canvas, &badge, 3.5f, b_bg);
            alg_canvas_stroke_round_rect(canvas, &badge, 3.5f, b_bd, 1.0f);
            if (!alg_canvas_draw_text_sized(canvas, list, "已存在", &badge, b_txt,
                                            ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE, 10.0f)) {
                alg_canvas_draw_text(canvas, list, "已存在", &badge, b_txt,
                                     ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE);
            }
            text_right = badge.x - 6.0f;
        }

        // 4) 半粗高亮事件名称
        const alg_rect tr{r.x + kTextIndent, r.y, std::max(0.0f, text_right - (r.x + kTextIndent)), r.h};
        const alg_color fg = colors.text;
        if (tr.w > 0.0f) {
            alg_canvas_push_clip_rect(canvas, &tr);
            if (!alg_canvas_draw_text_weighted(canvas, list, label.c_str(), &tr, fg,
                                               ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 600)) {
                alg_canvas_draw_text(canvas, list, label.c_str(), &tr, fg, ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
            }
            alg_canvas_pop_clip(canvas);
        }
        return 1;
    }

    // 未处理事件与其他事件左对齐，使用较浅的文字颜色。
    const alg_rect tr{r.x + kTextIndent, r.y, std::max(0.0f, r.w - kTextIndent - 8.0f), r.h};
    const alg_color fg = dark ? alg_color{168, 173, 184, 255} : alg_color{94, 102, 116, 255};
    if (tr.w > 0.0f) {
        alg_canvas_push_clip_rect(canvas, &tr);
        alg_canvas_draw_text(canvas, list, label.c_str(), &tr, fg, ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
        alg_canvas_pop_clip(canvas);
    }
    return 1;
}

void combo_sync_edit_text(ComboState& s, const std::string& txt) {
    s.custom_text = txt;
    if (s.edit != 0) {
        s.suppress_edit = 1;
        alg_widget_set_text(s.edit, txt.c_str());
        algui_edit_box_set_caret(s.edit, 0x3FFFFFFF);
        s.suppress_edit = 0;
    }
}

void combo_sync_edit_layout(alg_widget self, ComboState& s) {
    if (s.edit == 0) return;
    const alg_rect body = alg_widget_get_bounds(self);
    s.laid_x = body.x; s.laid_y = body.y; s.laid_w = body.w; s.laid_h = body.h;
    alg_widget_set_visible(s.edit, s.editable != 0 ? 1 : 0);
    if (s.editable == 0 || body.w <= 2.0f || body.h <= 2.0f) return;
    const float inset = 1.0f;
    const alg_rect er{body.x + inset, body.y + inset,
                      std::max(4.0f, body.w - kComboArrowZone - inset),
                      std::max(4.0f, body.h - inset * 2.0f)};
    alg_widget_set_bounds(s.edit, &er);
    const alg_color bg = alg_widget_style_color(self, ALG_STYLE_BACKGROUND,
                                                alg_color{255, 255, 255, 255}, ALG_STATE_NORMAL);
    const alg_color fg = alg_widget_style_color(
        self, ALGUI_STYLE_COMBO_TEXT,
        alg_widget_style_color(self, ALG_STYLE_TEXT_COLOR, algui::extras::semantic_colors(self, bg).text,
                               ALG_STATE_NORMAL),
        ALG_STATE_NORMAL);
    alg_widget_set_style_color_all(s.edit, ALG_STYLE_BACKGROUND, bg);
    alg_widget_set_style_color_all(s.edit, ALG_STYLE_TEXT_COLOR, fg);
    alg_widget_set_style_number(s.edit, ALG_STYLE_BORDER_WIDTH, 0.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(s.edit, ALG_STYLE_BORDER_RADIUS, 0.0f, ALG_STYLE_ANY_STATE);
}

void ALG_CALL combo_edit_on_change(alg_widget edit, void* user) {
    alg_widget self = alg_widget_from_user(user);
    auto* s = static_cast<ComboState*>(state_of(self, kComboMagic));
    if (s == nullptr || s->suppress_edit != 0) return;
    const char* txt = alg_widget_get_text(edit);
    s->custom_text = txt != nullptr ? txt : "";
    // 修改输入时清除选中项，列表展开时滚到第一个匹配项。
    s->selected = -1;
    if (alg_widget list = combo_live_list(*s)) {
        algui_list_view_clear_selection(list);
        if (!s->custom_text.empty()) {
            const int32_t hit = combo_find(*s, s->custom_text, 0);
            if (hit >= 0) algui_list_view_scroll_to_row(list, hit);
        }
    }
    if (s->on_text_change != nullptr) {
        s->on_text_change(self, s->custom_text.c_str(), s->text_change_user);
    }
}

void combo_set_value(alg_widget self, ComboState& s, int32_t id);

int32_t ALG_CALL combo_edit_on_key(alg_widget /*edit*/, int32_t key, int32_t /*shift*/,
                                   int32_t /*ctrl*/, int32_t alt, void* user) {
    alg_widget self = alg_widget_from_user(user);
    auto* s = static_cast<ComboState*>(state_of(self, kComboMagic));
    if (s == nullptr) return 0;
    const bool open = combo_live_list(*s) != 0;
    if (alt != 0 && key == ALG_KEY_DOWN) {
        if (open) combo_close(self, *s);
        else combo_open(self, *s);
        return 1;
    }
    if (key == ALG_KEY_ESCAPE && open) {
        combo_close(self, *s);
        return 1;
    }
    if (key == ALG_KEY_ENTER && open) {
        combo_close(self, *s);
        return 1;
    }
    if (key == ALG_KEY_TAB && open) {
        combo_close(self, *s);
        return 0;
    }
    if (key == ALG_KEY_DOWN || key == ALG_KEY_UP) {
        const int32_t n = combo_count(*s);
        if (n <= 0) return 1;
        const int32_t step = key == ALG_KEY_DOWN ? 1 : -1;
        int32_t next = s->selected < 0 ? (step > 0 ? 0 : n - 1) : s->selected + step;
        if (next < 0) next = 0;
        if (next >= n) next = n - 1;
        combo_set_value(self, *s, next);
        return 1;
    }
    return 0;
}

void ALG_CALL combo_edit_on_focus(alg_widget /*edit*/, int32_t focused, void* user) {
    if (focused != 0) return;
    alg_widget self = alg_widget_from_user(user);
    auto* s = static_cast<ComboState*>(state_of(self, kComboMagic));
    if (s == nullptr) return;
    alg_widget list = combo_live_list(*s);
    if (list == 0) return;
    alg_window win = alg_widget_window(self);
    alg_widget cur = win != 0 ? alg_window_focused_widget(win) : 0;
    if (cur == self || cur == list || cur == s->popup) return;
    combo_close(self, *s);
}

void combo_ensure_edit(alg_widget self, ComboState& s) {
    if (s.edit != 0) return;
    const alg_rect z{0, 0, 10, 10};
    s.edit = alg_widget_create_ex(self, ALGUI_CLASS_EDIT_BOX, &z);
    if (s.edit == 0) return;
    algui_edit_box_on_change(s.edit, &combo_edit_on_change, alg_widget_to_user(self));
    alg_widget_on_key(s.edit, &combo_edit_on_key, alg_widget_to_user(self));
    alg_widget_on_focus(s.edit, &combo_edit_on_focus, alg_widget_to_user(self));
    if (!s.custom_text.empty()) {
        combo_sync_edit_text(s, s.custom_text);
    } else if (s.selected >= 0) {
        char buf[256]{};
        const int32_t len = combo_text(s, s.selected, buf, static_cast<int32_t>(sizeof(buf)));
        if (len > 0) combo_sync_edit_text(s, std::string(buf, static_cast<size_t>(len)));
    }
    combo_sync_edit_layout(self, s);
}

/// 值变了：更新显示 + 把弹层里的列表同步过去（键盘/type-ahead/点选都走这一条）+ 回调一次。
/// 同步放这里而不是各调用点："值"只有一个真源，列表的选中只是它的投影。
void combo_set_value(alg_widget self, ComboState& s, int32_t id) {
    if (id == s.selected) return;
    s.selected = id;
    if (id >= 0) {
        char buf[256]{};
        const int32_t len = combo_text(s, id, buf, static_cast<int32_t>(sizeof(buf)));
        combo_sync_edit_text(s, len > 0 ? std::string(buf, static_cast<size_t>(len)) : std::string());
    }
    if (alg_widget list = combo_live_list(s)) {
        algui_list_view_set_selected(list, id);
        if (id >= 0) algui_list_view_scroll_to_row(list, id);
    }
    alg_widget_invalidate(self);
    if (s.on_change != nullptr) s.on_change(self, id, s.change_user);
}

void ALG_CALL combo_list_select(alg_widget list, int32_t id, void* user) {
    alg_widget self = alg_widget_from_user(user);
    auto* s = static_cast<ComboState*>(state_of(self, kComboMagic));
    if (s == nullptr) return;
    if (combo_item_is_separator(self, *s, id)) {
        // 分隔线不可选中，保持列表停留在原选中项且不关闭弹层
        algui_list_view_set_selected(list, s->selected);
        return;
    }
    combo_set_value(self, *s, id);
    // 方向键立即更新选中值，鼠标点选才关闭。
    // 判据用"列表此刻按着没有"：点选发生在它的 POINTER_DOWN 里（那时是 PRESSED 态），
    // 而↑↓改选中时不按鼠标 —— 否则开着列表按一下方向键就自己收起来了，很难用。
    if (alg_widget_get_state(list) == ALG_STATE_PRESSED) algui_combo_box_close(self);
}

void combo_open(alg_widget self, ComboState& s) {
    if (combo_live_list(s) != 0) return;              // 已经开着
    algui_tooltip_hide(self);
    // 创建弹层前通知应用，以便按需填充列表。
    if (s.on_dropdown != nullptr && s.on_dropdown(self, s.dropdown_user) != 0) return;
    s.find_buf.clear();                                     // 每次弹出都从"空前缀"开始找

    const alg_rect body = alg_widget_get_bounds(self);
    const int32_t n = combo_count(s);
    const float row_h = style_num(self, ALGUI_STYLE_COMBO_ROW_H, 24.0f);
    const float max_h = style_num(self, ALGUI_STYLE_COMBO_POPUP_H, kComboPopupMaxH);
    const int32_t max_rows = static_cast<int32_t>(
        style_num(self, ALGUI_STYLE_COMBO_POPUP_ITEMS, static_cast<float>(kComboPopupMinRows)));
    // 空列表仍预留一行。
    int32_t rows = n > 0 ? n : kComboPopupMinRows;
    if (rows > max_rows && max_rows > 0) rows = max_rows;
    if (rows < 1) rows = 1;
    float list_h = static_cast<float>(rows) * row_h + kComboPopupExtraH;
    if (list_h > max_h) list_h = max_h;
    const float list_w = style_num(self, ALGUI_STYLE_COMBO_POPUP_W, 0.0f);
    const bool event_badges = combo_event_badges_enabled(self);
    float popup_w = list_w > 0.0f ? list_w : body.w;

    // 下方空间不足时尝试向上展开。
    const alg_rect root_rect = alg_widget_get_bounds(top_ancestor(self));
    if (event_badges && list_w <= 0.0f && popup_w < 264.0f) {
        popup_w = std::min(264.0f, std::max(body.w, root_rect.w - 16.0f));
    }
    float pop_x = body.x;
    if (pop_x + popup_w > root_rect.x + root_rect.w - 4.0f) {
        pop_x = std::max(root_rect.x + 4.0f, root_rect.x + root_rect.w - 4.0f - popup_w);
    }
    const float gap = 2.0f;
    float y = body.y + body.h + gap;
    const float below = root_rect.y + root_rect.h - y;
    if (below < list_h) {
        const float above = body.y - gap - root_rect.y;
        if (above > below) {
            list_h = above < list_h ? above : list_h;       // 往上弹，能放多少放多少
            y = body.y - gap - list_h;
        } else {
            list_h = below;                                 // 留在下方，缩到窗口底
        }
    }
    if (list_h < row_h + kComboPopupExtraH) list_h = row_h + kComboPopupExtraH;

    alg_popup_desc desc{};
    desc.struct_size = sizeof(desc);
    desc.owner = self;
    desc.x = pop_x;
    desc.y = y;
    desc.w = popup_w;
    desc.h = list_h;
    desc.close_on_outside = 1;
    alg_widget panel = algui_popup_open(&desc);
    if (panel == 0) return;

    // 弹层默认继承组合框的底色和描边。
    const alg_color pop_bg = alg_widget_style_color(
        self, ALGUI_STYLE_COMBO_POPUP_BG,
        alg_widget_style_color(self, ALG_STYLE_BACKGROUND, kComboPopupBg, ALG_STATE_NORMAL),
        ALG_STYLE_ANY_STATE);
    const auto colors = algui::extras::semantic_colors(self, pop_bg);
    alg_widget_set_style_color_all(panel, ALGUI_STYLE_POPUP_BG, pop_bg);
    alg_widget_set_style_color_all(
        panel, ALGUI_STYLE_POPUP_BORDER,
        alg_widget_style_color(self, ALGUI_STYLE_COMBO_POPUP_BORDER,
                               alg_widget_style_color(self, ALG_STYLE_BORDER_COLOR, kPopupBorder,
                                                      ALG_STATE_NORMAL),
                               ALG_STYLE_ANY_STATE));
    const float pop_rad = style_num(self, ALGUI_STYLE_POPUP_RADIUS, 6.0f);
    alg_widget_set_style_number(panel, ALGUI_STYLE_POPUP_RADIUS, pop_rad, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(panel, ALGUI_STYLE_POPUP_PAD, 1.0f, ALG_STYLE_ANY_STATE);

    // 列表：复用 list_view（1 列、不画表头）→ 虚拟化 + 滚动条全套 + 键盘导航全都白拿。
    // 内缩 = 面板的 popup-pad（以 panel 自身坐标为基准，兼顾窗内弹层与跨窗口 OS 弹层）。
    const float pad = style_num(panel, ALGUI_STYLE_POPUP_PAD, 1.0f);
    const alg_rect pb = alg_widget_get_bounds(panel);
    const alg_rect inner{pb.x + pad, pb.y + pad, pb.w - pad * 2.0f, pb.h - pad * 2.0f};
    alg_widget list = alg_widget_create_ex(panel, ALGUI_CLASS_LIST_VIEW, &inner);
    if (list == 0) { algui_popup_close(panel); return; }
    // 焦点留在组合框，否则点选时表格编辑器会在选中回调前失焦并提交旧值。
    alg_widget_set_focusable(list, 0);
    const float widths[1] = {event_badges ? 0.0f : inner.w};
    const char* titles[1] = {""};
    algui_list_view_set_columns(list, widths, titles, 1);
    alg_widget_set_style_number(list, ALGUI_STYLE_LIST_HEADER_HEIGHT, 0.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(list, ALGUI_STYLE_LIST_ROW_HEIGHT, row_h, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(list, ALGUI_STYLE_LIST_CELL_PAD, 8.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color_all(list, ALG_STYLE_BACKGROUND, alg_color{0, 0, 0, 0});  // 露出面板的圆角底
    alg_widget_set_style_color_all(
        list, ALG_STYLE_TEXT_COLOR,
        alg_widget_style_color(self, ALGUI_STYLE_COMBO_TEXT,
                               alg_widget_style_color(self, ALG_STYLE_TEXT_COLOR,
                                                      colors.text, ALG_STATE_NORMAL),
                               ALG_STYLE_ANY_STATE));
    alg_widget_set_style_color_all(list, ALGUI_STYLE_LIST_HOVER_COLOR,
                                   alg_widget_style_color(self, ALGUI_STYLE_COMBO_HOVER_BG,
                                                          colors.hover, ALG_STYLE_ANY_STATE));
    alg_widget_set_style_color_all(list, ALGUI_STYLE_LIST_SELECT_COLOR,
                                   alg_widget_style_color(self, ALGUI_STYLE_COMBO_SELECT_BG,
                                                          colors.selected, ALG_STYLE_ANY_STATE));
    // 暗色下拉弹窗自动继承暗色滚动条配色，避免露出浅灰条
    const alg_color def_sb = algui::extras::is_dark_surface(colors.surface)
        ? alg_color{106, 106, 110, 210} : alg_color{140, 148, 164, 190};
    alg_widget_set_style_color_all(
        list, ALGUI_STYLE_SCROLLBAR_COLOR,
        alg_widget_style_color(self, ALGUI_STYLE_SCROLLBAR_COLOR, def_sb, ALG_STYLE_ANY_STATE));
    if (s.model.row_count != nullptr) {
        algui_list_view_set_model(list, &s.model);
    } else {
        for (const std::string& t : s.items) {
            const char* one[1] = {t.c_str()};
            algui_list_view_add_row(list, one, 1);
        }
    }
    if (event_badges) {
        algui_list_view_on_draw_cell(list, &combo_event_draw_cell, alg_widget_to_user(self));
    }
    algui_list_view_on_select(list, &combo_list_select, alg_widget_to_user(self));
    algui_list_view_set_selected(list, s.selected);
    // 展开时滚动到当前值。
    if (s.selected >= 0) algui_list_view_scroll_to_row(list, s.selected);

    s.popup = panel;
    s.list = list;

    // 焦点留在组合框，键盘事件由组合框转交列表。
    if (s.editable != 0 && s.edit != 0) {
        s.opening = 1;
        alg_widget_set_focus(s.edit);
        s.opening = 0;
    } else {
        alg_widget_set_focus(self);
    }
    alg_widget_invalidate(self);
}

void combo_close(alg_widget self, ComboState& s) {
    alg_widget panel = s.popup;
    s.popup = 0;
    s.list = 0;
    if (panel != 0) algui_popup_close(panel);
    alg_widget_invalidate(self);
}

void combo_paint(alg_widget self, ComboState& s, alg_canvas* canvas) {
    const alg_rect body = alg_widget_get_bounds(self);
    int32_t slot = alg_widget_get_state(self);
    int32_t index = (slot >= 0 && slot < ALG_STATE_COUNT) ? slot : ALG_STATE_NORMAL;
    // 展开时使用悬停样式。
    const bool open = s.list != 0 && state_of(s.list, kListMagic) != 0;
    if (open && index != ALG_STATE_PRESSED && index != ALG_STATE_DISABLED) index = ALG_STATE_HOVER;

    const alg_color norm_bg = alg_widget_style_color(
        self, ALG_STYLE_BACKGROUND, alg_color{255, 255, 255, 255}, ALG_STATE_NORMAL);
    const auto defaults = algui::extras::palette(norm_bg);
    const alg_color base = index == ALG_STATE_PRESSED ? defaults.pressed
                         : index == ALG_STATE_HOVER ? defaults.hover : defaults.surface;
    const alg_color bg = alg_widget_style_color(self, ALG_STYLE_BACKGROUND, base, index);
    const auto colors = algui::extras::semantic_colors(self, bg);
    const alg_color border = alg_widget_style_color(self, ALG_STYLE_BORDER_COLOR,
                                                    colors.border, index);
    const float radius = style_num(self, ALG_STYLE_BORDER_RADIUS, 6.0f);
    const float bw = style_num(self, ALG_STYLE_BORDER_WIDTH, 1.0f);
    if (bg.a > 0) alg_canvas_fill_round_rect(canvas, &body, radius, bg);
    if (border.a > 0 && bw > 0.0f && body.w > bw && body.h > bw) {
        const float ins = bw * 0.5f;
        const alg_rect br{body.x + ins, body.y + ins, body.w - bw, body.h - bw};
        alg_canvas_stroke_round_rect(canvas, &br, std::max(0.0f, radius - ins), border, bw);
    }

    if (s.editable != 0 && s.edit != 0) {
        combo_sync_edit_layout(self, s);
    } else {
        // 显示选中项或占位文本。
        char text[256] = {0};
        int32_t len = 0;
        if (s.selected >= 0) {
            len = combo_text(s, s.selected, text, static_cast<int32_t>(sizeof(text)));
        } else {
            const char* ph = alg_widget_style_string(self, ALGUI_STYLE_COMBO_PLACEHOLDER, "",
                                                     ALG_STYLE_ANY_STATE);
            if (ph != nullptr) {
                len = static_cast<int32_t>(std::strlen(ph));
                if (len > static_cast<int32_t>(sizeof(text)) - 1) len = static_cast<int32_t>(sizeof(text)) - 1;
                std::memcpy(text, ph, static_cast<size_t>(len));
                text[len] = '\0';
            }
        }
        // 为箭头预留 24px，左边距使用 padding-x。
        const float pad_l = style_num(self, ALG_STYLE_PADDING_X, 8.0f);
        const alg_rect tr{body.x + pad_l, body.y,
                          std::max(0.0f, body.w - kComboArrowZone - pad_l), body.h};
        const alg_color fg = alg_widget_style_color(self, ALGUI_STYLE_COMBO_TEXT,
                                                    alg_widget_style_color(self, ALG_STYLE_TEXT_COLOR,
                                                                           index == ALG_STATE_DISABLED ? colors.disabled : colors.text,
                                                                           index),
                                                    index);
        if (len > 0 && tr.w > 0.0f) {
            if (combo_event_badges_enabled(self)) {
                std::string_view lbl_sv;
                const EventBadgeKind kind = classify_event_combo_item(
                    std::string_view(text, static_cast<size_t>(len)), lbl_sv);
                const alg_color accent = colors.success;
                if (kind == EventBadgeKind::Handled) {
                    const float tsz = 12.0f;
                    const alg_rect tbox{tr.x, tr.y + (tr.h - tsz) * 0.5f, tsz, tsz};
                    draw_fluent_tick(canvas, tbox, accent, 0.16f);
                    const alg_rect ttxt{tr.x + 16.0f, tr.y, std::max(0.0f, tr.w - 16.0f), tr.h};
                    const std::string clean(lbl_sv);
                    if (ttxt.w > 0.0f) {
                        alg_canvas_push_clip_rect(canvas, &ttxt);
                        if (!alg_canvas_draw_text_weighted(canvas, self, clean.c_str(), &ttxt, fg,
                                                           ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE, 600)) {
                            alg_canvas_draw_text(canvas, self, clean.c_str(), &ttxt, fg,
                                                 ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
                        }
                        alg_canvas_pop_clip(canvas);
                    }
                } else if (kind == EventBadgeKind::Header &&
                           lbl_sv.find("\xE5\xB7\xB2\xE5\xAD\x98\xE5\x9C\xA8") != std::string_view::npos) {
                    const float dot = 6.0f;
                    const alg_rect dr{tr.x + 1.0f, tr.y + (tr.h - dot) * 0.5f, dot, dot};
                    alg_canvas_fill_ellipse(canvas, &dr, accent);
                    const alg_rect ttxt{tr.x + 12.0f, tr.y, std::max(0.0f, tr.w - 12.0f), tr.h};
                    if (ttxt.w > 0.0f) {
                        alg_canvas_push_clip_rect(canvas, &ttxt);
                        alg_canvas_draw_text(canvas, self, text, &ttxt, fg, ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
                        alg_canvas_pop_clip(canvas);
                    }
                } else {
                    const std::string clean(lbl_sv);
                    alg_canvas_push_clip_rect(canvas, &tr);
                    alg_canvas_draw_text(canvas, self, clean.c_str(), &tr, fg, ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
                    alg_canvas_pop_clip(canvas);
                }
            } else {
                alg_canvas_draw_text(canvas, self, text, &tr, fg, ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
            }
        }
    }

    // 展开时箭头朝上。
    const alg_color arrow = alg_widget_style_color(self, ALGUI_STYLE_COMBO_ARROW, colors.secondary,
                                                   index);
    const float cx = body.x + body.w - kComboArrowZone * 0.5f;
    const float cy = body.y + body.h * 0.5f;
    const float arm = std::clamp(body.h * 0.16f, 3.2f, 4.4f);
    draw_fluent_chevron(canvas, cx, cy, open ? 2 : 3, arm, 1.3f, arrow);
}

int32_t ALG_CALL combo_box_proc(alg_widget self, int32_t event,
                               const alg_widget_event_info* info, void* /*user*/) {
    auto raw = alg_widget_user_data(self);
    if (raw == nullptr) return 0;

    if (event == ALG_WE_INIT) {
        auto* fresh = new (raw) ComboState();      // 带 vector 的状态必须 placement new
        fresh->magic = kComboMagic;
        fresh->selected = -1;
        fresh->popup = 0;
        fresh->list = 0;
        fresh->on_change = nullptr;
        fresh->change_user = nullptr;
        return 1;
    }

    auto* s = static_cast<ComboState*>(raw);
    if (event == ALG_WE_DESTROY) {
        if (s->magic == kComboMagic) {
            // 控件死了，弹层不能留着（它会铺满窗口、吃掉所有点击）
            if (s->popup != 0) algui_popup_close(s->popup);
            s->popup = 0;
            s->list = 0;
            s->~ComboState();
        }
        return 0;
    }
    if (s->magic != kComboMagic) return 0;

    switch (event) {
        case ALG_WE_PAINT: {
            if (info->canvas == nullptr) return 0;
            combo_paint(self, *s, info->canvas);
            return 1;
        }

        case ALG_WE_POINTER_DOWN: {
            if (s->editable != 0) {
                const alg_rect body = alg_widget_get_bounds(self);
                if (info->x >= body.w - kComboArrowZone) {
                    algui_combo_box_set_open(self, combo_live_list(*s) == 0 ? 1 : 0);
                } else if (s->edit != 0) {
                    alg_widget_set_focus(s->edit);
                }
                return 1;
            }
            // 点框体 = 开/关（弹层开着时点击先被底板接走，所以这里的"关"主要是键盘路径）
            algui_combo_box_set_open(self, combo_live_list(*s) == 0 ? 1 : 0);
            return 1;
        }

        case ALG_WE_KEY_DOWN: {
            // 焦点一直在框体上（开与不开都是），所以键盘语义只有这一处：
            const bool open = combo_live_list(*s) != 0;
            const int32_t n = combo_count(*s);
            if (info->key == ALG_KEY_TAB) {
                if (open) combo_close(self, *s);
                return 0;   // 关掉弹层后放行，让窗口继续 Tab 焦点导航
            }
            if (info->key == ALG_KEY_ESCAPE) {
                if (open) { combo_close(self, *s); return 1; }
                return 0;
            }
            if (info->key == ALG_KEY_ENTER) {
                if (open) { combo_close(self, *s); return 1; }   // 值已经跟着走了
                return 0;
            }
            if (info->key == ALG_KEY_SPACE && open) {
                combo_close(self, *s);
                return 1;
            }
            if (info->key == ALG_KEY_HOME || info->key == ALG_KEY_END) {
                if (n <= 0) return 1;
                combo_set_value(self, *s, info->key == ALG_KEY_HOME ? 0 : n - 1);
                return 1;
            }
            if (info->key == ALG_KEY_DOWN || info->key == ALG_KEY_UP) {
                if (n <= 0) return 1;
                const int32_t step = info->key == ALG_KEY_DOWN ? 1 : -1;
                int32_t next = s->selected < 0 ? (step > 0 ? 0 : n - 1) : s->selected + step;
                while (next >= 0 && next < n && combo_item_is_separator(self, *s, next)) {
                    next += step;
                }
                if (next < 0) next = 0;
                if (next >= n) next = n - 1;
                if (!combo_item_is_separator(self, *s, next)) {
                    combo_set_value(self, *s, next);      // 开/关都一样：改值，列表跟着（投影）
                }
                return 1;
            }
            if (info->key == ALG_KEY_ENTER || info->key == ALG_KEY_SPACE ||
                (info->alt && info->key == ALG_KEY_DOWN)) {
                combo_open(self, *s);
                return 1;
            }
            return 0;
        }

        case ALG_WE_FOCUS_OUT:
            if (s->opening != 0) return 0;
            // 失焦就收（Tab 走到别的控件时弹层不该赖着）。可编辑模式下若焦点切到子编辑框也不收。
            if (combo_live_list(*s) != 0) combo_close(self, *s);
            return 0;

        case ALG_WE_TEXT_INPUT: {
            // 输入字符时定位到第一个前缀匹配项。
            if (info->text_utf8 == nullptr || info->text_utf8[0] == '\0') return 0;
            if (combo_count(*s) <= 0) return 0;
            s->find_buf += info->text_utf8;
            int32_t hit = combo_find(*s, s->find_buf, s->selected + 1);
            if (hit < 0) {
                s->find_buf.assign(info->text_utf8);
                hit = combo_find(*s, s->find_buf, s->selected + 1);
            }
            if (hit >= 0) combo_set_value(self, *s, hit);   // 值即选中，列表是它的投影
            return 1;                                        // 此批字符已处理
        }

        default:
            return 0;
    }
}

} // namespace

// 下拉框公开 API

int32_t ALG_CALL algui_combo_box_add_item(alg_widget widget, const char* text_utf8) {
    auto* s = static_cast<ComboState*>(state_of(widget, kComboMagic));
    if (s == nullptr || text_utf8 == nullptr) return -1;
    if (combo_live_list(*s) != 0) algui_combo_box_close(widget);   // 开着时改数据：先收
    s->items.emplace_back(text_utf8);
    alg_widget_invalidate(widget);
    return static_cast<int32_t>(s->items.size()) - 1;
}

void ALG_CALL algui_combo_box_set_model(alg_widget widget, const alg_item_model* model) {
    auto* s = static_cast<ComboState*>(state_of(widget, kComboMagic));
    if (s == nullptr) return;
    if (combo_live_list(*s) != 0) algui_combo_box_close(widget);
    s->model = algui::extras::copy_item_model(model);
    if (s->selected >= combo_count(*s)) s->selected = -1;
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_combo_box_count(alg_widget widget) {
    auto* s = static_cast<ComboState*>(state_of(widget, kComboMagic));
    return s != nullptr ? combo_count(*s) : 0;
}

int32_t ALG_CALL algui_combo_box_selected(alg_widget widget) {
    auto* s = static_cast<ComboState*>(state_of(widget, kComboMagic));
    return s != nullptr ? s->selected : -1;
}

void ALG_CALL algui_combo_box_set_selected(alg_widget widget, int32_t id) {
    auto* s = static_cast<ComboState*>(state_of(widget, kComboMagic));
    if (s == nullptr) return;
    const int32_t n = combo_count(*s);
    if (id < -1) id = -1;
    if (id >= n) id = n - 1;
    s->find_buf.clear();                         // 程序化改值 = 新的查找起点
    if (id != s->selected) {
        // combo_set_value 在回调前已同步列表，回调后控件可能已销毁。
        combo_set_value(widget, *s, id);
        return;
    }
    if (alg_widget list = combo_live_list(*s)) {
        algui_list_view_set_selected(list, id);
        if (id >= 0) algui_list_view_scroll_to_row(list, id);
    }
}

int32_t ALG_CALL algui_combo_box_find(alg_widget widget, const char* prefix_utf8, int32_t from) {
    auto* s = static_cast<ComboState*>(state_of(widget, kComboMagic));
    if (s == nullptr || prefix_utf8 == nullptr || prefix_utf8[0] == '\0') return -1;
    return combo_find(*s, std::string(prefix_utf8), from);
}

void ALG_CALL algui_combo_box_on_dropdown(alg_widget widget, algui_combo_box_dropdown_fn fn,
                                          void* user) {
    auto* s = static_cast<ComboState*>(state_of(widget, kComboMagic));
    if (s == nullptr) return;
    s->on_dropdown = fn;
    s->dropdown_user = user;
}

int32_t ALG_CALL algui_combo_box_selected_text(alg_widget widget, char* buf, int32_t cap) {
    auto* s = static_cast<ComboState*>(state_of(widget, kComboMagic));
    if (s == nullptr) return 0;
    if (s->selected >= 0) return combo_text(*s, s->selected, buf, cap);
    const char* ph = alg_widget_style_string(widget, ALGUI_STYLE_COMBO_PLACEHOLDER, "",
                                             ALG_STYLE_ANY_STATE);
    const int32_t n = ph != nullptr ? static_cast<int32_t>(std::strlen(ph)) : 0;
    if (buf != nullptr && cap > n && n > 0) {
        std::memcpy(buf, ph, static_cast<size_t>(n));
        buf[n] = '\0';
    }
    return n;
}

int32_t ALG_CALL algui_combo_box_is_open(alg_widget widget) {
    auto* s = static_cast<ComboState*>(state_of(widget, kComboMagic));
    return (s != 0 && combo_live_list(*s) != 0) ? 1 : 0;
}

void ALG_CALL algui_combo_box_set_open(alg_widget widget, int32_t open) {
    auto* s = static_cast<ComboState*>(state_of(widget, kComboMagic));
    if (s == nullptr) return;
    if (open != 0) {
        combo_open(widget, *s);
    } else {
        combo_close(widget, *s);
    }
}

void ALG_CALL algui_combo_box_close(alg_widget widget) {
    auto* s = static_cast<ComboState*>(state_of(widget, kComboMagic));
    if (s == nullptr) return;
    combo_close(widget, *s);
}

void ALG_CALL algui_combo_box_on_change(alg_widget widget, algui_combo_box_change_fn fn,
                                        void* user) {
    auto* s = static_cast<ComboState*>(state_of(widget, kComboMagic));
    if (s == nullptr) return;
    s->on_change = fn;
    s->change_user = user;
}

alg_widget ALG_CALL algui_combo_box_popup(alg_widget widget) {
    auto* s = static_cast<ComboState*>(state_of(widget, kComboMagic));
    if (s == 0) return 0;
    return combo_live_list(*s) != 0 ? s->popup : 0;
}

void ALG_CALL algui_combo_box_set_editable(alg_widget widget, int32_t editable) {
    auto* s = static_cast<ComboState*>(state_of(widget, kComboMagic));
    if (s == nullptr) return;
    s->editable = editable != 0 ? 1 : 0;
    if (s->editable != 0) {
        combo_ensure_edit(widget, *s);
    } else if (s->edit != 0) {
        alg_widget_set_visible(s->edit, 0);
    }
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_combo_box_editable(alg_widget widget) {
    const auto* s = static_cast<const ComboState*>(state_of(widget, kComboMagic));
    return s != nullptr ? s->editable : 0;
}

void ALG_CALL algui_combo_box_set_text(alg_widget widget, const char* text_utf8) {
    auto* s = static_cast<ComboState*>(state_of(widget, kComboMagic));
    if (s == nullptr) return;
    const std::string txt = text_utf8 != nullptr ? text_utf8 : "";
    s->selected = -1;
    if (s->editable != 0) combo_ensure_edit(widget, *s);
    combo_sync_edit_text(*s, txt);
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_combo_box_text(alg_widget widget, char* buf, int32_t cap) {
    auto mut = widget;
    const auto* s = static_cast<const ComboState*>(state_of(mut, kComboMagic));
    if (s == nullptr) return 0;
    if (s->editable == 0) {
        return algui_combo_box_selected_text(mut, buf, cap);
    }
    std::string cur = s->custom_text;
    if (s->edit != 0) {
        const char* t = alg_widget_get_text(s->edit);
        if (t != nullptr) cur = t;
    }
    const int32_t n = static_cast<int32_t>(cur.size());
    if (buf != nullptr && cap > 0) {
        const int32_t take = n < (cap - 1) ? n : (cap - 1);
        if (take > 0) std::memcpy(buf, cur.data(), static_cast<size_t>(take));
        buf[take] = '\0';
    }
    return n;
}

void ALG_CALL algui_combo_box_on_text_change(alg_widget widget, algui_combo_box_text_fn fn,
                                             void* user) {
    auto* s = static_cast<ComboState*>(state_of(widget, kComboMagic));
    if (s == nullptr) return;
    s->on_text_change = fn;
    s->text_change_user = user;
}

alg_widget ALG_CALL algui_combo_box_edit_part(alg_widget widget) {
    auto* s = static_cast<ComboState*>(state_of(widget, kComboMagic));
    if (s == 0 || s->editable == 0) return 0;
    combo_ensure_edit(widget, *s);
    return s->edit;
}

int32_t algui_combo_ctl_register_self(alg_engine engine) {
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = ALGUI_CLASS_COMBO_BOX;
    cls.user_data_size = static_cast<uint32_t>(sizeof(ComboState));
    cls.flags = ALG_WCF_INTERACTIVE | ALG_WCF_FOCUSABLE | ALG_WCF_PRESS_PREVIEW;
    cls.cursor = ALG_CURSOR_HAND;
    cls.proc = &combo_box_proc;
    cls.user = nullptr;
    return alg_widget_class_register(engine, &cls) ? 1 : 0;
}
