#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "extras_components.h"
#include "shared/bar_reflection.h"
#include "shared/extras_draw.h"
#include "shared/extras_util.h"
#include "shared/popup_layer.h"
#include "shared/utf8.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr uint32_t kMenuMagic = 0x4D454E55u;   // 'MENU'
constexpr const char* kMenuClass = "algui.menu";

/// ASCII 大小写不敏感的前缀匹配（菜单 type-ahead 用；与下拉框那份同语义，各自留一份
/// 免得两个模块互相依赖 —— 就 10 行，没必要为一个 helper 造耦合）
bool menu_starts_with(const std::string& text, const std::string& prefix) {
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

constexpr int32_t  kMenuRoleDef = 0;           // 条目容器（用户建的那个）
constexpr int32_t  kMenuRoleView = 1;          // 弹层里的视图
constexpr int32_t  kNoHoverAction = -2;
using HoverClock = std::chrono::steady_clock;
// 展开要快；移向子菜单时保留原有的关闭宽限，避免斜向移动误关。
constexpr bool menu_hover_due(HoverClock::time_point start, int32_t target, HoverClock::time_point now) {
    return now - start >= std::chrono::milliseconds(target >= 0 ? 150 : 400);
}

constexpr uint32_t kMenuBarMagic_ref = 0x4D424152u;   // 'MBAR'

struct MenuItemDef {
    int32_t     parent = -1;
    int32_t     flags = 0;
    int32_t     checked = 0;
    std::string text;
    std::string shortcut;
    alg_image  icon =  0;
};

struct MenuState {
    uint32_t magic = 0;
    int32_t  role = kMenuRoleDef;
    std::vector<MenuItemDef> items;      ///< 条目表（只有"容器"那份会被填）
    alg_widget source =  0;        ///< 视图：条目表在哪个菜单控件里
    alg_widget view =  0;          ///< 容器：当前视图（弹层里那个），没弹 = nullptr
    alg_widget panel =  0;         ///< 视图：所属弹层面板
    int32_t  level_parent = -1;          ///< 视图：本层挂在哪个条目下（-1 = 最外层）
    int32_t  lead = -1;                  ///< 视图：当前高亮条目（-1 = 无）
    int32_t  press_item = -1;            ///< 视图：左键按下时命中的条目，等抬起到同一条目才触发
    alg_widget sub_panel =  0;     ///< 视图：开着的子层
    alg_widget parent_view =  0;
    int32_t  sub_index = -1;
    int32_t  hover_target = kNoHoverAction;   ///< -1 关闭子层；非负值为待展开条目
    HoverClock::time_point hover_start{};
    /// 视图：是谁弹的（菜单条上的按钮弹出来时记着条与按钮下标，-1 = 不是顶栏弹的）。
    /// 最外层的左右键用于切换顶栏按钮。
    /// 视图销毁时清空关联。
    alg_widget host_bar =  0;
    int32_t  host_index = -1;
    algui::extras::Viewport vp;          ///< 视图：长菜单滚动
    std::string find_buf;                ///< type-ahead 前缀
    algui_menu_pick_fn on_pick = nullptr;
    void* pick_user = nullptr;
};

MenuState* menu_def_of(alg_widget menu);
alg_widget menu_deepest_view(alg_widget menu);

constexpr alg_color kMenuBg       {255, 255, 255, 255};
constexpr alg_color kMenuBorder   {216, 222, 230, 255};
constexpr alg_color kMenuText     {23, 26, 33, 255};
constexpr alg_color kMenuDisabled {160, 166, 176, 255};
constexpr alg_color kMenuShortcut {140, 147, 158, 255};
constexpr alg_color kMenuHover    {238, 240, 248, 255};
constexpr alg_color kMenuArrow    {110, 118, 133, 255};
constexpr alg_color kMenuCheck    {58, 123, 213, 255};
constexpr alg_color kMenuSep      {228, 231, 236, 255};

/// 样式都读自容器（视图只是显示层，用户把样式写在容器上）
alg_widget menu_style_owner(alg_widget self, MenuState& s) {
    if (s.role == kMenuRoleView && s.source != 0 &&
        state_of(s.source, kMenuMagic) != nullptr) {
        return s.source;
    }
    return self;
}

alg_widget menu_def_widget(alg_widget self, MenuState& s) {
    return menu_style_owner(self, s);
}

/// 校验当前视图的宿主菜单条，菜单关闭时清除关联。
alg_widget menu_host_bar(MenuState& s) {
    if (s.host_bar == 0) return 0;
    if (state_of(s.host_bar, kMenuBarMagic_ref) == nullptr) {
        s.host_bar = 0;
        s.host_index = -1;
        return 0;
    }
    if (s.source == 0 || algui_menu_levels(s.source) == 0) {
        s.host_bar = 0;
        s.host_index = -1;
        return 0;
    }
    return s.host_bar;
}

// 在同级顶栏按钮间切换菜单。
int32_t menubar_next(alg_widget bar, int32_t from, int32_t step);

int32_t menu_bar_switch(alg_widget self, MenuState& s, int32_t dir) {
    (void)self;
    alg_widget bar = menu_host_bar(s);
    if (bar == 0) return 0;
    const int32_t n = algui_menu_bar_count(bar);
    if (n <= 0 || s.host_index < 0) return 0;
    const int32_t next = menubar_next(bar, s.host_index, dir);
    return next >= 0 && algui_menu_bar_set_open(bar, next);
}

/// 视图拿到的条目表（容器死了 → 返回 nullptr，视图据此自己关掉）
MenuState* menu_items_of(alg_widget /*self*/, MenuState& s) {
    if (s.role == kMenuRoleView) {
        auto* def = static_cast<MenuState*>(state_of(s.source, kMenuMagic));
        return (def != nullptr && def->role == kMenuRoleDef) ? def : nullptr;
    }
    return &s;
}

/// 某一层的条目下标（parent 匹配且未隐藏）
void menu_level_indices(const MenuState& def, int32_t parent, std::vector<int32_t>& out) {
    out.clear();
    for (int32_t i = 0; i < static_cast<int32_t>(def.items.size()); ++i) {
        const MenuItemDef& it = def.items[static_cast<size_t>(i)];
        if (it.parent == parent && (it.flags & ALGUI_MENU_ITEM_HIDDEN) == 0) out.push_back(i);
    }
}

bool menu_item_selectable(const MenuItemDef& it) {
    return (it.flags & (ALGUI_MENU_ITEM_SEP | ALGUI_MENU_ITEM_DISABLED)) == 0;
}

float menu_item_h(alg_widget style_src) { return style_num(style_src, ALGUI_STYLE_MENU_ITEM_H, 24.0f); }
float menu_sep_h(alg_widget style_src) { return style_num(style_src, ALGUI_STYLE_MENU_SEP_H, 9.0f); }
float menu_pad(alg_widget style_src) { return style_num(style_src, ALGUI_STYLE_MENU_PAD, 4.0f); }
float menu_left_w(alg_widget style_src) { return style_num(style_src, ALGUI_STYLE_MENU_LEFT_W, 26.0f); }

void menu_level_size(alg_widget view, alg_widget style_src, const MenuState& def, int32_t parent,
                     float* out_w, float* out_h) {
    std::vector<int32_t> idx;
    menu_level_indices(def, parent, idx);
    const float pad = menu_pad(style_src);
    const float left = menu_left_w(style_src);
    const float ih = menu_item_h(style_src);
    const float sh = menu_sep_h(style_src);
    const float arrow = 18.0f;      // 子菜单三角的让位
    float w = 0.0f;
    float h = pad * 2.0f;
    alg_window win = alg_widget_window(view);
    for (int32_t i : idx) {
        const MenuItemDef& it = def.items[static_cast<size_t>(i)];
        if (it.flags & ALGUI_MENU_ITEM_SEP) {
            h += sh;
            continue;
        }
        h += ih;
        float need = left + pad * 2.0f;
        if (!it.text.empty() && win != 0) {
            const alg_size ts = alg_window_measure_text(win, style_src, it.text.c_str(), 0.0f);
            need += ts.w;
        }
        if (!it.shortcut.empty() && win != 0) {
            const alg_size ss = alg_window_measure_text(win, style_src, it.shortcut.c_str(), 0.0f);
            need += 18.0f + ss.w;                       // 跟正文之间至少留 18px
        }
        need += arrow;
        if (need > w) w = need;
    }
    const float fixed = style_num(style_src, ALGUI_STYLE_MENU_WIDTH, 0.0f);
    if (fixed > 0.0f) w = fixed;
    if (w < 80.0f) w = 80.0f;
    *out_w = w;
    *out_h = h;
}

/// 条目在视图内的矩形（local；未扣滚动偏移 —— 那是画的时候的事）
alg_rect menu_item_rect(alg_widget style_src, const MenuState& def, int32_t parent, int32_t index,
                        float view_w) {
    std::vector<int32_t> idx;
    menu_level_indices(def, parent, idx);
    const float ih = menu_item_h(style_src);
    const float sh = menu_sep_h(style_src);
    float y = menu_pad(style_src);
    for (int32_t i : idx) {
        const MenuItemDef& it = def.items[static_cast<size_t>(i)];
        const float h = (it.flags & ALGUI_MENU_ITEM_SEP) ? sh : ih;
        if (i == index) return alg_rect{0.0f, y, view_w, h};
        y += h;
    }
    return alg_rect{0.0f, 0.0f, 0.0f, 0.0f};
}

/// 视图里的局部坐标 → 条目下标（命中）
int32_t menu_hit(alg_widget style_src, const MenuState& def, int32_t parent, float lx, float ly,
                 float view_w) {
    std::vector<int32_t> idx;
    menu_level_indices(def, parent, idx);
    const float ih = menu_item_h(style_src);
    const float sh = menu_sep_h(style_src);
    float y = menu_pad(style_src);
    for (int32_t i : idx) {
        const MenuItemDef& it = def.items[static_cast<size_t>(i)];
        const float h = (it.flags & ALGUI_MENU_ITEM_SEP) ? sh : ih;
        if (ly >= y && ly < y + h && lx >= 0.0f && lx <= view_w) return i;
        y += h;
    }
    return -1;
}

void menu_close_sub(MenuState& s) {
    alg_widget panel = s.sub_panel;
    s.sub_panel = 0;
    s.sub_index = -1;
    if (panel != 0) algui_popup_close(panel);
}

void menu_schedule_hover(alg_widget self, MenuState& s, int32_t target) {
    const int32_t open = popup_state(s.sub_panel) != nullptr ? s.sub_index : -1;
    if (target == open) target = kNoHoverAction;
    if (target == s.hover_target) return;
    s.hover_target = target;
    if (target != kNoHoverAction) {
        s.hover_start = HoverClock::now();
        alg_widget_request_frame(self, 16.0f);
    }
}

void menu_keep_ancestors(MenuState& child) {
    MenuState* current = &child;
    while (alg_widget parent = current->parent_view) {
        auto* state = static_cast<MenuState*>(state_of(parent, kMenuMagic));
        if (state == nullptr || state->sub_panel != current->panel) break;
        state->hover_target = kNoHoverAction;
        if (state->lead != current->level_parent) {
            state->lead = current->level_parent;
            alg_widget_invalidate(parent);
        }
        current = state;
    }
}

/// 开一层菜单（parent_id = 这一层挂在哪个条目下；parent_panel = 0 表示最外层）
alg_widget menu_open_level(alg_widget def_widget, int32_t parent_id, float x, float y,
                            alg_widget parent_panel, float anchor_height = 0.0f);

void menu_pick(alg_widget def_widget, MenuState& def, int32_t index) {
    MenuItemDef& it = def.items[static_cast<size_t>(index)];
    if (it.flags & ALGUI_MENU_ITEM_CHECK) it.checked = it.checked ? 0 : 1;
    if (def.on_pick != nullptr) def.on_pick(def_widget, index, def.pick_user);
}

/// 一层视图的绘制：条目 + 左槽（图标/勾/圆点）+ 快捷键 + 子菜单三角 + （长了就画滚动条）
void menu_paint_level(alg_widget self, MenuState& s, alg_canvas* canvas) {
    MenuState* def_state = menu_items_of(self, s);
    if (def_state == nullptr) return;                 // 容器没了：这一层下一帧就自尽
    alg_widget style_src = menu_style_owner(self, s);
    const MenuState& def = *def_state;
    const alg_rect body = alg_widget_get_bounds(self);
    const float pad = menu_pad(style_src);
    const float left = menu_left_w(style_src);
    const float ih = menu_item_h(style_src);
    const float sh = menu_sep_h(style_src);

    std::vector<int32_t> idx;
    menu_level_indices(def, s.level_parent, idx);

    const alg_color text_c = alg_widget_style_color(style_src, ALGUI_STYLE_MENU_TEXT, kMenuText,
                                                    ALG_STYLE_ANY_STATE);
    const alg_color dis_c = alg_widget_style_color(style_src, ALGUI_STYLE_MENU_DISABLED,
                                                   kMenuDisabled, ALG_STYLE_ANY_STATE);
    const alg_color sc_c = alg_widget_style_color(style_src, ALGUI_STYLE_MENU_SHORTCUT,
                                                  kMenuShortcut, ALG_STYLE_ANY_STATE);
    const alg_color hover_c = alg_widget_style_color(style_src, ALGUI_STYLE_MENU_HOVER, kMenuHover,
                                                     ALG_STYLE_ANY_STATE);
    const alg_color arrow_c = alg_widget_style_color(style_src, ALGUI_STYLE_MENU_ARROW, kMenuArrow,
                                                     ALG_STYLE_ANY_STATE);
    const alg_color check_c = alg_widget_style_color(style_src, ALGUI_STYLE_MENU_CHECK, kMenuCheck,
                                                     ALG_STYLE_ANY_STATE);
    const alg_color sep_c = alg_widget_style_color(style_src, ALGUI_STYLE_MENU_SEP, kMenuSep,
                                                   ALG_STYLE_ANY_STATE);

    alg_canvas_push_clip_rect(canvas, &body);
    float y = body.y + pad - s.vp.y;
    for (int32_t i : idx) {
        const MenuItemDef& it = def.items[static_cast<size_t>(i)];
        if (it.flags & ALGUI_MENU_ITEM_SEP) {
            if (y + sh >= body.y && y <= body.y + body.h) {
                const float sep_x = body.x + pad + 4.0f;
                const alg_rect line{sep_x, std::floor(y + sh * 0.5f),
                                    std::max(0.0f, body.w - (pad + 4.0f) * 2.0f), 1.0f};
                if (sep_c.a > 0 && line.w > 0.0f) alg_canvas_fill_rect(canvas, &line, sep_c);
            }
            y += sh;
            continue;
        }
        if (y + ih < body.y || y > body.y + body.h) {
            y += ih;
            continue;
        }
        // Fluent 悬停胶囊内缩（左右 3px、上下 1px），避免撞破圆角弹层外框
        const alg_rect row{body.x + 3.0f, y + 1.0f,
                           std::max(0.0f, body.w - 6.0f), std::max(0.0f, ih - 2.0f)};
        if (i == s.lead) {
            if (hover_c.a > 0 && row.w > 0.0f && row.h > 0.0f) {
                alg_canvas_fill_round_rect(canvas, &row, 4.0f, hover_c);
            }
        }
        const bool disabled = (it.flags & ALGUI_MENU_ITEM_DISABLED) != 0;
        const alg_color fg = disabled ? dis_c : text_c;

        // 左侧槽优先绘制图标。
        const float slot_cx = body.x + pad + left * 0.5f;
        if (it.icon != 0) {
            const float side = ih - 8.0f;
            const alg_rect ir{slot_cx - side * 0.5f, y + (ih - side) * 0.5f, side, side};
            alg_canvas_draw_image_rect(canvas, it.icon, &ir, nullptr, disabled ? 120 : 255);
        } else if (it.flags & ALGUI_MENU_ITEM_CHECK) {
            if (it.checked) {
                const float side = std::clamp(ih * 0.58f, 11.0f, 15.0f);
                const alg_rect tbox{slot_cx - side * 0.5f, y + (ih - side) * 0.5f, side, side};
                draw_fluent_tick(canvas, tbox, check_c, 0.14f);
            }
        } else if (it.flags & ALGUI_MENU_ITEM_RADIO) {
            const float r = ih * 0.16f;
            const alg_rect dot{slot_cx - r, y + ih * 0.5f - r, r * 2.0f, r * 2.0f};
            if (it.checked) {
                alg_canvas_fill_ellipse(canvas, &dot, check_c);
            } else {
                alg_canvas_stroke_round_rect(canvas, &dot, r, check_c, 1.0f);
            }
        }

        // 正文
        char buf[256];
        const int32_t n = static_cast<int32_t>(it.text.size());
        const int32_t take = n < static_cast<int32_t>(sizeof(buf)) - 1 ? n
                                                                      : static_cast<int32_t>(sizeof(buf)) - 1;
        std::memcpy(buf, it.text.data(), static_cast<size_t>(take));
        buf[take] = '\0';
        const float text_x = body.x + pad + left;
        const float arrow_w = 18.0f;
        float sc_w = 0.0f;
        if (!it.shortcut.empty()) {
            if (alg_window win = alg_widget_window(self)) {
                sc_w = alg_window_measure_text(win, style_src, it.shortcut.c_str(), 0.0f).w;
            }
        }
        const alg_rect tr{text_x, y, body.w - (text_x - body.x) - pad - arrow_w - sc_w - 10.0f, ih};
        if (tr.w > 0.0f) {
            alg_canvas_draw_text(canvas, self, buf, &tr, fg, ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
        }
        if (sc_w > 0.0f) {
            const alg_rect sr{body.x + body.w - pad - arrow_w - sc_w, y, sc_w, ih};
            alg_canvas_draw_text(canvas, self, it.shortcut.c_str(), &sr, disabled ? dis_c : sc_c,
                                 ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
        }
        // 子菜单 Fluent 细折线 ›（朝右）
        if (it.flags & ALGUI_MENU_ITEM_SUB) {
            const float cx = body.x + body.w - pad - arrow_w * 0.5f - 2.0f;
            const float cy = y + ih * 0.5f;
            draw_fluent_chevron(canvas, cx, cy, 1, std::clamp(ih * 0.15f, 3.0f, 4.0f), 1.25f,
                                disabled ? dis_c : arrow_c);
        }
        y += ih;
    }

    // 长了就画滚动条（复用 Viewport：与表格/下拉同一根条，观感一致）
    if (s.vp.needs_v()) {
        // 滚动轨道与菜单项共用同一坐标原点。
        const alg_rect track{body.x, body.y, body.w, body.h};
        const alg_color bar = alg_widget_style_color(style_src, ALGUI_STYLE_SCROLLBAR_COLOR,
                                                     alg_color{168, 174, 186, 200},
                                                     ALG_STYLE_ANY_STATE);
        s.vp.paint_bar(canvas, true, track, bar);
    }
    alg_canvas_pop_clip(canvas);
}

/// 让第 index 条进入视野（键盘导航要用）
void menu_ensure_visible(alg_widget self, MenuState& s) {
    MenuState* def_state = menu_items_of(self, s);
    if (def_state == nullptr || s.lead < 0) return;
    alg_widget style_src = menu_style_owner(self, s);
    const alg_rect body = alg_widget_get_bounds(self);
    const alg_rect r = menu_item_rect(style_src, *def_state, s.level_parent, s.lead, body.w);
    const float y = r.y - menu_pad(style_src);            // 条目顶部在内容坐标里的位置
    s.vp.scroll_into_view(0.0f, y, body.w, r.h, 0.0f);
}

/// 在同一层里挪高亮（跳过分隔/禁用；dir = ±1）
void menu_move_lead(alg_widget self, MenuState& s, int32_t dir) {
    MenuState* def_state = menu_items_of(self, s);
    if (def_state == nullptr) return;
    std::vector<int32_t> idx;
    menu_level_indices(*def_state, s.level_parent, idx);
    if (idx.empty()) return;
    int32_t pos = 0;
    for (int32_t k = 0; k < static_cast<int32_t>(idx.size()); ++k) {
        if (idx[static_cast<size_t>(k)] == s.lead) {
            pos = k;
            break;
        }
    }
    for (int32_t step = 0; step < static_cast<int32_t>(idx.size()); ++step) {
        pos += dir;
        if (pos < 0) pos = static_cast<int32_t>(idx.size()) - 1;
        if (pos >= static_cast<int32_t>(idx.size())) pos = 0;
        if (menu_item_selectable(def_state->items[static_cast<size_t>(idx[static_cast<size_t>(pos)])])) {
            s.lead = idx[static_cast<size_t>(pos)];
            break;
        }
    }
    menu_ensure_visible(self, s);
    alg_widget_invalidate(self);
}

/// 某条目在窗口坐标里的矩形（子菜单定位要用）
alg_rect menu_item_rect_window(alg_widget self, MenuState& s, int32_t index) {
    MenuState* def_state = menu_items_of(self, s);
    if (def_state == nullptr) return alg_rect{0.0f, 0.0f, 0.0f, 0.0f};
    alg_widget style_src = menu_style_owner(self, s);
    const alg_rect body = alg_widget_get_bounds(self);
    alg_rect r = menu_item_rect(style_src, *def_state, s.level_parent, index, body.w);
    r.x += body.x;
    r.y += body.y - s.vp.y;
    return r;
}

void menu_open_sub(alg_widget self, MenuState& s, int32_t index) {
    MenuState* def_state = menu_items_of(self, s);
    if (def_state == nullptr || index < 0 ||
        index >= static_cast<int32_t>(def_state->items.size())) return;
    const MenuItemDef& it = def_state->items[static_cast<size_t>(index)];
    if (!menu_item_selectable(it) || (it.flags & ALGUI_MENU_ITEM_SUB) == 0) return;
    s.hover_target = kNoHoverAction;
    if (s.sub_index == index && popup_state(s.sub_panel) != nullptr) return;
    menu_close_sub(s);
    const alg_rect ir = menu_item_rect_window(self, s, index);
    const alg_rect root_rect = alg_widget_get_bounds(top_ancestor(self));
    alg_widget style_src = menu_style_owner(self, s);
    float w = 0.0f, h = 0.0f;
    menu_level_size(self, style_src, *def_state, index, &w, &h);
    // 子菜单默认靠右展开，空间不足时改为向左；与父菜单留 4px 间隙，
    // 避免子菜单边框压进父菜单内部形成一条细竖线。
    const float sub_gap = 4.0f;
    float x = ir.x + ir.w + sub_gap;
    if (x + w + 2.0f > root_rect.x + root_rect.w) x = ir.x - w - sub_gap;
    float y = ir.y - menu_pad(style_src);
    if (y + h > root_rect.y + root_rect.h) y = root_rect.y + root_rect.h - h;
    if (y < root_rect.y) y = root_rect.y;
    s.sub_panel = menu_open_level(menu_def_widget(self, s), index, x, y, s.panel);
    if (s.sub_panel != 0) {
        s.sub_index = index;
        alg_widget child = alg_widget_child_at(s.sub_panel, 0);
        if (auto* state = static_cast<MenuState*>(state_of(child, kMenuMagic))) {
            state->parent_view = self;
        }
    }
}

/// 一层的 proc：绘制 / 键盘 / 鼠标 / 滚轮 / 滚动位置
int32_t ALG_CALL menu_view_proc(alg_widget self, int32_t event,
                                const alg_widget_event_info* info, void* /*user*/) {
    auto raw = alg_widget_user_data(self);
    if (raw == nullptr) return 0;

    if (event == ALG_WE_INIT) {
        auto* fresh = new (raw) MenuState();
        fresh->magic = kMenuMagic;
        // 容器持有菜单数据，弹层中的视图负责显示。
        fresh->role = kMenuRoleDef;
        fresh->level_parent = -1;
        fresh->lead = -1;
        fresh->vp.bar_mode = ALGUI_SCROLLBAR_AUTO;      // 长菜单的滚动条：悬停才明显（与列表一致）
        fresh->vp.pad = 2.0f;
        return 1;
    }
    auto* s = static_cast<MenuState*>(raw);
    if (event == ALG_WE_DESTROY) {
        if (s->magic == kMenuMagic) {
            if (s->role == kMenuRoleView) {
                auto* def = static_cast<MenuState*>(state_of(s->source, kMenuMagic));
                if (def != 0 && def->view == self) def->view = 0;
                // An outside click dismisses the popup without calling menubar_set_open.
                // Refresh the host so its title no longer paints the open state.
                if (s->host_bar) algui_menu_bar_open(s->host_bar);
                s->host_bar = 0;
                s->host_index = -1;
            }
            s->~MenuState();
        }
        return 0;
    }
    if (s->magic != kMenuMagic) return 0;

    // 容器销毁后关闭当前菜单。
    if (s->role == kMenuRoleView && state_of(s->source, kMenuMagic) == nullptr) {
        if (event == ALG_WE_PAINT) {
            alg_widget_destroy(self);
            return 1;
        }
        return 0;
    }

    MenuState* def_state = menu_items_of(self, *s);
    if (def_state == nullptr) return 0;
    alg_widget style_src = menu_style_owner(self, *s);

    switch (event) {
        case ALG_WE_PAINT: {
            if (info->canvas == nullptr) return 0;
            // 菜单定义容器不绘制自身。
            if (s->role == kMenuRoleDef) return 0;
            // 滚动视口的尺寸/内容同步（每帧结算：条目可能刚被改过）
            const alg_rect body = alg_widget_get_bounds(self);
            float w = 0.0f, h = 0.0f;
            menu_level_size(self, style_src, *def_state, s->level_parent, &w, &h);
            s->vp.set_view(body.w, body.h);
            s->vp.set_content(body.w, h);
            s->vp.clamp();
            menu_paint_level(self, *s, info->canvas);
            return 1;
        }

        case ALG_WE_POINTER_MOVE: {
            menu_keep_ancestors(*s);
            const alg_rect body = alg_widget_get_bounds(self);
            const alg_rect local_box{0.0f, 0.0f, body.w, body.h};
            if (s->vp.dragging == 1) {
                s->vp.drag_to(true, local_box, info->y);
                alg_widget_invalidate(self);
                return 1;
            }
            const bool on_bar = s->vp.needs_v() && s->vp.in_bar_zone(true, local_box, info->x, info->y);
            if (s->vp.set_hot(on_bar)) {
                alg_widget_request_frame(self, 16.0f);
                alg_widget_invalidate(self);
            }
            if (on_bar) return 1;
            const int32_t hit = menu_hit(style_src, *def_state, s->level_parent, info->x,
                                         info->y + s->vp.y, body.w);
            if (hit >= 0 && hit != s->lead) {
                s->lead = hit;
                alg_widget_invalidate(self);
            }
            const MenuItemDef* item = hit >= 0 ? &def_state->items[static_cast<size_t>(hit)] : nullptr;
            const bool branch = item && menu_item_selectable(*item) && (item->flags & ALGUI_MENU_ITEM_SUB);
            menu_schedule_hover(self, *s, branch ? hit : -1);
            return 1;
        }

        case ALG_WE_POINTER_LEAVE:
            if (s->hover_target >= 0) menu_schedule_hover(self, *s, -1);
            if (s->vp.set_hot(false)) {
                alg_widget_request_frame(self, 16.0f);
                alg_widget_invalidate(self);
            }
            return 0;

        case ALG_WE_TICK: {
            bool busy = false;
            if (s->vp.needs_v() && s->vp.tick(info->delta)) {
                alg_widget_invalidate(self);
                busy = true;
            }
            if (s->hover_target != kNoHoverAction) {
                if (!menu_hover_due(s->hover_start, s->hover_target, HoverClock::now())) {
                    busy = true;
                } else {
                    const int32_t target = s->hover_target;
                    s->hover_target = kNoHoverAction;
                    if (target >= 0) {
                        menu_open_sub(self, *s, target);
                    } else {
                        menu_close_sub(*s);
                        alg_widget_set_focus(self);
                    }
                }
            }
            return busy ? 1 : 0;
        }

        case ALG_WE_POINTER_DOWN: {
            menu_keep_ancestors(*s);
            s->hover_target = kNoHoverAction;
            s->press_item = -1;
            const alg_rect body = alg_widget_get_bounds(self);
            const alg_rect local_box{0.0f, 0.0f, body.w, body.h};
            if (s->vp.needs_v()) {
                alg_rect thumb{};
                const int32_t bh = s->vp.hit_bar(true, local_box, info->x, info->y, &thumb);
                if (bh != algui::extras::kVpHitNone) {
                    if (bh == algui::extras::kVpHitThumb) s->vp.begin_drag(1, info->y);
                    else if (bh == algui::extras::kVpHitArrowBack) s->vp.press_arrow(true, -1);
                    else if (bh == algui::extras::kVpHitArrowFwd) s->vp.press_arrow(true, 1);
                    else s->vp.press_track(true, info->y < thumb.y ? -1 : 1);
                    alg_widget_request_frame(self, 16.0f);
                    alg_widget_invalidate(self);
                    return 1;
                }
            }
            const int32_t hit = menu_hit(style_src, *def_state, s->level_parent, info->x,
                                         info->y + s->vp.y, body.w);
            if (hit < 0) return 1;
            const MenuItemDef& it = def_state->items[static_cast<size_t>(hit)];
            if (!menu_item_selectable(it)) return 1;
            s->press_item = hit;                 // 按下只记状态，等左键抬起再触发
            return 1;
        }

        case ALG_WE_POINTER_UP: {
            if (s->vp.dragging != 0 || s->vp.arrow_dir != 0 || s->vp.track_press_axis != 0) {
                s->vp.dragging = 0;
                s->vp.release_bar_press();
                alg_widget_invalidate(self);
                return 1;
            }
            const int32_t pressed = s->press_item;
            s->press_item = -1;
            if (pressed < 0) return 0;
            const alg_rect body = alg_widget_get_bounds(self);
            const int32_t hit = menu_hit(style_src, *def_state, s->level_parent, info->x,
                                         info->y + s->vp.y, body.w);
            if (hit != pressed) return 1;        // 抬起时已移出该条目：不触发
            const MenuItemDef& it = def_state->items[static_cast<size_t>(pressed)];
            if (!menu_item_selectable(it)) return 1;
            if (it.flags & ALGUI_MENU_ITEM_SUB) {
                menu_open_sub(self, *s, pressed);
                return 1;
            }
            menu_pick(menu_def_widget(self, *s), *def_state, pressed);
            algui_menu_close(menu_def_widget(self, *s));      // 选了就整链关
            return 1;
        }

        case ALG_WE_WHEEL: {
            const alg_rect body = alg_widget_get_bounds(self);
            if (!s->vp.needs_v()) return 0;                   // 没得滚 → 交给父级
            const float before = s->vp.y;
            s->vp.wheel(info->delta, menu_item_h(style_src), false);
            if (s->vp.y == before) return 0;
            alg_widget_invalidate(self);
            return 1;
        }

        case ALG_WE_TEXT_INPUT: {
            menu_keep_ancestors(*s);
            s->hover_target = kNoHoverAction;
            // 前缀匹配失败时，用本次输入的字符重新查找。
            if (info->text_utf8 == nullptr || info->text_utf8[0] == '\0') return 0;
            std::vector<int32_t> idx;
            menu_level_indices(*def_state, s->level_parent, idx);
            if (idx.empty()) return 0;
            s->find_buf += info->text_utf8;
            int32_t found = -1;
            for (int32_t pass = 0; pass < 2 && found < 0; ++pass) {
                const std::string& pre = s->find_buf;
                for (int32_t i : idx) {
                    const MenuItemDef& it = def_state->items[static_cast<size_t>(i)];
                    if (!menu_item_selectable(it)) continue;
                    if (menu_starts_with(it.text, pre)) {
                        found = i;
                        break;
                    }
                }
                if (found < 0) s->find_buf.assign(info->text_utf8);
            }
            if (found >= 0) {
                s->lead = found;
                menu_ensure_visible(self, *s);
                alg_widget_invalidate(self);
            }
            return 1;
        }

        case ALG_WE_KEY_DOWN: {
            menu_keep_ancestors(*s);
            s->hover_target = kNoHoverAction;
            const int32_t key = info->key;
            if (key == ALG_KEY_ESCAPE) {
                // Esc 从最里面往外收一层：有子菜单就只收子菜单，最外层才整链关
                // （Windows 语义；这样也不依赖"按键落在哪一层的视图上"）
                alg_widget def_widget = menu_def_widget(self, *s);
                MenuState* dp = menu_items_of(self, *s);
                alg_widget deep = menu_deepest_view(def_widget);
                if (dp != 0 && deep != 0 && deep != dp->view) {
                    auto* ds = static_cast<MenuState*>(state_of(deep, kMenuMagic));
                    if (ds != nullptr) algui_popup_close(ds->panel);
                } else {
                    algui_menu_close(def_widget);
                }
                return 1;
            }
            if (key == ALG_KEY_DOWN) { menu_move_lead(self, *s, 1); return 1; }
            if (key == ALG_KEY_UP) { menu_move_lead(self, *s, -1); return 1; }
            if (key == ALG_KEY_HOME || key == ALG_KEY_END) {
                std::vector<int32_t> idx;
                menu_level_indices(*def_state, s->level_parent, idx);
                const int32_t dir = key == ALG_KEY_HOME ? 1 : -1;
                const int32_t start = key == ALG_KEY_HOME ? -1 : static_cast<int32_t>(idx.size());
                (void)start;
                s->lead = s->lead;
                // 直接跳到第一个/最后一个可选条目
                for (int32_t k = 0; k < static_cast<int32_t>(idx.size()); ++k) {
                    const int32_t at = key == ALG_KEY_HOME ? k
                                                          : static_cast<int32_t>(idx.size()) - 1 - k;
                    if (menu_item_selectable(def_state->items[static_cast<size_t>(idx[static_cast<size_t>(at)])])) {
                        s->lead = idx[static_cast<size_t>(at)];
                        break;
                    }
                }
                (void)dir;
                menu_ensure_visible(self, *s);
                alg_widget_invalidate(self);
                return 1;
            }
            if (key == ALG_KEY_RIGHT) {
                if (s->level_parent < 0) {
                    const bool sub = s->lead >= 0 &&
                                     (def_state->items[static_cast<size_t>(s->lead)].flags &
                                      ALGUI_MENU_ITEM_SUB) != 0;
                    if (sub) {
                        menu_open_sub(self, *s, s->lead);
                        return 1;
                    }
                    if (menu_bar_switch(self, *s, 1)) return 1;
                }
                if (s->lead >= 0) menu_open_sub(self, *s, s->lead);
                return 1;
            }
            if (key == ALG_KEY_LEFT) {
                // 同上：最外层 + 顶栏弹的 → 左 = 切到上一个顶栏按钮
                if (s->level_parent < 0 && menu_bar_switch(self, *s, -1)) return 1;
                // 左键与 Esc 都关闭最内层的子菜单。
                alg_widget def_widget = menu_def_widget(self, *s);
                MenuState* dp = menu_items_of(self, *s);
                alg_widget deep = menu_deepest_view(def_widget);
                if (dp != 0 && deep != 0 && deep != dp->view) {
                    auto* ds = static_cast<MenuState*>(state_of(deep, kMenuMagic));
                    if (ds != nullptr) algui_popup_close(ds->panel);
                }
                return 1;
            }
            if (key == ALG_KEY_ENTER || key == ALG_KEY_SPACE) {
                if (s->lead < 0) return 1;
                const MenuItemDef& it = def_state->items[static_cast<size_t>(s->lead)];
                if (!menu_item_selectable(it)) return 1;
                if (it.flags & ALGUI_MENU_ITEM_SUB) {
                    menu_open_sub(self, *s, s->lead);
                    return 1;
                }
                menu_pick(menu_def_widget(self, *s), *def_state, s->lead);
                algui_menu_close(menu_def_widget(self, *s));
                return 1;
            }
            return 0;
        }

        default:
            return 0;
    }
}

/// 建一层（面板 + 视图），并把视图登记到容器上
alg_widget menu_open_level(alg_widget def_widget, int32_t parent_id, float x, float y,
                            alg_widget parent_panel, float anchor_height) {
    auto* def = static_cast<MenuState*>(state_of(def_widget, kMenuMagic));
    if (def == 0 || def->role != kMenuRoleDef) return 0;

    const alg_rect root_rect = alg_widget_get_bounds(top_ancestor(def_widget));
    const float pad = 4.0f;                                   // 视图与面板之间的 1px 边框余量
    alg_popup_desc desc{};
    desc.struct_size = sizeof(desc);
    desc.owner = def_widget;
    desc.x = x;
    desc.y = y;
    desc.w = 100.0f;                                          // 占位：下面量完就改
    desc.h = 100.0f;
    desc.close_on_outside = 1;
    desc.parent_popup = parent_panel;
    alg_widget panel = algui_popup_open(&desc);
    if (panel == 0) return 0;

    // 面板样式：底/描边取自菜单样式（弹层的通用属性）
    alg_widget_set_style_color_all(panel, ALGUI_STYLE_POPUP_BG,
                                   alg_widget_style_color(def_widget, ALGUI_STYLE_MENU_BG, kMenuBg,
                                                          ALG_STYLE_ANY_STATE));
    alg_widget_set_style_color_all(panel, ALGUI_STYLE_POPUP_BORDER,
                                   alg_widget_style_color(def_widget, ALGUI_STYLE_MENU_BORDER,
                                                          kMenuBorder, ALG_STYLE_ANY_STATE));
    const float m_rad = style_num(def_widget, ALG_STYLE_BORDER_RADIUS, 6.0f);
    alg_widget_set_style_number(panel, ALGUI_STYLE_POPUP_RADIUS, m_rad, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(panel, ALGUI_STYLE_POPUP_PAD, 1.0f, ALG_STYLE_ANY_STATE);

    const alg_rect view_rect{x + 1.0f, y + 1.0f, desc.w - 2.0f, desc.h - 2.0f};
    alg_widget view = alg_widget_create_ex(panel, kMenuClass, &view_rect);
    if (view == 0) { algui_popup_close(panel); return 0; }
    auto* vs = static_cast<MenuState*>(alg_widget_user_data(view));
    if (vs == 0) { algui_popup_close(panel); return 0; }
    vs->role = kMenuRoleView;
    vs->source = def_widget;
    vs->panel = panel;
    vs->level_parent = parent_id;
    vs->sub_panel = 0;
    vs->lead = -1;

    // 量一遍真尺寸，再摆正（面板 + 内缩 1px）
    MenuState* ds = static_cast<MenuState*>(state_of(def_widget, kMenuMagic));
    float w = 0.0f, h = 0.0f;
    if (ds != nullptr) menu_level_size(view, def_widget, *ds, parent_id, &w, &h);
    const float content_h = h;
    const float right = root_rect.x + root_rect.w;
    const float bottom = root_rect.y + root_rect.h;
    w = std::min(w, std::max(0.0f, root_rect.w - 2.0f));
    h = std::min(h, std::max(0.0f, root_rect.h - 2.0f));
    if (parent_panel == 0) {
        y = std::clamp(y, root_rect.y, bottom);
        const float above_edge = std::max(root_rect.y, y - anchor_height);
        const float below = bottom - y;
        const float above = above_edge - root_rect.y;
        if (h + 2.0f > below) {
            if (anchor_height > 0.0f) {
                // 菜单条下拉：避免覆盖菜单条按钮，优先落在上方或下方较大侧
                if (above > below) {
                    h = std::min(h, std::max(0.0f, above - 2.0f));
                    y = above_edge - h - 2.0f;
                } else {
                    h = std::min(h, std::max(0.0f, below - 2.0f));
                }
            } else if (h + 2.0f <= above) {
                // 右键上下文菜单：下方不够时优先向上翻转贴合光标
                y = y - h - 2.0f;
            } else {
                // 窗口整体装得下：平移至底边对齐（与 Win32 TrackPopupMenuEx 一致），不再硬裁成半截滚动条
                y = std::max(root_rect.y, bottom - (h + 2.0f));
            }
        }
    }
    // 为面板的上下边框各预留 1 像素。
    const float pw = w + 2.0f;
    const float ph = h + 2.0f;
    const float px = std::clamp(x, root_rect.x, std::max(root_rect.x, right - pw));
    y = std::clamp(y, root_rect.y, std::max(root_rect.y, bottom - ph));
    const alg_rect panel_rect{px, y, pw, ph};
    alg_widget_set_bounds(panel, &panel_rect);
    const alg_rect inner{px + 1.0f, y + 1.0f, w, h};
    alg_widget_set_bounds(view, &inner);

    // 高亮落在第一个可选条目上
    if (ds != nullptr) {
        std::vector<int32_t> idx;
        menu_level_indices(*ds, parent_id, idx);
        for (int32_t i : idx) {
            if (menu_item_selectable(ds->items[static_cast<size_t>(i)])) {
                vs->lead = i;
                break;
            }
        }
        // 只向容器登记最外层视图。
        if (parent_panel == 0) ds->view = view;
    }
    vs->vp.set_view(inner.w, inner.h);
    vs->vp.set_content(inner.w, content_h);
    vs->vp.clamp();
    alg_widget_set_focus(view);                               // 键盘归这一层
    alg_widget_invalidate(panel);
    return panel;
}

// 从最深层开始关闭子菜单。
alg_widget menu_deepest_view(alg_widget menu) {
    MenuState* def = menu_def_of(menu);
    if (def == 0 || def->view == 0) return 0;
    alg_widget view = def->view;
    for (int32_t guard = 0; guard < 16; ++guard) {
        auto* vs = static_cast<MenuState*>(state_of(view, kMenuMagic));
        if (vs == 0 || vs->sub_panel == 0) break;
        PopupState* ps = popup_state(vs->sub_panel);
        if (ps == 0 || ps->panel == 0) break;
        const int32_t cnt = alg_widget_child_count(ps->panel);
        alg_widget child_view = cnt > 0 ? alg_widget_child_at(ps->panel, 0) : 0;
        if (child_view == 0 || state_of(child_view, kMenuMagic) == 0) break;
        view = child_view;
    }
    return view;
}

/// 菜单"容器"那份状态（视图/别的东西传进来 → nullptr）
MenuState* menu_def_of(alg_widget menu) {
    auto* s = static_cast<MenuState*>(state_of(menu, kMenuMagic));
    return (s != nullptr && s->role == kMenuRoleDef) ? s : nullptr;
}

/// 当前这一层视图对应的最外层面板（整链的根）
alg_widget menu_root_panel(alg_widget menu) {
    MenuState* def = menu_def_of(menu);
    if (def == 0 || def->view == 0) return 0;
    auto* vs = static_cast<MenuState*>(state_of(def->view, kMenuMagic));
    if (vs == 0) return 0;
    alg_widget panel = vs->panel;
    while (panel != 0) {
        PopupState* ps = popup_state(panel);
        if (ps == 0 || ps->parent_popup == 0) break;
        panel = ps->parent_popup;
    }
    return panel;
}

constexpr uint32_t kMenuBarMagic = kMenuBarMagic_ref;   // 'MBAR'（上面那份引用定义要跟这里相等）
constexpr const char* kMenuBarClass = ALGUI_CLASS_MENU_BAR;
constexpr float kMenuBarHoverSwitchMs = 500.0f;

struct MenuBarItem {
    std::string text;
    alg_widget menu =  0;
};

struct MenuBarState {
    uint32_t magic = 0;
    std::unique_ptr<algui::extras::MenuBarReflection> reflection;
    std::vector<MenuBarItem> items;
    int32_t hover = -1;      ///< 鼠标停在哪个按钮上
    int32_t open = -1;       ///< 哪个按钮的下拉是展开的（-1 = 没有）
    int32_t hot_at = -1;     ///< 当前悬停计时器关联的按钮
    float   hot_ms = 0.0f;   ///< 已经悬停多久；到阈值就切换
};

/// 这个按钮挂的菜单（句柄校验；定义在下面）
alg_widget menubar_menu_of(MenuBarState& s, int32_t index);

/// 检查按钮关联的菜单当前是否仍然打开。
/// 菜单可能由外部关闭，操作前需同步宿主的打开状态。
alg_widget menubar_live_menu(MenuBarState& s, int32_t index) {
    alg_widget menu = menubar_menu_of(s, index);
    return (menu != 0 && algui_menu_levels(menu) > 0) ? menu : 0;
}

alg_widget menubar_menu_of(MenuBarState& s, int32_t index) {
    if (index < 0 || index >= static_cast<int32_t>(s.items.size())) return 0;
    alg_widget m = s.items[static_cast<size_t>(index)].menu;
    return m != 0 && state_of(m, kMenuMagic) != 0 ? m : 0;
}

int32_t menubar_next(alg_widget bar, int32_t from, int32_t step) {
    auto* s = static_cast<MenuBarState*>(state_of(bar, kMenuBarMagic));
    if (!s) return -1;
    const int32_t n = static_cast<int32_t>(s->items.size());
    for (int32_t i = 0; i < n; ++i) {
        from = (from + step + n) % n;
        if (menubar_menu_of(*s, from)) return from;
    }
    return -1;
}

/// 每个按钮的矩形（local，从 0 开始排）
alg_rect menubar_item_rect(alg_widget self, MenuBarState& s, int32_t index) {
    const float pad = style_num(self, ALGUI_STYLE_MENU_BAR_PAD, 12.0f);
    const float gap = style_num(self, ALGUI_STYLE_MENU_BAR_GAP, 2.0f);
    const alg_rect body = alg_widget_get_bounds(self);
    alg_window win = alg_widget_window(self);
    float x = 0.0f;
    for (int32_t i = 0; i < static_cast<int32_t>(s.items.size()); ++i) {
        float w = pad * 2.0f + 24.0f;
        if (win != 0) {
            const alg_size ts = alg_window_measure_text(win, self, s.items[static_cast<size_t>(i)].text.c_str(), 0.0f);
            w = pad * 2.0f + ts.w;
        }
        if (i == index) return alg_rect{x, 0.0f, w, body.h};
        x += w + gap;
    }
    return alg_rect{0.0f, 0.0f, 0.0f, 0.0f};
}

int32_t menubar_hit(alg_widget self, MenuBarState& s, float lx, float ly) {
    const alg_rect body = alg_widget_get_bounds(self);
    if (ly < 0.0f || ly > body.h) return -1;
    for (int32_t i = 0; i < static_cast<int32_t>(s.items.size()); ++i) {
        const alg_rect r = menubar_item_rect(self, s, i);
        if (lx >= r.x && lx < r.x + r.w) return menubar_menu_of(s, i) ? i : -1;
    }
    return -1;
}

/// 展开第 index 个按钮的菜单（-1 = 全收起）：内部实现，公开 API 也调它
int32_t menubar_set_open(alg_widget self, MenuBarState& s, int32_t index) {
    // 以菜单的实际状态为准，点击其他区域也可能关闭菜单。
    if (s.open >= 0 && menubar_live_menu(s, s.open) == 0) {
        s.open = -1;
        alg_widget_invalidate(self);
    }
    if (index == s.open || (index >= 0 && !menubar_menu_of(s, index))) return 0;
    // 先收掉当前这棵（如果开着）
    if (alg_widget cur = menubar_menu_of(s, s.open)) algui_menu_close(cur);
    s.open = -1;
    s.hot_at = -1;
    s.hot_ms = 0.0f;
    if (index < 0) {
        alg_widget_invalidate(self);
        return 1;
    }
    alg_widget menu = menubar_menu_of(s, index);
    if (menu == 0) return 0;
    const alg_rect r = menubar_item_rect(self, s, index);
    const alg_rect body = alg_widget_get_bounds(self);
    algui_menu_close(menu);
    if (!menu_open_level(menu, -1, body.x + r.x, body.y + body.h + 1.0f,
                         0, body.h + 1.0f)) return 0;
    // 记录打开当前视图的菜单条，供左右键切换。
    // 视图是刚建的，这句必须在 popup 之后。
    if (alg_widget view = algui_menu_popup_widget(menu)) {
        if (auto* vs = static_cast<MenuState*>(state_of(view, kMenuMagic))) {
            vs->host_bar = self;
            vs->host_index = index;
        }
    }
    s.open = index;
    alg_widget_request_frame(self, 16.0f);   // 菜单打开时持续查询指针位置
    alg_widget_invalidate(self);
    return 1;
}

int32_t ALG_CALL menubar_proc(alg_widget self, int32_t event,
                              const alg_widget_event_info* info, void* /*user*/) {
    auto raw = alg_widget_user_data(self);
    if (raw == nullptr) return 0;
    if (event == ALG_WE_INIT) {
        auto* fresh = new (raw) MenuBarState();
        fresh->magic = kMenuBarMagic;
        return 1;
    }
    auto* s = static_cast<MenuBarState*>(raw);
    if (event == ALG_WE_DESTROY) {
        if (s->magic == kMenuBarMagic) s->~MenuBarState();
        return 0;
    }
    if (s->magic != kMenuBarMagic) return 0;

    switch (event) {
        case ALG_WE_PAINT: {
            if (info->canvas == nullptr) return 0;
            const alg_rect body = alg_widget_get_bounds(self);
            const alg_color bg = alg_widget_style_color(self, ALGUI_STYLE_MENU_BAR_BG,
                                                        alg_color{0, 0, 0, 0}, ALG_STYLE_ANY_STATE);
            const alg_color text = alg_widget_style_color(self, ALGUI_STYLE_MENU_BAR_TEXT,
                                                          alg_color{23, 26, 33, 255},
                                                          ALG_STYLE_ANY_STATE);
            const alg_color hover_bg = alg_widget_style_color(self, ALGUI_STYLE_MENU_BAR_HOVER,
                                                              alg_color{238, 240, 248, 255},
                                                              ALG_STYLE_ANY_STATE);
            const alg_color open_bg = alg_widget_style_color(self, ALGUI_STYLE_MENU_BAR_OPEN_BG,
                                                             alg_color{226, 230, 240, 255},
                                                             ALG_STYLE_ANY_STATE);
            const alg_color open_fg = alg_widget_style_color(self, ALGUI_STYLE_MENU_BAR_OPEN_FG,
                                                             alg_color{23, 26, 33, 255},
                                                             ALG_STYLE_ANY_STATE);
            const alg_color line = alg_widget_style_color(self, ALGUI_STYLE_MENU_BAR_LINE,
                                                          alg_color{228, 231, 236, 255},
                                                          ALG_STYLE_ANY_STATE);
            const auto disabled = alg_widget_style_color(self, ALGUI_STYLE_MENU_DISABLED,
                                                         alg_color{128,128,128,255}, ALG_STYLE_ANY_STATE);
            const float inset_y = std::clamp(style_num(self, ALGUI_STYLE_MENU_BAR_INSET_Y, 0.f), 0.f, body.h / 2.f);
            const float mb_rad = style_num(self, ALG_STYLE_BORDER_RADIUS, 4.0f);
            if (bg.a > 0) alg_canvas_fill_rect(info->canvas, &body, bg);
            for (int32_t i = 0; i < static_cast<int32_t>(s->items.size()); ++i) {
                alg_rect local = menubar_item_rect(self, *s, i);
                const alg_rect r{body.x + local.x, body.y, local.w, local.h};
                const bool is_open = (i == s->open);
                const bool is_hot = (i == s->hover) || is_open;
                const alg_rect highlight{r.x, r.y + inset_y, r.w, r.h - 2 * inset_y};
                if (is_open) {
                    if (open_bg.a > 0) alg_canvas_fill_round_rect(info->canvas, &highlight, mb_rad, open_bg);
                } else if (is_hot) {
                    if (hover_bg.a > 0) alg_canvas_fill_round_rect(info->canvas, &highlight, mb_rad, hover_bg);
                }
                const alg_rect tr{r.x, r.y, r.w, r.h};
                if (!s->items[static_cast<size_t>(i)].text.empty()) {
                    alg_canvas_draw_text(info->canvas, self,
                                         s->items[static_cast<size_t>(i)].text.c_str(), &tr,
                                         !menubar_menu_of(*s, i) ? disabled : (is_open ? open_fg : text), ALG_ALIGN_CENTER,
                                         ALG_VALIGN_MIDDLE);
                }
            }
            if (line.a > 0) {
                const alg_rect l{body.x, body.y + body.h - 1.0f, body.w, 1.0f};
                alg_canvas_fill_rect(info->canvas, &l, line);
            }
            return 1;
        }

        case ALG_WE_POINTER_MOVE: {
            const int32_t hit = menubar_hit(self, *s, info->x, info->y);
            if (hit != s->hover) {
                s->hover = hit;
                alg_widget_invalidate(self);
            }
            // 菜单已打开时悬停其他按钮，延迟切换到对应菜单。
            if (s->open >= 0) {
                if (hit >= 0 && hit != s->open) {
                    if (s->hot_at != hit) {
                        s->hot_at = hit;
                        s->hot_ms = 0.0f;
                        alg_widget_request_frame(self, 16.0f);   // 要帧才有时钟
                    }
                } else if (s->hot_at >= 0) {
                    s->hot_at = -1;
                    s->hot_ms = 0.0f;
                }
            } else if (s->hot_at >= 0) {
                s->hot_at = -1;
                s->hot_ms = 0.0f;
            }
            return 1;
        }

        case ALG_WE_POINTER_LEAVE:
        case ALG_WE_FOCUS_OUT:
            if (s->hover >= 0) {
                s->hover = -1;
                alg_widget_invalidate(self);
            }
            s->hot_at = -1;
            s->hot_ms = 0.0f;
            return 0;

        case ALG_WE_TICK: {
            // 注意：菜单开着时弹层底板盖在顶栏之上，顶栏收不到 POINTER_MOVE ——
            // 通过 alg_window_pointer_pos 查询指针位置。
            if (s->open >= 0) {
                alg_window win = alg_widget_window(self);
                float px = 0.0f, py = 0.0f;
                const bool has = win != 0 && alg_window_pointer_pos(win, &px, &py) == 1;
                const alg_rect body = alg_widget_get_bounds(self);
                const int32_t hit = has ? menubar_hit(self, *s, px - body.x, py - body.y) : -1;
                if (hit >= 0 && hit != s->open) {
                    if (s->hot_at != hit) {
                        s->hot_at = hit;
                        s->hot_ms = 0.0f;
                    } else {
                        s->hot_ms += info->delta;
                    }
                    const float need = style_num(self, ALGUI_STYLE_MENU_BAR_HOVER_MS,
                                                 kMenuBarHoverSwitchMs);
                    if (s->hot_ms >= need) {
                        const int32_t target = s->hot_at;
                        s->hot_at = -1;
                        s->hot_ms = 0.0f;
                        menubar_set_open(self, *s, target);
                        return 0;
                    }
                } else if (s->hot_at >= 0) {
                    s->hot_at = -1;
                    s->hot_ms = 0.0f;
                }
                alg_widget_request_frame(self, 16.0f);      // 菜单开着就一直轮询
                return 1;
            }
            return 0;
        }

        case ALG_WE_POINTER_DOWN: {
            const int32_t hit = menubar_hit(self, *s, info->x, info->y);
            if (hit < 0) return 0;
            alg_widget_set_focus(self);      // 点顶栏 = 把键盘拿到条上（之后 ←→/↓ 才好用）
            // 点开着的那个 = 收起；点别的 = 切换（Windows 的顶栏就是这个手感）
            menubar_set_open(self, *s, hit == algui_menu_bar_open(self) ? -1 : hit);
            return 1;
        }

        case ALG_WE_KEY_DOWN: {
            const int32_t n = static_cast<int32_t>(s->items.size());
            if (n <= 0) return 0;
            // 菜单已经把焦点拿走了，所以顶栏的键只在"还没展开"时用得上；
            // 展开时 ←→ 交给菜单自己（弹层里 ← 是"退回父层"，这里补一条：条上能切）
            const int32_t key = info->key;
            if (key == ALG_KEY_ESCAPE) {
                if (s->open >= 0) {
                    menubar_set_open(self, *s, -1);
                    return 1;
                }
                return 0;
            }
            if (key == ALG_KEY_LEFT || key == ALG_KEY_RIGHT) {
                if (n <= 0) return 1;
                const int32_t step = key == ALG_KEY_RIGHT ? 1 : -1;
                int32_t at = (s->hover >= 0 ? s->hover : s->open);
                if (at < 0) at = step > 0 ? -1 : 0;
                s->hover = menubar_next(self, at, step);
                alg_widget_invalidate(self);
                return 1;
            }
            if (key == ALG_KEY_DOWN || key == ALG_KEY_ENTER || key == ALG_KEY_SPACE) {
                const int32_t at = s->hover >= 0 ? s->hover : menubar_next(self, -1, 1);
                menubar_set_open(self, *s, at);
                return 1;
            }
            return 0;
        }

        default:
            return 0;
    }
}

} // namespace

algui::extras::MenuBarReflection* algui::extras::menu_bar_reflection(alg_widget w) {
    auto* s = static_cast<MenuBarState*>(state_of(w, kMenuBarMagic));
    if (!s) return nullptr;
    if (!s->reflection) s->reflection = std::make_unique<MenuBarReflection>();
    return s->reflection.get();
}

// 菜单公开 API

int32_t ALG_CALL algui_menu_add_item(alg_widget menu, int32_t parent_id, const char* text_utf8,
                                     int32_t flags) {
    MenuState* def = menu_def_of(menu);
    if (def == nullptr) return -1;
    // 父条目必须存在（-1 = 最外层）；而且不能挂到"分隔条/自己"下面
    if (parent_id >= 0) {
        if (parent_id >= static_cast<int32_t>(def->items.size())) return -1;
        def->items[static_cast<size_t>(parent_id)].flags |= ALGUI_MENU_ITEM_SUB;
    }
    MenuItemDef it;
    it.parent = parent_id;
    it.flags = flags;
    if (text_utf8 != nullptr) it.text = text_utf8;
    def->items.push_back(it);
    return static_cast<int32_t>(def->items.size()) - 1;
}

int32_t ALG_CALL algui_menu_add_separator(alg_widget menu, int32_t parent_id) {
    return algui_menu_add_item(menu, parent_id, "", ALGUI_MENU_ITEM_SEP);
}

void ALG_CALL algui_menu_clear(alg_widget menu) {
    MenuState* def = menu_def_of(menu);
    if (def == nullptr) return;
    algui_menu_close(menu);
    def->items.clear();
}

int32_t ALG_CALL algui_menu_item_count(alg_widget menu) {
    MenuState* def = menu_def_of(menu);
    return def != nullptr ? static_cast<int32_t>(def->items.size()) : 0;
}

const char* ALG_CALL algui_menu_item_text(alg_widget menu, int32_t id) {
    MenuState* def = menu_def_of(menu);
    if (def == nullptr || id < 0 || id >= static_cast<int32_t>(def->items.size())) return "";
    return def->items[static_cast<size_t>(id)].text.c_str();
}

void ALG_CALL algui_menu_set_item_text(alg_widget menu, int32_t id, const char* text_utf8) {
    MenuState* def = menu_def_of(menu);
    if (def == nullptr || id < 0 || id >= static_cast<int32_t>(def->items.size())) return;
    def->items[static_cast<size_t>(id)].text = text_utf8 != nullptr ? text_utf8 : "";
    if (def->view != 0) alg_widget_invalidate(def->view);
}

void ALG_CALL algui_menu_set_item_shortcut(alg_widget menu, int32_t id, const char* text_utf8) {
    MenuState* def = menu_def_of(menu);
    if (def == nullptr || id < 0 || id >= static_cast<int32_t>(def->items.size())) return;
    def->items[static_cast<size_t>(id)].shortcut = text_utf8 != nullptr ? text_utf8 : "";
    if (def->view != 0) alg_widget_invalidate(def->view);
}

void ALG_CALL algui_menu_set_item_icon(alg_widget menu, int32_t id, alg_image icon) {
    MenuState* def = menu_def_of(menu);
    if (def == nullptr || id < 0 || id >= static_cast<int32_t>(def->items.size())) return;
    def->items[static_cast<size_t>(id)].icon = icon;
    if (def->view != 0) alg_widget_invalidate(def->view);
}

void ALG_CALL algui_menu_set_item_flags(alg_widget menu, int32_t id, int32_t flags) {
    MenuState* def = menu_def_of(menu);
    if (def == nullptr || id < 0 || id >= static_cast<int32_t>(def->items.size())) return;
    def->items[static_cast<size_t>(id)].flags = flags;
    if (def->view != 0) alg_widget_invalidate(def->view);
}

int32_t ALG_CALL algui_menu_item_flags(alg_widget menu, int32_t id) {
    MenuState* def = menu_def_of(menu);
    if (def == nullptr || id < 0 || id >= static_cast<int32_t>(def->items.size())) return 0;
    return def->items[static_cast<size_t>(id)].flags;
}

void ALG_CALL algui_menu_set_item_check(alg_widget menu, int32_t id, int32_t checked) {
    MenuState* def = menu_def_of(menu);
    if (def == nullptr || id < 0 || id >= static_cast<int32_t>(def->items.size())) return;
    def->items[static_cast<size_t>(id)].checked = checked != 0 ? 1 : 0;
    if (def->view != 0) alg_widget_invalidate(def->view);
}

int32_t ALG_CALL algui_menu_is_item_check(alg_widget menu, int32_t id) {
    MenuState* def = menu_def_of(menu);
    if (def == nullptr || id < 0 || id >= static_cast<int32_t>(def->items.size())) return 0;
    return def->items[static_cast<size_t>(id)].checked;
}

int32_t ALG_CALL algui_menu_popup(alg_widget menu, float x, float y) {
    if (menu_def_of(menu) == nullptr) return 0;
    algui_menu_close(menu);                       // 已经弹着就先收（再弹 = 重新定位）
    return menu_open_level(menu, -1, x, y, 0) != 0 ? 1 : 0;
}

void ALG_CALL algui_menu_close(alg_widget menu) {
    MenuState* def = menu_def_of(menu);
    if (def == nullptr) return;
    alg_widget root = menu_root_panel(menu);
    def->view = 0;
    if (root != 0) algui_popup_close(root);  // 整链一起走
}

alg_widget ALG_CALL algui_menu_popup_widget(alg_widget menu) {
    MenuState* def = menu_def_of(menu);
    if (def == 0 || def->view == 0) return 0;
    if (state_of(def->view, kMenuMagic) == nullptr) {
        def->view = 0;
        return 0;
    }
    return def->view;
}

int32_t ALG_CALL algui_menu_levels(alg_widget menu) {
    MenuState* def = menu_def_of(menu);
    if (def == 0 || def->view == 0) return 0;
    if (state_of(def->view, kMenuMagic) == nullptr) {
        def->view = 0;
        return 0;
    }
    alg_widget root = menu_root_panel(menu);
    if (root == 0) return 0;
    PopupState* rs = popup_state(root);
    if (rs == 0 || rs->catcher == 0) return 1;
    // 链是线性的：数"祖先里包含 root 的那些层"
    int32_t n = 0;
    const int32_t cnt = alg_widget_child_count(rs->catcher);
    for (int32_t i = 0; i < cnt; ++i) {
        alg_widget child = alg_widget_child_at(rs->catcher, i);
        PopupState* cs = popup_state(child);
        if (cs == nullptr || cs->kind != 1) continue;
        // 从 child 往上走父层，能走到 root 就算在同一链上
        alg_widget p = child;
        int32_t guard = 0;
        while (p != 0 && guard++ < 16) {
            if (p == root) { ++n; break; }
            PopupState* ps = popup_state(p);
            p = ps != 0 ? ps->parent_popup : 0;
        }
    }
    return n > 0 ? n : 1;
}

// 菜单条公开 API

int32_t ALG_CALL algui_menu_bar_add(alg_widget bar, const char* text_utf8, alg_widget menu) {
    auto* s = static_cast<MenuBarState*>(state_of(bar, kMenuBarMagic));
    if (s == nullptr) return -1;
    MenuBarItem it;
    it.text = text_utf8 != nullptr ? text_utf8 : "";
    it.menu = menu;
    s->items.push_back(it);
    alg_widget_invalidate(bar);
    return static_cast<int32_t>(s->items.size()) - 1;
}

void ALG_CALL algui_menu_bar_clear(alg_widget bar) {
    auto* s = static_cast<MenuBarState*>(state_of(bar, kMenuBarMagic));
    if (s == nullptr) return;
    if (s->open >= 0) {
        if (alg_widget m = menubar_menu_of(*s, s->open)) algui_menu_close(m);
    }
    s->items.clear();
    s->hover = -1;
    s->open = -1;
    s->hot_at = -1;
    s->hot_ms = 0.0f;
    alg_widget_invalidate(bar);
}

int32_t ALG_CALL algui_menu_bar_count(alg_widget bar) {
    auto* s = static_cast<MenuBarState*>(state_of(bar, kMenuBarMagic));
    return s != nullptr ? static_cast<int32_t>(s->items.size()) : 0;
}

alg_widget ALG_CALL algui_menu_bar_menu(alg_widget bar, int32_t index) {
    auto* s = static_cast<MenuBarState*>(state_of(bar, kMenuBarMagic));
    if (s == nullptr) return 0;
    return menubar_menu_of(*s, index);
}

int32_t ALG_CALL algui_menu_bar_set_open(alg_widget bar, int32_t index) {
    auto* s = static_cast<MenuBarState*>(state_of(bar, kMenuBarMagic));
    if (s == nullptr) return 0;
    if (index >= static_cast<int32_t>(s->items.size())) index = -1;
    return menubar_set_open(bar, *s, index);
}

int32_t ALG_CALL algui_menu_bar_open(alg_widget bar) {
    auto* s = static_cast<MenuBarState*>(state_of(bar, kMenuBarMagic));
    if (s == nullptr) return -1;
    // 同步由外部关闭的菜单状态。
    if (s->open >= 0 && menubar_live_menu(*s, s->open) == 0) {
        s->open = -1;
        alg_widget_invalidate(bar);
    }
    return s->open;
}

int32_t ALG_CALL algui_menu_bar_item_rect(alg_widget bar, int32_t index, alg_rect* out_rect) {
    auto* s = static_cast<MenuBarState*>(state_of(bar, kMenuBarMagic));
    if (s == nullptr || out_rect == nullptr) return 0;
    if (index < 0 || index >= static_cast<int32_t>(s->items.size())) return 0;
    const alg_rect body = alg_widget_get_bounds(bar);
    const alg_rect local = menubar_item_rect(bar, *s, index);
    out_rect->x = body.x + local.x;
    out_rect->y = body.y;
    out_rect->w = local.w;
    out_rect->h = local.h;
    return 1;
}

void ALG_CALL algui_menu_on_pick(alg_widget menu, algui_menu_pick_fn fn, void* user) {
    MenuState* def = menu_def_of(menu);
    if (def == nullptr) return;
    def->on_pick = fn;
    def->pick_user = user;
}

int32_t algui_menu_ctl_register_self_0(alg_engine engine) {
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = kMenuClass;
    cls.user_data_size = static_cast<uint32_t>(sizeof(MenuState));
    cls.flags = ALG_WCF_INTERACTIVE | ALG_WCF_FOCUSABLE;
    cls.cursor = ALG_CURSOR_ARROW;
    cls.proc = &menu_view_proc;
    cls.user = nullptr;
    return alg_widget_class_register(engine, &cls) ? 1 : 0;
}

int32_t algui_menu_ctl_register_self_1(alg_engine engine) {
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = kMenuBarClass;
    cls.user_data_size = static_cast<uint32_t>(sizeof(MenuBarState));
    cls.flags = ALG_WCF_INTERACTIVE | ALG_WCF_FOCUSABLE;
    cls.cursor = ALG_CURSOR_ARROW;
    cls.proc = &menubar_proc;
    cls.user = nullptr;
    return alg_widget_class_register(engine, &cls) ? 1 : 0;
}
