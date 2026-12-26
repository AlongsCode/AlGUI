#include <algui/algui_dock.h>
#include <algui/algui_extras.h>
#include "../shared/container_content.h"
#include "../shared/extras_draw.h"
#include "../shared/surface_color.h"
#include "../shared/utf8.h"
#include "../shared/widget_access.h"
#include "../shared/window_services.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <new>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#ifdef ALGUI_DOCK_HAVE_YYJSON
#include <yyjson.h>
#endif

namespace {

constexpr float kStrip = 22, kBottomTabs = 22, kDivider = 5, kMinPane = 48;
constexpr char kGuidesClass[] = "algui.dock_guides";

struct Tab {
    alg_widget body =  0;
    alg_widget focus =  0;
};

// A leaf is a tab group. A branch always has two children. User widgets stay
// under the host: the tree rearranges lightweight placement data, not widgets.
struct Node {
    std::vector<Node> children;
    std::vector<Tab> tabs;
    alg_widget selected =  0;
    bool horizontal = true;
    float fraction = 0.5f;
    alg_rect rect{}, divider{};
};

struct Drag {
    alg_widget body =  0;
    alg_widget foreign_host =  0;
    Node* splitter = nullptr;
    float start_x = 0, start_y = 0, initial_fraction = 0, first_size = 0;
    float grab_offset_x = 12.f, grab_offset_y = 12.f;
    alg_widget focus =  0;
    alg_widget overlay =  0;
    alg_widget local_target =  0;
    int side = -1;
    bool outer = false;
    bool started = false;
    bool toolbar_new_row = false;
    float seam_x = 0.f, seam_y = 0.f, seam_h = 0.f;
    float rail_x = 0.f, rail_y = 0.f, rail_w = 0.f;
    alg_point window_origin{};
    std::optional<Node> proposal;
};

struct Placement {
    alg_widget anchor =  0;
    std::vector<alg_widget> siblings;
    int side = ALGUI_DOCK_CENTER;
    bool outer = false;
    float fraction = 0.5f;
    size_t index = 0;
    // 外层停靠组分割快照：即使同组全部页签都离开树，也能准确还原到原停靠边与比例
    int fallback_side = ALGUI_DOCK_CENTER;
    bool fallback_outer = false;
    float fallback_fraction = 0.5f;
    std::vector<alg_widget> fallback_siblings;
};

struct ParkedPane {
    Tab tab;
    Placement placement;
};

struct EdgeTab {
    alg_widget body;
    int side;
    float extent;
    uint32_t group_id = 0; // 非零表示由同一多页签停靠组一起收起，点图钉时整组一起钉回
    alg_rect badge{};
};

// 按面板句柄记录固定按钮的动画状态。
struct PinAnim {
    alg_widget body = 0;
    alg_spring drop{};           ///< 0 = 横向未钉/抬起，1 = 竖直钉入（带轻弹落地）
    alg_spring hover{};          ///< 0..1 悬停微抬与强调色微亮
    float      ripple = 0.0f;    ///< 0..1 钉入瞬间扩散同心涟漪
    bool       ripple_active = false;
    bool       pinned_target = true;
};

// 邻近工具条平滑侧移让位弹簧（仅拖拽工具条时活跃，落位/取消即归零）
struct ToolbarShiftAnim {
    alg_widget body = 0;
    alg_spring dx{};
};

// 浮动和停靠时的吸附动画状态。
struct LiquidSnapAnim {
    bool       has_preview = false;
    bool       preview_is_toolbar = false; ///< 淡出期间保留工具条轮廓
    bool       preview_new_row = false;
    float      seam_x = 0.0f;
    float      seam_y = 0.0f;
    float      seam_h = 0.0f;
    float      rail_x = 0.0f;
    float      rail_y = 0.0f;
    float      rail_w = 0.0f;
    alg_spring px{};
    alg_spring py{};
    alg_spring pw{};
    alg_spring ph{};
    alg_spring attract{};        ///< 0..1 液态吸附强度
    alg_spring compass{};        ///< 0..1 中心引导罗盘浮现进度
    float      cursor_x = 0.0f;
    float      cursor_y = 0.0f;
    bool       has_cursor = false;
    alg_widget settle_body = 0;  ///< 落位后 ~220ms/260ms 边线微光脉冲目标
    bool       settle_is_toolbar = false;
    float      settle_t = 0.0f;  ///< 1.0 -> 0.0 线性衰减
};

struct Dock {
    std::vector<EdgeTab> edge_tabs;
    uint32_t next_edge_group_id = 1;
    alg_widget flyout =  0;
    alg_widget flyout_surface =  0;
    alg_widget hover_badge =  0;
    alg_widget focus_before_peek =  0;
    alg_widget pressed_caption =  0;
    bool pressed_pin = false;
    alg_widget hot_caption =  0;
    bool hot_pin = false;
    alg_widget hot_tab =  0;
    Node* hot_splitter = nullptr;
    float hover_ms = 0, away_ms = 0;
    bool pending_hide = false;
    bool pending_open = false;
    alg_rect flyout_rect{};
    alg_rect flyout_visual_rect{};
    alg_rect flyout_work_rect{};
    int      flyout_side = ALGUI_DOCK_LEFT;
    alg_spring flyout_slide{};       ///< 抽屉滑动进度，范围 0 到 1
    alg_spring flyout_pill_hover{};  ///< 抽屉拉条悬停进度，范围 0 到 1
    bool     flyout_pill_hot = false;
    std::vector<PinAnim> pin_anims;
    std::vector<ToolbarShiftAnim> toolbar_shifts;
    LiquidSnapAnim liquid;
    bool     anim_ticking = false;
    bool     snap_locked = false;    ///< 浮动工具条处于磁吸命中状态时点亮边框反馈
    Node tree;
    Drag drag;
    alg_widget home =  0;
    alg_widget captured_float =  0;
    Placement return_slot;
    std::vector<ParkedPane> parked;
    std::optional<Node> layout_before_detach;
    alg_widget focus_before_detach =  0;
    std::vector<alg_window> floats;
    std::unordered_map<alg_window, alg_widget> float_hosts;
    std::unordered_map<alg_widget, std::string> pane_keys;
    std::vector<alg_widget> pane_order;
    std::string layout_cache;
};

inline float dock_clamp(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline float dock_lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

inline alg_color dock_with_alpha(alg_color c, float scale) {
    const float s = dock_clamp(scale, 0.0f, 1.0f);
    c.a = static_cast<uint8_t>(static_cast<float>(c.a) * s + 0.5f);
    return c;
}

inline alg_color dock_blend(alg_color a, alg_color b, float t) {
    const float k = dock_clamp(t, 0.0f, 1.0f);
    auto mix = [k](uint8_t x, uint8_t y) {
        return static_cast<uint8_t>(static_cast<float>(x) +
                                    (static_cast<float>(y) - static_cast<float>(x)) * k + 0.5f);
    };
    return {mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), mix(a.a, b.a)};
}

alg_layer_filter_desc make_dock_gooey_filter(float blur_sigma, float opacity) {
    alg_layer_filter_desc f{};
    f.struct_size = sizeof(f);
    f.flags = ALG_FILTER_BLUR | ALG_FILTER_COLOR_MATRIX | ALG_FILTER_OPACITY;
    f.opacity = dock_clamp(opacity, 0.0f, 1.0f);
    f.blur_sigma_x = blur_sigma;
    f.blur_sigma_y = blur_sigma;
    f.color_matrix[0] = 1.0f;
    f.color_matrix[6] = 1.0f;
    f.color_matrix[12] = 1.0f;
    f.color_matrix[18] = 22.0f;
    f.color_matrix[19] = -9.0f;
    return f;
}

alg_layer_filter_desc make_dock_blur_filter(float blur_sigma, float opacity) {
    alg_layer_filter_desc f{};
    f.struct_size = sizeof(f);
    f.flags = ALG_FILTER_BLUR | ALG_FILTER_OPACITY;
    f.opacity = dock_clamp(opacity, 0.0f, 1.0f);
    f.blur_sigma_x = blur_sigma;
    f.blur_sigma_y = blur_sigma;
    return f;
}

alg_layer_filter_desc make_dock_backdrop_filter(float blur_sigma) {
    alg_layer_filter_desc f{};
    f.struct_size = sizeof(f);
    f.flags = ALG_FILTER_BACKDROP | ALG_FILTER_BLUR;
    f.blur_sigma_x = blur_sigma;
    f.blur_sigma_y = blur_sigma;
    return f;
}

void request_dock_anim(alg_widget host, Dock& d) {
    if (!host) return;
    d.anim_ticking = true;
    alg_widget_request_frame(host, 8.0f);
}

PinAnim* find_pin_anim(Dock& d, alg_widget body) {
    for (auto& pa : d.pin_anims) {
        if (pa.body == body) return &pa;
    }
    return nullptr;
}

PinAnim& ensure_pin_anim(Dock& d, alg_widget body, bool pinned_now) {
    if (auto* found = find_pin_anim(d, body)) return *found;
    PinAnim pa{};
    pa.body = body;
    pa.pinned_target = pinned_now;
    alg_spring_init(&pa.drop, pinned_now ? 1.0f : 0.0f, 0.28f, 0.58f);
    alg_spring_init(&pa.hover, 0.0f, 0.16f, 0.82f);
    d.pin_anims.push_back(pa);
    return d.pin_anims.back();
}

void trigger_pin_anim(alg_widget host, Dock& d, alg_widget body, bool to_pinned) {
    if (!body) return;
    PinAnim& pa = ensure_pin_anim(d, body, !to_pinned);
    pa.pinned_target = to_pinned;
    if (to_pinned) {
        // 固定时旋转图钉，并在触底时绘制涟漪。
        alg_spring_init(&pa.drop, 0.0f, 0.28f, 0.56f);
        alg_spring_set_target(&pa.drop, 1.0f);
        alg_spring_impulse(&pa.drop, 2.2f);
        pa.ripple = 0.01f;
        pa.ripple_active = true;
    } else {
        // 取消固定后旋转到横向。
        alg_spring_init(&pa.drop, 1.0f, 0.26f, 0.68f);
        alg_spring_set_target(&pa.drop, 0.0f);
        pa.ripple = 0.0f;
        pa.ripple_active = false;
    }
    request_dock_anim(host, d);
}

void sync_pin_hover(alg_widget host, Dock& d, alg_widget hot_body, bool is_pin) {
    bool changed = false;
    if (is_pin && hot_body) {
        const bool pinned_now = (hot_body != d.flyout);
        PinAnim& pa = ensure_pin_anim(d, hot_body, pinned_now);
        if (pa.hover.target != 1.0f) {
            alg_spring_set_target(&pa.hover, 1.0f);
            changed = true;
        }
    }
    for (auto& pa : d.pin_anims) {
        const float want = (is_pin && pa.body == hot_body) ? 1.0f : 0.0f;
        if (pa.hover.target != want) {
            alg_spring_set_target(&pa.hover, want);
            changed = true;
        }
    }
    if (changed) request_dock_anim(host, d);
}

float toolbar_height(alg_widget body);

void trigger_liquid_settle(alg_widget host, Dock& d, alg_widget body) {
    if (!body) return;
    d.liquid.settle_body = body;
    d.liquid.settle_is_toolbar = (toolbar_height(body) > 0.f);
    d.liquid.settle_t = 1.0f;
    request_dock_anim(host, d);
}

alg_rect flyout_pull_pill_rect(const alg_rect& vis, int side, float hover_t) {
    const float h = dock_clamp(hover_t, 0.0f, 1.0f);
    const float thick = dock_lerp(7.0f, 9.0f, h);
    const float len = dock_lerp(42.0f, 52.0f, h);
    if (side == ALGUI_DOCK_LEFT) {
        return {vis.x + vis.w - 1.0f, vis.y + (vis.h - len) * 0.5f, thick, len};
    }
    if (side == ALGUI_DOCK_RIGHT) {
        return {vis.x - thick + 1.0f, vis.y + (vis.h - len) * 0.5f, thick, len};
    }
    if (side == ALGUI_DOCK_TOP) {
        return {vis.x + (vis.w - len) * 0.5f, vis.y + vis.h - 1.0f, len, thick};
    }
    return {vis.x + (vis.w - len) * 0.5f, vis.y - thick + 1.0f, len, thick};
}

Dock* dock_of(alg_widget host) {
    return static_cast<Dock*>(algui_instance_data_of_class(host, ALGUI_CLASS_DOCK_PANE));
}

bool contains(const alg_rect& r, float x, float y) {
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

Node* group(Node& n, alg_widget body, Node** parent = nullptr) {
    for (const auto& tab : n.tabs)
        if (tab.body == body) return &n;
    for (auto& child : n.children) {
        if (Node* found = group(child, body, parent)) {
            if (parent && found == &child) *parent = &n;
            return found;
        }
    }
    return nullptr;
}

Node* at(Node& n, float x, float y) {
    if (!contains(n.rect, x, y)) return nullptr;
    for (auto& child : n.children)
        if (Node* found = at(child, x, y)) return found;
    return &n; // leaf or the divider between two branches
}

constexpr float kCaptionButton = 22;
constexpr char kFlyoutClass[] = "algui.dock_flyout";

constexpr float kGrip = 19, kToolbarCaption = 21;
constexpr float kCompactFloatPadX = 3.f, kCompactFloatPadY = 3.f;
constexpr float kCompactFloatGripW = 18.f, kCompactFloatCloseW = 22.f;
constexpr float kToolbarDetachHysteresis = 24.f;

float toolbar_height(alg_widget body) {
    return body ? std::max(0.f, alg_widget_style_number(body, ALGUI_STYLE_DOCK_TOOLBAR_HEIGHT, 0, ALG_STYLE_ANY_STATE)) : 0;
}

float dock_card_radius(alg_widget host);

bool compact_toolbar_float(alg_widget host) {
    if (!host) return false;
    return dock_card_radius(host) > 0.f ||
           alg_widget_style_number(host, "dock-toolbar-compact-float", 0.f, ALG_STYLE_ANY_STATE) != 0.f;
}

bool toolbar_wrap_enabled(alg_widget host) {
    return host != 0 &&
           alg_widget_style_number(host, "dock-toolbar-wrap", 0.f, ALG_STYLE_ANY_STATE) != 0.f;
}

float toolbar_h_gap(float card_radius) {
    return card_radius > 0.f ? 4.f : 1.f;
}

float strip_height(const Node& n) {
    if (n.horizontal && n.children.size() == 2) {
        const float left = strip_height(n.children.front()), right = strip_height(n.children.back());
        return left > 0 && right > 0 ? std::max(left, right) : 0.f;
    }
    return n.tabs.size() == 1 ? toolbar_height(n.selected) : 0.f;
}

float toolbar_width(const Node& n, float h_gap = 1.f) {
    if (!n.children.empty())
        return toolbar_width(n.children.front(), h_gap) + h_gap + toolbar_width(n.children.back(), h_gap);
    return std::max(kGrip, alg_widget_style_number(n.selected, ALGUI_STYLE_DOCK_TOOLBAR_WIDTH,
        0, ALG_STYLE_ANY_STATE)) + std::max(0.f, alg_widget_style_number(n.selected,
        "dock-toolbar-inset", 0, ALG_STYLE_ANY_STATE));
}

bool grip_only(const Node& n) {
    return n.children.empty() && strip_height(n) > 0 && n.rect.h <= strip_height(n);
}

bool no_header(const Node& n, bool satellite) {
    return !satellite && n.children.empty() && n.tabs.size() == 1 && n.selected &&
           !grip_only(n) &&
           alg_widget_style_number(n.selected, ALGUI_STYLE_DOCK_PANE_NO_HEADER, 0, ALG_STYLE_ANY_STATE) != 0;
}

float caption_height(const Node& n, bool satellite, bool compact_float = false) {
    if (no_header(n, satellite)) return 0.f;
    if (satellite && strip_height(n) > 0) return compact_float ? 0.f : kToolbarCaption;
    return kStrip;
}

bool fixed_divider(const Node& n) {
    if (n.children.empty()) return false;
    if (n.horizontal) return strip_height(n) > 0;
    return strip_height(n.children.front()) > 0 || strip_height(n.children.back()) > 0;
}

bool has_tools(const Node& n) {
    return n.selected && !grip_only(n) && !no_header(n, false) &&
           alg_widget_style_number(n.selected, ALGUI_STYLE_DOCK_PANE_TOOLS, 1, ALG_STYLE_ANY_STATE) != 0;
}

alg_rect caption_button(alg_rect r, bool pin) {
    const float width = std::min(kCaptionButton, r.w / 3);
    return {r.x + r.w - (pin ? 2 : 1) * width, r.y, width, std::min(kStrip, r.h)};
}

alg_rect toolbar_grip(const Node& n, bool satellite, bool compact_float = false) {
    if (satellite && compact_float && strip_height(n) > 0) {
        const float y = std::min(n.rect.h, kCompactFloatPadY);
        const float h = std::max(0.f, std::min(strip_height(n), n.rect.h - 2.f * kCompactFloatPadY));
        return {n.rect.x + kCompactFloatPadX, n.rect.y + y,
                std::min(kCompactFloatGripW, std::max(0.f, n.rect.w - 2.f * kCompactFloatPadX)), h};
    }
    const float margin = satellite ? 1.f : std::max(0.f, alg_widget_style_number(
        n.selected, "dock-toolbar-inset", 0, ALG_STYLE_ANY_STATE));
    const float x = std::min(n.rect.w, margin);
    const float y = satellite ? std::min(n.rect.h, kToolbarCaption) : 0.f;
    return {n.rect.x + x, n.rect.y + y, std::min(kGrip, n.rect.w - x),
            std::min(strip_height(n), n.rect.h - y)};
}

float toolbar_shift_dx(const Dock* d, alg_widget body) {
    if (!d || !body) return 0.f;
    for (const auto& s : d->toolbar_shifts) {
        if (s.body == body) return s.dx.value;
    }
    return 0.f;
}

void clear_toolbar_shifts(Dock& d) {
    d.toolbar_shifts.clear();
}

void collect_toolbar_leaves(const Node& n, std::vector<const Node*>& out) {
    if (n.children.empty()) {
        if (strip_height(n) > 0 && n.selected) out.push_back(&n);
        return;
    }
    collect_toolbar_leaves(n.children.front(), out);
    collect_toolbar_leaves(n.children.back(), out);
}

void collect_toolbar_leaves_mut(Node& n, std::vector<Node*>& out) {
    if (n.children.empty()) {
        if (strip_height(n) > 0 && n.selected) out.push_back(&n);
        return;
    }
    collect_toolbar_leaves_mut(n.children.front(), out);
    collect_toolbar_leaves_mut(n.children.back(), out);
}

float toolbar_row_gap(const Node& row) {
    const Node* first = &row;
    while (!first->children.empty()) first = &first->children.front();
    return std::max(1.f, alg_widget_style_number(first->selected, "dock-toolbar-row-gap",
                                                 1.f, ALG_STYLE_ANY_STATE));
}

float wrapped_toolbar_row_height(const Node& row, float avail_w, float h_gap, bool wrap) {
    const float base_h = strip_height(row);
    if (!wrap || !row.horizontal || row.children.empty() || base_h <= 0.f || avail_w <= 0.f) {
        return base_h;
    }
    if (toolbar_width(row, h_gap) <= avail_w) return base_h;
    std::vector<const Node*> leaves;
    collect_toolbar_leaves(row, leaves);
    if (leaves.size() <= 1) return base_h;
    const float r_gap = toolbar_row_gap(row);
    float total_h = 0.f;
    float cur_x = 0.f;
    float cur_h = 0.f;
    int visual_rows = 0;
    for (const Node* lf : leaves) {
        const float w = toolbar_width(*lf, h_gap);
        const float h = strip_height(*lf);
        if (cur_h > 0.f && cur_x + h_gap + w > avail_w) {
            total_h += (visual_rows > 0 ? r_gap : 0.f) + cur_h;
            ++visual_rows;
            cur_x = w;
            cur_h = h;
        } else {
            cur_x = (cur_h > 0.f) ? (cur_x + h_gap + w) : w;
            cur_h = std::max(cur_h, h);
        }
    }
    if (cur_h > 0.f) total_h += (visual_rows > 0 ? r_gap : 0.f) + cur_h;
    return total_h > 0.f ? total_h : base_h;
}

alg_rect update_wrapped_subtree_bounds(Node& n) {
    if (n.children.empty()) return n.rect;
    const alg_rect a = update_wrapped_subtree_bounds(n.children.front());
    const alg_rect b = update_wrapped_subtree_bounds(n.children.back());
    const float x0 = std::min(a.x, b.x);
    const float y0 = std::min(a.y, b.y);
    const float x1 = std::max(a.x + a.w, b.x + b.w);
    const float y1 = std::max(a.y + a.h, b.y + b.h);
    n.rect = {x0, y0, std::max(0.f, x1 - x0), std::max(0.f, y1 - y0)};
    n.divider = {0.f, 0.f, 0.f, 0.f};
    return n.rect;
}

alg_widget first_other_toolbar_in_row(const Node& row, alg_widget exclude) {
    if (row.children.empty()) return (row.selected && row.selected != exclude) ? row.selected : 0;
    if (alg_widget a = first_other_toolbar_in_row(row.children.front(), exclude)) return a;
    return first_other_toolbar_in_row(row.children.back(), exclude);
}

bool toolbar_band_y_range(const Node& tree, float& out_top, float& out_bottom) {
    bool found = false;
    const Node* cur = &tree;
    while (cur->children.size() == 2 && !cur->horizontal && strip_height(cur->children.front()) > 0.f) {
        const alg_rect& r = cur->children.front().rect;
        if (!found) { out_top = r.y; out_bottom = r.y + r.h; found = true; }
        else { out_top = std::min(out_top, r.y); out_bottom = std::max(out_bottom, r.y + r.h); }
        cur = &cur->children.back();
    }
    if (!found && strip_height(*cur) > 0.f) {
        out_top = cur->rect.y;
        out_bottom = cur->rect.y + cur->rect.h;
        found = true;
    }
    return found;
}

bool dock_has_frame_border(alg_widget host);

bool dock_tabs_bottom(alg_widget host) {
    return host && alg_widget_style_number(host, ALGUI_STYLE_DOCK_TABS_BOTTOM, 0, ALG_STYLE_ANY_STATE) != 0;
}

float dock_card_radius(alg_widget host) {
    return host ? std::max(0.f, alg_widget_style_number(host, "dock-card-radius", 0.f, ALG_STYLE_ANY_STATE)) : 0.f;
}

bool use_bottom_tabs(alg_widget host, const Node& n, bool satellite) {
    return dock_tabs_bottom(host) && n.children.empty() && n.tabs.size() > 1 &&
           !grip_only(n) && !no_header(n, satellite);
}

alg_rect caption_rect(const Node& n, bool satellite) {
    const float width = satellite
        ? std::max(0.f, n.rect.w - (strip_height(n) > 0 ? 17.f : 28.f))
        : n.rect.w - (has_tools(n) ? 2 * caption_button(n.rect, false).w : 0);
    return {n.rect.x, n.rect.y, std::max(0.f, width), std::min(caption_height(n, satellite), n.rect.h)};
}

alg_rect bottom_strip_rect(alg_widget host, const Node& n, bool satellite) {
    const float ins = (satellite && dock_has_frame_border(host)) ? 1.f : 0.f;
    const float cap_h = std::min(caption_height(n, satellite), n.rect.h);
    const float h = std::min(kBottomTabs, std::max(0.f, n.rect.h - cap_h - ins));
    return {n.rect.x + ins, n.rect.y + n.rect.h - ins - h,
            std::max(0.f, n.rect.w - 2.f * ins), h};
}

std::vector<alg_rect> bottom_tab_rects(alg_widget host, const Node& n, bool satellite) {
    std::vector<alg_rect> out;
    out.reserve(n.tabs.size());
    const alg_rect strip = bottom_strip_rect(host, n, satellite);
    if (n.tabs.empty() || strip.w <= 0.f || strip.h <= 0.f) {
        out.resize(n.tabs.size(), {strip.x, strip.y, 0.f, strip.h});
        return out;
    }
    alg_window win = alg_widget_window(host);
    std::vector<float> widths;
    widths.reserve(n.tabs.size());
    float total = 0.f;
    for (const auto& tab : n.tabs) {
        const char* raw = alg_widget_get_text(tab.body);
        float w = 52.f;
        if (win && raw && raw[0] != '\0') {
            w = std::max(36.f, std::ceil(alg_window_measure_text(win, host, raw, 0.f).w) + 18.f);
        }
        widths.push_back(w);
        total += w;
    }
    const bool scaled = total > strip.w && total > 0.f;
    const float scale = scaled ? (strip.w / total) : 1.f;
    float x = strip.x;
    for (size_t i = 0; i < n.tabs.size(); ++i) {
        float w = (scaled && i + 1 == n.tabs.size())
            ? std::max(0.f, strip.x + strip.w - x)
            : std::floor(widths[i] * scale);
        out.push_back({x, strip.y, w, strip.h});
        x += w;
    }
    return out;
}

alg_rect tab_rect(alg_widget host, const Node& n, size_t i, bool satellite = false) {
    if (no_header(n, satellite))
        return {n.rect.x, n.rect.y, 0.f, 0.f};
    if (!satellite && grip_only(n))
        return toolbar_grip(n, false);
    const bool compact_fl = satellite && compact_toolbar_float(host) && strip_height(n) > 0;
    if (compact_fl)
        return toolbar_grip(n, true, true);
    if (use_bottom_tabs(host, n, satellite)) {
        const auto rects = bottom_tab_rects(host, n, satellite);
        return i < rects.size() ? rects[i] : alg_rect{n.rect.x, n.rect.y, 0.f, 0.f};
    }
    const float width = satellite ? std::max(0.f, n.rect.w - (strip_height(n) > 0 ? 17.f : 28.f)) :
        n.rect.w - (has_tools(n) ? 2 * caption_button(n.rect, false).w : 0);
    const float start = std::floor(width * i / n.tabs.size());
    const float end = std::floor(width * (i + 1) / n.tabs.size());
    return {n.rect.x + start, n.rect.y, end - start, std::min(caption_height(n, satellite, compact_fl), n.rect.h)};
}

bool color_eq(alg_color a, alg_color b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

alg_color dock_border_color(alg_widget host, bool active) {
    const alg_color base = alg_widget_style_color(host, ALGUI_STYLE_DOCK_BORDER, {0,0,0,0}, ALG_STYLE_ANY_STATE);
    if (!active) return base;
    const alg_color act = alg_widget_style_color(host, ALGUI_STYLE_DOCK_ACTIVE_BORDER, {0,0,0,0}, ALG_STYLE_ANY_STATE);
    return act.a ? act : base;
}

bool dock_has_frame_border(alg_widget host) {
    return dock_border_color(host, true).a != 0 || dock_border_color(host, false).a != 0;
}

void size_content(alg_widget slot, alg_rect body) {
    const auto old = alg_widget_get_bounds(slot);
    const bool changed = std::fabs(body.x - old.x) > 0.01f || std::fabs(body.y - old.y) > 0.01f ||
                         std::fabs(body.w - old.w) > 0.01f || std::fabs(body.h - old.h) > 0.01f;
    algui_translate_children(slot, body.x - old.x, body.y - old.y);
    alg_widget_set_bounds(slot, &body);
    if (alg_widget child = alg_widget_child_at(slot, 0)) {
        const auto original = alg_widget_get_bounds(child);
        algui_translate_children(child, body.x - original.x, body.y - original.y);
        alg_widget_set_bounds(child, &body);
    }
    if (changed) alg_widget_notify_resize(slot);
}

/// 计算停靠树顶部连续工具栏带占用的精确高度（含行间距及下方卡片工作区 3px 间隙；无顶部工具栏时返回 0）。
float top_toolbar_band_height(const Node& tree, float avail_w, float avail_h, bool satellite,
                              float card_radius, bool wrap_toolbars = false) {
    if (satellite || avail_h <= 0.f) return 0.f;
    float y = 0.f;
    float rem = avail_h;
    bool after_toolbar = false;
    const float h_gap = toolbar_h_gap(card_radius);
    const Node* cur = &tree;
    while (!cur->children.empty() && !cur->horizontal && strip_height(cur->children.front()) > 0.f) {
        float divider_width = 1.f;
        if (after_toolbar) {
            divider_width = toolbar_row_gap(cur->children.front());
        }
        const float handle = std::min(divider_width, rem);
        const float space = std::max(0.f, rem - handle);
        const float top = wrapped_toolbar_row_height(cur->children.front(), avail_w, h_gap, wrap_toolbars);
        const float first = std::min(top, space);
        y += first + handle;
        rem = std::max(0.f, space - first);
        after_toolbar = true;
        cur = &cur->children.back();
    }
    if (!after_toolbar) return 0.f;
    if (card_radius > 0.f && strip_height(*cur) == 0.f) {
        y += std::min(3.f, rem);
    }
    return y;
}

void layout(Node& n, alg_rect rect, bool apply, bool satellite = false, bool after_toolbar = false,
            float frame_inset = 0.f, bool bottom_tabs = false, float card_radius = 0.f,
            const alg_rect* work_override = nullptr, bool compact_float = false,
            const Dock* shift_dock = nullptr, bool wrap_toolbars = false) {
    const bool toolbar_above = !n.children.empty() && !n.horizontal && strip_height(n.children.front()) > 0;
    const bool entering_work = !satellite && after_toolbar && !toolbar_above && strip_height(n) == 0.f;
    if (entering_work && work_override != nullptr) {
        rect = *work_override;
        work_override = nullptr;
    } else if (entering_work && card_radius > 0.f) {
        const float gap = std::min(3.f, rect.h);
        rect.y += gap;
        rect.h = std::max(0.f, rect.h - gap);
    }
    n.rect = rect;
    if (n.children.empty()) {
        if (!apply) return;
        const bool compact = satellite ? strip_height(n) > 0 : grip_only(n);
        const bool slim_float = satellite && compact && compact_float;
        const bool card_pane = !satellite && !compact && !no_header(n, satellite) && card_radius > 0.f;
        const auto handle = compact ? toolbar_grip(n, satellite, slim_float) : alg_rect{};
        const float grip = compact ? handle.w : 0;
        const float left = compact ? handle.x + grip - rect.x : 0;
        const float right_res = slim_float ? (kCompactFloatPadX + kCompactFloatCloseW) : 0.f;
        const float top_pad = slim_float ? kCompactFloatPadY : 0.f;
        const float strip = compact && (!satellite || slim_float)
            ? top_pad : std::min(caption_height(n, satellite, slim_float), rect.h);
        const float ins = card_pane ? 1.f : ((satellite && !compact) ? frame_inset : 0.f);
        const bool has_bot = (!compact && bottom_tabs && n.tabs.size() > 1 && !no_header(n, satellite));
        const float bot = has_bot
            ? std::min(kBottomTabs, std::max(0.f, rect.h - strip - (satellite ? ins : 0.f))) : 0.f;
        const float ins_bot = slim_float ? kCompactFloatPadY
            : (card_pane ? std::min(std::max(1.f, std::ceil(card_radius) - 1.f), std::max(0.f, rect.h - strip - bot))
                         : ins);
        alg_rect body{rect.x + left + ins, rect.y + strip,
                      std::max(0.f, rect.w - left - right_res - 2.f * ins),
                      std::max(0.f, rect.h - strip - bot - ins_bot)};
        const float shift_x = (!satellite && compact && shift_dock) ? toolbar_shift_dx(shift_dock, n.selected) : 0.f;

        for (const auto& tab : n.tabs) {
            alg_widget_set_visible(tab.body, tab.body == n.selected);
            auto area = body;
            if (const float height = toolbar_height(tab.body); height > 0) {
                area.h = std::min(area.h, height);
                const float width = alg_widget_style_number(tab.body, ALGUI_STYLE_DOCK_TOOLBAR_WIDTH, 0, ALG_STYLE_ANY_STATE);
                if (width > 0) area.w = std::min(area.w, std::max(0.f, width - grip));
                area.x += shift_x;
            }
            size_content(tab.body, area);
        }
        return;
    }
    const float length = n.horizontal ? rect.w : rect.h;
    const float h_gap = toolbar_h_gap(card_radius);
    if (!satellite && wrap_toolbars && fixed_divider(n) && n.horizontal &&
        toolbar_width(n, h_gap) > rect.w) {
        std::vector<Node*> leaves;
        collect_toolbar_leaves_mut(n, leaves);
        if (leaves.size() > 1) {
            const float r_gap = toolbar_row_gap(n);
            std::vector<std::vector<Node*>> vrows;
            float cur_x = 0.f;
            for (Node* lf : leaves) {
                const float w = toolbar_width(*lf, h_gap);
                if (!vrows.empty() && cur_x + h_gap + w > rect.w) {
                    vrows.push_back({lf});
                    cur_x = w;
                } else if (vrows.empty()) {
                    vrows.push_back({lf});
                    cur_x = w;
                } else {
                    vrows.back().push_back(lf);
                    cur_x += h_gap + w;
                }
            }
            float y = 0.f;
            for (size_t ri = 0; ri < vrows.size(); ++ri) {
                if (ri > 0) y += r_gap;
                float row_h = 0.f;
                for (Node* lf : vrows[ri]) row_h = std::max(row_h, strip_height(*lf));
                row_h = std::min(row_h, std::max(0.f, rect.h - y));
                float x = 0.f;
                for (size_t ci = 0; ci < vrows[ri].size(); ++ci) {
                    if (ci > 0) x += h_gap;
                    Node* lf = vrows[ri][ci];
                    const float rem_w = std::max(0.f, rect.w - x);
                    const float want_w = toolbar_width(*lf, h_gap);
                    const float lf_w = (ci + 1 == vrows[ri].size()) ? rem_w : std::min(want_w, rem_w);
                    const alg_rect lf_r{rect.x + x, rect.y + y, lf_w, std::min(row_h, strip_height(*lf))};
                    layout(*lf, lf_r, apply, false, false, frame_inset, bottom_tabs, card_radius,
                           nullptr, false, shift_dock, false);
                    x += lf_w;
                }
                y += row_h;
            }
            update_wrapped_subtree_bounds(n);
            n.rect = rect;
            n.divider = rect;
            return;
        }
    }
    float divider_width = fixed_divider(n) ? (n.horizontal ? h_gap : 1.f) : kDivider;
    if (after_toolbar && toolbar_above) {
        divider_width = toolbar_row_gap(n.children.front());
    }
    const float handle = std::min(divider_width, length);
    const float space = length - handle;
    const float minimum = std::min(kMinPane, space * 0.5f);
    float first = std::clamp(std::round(space * n.fraction), minimum, space - minimum);
    if (fixed_divider(n)) {
        if (n.horizontal) {
            const float left = toolbar_width(n.children.front(), h_gap), right = toolbar_width(n.children.back(), h_gap);
            first = std::min(left, std::floor(space * left / (left + right)));
            if (space >= left + right) first = left;
        } else {
            const float top = wrapped_toolbar_row_height(n.children.front(), rect.w, h_gap, !satellite && wrap_toolbars);
            const float bot = wrapped_toolbar_row_height(n.children.back(), rect.w, h_gap, !satellite && wrap_toolbars);
            first = top > 0 ? std::min(top, space) : std::max(0.f, space - bot);
        }
    }
    auto before = rect, after = rect;
    n.divider = rect;
    if (n.horizontal) {
        before.w = first;
        after.x += first + handle;
        after.w = space - first;
        n.divider.x += first;
        n.divider.w = handle;
        if (fixed_divider(n)) {
            before.h = std::min(before.h, strip_height(n.children.front()));
            after.h = std::min(after.h, strip_height(n.children.back()));
        }
    } else {
        before.h = first;
        after.y += first + handle;
        after.h = space - first;
        if (strip_height(n.children.front()) > 0) before.y += handle;
        else n.divider.y += first;
        n.divider.h = handle;
    }
    layout(n.children[0], before, apply, false, false, frame_inset, bottom_tabs, card_radius, nullptr, false, shift_dock, wrap_toolbars);
    layout(n.children[1], after, apply, false, toolbar_above, frame_inset, bottom_tabs, card_radius,
           toolbar_above ? work_override : nullptr, false, shift_dock, wrap_toolbars);
}

void arrange(alg_widget host, Dock& d) {
    alg_rect r = alg_widget_get_bounds(host);
    if (alg_widget_style_number(host, ALGUI_STYLE_FILL_PARENT, 0, ALG_STYLE_ANY_STATE)) {
        r = alg_widget_get_bounds(alg_widget_parent(host));
        const float pad = std::max(0.0f, alg_widget_style_number(host, ALGUI_STYLE_FILL_MARGIN, 0, ALG_STYLE_ANY_STATE));
        const float top = std::max(0.0f, alg_widget_style_number(host, "dock-top-margin", pad, ALG_STYLE_ANY_STATE));
        r = {r.x + pad, r.y + top, std::max(0.0f, r.w - 2 * pad), std::max(0.0f, r.h - top - pad)};
        alg_widget_set_bounds(host, &r);
    }
    r.w = std::max(0.0f, r.w);
    r.h = std::max(0.0f, r.h);
    const float card_r = d.home ? 0.f : dock_card_radius(host);
    const float opad = d.home ? 0.f : std::max(0.f, alg_widget_style_number(host, "dock-outer-pad", 0.f, ALG_STYLE_ANY_STATE));
    const bool wrap_tb = !d.home && toolbar_wrap_enabled(host);
    const float top_tb_h = (!d.home && !d.edge_tabs.empty())
        ? top_toolbar_band_height(d.tree, std::max(0.f, r.w - 2.f * opad), std::max(0.f, r.h - opad),
                                  false, card_r, wrap_tb)
        : 0.f;

    // 顶部存在停靠工具条时，自动隐藏边栏与抽屉仅占用工具条下方工作区，不覆盖也不挤移顶部工具条
    alg_rect work_r = top_tb_h > 0.f
        ? alg_rect{r.x, r.y + top_tb_h, r.w, std::max(0.f, r.h - top_tb_h)}
        : r;
    for (int side = ALGUI_DOCK_LEFT; side <= ALGUI_DOCK_BOTTOM; ++side) {
        const bool vertical = side == ALGUI_DOCK_LEFT || side == ALGUI_DOCK_RIGHT;
        std::vector<EdgeTab*> side_tabs;
        for (auto& t : d.edge_tabs) {
            if (t.side == side) side_tabs.push_back(&t);
        }
        if (side_tabs.empty()) continue;
        const float thick = std::min(kStrip, vertical ? work_r.w : work_r.h);
        const float avail = vertical ? work_r.h : work_r.w;
        alg_window win = alg_widget_window(host);
        std::vector<float> lengths;
        lengths.reserve(side_tabs.size());
        float total = 0.f;
        for (const EdgeTab* t : side_tabs) {
            const char* raw = alg_widget_get_text(t->body);
            std::string_view title = raw ? raw : "";
            float natural = 84.f;
            if (vertical) {
                size_t clusters = 0;
                for (size_t pos = 0; pos < title.size(); pos = cluster_next(title, pos)) ++clusters;
                natural = std::max(56.f, 10.f + static_cast<float>(clusters) * 18.f);
            } else if (win != 0 && !title.empty()) {
                natural = std::max(56.f, std::ceil(alg_window_measure_text(win, host, raw, 0.f).w) + 18.f);
            }
            lengths.push_back(natural);
            total += natural;
        }
        const float scale = (total > avail && total > 0.f) ? (avail / total) : 1.f;
        float offset = 0;
        for (size_t i = 0; i < side_tabs.size(); ++i) {
            const float length = std::floor(lengths[i] * scale);
            side_tabs[i]->badge = vertical
                ? alg_rect{side == ALGUI_DOCK_LEFT ? work_r.x : work_r.x + work_r.w - thick, work_r.y + offset, thick, length}
                : alg_rect{work_r.x + offset, side == ALGUI_DOCK_TOP ? work_r.y : work_r.y + work_r.h - thick, length, thick};
            offset += length;
        }
        if (vertical) work_r.w -= thick; else work_r.h -= thick;
        if (side == ALGUI_DOCK_LEFT) work_r.x += thick;
        if (side == ALGUI_DOCK_TOP) work_r.y += thick;
    }
    if (opad > 0.f) {
        work_r.x += opad;
        work_r.w = std::max(0.f, work_r.w - 2.f * opad);
        work_r.h = std::max(0.f, work_r.h - opad);
    }
    const alg_rect tree_r = top_tb_h > 0.f
        ? alg_rect{r.x + opad, r.y, std::max(0.f, r.w - 2.f * opad), std::max(0.f, r.h - opad)}
        : work_r;
    const float frame_ins = dock_has_frame_border(host) ? 1.f : 0.f;
    const bool compact_fl = d.home != 0 && compact_toolbar_float(host);
    layout(d.tree, tree_r, true, d.home != 0, false, frame_ins, dock_tabs_bottom(host),
           card_r, top_tb_h > 0.f ? &work_r : nullptr, compact_fl, d.home ? nullptr : &d, wrap_tb);
    d.flyout_work_rect = work_r;
    if (d.flyout) {
        for (const auto& tab : d.edge_tabs) {
            if (tab.body != d.flyout) continue;
            auto box = work_r;
            if (tab.side == ALGUI_DOCK_LEFT || tab.side == ALGUI_DOCK_RIGHT) {
                box.w = std::min(work_r.w, tab.extent);
                if (tab.side == ALGUI_DOCK_RIGHT) box.x += work_r.w - box.w;
            } else {
                box.h = std::min(work_r.h, tab.extent);
                if (tab.side == ALGUI_DOCK_BOTTOM) box.y += work_r.h - box.h;
            }
            d.flyout_side = tab.side;
            d.flyout_rect = box;
            // flyout_rect 始终保留完整布局，滑动动画只影响绘制范围。
            const float slide = dock_clamp(d.flyout_slide.value, 0.0f, 1.0f);
            alg_rect vis = box;
            if (tab.side == ALGUI_DOCK_LEFT) {
                vis.w = std::max(1.0f, box.w * slide);
            } else if (tab.side == ALGUI_DOCK_RIGHT) {
                vis.w = std::max(1.0f, box.w * slide);
                vis.x = box.x + box.w - vis.w;
            } else if (tab.side == ALGUI_DOCK_TOP) {
                vis.h = std::max(1.0f, box.h * slide);
            } else {
                vis.h = std::max(1.0f, box.h * slide);
                vis.y = box.y + box.h - vis.h;
            }
            d.flyout_visual_rect = vis;
            // 向工作区扩展 28px，覆盖投影和拉条的绘制范围。
            constexpr float kFlyoutShadowPad = 28.0f;
            alg_rect surf = vis;
            if (tab.side == ALGUI_DOCK_LEFT) {
                surf.w = std::min(work_r.x + work_r.w - surf.x, surf.w + kFlyoutShadowPad);
            } else if (tab.side == ALGUI_DOCK_RIGHT) {
                const float nx = std::max(work_r.x, surf.x - kFlyoutShadowPad);
                surf.w += (surf.x - nx);
                surf.x = nx;
            } else if (tab.side == ALGUI_DOCK_TOP) {
                surf.h = std::min(work_r.y + work_r.h - surf.y, surf.h + kFlyoutShadowPad);
            } else {
                const float ny = std::max(work_r.y, surf.y - kFlyoutShadowPad);
                surf.h += (surf.y - ny);
                surf.y = ny;
            }
            alg_widget_set_bounds(d.flyout_surface, &surf);
            const float strip = std::min(kStrip, vis.h);
            const float ins_l = (tab.side == ALGUI_DOCK_RIGHT)  ? std::max(frame_ins, 2.f) : frame_ins;
            const float ins_r = (tab.side == ALGUI_DOCK_LEFT)   ? std::max(frame_ins, 2.f) : frame_ins;
            const float ins_t = (tab.side == ALGUI_DOCK_BOTTOM) ? std::max(frame_ins, 2.f) : 0.f;
            const float ins_b = (tab.side == ALGUI_DOCK_TOP)    ? std::max(frame_ins, 2.f) : frame_ins;
            size_content(d.flyout, {vis.x + ins_l, vis.y + strip + ins_t,
                                    std::max(0.f, vis.w - ins_l - ins_r),
                                    std::max(0.f, vis.h - strip - ins_t - ins_b)});
            break;
        }
    }
    if (d.drag.overlay) alg_widget_set_bounds(d.drag.overlay, &tree_r);
}

void insert(Node& n, Tab tab, int side) {
    if (side == ALGUI_DOCK_CENTER || (n.tabs.empty() && n.children.empty())) {
        n.tabs.push_back(tab);
        n.selected = tab.body;
        return;
    }
    Node old = std::move(n), added;
    added.tabs.push_back(tab);
    added.selected = tab.body;
    n = {};
    n.horizontal = side == ALGUI_DOCK_LEFT || side == ALGUI_DOCK_RIGHT;
    const bool before = side == ALGUI_DOCK_LEFT || side == ALGUI_DOCK_TOP;
    n.fraction = before ? 0.28f : 0.72f;
    n.children.reserve(2);
    n.children.push_back(before ? std::move(added) : std::move(old));
    n.children.push_back(before ? std::move(old) : std::move(added));
}

bool extract(Node& n, alg_widget body, Tab& extracted) {
    for (auto it = n.tabs.begin(); it != n.tabs.end(); ++it) {
        if (it->body != body) continue;
        extracted = *it;
        auto next = n.tabs.erase(it);
        if (n.selected == body)
            n.selected = n.tabs.empty() ? 0 : (next == n.tabs.end() ? n.tabs.back().body : next->body);
        return true;
    }
    for (size_t i = 0; i < n.children.size(); ++i) {
        if (!extract(n.children[i], body, extracted)) continue;
        if (n.children[i].tabs.empty() && n.children[i].children.empty()) {
            Node remaining = std::move(n.children[1 - i]);
            n = std::move(remaining);
        }
        return true;
    }
    return false;
}

bool valid_side(int side) { return side >= ALGUI_DOCK_CENTER && side <= ALGUI_DOCK_BOTTOM; }

alg_rect guide_rect(const alg_rect& box, int side, bool outer) {
    const float cx = box.x + box.w * 0.5f, cy = box.y + box.h * 0.5f;
    const float size = std::min({26.0f, box.w / 5, box.h / 5});
    const float gap = size * 1.14f;
    const float dx = outer ? std::max(0.0f, box.w * 0.5f - size) : gap;
    const float dy = outer ? std::max(0.0f, box.h * 0.5f - size) : gap;
    float x = cx, y = cy;
    if (side == ALGUI_DOCK_LEFT) x -= dx;
    if (side == ALGUI_DOCK_RIGHT) x += dx;
    if (side == ALGUI_DOCK_TOP) y -= dy;
    if (side == ALGUI_DOCK_BOTTOM) y += dy;
    return {std::round(x - size / 2), std::round(y - size / 2), size, size};
}

bool guide(Dock& d, int side, bool outer, alg_rect& rect) {
    if (!d.drag.overlay || !valid_side(side)) return false;
    if (toolbar_height(d.drag.body) > 0) return false;
    Node* n = outer ? &d.tree : group(d.tree, d.drag.local_target);
    if (!n && d.drag.foreign_host && d.tree.tabs.empty() && d.tree.children.empty()) n = &d.tree;
    if (!n || (outer && side == ALGUI_DOCK_CENTER)) return false;
    if (!outer && (grip_only(*n) || strip_height(*n) > 0)) return false;
    if (n->children.empty() && n->tabs.size() == 1 && n->selected == d.drag.body) return false;
    if (side == ALGUI_DOCK_CENTER && group(*n, d.drag.body)) return false;
    rect = guide_rect(n->rect, side, outer);
    return rect.w > 0 && rect.h > 0;
}

alg_rect toolbar_panel(const Node& n, bool satellite);

void update_toolbar_shifts(alg_widget host, Dock& d) {
    if (!d.drag.overlay || toolbar_height(d.drag.body) <= 0.f) {
        if (!d.toolbar_shifts.empty()) {
            d.toolbar_shifts.clear();
            arrange(host, d);
        }
        return;
    }
    std::vector<const Node*> cur_bars;
    collect_toolbar_leaves(d.tree, cur_bars);
    bool changed = false;
    for (const Node* cn : cur_bars) {
        alg_widget b = cn->selected;
        if (!b || b == d.drag.body) continue;
        float want_dx = 0.f;
        if (d.drag.proposal && !d.drag.toolbar_new_row) {
            if (Node* pn = group(*d.drag.proposal, b); pn && std::fabs(pn->rect.y - cn->rect.y) < 4.f) {
                const float raw_delta = pn->rect.x - cn->rect.x;
                if (std::fabs(raw_delta) > 1.f) {
                    want_dx = std::clamp(raw_delta * 0.32f, -22.f, 22.f);
                }
            }
        }
        ToolbarShiftAnim* entry = nullptr;
        for (auto& s : d.toolbar_shifts) {
            if (s.body == b) { entry = &s; break; }
        }
        if (!entry && std::fabs(want_dx) > 0.25f) {
            ToolbarShiftAnim fresh{};
            fresh.body = b;
            alg_spring_init(&fresh.dx, 0.f, 0.14f, 0.88f);
            d.toolbar_shifts.push_back(fresh);
            entry = &d.toolbar_shifts.back();
        }
        if (entry && std::fabs(entry->dx.target - want_dx) > 0.1f) {
            alg_spring_set_target(&entry->dx, want_dx);
            changed = true;
        }
    }
    if (changed) request_dock_anim(host, d);
}

// A proposed tree has already had the source removed and empty groups
// collapsed. Thus the preview accounts for recovered space at the old site.
void sync_liquid_preview(alg_widget host, Dock& d) {
    auto& liq = d.liquid;
    const bool is_tb_drag = toolbar_height(d.drag.body) > 0.f;
    if (is_tb_drag) update_toolbar_shifts(host, d);
    if (!d.drag.proposal) {
        if (liq.has_preview && liq.attract.target != 0.0f) {
            alg_spring_set_target(&liq.attract, 0.0f);
            request_dock_anim(host, d);
        }
        return;
    }
    const float card_r = dock_card_radius(host);
    layout(*d.drag.proposal, d.tree.rect, false, false, false, 0.f, false, card_r,
           nullptr, false, nullptr, toolbar_wrap_enabled(host));
    Node* n = group(*d.drag.proposal, d.drag.body);
    if (!n) {
        if (liq.has_preview && liq.attract.target != 0.0f) {
            alg_spring_set_target(&liq.attract, 0.0f);
            request_dock_anim(host, d);
        }
        return;
    }
    const bool toolbar = grip_only(*n) || is_tb_drag;
    const alg_rect tr = toolbar ? toolbar_panel(*n, false) : n->rect;
    liq.preview_is_toolbar = toolbar;
    liq.preview_new_row = toolbar && d.drag.toolbar_new_row;
    if (toolbar) {
        if (d.drag.toolbar_new_row) {
            liq.rail_x = d.drag.rail_w > 0.f ? d.drag.rail_x : tr.x;
            liq.rail_y = d.drag.rail_y;
            liq.rail_w = d.drag.rail_w > 0.f ? d.drag.rail_w : tr.w;
        } else {
            liq.seam_x = d.drag.seam_x;
            liq.seam_y = tr.y;
            liq.seam_h = tr.h;
        }
    }
    if (!liq.has_preview) {
        if (toolbar) {
            const float sw = std::max(8.0f, tr.w * 0.94f);
            const float sh = std::max(8.0f, tr.h * 0.94f);
            alg_spring_init(&liq.px, tr.x + (tr.w - sw) * 0.5f, 0.14f, 0.86f);
            alg_spring_init(&liq.py, tr.y + (tr.h - sh) * 0.5f, 0.14f, 0.86f);
            alg_spring_init(&liq.pw, sw, 0.14f, 0.86f);
            alg_spring_init(&liq.ph, sh, 0.14f, 0.86f);
            alg_spring_init(&liq.attract, 0.45f, 0.14f, 0.86f);
        } else {
            const float sx = liq.has_cursor ? dock_lerp(liq.cursor_x - tr.w * 0.14f, tr.x, 0.78f) : tr.x;
            const float sy = liq.has_cursor ? dock_lerp(liq.cursor_y - tr.h * 0.14f, tr.y, 0.78f) : tr.y;
            alg_spring_init(&liq.px, sx, 0.20f, 0.78f);
            alg_spring_init(&liq.py, sy, 0.20f, 0.78f);
            alg_spring_init(&liq.pw, std::max(8.0f, tr.w * 0.88f), 0.20f, 0.78f);
            alg_spring_init(&liq.ph, std::max(8.0f, tr.h * 0.88f), 0.20f, 0.78f);
            alg_spring_init(&liq.attract, 0.55f, 0.20f, 0.74f);
        }
        liq.has_preview = true;
    }
    alg_spring_set_target(&liq.px, tr.x);
    alg_spring_set_target(&liq.py, tr.y);
    alg_spring_set_target(&liq.pw, tr.w);
    alg_spring_set_target(&liq.ph, tr.h);
    alg_spring_set_target(&liq.attract, 1.0f);
    request_dock_anim(host, d);
}

void propose(alg_widget host, Dock& d, int side, bool outer) {
    auto& drag = d.drag;
    drag.side = side;
    drag.outer = outer;
    drag.proposal.reset();
    if (side < 0) {
        sync_liquid_preview(host, d);
        return;
    }
    Node candidate = d.tree;
    Tab moved;
    if (drag.foreign_host) {
        Dock* source = dock_of(drag.foreign_host);
        Node* source_group = source ? group(source->tree, drag.body) : nullptr;
        if (!source_group) {
            sync_liquid_preview(host, d);
            return;
        }
        for (const auto& tab : source_group->tabs)
            if (tab.body == drag.body) { moved = tab; break; }
        if (!moved.body) {
            sync_liquid_preview(host, d);
            return;
        }
    } else if (!extract(candidate, drag.body, moved)) {
        sync_liquid_preview(host, d);
        return;
    }
    Node* dest = outer ? &candidate : group(candidate, drag.local_target);
    if (toolbar_height(drag.body) > 0 && drag.local_target && side == ALGUI_DOCK_TOP) {
        // Insert above the row containing the anchor, or directly after it.
        Node* section = &candidate;
        while (section->children.size() == 2 && !section->horizontal &&
               strip_height(section->children.front()) > 0) {
            if (group(section->children.front(), drag.local_target)) {
                if (outer) section = &section->children.back();
                break;
            }
            section = &section->children.back();
        }
        dest = section;
    }
    if (candidate.tabs.empty() && candidate.children.empty()) dest = &candidate;
    if (!dest) {
        sync_liquid_preview(host, d);
        return;
    }
    insert(*dest, moved, side);
    const float card_r = dock_card_radius(host);
    layout(candidate, d.tree.rect, false, false, false, 0.f, false, card_r,
           nullptr, false, nullptr, toolbar_wrap_enabled(host));
    drag.proposal = std::move(candidate);
    sync_liquid_preview(host, d);
}

void track(alg_widget host, Dock& d, float x, float y) {
    auto& drag = d.drag;
    d.liquid.cursor_x = x;
    d.liquid.cursor_y = y;
    d.liquid.has_cursor = true;
    if (const float height = toolbar_height(drag.body); height > 0) {
        alg_rect target = d.tree.rect;
        const float h_gap = toolbar_h_gap(dock_card_radius(host));
        const Node* section = &d.tree;
        drag.local_target = 0;
        drag.toolbar_new_row = false;
        int row_idx = 0;
        while (section->children.size() == 2 && !section->horizontal &&
               strip_height(section->children.front()) > 0) {
            const auto& row = section->children.front();
            const auto& rest = section->children.back();
            const bool has_next_row =
                (rest.children.size() == 2 && !rest.horizontal && strip_height(rest.children.front()) > 0) ||
                strip_height(rest) > 0;
            const float top_pad = (row_idx == 0) ? 4.f : 0.f;
            const float bot_pad = has_next_row ? 2.f : 4.f;
            if (x >= target.x && x < target.x + target.w &&
                y >= row.rect.y - top_pad && y < row.rect.y + row.rect.h + bot_pad) {
                const float edge = std::min(6.f, row.rect.h * 0.24f);
                const bool above = y < row.rect.y + edge;
                const bool below = y >= row.rect.y + row.rect.h - edge;
                const bool inside = !above && !below;
                const Node* slot = &row;
                while (!slot->children.empty())
                    slot = &slot->children[x < slot->children.back().rect.x ? 0 : 1];
                if (slot->selected == drag.body) {
                    if (!inside && !row.children.empty()) {
                        if (alg_widget other = first_other_toolbar_in_row(row, drag.body)) {
                            drag.local_target = other;
                            drag.toolbar_new_row = true;
                            drag.rail_x = target.x + 2.f;
                            drag.rail_w = std::max(0.f, target.w - 4.f);
                            drag.rail_y = below ? (row.rect.y + row.rect.h + 1.f) : std::max(target.y + 2.f, row.rect.y);
                            propose(host, d, ALGUI_DOCK_TOP, below);
                            return;
                        }
                    }
                    propose(host, d, -1, false);
                    return;
                }
                drag.local_target = slot->selected;
                if (inside) {
                    const alg_rect sp = toolbar_panel(*slot, false);
                    const bool left_side = x < slot->rect.x + toolbar_width(*slot, h_gap) * 0.5f;
                    drag.toolbar_new_row = false;
                    drag.seam_x = left_side ? std::max(target.x + 2.f, sp.x - h_gap * 0.5f)
                                            : std::min(target.x + target.w - 2.f, sp.x + sp.w + h_gap * 0.5f);
                    drag.seam_y = sp.y;
                    drag.seam_h = sp.h;
                    propose(host, d, left_side ? ALGUI_DOCK_LEFT : ALGUI_DOCK_RIGHT, false);
                } else {
                    drag.toolbar_new_row = true;
                    drag.rail_x = target.x + 2.f;
                    drag.rail_w = std::max(0.f, target.w - 4.f);
                    drag.rail_y = below ? (row.rect.y + row.rect.h + 1.f) : std::max(target.y + 2.f, row.rect.y);
                    propose(host, d, ALGUI_DOCK_TOP, below);
                }
                return;
            }
            section = &section->children.back();
            ++row_idx;
        }
        target.h = std::min(target.h, height + 6.f);
        drag.toolbar_new_row = true;
        drag.rail_x = target.x + 2.f;
        drag.rail_w = std::max(0.f, target.w - 4.f);
        drag.rail_y = target.y + 2.f;
        propose(host, d, contains(target, x, y) ? ALGUI_DOCK_TOP : -1, true);
        return;
    }
    alg_widget previous = drag.local_target;
    drag.local_target = 0;
    if (Node* hovered = at(d.tree, x, y)) {
        for (const auto& tab : hovered->tabs) {
            if (tab.body != drag.body) { drag.local_target = tab.body; break; }
        }
    }
    // Keep edge targets usable even when they overlay a small local group.
    for (bool outer : {true, false}) {
        for (int side = ALGUI_DOCK_CENTER; side <= ALGUI_DOCK_BOTTOM; ++side) {
            alg_rect r{};
            if (!guide(d, side, outer, r) || !contains(r, x, y)) continue;
            if (side != drag.side || outer != drag.outer || (!outer && previous != drag.local_target))
                propose(host, d, side, outer);
            return;
        }
    }
    propose(host, d, -1, false);
}

alg_color caption_background(alg_widget host, bool hot) {
    return alg_widget_style_color(host, hot ? ALGUI_STYLE_DOCK_TAB_HOVER : ALGUI_STYLE_DOCK_TAB_SELECTED,
        hot ? alg_color{196,216,239,255} : alg_color{224,234,246,255}, ALG_STYLE_ANY_STATE);
}

alg_color caption_ink(alg_widget host, bool active = false) {
    const alg_color base = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_TEXT, {42,52,65,255}, ALG_STYLE_ANY_STATE);
    if (!active) return base;
    return alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_ACTIVE_TEXT, base, ALG_STYLE_ANY_STATE);
}

alg_color close_button_bg(alg_widget host, bool hot) {
    if (hot) {
        const alg_color close_hot = alg_widget_style_color(host, ALGUI_STYLE_DOCK_CLOSE_HOVER, {0,0,0,0}, ALG_STYLE_ANY_STATE);
        if (close_hot.a) return close_hot;
    }
    return caption_background(host, hot);
}

alg_color close_button_ink(alg_widget host, bool hot) {
    if (hot) {
        const alg_color close_hot = alg_widget_style_color(host, ALGUI_STYLE_DOCK_CLOSE_HOVER, {0,0,0,0}, ALG_STYLE_ANY_STATE);
        if (close_hot.a) return {255,255,255,255};
    }
    return caption_ink(host, false);
}

alg_rect floating_close_rect(alg_widget host, const Dock& d);

void track_caption(alg_widget host, Dock& d, float x, float y) {
    const bool over_flyout = d.flyout && contains(d.flyout_rect, x, y);
    Node* node = over_flyout ? nullptr : at(d.tree, x, y);
    alg_widget body =  0;
    alg_widget tab_hot =  0;
    bool pin = false;
    if (d.home) {
        if (contains(floating_close_rect(host, d), x, y)) body = d.tree.selected;
    } else if (over_flyout || (node && has_tools(*node))) {
        const auto r = over_flyout ? d.flyout_rect : node->rect;
        pin = contains(caption_button(r, true), x, y);
        if (pin || contains(caption_button(r, false), x, y)) body = over_flyout ? d.flyout : node->selected;
    }
    if (!over_flyout && node && use_bottom_tabs(host, *node, d.home != 0)) {
        const auto rects = bottom_tab_rects(host, *node, d.home != 0);
        for (size_t i = 0; i < rects.size() && i < node->tabs.size(); ++i) {
            if (contains(rects[i], x, y)) { tab_hot = node->tabs[i].body; break; }
        }
    }
    Node* hot_sp = (!over_flyout && node && !node->children.empty() && !fixed_divider(*node)) ? node : nullptr;
    if (body != d.hot_caption || pin != d.hot_pin || tab_hot != d.hot_tab || hot_sp != d.hot_splitter) {
        d.hot_caption = body;
        d.hot_pin = pin;
        d.hot_tab = tab_hot;
        d.hot_splitter = hot_sp;
        sync_pin_hover(host, d, body, pin);
        alg_widget_invalidate(host);
    }
}

bool widget_is_descendant(alg_widget w, alg_widget ancestor) {
    while (w != 0) {
        if (w == ancestor) return true;
        w = alg_widget_parent(w);
    }
    return false;
}

/// 停靠面板子树焦点判定：
/// 若窗口已把焦点落在某个具体子控件上，只点亮该控件所属的停靠面板（消除多面板同时亮紫边）；
/// 若窗口激活时尚无具体子控件持焦（focused == nullptr / root / host），卡片模式严格不亮，旧模式沿用窗口激活语义。
bool dock_node_active(alg_widget host, const Node& n, bool strict_subtree = false) {
    alg_window win = alg_widget_window(host);
    if (win == 0 || !alg_window_is_active(win)) return false;
    alg_widget focused = alg_window_focused_widget(win);
    if (focused == 0 || focused == alg_window_root(win) || focused == host) return !strict_subtree;
    if (n.selected != 0 && widget_is_descendant(focused, n.selected)) return true;
    for (const auto& tab : n.tabs) {
        if (tab.body != 0 && widget_is_descendant(focused, tab.body)) return true;
    }
    return false;
}

void draw_corner_card(alg_canvas* c, const alg_rect& box, float rad,
                      bool rtl, bool rtr, bool rbl, bool rbr,
                      alg_color fill, alg_color stroke, float sw = 1.f) {
    if (box.w <= 1.f || box.h <= 1.f) return;
    const float r = std::min(rad, std::min(box.w * 0.45f, box.h * 0.45f));
    const float mx = std::floor(box.x + box.w * 0.5f);
    const float my = std::floor(box.y + box.h * 0.5f);
    const float half = sw * 0.5f;
    const alg_rect sr{box.x + half, box.y + half,
                      std::max(0.f, box.w - sw), std::max(0.f, box.h - sw)};
    struct Quad { alg_rect clip; bool rounded; };
    const Quad quads[4] = {
        {{box.x, box.y, mx - box.x, my - box.y}, rtl},
        {{mx, box.y, box.x + box.w - mx, my - box.y}, rtr},
        {{box.x, my, mx - box.x, box.y + box.h - my}, rbl},
        {{mx, my, box.x + box.w - mx, box.y + box.h - my}, rbr},
    };
    for (const auto& q : quads) {
        if (q.clip.w <= 0.f || q.clip.h <= 0.f) continue;
        alg_canvas_push_clip_rect(c, &q.clip);
        if (fill.a) {
            if (q.rounded && r > 0.5f) alg_canvas_fill_round_rect(c, &box, r, fill);
            else                       alg_canvas_fill_rect(c, &box, fill);
        }
        if (stroke.a && sw > 0.f) {
            if (q.rounded && r > 0.5f) alg_canvas_stroke_round_rect(c, &sr, r, stroke, sw);
            else                       alg_canvas_stroke_rect(c, &sr, stroke, sw);
        }
        alg_canvas_pop_clip(c);
    }
}

/// 绘制图钉的旋转、位移和悬停效果。
void draw_animated_pin(alg_widget host, alg_canvas* c, float cx, float cy, bool pinned,
                       alg_widget body, bool hot, alg_color base_ink) {
    Dock* d = dock_of(host);
    const PinAnim* pa = (d && body) ? find_pin_anim(*d, body) : nullptr;
    const float raw_drop = pa ? pa->drop.value : (pinned ? 1.0f : 0.0f);
    const float p = dock_clamp(raw_drop, -0.15f, 1.18f);
    const float pc = dock_clamp(p, 0.0f, 1.0f);
    const float hov = pa ? dock_clamp(pa->hover.value, 0.0f, 1.0f) : (hot ? 1.0f : 0.0f);

    alg_color accent = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_ACCENT,
                                              {124, 110, 230, 255}, ALG_STYLE_ANY_STATE);
    if (accent.a == 0) accent = {124, 110, 230, 255};

    // 绘制图钉触底时的涟漪。
    if (pa && pa->ripple_active && pa->ripple > 0.005f && pa->ripple < 0.995f) {
        const float u = dock_clamp(pa->ripple, 0.0f, 1.0f);
        const float eased = 1.0f - (1.0f - u) * (1.0f - u);
        const float rx = dock_lerp(2.5f, 9.2f, eased);
        const float ry = dock_lerp(1.5f, 4.6f, eased);
        const alg_rect rip{cx - rx, cy + 3.8f - ry, rx * 2.0f, ry * 2.0f};
        alg_canvas_stroke_round_rect(c, &rip, ry, dock_with_alpha(accent, (1.0f - u) * 0.85f), 1.35f);
    }

    // 2) 钉入态针尖落点微影
    if (pc > 0.35f) {
        const float sh_a = (pc - 0.35f) / 0.65f * (1.0f - hov * 0.45f);
        const float sw = dock_lerp(5.2f, 3.6f, pc);
        const alg_rect pad{cx - sw * 0.5f, cy + 4.3f, sw, 1.8f};
        alg_canvas_fill_ellipse(c, &pad, alg_color{0, 0, 0, static_cast<uint8_t>(42.0f * sh_a + 0.5f)});
    }

    // 3) 旋转 + 垂直落下/抬起位移（静止时精确还原 draw_fluent_pin 的 0° / -90° 朝向）
    const float angle_deg = (1.0f - p) * (-90.0f) + hov * (pinned ? -11.0f : 10.0f);
    const float overshoot_press = p > 1.0f ? (p - 1.0f) * 3.8f : 0.0f;
    const float drop_lift = (1.0f - pc) * (pinned ? -2.8f : 0.0f) - hov * 1.15f + overshoot_press;
    const float impact_tint = (pa && pa->ripple_active) ? (1.0f - pa->ripple) * 0.65f : 0.0f;
    const alg_color ink = dock_blend(base_ink, accent, std::max(hov * 0.52f, impact_tint));

    alg_canvas_push_translation(c, 0.0f, drop_lift);
    alg_canvas_push_rotation(c, angle_deg, cx, cy);
    draw_fluent_pin(c, cx, cy, /*pinned=*/true, ink);
    alg_canvas_pop_rotation(c);
    alg_canvas_pop_translation(c);
}

void paint_caption_buttons(alg_widget host, alg_canvas* c, alg_rect rect, bool pinned,
                           alg_widget body = 0, alg_color rest_bg = {0, 0, 0, 0}, bool fill_bg = true) {
    float px = -1, py = -1;
    alg_window_pointer_pos(alg_widget_window(host), &px, &py);
    const alg_color base_bg = rest_bg.a ? rest_bg : caption_background(host, false);
    for (bool pin : {true, false}) {
        const auto r = caption_button(rect, pin);
        const bool hot = contains(r, px, py);
        // 先填充标题栏背景，悬停时再绘制内缩的圆角矩形。
        if (fill_bg) alg_canvas_fill_rect(c, &r, base_bg);
        if (hot && r.w > 6.f && r.h > 8.f) {
            const float right_pad = (!fill_bg && !pin) ? 3.f : 2.f;
            const alg_rect pill{r.x + 2.f, r.y + 4.f, std::max(0.f, r.w - 2.f - right_pad), r.h - 8.f};
            alg_canvas_fill_round_rect(c, &pill, 4.f,
                                       pin ? caption_background(host, true) : close_button_bg(host, true));
        }
        if (!pin) {
            draw_fluent_cross(c, r.x + r.w * 0.5f, r.y + r.h * 0.5f, 3.8f, 1.15f,
                              close_button_ink(host, hot));
            continue;
        }
        const alg_color ink = caption_ink(host, hot);
        const float cx = std::floor(r.x + r.w / 2.f) + 0.5f, cy = std::floor(r.y + r.h / 2.f) + 0.5f;
        alg_canvas_push_clip_rect(c, &r);
        draw_animated_pin(host, c, cx, cy, pinned, body, hot, ink);
        alg_canvas_pop_clip(c);
    }
}

alg_rect toolbar_panel(const Node& n, bool satellite) {
    auto panel = toolbar_grip(n, satellite);
    const float available = std::max(0.f, n.rect.x + n.rect.w - panel.x);
    panel.w = std::clamp(alg_widget_style_number(n.selected, ALGUI_STYLE_DOCK_TOOLBAR_WIDTH,
        available, ALG_STYLE_ANY_STATE), 0.f, available);
    return panel;
}

void paint_tabs(alg_widget host, alg_canvas* c, const Node& n, bool satellite) {
    if (!n.children.empty()) {
        const Dock* d = dock_of(host);
        const bool dragging_sp = d && d->drag.splitter == &n;
        const bool hot_sp = !dragging_sp && d && d->hot_splitter == &n;
        alg_color separator = alg_widget_style_color(host, ALGUI_STYLE_SPLITTER_HANDLE_COLOR, {199,207,217,255}, ALG_STYLE_ANY_STATE);
        if (fixed_divider(n)) {
            const auto& strip = strip_height(n.children.front()) > 0 ? n.children.front() : n.children.back();
            const Node* first = &strip;
            while (!first->children.empty()) first = &first->children.front();
            separator = alg_widget_style_color(first->selected, "dock-strip-background", separator, ALG_STYLE_ANY_STATE);
        } else if (dragging_sp) {
            const alg_color acc = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_ACCENT, {126,102,208,255}, ALG_STYLE_ANY_STATE);
            if (acc.a) separator = acc;
        } else if (hot_sp) {
            const alg_color hov = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_HOVER, separator, ALG_STYLE_ANY_STATE);
            if (hov.a) separator = hov;
        }
        auto line = n.divider;
        if (!fixed_divider(n)) {
            float& start = n.horizontal ? line.x : line.y;
            float& extent = n.horizontal ? line.w : line.h;
            float width = std::clamp(alg_widget_style_number(host, "dock-divider-line-width",
                extent, ALG_STYLE_ANY_STATE), 0.f, extent);
            if ((dragging_sp || hot_sp) && width < 2.f && extent >= 2.f) width = 2.f;
            start += std::floor((extent - width) / 2);
            extent = width;
        }
        alg_canvas_fill_rect(c, &line, separator);
        for (const Node& child : n.children) paint_tabs(host, c, child, satellite);
        return;
    }
    if (satellite ? strip_height(n) > 0 : grip_only(n)) {
        const Dock* d_cur = dock_of(host);
        const bool compact_fl = satellite && compact_toolbar_float(host);
        const auto bg = alg_widget_style_color(n.selected, ALGUI_STYLE_BAR_BG, {246,247,249,255}, ALG_STYLE_ANY_STATE);
        const auto strip_bg = alg_widget_style_color(n.selected, "dock-strip-background", bg, ALG_STYLE_ANY_STATE);
        const auto border = alg_widget_style_color(n.selected, "dock-strip-border", {0,0,0,0}, ALG_STYLE_ANY_STATE);
        const alg_color accent_c = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_ACCENT,
                                                          {124, 110, 230, 255}, ALG_STYLE_ANY_STATE);
        const alg_color base_acc = accent_c.a ? accent_c : alg_color{124, 110, 230, 255};

        if (compact_fl) {
            // 精巧单行浮动工具条胶囊（~32px 高，零双层标题栏、零方角割裂）
            alg_canvas_fill_rect(c, &n.rect, strip_bg);
            const alg_rect card{n.rect.x + 0.5f, n.rect.y + 0.5f,
                                std::max(0.f, n.rect.w - 1.f), std::max(0.f, n.rect.h - 1.f)};
            alg_canvas_fill_round_rect(c, &card, 5.5f, bg);
            const bool dark_bar = algui::extras::is_dark_surface(bg);
            if (card.w > 14.f && card.h > 4.f) {
                const alg_rect top_hi{card.x + 5.f, card.y + 0.5f, card.w - 10.f, 1.f};
                alg_canvas_fill_rect(c, &top_hi,
                                     alg_color{255, 255, 255, static_cast<uint8_t>(dark_bar ? 20u : 150u)});
            }
            const auto grip = toolbar_grip(n, true, true);
            if (grip.w >= 6.f && grip.h >= 12.f) {
                float px = -1.f, py = -1.f;
                alg_window_pointer_pos(alg_widget_window(host), &px, &py);
                const bool hot = contains(grip, px, py) || (d_cur && d_cur->drag.body == n.selected);
                const auto ink = alg_widget_style_color(n.selected, "dock-grip-color",
                    hot ? base_acc : alg_color{96, 102, 114, 255},
                    hot ? ALG_STATE_HOVER : ALG_STATE_NORMAL);
                // 2×3 精巧垂直微点阵抓手
                const float gx0 = std::floor(grip.x + grip.w * 0.5f) - 3.f;
                const float gy0 = std::floor(grip.y + (grip.h - 10.f) * 0.5f);
                for (int r = 0; r < 3; ++r) {
                    for (int col = 0; col < 2; ++col) {
                        const alg_rect dot{gx0 + static_cast<float>(col) * 4.f,
                                           gy0 + static_cast<float>(r) * 4.f, 2.f, 2.f};
                        alg_canvas_fill_round_rect(c, &dot, 1.f, ink);
                    }
                }
            }
            return;
        }

        const float dx = (!satellite && d_cur) ? toolbar_shift_dx(d_cur, n.selected) : 0.f;
        const bool ghost_source = (!satellite && d_cur && d_cur->drag.overlay &&
                                   !d_cur->drag.foreign_host && d_cur->drag.body == n.selected);
        alg_canvas_fill_rect(c, &n.rect, strip_bg);
        auto panel = toolbar_panel(n, satellite);
        auto grip = toolbar_grip(n, satellite, false);
        panel.x += dx;
        grip.x += dx;

        if (ghost_source) {
            // 带内水平重排期间：原槽位淡化为 ~35% 低调凹槽，工作区零跳动
            const alg_color ghost_bg = dock_blend(strip_bg, bg, 0.35f);
            alg_canvas_fill_round_rect(c, &panel, 5.f, ghost_bg);
            if (panel.w > 2.f && panel.h > 2.f) {
                const alg_rect sr{panel.x + 0.5f, panel.y + 0.5f, panel.w - 1.f, panel.h - 1.f};
                alg_canvas_stroke_round_rect(c, &sr, 4.5f, dock_with_alpha(base_acc, 0.38f), 1.f);
            }
            return;
        }

        alg_canvas_fill_round_rect(c, &panel, 5.f, bg);
        if (border.a && panel.w > 1.f && panel.h > 1.f) {
            const alg_rect sr{panel.x + 0.5f, panel.y + 0.5f, panel.w - 1.f, panel.h - 1.f};
            alg_canvas_stroke_round_rect(c, &sr, 4.5f, border, 1.f);
        }
        if (grip.w >= 4.f && grip.h >= 12.f) {
            float x = -1.f, y = -1.f;
            alg_window_pointer_pos(alg_widget_window(host), &x, &y);
            const bool hot = contains(grip, x, y);
            const auto ink = alg_widget_style_color(n.selected, "dock-grip-color",
                hot ? alg_color{133,171,218,255} : alg_color{87,98,113,255},
                hot ? ALG_STATE_HOVER : ALG_STATE_NORMAL);
            // 四点拖动手柄。
            const float gx = std::floor(grip.x + grip.w * 0.5f) - 1.f;
            const float gy0 = std::floor(grip.y + (grip.h - 14.f) * 0.5f);
            for (int k = 0; k < 4; ++k) {
                const alg_rect dot{gx, gy0 + static_cast<float>(k) * 4.f, 2.f, 2.f};
                alg_canvas_fill_round_rect(c, &dot, 1.f, ink);
            }
        }
        if (!satellite) {
            // 工具条吸附后高亮边缘约 220ms。
            if (d_cur && d_cur->liquid.settle_body == n.selected && d_cur->liquid.settle_t > 0.01f &&
                panel.w > 2.f && panel.h > 2.f) {
                const float st = dock_clamp(d_cur->liquid.settle_t, 0.0f, 1.0f);
                const float pulse = st * st;
                alg_canvas_fill_round_rect(c, &panel, 5.f, dock_with_alpha(base_acc, 0.16f * pulse));
                const alg_rect sr{panel.x + 0.75f, panel.y + 0.75f,
                                  std::max(0.f, panel.w - 1.5f), std::max(0.f, panel.h - 1.5f)};
                alg_canvas_stroke_round_rect(c, &sr, 4.25f, dock_with_alpha(base_acc, 0.88f * pulse), 1.5f);
            }
            return;
        }
    } else if (toolbar_height(n.selected) > 0) {
        const auto panel = alg_widget_get_bounds(n.selected);
        alg_canvas_fill_round_rect(c, &panel, 5,
            alg_widget_style_color(n.selected, ALGUI_STYLE_BAR_BG, {246,247,249,255}, ALG_STYLE_ANY_STATE));
    }
    if (no_header(n, satellite)) return;
    const float card_r = satellite ? 0.f : dock_card_radius(host);
    const bool pane_active = dock_node_active(host, n, card_r > 0.f);
    const alg_color accent_c = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_ACCENT, {0,0,0,0}, ALG_STYLE_ANY_STATE);
    const alg_color border_c = alg_widget_style_color(host, ALGUI_STYLE_DOCK_BORDER, {0,0,0,0}, ALG_STYLE_ANY_STATE);
    const alg_color active_border_c = dock_border_color(host, true);
    const alg_color bar_c = pane_active ? accent_c : border_c;
    const alg_color cap_bg = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_SELECTED,
        {224,234,246,255}, ALG_STYLE_ANY_STATE);
    const bool bottom = use_bottom_tabs(host, n, satellite);

    if (card_r > 0.f && !satellite) {
        // 底部页签与文档页签使用相同轮廓。
        const alg_color track_bg = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_BG,
            {238,240,243,255}, ALG_STYLE_ANY_STATE);
        const alg_color hover_bg = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_HOVER,
            {226,232,240,255}, ALG_STYLE_ANY_STATE);
        alg_color card_bg = alg_widget_style_color(host, "dock-card-bg", cap_bg, ALG_STYLE_ANY_STATE);
        if (n.selected) {
            const alg_color pane_bg = alg_widget_style_color(n.selected, "dock-card-bg", {0,0,0,0}, ALG_STYLE_ANY_STATE);
            if (pane_bg.a) card_bg = pane_bg;
        }
        const alg_color frame_c = (pane_active && active_border_c.a) ? active_border_c : border_c;

        alg_canvas_fill_rect(c, &n.rect, track_bg);

        const float nx = std::round(n.rect.x);
        const float ny = std::round(n.rect.y);
        const float nx2 = std::round(n.rect.x + n.rect.w);
        const float ny2 = std::round(n.rect.y + n.rect.h);
        const alg_rect strip = bottom ? bottom_strip_rect(host, n, false) : alg_rect{nx, ny2, nx2 - nx, 0.f};
        const float seam_y = bottom ? std::round(strip.y) : ny2;
        const alg_rect card_box{nx, ny, std::max(0.f, nx2 - nx), std::max(0.f, seam_y - ny)};
        const float eff_r = std::min(card_r, std::min(card_box.w * 0.45f, card_box.h * 0.45f));
        const float fillet = std::min(eff_r, 3.0f);

        std::vector<alg_rect> b_rects;
        int sel_idx = -1;
        bool do_l = false, do_r = false;
        bool round_bl = true, round_br = true;
        if (bottom && strip.w > 0.f && strip.h > 0.f) {
            b_rects = bottom_tab_rects(host, n, false);
            for (size_t i = 0; i < n.tabs.size() && i < b_rects.size(); ++i) {
                if (n.tabs[i].body == n.selected) { sel_idx = static_cast<int>(i); break; }
            }
            if (sel_idx >= 0) {
                const alg_rect& sr = b_rects[static_cast<size_t>(sel_idx)];
                const float rx = std::round(sr.x);
                const float rx2 = std::round(sr.x + sr.w);
                do_l = (rx - card_box.x) > fillet + 0.5f;
                do_r = (card_box.x + card_box.w - rx2) > fillet + 0.5f;
                round_bl = (rx - card_box.x) >= eff_r + fillet + 1.0f;
                round_br = (card_box.x + card_box.w - rx2) >= eff_r + fillet + 1.0f;
            }
        }

        // 1) 工具卡片主体底色（左右 1px + 底部 4px 内缩由 card_bg 无缝垫底，避免子控件刺穿底圆角）
        draw_corner_card(c, card_box, eff_r, true, true, round_bl, round_br, card_bg, {0,0,0,0}, 0.f);

        // 2) 顶部圆角标题栏 + 标题文字 + 钉子/关闭按钮 + 标题栏底分隔线
        const float ch = std::min(caption_height(n, false), card_box.h);
        if (ch > 0.f && card_box.w > 0.f) {
            const alg_rect cap_clip{card_box.x, card_box.y, card_box.w, ch};
            alg_canvas_push_clip_rect(c, &cap_clip);
            const alg_rect cap_rr{card_box.x, card_box.y, card_box.w, ch + eff_r + 2.f};
            alg_canvas_fill_round_rect(c, &cap_rr, eff_r, cap_bg);
            if (bottom || n.tabs.size() == 1) {
                if (n.selected) {
                    alg_rect cap = caption_rect(n, false);
                    cap.x += 8.f;
                    cap.w = std::max(0.f, cap.w - 14.f);
                    alg_canvas_push_clip_rect(c, &cap);
                    alg_canvas_draw_text(c, host, alg_widget_get_text(n.selected), &cap,
                                         caption_ink(host, pane_active), ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
                    alg_canvas_pop_clip(c);
                }
            } else {
                for (size_t i = 0; i < n.tabs.size(); ++i) {
                    const auto& tab = n.tabs[i];
                    alg_rect r = tab_rect(host, n, i, false);
                    const bool selected = tab.body == n.selected;
                    if (!selected) alg_canvas_fill_rect(c, &r, track_bg);
                    alg_canvas_push_clip_rect(c, &r);
                    r.x += 8.f;
                    r.w = std::max(0.f, r.w - 16.f);
                    alg_canvas_draw_text(c, host, alg_widget_get_text(tab.body), &r,
                                         caption_ink(host, selected && pane_active), ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
                    alg_canvas_pop_clip(c);
                }
            }
            if (has_tools(n)) paint_caption_buttons(host, c, n.rect, true, n.selected, cap_bg, /*fill_bg=*/false);
            if (border_c.a && ch >= 2.f && card_box.w > 2.f) {
                const alg_rect sep{card_box.x + 1.f, card_box.y + ch - 1.f, card_box.w - 2.f, 1.f};
                alg_canvas_fill_rect(c, &sep, border_c);
            }
            alg_canvas_pop_clip(c);
        }

        // 3) 卡片 1px 连续圆角外框（焦点面板强调色，非焦点中性细灰边）
        if (frame_c.a) {
            draw_corner_card(c, card_box, eff_r, true, true, round_bl, round_br, {0,0,0,0}, frame_c, 1.f);
        }
        // 3b) 拖拽回吸落位后的 ~260ms 液态融合边线微光脉冲
        if (const Dock* d_settle = dock_of(host);
            d_settle && d_settle->liquid.settle_body && d_settle->liquid.settle_t > 0.01f &&
            n.selected == d_settle->liquid.settle_body) {
            const float st = dock_clamp(d_settle->liquid.settle_t, 0.0f, 1.0f);
            const float pulse = st * st;
            const alg_color base_acc = accent_c.a ? accent_c : alg_color{124, 110, 230, 255};
            const alg_color bright = dock_blend(base_acc, {255, 255, 255, 255}, 0.32f);
            draw_corner_card(c, card_box, eff_r, true, true, round_bl, round_br,
                             {0, 0, 0, 0}, dock_with_alpha(base_acc, 0.42f * pulse), 2.8f);
            draw_corner_card(c, card_box, eff_r, true, true, round_bl, round_br,
                             {0, 0, 0, 0}, dock_with_alpha(bright, 0.90f * pulse), 1.4f);
        }

        // 最后绘制选中的页签以覆盖接缝。
        if (bottom && strip.w > 0.f && strip.h > 0.f && !b_rects.empty()) {
            const Dock* d = dock_of(host);
            alg_widget hot_t = d ? d->hot_tab : 0;
            for (size_t i = 0; i < n.tabs.size() && i < b_rects.size(); ++i) {
                if (static_cast<int>(i) == sel_idx) continue;
                const auto& tab = n.tabs[i];
                alg_rect r = b_rects[i];
                if (tab.body == hot_t && r.w > 4.f && r.h > 4.f) {
                    const alg_rect hr{r.x + 2.f, r.y + 3.f, r.w - 4.f, r.h - 5.f};
                    alg_canvas_fill_round_rect(c, &hr, 4.f, hover_bg);
                }
                alg_canvas_push_clip_rect(c, &r);
                r.x += 9.f;
                r.w = std::max(0.f, r.w - 18.f);
                alg_canvas_draw_text(c, host, alg_widget_get_text(tab.body), &r,
                                     caption_ink(host, false), ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
                alg_canvas_pop_clip(c);
            }
            if (sel_idx >= 0) {
                const auto& tab = n.tabs[static_cast<size_t>(sel_idx)];
                alg_rect r = b_rects[static_cast<size_t>(sel_idx)];
                const float rx = std::round(r.x);
                const float rx2 = std::round(r.x + r.w);
                const float ry = seam_y;
                const float ry2 = std::round(r.y + r.h);
                const float tw = std::max(0.f, rx2 - rx);
                const float th = std::max(0.f, ry2 - ry);
                if (tw > 2.f && th > 2.f) {
                    const float fw = 1.0f;
                    const float half = 0.5f;
                    const float tab_rad = std::min(eff_r, std::min(tw * 0.45f, th * 0.45f));
                    const float extend = tab_rad + fw + 4.0f;
                    const alg_rect clip{rx - 1.0f, seam_y - fw, tw + 2.0f, th + fw + 1.0f};
                    const alg_rect ext{rx + half, ry - extend, std::max(0.f, tw - fw), th + extend - half};
                    const alg_rect bridge{rx + fw, seam_y - fw - 1.0f,
                                          std::max(0.f, tw - fw * 2.0f), fw + 2.0f};

                    alg_canvas_push_clip_rect(c, &clip);
                    if (card_bg.a) alg_canvas_fill_round_rect(c, &ext, tab_rad, card_bg);
                    if (frame_c.a) alg_canvas_stroke_round_rect(c, &ext, tab_rad, frame_c, fw);
                    alg_canvas_pop_clip(c);

                    if (card_bg.a && bridge.w > 0.f && bridge.h > 0.f) {
                        alg_canvas_fill_rect(c, &bridge, card_bg);
                    }
                    const float f_r = std::min(tab_rad, 3.0f);
                    if (f_r >= 1.5f && frame_c.a && card_bg.a && track_bg.a) {
                        auto draw_concave = [&](const alg_rect& quad, float cx, float cy) {
                            if (quad.w <= 0.f || quad.h <= 0.f) return;
                            const alg_rect circle{cx - f_r, cy - f_r, f_r * 2.f, f_r * 2.f};
                            alg_canvas_push_clip_rect(c, &quad);
                            alg_canvas_fill_rect(c, &quad, card_bg);
                            alg_canvas_fill_round_rect(c, &circle, f_r, track_bg);
                            alg_canvas_stroke_round_rect(c, &circle, f_r, frame_c, fw);
                            alg_canvas_pop_clip(c);
                        };
                        if (do_l) {
                            const float cx = (rx + half) - f_r;
                            const float cy = (seam_y - half) + f_r;
                            draw_concave(alg_rect{cx, seam_y - fw, f_r + half, f_r + half}, cx, cy);
                        }
                        if (do_r) {
                            const float cx = (rx2 - half) + f_r;
                            const float cy = (seam_y - half) + f_r;
                            draw_concave(alg_rect{rx2 - fw, seam_y - fw, f_r + half, f_r + half}, cx, cy);
                        }
                    }
                }
                alg_canvas_push_clip_rect(c, &r);
                r.x += 9.f;
                r.w = std::max(0.f, r.w - 18.f);
                alg_canvas_draw_text(c, host, alg_widget_get_text(tab.body), &r,
                                     caption_ink(host, true), ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
                alg_canvas_pop_clip(c);
            }
        }
        return;
    }
    if (bottom) {
        // 工具窗顶部显示标题和操作按钮，底部左对齐排列页签。
        alg_rect cap = caption_rect(n, satellite);
        alg_canvas_fill_rect(c, &cap, cap_bg);
        if (n.selected) {
            alg_canvas_push_clip_rect(c, &cap);
            cap.x += 8;
            cap.w = std::max(0.0f, cap.w - 16);
            alg_canvas_draw_text(c, host, alg_widget_get_text(n.selected), &cap,
                                 caption_ink(host, pane_active), ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
            alg_canvas_pop_clip(c);
        }
        const alg_rect strip = bottom_strip_rect(host, n, satellite);
        if (strip.w > 0.f && strip.h > 0.f) {
            const alg_color track_bg = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_BG,
                {238,240,243,255}, ALG_STYLE_ANY_STATE);
            const alg_color hover_bg = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_HOVER,
                {226,232,240,255}, ALG_STYLE_ANY_STATE);
            alg_canvas_fill_rect(c, &strip, track_bg);
            if (border_c.a) {
                const alg_rect top_ln{strip.x, strip.y, strip.w, 1.f};
                alg_canvas_fill_rect(c, &top_ln, border_c);
            }
            const Dock* d = dock_of(host);
            alg_widget hot_t = d ? d->hot_tab : 0;
            const auto rects = bottom_tab_rects(host, n, satellite);
            for (size_t i = 0; i < n.tabs.size() && i < rects.size(); ++i) {
                const auto& tab = n.tabs[i];
                alg_rect r = rects[i];
                const bool selected = tab.body == n.selected;
                if (selected) {
                    const alg_rect pill{r.x + 1.f, r.y + 1.f, std::max(0.f, r.w - 2.f),
                                        std::max(0.f, r.h - 2.f)};
                    alg_canvas_fill_round_rect(c, &pill, 3.f, cap_bg);
                    if (!satellite && accent_c.a && bar_c.a && r.h >= 4.f) {
                        const alg_rect ubar{r.x + 2.f, r.y + r.h - 2.f, std::max(0.f, r.w - 4.f), 2.f};
                        alg_canvas_fill_rect(c, &ubar, bar_c);
                    }
                } else if (tab.body == hot_t && r.w > 4.f && r.h > 4.f) {
                    const alg_rect hr{r.x + 2.f, r.y + 3.f, r.w - 4.f, r.h - 5.f};
                    alg_canvas_fill_round_rect(c, &hr, 4.f, hover_bg);
                }
                alg_canvas_push_clip_rect(c, &r);
                r.x += 8;
                r.w = std::max(0.0f, r.w - 16);
                alg_canvas_draw_text(c, host, alg_widget_get_text(tab.body), &r,
                                     caption_ink(host, selected), ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
                alg_canvas_pop_clip(c);
            }
        }
    } else {
        for (size_t i = 0; i < n.tabs.size(); ++i) {
            const auto& tab = n.tabs[i];
            alg_rect r = tab_rect(host, n, i, satellite);
            const bool selected = tab.body == n.selected;
            const alg_color bg = alg_widget_style_color(host, selected ? ALGUI_STYLE_DOCK_TAB_SELECTED : ALGUI_STYLE_DOCK_TAB_BG,
                selected ? alg_color{224,234,246,255} : alg_color{238,240,243,255}, ALG_STYLE_ANY_STATE);
            alg_canvas_fill_rect(c, &r, bg);
            if (!satellite && selected && n.tabs.size() > 1 && accent_c.a && bar_c.a && r.h >= 4.f) {
                const alg_rect bar{r.x, r.y, r.w, 2.f};
                alg_canvas_fill_rect(c, &bar, bar_c);
            }
            alg_canvas_push_clip_rect(c, &r);
            r.x += 8;
            r.w = std::max(0.0f, r.w - 16);
            alg_canvas_draw_text(c, host, alg_widget_get_text(tab.body), &r, caption_ink(host, selected && pane_active), ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
            alg_canvas_pop_clip(c);
        }
    }
    if (!satellite && has_tools(n)) paint_caption_buttons(host, c, n.rect, true, n.selected, cap_bg);
    if (!satellite && (n.tabs.size() == 1 || bottom) && accent_c.a && bar_c.a && n.rect.h >= 4.f) {
        const alg_rect bar{n.rect.x, n.rect.y, n.rect.w, pane_active ? 2.f : 1.f};
        alg_canvas_fill_rect(c, &bar, bar_c);
    }
    if (border_c.a && n.rect.w > 0.f && n.rect.h > 0.f) {
        const float ch = std::min(caption_height(n, satellite), n.rect.h);
        if (ch >= 2.f) {
            const alg_rect sep{n.rect.x, n.rect.y + ch - 1.f, n.rect.w, 1.f};
            alg_canvas_fill_rect(c, &sep, border_c);
        }
    }
    if (!satellite) {
        if (const Dock* d_settle = dock_of(host);
            d_settle && d_settle->liquid.settle_body && d_settle->liquid.settle_t > 0.01f &&
            n.selected == d_settle->liquid.settle_body && n.rect.w > 2.f && n.rect.h > 2.f) {
            const float st = dock_clamp(d_settle->liquid.settle_t, 0.0f, 1.0f);
            const float pulse = st * st;
            const alg_color base_acc = accent_c.a ? accent_c : alg_color{124, 110, 230, 255};
            const alg_rect fr{n.rect.x + 1.f, n.rect.y + 1.f, n.rect.w - 2.f, n.rect.h - 2.f};
            alg_canvas_stroke_round_rect(c, &fr, 4.f, dock_with_alpha(base_acc, 0.85f * pulse), 2.0f);
        }
    }
}

void paint_edge_tabs(alg_widget host, alg_canvas* c, Dock& d) {
    const alg_color accent_c = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_ACCENT,
                                                      {124, 110, 230, 255}, ALG_STYLE_ANY_STATE);
    for (const auto& t : d.edge_tabs) {
        const auto& r = t.badge;
        const bool active = (d.flyout == t.body || d.hover_badge == t.body);
        const auto bg = active ? caption_background(host, true) :
            alg_widget_style_color(host, "dock-tab-background", {233,237,242,255}, ALG_STYLE_ANY_STATE);
        alg_canvas_fill_rect(c, &r, bg);
        if (active && accent_c.a && r.w > 2.f && r.h > 2.f) {
            const alg_rect bar = (t.side == ALGUI_DOCK_LEFT)   ? alg_rect{r.x, r.y, 2.f, r.h}
                               : (t.side == ALGUI_DOCK_RIGHT)  ? alg_rect{r.x + r.w - 2.f, r.y, 2.f, r.h}
                               : (t.side == ALGUI_DOCK_TOP)    ? alg_rect{r.x, r.y, r.w, 2.f}
                                                               : alg_rect{r.x, r.y + r.h - 2.f, r.w, 2.f};
            alg_canvas_fill_rect(c, &bar, accent_c);
        }
        alg_canvas_push_clip_rect(c, &r);
        const alg_color ink = caption_ink(host, active);
        std::string_view title = alg_widget_get_text(t.body);
        if (t.side == ALGUI_DOCK_LEFT || t.side == ALGUI_DOCK_RIGHT) {
            size_t clusters = 0;
            for (size_t pos = 0; pos < title.size(); pos = cluster_next(title, pos)) ++clusters;
            const float start_y = r.y + std::max(5.f, std::floor((r.h - static_cast<float>(clusters) * 18.f) * 0.5f));
            alg_rect glyph{r.x, start_y, r.w, 18};
            for (size_t pos = 0; pos < title.size() && glyph.y < r.y+r.h; ) {
                const size_t next = cluster_next(title, pos);
                const std::string cluster(title.substr(pos, next-pos));
                alg_canvas_draw_text(c, host, cluster.c_str(), &glyph, ink, ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE);
                glyph.y += glyph.h;
                pos = next;
            }
        } else {
            alg_canvas_draw_text(c, host, title.data(), &r, ink, ALG_ALIGN_CENTER, ALG_VALIGN_MIDDLE);
        }
        alg_canvas_pop_clip(c);
    }
}

alg_rect floating_close_rect(alg_widget host, const Dock& d) {
    const alg_rect r = d.tree.rect;
    if (compact_toolbar_float(host) && strip_height(d.tree) > 0) {
        const float w = std::min(kCompactFloatCloseW, std::max(0.f, r.w - 2.f * kCompactFloatPadX));
        const float h = std::max(0.f, r.h - 2.f * kCompactFloatPadY);
        return {r.x + r.w - kCompactFloatPadX - w, r.y + kCompactFloatPadY, w, h};
    }
    const float width = std::min(strip_height(d.tree) > 0 ? 17.f : 28.f, r.w);
    return {r.x + r.w - width, r.y, width, std::min(caption_height(d.tree, true), r.h)};
}

int32_t ALG_CALL paint_guides(alg_widget self, int32_t event, const alg_widget_event_info* info, void*) {
    if (event == ALG_WE_INIT) {
        // 引导层只绘制预览轮廓和指示标，不裁剪底层原生窗口。
        alg_widget_set_style_number(self, "native-occlude-transparent", 1.0f, ALG_STYLE_ANY_STATE);
        return 1;
    }
    if (event != ALG_WE_PAINT) return 0;
    alg_widget host = alg_widget_parent(self);
    Dock* d = dock_of(host);
    if (!d || !d->drag.overlay) return 0;
    alg_canvas* c = info->canvas;
    const alg_color accent = alg_widget_style_color(host, ALGUI_STYLE_DOCK_GUIDE_COLOR, {47,103,174,255}, ALG_STYLE_ANY_STATE);
    const alg_color guide_bg = alg_widget_style_color(host, ALGUI_STYLE_DOCK_GUIDE_BG, {246,250,255,240}, ALG_STYLE_ANY_STATE);
    const alg_color preview_base = alg_widget_style_color(host, ALGUI_STYLE_DOCK_PREVIEW_COLOR, {51,126,210,62}, ALG_STYLE_ANY_STATE);
    const alg_color cyan_orb{56, 189, 248, 255};
    const alg_color violet_orb = accent.a ? accent : alg_color{139, 92, 246, 255};
    const alg_color bridge_orb = dock_blend(cyan_orb, violet_orb, 0.50f);
    const bool is_toolbar_drag = toolbar_height(d->drag.body) > 0.f;

    // 0. 带内重排时为原停靠槽铺设 ~65% 柔雾遮罩（连同原按钮淡化至 ~35% 视觉幽灵槽）
    if (is_toolbar_drag && !d->drag.foreign_host) {
        if (const Node* orig = group(d->tree, d->drag.body); orig && grip_only(*orig)) {
            const alg_rect op = toolbar_panel(*orig, false);
            if (op.w > 2.f && op.h > 2.f) {
                const alg_color bg = alg_widget_style_color(d->drag.body, ALGUI_STYLE_BAR_BG, {37, 37, 39, 255}, ALG_STYLE_ANY_STATE);
                const alg_color strip_bg = alg_widget_style_color(d->drag.body, "dock-strip-background", bg, ALG_STYLE_ANY_STATE);
                alg_canvas_fill_round_rect(c, &op, 5.f, dock_with_alpha(strip_bg, 0.65f));
                const alg_rect osr{op.x + 0.5f, op.y + 0.5f, op.w - 1.f, op.h - 1.f};
                alg_canvas_stroke_round_rect(c, &osr, 4.5f, dock_with_alpha(violet_orb, 0.36f), 1.f);
            }
        }
    }

    // 分别绘制工具条和面板的停靠预览。
    bool has_vis_preview = false;
    bool is_toolbar_preview = is_toolbar_drag || d->liquid.preview_is_toolbar;
    alg_rect vis_preview{};
    float att = dock_clamp(d->liquid.attract.value, 0.0f, 1.0f);
    if (d->drag.proposal) {
        layout(*d->drag.proposal, d->tree.rect, false, false, false, 0.f, false, dock_card_radius(host),
               nullptr, false, nullptr, toolbar_wrap_enabled(host));
        if (Node* n = group(*d->drag.proposal, d->drag.body)) {
            is_toolbar_preview = grip_only(*n) || is_toolbar_drag;
            const alg_rect target_r = is_toolbar_preview ? toolbar_panel(*n, false) : n->rect;
            if (d->liquid.has_preview) {
                vis_preview = {
                    d->liquid.px.value, d->liquid.py.value,
                    std::max(4.0f, d->liquid.pw.value), std::max(4.0f, d->liquid.ph.value)
                };
            } else {
                vis_preview = target_r;
                att = 1.0f;
            }
            has_vis_preview = true;
        }
    } else if (d->liquid.has_preview && att > 0.03f) {
        is_toolbar_preview = d->liquid.preview_is_toolbar || is_toolbar_drag;
        vis_preview = {
            d->liquid.px.value, d->liquid.py.value,
            std::max(4.0f, d->liquid.pw.value), std::max(4.0f, d->liquid.ph.value)
        };
        has_vis_preview = true;
    }

    if (has_vis_preview && att > 0.02f && vis_preview.w > 2.0f && vis_preview.h > 2.0f) {
        if (is_toolbar_preview) {
            if (d->liquid.preview_new_row) {
                // 新行插入：3px 发光强调色横向磁吸轨道 + 轻柔半透明槽带预览
                const float rx = d->liquid.rail_w > 4.f ? d->liquid.rail_x : vis_preview.x;
                const float rw = d->liquid.rail_w > 4.f ? d->liquid.rail_w : vis_preview.w;
                const float ry = d->liquid.rail_y;
                const alg_rect ribbon{vis_preview.x, vis_preview.y, vis_preview.w, std::min(vis_preview.h, 24.f)};
                alg_canvas_fill_round_rect(c, &ribbon, 5.f, dock_with_alpha(violet_orb, 0.12f * att));
                const alg_rect rail{rx, ry - 1.5f, rw, 3.0f};
                alg_canvas_draw_round_rect_shadow(
                    c, &rail, 1.5f, 0.0f, 0.0f, 7.0f, 0.5f,
                    dock_with_alpha(violet_orb, 0.42f * att));
                alg_canvas_fill_round_rect(c, &rail, 1.5f, dock_with_alpha(violet_orb, 0.94f * att));
                const alg_rect cap_l{rx - 1.0f, ry - 3.0f, 6.0f, 6.0f};
                const alg_rect cap_r{rx + rw - 5.0f, ry - 3.0f, 6.0f, 6.0f};
                alg_canvas_fill_round_rect(c, &cap_l, 3.0f, dock_with_alpha(violet_orb, 0.96f * att));
                alg_canvas_fill_round_rect(c, &cap_r, 3.0f, dock_with_alpha(violet_orb, 0.96f * att));
            } else {
                // 同行重排插入：26px 纤细半透明磁吸胶囊槽 + 接缝处 2.5px 竖向带端帽插入标
                const float r = 5.0f;
                alg_canvas_draw_round_rect_shadow(
                    c, &vis_preview, r, 0.0f, 0.0f, 6.0f, 0.5f,
                    dock_with_alpha(violet_orb, 0.24f * att));
                alg_canvas_fill_round_rect(c, &vis_preview, r, dock_with_alpha(violet_orb, 0.16f * att));
                const alg_rect sr{vis_preview.x + 0.75f, vis_preview.y + 0.75f,
                                  std::max(0.0f, vis_preview.w - 1.5f),
                                  std::max(0.0f, vis_preview.h - 1.5f)};
                alg_canvas_stroke_round_rect(c, &sr, 4.25f,
                                             dock_with_alpha(violet_orb, 0.88f * att), 1.5f);
                if (d->liquid.seam_h > 8.f) {
                    const float sx = d->liquid.seam_x;
                    const float sy = d->liquid.seam_y + 2.f;
                    const float sh = std::max(4.f, d->liquid.seam_h - 4.f);
                    const alg_rect bar{sx - 1.25f, sy, 2.5f, sh};
                    alg_canvas_draw_round_rect_shadow(
                        c, &bar, 1.25f, 0.0f, 0.0f, 5.0f, 0.5f,
                        dock_with_alpha(violet_orb, 0.45f * att));
                    alg_canvas_fill_round_rect(c, &bar, 1.25f, dock_with_alpha(violet_orb, 0.96f * att));
                    const alg_rect top_cap{sx - 3.0f, sy - 1.0f, 6.0f, 2.5f};
                    const alg_rect bot_cap{sx - 3.0f, sy + sh - 1.5f, 6.0f, 2.5f};
                    alg_canvas_fill_round_rect(c, &top_cap, 1.25f, dock_with_alpha(violet_orb, 0.96f * att));
                    alg_canvas_fill_round_rect(c, &bot_cap, 1.25f, dock_with_alpha(violet_orb, 0.96f * att));
                }
            }
        } else {
            const float r = 7.0f;
            alg_canvas_draw_round_rect_shadow(
                c, &vis_preview, r, 0.0f, 0.0f, 10.0f, 1.0f,
                dock_with_alpha(violet_orb, 0.34f * att));
            const alg_color top_fill = dock_with_alpha(
                dock_blend(preview_base, cyan_orb, 0.16f), 0.92f * att);
            const alg_color bot_fill = dock_with_alpha(
                dock_blend(preview_base, violet_orb, 0.14f), 0.72f * att);
            alg_canvas_fill_round_rect_gradient(c, &vis_preview, r, top_fill, bot_fill, 0);
            const alg_rect sr{vis_preview.x + 1.0f, vis_preview.y + 1.0f,
                              std::max(0.0f, vis_preview.w - 2.0f),
                              std::max(0.0f, vis_preview.h - 2.0f)};
            alg_canvas_stroke_round_rect(c, &sr, std::max(0.0f, r - 1.0f),
                                         dock_with_alpha(violet_orb, 0.94f * att), 2.0f);
            if (sr.w > 4.0f && sr.h > 4.0f) {
                const alg_rect hi{sr.x + 1.0f, sr.y + 1.0f, sr.w - 2.0f, sr.h - 2.0f};
                alg_canvas_stroke_round_rect(c, &hi, std::max(0.0f, r - 2.0f),
                                             alg_color{255, 255, 255, static_cast<uint8_t>(68.0f * att + 0.5f)},
                                             1.0f);
            }
        }
    }

    // 1b. 工具条带内重排时的跟随半透明悬浮幽灵胶囊（离带 >24px 前不拆窗、不引起工作区跳动）
    if (is_toolbar_drag && !d->drag.foreign_host && d->liquid.has_cursor) {
        const float th = std::max(24.f, toolbar_height(d->drag.body));
        const float raw_w = alg_widget_style_number(d->drag.body, ALGUI_STYLE_DOCK_TOOLBAR_WIDTH, 160.f, ALG_STYLE_ANY_STATE);
        const float gw = std::clamp(raw_w * 0.42f, 112.f, 210.f);
        const float gx = std::clamp(d->liquid.cursor_x - std::min(d->drag.grab_offset_x, gw * 0.35f),
                                    d->tree.rect.x + 2.f,
                                    std::max(d->tree.rect.x + 2.f, d->tree.rect.x + d->tree.rect.w - gw - 2.f));
        const float gy = std::clamp(d->liquid.cursor_y - th * 0.5f,
                                    d->tree.rect.y + 1.f,
                                    std::max(d->tree.rect.y + 1.f, d->tree.rect.y + d->tree.rect.h - th - 2.f));
        const alg_rect ghost{gx, gy, gw, th};
        const alg_color bar_bg = alg_widget_style_color(d->drag.body, ALGUI_STYLE_BAR_BG, {37, 37, 39, 255}, ALG_STYLE_ANY_STATE);
        const bool dark_bar = algui::extras::is_dark_surface(bar_bg);
        alg_canvas_draw_round_rect_shadow(
            c, &ghost, 6.0f, 0.0f, 4.0f, 10.0f, 0.5f,
            alg_color{0, 0, 0, static_cast<uint8_t>(dark_bar ? 120u : 58u)});
        alg_canvas_fill_round_rect(c, &ghost, 6.0f, dock_with_alpha(bar_bg, 0.90f));
        const alg_rect gsr{ghost.x + 0.5f, ghost.y + 0.5f, ghost.w - 1.0f, ghost.h - 1.0f};
        alg_canvas_stroke_round_rect(c, &gsr, 5.5f, dock_with_alpha(violet_orb, 0.85f), 1.25f);
        // 幽灵胶囊左侧 4 点抓手 + 工具条名称
        const float dot_x = std::floor(ghost.x + 8.f);
        const float dot_y0 = std::floor(ghost.y + (ghost.h - 10.f) * 0.5f);
        for (int k = 0; k < 3; ++k) {
            const alg_rect d1{dot_x, dot_y0 + static_cast<float>(k) * 4.f, 2.f, 2.f};
            const alg_rect d2{dot_x + 4.f, dot_y0 + static_cast<float>(k) * 4.f, 2.f, 2.f};
            alg_canvas_fill_round_rect(c, &d1, 1.f, dock_with_alpha(violet_orb, 0.92f));
            alg_canvas_fill_round_rect(c, &d2, 1.f, dock_with_alpha(violet_orb, 0.92f));
        }
        if (const char* title = alg_widget_get_text(d->drag.body); title && title[0]) {
            alg_rect tr{ghost.x + 20.f, ghost.y, std::max(0.f, ghost.w - 28.f), ghost.h};
            alg_canvas_push_clip_rect(c, &tr);
            alg_canvas_draw_text(c, host, title, &tr, caption_ink(host, true), ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
            alg_canvas_pop_clip(c);
        }
    }

    // 绘制停靠方向选择器背景。
    const float comp = dock_clamp(d->liquid.compass.value, 0.55f, 1.0f);
    if (!is_toolbar_drag) {
        alg_rect inner_union{};
        bool has_inner = false;
        for (int side = ALGUI_DOCK_CENTER; side <= ALGUI_DOCK_BOTTOM; ++side) {
            alg_rect r{};
            if (!guide(*d, side, false, r)) continue;
            if (!has_inner) {
                inner_union = r;
                has_inner = true;
            } else {
                const float x0 = std::min(inner_union.x, r.x);
                const float y0 = std::min(inner_union.y, r.y);
                const float x1 = std::max(inner_union.x + inner_union.w, r.x + r.w);
                const float y1 = std::max(inner_union.y + inner_union.h, r.y + r.h);
                inner_union = {x0, y0, x1 - x0, y1 - y0};
            }
        }
        if (has_inner && inner_union.w > 10.0f && inner_union.h > 10.0f) {
            const float pad = 7.0f;
            const alg_rect plate{inner_union.x - pad, inner_union.y - pad,
                                 inner_union.w + pad * 2.0f, inner_union.h + pad * 2.0f};
            const float pr = 12.0f;
            alg_canvas_draw_round_rect_shadow(
                c, &plate, pr, 0.0f, 4.0f, 12.0f, 0.0f,
                alg_color{0, 0, 0, static_cast<uint8_t>(68.0f * comp + 0.5f)});
            alg_canvas_push_clip_round_rect(c, &plate, pr);
            const alg_layer_filter_desc frost = make_dock_backdrop_filter(8.0f);
            alg_canvas_push_filter_layer(c, &plate, &frost);
            alg_canvas_pop_layer(c);
            alg_canvas_fill_round_rect(c, &plate, pr, dock_with_alpha(guide_bg, 0.68f * comp));
            alg_canvas_pop_clip(c);
            const alg_rect pr_s{plate.x + 0.5f, plate.y + 0.5f,
                                std::max(0.0f, plate.w - 1.0f), std::max(0.0f, plate.h - 1.0f)};
            alg_canvas_stroke_round_rect(c, &pr_s, pr, dock_with_alpha(violet_orb, 0.36f * comp), 1.0f);
        }
    }

    // 仅面板拖动时显示吸附动画，工具条使用较窄的边框。
    if (!is_toolbar_preview && has_vis_preview && att > 0.05f && d->liquid.has_cursor) {
        const float ax = d->liquid.cursor_x;
        const float ay = d->liquid.cursor_y;
        const float pcx = vis_preview.x + vis_preview.w * 0.5f;
        const float pcy = vis_preview.y + vis_preview.h * 0.5f;
        const float vx = pcx - ax;
        const float vy = pcy - ay;
        const float dist = std::hypot(vx, vy);

        float x1 = ax, y1 = ay, x2 = ax, y2 = ay;
        if (dist > 4.0f) {
            const float ux = vx / dist;
            const float uy = vy / dist;
            const float sep = std::clamp(dist * 0.42f, 24.0f, 44.0f) * (1.0f - 0.14f * att);
            x1 = ax;
            y1 = ay;
            x2 = ax + ux * sep;
            y2 = ay + uy * sep;

            // 若目标槽中心更远，补一道轻柔能量牵引丝直指槽位中心
            if (dist > sep + 18.0f) {
                const float end_d = std::min(dist * 0.72f, sep + 56.0f);
                const alg_path_cmd tether[2] = {
                    {ALG_PATH_MOVE_TO, x2, y2, 0.0f, 0.0f, 0.0f, 0.0f},
                    {ALG_PATH_LINE_TO, ax + ux * end_d, ay + uy * end_d, 0.0f, 0.0f, 0.0f, 0.0f},
                };
                alg_path_stroke_desc sd{};
                sd.struct_size = sizeof(sd);
                sd.width = 2.0f;
                sd.cap = ALG_CAP_ROUND;
                sd.glow_sigma = 3.2f;
                alg_canvas_stroke_path(c, tether, 2, dock_with_alpha(bridge_orb, 0.48f * att), &sd);
            }
        } else {
            x1 = ax - 15.0f * att;
            y1 = ay;
            x2 = ax + 15.0f * att;
            y2 = ay;
        }

        const float pad = 34.0f;
        const float lx0 = std::max(d->tree.rect.x, std::min(x1, x2) - pad);
        const float ly0 = std::max(d->tree.rect.y, std::min(y1, y2) - pad);
        const float lx1 = std::min(d->tree.rect.x + d->tree.rect.w, std::max(x1, x2) + pad);
        const float ly1 = std::min(d->tree.rect.y + d->tree.rect.h, std::max(y1, y2) + pad);
        if (lx1 > lx0 + 4.0f && ly1 > ly0 + 4.0f) {
            const alg_rect lb{lx0, ly0, lx1 - lx0, ly1 - ly0};

            // 绘制吸附标记的外层光晕。
            const alg_layer_filter_desc bloom = make_dock_blur_filter(9.0f, 0.56f * att);
            alg_canvas_push_filter_layer(c, &lb, &bloom);
            const float gr1 = 19.0f * att;
            const float gr2 = 21.0f * att;
            const alg_rect g1{x1 - gr1, y1 - gr1, gr1 * 2.0f, gr1 * 2.0f};
            const alg_rect g2{x2 - gr2, y2 - gr2, gr2 * 2.0f, gr2 * 2.0f};
            alg_canvas_fill_ellipse(c, &g1, cyan_orb);
            alg_canvas_fill_ellipse(c, &g2, violet_orb);
            alg_canvas_pop_layer(c);

            // 先模糊，再按透明度阈值合并相邻标记。
            const alg_layer_filter_desc gooey = make_dock_gooey_filter(6.2f, 0.88f * att);
            alg_canvas_push_filter_layer(c, &lb, &gooey);
            const float r1 = 13.5f * att;
            const float r2 = 15.5f * att;
            const float rm = 10.5f * att;
            const alg_rect o1{x1 - r1, y1 - r1, r1 * 2.0f, r1 * 2.0f};
            const alg_rect o2{x2 - r2, y2 - r2, r2 * 2.0f, r2 * 2.0f};
            const float mx = (x1 + x2) * 0.5f;
            const float my = (y1 + y2) * 0.5f;
            const alg_rect om{mx - rm, my - rm, rm * 2.0f, rm * 2.0f};
            alg_canvas_fill_ellipse(c, &o1, cyan_orb);
            alg_canvas_fill_ellipse(c, &o2, violet_orb);
            alg_canvas_fill_ellipse(c, &om, bridge_orb);
            const float pair_dist = std::hypot(x2 - x1, y2 - y1);
            if (pair_dist > 28.0f) {
                const float rs = 8.8f * att;
                const alg_rect q1{dock_lerp(x1, x2, 0.28f) - rs, dock_lerp(y1, y2, 0.28f) - rs, rs * 2.0f, rs * 2.0f};
                const alg_rect q2{dock_lerp(x1, x2, 0.72f) - rs, dock_lerp(y1, y2, 0.72f) - rs, rs * 2.0f, rs * 2.0f};
                alg_canvas_fill_ellipse(c, &q1, dock_blend(cyan_orb, bridge_orb, 0.5f));
                alg_canvas_fill_ellipse(c, &q2, dock_blend(bridge_orb, violet_orb, 0.5f));
            }
            alg_canvas_pop_layer(c);

            // 绘制边缘高光。
            const alg_color glint{255, 255, 255, static_cast<uint8_t>(135.0f * att + 0.5f)};
            const alg_rect gl1{x1 - r1 * 0.42f, y1 - r1 * 0.46f, 5.2f * att, 3.2f * att};
            const alg_rect gl2{x2 - r2 * 0.42f, y2 - r2 * 0.46f, 5.8f * att, 3.5f * att};
            alg_canvas_fill_ellipse(c, &gl1, glint);
            alg_canvas_fill_ellipse(c, &gl2, glint);
        }
    }

    // 4. 内/外停靠方向指示靶（圆角微投影 + 悬停强调色）
    for (bool outer : {false, true}) {
        for (int side = ALGUI_DOCK_CENTER; side <= ALGUI_DOCK_BOTTOM; ++side) {
            alg_rect r{};
            if (!guide(*d, side, outer, r)) continue;
            const bool hot = d->drag.side == side && d->drag.outer == outer;
            const alg_color hot_ink{255,255,255,255};
            if (outer || hot) {
                alg_canvas_draw_round_rect_shadow(
                    c, &r, 6.0f, 0.0f, 2.0f, hot ? 8.0f : 5.0f, 0.0f,
                    hot ? dock_with_alpha(violet_orb, 0.52f) : alg_color{0, 0, 0, 56});
            }
            alg_canvas_fill_round_rect(c, &r, 6.0f, hot ? violet_orb : guide_bg);
            alg_canvas_stroke_round_rect(c, &r, 6.0f, violet_orb, hot ? 1.6f : 1.0f);
            const alg_color ink = hot ? hot_ink : violet_orb;
            const float x = r.x + r.w * 0.5f, y = r.y + r.h * 0.5f, a = r.w * 0.23f;
            if (side == ALGUI_DOCK_CENTER) {
                alg_rect tab{x - a, y - a, 2.0f * a, 2.0f * a};
                alg_canvas_stroke_rect(c, &tab, ink, 1.5f);
            } else {
                const float dx = side == ALGUI_DOCK_LEFT ? -1.f : side == ALGUI_DOCK_RIGHT ? 1.f : 0.f;
                const float dy = side == ALGUI_DOCK_TOP ? -1.f : side == ALGUI_DOCK_BOTTOM ? 1.f : 0.f;
                const alg_point arrow[] = {{x + a * dx, y + a * dy},
                                           {x - a * dx + a * dy, y - a * dy - a * dx},
                                           {x - a * dx - a * dy, y - a * dy + a * dx}};
                alg_canvas_fill_polygon(c, arrow, 3, ink);
            }
        }
    }
    return 1;
}

// The focus may be any descendant, including an in-place property editor.
void remember_focus(Node& tree, alg_widget focused) {
    for (auto ancestor = focused; ancestor; ancestor = alg_widget_parent(ancestor)) {
        if (Node* n = group(tree, ancestor)) {
            for (Tab& tab : n->tabs)
                if (tab.body == ancestor) tab.focus = focused;
            return;
        }
    }
}

void select_tab(alg_widget host, Dock& d, alg_widget body) {
    Node* n = group(d.tree, body);
    if (!n) return;
    n->selected = body;
    arrange(host, d);
    for (Tab& tab : n->tabs) {
        if (tab.body != body) continue;
        alg_widget target = algui_restore_content_focus(body, tab.focus);
        alg_widget_set_focus(target ? target : host);
        break;
    }
    alg_widget_invalidate(host);
}

void clear_foreign_drag(alg_widget home, Dock& target) {
    if (!target.drag.foreign_host) return;
    if (Dock* src = dock_of(target.drag.foreign_host); src && src->snap_locked) {
        src->snap_locked = false;
        alg_widget_invalidate(target.drag.foreign_host);
    }
    alg_widget_destroy(target.drag.overlay);
    target.drag = {};
    const bool had_shifts = !target.toolbar_shifts.empty();
    clear_toolbar_shifts(target);
    target.liquid.has_preview = false;
    target.liquid.preview_is_toolbar = false;
    target.liquid.preview_new_row = false;
    target.liquid.has_cursor = false;
    alg_spring_snap(&target.liquid.attract, 0.0f);
    if (had_shifts) arrange(home, target);
    alg_widget_invalidate(home);
}

alg_widget first_selected(Node& node) {
    Node* leaf = &node;
    while (!leaf->children.empty()) leaf = &leaf->children.front();
    return leaf->selected;
}

void collect_panes(const Node& node, std::vector<alg_widget>& panes) {
    for (const auto& tab : node.tabs) panes.push_back(tab.body);
    for (const auto& child : node.children) collect_panes(child, panes);
}

// A pane can border a whole split subtree. Restoring beside only one leaf
// would silently turn a full-height panel into a half-height panel.
Node* surviving_sibling(Node& tree, const std::vector<alg_widget>& panes) {
    for (const auto& tab : tree.tabs)
        if (std::find(panes.begin(), panes.end(), tab.body) != panes.end()) return &tree;
    if (tree.children.empty()) return nullptr;
    auto* first = surviving_sibling(tree.children[0], panes);
    auto* second = surviving_sibling(tree.children[1], panes);
    return first && second ? &tree : (first ? first : second);
}

Node* first_non_toolbar_leaf(Node& node) {
    if (node.children.empty()) {
        return strip_height(node) > 0.f ? nullptr : &node;
    }
    if (Node* a = first_non_toolbar_leaf(node.children[0])) return a;
    return first_non_toolbar_leaf(node.children[1]);
}

Node* workspace_root_below_toolbars(Node& root) {
    Node* cur = &root;
    while (!cur->children.empty() && !cur->horizontal && strip_height(cur->children.front()) > 0.f) {
        cur = &cur->children.back();
    }
    return cur;
}

Placement placement_of(Node& tree, Node& node, Node* parent, alg_widget body) {
    Placement result;
    for (size_t i = 0; i < node.tabs.size(); ++i) {
        if (node.tabs[i].body == body) result.index = i;
        else {
            result.siblings.push_back(node.tabs[i].body);
            if (!result.anchor) result.anchor = node.tabs[i].body;
        }
    }
    if (parent) {
        const bool first = &node == &parent->children.front();
        auto& sibling = parent->children[first ? 1 : 0];
        const int split_side = parent->horizontal ? (first ? ALGUI_DOCK_LEFT : ALGUI_DOCK_RIGHT)
                                                  : (first ? ALGUI_DOCK_TOP : ALGUI_DOCK_BOTTOM);
        const bool split_outer = (parent == &tree);
        const float split_fraction = parent->fraction;
        std::vector<alg_widget> split_siblings;
        collect_panes(sibling, split_siblings);

        result.fallback_side = split_side;
        result.fallback_outer = split_outer;
        result.fallback_fraction = split_fraction;
        result.fallback_siblings = split_siblings;

        if (!result.anchor) {
            result.anchor = first_selected(sibling);
            result.siblings = std::move(split_siblings);
            result.outer = split_outer;
            result.fraction = split_fraction;
            result.side = split_side;
        }
    }
    return result;
}

void restore_slot(Node& tree, Tab pane, const Placement& placement, int edge_side_hint = ALGUI_DOCK_CENTER) {
    Node* slot = nullptr;
    int side = placement.side;
    bool outer = placement.outer;
    float fraction = placement.fraction;
    const std::vector<alg_widget>* sibs = &placement.siblings;
    const bool is_toolbar_pane = toolbar_height(pane.body) > 0.f;

    if (side == ALGUI_DOCK_CENTER) {
        for (auto peer : placement.siblings)
            if ((slot = group(tree, peer))) break;
        if (!slot) {
            if (placement.fallback_side != ALGUI_DOCK_CENTER) {
                side = placement.fallback_side;
                outer = placement.fallback_outer;
                fraction = placement.fallback_fraction;
                sibs = &placement.fallback_siblings;
            } else if (edge_side_hint != ALGUI_DOCK_CENTER) {
                side = edge_side_hint;
                outer = false;
                fraction = (edge_side_hint == ALGUI_DOCK_LEFT || edge_side_hint == ALGUI_DOCK_TOP) ? 0.25f : 0.75f;
                sibs = nullptr;
            }
        }
    }
    if (side != ALGUI_DOCK_CENTER && !outer && sibs && !sibs->empty()) {
        slot = surviving_sibling(tree, *sibs);
    }
    if (!slot || outer) {
        slot = (!is_toolbar_pane && side != ALGUI_DOCK_CENTER)
            ? workspace_root_below_toolbars(tree)
            : &tree;
    }
    if (slot->children.empty() && slot->tabs.empty()) side = ALGUI_DOCK_CENTER;
    if (side == ALGUI_DOCK_CENTER) {
        if (!is_toolbar_pane) {
            if (Node* safe = first_non_toolbar_leaf(*slot)) slot = safe;
            else while (!slot->children.empty()) slot = &slot->children.front();
        } else {
            while (!slot->children.empty()) slot = &slot->children.front();
        }
        slot->tabs.insert(slot->tabs.begin() + std::min(placement.index, slot->tabs.size()), pane);
        slot->selected = pane.body;
    } else {
        insert(*slot, pane, side);
        slot->fraction = std::clamp(fraction, 0.02f, 0.98f);
    }
}

bool park_docked(alg_widget host, Dock& d, alg_widget body) {
    Node* parent = nullptr;
    Node* node = group(d.tree, body, &parent);
    if (!node) return false;
    auto focused = alg_window_focused_widget(alg_widget_window(host));
    bool needs_focus = false;
    for (auto w = focused; w; w = alg_widget_parent(w))
        if (w == body) { needs_focus = true; break; }
    remember_focus(d.tree, focused);
    ParkedPane pane{};
    pane.placement = placement_of(d.tree, *node, parent, body);
    // 若这是停靠组的最后一个页签，同步更新之前从同组先离开的已停放页签，使双方反序还原也能重新合并回同一组
    if (node->tabs.size() == 1u) {
        std::vector<alg_widget> former_peers;
        size_t max_peer_index = 0;
        for (auto& existing : d.parked) {
            if (existing.placement.side != ALGUI_DOCK_CENTER) continue;
            const auto& esibs = existing.placement.siblings;
            if (std::find(esibs.begin(), esibs.end(), body) == esibs.end()) continue;
            existing.placement.fallback_side = pane.placement.fallback_side;
            existing.placement.fallback_outer = pane.placement.fallback_outer;
            existing.placement.fallback_fraction = pane.placement.fallback_fraction;
            existing.placement.fallback_siblings = pane.placement.fallback_siblings;
            former_peers.push_back(existing.tab.body);
            max_peer_index = std::max(max_peer_index, existing.placement.index);
        }
        if (!former_peers.empty()) {
            pane.placement.side = ALGUI_DOCK_CENTER;
            pane.placement.siblings = std::move(former_peers);
            pane.placement.anchor = pane.placement.siblings.front();
            pane.placement.index = max_peer_index + 1u;
        }
    }
    auto anchor = pane.placement.anchor;
    d.parked.reserve(d.parked.size() + 1);
    extract(d.tree, body, pane.tab);
    d.parked.push_back(std::move(pane));
    alg_widget_set_visible(body, 0);
    arrange(host, d);
    if (needs_focus) {
        Node* successor = group(d.tree, anchor);
        if (successor) select_tab(host, d, successor->selected);
        else alg_widget_set_focus(host);
    }
    alg_widget_invalidate(host);
    return true;
}

bool restore_parked(alg_widget host, Dock& d, alg_widget body, int edge_side_hint = ALGUI_DOCK_CENTER) {
    const auto it = std::find_if(d.parked.begin(), d.parked.end(),
        [body](const ParkedPane& entry) { return entry.tab.body == body; });
    if (it == d.parked.end()) return false;
    remember_focus(d.tree, alg_window_focused_widget(alg_widget_window(host)));
    restore_slot(d.tree, it->tab, it->placement, edge_side_hint);
    d.parked.erase(it);
    select_tab(host, d, body);
    return true;
}

void leave_satellite(alg_window window, void* user, bool hide) {
    auto satellite = alg_widget_from_user(user);
    Dock* source = dock_of(satellite);
    Dock* target = source ? dock_of(source->home) : nullptr;
    if (!target || !source->tree.selected) return;
    remember_focus(source->tree, alg_window_focused_widget(window));
    const Tab pane = source->tree.tabs.front();
    if (target->drag.foreign_host == satellite) clear_foreign_drag(source->home, *target);
    if (hide) target->parked.reserve(target->parked.size() + 1);
    if (algui_reparent_content(pane.body, source->home)) {
        if (target->captured_float == satellite) target->captured_float = 0;
        source->tree = {};
        algui_dock_activate_window(alg_widget_window(source->home));
        if (hide) {
            target->parked.push_back({pane, std::move(source->return_slot)});
            alg_widget_set_visible(pane.body, 0);
            alg_widget next = first_selected(target->tree);
            if (next) select_tab(source->home, *target, next);
            else alg_widget_set_focus(source->home);
            alg_widget_invalidate(source->home);
        } else {
            restore_slot(target->tree, pane, source->return_slot);
            select_tab(source->home, *target, pane.body);
            trigger_liquid_settle(source->home, *target, pane.body);
        }
        std::erase(target->floats, window);
        target->float_hosts.erase(window);
    }
}

void hide_on_close(alg_window window, void* satellite) {
    leave_satellite(window, satellite, true);
}

bool sync_satellite_style(alg_widget host, alg_widget satellite, alg_widget body) {
    bool changed = false;
    alg_window host_win = alg_widget_window(host);
    alg_window sat_win = alg_widget_window(satellite);
    if (host_win && sat_win) {
        const alg_color before = algui_dock_window_background(sat_win);
        const alg_color target = algui_dock_window_background(host_win);
        if (!color_eq(before, target)) {
            algui_dock_inherit_window_background(sat_win, host_win);
            changed = true;
        }
    }
    const bool is_toolbar = body && toolbar_height(body) > 0;
    const alg_color sentinel{1, 2, 3, 0};
    constexpr const char* kKeys[] = {
        ALGUI_STYLE_DOCK_TAB_BG,
        ALGUI_STYLE_DOCK_TAB_SELECTED,
        ALGUI_STYLE_DOCK_TAB_HOVER,
        ALGUI_STYLE_DOCK_TAB_TEXT,
        ALGUI_STYLE_DOCK_TAB_ACTIVE_TEXT,
        ALGUI_STYLE_DOCK_TAB_ACCENT,
        ALGUI_STYLE_DOCK_BORDER,
        ALGUI_STYLE_DOCK_ACTIVE_BORDER,
        ALGUI_STYLE_DOCK_CLOSE_HOVER,
        ALGUI_STYLE_DOCK_GUIDE_COLOR,
        ALGUI_STYLE_DOCK_GUIDE_BG,
        ALGUI_STYLE_DOCK_PREVIEW_COLOR,
        ALGUI_STYLE_SPLITTER_HANDLE_COLOR,
    };
    for (const char* key : kKeys) {
        alg_color src = alg_widget_style_color(host, key, sentinel, ALG_STYLE_ANY_STATE);
        if (is_toolbar) {
            const alg_color ov = alg_widget_style_color(body, key, sentinel, ALG_STYLE_ANY_STATE);
            if (!color_eq(ov, sentinel)) src = ov;
        }
        if (color_eq(src, sentinel)) continue;
        const alg_color cur = alg_widget_style_color(satellite, key, sentinel, ALG_STYLE_ANY_STATE);
        if (!color_eq(cur, src)) {
            alg_widget_set_style_color_all(satellite, key, src);
            changed = true;
        }
    }
    const float bot_src = alg_widget_style_number(host, ALGUI_STYLE_DOCK_TABS_BOTTOM, 0.f, ALG_STYLE_ANY_STATE);
    const float bot_cur = alg_widget_style_number(satellite, ALGUI_STYLE_DOCK_TABS_BOTTOM, 0.f, ALG_STYLE_ANY_STATE);
    if (bot_src != bot_cur) {
        alg_widget_set_style_number(satellite, ALGUI_STYLE_DOCK_TABS_BOTTOM, bot_src, ALG_STYLE_ANY_STATE);
        changed = true;
    }
    const float cfl_src = compact_toolbar_float(host) ? 1.f : 0.f;
    const float cfl_cur = alg_widget_style_number(satellite, "dock-toolbar-compact-float", 0.f, ALG_STYLE_ANY_STATE);
    if (cfl_src != cfl_cur) {
        alg_widget_set_style_number(satellite, "dock-toolbar-compact-float", cfl_src, ALG_STYLE_ANY_STATE);
        changed = true;
    }
    return changed;
}

alg_widget float_pane(alg_widget host, Dock& source, alg_widget body, alg_point screen) {
    Node* parent = nullptr;
    Node* n = group(source.tree, body, &parent);
    if (!n) return 0;
    Node remaining = source.tree;
    Tab pane;
    if (!extract(remaining, body, pane)) return 0;
    const std::string title = alg_widget_get_text(body);
    alg_window_desc desc{};
    desc.struct_size = sizeof(desc);
    desc.title_utf8 = title.c_str();
    desc.width = static_cast<int>(std::clamp(n->rect.w, 250.0f, 800.0f));
    desc.height = static_cast<int>(std::clamp(n->rect.h, 160.0f, 650.0f));
    const float tool_height = toolbar_height(body);
    const bool compact_fl = tool_height > 0.f && compact_toolbar_float(host);
    if (tool_height > 0) {
        const float width = alg_widget_style_number(body, ALGUI_STYLE_DOCK_TOOLBAR_WIDTH, n->rect.w, ALG_STYLE_ANY_STATE);
        if (compact_fl) {
            desc.width = static_cast<int>(std::clamp(
                std::ceil(width + kCompactFloatCloseW + kCompactFloatPadX * 2.f), 48.f, 4096.f));
            desc.height = static_cast<int>(std::clamp(
                std::ceil(tool_height + kCompactFloatPadY * 2.f), 26.f, 4096.f));
        } else {
            desc.width = static_cast<int>(std::clamp(width + 2, 32.f, 4096.f));
            desc.height = static_cast<int>(std::clamp(tool_height + kToolbarCaption + 1, 24.f, 4096.f));
        }
    }
    // The satellite tab strip is its title bar, so every caption drag uses the
    // same pointer capture and docking path as a tab in the original host.
    desc.flags = compact_fl ? ALG_WINDOW_FRAMELESS : (ALG_WINDOW_RESIZABLE | ALG_WINDOW_FRAMELESS);
    alg_window floating = alg_window_create(alg_widget_engine(host), &desc);
    if (!floating) return 0;
    algui_dock_inherit_window_background(floating, alg_widget_window(host));
    const alg_rect bounds{0, 0, static_cast<float>(desc.width), static_cast<float>(desc.height)};
    auto satellite = algui_dock_create(alg_window_root(floating), &bounds);
    auto* dock = dock_of(satellite);
    if (!dock || !algui_reparent_content(body, satellite)) {
        algui_defer_window_close(floating);
        return 0;
    }
    sync_satellite_style(host, satellite, body);
    dock->return_slot = placement_of(source.tree, *n, parent, body);
    dock->home = host;
    dock->layout_before_detach = std::move(source.tree);
    dock->focus_before_detach = source.drag.focus;
    source.floats.push_back(floating);
    source.float_hosts[floating] = satellite;
    source.tree = std::move(remaining);
    alg_widget_set_style_number(satellite, ALGUI_STYLE_FILL_PARENT, 1, ALG_STYLE_ANY_STATE);
    insert(dock->tree, pane, ALGUI_DOCK_CENTER);
    algui_dock_set_close_hook(floating, hide_on_close, alg_widget_to_user(satellite));
    alg_window_set_resize_border(floating, compact_fl ? 0 : 5);
    float anchor_x = 32.f;
    float anchor_y = kStrip * 0.5f;
    if (compact_fl) {
        anchor_x = std::clamp(source.drag.grab_offset_x + kCompactFloatPadX,
                              kCompactFloatPadX + 4.f,
                              std::max(kCompactFloatPadX + 4.f, static_cast<float>(desc.width) - kCompactFloatCloseW - 8.f));
        anchor_y = std::clamp(source.drag.grab_offset_y + kCompactFloatPadY,
                              kCompactFloatPadY + 4.f,
                              std::max(kCompactFloatPadY + 4.f, static_cast<float>(desc.height) - kCompactFloatPadY - 4.f));
    } else if (tool_height > 0.f) {
        anchor_x = std::clamp(source.drag.grab_offset_x, 8.f, 32.f);
        anchor_y = kToolbarCaption * 0.5f;
    }
    dock->drag.start_x = anchor_x;
    dock->drag.start_y = anchor_y;
    algui_dock_move_window(floating, {screen.x - anchor_x, screen.y - anchor_y});
    algui_dock_show_drag_window(floating);
    clear_toolbar_shifts(source);
    arrange(satellite, *dock);
    arrange(host, source);
    alg_widget_invalidate(host);
    return satellite;
}

bool track_foreign(alg_widget satellite, Dock& source, alg_point screen) {
    Dock* target = dock_of(source.home);
    if (!target) return false;
    const alg_point p = algui_dock_screen_to_client(alg_widget_window(source.home), screen);
    if (!contains(target->tree.rect, p.x, p.y)) {
        if (target->drag.foreign_host == satellite) clear_foreign_drag(source.home, *target);
        return false;
    }
    const bool is_tb = source.drag.body && toolbar_height(source.drag.body) > 0.f;
    if (!target->drag.overlay) {
        if (target->drag.body || target->drag.splitter) return true;
        target->drag.overlay = alg_widget_create_ex(source.home, kGuidesClass, &target->tree.rect);
        if (!target->drag.overlay) return true;
        target->drag.body = source.drag.body;
        target->drag.foreign_host = satellite;
        if (!is_tb) {
            alg_spring_init(&target->liquid.compass, 0.65f, 0.18f, 0.82f);
            alg_spring_set_target(&target->liquid.compass, 1.0f);
            request_dock_anim(source.home, *target);
            algui_dock_raise_window(alg_widget_window(source.home));
        }
    }
    if (target->drag.foreign_host != satellite) return true;
    track(source.home, *target, p.x, p.y);
    alg_widget_invalidate(source.home);
    return true;
}

bool finish_foreign(alg_widget satellite, Dock& source, bool accept) {
    if (source.snap_locked) {
        source.snap_locked = false;
        alg_widget_invalidate(satellite);
    }
    Dock* target = dock_of(source.home);
    if (!target || target->drag.foreign_host != satellite) return false;
    auto body = target->drag.body;
    auto proposal = std::move(target->drag.proposal);
    clear_foreign_drag(source.home, *target);
    if (!accept || !proposal || !algui_reparent_content(body, source.home)) return false;
    alg_window floating = alg_widget_window(satellite);
    source.tree = {};
    target->tree = std::move(*proposal);
    std::erase(target->floats, floating);
    target->float_hosts.erase(floating);
    algui_dock_activate_window(alg_widget_window(source.home));
    select_tab(source.home, *target, body);
    trigger_liquid_settle(source.home, *target, body);
    algui_defer_window_close(floating);
    return true;
}

void move_satellite(alg_widget satellite, Dock& source, alg_point screen) {
    const bool is_tb = source.drag.body && toolbar_height(source.drag.body) > 0.f;
    if (track_foreign(satellite, source, screen)) {
        Dock* target = dock_of(source.home);
        const bool has_prop = target && target->drag.proposal.has_value();
        if (is_tb) {
            if (source.snap_locked != has_prop) {
                source.snap_locked = has_prop;
                alg_widget_invalidate(satellite);
            }
        } else if (has_prop) {
            algui_dock_raise_window(alg_widget_window(source.home));
            return;
        }
    } else if (is_tb && source.snap_locked) {
        source.snap_locked = false;
        alg_widget_invalidate(satellite);
    }
    auto window = alg_widget_window(satellite);
    algui_dock_move_window(window, {screen.x - source.drag.start_x, screen.y - source.drag.start_y});
    algui_dock_raise_window(window);
}

void finish(alg_widget host, Dock& d, bool accept) {
    if (d.drag.foreign_host) {
        clear_foreign_drag(host, d);
        return;
    }
    if (!d.drag.body && !d.drag.splitter) return;
    Drag ended = std::move(d.drag);
    d.drag = {};
    clear_toolbar_shifts(d);
    d.liquid.has_preview = false;
    d.liquid.preview_is_toolbar = false;
    d.liquid.preview_new_row = false;
    d.liquid.has_cursor = false;
    alg_spring_snap(&d.liquid.attract, 0.0f);
    if (ended.overlay) alg_widget_destroy(ended.overlay);
    if (!accept && ended.splitter) ended.splitter->fraction = ended.initial_fraction;
    const bool moved = accept && ended.proposal.has_value();
    if (moved) d.tree = std::move(*ended.proposal);
    if (accept && ended.body && (moved || !ended.overlay)) {
        select_tab(host, d, ended.body);
        if (moved) trigger_liquid_settle(host, d, ended.body);
    } else {
        arrange(host, d);
        if (ended.focus && alg_widget_kind_of(ended.focus) >= 0) alg_widget_set_focus(ended.focus);
        alg_widget_invalidate(host);
    }
}

bool inside_pane(alg_widget pane, alg_widget w) {
    for (; w; w = alg_widget_parent(w)) if (w == pane) return true;
    return false;
}

void collapse_flyout(alg_widget host, Dock& d) {
    if (!d.flyout) return;
    auto focused = alg_window_focused_widget(alg_widget_window(host));
    const bool owned_focus = inside_pane(d.flyout, focused);
    if (owned_focus) {
        for (auto& p : d.parked)
            if (p.tab.body == d.flyout) p.tab.focus = focused;
    }
    alg_widget_set_visible(d.flyout, 0);
    alg_widget_set_visible(d.flyout_surface, 0);
    if (d.pressed_caption == d.flyout) d.pressed_caption = 0;
    d.flyout = 0;
    d.pending_hide = false;
    d.flyout_pill_hot = false;
    alg_spring_snap(&d.flyout_slide, 0.0f);
    alg_spring_snap(&d.flyout_pill_hover, 0.0f);
    if (owned_focus) {
        auto target = algui_restore_content_focus(host, d.focus_before_peek);
        alg_widget_set_focus(target ? target : host);
    }
    d.focus_before_peek = 0;
    alg_widget_invalidate(host);
}

int handle_auto_visibility(alg_widget host, Dock& d, alg_widget body, bool visible, bool pin_group = false) {
    const auto it = std::find_if(d.edge_tabs.begin(), d.edge_tabs.end(),
        [body](const EdgeTab& tab) { return tab.body == body; });
    if (it == d.edge_tabs.end()) return -1;
    const uint32_t gid = it->group_id;

    struct RestoreItem {
        alg_widget body = 0;
        int side = ALGUI_DOCK_CENTER;
        size_t order = 0;
    };
    std::vector<RestoreItem> targets;
    if (visible && pin_group && gid != 0u) {
        for (const auto& tab : d.edge_tabs) {
            if (tab.group_id != gid) continue;
            size_t idx = targets.size();
            for (const auto& p : d.parked) {
                if (p.tab.body == tab.body) { idx = p.placement.index; break; }
            }
            targets.push_back({tab.body, tab.side, idx});
        }
    } else {
        targets.push_back({it->body, it->side, 0});
    }

    auto in_targets = [&](alg_widget w) {
        return std::any_of(targets.begin(), targets.end(),
                           [w](const RestoreItem& r) { return r.body == w; });
    };
    if (d.flyout && in_targets(d.flyout)) collapse_flyout(host, d);
    if (d.hover_badge && in_targets(d.hover_badge)) d.hover_badge = 0;
    std::erase_if(d.edge_tabs, [&](const EdgeTab& tab) { return in_targets(tab.body); });

    if (visible) {
        std::stable_sort(targets.begin(), targets.end(),
                         [](const RestoreItem& a, const RestoreItem& b) { return a.order < b.order; });
        bool restored_any = false;
        for (const auto& r : targets) {
            if (restore_parked(host, d, r.body, r.side)) restored_any = true;
        }
        if (restored_any) {
            if (group(d.tree, body)) select_tab(host, d, body);
            trigger_pin_anim(host, d, body, /*to_pinned=*/true);
        }
        return restored_any ? 1 : 0;
    }
    arrange(host, d);
    alg_widget_invalidate(host);
    return 1;
}

bool unpin(alg_widget host, Dock& d, Node& node) {
    if (node.tabs.empty()) return false;
    Node* parent = nullptr;
    group(d.tree, node.selected, &parent);
    int side = ALGUI_DOCK_LEFT;
    if (parent) {
        const bool first = &parent->children.front() == &node;
        side = parent->horizontal ? (first ? ALGUI_DOCK_LEFT : ALGUI_DOCK_RIGHT)
                                  : (first ? ALGUI_DOCK_TOP : ALGUI_DOCK_BOTTOM);
    }
    const float extent = side == ALGUI_DOCK_LEFT || side == ALGUI_DOCK_RIGHT ? node.rect.w : node.rect.h;
    const alg_widget active_body = node.selected;
    const alg_widget fallback_anchor =
        parent ? first_selected(parent->children[&parent->children.front() == &node ? 1 : 0]) : 0;
    collapse_flyout(host, d);

    // VS 风格整组自动隐藏：一次收起该停靠组下的全部页签，并在摘除前完整快照同组兄弟与外层分割方位
    std::vector<alg_widget> bodies;
    bodies.reserve(node.tabs.size());
    std::vector<Placement> placements;
    placements.reserve(node.tabs.size());
    for (const auto& t : node.tabs) {
        bodies.push_back(t.body);
        placements.push_back(placement_of(d.tree, node, parent, t.body));
    }

    auto focused = alg_window_focused_widget(alg_widget_window(host));
    bool needs_focus = false;
    for (alg_widget b : bodies) {
        if (inside_pane(b, focused)) { needs_focus = true; break; }
    }
    remember_focus(d.tree, focused);

    const uint32_t gid = (bodies.size() > 1u) ? d.next_edge_group_id++ : 0u;
    if (d.next_edge_group_id == 0u) d.next_edge_group_id = 1u;

    d.parked.reserve(d.parked.size() + bodies.size());
    d.edge_tabs.reserve(d.edge_tabs.size() + bodies.size());
    bool parked_any = false;
    for (size_t i = 0; i < bodies.size(); ++i) {
        ParkedPane pane{};
        pane.placement = std::move(placements[i]);
        if (!extract(d.tree, bodies[i], pane.tab)) continue;
        d.parked.push_back(std::move(pane));
        d.edge_tabs.push_back({bodies[i], side, extent, gid, {}});
        alg_widget_set_visible(bodies[i], 0);
        parked_any = true;
    }
    if (!parked_any) return false;

    if (needs_focus) {
        Node* successor = fallback_anchor ? group(d.tree, fallback_anchor) : nullptr;
        if (successor) select_tab(host, d, successor->selected);
        else alg_widget_set_focus(host);
    }
    if (active_body) trigger_pin_anim(host, d, active_body, /*to_pinned=*/false);
    arrange(host, d);
    alg_widget_invalidate(host);
    return true;
}

void open_flyout(alg_widget host, Dock& d, alg_widget body, bool focus) {
    if (d.flyout != body) {
        collapse_flyout(host, d);
        if (!d.flyout_surface) {
            alg_rect empty{};
            d.flyout_surface = alg_widget_create_ex(host, kFlyoutClass, &empty);
            if (!d.flyout_surface) return;
        }
        d.focus_before_peek = alg_window_focused_widget(alg_widget_window(host));
        d.flyout = body;
        // 展开进度从 0.14 起步，避免首帧空白。
        alg_spring_init(&d.flyout_slide, 0.14f, 0.14f, 0.94f);
        alg_spring_set_target(&d.flyout_slide, 1.0f);
        alg_spring_init(&d.flyout_pill_hover, 0.0f, 0.16f, 0.85f);
        d.flyout_pill_hot = false;
        trigger_pin_anim(host, d, body, /*to_pinned=*/false);
        arrange(host, d);
        alg_widget_set_visible(d.flyout_surface, 1);
        alg_widget_set_visible(body, 1);
        algui_mdi_raise_child(d.flyout_surface);
        algui_mdi_raise_child(body);
        request_dock_anim(host, d);
        alg_widget_invalidate(host);
    } else if (d.flyout_slide.target != 1.0f) {
        alg_spring_set_target(&d.flyout_slide, 1.0f);
        request_dock_anim(host, d);
    }
    if (focus) {
        for (auto& p : d.parked) {
            if (p.tab.body != body) continue;
            if (auto w = algui_restore_content_focus(body, p.tab.focus)) alg_widget_set_focus(w);
            break;
        }
    }
}

alg_widget badge_at(Dock& d, float x, float y) {
    for (const auto& t : d.edge_tabs)
        if (contains(t.badge, x, y)) return t.body;
    return 0;
}

void update_hover(alg_widget host, Dock& d, float x, float y) {
    auto badge = badge_at(d, x, y);
    if (d.hover_badge != badge) {
        d.hover_badge = badge;
        d.hover_ms = 0;
        alg_widget_invalidate(host);
    }
    const bool editing = d.flyout && inside_pane(d.flyout, alg_window_focused_widget(alg_widget_window(host)));
    const bool open = badge && badge != d.flyout && !editing && !d.pressed_caption;
    if (open != d.pending_open) {
        d.pending_open = open;
        d.hover_ms = 0;
        if (open) request_dock_anim(host, d);
    }
    const alg_rect pill_r = d.flyout ? flyout_pull_pill_rect(d.flyout_rect, d.flyout_side, 1.0f) : alg_rect{};
    const bool on_flyout = contains(d.flyout_rect, x, y) || (d.flyout && contains(pill_r, x, y));
    const bool away = d.flyout && !d.pressed_caption && badge != d.flyout &&
        !on_flyout && !editing;
    if (away != d.pending_hide) {
        d.pending_hide = away;
        d.away_ms = 0;
        if (away) {
            request_dock_anim(host, d);
        } else if (d.flyout && d.flyout_slide.target != 1.0f) {
            // 鼠标在滑回途中重新回到抽屉/边栏：可打断弹簧立刻平滑拉回 1.0
            alg_spring_set_target(&d.flyout_slide, 1.0f);
            request_dock_anim(host, d);
        }
    }
}

int32_t ALG_CALL flyout_proc(alg_widget self, int32_t event, const alg_widget_event_info* info, void*) {
    auto host = alg_widget_parent(self);
    Dock* d = dock_of(host);
    if (!d || !d->flyout) return 0;
    const auto box = d->flyout_visual_rect.w > 0.f && d->flyout_visual_rect.h > 0.f
        ? d->flyout_visual_rect : d->flyout_rect;

    if (event == ALG_WE_POINTER_MOVE || event == ALG_WE_POINTER_LEAVE) {
        float px = -1.f, py = -1.f;
        if (event != ALG_WE_POINTER_LEAVE) alg_window_pointer_pos(alg_widget_window(host), &px, &py);
        const bool pin_hot = event != ALG_WE_POINTER_LEAVE && contains(caption_button(box, true), px, py);
        const bool close_hot = event != ALG_WE_POINTER_LEAVE && contains(caption_button(box, false), px, py);
        const alg_widget cap_hot = (pin_hot || close_hot) ? d->flyout : 0;
        if (cap_hot != d->hot_caption || pin_hot != d->hot_pin) {
            d->hot_caption = cap_hot;
            d->hot_pin = pin_hot;
            sync_pin_hover(host, *d, cap_hot, pin_hot);
            alg_widget_invalidate(self);
        }
        const alg_rect pill_hit = flyout_pull_pill_rect(box, d->flyout_side, 1.0f);
        const alg_rect pill_zone{pill_hit.x - 4.f, pill_hit.y - 4.f, pill_hit.w + 8.f, pill_hit.h + 8.f};
        const bool pill_hot = event != ALG_WE_POINTER_LEAVE && contains(pill_zone, px, py);
        if (pill_hot != d->flyout_pill_hot) {
            d->flyout_pill_hot = pill_hot;
            alg_spring_set_target(&d->flyout_pill_hover, pill_hot ? 1.0f : 0.0f);
            request_dock_anim(host, *d);
        }
        return 0;
    }

    if (event == ALG_WE_PAINT) {
        alg_canvas* c = info->canvas;
        const float slide = dock_clamp(d->flyout_slide.value, 0.0f, 1.0f);
        const float pill_h = dock_clamp(d->flyout_pill_hover.value, 0.0f, 1.0f);
        const int side = d->flyout_side;
        const bool win_active = alg_window_is_active(alg_widget_window(host)) != 0;
        const alg_color sep_c = alg_widget_style_color(host, ALGUI_STYLE_DOCK_BORDER, {0,0,0,0}, ALG_STYLE_ANY_STATE);
        const alg_color accent_c = alg_widget_style_color(host, ALGUI_STYLE_DOCK_TAB_ACCENT, {124,110,230,255}, ALG_STYLE_ANY_STATE);
        const alg_color border_c = dock_border_color(host, win_active);
        const alg_color cap_bg = caption_background(host, false);
        alg_color surf_bg = alg_widget_style_color(host, "dock-card-bg", {0,0,0,0}, ALG_STYLE_ANY_STATE);
        if (!surf_bg.a) surf_bg = algui_dock_window_background(alg_widget_window(host));
        const bool dark_theme = algui::extras::is_dark_surface(surf_bg);

        // 裁剪在顶部工具栏下方且边栏内侧的主工作区，保证投影与拉条不越界到边栏或顶部工具栏
        const alg_rect clip_r = (d->flyout_work_rect.w > 0.f && d->flyout_work_rect.h > 0.f)
            ? d->flyout_work_rect : d->tree.rect;
        alg_canvas_push_clip_rect(c, &clip_r);

        const float rad = 6.0f;
        const bool rtl = (side == ALGUI_DOCK_RIGHT || side == ALGUI_DOCK_BOTTOM);
        const bool rtr = (side == ALGUI_DOCK_LEFT || side == ALGUI_DOCK_BOTTOM);
        const bool rbl = (side == ALGUI_DOCK_RIGHT || side == ALGUI_DOCK_TOP);
        const bool rbr = (side == ALGUI_DOCK_LEFT || side == ALGUI_DOCK_TOP);

        // 投影强度随主题亮度变化。
        if (slide > 0.04f) {
            const float sdx = (side == ALGUI_DOCK_LEFT) ? 8.0f : (side == ALGUI_DOCK_RIGHT) ? -8.0f : 0.0f;
            const float sdy = (side == ALGUI_DOCK_TOP) ? 8.0f : (side == ALGUI_DOCK_BOTTOM) ? -8.0f : 2.0f;
            const float far_a = dark_theme ? 175.0f : 72.0f;
            const float near_a = dark_theme ? 115.0f : 44.0f;
            alg_canvas_draw_round_rect_shadow(
                c, &box, rad, sdx, sdy, 16.0f, 1.0f,
                alg_color{0, 0, 0, static_cast<uint8_t>(far_a * slide + 0.5f)});
            alg_canvas_draw_round_rect_shadow(
                c, &box, rad, sdx * 0.35f, sdy * 0.35f, 5.0f, 0.0f,
                alg_color{0, 0, 0, static_cast<uint8_t>(near_a * slide + 0.5f)});
        }

        // 抽屉朝向工作区的一侧使用 6px 圆角。
        draw_corner_card(c, box, rad, rtl, rtr, rbl, rbr, surf_bg, {0, 0, 0, 0}, 0.f);

        // 绘制标题、固定和关闭按钮。
        auto caption = box;
        caption.h = std::min(kStrip, box.h);
        draw_corner_card(c, caption, rad, rtl, rtr, false, false, cap_bg, {0, 0, 0, 0}, 0.f);
        auto title_rc = caption;
        title_rc.w = std::max(0.f, title_rc.w - 2 * caption_button(box, false).w - 8.f);
        title_rc.x += 8.f;
        alg_canvas_push_clip_rect(c, &title_rc);
        alg_canvas_draw_text(c, host, alg_widget_get_text(d->flyout), &title_rc,
                             caption_ink(host, true), ALG_ALIGN_LEFT, ALG_VALIGN_MIDDLE);
        alg_canvas_pop_clip(c);
        paint_caption_buttons(host, c, box, false, d->flyout, cap_bg, /*fill_bg=*/false);

        const alg_color bar_c = win_active ? accent_c : sep_c;
        if (accent_c.a && bar_c.a && caption.h >= 4.f) {
            const alg_rect bar{box.x + (rtl ? rad : 0.f), box.y,
                               std::max(0.f, box.w - (rtl ? rad : 0.f) - (rtr ? rad : 0.f)), 2.f};
            alg_canvas_fill_rect(c, &bar, bar_c);
        }
        if (sep_c.a && caption.h >= 2.f) {
            const alg_rect sep{box.x + 1.f, box.y + caption.h - 1.f, std::max(0.f, box.w - 2.f), 1.f};
            alg_canvas_fill_rect(c, &sep, sep_c);
        }
        if (border_c.a && box.w > 1.f && box.h > 1.f) {
            draw_corner_card(c, box, rad, rtl, rtr, rbl, rbr, {0, 0, 0, 0}, border_c, 1.f);
        }

        // 拉条位于抽屉外侧，避免被内容遮挡。
        if (slide > 0.12f) {
            const alg_rect pill = flyout_pull_pill_rect(box, side, pill_h);
            const bool vertical_pill = (side == ALGUI_DOCK_LEFT || side == ALGUI_DOCK_RIGHT);
            const float pr = std::min(pill.w, pill.h) * 0.5f;
            const alg_color pill_a = accent_c.a ? accent_c : alg_color{99, 102, 241, 255};
            const alg_color pill_b = dock_blend(pill_a, {168, 85, 247, 255}, 0.48f + 0.24f * pill_h);
            alg_canvas_draw_round_rect_shadow(
                c, &pill, pr, 0.0f, 1.5f, 6.5f, 0.5f,
                dock_with_alpha(pill_a, (0.55f + 0.22f * pill_h) * slide));
            alg_canvas_fill_round_rect_gradient(
                c, &pill, pr,
                dock_with_alpha(pill_a, (0.92f + 0.08f * pill_h) * slide),
                dock_with_alpha(pill_b, (0.92f + 0.08f * pill_h) * slide),
                vertical_pill ? 0 : 1);
            const alg_rect pill_rim{pill.x + 0.5f, pill.y + 0.5f,
                                    std::max(0.f, pill.w - 1.f), std::max(0.f, pill.h - 1.f)};
            alg_canvas_stroke_round_rect(
                c, &pill_rim, std::max(0.f, pr - 0.5f),
                alg_color{255, 255, 255, static_cast<uint8_t>((72.0f + 40.0f * pill_h) * slide + 0.5f)},
                1.0f);
            // 绘制拉条中心线。
            const alg_color grip_hi{255, 255, 255, static_cast<uint8_t>((195.0f + 45.0f * pill_h) * slide + 0.5f)};
            const alg_rect grip_line = vertical_pill
                ? alg_rect{pill.x + pill.w * 0.5f - 0.75f, pill.y + pill.h * 0.27f, 1.5f, pill.h * 0.46f}
                : alg_rect{pill.x + pill.w * 0.27f, pill.y + pill.h * 0.5f - 0.75f, pill.w * 0.46f, 1.5f};
            alg_canvas_fill_round_rect(c, &grip_line, 0.75f, grip_hi);
        }

        alg_canvas_pop_clip(c);
        return 1;
    }
    if (event == ALG_WE_POINTER_DOWN) {
        const alg_rect surf = alg_widget_get_bounds(self);
        const float wx = surf.x + info->x;
        const float wy = surf.y + info->y;
        for (bool pin : {true, false}) {
            if (contains(caption_button(box, pin), wx, wy)) {
                d->pressed_caption = d->flyout;
                d->pressed_pin = pin;
                return 1;
            }
        }
        const alg_rect pill_hit = flyout_pull_pill_rect(box, d->flyout_side, 1.0f);
        if (!contains(box, wx, wy) && !contains(pill_hit, wx, wy)) {
            collapse_flyout(host, *d);
            return 0;
        }
    }
    if (event == ALG_WE_POINTER_UP && d->pressed_caption == d->flyout) {
        const alg_rect surf = alg_widget_get_bounds(self);
        const float wx = surf.x + info->x;
        const float wy = surf.y + info->y;
        d->pressed_caption = 0;
        if (contains(caption_button(box, d->pressed_pin), wx, wy))
            return handle_auto_visibility(host, *d, d->flyout, d->pressed_pin, /*pin_group=*/d->pressed_pin);
        return 1;
    }
    return 0;
}

int32_t ALG_CALL dock_proc(alg_widget self, int32_t event, const alg_widget_event_info* info, void*) {
    auto* state = static_cast<Dock*>(alg_widget_user_data(self));
    if (!state) return 0;
    if (event == ALG_WE_INIT) {
        new (state) Dock{};
        alg_spring_init(&state->flyout_slide, 0.0f, 0.14f, 0.94f);
        alg_spring_init(&state->flyout_pill_hover, 0.0f, 0.16f, 0.85f);
        alg_spring_init(&state->liquid.compass, 1.0f, 0.18f, 0.82f);
        alg_spring_init(&state->liquid.attract, 0.0f, 0.20f, 0.74f);
        alg_widget_set_clip_children(self, 1);
        return 1;
    }
    if (event == ALG_WE_DESTROY) {
        if (Dock* target = dock_of(state->home)) {
            if (target->drag.foreign_host == self) clear_foreign_drag(state->home, *target);
            std::erase(target->floats, alg_widget_window(self));
            target->float_hosts.erase(alg_widget_window(self));
        }
        for (auto floating : state->floats) algui_defer_window_close(floating);
        state->~Dock();
        return 1;
    }
    Dock& d = *state;
    Drag& drag = d.drag;
    if (event == ALG_WE_KEY_DOWN && info->key == ALG_KEY_ESCAPE && d.pressed_caption) {
        d.pressed_caption = 0;
        alg_widget_invalidate(self);
        return 1;
    }
    if (d.home && event == ALG_WE_DOUBLE_CLICK) {
        const auto dbounds = alg_widget_get_bounds(self);
        const float dx = dbounds.x + info->x;
        const float dy = dbounds.y + info->y;
        const bool compact_fl = compact_toolbar_float(self) && strip_height(d.tree) > 0;
        const bool hit_redock = compact_fl
            ? contains(toolbar_grip(d.tree, true, true), dx, dy)
            : (dy >= 0 && dy < caption_height(d.tree, true, false) && dx >= 0 &&
               dx < d.tree.rect.w - floating_close_rect(self, d).w);
        if (hit_redock) {
            auto window = alg_widget_window(self);
            leave_satellite(window, alg_widget_to_user(self), false);
            algui_defer_window_close(window);
            return 1;
        }
    }
    if (d.captured_float && (event == ALG_WE_POINTER_MOVE || event == ALG_WE_POINTER_UP ||
                            (event == ALG_WE_KEY_DOWN && info->key == ALG_KEY_ESCAPE))) {
        auto satellite = d.captured_float;
        auto* floated = dock_of(satellite);
        if (!floated) {
            d.captured_float = 0;
            return 0;
        }
        if (event == ALG_WE_KEY_DOWN) {
            d.captured_float = 0;
            auto window = alg_widget_window(satellite);
            clear_foreign_drag(self, d);
            if (floated->layout_before_detach &&
                algui_reparent_content(floated->drag.body, self)) {
                d.tree = std::move(*floated->layout_before_detach);
                floated->tree = {};
                std::erase(d.floats, window);
                d.float_hosts.erase(window);
                arrange(self, d);
                alg_widget_set_focus(floated->focus_before_detach);
                alg_widget_invalidate(self);
            } else {
                leave_satellite(window, alg_widget_to_user(satellite), false);
            }
            algui_defer_window_close(window);
            return 1;
        }
        const auto bounds = alg_widget_get_bounds(self);
        const auto screen = algui_dock_client_to_screen(alg_widget_window(self),
                                                       {bounds.x + info->x, bounds.y + info->y});
        move_satellite(satellite, *floated, screen);
        if (event == ALG_WE_POINTER_UP) {
            d.captured_float = 0;
            floated->layout_before_detach.reset();
            if (!finish_foreign(satellite, *floated, true)) {
                auto window = alg_widget_window(satellite);
                algui_dock_activate_window(window);
                select_tab(satellite, *floated, floated->drag.body);
            }
            floated->drag = {};
        }
        return 1;
    }
    if ((event == ALG_WE_POINTER_MOVE || event == ALG_WE_POINTER_LEAVE) && !drag.body && !drag.splitter) {
        float x = -1, y = -1;
        if (event != ALG_WE_POINTER_LEAVE) alg_window_pointer_pos(alg_widget_window(self), &x, &y);
        track_caption(self, d, x, y);
    }
    if (!d.edge_tabs.empty() && !drag.body && !drag.splitter && !d.captured_float &&
        (event == ALG_WE_TICK || event == ALG_WE_PAINT || event == ALG_WE_POINTER_MOVE || event == ALG_WE_POINTER_LEAVE)) {
        float px = -1, py = -1;
        alg_window_pointer_pos(alg_widget_window(self), &px, &py);
        update_hover(self, d, px, py);
    }
    if (event == ALG_WE_TICK) {
        const float dt_ms = (info != nullptr && info->delta > 0.0f) ? info->delta : 16.0f;
        const float dt_sec = dt_ms * 0.001f;
        bool redraw = false;

        // 0) 边栏自动隐藏悬停延时展开 / 离场顺滑收回
        if (!d.edge_tabs.empty() && !drag.body && !drag.splitter && !d.captured_float) {
            if (d.pending_open) {
                d.hover_ms += dt_ms;
                if (d.hover_ms >= 250.0f) {
                    d.pending_open = false;
                    open_flyout(self, d, d.hover_badge, false);
                    redraw = true;
                }
            }
            if (d.pending_hide) {
                d.away_ms += dt_ms;
                if (d.away_ms >= 300.0f && d.flyout && d.flyout_slide.target != 0.0f) {
                    alg_spring_set_target(&d.flyout_slide, 0.0f);
                }
                if (d.away_ms >= 400.0f) {
                    collapse_flyout(self, d);
                    redraw = true;
                }
            }
        }

        // 更新图钉和涟漪动画。
        bool pin_busy = false;
        for (auto& pa : d.pin_anims) {
            const float prev_drop = pa.drop.value;
            const float prev_hov = pa.hover.value;
            const int32_t dm = alg_spring_step(&pa.drop, dt_ms);
            const int32_t hm = alg_spring_step(&pa.hover, dt_ms);
            bool rip = false;
            if (pa.ripple_active) {
                pa.ripple += dt_sec / 0.34f;
                if (pa.ripple >= 1.0f) {
                    pa.ripple = 0.0f;
                    pa.ripple_active = false;
                } else {
                    rip = true;
                }
                redraw = true;
            }
            if (dm != 0 || hm != 0 || pa.drop.value != prev_drop || pa.hover.value != prev_hov) redraw = true;
            if (dm != 0 || hm != 0 || rip) pin_busy = true;
        }

        // 更新抽屉和拉条的动画。
        bool flyout_busy = false;
        if (d.flyout) {
            const float prev_slide = d.flyout_slide.value;
            const float prev_pill = d.flyout_pill_hover.value;
            const int32_t sm = alg_spring_step(&d.flyout_slide, dt_ms);
            const int32_t pm = alg_spring_step(&d.flyout_pill_hover, dt_ms);
            if (sm != 0 || d.flyout_slide.value != prev_slide) {
                arrange(self, d);
                redraw = true;
            }
            if (pm != 0 || d.flyout_pill_hover.value != prev_pill) redraw = true;
            if (sm != 0 || pm != 0) flyout_busy = true;
        }

        // 更新吸附预览和停靠提示。
        bool liquid_busy = false;
        if (d.drag.overlay) {
            const int32_t cm = alg_spring_step(&d.liquid.compass, dt_ms);
            int32_t pm_any = 0;
            if (d.liquid.has_preview) {
                pm_any |= alg_spring_step(&d.liquid.px, dt_ms);
                pm_any |= alg_spring_step(&d.liquid.py, dt_ms);
                pm_any |= alg_spring_step(&d.liquid.pw, dt_ms);
                pm_any |= alg_spring_step(&d.liquid.ph, dt_ms);
                pm_any |= alg_spring_step(&d.liquid.attract, dt_ms);
                if (!d.drag.proposal && d.liquid.attract.value <= 0.02f &&
                    alg_spring_is_active(&d.liquid.attract) == 0) {
                    d.liquid.has_preview = false;
                }
            }
            if (cm != 0 || pm_any != 0) {
                liquid_busy = true;
                redraw = true;
                alg_widget_invalidate(d.drag.overlay);
            }
        }
        // 3b) 邻近工具条平滑侧移让位弹簧
        bool shift_busy = false;
        if (!d.toolbar_shifts.empty()) {
            bool shift_moved = false;
            for (auto it = d.toolbar_shifts.begin(); it != d.toolbar_shifts.end(); ) {
                const float prev = it->dx.value;
                const int32_t m = alg_spring_step(&it->dx, dt_ms);
                if (m != 0 || it->dx.value != prev) shift_moved = true;
                if (m != 0) {
                    shift_busy = true;
                    ++it;
                } else if (std::fabs(it->dx.value) < 0.05f && std::fabs(it->dx.target) < 0.05f) {
                    it = d.toolbar_shifts.erase(it);
                    shift_moved = true;
                } else {
                    ++it;
                }
            }
            if (shift_moved) {
                arrange(self, d);
                redraw = true;
            }
        }
        if (d.liquid.settle_t > 0.0f) {
            const float dur = d.liquid.settle_is_toolbar ? 0.22f : 0.26f;
            d.liquid.settle_t = std::max(0.0f, d.liquid.settle_t - dt_sec / dur);
            if (d.liquid.settle_t <= 0.0f) {
                d.liquid.settle_body = 0;
                d.liquid.settle_is_toolbar = false;
            } else {
                liquid_busy = true;
            }
            redraw = true;
        }

        if (redraw) {
            alg_widget_invalidate(self);
            if (d.flyout && d.flyout_surface) alg_widget_invalidate(d.flyout_surface);
        }
        const bool need_more = d.pending_open || d.pending_hide || pin_busy || flyout_busy || liquid_busy || shift_busy;
        d.anim_ticking = need_more;
        return need_more ? 1 : 0;
    }
    if (event == ALG_WE_RESIZE) {
        arrange(self, d);
        return 1;
    }
    if (event == ALG_WE_PAINT) {
        arrange(self, d);
        if (!d.home && !d.floats.empty()) {
            for (alg_window floating : d.floats) {
                if (!floating) continue;
                alg_widget sat = alg_widget_child_at(alg_window_root(floating), 0);
                if (Dock* sd = dock_of(sat); sd && sync_satellite_style(self, sat, sd->tree.selected)) {
                    alg_widget_invalidate(sat);
                }
            }
        }
        paint_tabs(self, info->canvas, d.tree, d.home != 0);
        paint_edge_tabs(self, info->canvas, d);
        if (d.home) {
            const bool compact_fl = compact_toolbar_float(self) && strip_height(d.tree) > 0;
            const auto close = floating_close_rect(self, d);
            const bool close_hot = d.hot_caption != 0;
            if (compact_fl) {
                if (close_hot && close.w >= 14.f && close.h >= 14.f) {
                    const float sz = std::min(20.f, std::min(close.w - 2.f, close.h - 2.f));
                    const alg_rect cpill{
                        std::floor(close.x + (close.w - sz) * 0.5f),
                        std::floor(close.y + (close.h - sz) * 0.5f),
                        sz, sz};
                    alg_canvas_fill_round_rect(info->canvas, &cpill, 4.f, close_button_bg(self, true));
                }
                draw_fluent_cross(info->canvas, close.x + close.w * 0.5f, close.y + close.h * 0.5f,
                                  3.5f, 1.15f, close_button_ink(self, close_hot));
                const bool active = algui_dock_window_active(alg_widget_window(self));
                const alg_color acc = alg_widget_style_color(self, ALGUI_STYLE_DOCK_TAB_ACCENT,
                                                             {124, 110, 230, 255}, ALG_STYLE_ANY_STATE);
                const alg_color border_c = d.snap_locked ? (acc.a ? acc : alg_color{124, 110, 230, 255})
                                                         : dock_border_color(self, active);
                if (border_c.a && d.tree.rect.w > 2.f && d.tree.rect.h > 2.f) {
                    const float sw = d.snap_locked ? 1.5f : 1.0f;
                    const float half = sw * 0.5f;
                    const alg_rect fr{d.tree.rect.x + half, d.tree.rect.y + half,
                                      d.tree.rect.w - sw, d.tree.rect.h - sw};
                    alg_canvas_stroke_round_rect(info->canvas, &fr, 5.5f, border_c, sw);
                }
            } else {
                alg_canvas_fill_rect(info->canvas, &close, caption_background(self, false));
                if (close_hot && close.w > 6.f && close.h > 6.f) {
                    const alg_rect cpill{close.x + 3.f, close.y + 3.f, close.w - 6.f, close.h - 6.f};
                    alg_canvas_fill_round_rect(info->canvas, &cpill, 4.f, close_button_bg(self, true));
                }
                draw_fluent_cross(info->canvas, close.x + close.w * 0.5f, close.y + close.h * 0.5f,
                                  3.8f, 1.15f, close_button_ink(self, close_hot));
                const bool active = algui_dock_window_active(alg_widget_window(self));
                const alg_color border_c = dock_border_color(self, active);
                if (border_c.a && d.tree.rect.w > 1.f && d.tree.rect.h > 1.f) {
                    const alg_rect fr{d.tree.rect.x + 0.5f, d.tree.rect.y + 0.5f,
                                      d.tree.rect.w - 1.f, d.tree.rect.h - 1.f};
                    alg_canvas_stroke_rect(info->canvas, &fr, border_c, 1.f);
                }
            }
        }
        return 1;
    }
    if (event == ALG_WE_KEY_DOWN && info->key == ALG_KEY_ESCAPE && (drag.body || drag.splitter)) {
        if (d.home) {
            finish_foreign(self, d, false);
            if (drag.started) algui_dock_move_window(alg_widget_window(self), drag.window_origin);
        }
        finish(self, d, false);
        return 1;
    }
    if (event != ALG_WE_POINTER_MOVE && event != ALG_WE_POINTER_DOWN &&
        event != ALG_WE_POINTER_UP && event != ALG_WE_CURSOR_QUERY) return 0;
    if (event == ALG_WE_POINTER_MOVE && !drag.body && !drag.splitter) {
        const auto bounds = alg_widget_get_bounds(self);
        if (auto* n = at(d.tree, bounds.x + info->x, bounds.y + info->y);
            d.pressed_caption || (n && (grip_only(*n) || (d.home && strip_height(*n) > 0)))) alg_widget_invalidate(self);
        return 0;
    }
    const auto bounds = alg_widget_get_bounds(self);
    const float x = bounds.x + info->x, y = bounds.y + info->y;
    if (event == ALG_WE_POINTER_UP && d.pressed_caption) {
        auto body = d.pressed_caption;
        d.pressed_caption = 0;
        Node* node = group(d.tree, body);
        if (!node || node->selected != body) return 1;
        const auto button = d.home ? floating_close_rect(self, d) : caption_button(node->rect, d.pressed_pin);
        if (!contains(button, x, y)) return 1;
        if (d.home) alg_window_request_close(alg_widget_window(self));
        else if (d.pressed_pin) unpin(self, d, *node);
        else algui_dock_set_pane_visible(self, body, 0);
        return 1;
    }
    if (event == ALG_WE_CURSOR_QUERY) {
        Node* n = drag.splitter ? drag.splitter : at(d.tree, x, y);
        const bool compact_fl = d.home != 0 && compact_toolbar_float(self);
        if ((drag.body && toolbar_height(drag.body) > 0) ||
            (n && (grip_only(*n) || (d.home && strip_height(*n) > 0)) &&
             contains(toolbar_grip(*n, d.home != 0, compact_fl), x, y))) return ALG_CURSOR_SIZE_ALL;
        if (n && !n->children.empty() && !fixed_divider(*n)) return n->horizontal ? ALG_CURSOR_SIZE_WE : ALG_CURSOR_SIZE_NS;
        return -1;
    }
    if (event == ALG_WE_POINTER_DOWN) {
        d.pressed_caption = 0;
        if (d.home) finish_foreign(self, d, false);
        finish(self, d, false); // recover from a pointer sequence interrupted by the platform
        arrange(self, d);
        if (d.home && contains(floating_close_rect(self, d), x, y)) {
            d.pressed_caption = d.tree.selected;
            d.pressed_pin = false;
            return 1;
        }
        if (auto badge = badge_at(d, x, y)) {
            open_flyout(self, d, badge, true);
            return 1;
        }
        collapse_flyout(self, d);
        Node* n = at(d.tree, x, y);
        if (!n) return 0;
        if (!d.home && has_tools(*n)) {
            for (bool pin : {true, false}) {
                if (contains(caption_button(n->rect, pin), x, y)) {
                    d.pressed_caption = n->selected;
                    d.pressed_pin = pin;
                    return 1;
                }
            }
        }
        if (!n->children.empty()) {
            if (fixed_divider(*n)) return 0;
            drag.splitter = n;
            drag.initial_fraction = n->fraction;
            const auto& first = n->children.front().rect;
            drag.first_size = n->horizontal ? first.w : first.h;
        } else {
            const bool compact_fl = d.home != 0 && compact_toolbar_float(self);
            if (d.home && strip_height(*n) > 0 && contains(toolbar_grip(*n, true, compact_fl), x, y))
                drag.body = n->selected;
            for (size_t i = 0; i < n->tabs.size(); ++i)
                if (contains(tab_rect(self, *n, i, d.home != 0), x, y)) { drag.body = n->tabs[i].body; break; }
            if (!drag.body && use_bottom_tabs(self, *n, d.home != 0) &&
                contains(caption_rect(*n, d.home != 0), x, y)) {
                drag.body = n->selected;
            }
            if (!drag.body) return 0;
            if (toolbar_height(drag.body) > 0.f) {
                const alg_rect p = toolbar_panel(*n, d.home != 0);
                drag.grab_offset_x = std::clamp(x - p.x, 6.f, 24.f);
                drag.grab_offset_y = std::clamp(y - p.y, 4.f, std::max(4.f, p.h - 4.f));
            }
        }
        drag.start_x = x;
        drag.start_y = y;
        if (d.home) drag.window_origin = algui_dock_client_to_screen(alg_widget_window(self), {});
        drag.focus = alg_window_focused_widget(alg_widget_window(self));
        remember_focus(d.tree, drag.focus);
        alg_widget_set_focus(self); // owns Esc throughout this pointer sequence
        return 1;
    }
    if (!drag.body && !drag.splitter) return 0;
    if (drag.splitter) {
        Node& n = *drag.splitter;
        const float space = (n.horizontal ? n.rect.w : n.rect.h) - kDivider;
        if (space > 0) {
            const float delta = n.horizontal ? x - drag.start_x : y - drag.start_y;
            const float min = std::min(0.5f, kMinPane / space);
            n.fraction = std::clamp((drag.first_size + delta) / space, min, 1.f - min);
            arrange(self, d);
        }
    } else if (d.home) {
        drag.started = drag.started || std::abs(x - drag.start_x) > 4 ||
                       std::abs(y - drag.start_y) > 4;
        const auto screen = algui_dock_client_to_screen(alg_widget_window(self), {x, y});
        if (drag.started) move_satellite(self, d, screen);
        if (event == ALG_WE_POINTER_UP && finish_foreign(self, d, drag.started)) {
            d.drag = {};
            return 1;
        }
    } else {
        const bool is_tb = toolbar_height(drag.body) > 0.f;
        if (!drag.overlay && (std::abs(x - drag.start_x) > 4 || std::abs(y - drag.start_y) > 4)) {
            drag.overlay = alg_widget_create_ex(self, kGuidesClass, &bounds);
            if (drag.overlay && !is_tb) {
                alg_spring_init(&d.liquid.compass, 0.65f, 0.18f, 0.82f);
                alg_spring_set_target(&d.liquid.compass, 1.0f);
                request_dock_anim(self, d);
            }
        }
        if (drag.overlay) {
            auto* original = group(d.tree, drag.body);
            bool should_detach = false;
            if (original) {
                if (is_tb) {
                    float bt = original->rect.y, bb = original->rect.y + original->rect.h;
                    toolbar_band_y_range(d.tree, bt, bb);
                    should_detach = y < bt - kToolbarDetachHysteresis ||
                                    y > bb + kToolbarDetachHysteresis ||
                                    x < d.tree.rect.x - kToolbarDetachHysteresis ||
                                    x > d.tree.rect.x + d.tree.rect.w + kToolbarDetachHysteresis;
                } else {
                    should_detach = !contains(original->rect, x, y);
                }
            }
            if (should_detach) {
                const auto screen = algui_dock_client_to_screen(alg_widget_window(self), {x, y});
                if (auto satellite = float_pane(self, d, drag.body, screen)) {
                    auto* floated = dock_of(satellite);
                    floated->drag.body = drag.body;
                    floated->drag.started = true;
                    finish(self, d, false);
                    if (event == ALG_WE_POINTER_UP) {
                        floated->layout_before_detach.reset();
                        algui_dock_activate_window(alg_widget_window(satellite));
                        select_tab(satellite, *floated, floated->drag.body);
                        floated->drag = {};
                    } else {
                        d.captured_float = satellite;
                        alg_widget_set_focus(self);
                        move_satellite(satellite, *floated, screen);
                    }
                    return 1;
                }
            }
            track(self, d, x, y);
        }
    }
    if (event == ALG_WE_POINTER_UP) finish(self, d, true);
    alg_widget_invalidate(self);
    return 1;
}
} // namespace

alg_widget ALG_CALL algui_dock_create(alg_widget parent, const alg_rect* rect) {
    return alg_widget_create_ex(parent, ALGUI_CLASS_DOCK_PANE, rect);
}

alg_widget ALG_CALL algui_dock_add(alg_widget host, const char* title, alg_widget relative, int32_t side) {
    Dock* d = dock_of(host);
    if (!d || !valid_side(side)) return 0;
    finish(host, *d, false);
    Node* dest = relative ? group(d->tree, relative) : &d->tree;
    if (!dest || (side == ALGUI_DOCK_CENTER && !dest->children.empty())) return 0;
    if (d->tree.tabs.empty() && d->tree.children.empty()) side = ALGUI_DOCK_CENTER;
    alg_rect empty{};
    alg_widget body = alg_container_create(host, &empty);
    if (!body) return 0;
    d->pane_order.push_back(body);
    alg_widget_set_text(body, title ? title : "");
    alg_widget_set_clip_children(body, 1);
    // Appending a tab to a live group keeps its editor visible and focused.
    // The caller can select the new tab once its contents have been created.
    auto previous = side == ALGUI_DOCK_CENTER ? dest->selected : 0;
    insert(*dest, {body, 0}, side);
    if (side != ALGUI_DOCK_CENTER && !dest->children.empty()) {
        const bool first = side == ALGUI_DOCK_LEFT || side == ALGUI_DOCK_TOP;
        const float share = std::clamp(alg_widget_style_number(host, "dock-new-pane-share",
            0.28f, ALG_STYLE_ANY_STATE), 0.f, 1.f);
        dest->fraction = first ? share : 1.f - share;
    }
    if (previous) dest->selected = previous;
    arrange(host, *d);
    alg_widget_invalidate(host);
    return body;
}

int32_t ALG_CALL algui_dock_select(alg_widget host, alg_widget body) {
    Dock* d = dock_of(host);
    if (!d || !group(d->tree, body)) return 0;
    finish(host, *d, false);
    remember_focus(d->tree, alg_window_focused_widget(alg_widget_window(host)));
    select_tab(host, *d, body);
    return 1;
}

alg_widget ALG_CALL algui_dock_selected(alg_widget host, alg_widget body) {
    Dock* d = dock_of(host);
    Node* n = d ? group(d->tree, body) : nullptr;
    return n ? n->selected : 0;
}

int32_t ALG_CALL algui_dock_set_pane_visible(alg_widget host, alg_widget body, int32_t visible) {
    Dock* d = dock_of(host);
    if (!d || !body || d->captured_float || d->drag.body || d->drag.splitter) return 0;
    if (const int handled = handle_auto_visibility(host, *d, body, visible != 0); handled >= 0)
        return handled;
    auto owner = alg_widget_parent(body);
    auto* source = dock_of(owner);
    if (source && source->home && (source->home == host || owner == host) && group(source->tree, body)) {
        auto window = alg_widget_window(owner);
        if (visible) {
            algui_dock_activate_window(window);
            select_tab(owner, *source, body);
        } else {
            leave_satellite(window, alg_widget_to_user(owner), true);
            if (source->tree.selected) return 0;
            algui_defer_window_close(window);
        }
        return 1;
    }
    if (owner != host) return 0;
    if (group(d->tree, body))
        return visible ? algui_dock_select(host, body) : park_docked(host, *d, body);
    if (visible) return restore_parked(host, *d, body);
    return std::any_of(d->parked.begin(), d->parked.end(),
        [body](const ParkedPane& entry) { return entry.tab.body == body; });
}

int32_t ALG_CALL algui_dock_pane_rect(alg_widget host, alg_widget body, alg_rect* out) {
    Dock* d = dock_of(host);
    if (d && body && body == d->flyout && out) {
        arrange(host, *d);
        *out = d->flyout_rect;
        return 1;
    }
    Node* n = d ? group(d->tree, body) : nullptr;
    if (!n || !out) return 0;
    arrange(host, *d);
    *out = n->rect;
    return 1;
}

int32_t ALG_CALL algui_dock_tab_rect(alg_widget host, alg_widget body, alg_rect* out) {
    Dock* d = dock_of(host);
    Node* n = d ? group(d->tree, body) : nullptr;
    if (!n || !out) return 0;
    arrange(host, *d);
    for (size_t i = 0; i < n->tabs.size(); ++i)
        if (n->tabs[i].body == body) { *out = tab_rect(host, *n, i, d->home != 0); return 1; }
    return 0;
}

int32_t ALG_CALL algui_dock_splitter_rect(alg_widget host, alg_widget body, alg_rect* out) {
    Dock* d = dock_of(host);
    if (!d || !out) return 0;
    Node* parent = nullptr;
    group(d->tree, body, &parent);
    if (!parent) return 0;
    arrange(host, *d);
    *out = parent->divider;
    return 1;
}

int32_t ALG_CALL algui_dock_indicator_rect(alg_widget host, int32_t side, int32_t outer, alg_rect* out) {
    Dock* d = dock_of(host);
    return d && out && guide(*d, side, outer != 0, *out);
}

int32_t ALG_CALL algui_dock_preview_rect(alg_widget host, alg_rect* out) {
    Dock* d = dock_of(host);
    if (!d || !out || !d->drag.proposal) return 0;
    layout(*d->drag.proposal, d->tree.rect, false, false, false, 0.f, false, dock_card_radius(host),
           nullptr, false, nullptr, toolbar_wrap_enabled(host));
    Node* n = group(*d->drag.proposal, d->drag.body);
    if (!n) return 0;
    *out = grip_only(*n) ? toolbar_panel(*n, false) : n->rect;
    return 1;
}

int32_t algui_dock_settle_self(alg_widget widget) {
    Dock* d = dock_of(widget);
    if (d == nullptr) return 0;
    arrange(widget, *d);
    return 1;
}

int32_t ALG_CALL algui_dock_set_pane_key(alg_widget host, alg_widget body, const char* key_utf8) {
    Dock* d = dock_of(host);
    if (!d || !body || !key_utf8 || !*key_utf8) return 0;
    d->pane_keys[body] = key_utf8;
    return 1;
}

#ifdef ALGUI_DOCK_HAVE_YYJSON

namespace {

std::string dock_pane_ref(const Dock& main, alg_widget body) {
    if (!body) return {};
    auto it = main.pane_keys.find(body);
    if (it != main.pane_keys.end() && !it->second.empty()) return it->second;
    const char* title = alg_widget_get_text(body);
    return title ? std::string(title) : std::string();
}

yyjson_mut_val* dock_write_node(yyjson_mut_doc* doc, const Dock& main, const Node& n) {
    yyjson_mut_val* obj = yyjson_mut_obj(doc);
    if (n.children.size() == 2) {
        yyjson_mut_obj_add_bool(doc, obj, "horizontal", n.horizontal);
        yyjson_mut_obj_add_real(doc, obj, "fraction", n.fraction);
        yyjson_mut_obj_add_val(doc, obj, "a", dock_write_node(doc, main, n.children[0]));
        yyjson_mut_obj_add_val(doc, obj, "b", dock_write_node(doc, main, n.children[1]));
        return obj;
    }
    yyjson_mut_val* tabs = yyjson_mut_arr(doc);
    for (const auto& tab : n.tabs) {
        const std::string key = dock_pane_ref(main, tab.body);
        if (!key.empty()) yyjson_mut_arr_add_strcpy(doc, tabs, key.c_str());
    }
    yyjson_mut_obj_add_val(doc, obj, "tabs", tabs);
    const std::string selected = dock_pane_ref(main, n.selected);
    if (!selected.empty()) yyjson_mut_obj_add_strcpy(doc, obj, "selected", selected.c_str());
    return obj;
}

yyjson_mut_val* dock_write_placement(yyjson_mut_doc* doc, const Dock& main, const Placement& p) {
    yyjson_mut_val* obj = yyjson_mut_obj(doc);
    yyjson_mut_obj_add_int(doc, obj, "side", p.side);
    yyjson_mut_obj_add_bool(doc, obj, "outer", p.outer);
    yyjson_mut_obj_add_real(doc, obj, "fraction", p.fraction);
    yyjson_mut_obj_add_int(doc, obj, "index", static_cast<int>(p.index));
    const std::string anchor = dock_pane_ref(main, p.anchor);
    yyjson_mut_obj_add_strcpy(doc, obj, "anchor", anchor.c_str());
    yyjson_mut_val* siblings = yyjson_mut_arr(doc);
    for (alg_widget peer : p.siblings) {
        const std::string key = dock_pane_ref(main, peer);
        if (!key.empty()) yyjson_mut_arr_add_strcpy(doc, siblings, key.c_str());
    }
    yyjson_mut_obj_add_val(doc, obj, "siblings", siblings);
    if (p.fallback_side != ALGUI_DOCK_CENTER) {
        yyjson_mut_obj_add_int(doc, obj, "fallbackSide", p.fallback_side);
        yyjson_mut_obj_add_bool(doc, obj, "fallbackOuter", p.fallback_outer);
        yyjson_mut_obj_add_real(doc, obj, "fallbackFraction", p.fallback_fraction);
        yyjson_mut_val* fsibs = yyjson_mut_arr(doc);
        for (alg_widget peer : p.fallback_siblings) {
            const std::string key = dock_pane_ref(main, peer);
            if (!key.empty()) yyjson_mut_arr_add_strcpy(doc, fsibs, key.c_str());
        }
        yyjson_mut_obj_add_val(doc, obj, "fallbackSiblings", fsibs);
    }
    return obj;
}

template <typename Fn>
void dock_for_each_tab(Node& n, Fn&& fn) {
    for (auto& tab : n.tabs) fn(tab);
    for (auto& child : n.children) dock_for_each_tab(child, fn);
}

}  // namespace

const char* ALG_CALL algui_dock_export_layout(alg_widget host) {
    Dock* d = dock_of(host);
    if (!d) return nullptr;
    yyjson_mut_doc* doc = yyjson_mut_doc_new(nullptr);
    if (!doc) return nullptr;
    yyjson_mut_val* root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    yyjson_mut_obj_add_int(doc, root, "version", 1);
    yyjson_mut_obj_add_val(doc, root, "root", dock_write_node(doc, *d, d->tree));

    yyjson_mut_val* parked = yyjson_mut_arr(doc);
    for (const auto& entry : d->parked) {
        yyjson_mut_val* item = yyjson_mut_obj(doc);
        const std::string key = dock_pane_ref(*d, entry.tab.body);
        if (key.empty()) continue;
        yyjson_mut_obj_add_strcpy(doc, item, "key", key.c_str());
        yyjson_mut_obj_add_val(doc, item, "placement", dock_write_placement(doc, *d, entry.placement));
        yyjson_mut_arr_add_val(parked, item);
    }
    yyjson_mut_obj_add_val(doc, root, "parked", parked);

    yyjson_mut_val* edge = yyjson_mut_arr(doc);
    for (const auto& tab : d->edge_tabs) {
        const std::string key = dock_pane_ref(*d, tab.body);
        if (key.empty()) continue;
        yyjson_mut_val* item = yyjson_mut_obj(doc);
        yyjson_mut_obj_add_strcpy(doc, item, "key", key.c_str());
        yyjson_mut_obj_add_int(doc, item, "side", tab.side);
        yyjson_mut_obj_add_real(doc, item, "extent", tab.extent);
        if (tab.group_id != 0u) yyjson_mut_obj_add_uint(doc, item, "group", tab.group_id);
        yyjson_mut_arr_add_val(edge, item);
    }
    yyjson_mut_obj_add_val(doc, root, "edgeTabs", edge);

    yyjson_mut_val* floats = yyjson_mut_arr(doc);
    for (alg_window window : d->floats) {
        auto host_it = d->float_hosts.find(window);
        if (host_it == d->float_hosts.end()) continue;
        Dock* sd = dock_of(host_it->second);
        if (!sd) continue;
        yyjson_mut_val* item = yyjson_mut_obj(doc);
        const alg_point origin = algui_dock_client_to_screen(window, {0, 0});
        const alg_size size = alg_window_client_size(window);
        yyjson_mut_obj_add_real(doc, item, "x", origin.x);
        yyjson_mut_obj_add_real(doc, item, "y", origin.y);
        yyjson_mut_obj_add_real(doc, item, "w", size.w);
        yyjson_mut_obj_add_real(doc, item, "h", size.h);
        yyjson_mut_obj_add_bool(doc, item, "compact", compact_toolbar_float(host_it->second));
        yyjson_mut_obj_add_val(doc, item, "tree", dock_write_node(doc, *d, sd->tree));
        yyjson_mut_obj_add_val(doc, item, "return", dock_write_placement(doc, *d, sd->return_slot));
        yyjson_mut_arr_add_val(floats, item);
    }
    yyjson_mut_obj_add_val(doc, root, "floats", floats);

    char* out = yyjson_mut_write(doc, 0, nullptr);
    d->layout_cache = out ? out : "";
    std::free(out);
    yyjson_mut_doc_free(doc);
    return d->layout_cache.empty() ? nullptr : d->layout_cache.c_str();
}

int32_t ALG_CALL algui_dock_import_layout(alg_widget host, const char* layout_utf8) {
    Dock* d = dock_of(host);
    if (!d || !layout_utf8 || !*layout_utf8) return 0;
    yyjson_doc* doc = yyjson_read(layout_utf8, std::strlen(layout_utf8), 0);
    if (!doc) return 0;
    yyjson_val* root = yyjson_doc_get_root(doc);
    yyjson_val* json_root = yyjson_is_obj(root) ? yyjson_obj_get(root, "root") : nullptr;
    if (!yyjson_is_obj(json_root)) {
        yyjson_doc_free(doc);
        return 0;
    }

    std::unordered_map<std::string, alg_widget> by_key;
    for (alg_widget body : d->pane_order) {
        const std::string key = dock_pane_ref(*d, body);
        if (!key.empty()) by_key.emplace(key, body);
        const char* title = alg_widget_get_text(body);
        if (title && *title) by_key.emplace(title, body);
    }
    auto resolve = [&](const char* key) -> alg_widget {
        if (!key || !*key) return 0;
        auto it = by_key.find(key);
        return it == by_key.end() ? 0 : it->second;
    };
    auto resolve_val = [&](yyjson_val* v) -> alg_widget {
        return yyjson_is_str(v) ? resolve(yyjson_get_str(v)) : 0;
    };

    std::unordered_map<alg_widget, bool> used;
    std::function<Node(yyjson_val*)> read_node = [&](yyjson_val* nv) -> Node {
        Node node;
        if (!yyjson_is_obj(nv)) return node;
        if (yyjson_val* tabs = yyjson_obj_get(nv, "tabs"); yyjson_is_arr(tabs)) {
            size_t idx = 0, max = 0;
            yyjson_val* tabv = nullptr;
            yyjson_arr_foreach(tabs, idx, max, tabv) {
                alg_widget body = resolve_val(tabv);
                if (!body || used.count(body)) continue;
                used[body] = true;
                node.tabs.push_back({body, 0});
            }
            if (!node.tabs.empty()) {
                alg_widget selected = resolve_val(yyjson_obj_get(nv, "selected"));
                if (!selected) selected = node.tabs.front().body;
                node.selected = selected;
                bool exists = false;
                for (const auto& tab : node.tabs) if (tab.body == selected) exists = true;
                if (!exists) node.selected = node.tabs.front().body;
            }
            return node;
        }
        if (yyjson_val* hv = yyjson_obj_get(nv, "horizontal"); yyjson_is_bool(hv))
            node.horizontal = yyjson_get_bool(hv);
        if (yyjson_val* fv = yyjson_obj_get(nv, "fraction"); yyjson_is_num(fv))
            node.fraction = std::clamp(static_cast<float>(yyjson_get_num(fv)), 0.02f, 0.98f);
        Node a = read_node(yyjson_obj_get(nv, "a"));
        Node b = read_node(yyjson_obj_get(nv, "b"));
        const bool va = !a.tabs.empty() || a.children.size() == 2;
        const bool vb = !b.tabs.empty() || b.children.size() == 2;
        if (va && vb) {
            node.children.push_back(std::move(a));
            node.children.push_back(std::move(b));
            return node;
        }
        if (va) return a;
        if (vb) return b;
        return {};
    };
    std::function<Placement(yyjson_val*)> read_placement = [&](yyjson_val* pv) -> Placement {
        Placement p;
        if (!yyjson_is_obj(pv)) return p;
        if (yyjson_val* v = yyjson_obj_get(pv, "side"); yyjson_is_num(v))
            p.side = std::clamp(static_cast<int>(yyjson_get_num(v)), 0, 4);
        if (yyjson_val* v = yyjson_obj_get(pv, "outer"); yyjson_is_bool(v))
            p.outer = yyjson_get_bool(v);
        if (yyjson_val* v = yyjson_obj_get(pv, "fraction"); yyjson_is_num(v))
            p.fraction = std::clamp(static_cast<float>(yyjson_get_num(v)), 0.02f, 0.98f);
        if (yyjson_val* v = yyjson_obj_get(pv, "index"); yyjson_is_num(v))
            p.index = static_cast<size_t>(std::max(0.0, yyjson_get_num(v)));
        p.anchor = resolve_val(yyjson_obj_get(pv, "anchor"));
        if (yyjson_val* sibs = yyjson_obj_get(pv, "siblings"); yyjson_is_arr(sibs)) {
            size_t idx = 0, max = 0;
            yyjson_val* sv = nullptr;
            yyjson_arr_foreach(sibs, idx, max, sv) {
                if (alg_widget peer = resolve_val(sv)) p.siblings.push_back(peer);
            }
        }
        if (!p.anchor && !p.siblings.empty()) p.anchor = p.siblings.front();
        if (yyjson_val* v = yyjson_obj_get(pv, "fallbackSide"); yyjson_is_num(v))
            p.fallback_side = std::clamp(static_cast<int>(yyjson_get_num(v)), 0, 4);
        if (yyjson_val* v = yyjson_obj_get(pv, "fallbackOuter"); yyjson_is_bool(v))
            p.fallback_outer = yyjson_get_bool(v);
        if (yyjson_val* v = yyjson_obj_get(pv, "fallbackFraction"); yyjson_is_num(v))
            p.fallback_fraction = std::clamp(static_cast<float>(yyjson_get_num(v)), 0.02f, 0.98f);
        if (yyjson_val* fsibs = yyjson_obj_get(pv, "fallbackSiblings"); yyjson_is_arr(fsibs)) {
            size_t idx = 0, max = 0;
            yyjson_val* sv = nullptr;
            yyjson_arr_foreach(fsibs, idx, max, sv) {
                if (alg_widget peer = resolve_val(sv)) p.fallback_siblings.push_back(peer);
            }
        }
        return p;
    };

    Node new_tree = read_node(json_root);
    if (new_tree.tabs.empty() && new_tree.children.size() != 2) {
        yyjson_doc_free(doc);
        return 0;
    }

    struct ParkedSpec { alg_widget body; Placement placement; };
    struct EdgeSpec { alg_widget body; int side; float extent; uint32_t group_id = 0; };
    struct FloatSpec { float x = 0, y = 0, w = 320, h = 240; bool compact = false; Node tree; Placement ret; };
    std::vector<ParkedSpec> parked_specs;
    std::vector<EdgeSpec> edge_specs;
    std::vector<FloatSpec> float_specs;

    if (yyjson_val* parked = yyjson_obj_get(root, "parked"); yyjson_is_arr(parked)) {
        size_t idx = 0, max = 0;
        yyjson_val* pv = nullptr;
        yyjson_arr_foreach(parked, idx, max, pv) {
            if (!yyjson_is_obj(pv)) continue;
            alg_widget body = resolve_val(yyjson_obj_get(pv, "key"));
            if (!body || used.count(body)) continue;
            used[body] = true;
            parked_specs.push_back({body, read_placement(yyjson_obj_get(pv, "placement"))});
        }
    }
    if (yyjson_val* edge = yyjson_obj_get(root, "edgeTabs"); yyjson_is_arr(edge)) {
        size_t idx = 0, max = 0;
        yyjson_val* ev = nullptr;
        yyjson_arr_foreach(edge, idx, max, ev) {
            if (!yyjson_is_obj(ev)) continue;
            alg_widget body = resolve_val(yyjson_obj_get(ev, "key"));
            if (!body) continue;
            EdgeSpec es{body, ALGUI_DOCK_LEFT, 280.0f, 0u};
            if (yyjson_val* v = yyjson_obj_get(ev, "side"); yyjson_is_num(v))
                es.side = std::clamp(static_cast<int>(yyjson_get_num(v)), 1, 4);
            if (yyjson_val* v = yyjson_obj_get(ev, "extent"); yyjson_is_num(v))
                es.extent = std::clamp(static_cast<float>(yyjson_get_num(v)), 80.0f, 4096.0f);
            if (yyjson_val* v = yyjson_obj_get(ev, "group"); yyjson_is_num(v))
                es.group_id = static_cast<uint32_t>(std::max(0.0, yyjson_get_num(v)));
            edge_specs.push_back(es);
        }
    }
    if (yyjson_val* floats = yyjson_obj_get(root, "floats"); yyjson_is_arr(floats)) {
        size_t idx = 0, max = 0;
        yyjson_val* fv = nullptr;
        yyjson_arr_foreach(floats, idx, max, fv) {
            if (!yyjson_is_obj(fv)) continue;
            FloatSpec fs;
            if (yyjson_val* v = yyjson_obj_get(fv, "x"); yyjson_is_num(v)) fs.x = static_cast<float>(yyjson_get_num(v));
            if (yyjson_val* v = yyjson_obj_get(fv, "y"); yyjson_is_num(v)) fs.y = static_cast<float>(yyjson_get_num(v));
            if (yyjson_val* v = yyjson_obj_get(fv, "w"); yyjson_is_num(v)) fs.w = static_cast<float>(yyjson_get_num(v));
            if (yyjson_val* v = yyjson_obj_get(fv, "h"); yyjson_is_num(v)) fs.h = static_cast<float>(yyjson_get_num(v));
            if (yyjson_val* v = yyjson_obj_get(fv, "compact"); yyjson_is_bool(v)) fs.compact = yyjson_get_bool(v);
            fs.tree = read_node(yyjson_obj_get(fv, "tree"));
            fs.ret = read_placement(yyjson_obj_get(fv, "return"));
            if (!fs.tree.tabs.empty() || fs.tree.children.size() == 2) float_specs.push_back(std::move(fs));
        }
    }
    yyjson_doc_free(doc);

    // 1) 回收现有浮动窗口并把所有停靠面板放回主宿主，随后整体重建布局
    if (d->flyout) collapse_flyout(host, *d);
    for (alg_window window : d->floats) {
        auto hit = d->float_hosts.find(window);
        if (hit != d->float_hosts.end()) {
            if (Dock* sd = dock_of(hit->second)) {
                dock_for_each_tab(sd->tree, [&](Tab& tab) {
                    algui_reparent_content(tab.body, host);
                    alg_widget_set_visible(tab.body, 1);
                });
                sd->tree = Node{};
                sd->parked.clear();
                sd->edge_tabs.clear();
            }
        }
        algui_defer_window_close(window);
    }
    d->floats.clear();
    d->float_hosts.clear();
    for (alg_widget body : d->pane_order) {
        if (alg_widget_parent(body) != host) algui_reparent_content(body, host);
        alg_widget_set_visible(body, 0);
    }
    d->tree = Node{};
    d->parked.clear();
    d->edge_tabs.clear();

    auto append_missing = [&](const Node& n) {
        Node* leaf = first_non_toolbar_leaf(d->tree);
        if (!leaf) {
            leaf = &d->tree;
            while (!leaf->children.empty()) leaf = &leaf->children.front();
        }
        Node copy = n;
        dock_for_each_tab(copy, [&](Tab& tab) {
            if (!used[tab.body]) return;
            bool exists = false;
            dock_for_each_tab(d->tree, [&](Tab& old) { if (old.body == tab.body) exists = true; });
            if (exists) return;
            leaf->tabs.push_back(tab);
            if (!leaf->selected) leaf->selected = tab.body;
            alg_widget_set_visible(tab.body, 1);
        });
    };

    d->tree = std::move(new_tree);
    dock_for_each_tab(d->tree, [&](Tab& tab) { alg_widget_set_visible(tab.body, 1); });
    for (const auto& ps : parked_specs) {
        d->parked.push_back({Tab{ps.body, 0}, ps.placement});
        alg_widget_set_visible(ps.body, 0);
    }
    uint32_t max_edge_gid = 0u;
    for (const auto& es : edge_specs) {
        d->edge_tabs.push_back({es.body, es.side, es.extent, es.group_id, {}});
        if (es.group_id > max_edge_gid) max_edge_gid = es.group_id;
    }
    d->next_edge_group_id = max_edge_gid + 1u;
    if (d->next_edge_group_id == 0u) d->next_edge_group_id = 1u;
    for (alg_widget body : d->pane_order) {
        if (!used[body]) {
            used[body] = true;
            Node one;
            one.tabs.push_back({body, 0});
            one.selected = body;
            append_missing(one);
        }
    }

    // 2) 重建浮动窗口（保持各自的几何、标签树与回归停靠位置）
    for (auto& fs : float_specs) {
        alg_widget first_body = 0;
        Node* first_leaf = &fs.tree;
        while (!first_leaf->children.empty()) first_leaf = &first_leaf->children.front();
        if (!first_leaf->tabs.empty()) first_body = first_leaf->tabs.front().body;
        if (!first_body) continue;
        const float tool_h = toolbar_height(first_body);
        const bool compact = fs.compact || (tool_h > 0.f && compact_toolbar_float(host));
        const std::string title_raw = alg_widget_get_text(first_body) ? alg_widget_get_text(first_body) : "";
        alg_window_desc desc{};
        desc.struct_size = sizeof(desc);
        desc.title_utf8 = title_raw.c_str();
        desc.width = static_cast<int>(std::clamp(fs.w, 120.0f, 4096.0f));
        desc.height = static_cast<int>(std::clamp(fs.h, 80.0f, 4096.0f));
        desc.flags = compact ? ALG_WINDOW_FRAMELESS : (ALG_WINDOW_RESIZABLE | ALG_WINDOW_FRAMELESS);
        alg_window floating = alg_window_create(alg_widget_engine(host), &desc);
        if (!floating) { append_missing(fs.tree); continue; }
        algui_dock_inherit_window_background(floating, alg_widget_window(host));
        const alg_rect bounds{0, 0, static_cast<float>(desc.width), static_cast<float>(desc.height)};
        alg_widget satellite = algui_dock_create(alg_window_root(floating), &bounds);
        Dock* sd = dock_of(satellite);
        if (!sd) { append_missing(fs.tree); algui_defer_window_close(floating); continue; }
        dock_for_each_tab(fs.tree, [&](Tab& tab) {
            algui_reparent_content(tab.body, satellite);
            alg_widget_set_visible(tab.body, 1);
        });
        dock_for_each_tab(fs.tree, [&](Tab& tab) {
            sync_satellite_style(host, satellite, tab.body);
        });
        sd->tree = std::move(fs.tree);
        sd->home = host;
        sd->return_slot = fs.ret;
        sd->layout_before_detach = d->tree;
        alg_widget_set_style_number(satellite, ALGUI_STYLE_FILL_PARENT, 1, ALG_STYLE_ANY_STATE);
        algui_dock_set_close_hook(floating, hide_on_close, alg_widget_to_user(satellite));
        alg_window_set_resize_border(floating, compact ? 0 : 5);
        d->floats.push_back(floating);
        d->float_hosts[floating] = satellite;
        algui_dock_move_window(floating, {fs.x, fs.y});
        algui_dock_show_drag_window(floating);
        arrange(satellite, *sd);
        alg_widget_invalidate(satellite);
    }

    arrange(host, *d);
    alg_widget_invalidate(host);
    return 1;
}

#else

const char* ALG_CALL algui_dock_export_layout(alg_widget) { return nullptr; }
int32_t ALG_CALL algui_dock_import_layout(alg_widget, const char*) { return 0; }

#endif

int32_t algui_dock_ctl_register_self(alg_engine engine) {
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = kGuidesClass;
    cls.proc = paint_guides;
    if (!alg_widget_class_register(engine, &cls)) return 0;
    cls.class_name_utf8 = kFlyoutClass;
    cls.flags = ALG_WCF_INTERACTIVE;
    cls.proc = flyout_proc;
    if (!alg_widget_class_register(engine, &cls)) return 0;
    cls.class_name_utf8 = ALGUI_CLASS_DOCK_PANE;
    cls.proc = dock_proc;
    cls.user_data_size = sizeof(Dock);
    return alg_widget_class_register(engine, &cls) ? 3 : 0;
}
