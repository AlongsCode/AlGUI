// 停靠面板（algui.dock_pane）的内部状态、几何结构与跨编译单元声明。
#pragma once

#include <algui/algui_dock.h>
#include <algui/algui_extras.h>
#include "../shared/widget_access.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace algui::dock_detail {

constexpr float kStrip = 22.f;
constexpr float kBottomTabs = 22.f;
constexpr float kDivider = 5.f;
constexpr float kMinPane = 48.f;
constexpr float kCaptionButton = 22.f;
constexpr float kGrip = 19.f;
constexpr float kToolbarCaption = 21.f;
constexpr float kCompactFloatPadX = 3.f;
constexpr float kCompactFloatPadY = 3.f;
constexpr float kCompactFloatGripW = 18.f;
constexpr float kCompactFloatCloseW = 22.f;
constexpr float kToolbarDetachHysteresis = 24.f;

constexpr char kGuidesClass[] = "algui.dock_guides";
constexpr char kFlyoutClass[] = "algui.dock_flyout";

struct Tab {
    alg_widget body = 0;
    alg_widget focus = 0;
};

// 叶子节点是页签组，分支节点总有两个子节点。用户控件始终挂在宿主下，
// 停靠树只调整布局关系而不移动控件树。
struct Node {
    std::vector<Node> children;
    std::vector<Tab> tabs;
    alg_widget selected = 0;
    bool horizontal = true;
    float fraction = 0.5f;
    alg_rect rect{};
    alg_rect divider{};
};

struct Drag {
    alg_widget body = 0;
    alg_widget foreign_host = 0;
    Node* splitter = nullptr;
    float start_x = 0.f;
    float start_y = 0.f;
    float initial_fraction = 0.f;
    float first_size = 0.f;
    float grab_offset_x = 12.f;
    float grab_offset_y = 12.f;
    alg_widget focus = 0;
    alg_widget overlay = 0;
    alg_widget local_target = 0;
    int side = -1;
    bool outer = false;
    bool started = false;
    bool toolbar_new_row = false;
    float seam_x = 0.f;
    float seam_y = 0.f;
    float seam_h = 0.f;
    float rail_x = 0.f;
    float rail_y = 0.f;
    float rail_w = 0.f;
    alg_point window_origin{};
    std::optional<Node> proposal;
};

struct Placement {
    alg_widget anchor = 0;
    std::vector<alg_widget> siblings;
    int side = ALGUI_DOCK_CENTER;
    bool outer = false;
    float fraction = 0.5f;
    size_t index = 0;
    // 外层停靠组分割快照：同组全部页签离开树后，仍可按原停靠边与比例恢复。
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
    alg_widget body = 0;
    int side = ALGUI_DOCK_LEFT;
    float extent = 0.f;
    uint32_t group_id = 0; // 非零表示由同一多页签停靠组一起收起，点图钉时整组一起钉回
    alg_rect badge{};
};

// 按面板句柄记录固定按钮的动画状态。
struct PinAnim {
    alg_widget body = 0;
    alg_spring drop{};        ///< 0 = 横向未钉/抬起，1 = 竖直钉入（带轻弹落地）
    alg_spring hover{};       ///< 0..1 悬停微抬与强调色微亮
    float ripple = 0.0f;      ///< 0..1 钉入瞬间扩散同心涟漪
    bool ripple_active = false;
    bool pinned_target = true;
};

// 邻近工具条平滑侧移让位弹簧（仅拖拽工具条时活跃，落位/取消即归零）。
struct ToolbarShiftAnim {
    alg_widget body = 0;
    alg_spring dx{};
};

// 浮动和停靠时的吸附动画状态。
struct LiquidSnapAnim {
    bool has_preview = false;
    bool preview_is_toolbar = false; ///< 淡出期间保留工具条轮廓
    bool preview_new_row = false;
    float seam_x = 0.0f;
    float seam_y = 0.0f;
    float seam_h = 0.0f;
    float rail_x = 0.0f;
    float rail_y = 0.0f;
    float rail_w = 0.0f;
    alg_spring px{};
    alg_spring py{};
    alg_spring pw{};
    alg_spring ph{};
    alg_spring attract{};            ///< 0..1 液态吸附强度
    alg_spring compass{};            ///< 0..1 中心引导罗盘浮现进度
    float cursor_x = 0.0f;
    float cursor_y = 0.0f;
    bool has_cursor = false;
    alg_widget settle_body = 0;      ///< 落位后边线微光脉冲目标
    bool settle_is_toolbar = false;
    float settle_t = 0.0f;           ///< 1.0 -> 0.0 线性衰减
};

struct Dock {
    std::vector<EdgeTab> edge_tabs;
    uint32_t next_edge_group_id = 1;
    alg_widget flyout = 0;
    alg_widget flyout_surface = 0;
    alg_widget hover_badge = 0;
    alg_widget focus_before_peek = 0;
    alg_widget pressed_caption = 0;
    bool pressed_pin = false;
    alg_widget hot_caption = 0;
    bool hot_pin = false;
    alg_widget hot_tab = 0;
    Node* hot_splitter = nullptr;
    float hover_ms = 0.f;
    float away_ms = 0.f;
    bool pending_hide = false;
    bool pending_open = false;
    alg_rect flyout_rect{};
    alg_rect flyout_visual_rect{};
    alg_rect flyout_work_rect{};
    int flyout_side = ALGUI_DOCK_LEFT;
    alg_spring flyout_slide{};       ///< 抽屉滑动进度，范围 0 到 1
    alg_spring flyout_pill_hover{};  ///< 抽屉拉条悬停进度，范围 0 到 1
    bool flyout_pill_hot = false;
    std::vector<PinAnim> pin_anims;
    std::vector<ToolbarShiftAnim> toolbar_shifts;
    LiquidSnapAnim liquid;
    bool anim_ticking = false;
    bool snap_locked = false;        ///< 浮动工具条处于磁吸命中状态时点亮边框反馈
    Node tree;
    algui_dock_arrange_fn arrange_cb = nullptr;
    void* arrange_user = nullptr;
    Drag drag;
    alg_widget home = 0;
    alg_widget captured_float = 0;
    Placement return_slot;
    std::vector<ParkedPane> parked;
    std::optional<Node> layout_before_detach;
    alg_widget focus_before_detach = 0;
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

inline Dock* dock_of(alg_widget host) {
    return static_cast<Dock*>(algui_instance_data_of_class(host, ALGUI_CLASS_DOCK_PANE));
}

inline bool contains(const alg_rect& r, float x, float y) {
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

inline bool valid_side(int side) {
    return side >= ALGUI_DOCK_CENTER && side <= ALGUI_DOCK_BOTTOM;
}

inline bool color_eq(alg_color a, alg_color b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

// --- dock_layout.cpp ---
void request_dock_anim(alg_widget host, Dock& d);
PinAnim* find_pin_anim(Dock& d, alg_widget body);
PinAnim& ensure_pin_anim(Dock& d, alg_widget body, bool pinned_now);
void trigger_pin_anim(alg_widget host, Dock& d, alg_widget body, bool to_pinned);
void sync_pin_hover(alg_widget host, Dock& d, alg_widget hot_body, bool is_pin);
void trigger_liquid_settle(alg_widget host, Dock& d, alg_widget body);
alg_rect flyout_pull_pill_rect(const alg_rect& vis, int side, float hover_t);

Node* group(Node& n, alg_widget body, Node** parent = nullptr);
Node* at(Node& n, float x, float y);
float toolbar_height(alg_widget body);
bool compact_toolbar_float(alg_widget host);
bool toolbar_wrap_enabled(alg_widget host);
float toolbar_h_gap(float card_radius);
float strip_height(const Node& n);
float toolbar_width(const Node& n, float h_gap = 1.f);
bool grip_only(const Node& n);
bool no_header(const Node& n, bool satellite);
float caption_height(const Node& n, bool satellite, bool compact_float = false);
bool fixed_divider(const Node& n);
bool has_tools(const Node& n);
alg_rect caption_button(alg_rect r, bool pin);
alg_rect toolbar_grip(const Node& n, bool satellite, bool compact_float = false);
alg_rect toolbar_panel(const Node& n, bool satellite);
alg_rect floating_close_rect(alg_widget host, const Dock& d);
float toolbar_shift_dx(const Dock* d, alg_widget body);
void clear_toolbar_shifts(Dock& d);
void collect_toolbar_leaves(const Node& n, std::vector<const Node*>& out);
void collect_toolbar_leaves_mut(Node& n, std::vector<Node*>& out);
float toolbar_row_gap(const Node& row);
float wrapped_toolbar_row_height(const Node& row, float avail_w, float h_gap, bool wrap);
alg_rect update_wrapped_subtree_bounds(Node& n);
alg_widget first_other_toolbar_in_row(const Node& row, alg_widget exclude);
bool toolbar_band_y_range(const Node& tree, float& out_top, float& out_bottom);
bool dock_tabs_bottom(alg_widget host);
float dock_card_radius(alg_widget host);
bool use_bottom_tabs(alg_widget host, const Node& n, bool satellite);
alg_rect caption_rect(const Node& n, bool satellite);
alg_rect bottom_strip_rect(alg_widget host, const Node& n, bool satellite);
std::vector<alg_rect> bottom_tab_rects(alg_widget host, const Node& n, bool satellite);
alg_rect tab_rect(alg_widget host, const Node& n, size_t i, bool satellite = false);
void size_content(alg_widget slot, alg_rect body);
float top_toolbar_band_height(const Node& tree, float avail_w, float avail_h, bool satellite,
                              float card_radius, bool wrap_toolbars = false);
void layout(Node& n, alg_rect rect, bool apply, bool satellite = false, bool after_toolbar = false,
            float frame_inset = 0.f, bool bottom_tabs = false, float card_radius = 0.f,
            const alg_rect* work_override = nullptr, bool compact_float = false,
            const Dock* shift_dock = nullptr, bool wrap_toolbars = false);
void arrange(alg_widget host, Dock& d);
void insert(Node& n, Tab tab, int side);
bool extract(Node& n, alg_widget body, Tab& extracted);

// --- dock_paint.cpp ---
alg_color dock_border_color(alg_widget host, bool active);
bool dock_has_frame_border(alg_widget host);
alg_color caption_background(alg_widget host, bool hot);
alg_color caption_ink(alg_widget host, bool active = false);
alg_color close_button_bg(alg_widget host, bool hot);
alg_color close_button_ink(alg_widget host, bool hot);
void draw_corner_card(alg_canvas* c, const alg_rect& box, float rad,
                      bool rtl, bool rtr, bool rbl, bool rbr,
                      alg_color fill, alg_color stroke, float sw = 1.f);
void paint_caption_buttons(alg_widget host, alg_canvas* c, alg_rect rect, bool pinned,
                           alg_widget body = 0, alg_color rest_bg = {0, 0, 0, 0}, bool fill_bg = true);
void paint_tabs(alg_widget host, alg_canvas* c, const Node& n, bool satellite);
void paint_edge_tabs(alg_widget host, alg_canvas* c, Dock& d);
int32_t ALG_CALL paint_guides(alg_widget self, int32_t event, const alg_widget_event_info* info, void*);

// --- dock_drag.cpp ---
alg_rect guide_rect(const alg_rect& box, int side, bool outer);
bool guide(Dock& d, int side, bool outer, alg_rect& rect);
void update_toolbar_shifts(alg_widget host, Dock& d);
void sync_liquid_preview(alg_widget host, Dock& d);
void propose(alg_widget host, Dock& d, int side, bool outer);
void track(alg_widget host, Dock& d, float x, float y);
void track_caption(alg_widget host, Dock& d, float x, float y);
void clear_foreign_drag(alg_widget home, Dock& target);
void leave_satellite(alg_window window, void* user, bool hide);
void hide_on_close(alg_window window, void* satellite);
bool sync_satellite_style(alg_widget host, alg_widget satellite, alg_widget body);
alg_widget float_pane(alg_widget host, Dock& source, alg_widget body, alg_point screen);
bool track_foreign(alg_widget satellite, Dock& source, alg_point screen);
bool finish_foreign(alg_widget satellite, Dock& source, bool accept);
void move_satellite(alg_widget satellite, Dock& source, alg_point screen);
void finish(alg_widget host, Dock& d, bool accept);

// --- dock_flyout.cpp ---
void remember_focus(Node& tree, alg_widget focused);
void select_tab(alg_widget host, Dock& d, alg_widget body);
alg_widget first_selected(Node& node);
void collect_panes(const Node& node, std::vector<alg_widget>& panes);
Node* surviving_sibling(Node& tree, const std::vector<alg_widget>& panes);
Node* first_non_toolbar_leaf(Node& node);
Node* workspace_root_below_toolbars(Node& root);
Placement placement_of(Node& tree, Node& node, Node* parent, alg_widget body);
void restore_slot(Node& tree, Tab pane, const Placement& placement, int edge_side_hint = ALGUI_DOCK_CENTER);
bool park_docked(alg_widget host, Dock& d, alg_widget body);
bool restore_parked(alg_widget host, Dock& d, alg_widget body, int edge_side_hint = ALGUI_DOCK_CENTER);
bool inside_pane(alg_widget pane, alg_widget w);
void collapse_flyout(alg_widget host, Dock& d);
int handle_auto_visibility(alg_widget host, Dock& d, alg_widget body, bool visible, bool pin_group = false);
bool unpin(alg_widget host, Dock& d, Node& node);
void open_flyout(alg_widget host, Dock& d, alg_widget body, bool focus);
alg_widget badge_at(Dock& d, float x, float y);
void update_hover(alg_widget host, Dock& d, float x, float y);
int32_t ALG_CALL flyout_proc(alg_widget self, int32_t event, const alg_widget_event_info* info, void*);

} // namespace algui::dock_detail
