#include <algui/algui.h>
#include "shared/control_proc.h"
#include <algui/algui_extras.h>

#include "extras_components.h"
#include "shared/extras_draw.h"
#include "shared/extras_util.h"
#include "shared/item_model.h"
#include "shared/popup_layer.h"
#include "shared/scroll_layer.h"
#include "shared/console_layer.h"
#include "shared/list_layer.h"
#include "shared/console_layer.h"
#include "shared/list_layer.h"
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

constexpr uint32_t kTreeMagic = 0x54524545u;   // 'TREE'
constexpr int32_t  kTreeMaxNodes = 1 << 22;    // id 表上限，防止异常输入把表撑爆

constexpr alg_color kTreeText   {23, 26, 33, 255};
constexpr alg_color kTreeDim    {160, 166, 176, 255};
constexpr alg_color kTreeHover  {238, 240, 248, 255};
constexpr alg_color kTreeSelect {226, 230, 250, 255};
constexpr alg_color kTreeLine   {196, 202, 212, 255};
constexpr alg_color kTreeStripe {250, 250, 252, 255};   ///< 隔行底色（默认极淡）
constexpr alg_color kTreeBoxFg  {82, 90, 106, 255};
constexpr alg_color kTreeCheckFg{79, 70, 229, 255};

// 节点图标可按展开和选中状态分别设置。
struct TreeIconSlots {
    alg_image normal =  0;
    alg_image expanded =  0;
    alg_image selected =  0;
};

struct TreeState {
    uint32_t magic = 0;
    alg_item_model model{};          ///< 外部模型副本（按 struct_size 截断）；row_count == nullptr = 平表
    int32_t  simple_rows = 0;        ///< 平表模式的根层条数
    int32_t  nid = 0;                ///< id 空间大小（0..nid-1）
    // 按 id 索引的三张表（库只持有"视图状态"，业务数据仍在调用方）
    std::vector<uint8_t> expanded;   ///< 1 bit/节点（用 byte 存，读起来直白）
    // 勾选状态为 0 时查询模型，1 和 2 分别表示显式取消和选中。
    std::vector<uint8_t> checked;
    std::vector<VisibleRow> visible; ///< 可见表：display → {kind, id, depth}
    std::vector<uint8_t> has_child;  ///< 缓存子节点状态，避免重复查询
    std::vector<int32_t> pos;        ///< id → 显示位；-1 = 不在可见表里（展开时要改）
    // 调用方给的per-node 附加信息
    std::vector<std::string> text;   ///< set_node_text 写进去的（空 = 走模型问）
    std::vector<int32_t> flags;      ///< ALGUI_TREE_NODE_*
    std::vector<void*> data;
    std::vector<TreeIconSlots> icons;   ///< 三档图标（常态/展开/选中），没设过的档是 nullptr
    // 选中 / 悬停 / 键盘
    int32_t sel = -1;
    int32_t lead = -1;               ///< 键盘停在哪一条（与 sel 同步，但 type-ahead 会先动它）
    int32_t hover = -1;
    std::string find_buf;            ///< type-ahead 前缀
    // 滚动（与列表/滚动区共用一份 Viewport）
    algui::extras::Viewport vp;
    float content_w = 0.0f;   ///< 可见行的总宽（缩进 + 槽位 + 文本）—— 横向滚动要用
    // 单帧内复用当前视口切片的模型文本（按 display - row_text_first 索引），供测宽和绘制使用。
    std::vector<std::string> row_text;
    std::vector<float>       row_text_w;
    int32_t                  row_text_first = 0;
    int32_t                  row_text_last = 0;
    bool                     row_text_dirty = true;
    bool                     content_w_dirty = true;
    float                    vp_last_body_w = -1.0f;
    float                    vp_last_body_h = -1.0f;
    float                    vp_last_y = -1.0f;
    float                    vp_last_row_h = -1.0f;
    int32_t                  update_depth = 0;
    bool                     pending_flatten = false;
    bool                     pending_invalidate = false;
    bool                     suppress_next_activate = false;
    int32_t picks = 0;               ///< 激活次数
    algui_tree_select_fn   on_select = nullptr;   void* select_user = nullptr;
    algui_tree_activate_fn on_activate = nullptr; void* activate_user = nullptr;
    algui_tree_activate_fn on_double_click = nullptr; void* double_click_user = nullptr;
    algui_tree_expand_fn   on_expand = nullptr;   void* expand_user = nullptr;
    algui_tree_draw_row_fn on_draw_row = nullptr; void* draw_user = nullptr;
    algui_tree_context_fn  on_context = nullptr;  void* context_user = nullptr;
};

void tree_clear(TreeState& s) {
    s.model = alg_item_model{};
    s.simple_rows = 0;
    s.nid = 0;
    s.expanded.clear();
    s.checked.clear();
    s.visible.clear();
    s.has_child.clear();
    s.pos.clear();
    s.text.clear();
    s.flags.clear();
    s.data.clear();
    s.icons.clear();
    s.sel = -1;
    s.lead = -1;
    s.hover = -1;
    s.vp.y = 0.0f;
    s.content_w = 0.0f;
    s.row_text.clear();
    s.row_text_w.clear();
    s.row_text_first = 0;
    s.row_text_last = 0;
    s.row_text_dirty = true;
    s.content_w_dirty = true;
    s.vp_last_body_w = -1.0f;
    s.vp_last_body_h = -1.0f;
    s.vp_last_y = -1.0f;
    s.vp_last_row_h = -1.0f;
    s.suppress_next_activate = false;
}

/// 库内这张按 id 索引的表能不能安全地写下标 id
bool tree_slot_ok(const TreeState& s, int32_t id) {
    return id >= 0 && id < kTreeMaxNodes && id < static_cast<int32_t>(s.flags.size());
}

// 稀疏节点编号可能超过容量上限，写入节点状态前必须检查编号。
void tree_set_slot(std::vector<uint8_t>& table, TreeState& s, int32_t id, uint8_t v) {
    if (tree_slot_ok(s, id)) table[static_cast<size_t>(id)] = v;
}

/// 遇到更大的节点编号时按几何倍数预留并扩容，避免逐节点递增写入退化为 O(N^2)。
void tree_reserve(TreeState& s, int32_t id) {
    if (id < 0 || id >= kTreeMaxNodes) return;
    const size_t need = static_cast<size_t>(id) + 1;
    if (s.expanded.size() < need) {
        if (s.expanded.capacity() < need) {
            const size_t cap = std::min<size_t>(
                static_cast<size_t>(kTreeMaxNodes),
                std::max<size_t>(need, std::max<size_t>(64u, s.expanded.capacity() * 2u)));
            s.expanded.reserve(cap);
            s.checked.reserve(cap);
            s.pos.reserve(cap);
            s.flags.reserve(cap);
            s.data.reserve(cap);
            s.icons.reserve(cap);
            s.text.reserve(cap);
            s.has_child.reserve(cap);
        }
        s.expanded.resize(need, 0);
        s.checked.resize(need, 0);
        s.pos.resize(need, -1);
        s.flags.resize(need, 0);
        s.data.resize(need, nullptr);
        s.icons.resize(need);
        s.text.resize(need);
        s.has_child.resize(need, 0);
    }
}

void tree_invalidate(alg_widget self, TreeState& s) {
    if (s.update_depth > 0) {
        s.pending_invalidate = true;
        return;
    }
    alg_widget_invalidate(self);
}

int32_t tree_children(alg_widget /*self*/, TreeState& s, int32_t id) {
    if (s.model.child_count != nullptr) {
        const int32_t n = s.model.child_count(s.model.user, id);
        return n > 0 ? n : 0;
    }
    return id == -1 ? s.nid : 0;              // 平表：根层 N 条，谁都没孩子
}

int32_t tree_child_at(alg_widget /*self*/, TreeState& s, int32_t id, int32_t index) {
    if (s.model.child_at == nullptr) return index;   // 平表：根层的第 index 条就是 id=index
    return s.model.child_at(s.model.user, id, index);
}

int32_t tree_count(alg_widget /*self*/, TreeState& s) {
    if (s.model.row_count != nullptr) {
        const int32_t n = s.model.row_count(s.model.user);
        return n > 0 ? n : 0;
    }
    return s.simple_rows;
}

alg_image tree_icon_of(TreeState& s, int32_t id);   // 下面定义（tree_slots 要用）

/// 禁用的节点仍可见，仅跳过隐藏节点。
bool tree_row_shown(TreeState& s, int32_t id) {
    if (id < 0) return false;
    const int32_t f = (id < static_cast<int32_t>(s.flags.size())) ? s.flags[static_cast<size_t>(id)] : 0;
    return (f & ALGUI_TREE_NODE_HIDDEN) == 0;
}

/// 跳过折叠子树，同时缓存展开状态和子节点信息。
void tree_visit(alg_widget self, TreeState& s, int32_t parent, int32_t depth,
                std::vector<VisibleRow>& out) {
    const int32_t n = tree_children(self, s, parent);
    for (int32_t k = 0; k < n; ++k) {
        const int32_t id = tree_child_at(self, s, parent, k);
        if (id < 0) continue;
        tree_reserve(s, id);
        if (!tree_row_shown(s, id)) continue;
        const int32_t kids = tree_children(self, s, id);
        if (tree_slot_ok(s, id)) s.has_child[static_cast<size_t>(id)] = kids > 0 ? 1 : 0;
        out.push_back(VisibleRow{0, id, -1, depth});
        const bool open = id < static_cast<int32_t>(s.expanded.size()) &&
                          s.expanded[static_cast<size_t>(id)] != 0;
        if (kids > 0 && open) tree_visit(self, s, id, depth + 1, out);
    }
}

/// 仅在结构或展开状态改变时重建可见节点表。
void tree_flatten(alg_widget self, TreeState& s) {
    s.visible.clear();
    std::fill(s.pos.begin(), s.pos.end(), -1);
    tree_visit(self, s, -1, 0, s.visible);
    for (int32_t d = 0; d < static_cast<int32_t>(s.visible.size()); ++d) {
        const int32_t id = s.visible[static_cast<size_t>(d)].id;
        tree_reserve(s, id);
        if (id >= 0 && id < static_cast<int32_t>(s.pos.size())) s.pos[static_cast<size_t>(id)] = d;
    }
    s.row_text_first = 0;
    s.row_text_last = 0;
    s.row_text_dirty = true;      // 可见集变了 → 每帧文本缓存要重取
    s.content_w_dirty = true;
}

void tree_schedule_flatten(alg_widget self, TreeState& s) {
    if (s.update_depth > 0) {
        s.pending_flatten = true;
        s.pending_invalidate = true;
        return;
    }
    tree_flatten(self, s);
    alg_widget_invalidate(self);
}

int32_t tree_display_of(TreeState& s, int32_t id) {
    if (id < 0 || id >= static_cast<int32_t>(s.pos.size())) return -1;
    return s.pos[static_cast<size_t>(id)];
}

int32_t tree_id_at(TreeState& s, int32_t display) {
    if (display < 0 || display >= static_cast<int32_t>(s.visible.size())) return -1;
    return s.visible[static_cast<size_t>(display)].id;
}

int32_t tree_depth_at(TreeState& s, int32_t id) {
    const int32_t d = tree_display_of(s, id);
    return d >= 0 ? s.visible[static_cast<size_t>(d)].depth : -1;
}

/// 节点文字：先看调用方有没有 set 过（set_node_text），再问模型，最后空串
const std::string& tree_text_of(alg_widget /*self*/, TreeState& s, int32_t id) {
    static const std::string kEmpty;
    if (id < 0) return kEmpty;
    tree_reserve(s, id);
    if (tree_slot_ok(s, id) && !s.text[static_cast<size_t>(id)].empty()) {
        return s.text[static_cast<size_t>(id)];
    }
    if (s.model.row_count == nullptr) return kEmpty;         // 平表：只能靠 set_node_text
    if (s.model.cell_text == nullptr) return kEmpty;
    std::string& slot = s.text[static_cast<size_t>(id)];
    const int32_t need = s.model.cell_text(s.model.user, id, 0, nullptr, 0);
    if (need <= 0) return kEmpty;
    slot.resize(static_cast<size_t>(need) + 1);
    s.model.cell_text(s.model.user, id, 0, &slot[0], need + 1);
    slot.resize(static_cast<size_t>(need));
    return slot;
}

int32_t tree_flags_of(TreeState& s, int32_t id) {
    if (id < 0 || id >= static_cast<int32_t>(s.flags.size())) return 0;
    return s.flags[static_cast<size_t>(id)];
}

/// 某一档槽里存了什么（NULL = 这一档没设过）。越界/负 id 一律 nullptr。
alg_image tree_icon_slot(TreeState& s, int32_t id, int32_t state) {
    if (id < 0 || id >= static_cast<int32_t>(s.icons.size())) return 0;
    const TreeIconSlots& slot = s.icons[static_cast<size_t>(id)];
    if (state == ALGUI_TREE_ICON_EXPANDED) return slot.expanded;
    if (state == ALGUI_TREE_ICON_SELECTED) return slot.selected;
    return slot.normal;
}

/// 模型的图标（与列表的图标列同一个回调；库不拥有图）
alg_image tree_icon_model(TreeState& s, int32_t id) {
    if (s.model.cell_icon == 0) return 0;
    return s.model.cell_icon(s.model.user, id, 0);
}

/// 某一档该画哪张：这一档没设过就落到常态档，常态档也没有才问模型。
/// 对外就是这个语义 —— 可以问"选中时会变成哪张"而不必真的先选中它。
alg_image tree_icon_state_of(TreeState& s, int32_t id, int32_t state) {
    if (id < 0) return 0;
    if (alg_image img = tree_icon_slot(s, id, state)) return img;
    if (alg_image img = tree_icon_slot(s, id, ALGUI_TREE_ICON_NORMAL)) return img;
    return tree_icon_model(s, id);
}

// 图标优先级依次为选中、展开和默认。
alg_image tree_icon_of(TreeState& s, int32_t id) {
    if (id < 0) return 0;
    if (s.sel == id) {
        if (alg_image img = tree_icon_slot(s, id, ALGUI_TREE_ICON_SELECTED)) return img;
    }
    if (id < static_cast<int32_t>(s.expanded.size()) &&
        s.expanded[static_cast<size_t>(id)] != 0) {
        if (alg_image img = tree_icon_slot(s, id, ALGUI_TREE_ICON_EXPANDED)) return img;
    }
    if (alg_image img = tree_icon_slot(s, id, ALGUI_TREE_ICON_NORMAL)) return img;
    return tree_icon_model(s, id);
}

bool tree_selectable(TreeState& s, int32_t id) {
    return (tree_flags_of(s, id) & ALGUI_TREE_NODE_DISABLED) == 0;
}

float tree_row_h(alg_widget self) {
    return style_num(self, ALGUI_STYLE_TREE_ROW_H, 24.0f);
}
float tree_indent(alg_widget self) {
    return style_num(self, ALGUI_STYLE_TREE_INDENT, 18.0f);
}
float tree_box_size(alg_widget self) {
    return style_num(self, ALGUI_STYLE_TREE_BOX, 16.0f);
}
float tree_check_size(alg_widget self) {
    return style_num(self, ALGUI_STYLE_TREE_CHECK_BOX, 16.0f);
}
bool tree_lines_on(alg_widget self) {
    return style_num(self, ALGUI_STYLE_TREE_LINES, 1.0f) != 0.0f;
}
bool tree_root_buttons_on(alg_widget self) {
    return style_num(self, "tree-root-buttons", 1.0f) != 0.0f;
}

/// 用绘制时的文本样式测量宽度。
/// 前置声明在下面：tree_slots 要它、它又要 tree_text_of，单翻译单元里先见名字。
float tree_text_width(alg_widget self, TreeState& s, int32_t id);
float tree_measure_content_w(alg_widget self, TreeState& s);
void tree_rebuild_row_text(alg_widget self, TreeState& s);

float tree_content_h(alg_widget self, TreeState& s) {
    return static_cast<float>(s.visible.size()) * tree_row_h(self);
}

/// 第 display 条在内容坐标里的顶边
float tree_row_top(alg_widget self, int32_t display) {
    return static_cast<float>(display) * tree_row_h(self);
}

/// 视口同步（绘制 / 命中 / 滚轮 / 光标 / 箭头重复都走这一处，免得五份各写一遍漂掉）
void tree_sync_vp(alg_widget self, TreeState& s, const alg_rect& body, bool fast_hit = false) {
    if (fast_hit && !s.row_text_dirty && !s.content_w_dirty &&
        body.w == s.vp_last_body_w && body.h == s.vp_last_body_h &&
        s.vp.y == s.vp_last_y && s.vp_last_row_h > 0.0f) {
        return;
    }
    vp_style(self, s.vp);
    const float row_h = tree_row_h(self);
    if (row_h != s.vp_last_row_h || body.w != s.vp_last_body_w || body.h != s.vp_last_body_h) {
        s.content_w_dirty = true;
    }
    const float content_h = static_cast<float>(s.visible.size()) * row_h;
    s.vp.set_view(body.w, body.h);
    s.vp.set_content(s.content_w > body.w ? s.content_w : body.w, content_h);
    s.vp.clamp();
    // 检查当前视口切片是否已被行文本缓存覆盖（滚动/ensure_visible/窗口缩放后自动补取当前视口内行）
    const int32_t n = static_cast<int32_t>(s.visible.size());
    int32_t want_first = 0, want_last = n;
    if (row_h > 0.0f && n > 0) {
        want_first = static_cast<int32_t>(std::floor(s.vp.y / row_h));
        if (want_first < 0) want_first = 0;
        want_last = want_first + static_cast<int32_t>(body.h / row_h) + 2;
        if (want_last > n) want_last = n;
    }
    const bool slice_miss = (want_first < want_last) &&
                            (want_first < s.row_text_first || want_last > s.row_text_last);
    // 有水平滚动条时，仅根据可见行的最右边界计算内容宽度。
    if (s.row_text_dirty || slice_miss) tree_rebuild_row_text(self, s);
    if (s.content_w_dirty) {
        s.content_w = tree_measure_content_w(self, s);
        s.content_w_dirty = false;
    }
    s.vp.set_content(s.content_w > body.w ? s.content_w : body.w, content_h);
    s.vp.clamp();
    s.vp_last_body_w = body.w;
    s.vp_last_body_h = body.h;
    s.vp_last_y = s.vp.y;
    s.vp_last_row_h = row_h;
}

// 行矩形使用窗口坐标，绘制和命中共用。
alg_rect tree_row_rect_window(alg_widget self, TreeState& s, int32_t display) {
    const alg_rect body = alg_widget_get_bounds(self);
    return alg_rect{body.x, body.y + tree_row_top(self, display) - s.vp.y, body.w,
                    tree_row_h(self)};
}

struct TreeSlots {
    alg_rect box{};      ///< 加减框（没有孩子时 w = 0）
    alg_rect check{};    ///< 复选框（没有勾选框时 w = 0）
    alg_rect icon{};     ///< 图标（没有图标时 w = 0）
    alg_rect text{};     ///< 文本
};

TreeSlots tree_slots(alg_widget self, TreeState& s, int32_t display) {
    TreeSlots out;
    const alg_rect body = alg_widget_get_bounds(self);
    if (display < 0) return out;
    const VisibleRow& e = s.visible[static_cast<size_t>(display)];
    const float row_h = tree_row_h(self);
    const float y = body.y + tree_row_top(self, display) - s.vp.y;
    const float box = tree_box_size(self);
    const bool root_btns = tree_root_buttons_on(self);
    const bool show_box_slot = root_btns || e.depth > 0;
    const int32_t eff_depth = root_btns ? e.depth : std::max(0, e.depth - 1);
    const float indent = tree_indent(self) * static_cast<float>(eff_depth) + 4.0f;

    float x = body.x + indent - s.vp.x;      // 横向滚动：整行内容跟着左移
    const bool has_ch = e.id < static_cast<int32_t>(s.has_child.size()) &&
                        s.has_child[static_cast<size_t>(e.id)] != 0;
    if (show_box_slot) {
        if (has_ch) {
            out.box = alg_rect{x, y + (row_h - box) * 0.5f, box, box};
            x += box + 2.0f;
        } else if (!tree_lines_on(self)) {
            // 无连接线时，同层叶节点和文件夹保留等宽的展开槽。
            x += box + 2.0f;
        }
    }
    if ((tree_flags_of(s, e.id) & ALGUI_TREE_NODE_CHECK) != 0) {
        const float cs = tree_check_size(self);
        out.check = alg_rect{x, y + (row_h - cs) * 0.5f, cs, cs};
        x += cs + 5.0f;
    }
    // 图标槽（与列表的图标列同一套取图方式：模型给句柄，库不拥有图）
    if (alg_image icon = tree_icon_of(s, e.id)) {
        const float side = std::clamp(row_h - 6.0f, 12.0f, 16.0f);
        if (side > 4.0f) {
            out.icon = alg_rect{x, y + (row_h - side) * 0.5f, side, side};
            x += side + 4.0f;
        }
    }
    out.text = alg_rect{x, y, body.x + body.w - x - 6.0f, row_h};
    if (out.text.w < 0.0f) out.text.w = 0.0f;
    return out;
}

/// 重建当前视口切片的文本缓存（仅分配可见窗口大小，避免滚动时 O(N) 清零/扩容）。
void tree_rebuild_row_text(alg_widget self, TreeState& s) {
    const int32_t n = static_cast<int32_t>(s.visible.size());
    alg_window win = alg_widget_window(self);
    const alg_rect body = alg_widget_get_bounds(self);
    const float row_h = tree_row_h(self);
    int32_t first = 0, last = n;
    if (row_h > 0.0f && n > 0) {
        first = static_cast<int32_t>(std::floor(s.vp.y / row_h));
        if (first < 0) first = 0;
        last = first + static_cast<int32_t>(body.h / row_h) + 2;   // 上下各留一点余量
        if (last > n) last = n;
    }
    const size_t slice_n = (last > first) ? static_cast<size_t>(last - first) : 0u;
    s.row_text.resize(slice_n);
    s.row_text_w.assign(slice_n, 0.0f);
    for (int32_t d = first; d < last; ++d) {
        const size_t idx = static_cast<size_t>(d - first);
        s.row_text[idx] = tree_text_of(self, s, s.visible[static_cast<size_t>(d)].id);
        if (win != 0 && !s.row_text[idx].empty()) {
            s.row_text_w[idx] =
                alg_window_measure_text(win, self, s.row_text[idx].c_str(), 0.0f).w;
        }
    }
    s.row_text_first = first;
    s.row_text_last = last;
    s.row_text_dirty = false;
    s.content_w_dirty = true;
}

/// 绘制时从当前视口切片缓存读取文本。
const std::string& tree_row_text(TreeState& s, int32_t display) {
    static const std::string kEmpty;
    if (display < s.row_text_first || display >= s.row_text_last) return kEmpty;
    const size_t idx = static_cast<size_t>(display - s.row_text_first);
    if (idx >= s.row_text.size()) return kEmpty;
    return s.row_text[idx];
}

// 仅计算可见视口切片行宽（内容坐标系，与水平滚动偏移无关），避免遍历折叠或屏外子树。
float tree_measure_content_w(alg_widget self, TreeState& s) {
    float w = 0.0f;
    const alg_rect body = alg_widget_get_bounds(self);
    const int32_t vis_n = static_cast<int32_t>(s.visible.size());
    const int32_t first = std::clamp(s.row_text_first, 0, vis_n);
    const int32_t last = std::clamp(s.row_text_last, first, vis_n);
    for (int32_t d = first; d < last; ++d) {
        const size_t idx = static_cast<size_t>(d - s.row_text_first);
        if (idx >= s.row_text_w.size()) break;
        const TreeSlots sl = tree_slots(self, s, d);
        const float right = (sl.text.x - body.x + s.vp.x) + s.row_text_w[idx] + 8.0f;
        if (right > w) w = right;
    }
    return w;
}

float tree_text_width(alg_widget self, TreeState& s, int32_t id) {
    const std::string& t = tree_text_of(self, s, id);
    if (t.empty()) return 0.0f;
    alg_window win = alg_widget_window(self);
    if (win == 0) return 0.0f;
    return alg_window_measure_text(win, self, t.c_str(), 0.0f).w;
}

// 由局部坐标定位显示行，未命中时返回 -1。
int32_t tree_display_at(alg_widget self, TreeState& s, float lx, float ly) {
    const alg_rect body = alg_widget_get_bounds(self);
    if (lx < 0.0f || lx > body.w || ly < 0.0f || ly > body.h) return -1;
    const float row_h = tree_row_h(self);
    if (row_h <= 0.0f) return -1;
    const float content_y = ly + s.vp.y;    // 事件是局部坐标；只用来定位第几条
    const int32_t d = static_cast<int32_t>(content_y / row_h);
    if (d < 0 || d >= static_cast<int32_t>(s.visible.size())) return -1;
    return d;
}

// 区分展开按钮、复选框和行本身。
enum TreeHitPart { kTreeHitNone = 0, kTreeHitBox = 1, kTreeHitCheck = 2, kTreeHitRow = 3 };

int32_t tree_hit_part(alg_widget self, TreeState& s, float lx, float ly, int32_t* out_display) {
    const int32_t d = tree_display_at(self, s, lx, ly);
    if (out_display != nullptr) *out_display = d;
    if (d < 0) return kTreeHitNone;
    const TreeSlots sl = tree_slots(self, s, d);
    // 槽位是窗口坐标，事件是局部坐标 → 比之前先换算（少这一步就会"看得见点不动"）
    const alg_rect body = alg_widget_get_bounds(self);
    const float wx = lx + body.x;
    const float wy = ly + body.y;
    if (sl.box.w > 0.0f && algui::extras::vp_inside(sl.box, wx, wy)) return kTreeHitBox;
    if (sl.check.w > 0.0f && algui::extras::vp_inside(sl.check, wx, wy)) return kTreeHitCheck;
    return kTreeHitRow;
}

/// 把某条滚进视野（键盘导航与 ensure_visible 共用）
void tree_ensure_display(alg_widget self, TreeState& s, int32_t display) {
    const alg_rect body = alg_widget_get_bounds(self);
    tree_sync_vp(self, s, body);
    const float row_h = tree_row_h(self);
    s.vp.scroll_into_view(0.0f, tree_row_top(self, display), body.w, row_h, 0.0f);
}

/// 选中（sel 与 lead 一起动：键盘停在哪条、选中的就是哪条）
void tree_select_id(alg_widget self, TreeState& s, int32_t id) {
    if (s.sel == id) {
        s.lead = id;
        return;
    }
    s.sel = id;
    s.lead = id;
    if (s.on_select != nullptr) s.on_select(self, id, s.select_user);
    alg_widget_invalidate(self);
}

/// 设置展开状态（不碰调用方的数据；库只维护自己那张 expanded 表）
int32_t tree_set_expanded(alg_widget self, TreeState& s, int32_t id, bool open) {
    if (id < 0) return 0;
    tree_reserve(s, id);
    const uint8_t want = open ? 1 : 0;
    if (s.expanded[static_cast<size_t>(id)] == want) return 0;
    tree_set_slot(s.expanded, s, id, want);
    tree_schedule_flatten(self, s);
    if (s.on_expand != nullptr) s.on_expand(self, id, want != 0 ? 1 : 0, s.expand_user);
    return 1;
}

/// 键盘：在可见条目之间移动高亮（跳过分隔/禁用；dir = ±1，循环）
void tree_move_lead(alg_widget self, TreeState& s, int32_t dir) {
    const int32_t n = static_cast<int32_t>(s.visible.size());
    if (n <= 0) return;
    int32_t pos = tree_display_of(s, s.lead);
    if (pos < 0) pos = dir > 0 ? -1 : 0;
    for (int32_t step = 0; step < n; ++step) {
        pos += dir;
        if (pos < 0) pos = n - 1;
        if (pos >= n) pos = 0;
        const int32_t id = tree_id_at(s, pos);
        if (tree_selectable(s, id)) {
            tree_select_id(self, s, id);
            tree_ensure_display(self, s, pos);
            return;
        }
    }
}

/// 节点勾选状态：库自己那份优先（用户点过就是事实）；没记过就问模型
/// （alg_item_model.is_checked，与列表的复选框列同一个回调 —— 库不拥有业务数据）。
bool tree_checked_of(TreeState& s, int32_t id) {
    if (id < 0 || id >= static_cast<int32_t>(s.checked.size())) return false;
    const uint8_t slot = s.checked[static_cast<size_t>(id)];
    if (slot == 1) return false;                       // 库记着"关"
    if (slot == 2) return true;                        // 库记着"开"
    return s.model.is_checked != nullptr && s.model.is_checked(s.model.user, id) != 0;
}

// 这两个定义在后面（它们要用 algui_tree_parent），tree_apply_check 先声明
void tree_refresh_ancestors(alg_widget self, TreeState& s, int32_t id);
int32_t tree_subtree_check(alg_widget self, TreeState& s, int32_t id);

/// 勾选：写回只走模型的 set_checked（库不替调用方改数据），库里那份也跟着记
void tree_apply_check(alg_widget self, TreeState& s, int32_t id, int32_t state, bool cascade) {
    if (id < 0) return;
    tree_reserve(s, id);
    // 2 = 开、1 = 关（0 留给"没记过"）；越界 id 只影响写回，不写库内表
    tree_set_slot(s.checked, s, id, static_cast<uint8_t>(state != 0 ? 2 : 1));
    if (s.model.set_checked != nullptr) s.model.set_checked(s.model.user, id, state != 0 ? 1 : 0);
    if (cascade) {
        // 父节点的勾选操作向下传递。
        const int32_t n = tree_children(self, s, id);
        for (int32_t k = 0; k < n; ++k) {
            const int32_t child = tree_child_at(self, s, id, k);
            tree_apply_check(self, s, child, state, true);
        }
    }
    tree_refresh_ancestors(self, s, id);      // 父节点跟着变成 ON / OFF / ANY
}

/// 子树勾选汇总：返回 ON（子树里所有节点包括自己有勾）/ OFF（一个都没勾）/
/// ANY（有的勾有的没勾）。只往树里读，不改任何东西。
int32_t tree_subtree_check(alg_widget self, TreeState& s, int32_t id) {
    bool any_on = false;
    bool any_off = false;
    std::vector<int32_t> stack{id};
    int32_t guard = 0;
    while (!stack.empty() && guard++ < kTreeMaxNodes) {
        const int32_t at = stack.back();
        stack.pop_back();
        if (tree_checked_of(s, at)) {
            any_on = true;
        } else {
            any_off = true;
        }
        const int32_t kids = tree_children(self, s, at);
        for (int32_t k = 0; k < kids; ++k) {
            const int32_t child = tree_child_at(self, s, at, k);
            if (child >= 0) stack.push_back(child);
        }
    }
    if (any_on && any_off) return ALGUI_TREE_CHECK_ANY;
    return any_on ? ALGUI_TREE_CHECK_ON : ALGUI_TREE_CHECK_OFF;
}

// 沿父链根据子树状态更新祖先。
void tree_refresh_ancestors(alg_widget self, TreeState& s, int32_t id) {
    int32_t at = id;
    for (int32_t guard = 0; guard < 64; ++guard) {
        const int32_t parent = algui_tree_parent(self, at);
        if (parent < 0) break;
        const int32_t sum = tree_subtree_check(self, s, parent);
        // 汇总值是"算出来的事实"，直接写库内那份（不写回调用方 —— 那不是用户的操作）
        if (tree_slot_ok(s, parent)) {
            s.checked[static_cast<size_t>(parent)] =
                static_cast<uint8_t>(sum == ALGUI_TREE_CHECK_ON ? 2 : (sum == ALGUI_TREE_CHECK_OFF ? 1 : 0));
        }
        at = parent;
    }
}

// 单击、回车和空格只激活节点。展开状态由展开按钮等入口单独控制。
void tree_activate(alg_widget self, TreeState& s, int32_t id) {
    if (id < 0 || !tree_selectable(s, id)) return;
    ++s.picks;
    if (s.on_activate != nullptr) s.on_activate(self, id, s.activate_user);
    // 非叶节点通过展开按钮或键盘控制展开。
}

// 批量展开和折叠必须遍历隐藏的子树。
void tree_walk_all(alg_widget self, TreeState& s, int32_t parent, bool expand) {
    const int32_t n = tree_children(self, s, parent);
    for (int32_t k = 0; k < n; ++k) {
        const int32_t id = tree_child_at(self, s, parent, k);
        if (id < 0) continue;
        tree_reserve(s, id);
        if (tree_children(self, s, id) > 0) {
            tree_set_slot(s.expanded, s, id, static_cast<uint8_t>(expand ? 1 : 0));
            tree_walk_all(self, s, id, expand);
        }
    }
}

/// 绘制
void tree_paint(alg_widget self, TreeState& s, alg_canvas* canvas) {
    const alg_rect body = alg_widget_get_bounds(self);
    const alg_color bg_c = alg_widget_style_color(self, ALG_STYLE_BACKGROUND,
                                                  alg_color{0, 0, 0, 0}, ALG_STYLE_ANY_STATE);
    if (bg_c.a > 0) alg_canvas_fill_rect(canvas, &body, bg_c);
    const float row_h = tree_row_h(self);
    const float box = tree_box_size(self);
    const alg_color text_c = alg_widget_style_color(self, ALGUI_STYLE_TREE_TEXT, kTreeText,
                                                    ALG_STYLE_ANY_STATE);
    const alg_color dim_c = alg_widget_style_color(self, ALGUI_STYLE_TREE_DIM, kTreeDim,
                                                   ALG_STYLE_ANY_STATE);
    const alg_color hover_c = alg_widget_style_color(self, ALGUI_STYLE_TREE_HOVER, kTreeHover,
                                                     ALG_STYLE_ANY_STATE);
    const alg_color sel_c = alg_widget_style_color(self, ALGUI_STYLE_TREE_SELECT, kTreeSelect,
                                                   ALG_STYLE_ANY_STATE);
    const alg_color line_c = alg_widget_style_color(self, ALGUI_STYLE_TREE_LINE, kTreeLine,
                                                    ALG_STYLE_ANY_STATE);
    const alg_color box_c = alg_widget_style_color(self, ALGUI_STYLE_TREE_BOX_FG, kTreeBoxFg,
                                                   ALG_STYLE_ANY_STATE);
    const alg_color stripe_c = alg_widget_style_color(self, ALGUI_STYLE_TREE_STRIPE, kTreeStripe,
                                                      ALG_STYLE_ANY_STATE);
    const alg_color chk_c = alg_widget_style_color(self, ALGUI_STYLE_TREE_CHECK_FG, kTreeCheckFg,
                                                   ALG_STYLE_ANY_STATE);
    const bool lines = tree_lines_on(self);
    const float indent = lines ? tree_indent(self) : 0.0f;

    alg_canvas_push_clip_rect(canvas, &body);
    const int32_t vis_n = static_cast<int32_t>(s.visible.size());
    int32_t first = 0, last = vis_n;
    if (row_h > 0.0f && vis_n > 0) {
        first = static_cast<int32_t>(std::floor(s.vp.y / row_h));
        if (first < 0) first = 0;
        last = static_cast<int32_t>(std::ceil((s.vp.y + body.h) / row_h)) + 1;
        if (last > vis_n) last = vis_n;
    }
    for (int32_t d = first; d < last; ++d) {
        const VisibleRow& e = s.visible[static_cast<size_t>(d)];
        const float y = body.y + static_cast<float>(d) * row_h - s.vp.y;
        if (y + row_h < body.y || y > body.y + body.h) continue;   // 视口外的整条跳过（虚拟化）
        const alg_rect row{body.x - s.vp.x, y, body.w, row_h};
        const alg_rect row_bg{body.x, y, body.w, row_h};
        const bool sel = (e.id == s.sel);
        const bool hot = (e.id == s.hover);
        if (!sel && !hot && (d % 2) == 1 && stripe_c.a > 0) {
            alg_canvas_fill_rect(canvas, &row_bg, stripe_c);      // 隔行底色
        }
        if (sel && sel_c.a > 0) {
            const alg_rect pill{body.x + 2.0f, y + 1.0f,
                                std::max(0.0f, body.w - 4.0f), std::max(0.0f, row_h - 2.0f)};
            alg_canvas_fill_round_rect(canvas, &pill, 4.0f, sel_c);
            // Fluent 左侧 3px 竖向强调指示条
            if (row_h >= 12.0f) {
                const alg_rect ind{body.x + 3.0f, y + 4.0f, 2.5f, row_h - 8.0f};
                alg_canvas_fill_round_rect(canvas, &ind, 1.25f, chk_c);
            }
        } else if (hot && hover_c.a > 0) {
            const alg_rect pill{body.x + 2.0f, y + 1.0f,
                                std::max(0.0f, body.w - 4.0f), std::max(0.0f, row_h - 2.0f)};
            alg_canvas_fill_round_rect(canvas, &pill, 4.0f, hover_c);
        }

        // 自绘逃生口：调用方画完就这一条结束（声明式优先、命令式留口）
        if (s.on_draw_row != nullptr) {
            s.on_draw_row(self, canvas, e.id, e.depth, &row, s.draw_user);   // 已经是窗口坐标
            continue;
        }

        const TreeSlots sl = tree_slots(self, s, d);
        const bool dim = (tree_flags_of(s, e.id) & (ALGUI_TREE_NODE_DISABLED | ALGUI_TREE_NODE_DIM)) != 0;
        const alg_color fg = dim ? dim_c : text_c;

        if (lines && line_c.a > 0 && e.depth > 0) {
            const float cy = y + row_h * 0.5f;
            for (int32_t lv = 0; lv < e.depth; ++lv) {
                const float lx = body.x + indent * static_cast<float>(lv) + 4.0f + box * 0.5f -
                                  s.vp.x;
                const alg_rect v{lx, y, 1.0f, row_h};
                alg_canvas_fill_rect(canvas, &v, line_c);
            }
            if (sl.box.w > 0.0f) {
                const alg_rect h{sl.box.x + sl.box.w, cy, 4.0f, 1.0f};
                alg_canvas_fill_rect(canvas, &h, line_c);
            }
        }

        // 展开/收起按钮：圆角方框 +（收起）/ −（展开），单色线性，悬停/选中跟随主题色
        if (sl.box.w > 0.0f) {
            const bool open = e.id < static_cast<int32_t>(s.expanded.size()) &&
                              s.expanded[static_cast<size_t>(e.id)] != 0;
            const float cx = sl.box.x + sl.box.w * 0.5f;
            const float cy = sl.box.y + sl.box.h * 0.5f;
            const float inset = 1.0f;
            const alg_rect frame{sl.box.x + inset, sl.box.y + inset,
                                 std::max(2.0f, sl.box.w - inset * 2.0f),
                                 std::max(2.0f, sl.box.h - inset * 2.0f)};
            alg_canvas_stroke_round_rect(canvas, &frame, 3.2f, box_c, 1.3f);
            const float arm = std::clamp(box * 0.22f, 3.0f, 3.6f);
            const float thick = 1.6f;
            const alg_rect hbar{cx - arm, cy - thick * 0.5f, arm * 2.0f, thick};
            alg_canvas_fill_round_rect(canvas, &hbar, thick * 0.5f, box_c);
            if (!open) {
                const alg_rect vbar{cx - thick * 0.5f, cy - arm, thick, arm * 2.0f};
                alg_canvas_fill_round_rect(canvas, &vbar, thick * 0.5f, box_c);
            }
        }

        if (sl.check.w > 0.0f) {
            const bool on = tree_checked_of(s, e.id);
            if (on) {
                const alg_rect box_rect = sl.check;
                alg_canvas_fill_round_rect(canvas, &box_rect, 3.0f, chk_c);
                draw_fluent_tick(canvas, box_rect, alg_color{255, 255, 255, 255}, 0.14f);
            } else {
                alg_canvas_stroke_round_rect(canvas, &sl.check, 3.0f, chk_c, 1.0f);
            }
        }

        // 图标（模型给句柄 / set_node_icon 设过；库不拥有图）
        if (sl.icon.w > 0.0f) {
            if (alg_image icon = tree_icon_of(s, e.id)) {
                alg_canvas_draw_image_rect(canvas, icon, &sl.icon, nullptr, dim ? 120 : 255);
            }
        }

        // 文本
        const std::string& label = tree_row_text(s, d);
        if (!label.empty() && sl.text.w > 0.0f) {
            alg_canvas_draw_text(canvas, self, label.c_str(), &sl.text, fg, ALG_ALIGN_LEFT,
                                 ALG_VALIGN_MIDDLE);
        }
    }
    alg_canvas_pop_clip(canvas);

    // 滚动条：就是列表那根（悬停放大 / 两端箭头 / AUTO 淡出 / 按位置光标全都白拿）
    const alg_color bar = alg_widget_style_color(self, ALGUI_STYLE_SCROLLBAR_COLOR,
                                                 alg_color{168, 174, 186, 200},
                                                 ALG_STYLE_ANY_STATE);
    if (s.vp.needs_v()) {
        alg_rect vbody = body;
        if (s.vp.needs_h()) vbody.h -= s.vp.thickness(false) + 2.0f;   // 预留右下角。
        s.vp.paint_bar(canvas, true, vbody, bar);
    }
    if (s.vp.needs_h()) s.vp.paint_bar(canvas, false, body, bar);
}

int32_t tree_proc(alg_widget self, int32_t event, const alg_widget_event_info* info,
                  TreeState* s) {
    if (event == ALG_WE_INIT) {
        s->vp.bar_mode = ALGUI_SCROLLBAR_ALWAYS;
        return 1;
    }

    switch (event) {
        case ALG_WE_PAINT: {
            if (info->canvas == nullptr) return 0;
            const alg_rect body = alg_widget_get_bounds(self);
            tree_sync_vp(self, *s, body);
            tree_paint(self, *s, info->canvas);
            return 1;
        }

        case ALG_WE_POINTER_MOVE: {
            if (s->vp.bar(true) || s->vp.bar(false)) alg_widget_invalidate(self);
            const alg_rect body = alg_widget_get_bounds(self);
            tree_sync_vp(self, *s, body, /*fast_hit=*/true);
            const int32_t d = tree_display_at(self, *s, info->x, info->y);
            const int32_t id = tree_id_at(*s, d);
            if (id != s->hover) {
                s->hover = id;
                alg_widget_invalidate(self);
            }
            // 指针在条上 → 让条变粗/不淡出（与列表同一套；拖动时也走这里）
            const bool on_v = s->vp.needs_v() &&
                               s->vp.in_bar_zone(true, alg_rect{0, 0, body.w, body.h}, info->x,
                                                 info->y);
            const bool on_h = s->vp.needs_h() &&
                              s->vp.in_bar_zone(false, alg_rect{0, 0, body.w, body.h}, info->x,
                                                info->y);
            if (s->vp.set_hot(on_v || on_h)) {
                alg_widget_request_frame(self, 8.0f);
                alg_widget_invalidate(self);
            }
            if (s->vp.dragging == 1) {
                s->vp.drag_to(true, alg_rect{0, 0, body.w, body.h}, info->y);
                return 1;
            }
            if (s->vp.dragging == 2) {
                s->vp.drag_to(false, alg_rect{0, 0, body.w, body.h}, info->x);
                return 1;
            }
            return 1;
        }

        case ALG_WE_POINTER_LEAVE:
            s->vp.release_bar_press();
            if (s->vp.set_hot(false)) alg_widget_request_frame(self, 8.0f);
            if (s->hover != -1) {
                s->hover = -1;
                alg_widget_invalidate(self);
            }
            return 0;

        case ALG_WE_POINTER_UP: {
            const alg_rect body = alg_widget_get_bounds(self);
            if (info->x < 0.0f || info->x > body.w || info->y < 0.0f || info->y > body.h) {
                s->suppress_next_activate = false;
            }
            s->vp.release_bar_press();
            if (s->vp.dragging) {
                s->vp.dragging = 0;
                return 1;
            }
            return 0;
        }

        case ALG_WE_CURSOR_QUERY: {
            const alg_rect body = alg_widget_get_bounds(self);
            tree_sync_vp(self, *s, body, /*fast_hit=*/true);
            if ((s->vp.needs_v() &&
                 s->vp.in_bar_zone(true, alg_rect{0, 0, body.w, body.h}, info->x, info->y)) ||
                (s->vp.needs_h() &&
                 s->vp.in_bar_zone(false, alg_rect{0, 0, body.w, body.h}, info->x, info->y))) {
                return ALG_CURSOR_HAND;
            }
            return -1;      // 其余"没意见" → 窗口退回类光标（箭头）
        }

        case ALG_WE_WHEEL: {
            const alg_rect body = alg_widget_get_bounds(self);
            tree_sync_vp(self, *s, body);
            // Shift + 滚轮 = 横向（与列表/滚动区同一套约定；没横条时退回纵向），Alt + 滚轮 = 5× 极速滚动
            const bool want_h = info->shift != 0 && s->vp.needs_h();
            if (!want_h && !s->vp.needs_v()) return 0;        // 没得滚 → 交给父级
            const float before = want_h ? s->vp.x : s->vp.y;
            s->vp.wheel(algui::extras::wheel_delta(info->delta, info->alt, info->ctrl), tree_row_h(self) * 3.0f, want_h);
            const float after = want_h ? s->vp.x : s->vp.y;
            if (after == before) return 0;                    // 到头了也让父级接管
            s->vp.poke();
            alg_widget_request_frame(self, 8.0f);
            alg_widget_invalidate(self);
            return 1;
        }

        case ALG_WE_POINTER_DOWN: {
            const alg_rect body = alg_widget_get_bounds(self);
            tree_sync_vp(self, *s, body);
            s->suppress_next_activate = false;
            alg_widget_set_focus(self);                       // 点一下把键盘拿到树上
            // ① 滚动条（与列表同一套几何：滑块拖 / 轨道翻页 / 箭头走一步）
            const alg_rect local{0.0f, 0.0f, body.w, body.h};   // 事件是局部坐标
            alg_rect thumb{};
            // 先绘制水平滚动条，再绘制垂直滚动条。
            int32_t bar = s->vp.needs_h()
                              ? s->vp.hit_bar(false, local, info->x, info->y, &thumb)
                              : algui::extras::kVpHitNone;
            if (bar == algui::extras::kVpHitNone && s->vp.needs_v()) {
                bar = s->vp.hit_bar(true, local, info->x, info->y, &thumb);
            }
            const bool hbar = s->vp.needs_h() && info->y > local.h - (s->vp.thickness(false) + 2.0f);
            if (bar == algui::extras::kVpHitThumb) {
                s->suppress_next_activate = true;
                s->vp.begin_drag(hbar ? 2 : 1, hbar ? info->x : info->y);
                return 1;
            }
            if (bar == algui::extras::kVpHitTrack) {
                s->suppress_next_activate = true;
                s->vp.press_track(!hbar, hbar ? (info->x > thumb.x ? 1 : -1) : (info->y > thumb.y ? 1 : -1));
                alg_widget_invalidate(self);
                return 1;
            }
            if (bar == algui::extras::kVpHitArrowBack || bar == algui::extras::kVpHitArrowFwd) {
                s->suppress_next_activate = true;
                s->vp.press_arrow(!hbar, bar == algui::extras::kVpHitArrowFwd ? 1 : -1);
                s->vp.set_hot(true);
                alg_widget_request_frame(self, 8.0f);
                alg_widget_invalidate(self);
                return 1;
            }
            // 优先处理展开按钮和复选框，再处理行选择。
            int32_t d = -1;
            const int32_t part = tree_hit_part(self, *s, info->x, info->y, &d);
            if (part == kTreeHitNone) {
                s->suppress_next_activate = true;
                return 0;
            }
            const int32_t id = tree_id_at(*s, d);
            if (part == kTreeHitBox) {
                s->suppress_next_activate = true;
                const bool open = id < static_cast<int32_t>(s->expanded.size()) &&
                                  s->expanded[static_cast<size_t>(id)] != 0;
                tree_set_expanded(self, *s, id, !open);
                return 1;
            }
            if (part == kTreeHitCheck) {
                s->suppress_next_activate = true;
                const int32_t now = algui_tree_node_check(self, id);
                tree_apply_check(self, *s, id, now == ALGUI_TREE_CHECK_ON ? 0 : 1, false);
                alg_widget_invalidate(self);
                return 1;
            }
            tree_select_id(self, *s, id);
            return 1;
        }

        case ALG_WE_POINTER_DOWN_RIGHT: {
            // 右键：只报给应用（就地弹菜单），库自己什么都不改 ——
            // 不选中、不展开、不激活。这就是它和左键的根本区别（Windows 惯例）。
            // 右击空白处时以 id = -1 通知应用，由应用决定是否弹出通用右键菜单。
            const alg_rect body = alg_widget_get_bounds(self);
            tree_sync_vp(self, *s, body);
            int32_t d = -1;
            const int32_t part = tree_hit_part(self, *s, info->x, info->y, &d);
            const int32_t id = (part != kTreeHitNone && d >= 0) ? tree_id_at(*s, d) : -1;
            if (id < 0 && (info->x < 0.0f || info->x > body.w || info->y < 0.0f || info->y > body.h)) {
                return 0;
            }
            if (s->on_context != nullptr) {
                const int32_t handled = s->on_context(self, id, info->x + body.x, info->y + body.y, s->context_user);
                return (id >= 0 || handled != 0) ? 1 : 0;
            }
            return id >= 0 ? 1 : 0;
        }

        case ALG_WE_ACTIVATE: {
            // 鼠标点一下行体（与内置按钮的 click 同源）/ Enter / 空格 —— 不是双击。
            // 点击展开按钮、复选框、滚动条或空白区时抑制释放激活，避免误触发原选中节点。
            if (s->suppress_next_activate) {
                s->suppress_next_activate = false;
                return 1;
            }
            const alg_rect body = alg_widget_get_bounds(self);
            tree_sync_vp(self, *s, body);
            const int32_t id = s->sel;
            tree_activate(self, *s, id);
            return 1;
        }

        case ALG_WE_DOUBLE_CLICK: {
            // 遵循 Win32 CTreeCtrl（含无 TVS_LINESATROOT 根节点）：
            // 连点展开按钮/复选框视作第二次点击；点行体时先交由双击回调处理，未处理再切换展开/收起。
            const alg_rect body = alg_widget_get_bounds(self);
            tree_sync_vp(self, *s, body);
            int32_t d = -1;
            const int32_t part = tree_hit_part(self, *s, info->x, info->y, &d);
            if (d >= 0 && part == kTreeHitBox) {
                const int32_t id = tree_id_at(*s, d);
                const bool open = id >= 0 && id < static_cast<int32_t>(s->expanded.size()) &&
                                  s->expanded[static_cast<size_t>(id)] != 0;
                tree_set_expanded(self, *s, id, !open);
                return 1;
            }
            if (d >= 0 && part == kTreeHitCheck) {
                const int32_t id = tree_id_at(*s, d);
                const int32_t now = algui_tree_node_check(self, id);
                tree_apply_check(self, *s, id, now == ALGUI_TREE_CHECK_ON ? 0 : 1, false);
                alg_widget_invalidate(self);
                return 1;
            }
            if (part == kTreeHitRow && d >= 0) {
                const int32_t id = tree_id_at(*s, d);
                if (s->on_double_click != nullptr && tree_selectable(*s, id)) {
                    tree_select_id(self, *s, id);
                    if (s->on_double_click(self, id, s->double_click_user) != 0) return 1;
                }
                const bool has_ch = id >= 0 && id < static_cast<int32_t>(s->has_child.size()) &&
                                    s->has_child[static_cast<size_t>(id)] != 0;
                if (has_ch) {
                    const bool open = id < static_cast<int32_t>(s->expanded.size()) &&
                                      s->expanded[static_cast<size_t>(id)] != 0;
                    tree_set_expanded(self, *s, id, !open);
                    return 1;
                }
            }
            return 0;
        }

        case ALG_WE_TEXT_INPUT: {
            // 前缀匹配失败时，使用最后输入的字符重新定位可见节点。
            if (info->text_utf8 == nullptr || info->text_utf8[0] == '\0') return 0;
            if (s->visible.empty()) return 0;
            s->find_buf += info->text_utf8;
            int32_t found = -1;
            for (int32_t pass = 0; pass < 2 && found < 0; ++pass) {
                const std::string pre = s->find_buf;
                for (const VisibleRow& e : s->visible) {
                    if (!tree_selectable(*s, e.id)) continue;
                    const std::string& t = tree_text_of(self, *s, e.id);
                    if (t.size() >= pre.size() &&
                        std::equal(pre.begin(), pre.end(), t.begin(),
                                   [](char a, char b) {
                                       const char la = (a >= 'A' && a <= 'Z')
                                                           ? static_cast<char>(a - 'A' + 'a')
                                                           : a;
                                       const char lb = (b >= 'A' && b <= 'Z')
                                                           ? static_cast<char>(b - 'A' + 'a')
                                                           : b;
                                       return la == lb;
                                   })) {
                        found = e.id;
                        break;
                    }
                }
                if (found < 0) s->find_buf.assign(info->text_utf8);
            }
            if (found >= 0) {
                tree_select_id(self, *s, found);
                const int32_t d = tree_display_of(*s, found);
                if (d >= 0) tree_ensure_display(self, *s, d);
            }
            return 1;
        }

        case ALG_WE_KEY_DOWN: {
            if (s->visible.empty()) return 0;
            const int32_t key = info->key;
            if (key == ALG_KEY_DOWN) { tree_move_lead(self, *s, 1); return 1; }
            if (key == ALG_KEY_UP) { tree_move_lead(self, *s, -1); return 1; }
            if (key == ALG_KEY_HOME || key == ALG_KEY_END) {
                const int32_t n = static_cast<int32_t>(s->visible.size());
                const int32_t start = key == ALG_KEY_HOME ? 0 : n - 1;
                const int32_t step = key == ALG_KEY_HOME ? 1 : -1;
                for (int32_t k = 0; k < n; ++k) {
                    const int32_t at = start + k * step;
                    if (at < 0 || at >= n) break;
                    const int32_t id = tree_id_at(*s, at);
                    if (tree_selectable(*s, id)) {
                        tree_select_id(self, *s, id);
                        tree_ensure_display(self, *s, at);
                        break;
                    }
                }
                return 1;
            }
            if (key == ALG_KEY_RIGHT) {
                // →：收起状态就展开；已展开就走到第一个孩子（Windows 树的标准行为）
                const int32_t id = s->lead;
                if (id < 0) return 1;
                const bool has = tree_children(self, *s, id) > 0;
                if (!has) return 1;
                const bool open = id < static_cast<int32_t>(s->expanded.size()) &&
                                  s->expanded[static_cast<size_t>(id)] != 0;
                if (!open) {
                    tree_set_expanded(self, *s, id, true);
                } else {
                    const int32_t d = tree_display_of(*s, id);
                    if (d >= 0 && d + 1 < static_cast<int32_t>(s->visible.size())) {
                        const int32_t child = tree_id_at(*s, d + 1);
                        tree_select_id(self, *s, child);
                        tree_ensure_display(self, *s, d + 1);
                    }
                }
                return 1;
            }
            if (key == ALG_KEY_LEFT) {
                // ←：展开着就收起；已经收起（或叶子）就跳到父节点（Windows 行为）
                const int32_t id = s->lead;
                if (id < 0) return 1;
                const bool open = id < static_cast<int32_t>(s->expanded.size()) &&
                                  s->expanded[static_cast<size_t>(id)] != 0;
                if (open && tree_children(self, *s, id) > 0) {
                    tree_set_expanded(self, *s, id, false);
                    return 1;
                }
                // 父节点 = 可见表里往上找第一个 depth 更小的
                const int32_t d = tree_display_of(*s, id);
                const int32_t depth = tree_depth_at(*s, id);
                for (int32_t k = d - 1; k >= 0; --k) {
                    if (s->visible[static_cast<size_t>(k)].depth < depth) {
                        tree_select_id(self, *s, tree_id_at(*s, k));
                        tree_ensure_display(self, *s, k);
                        break;
                    }
                }
                return 1;
            }
            if (key == ALG_KEY_ENTER || key == ALG_KEY_SPACE) {
                tree_activate(self, *s, s->lead);
                return 1;
            }
            return 0;
        }

        case ALG_WE_TICK: {
            if (!s->vp.tick(info->delta)) return 0;
            if (s->vp.arrow_dir != 0) {
                const alg_rect body = alg_widget_get_bounds(self);
                tree_sync_vp(self, *s, body);
            }
            alg_widget_invalidate(self);
            return 1;
        }

        default:
            return 0;
    }
}

int32_t ALG_CALL tree_dispatch(alg_widget self, int32_t event,
                               const alg_widget_event_info* info, void*) {
    return algui::extras::control_proc<TreeState, kTreeMagic>(self, event, info, tree_proc);
}

} // namespace

} // namespace

extern "C" {

// 树公开 API

void ALG_CALL algui_tree_set_model(alg_widget widget, const alg_item_model* model) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return;
    tree_clear(*s);
    s->model = algui::extras::copy_item_model(model);
    s->nid = tree_count(widget, *s);
    tree_schedule_flatten(widget, *s);
}

void ALG_CALL algui_tree_notify(alg_widget widget) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return;
    // 数据变了，但视图状态要保住：选中/高亮记的是 id，可见表重算后要按 id 找回来。
    // 不这么做的话，"插入一行"会把用户的选中项清掉（看起来像库把人家的状态吃了）。
    const int32_t sel = s->sel;
    const int32_t lead = s->lead;
    s->nid = tree_count(widget, *s);
    tree_flatten(widget, *s);
    s->sel = (sel >= 0 && tree_display_of(*s, sel) >= 0) ? sel : -1;
    s->lead = (s->sel >= 0) ? s->sel : ((lead >= 0 && tree_display_of(*s, lead) >= 0) ? lead : -1);
    tree_invalidate(widget, *s);
}

void ALG_CALL algui_tree_begin_update(alg_widget widget) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return;
    ++s->update_depth;
}

void ALG_CALL algui_tree_end_update(alg_widget widget) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr || s->update_depth <= 0) return;
    --s->update_depth;
    if (s->update_depth == 0) {
        if (s->pending_flatten) {
            s->pending_flatten = false;
            tree_flatten(widget, *s);
        }
        if (s->pending_invalidate) {
            s->pending_invalidate = false;
            alg_widget_invalidate(widget);
        }
    }
}

int32_t ALG_CALL algui_tree_expand(alg_widget widget, int32_t id, int32_t expand) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return 0;
    return tree_set_expanded(widget, *s, id, expand != 0);
}
int32_t ALG_CALL algui_tree_insert(alg_widget widget, int32_t parent_id, int32_t index) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr || s->model.insert_child == nullptr) return -1;   // 只读数据源：不假装成功
    const int32_t fresh = s->model.insert_child(s->model.user, parent_id, index);
    if (fresh < 0) return -1;
    // 插完：父节点要展开（否则新节点看不见 = 用户以为没插上），新节点选中并滚进视野
    if (parent_id >= 0) tree_set_expanded(widget, *s, parent_id, true);
    s->nid = tree_count(widget, *s);
    tree_flatten(widget, *s);
    tree_reserve(*s, fresh);
    tree_select_id(widget, *s, fresh);
    const int32_t d = tree_display_of(*s, fresh);
    if (d >= 0) tree_ensure_display(widget, *s, d);
    if (s->on_expand != nullptr && parent_id >= 0) {
        s->on_expand(widget, parent_id, 1, s->expand_user);   // 父节点确实被展开了，要报
    }
    alg_widget_invalidate(widget);
    return fresh;
}

int32_t ALG_CALL algui_tree_remove(alg_widget widget, int32_t id) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr || id < 0 || s->model.remove == nullptr) return 0;
    // 删之前记下"选中在不在被删的子树里"：在的话删完要清掉（否则选中指向不存在的节点）
    bool sel_removed = (s->sel == id);
    if (!sel_removed && s->sel >= 0) {
        // 顺着父链看选中项是不是它的后代
        for (int32_t at = s->sel, guard = 0; at >= 0 && guard < 64; ++guard) {
            const int32_t parent = algui_tree_parent(widget, at);
            if (parent == id) { sel_removed = true; break; }
            if (parent < 0) break;
            at = parent;
        }
    }
    if (s->model.remove(s->model.user, id) == 0) return 0;
    s->nid = tree_count(widget, *s);
    tree_flatten(widget, *s);
    if (sel_removed) {
        s->sel = -1;
        s->lead = -1;
    }
    // 表已经变了：选中如果不在可见表里就清掉（父节点被折叠之类）
    if (s->sel >= 0 && tree_display_of(*s, s->sel) < 0) {
        s->sel = -1;
        s->lead = -1;
    }
    alg_widget_invalidate(widget);
    return 1;
}

void ALG_CALL algui_tree_clear(alg_widget widget) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return;
    // 清空 = 换一个空模型：展开/选中/勾选/文本/图标一并重置（这是"清空"该有的语义）
    tree_clear(*s);
    tree_flatten(widget, *s);
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_tree_is_expanded(alg_widget widget, int32_t id) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr || id < 0 || id >= static_cast<int32_t>(s->expanded.size())) return 0;
    return s->expanded[static_cast<size_t>(id)] != 0 ? 1 : 0;
}

int32_t ALG_CALL algui_tree_has_children(alg_widget widget, int32_t id) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr || id < 0) return 0;
    return tree_children(widget, *s, id) > 0 ? 1 : 0;
}

int32_t ALG_CALL algui_tree_node_depth(alg_widget widget, int32_t id) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return -1;
    return tree_depth_at(*s, id);
}

int32_t ALG_CALL algui_tree_is_visible(alg_widget widget, int32_t id) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return 0;
    return tree_display_of(*s, id) >= 0 ? 1 : 0;
}

int32_t ALG_CALL algui_tree_visible_ids(alg_widget widget, int32_t* out_ids, int32_t cap) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return 0;
    const int32_t n = static_cast<int32_t>(s->visible.size());
    if (out_ids != nullptr) {
        const int32_t take = cap < n ? cap : n;
        for (int32_t i = 0; i < take; ++i) out_ids[i] = s->visible[static_cast<size_t>(i)].id;
    }
    return n;
}

void ALG_CALL algui_tree_collapse_all(alg_widget widget) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return;
    std::fill(s->expanded.begin(), s->expanded.end(), 0);
    tree_schedule_flatten(widget, *s);
}

void ALG_CALL algui_tree_expand_all(alg_widget widget) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return;
    const int32_t cnt = tree_count(widget, *s);
    if (cnt > 0) tree_reserve(*s, std::min(cnt, kTreeMaxNodes) - 1);
    tree_walk_all(widget, *s, -1, true);
    tree_schedule_flatten(widget, *s);
}

const char* ALG_CALL algui_tree_node_text(alg_widget widget, int32_t id) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr || id < 0) return "";
    return tree_text_of(widget, *s, id).c_str();
}

void ALG_CALL algui_tree_set_node_text(alg_widget widget, int32_t id, const char* text_utf8) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr || id < 0) return;
    tree_reserve(*s, id);
    if (tree_slot_ok(*s, id)) s->text[static_cast<size_t>(id)] = text_utf8 != nullptr ? text_utf8 : "";
    s->row_text_dirty = true;
    s->content_w_dirty = true;
    tree_invalidate(widget, *s);
}

void ALG_CALL algui_tree_set_node_data(alg_widget widget, int32_t id, void* data) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr || id < 0) return;
    tree_reserve(*s, id);
    if (tree_slot_ok(*s, id)) s->data[static_cast<size_t>(id)] = data;
}

void* ALG_CALL algui_tree_node_data(alg_widget widget, int32_t id) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr || id < 0 || id >= static_cast<int32_t>(s->data.size())) return nullptr;
    return s->data[static_cast<size_t>(id)];
}

void ALG_CALL algui_tree_set_node_flags(alg_widget widget, int32_t id, int32_t flags) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr || id < 0) return;
    tree_reserve(*s, id);
    if (!tree_slot_ok(*s, id)) return;
    auto& old = s->flags[static_cast<size_t>(id)];
    const auto changed = old ^ flags;
    if (!changed) return;
    old = flags;
    if (changed & ALGUI_TREE_NODE_CHECK) s->content_w_dirty = true;
    if (changed & ALGUI_TREE_NODE_HIDDEN) {
        tree_schedule_flatten(widget, *s);
    } else {
        tree_invalidate(widget, *s);
    }
}

int32_t ALG_CALL algui_tree_node_flags(alg_widget widget, int32_t id) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return 0;
    return tree_flags_of(*s, id);
}

alg_image ALG_CALL algui_tree_node_icon(alg_widget widget, int32_t id) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == 0 || id < 0) return 0;
    return tree_icon_of(*s, id);
}

alg_image ALG_CALL algui_tree_node_icon_state(alg_widget widget, int32_t id, int32_t state) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == 0 || id < 0) return 0;
    if (state != ALGUI_TREE_ICON_EXPANDED && state != ALGUI_TREE_ICON_SELECTED) {
        state = ALGUI_TREE_ICON_NORMAL;      // 未知档位按常态档读（写入那边是忽略）
    }
    return tree_icon_state_of(*s, id, state);
}

void ALG_CALL algui_tree_set_node_icon(alg_widget widget, int32_t id, alg_image icon) {
    algui_tree_set_node_icon_state(widget, id, ALGUI_TREE_ICON_NORMAL, icon);
}

void ALG_CALL algui_tree_set_node_icon_state(alg_widget widget, int32_t id, int32_t state,
                                             alg_image icon) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr || id < 0) return;
    // 未知档位 = 忽略（不猜它想写哪一档 —— 猜错就是把常态档的图冲掉）
    if (state != ALGUI_TREE_ICON_NORMAL && state != ALGUI_TREE_ICON_EXPANDED &&
        state != ALGUI_TREE_ICON_SELECTED) {
        return;
    }
    tree_reserve(*s, id);
    if (!tree_slot_ok(*s, id)) return;
    TreeIconSlots& slot = s->icons[static_cast<size_t>(id)];
    alg_image& dst = (state == ALGUI_TREE_ICON_EXPANDED) ? slot.expanded
                   : (state == ALGUI_TREE_ICON_SELECTED) ? slot.selected
                                                         : slot.normal;
    if (dst == icon) return;
    const bool had_icon = (dst != 0);
    dst = icon;
    if (had_icon != (icon != 0)) s->content_w_dirty = true;
    // 图标不改可见表（槽位本来就是"有图才占位"），也不改行高 —— 重绘就够
    tree_invalidate(widget, *s);
}

/// 父节点：库不存父子链（层级是模型的），所以这里按结构问一遍。
/// O(全部节点) —— 只给"偶尔问一次"的用法；遍历中要反复问就该在模型里自己记。
int32_t ALG_CALL algui_tree_parent(alg_widget widget, int32_t id) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr || id < 0) return -1;
    // 按节点实际子项数迭代。
    for (int32_t p = -1;; ++p) {
        const int32_t kids = tree_children(widget, *s, p);
        if (p >= 0 && kids <= 0) break;                  // 问过每一层有孩子的节点
        for (int32_t k = 0; k < kids; ++k) {
            if (tree_child_at(widget, *s, p, k) == id) return p;
        }
        if (p >= tree_count(widget, *s)) break;          // 越界保护：结构自洽时上面早就 break 了
    }
    return -1;
}

int32_t ALG_CALL algui_tree_hit_test(alg_widget widget, float x, float y) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return -1;
    const alg_rect body = alg_widget_get_bounds(widget);
    // 对外收窗口坐标（与 node_rect/expand_rect 一致），内部是局部坐标
    return tree_id_at(*s, tree_display_at(widget, *s, x - body.x, y - body.y));
}

int32_t ALG_CALL algui_tree_child_count(alg_widget widget, int32_t id) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr || id < -1) return 0;
    return tree_children(widget, *s, id);
}

int32_t ALG_CALL algui_tree_child_at(alg_widget widget, int32_t id, int32_t index) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr || id < -1 || index < 0) return -1;
    if (index >= tree_children(widget, *s, id)) return -1;
    return tree_child_at(widget, *s, id, index);
}

int32_t ALG_CALL algui_tree_node_count(alg_widget widget) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    return s != nullptr ? tree_count(widget, *s) : 0;
}

/// 同一个父节点下的前/后一个兄弟。库没有反向索引，所以往父的孩子表里找一遍
/// （O(兄弟数)）；dir = +1 下一个 / -1 上一个。
static int32_t tree_sibling(alg_widget widget, int32_t id, int32_t dir) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr || id < 0) return -1;
    const int32_t parent = algui_tree_parent(widget, id);       // O(全部节点)
    const int32_t n = tree_children(widget, *s, parent);
    for (int32_t k = 0; k < n; ++k) {
        if (tree_child_at(widget, *s, parent, k) != id) continue;
        const int32_t at = k + dir;
        return (at >= 0 && at < n) ? tree_child_at(widget, *s, parent, at) : -1;
    }
    return -1;
}

int32_t ALG_CALL algui_tree_next_sibling(alg_widget widget, int32_t id) {
    return tree_sibling(widget, id, 1);
}

int32_t ALG_CALL algui_tree_prev_sibling(alg_widget widget, int32_t id) {
    return tree_sibling(widget, id, -1);
}

/// 第一个根节点（-1 = 空树）
int32_t ALG_CALL algui_tree_first(alg_widget widget) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr || tree_count(widget, *s) <= 0) return -1;
    return tree_child_at(widget, *s, -1, 0);
}

int32_t ALG_CALL algui_tree_node_check(alg_widget widget, int32_t id) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr || id < 0) return ALGUI_TREE_CHECK_OFF;
    // 父节点返回子树汇总后的勾选状态。
    if (tree_children(widget, *s, id) > 0) return tree_subtree_check(widget, *s, id);
    return tree_checked_of(*s, id) ? ALGUI_TREE_CHECK_ON : ALGUI_TREE_CHECK_OFF;
}

void ALG_CALL algui_tree_set_node_check(alg_widget widget, int32_t id, int32_t checked,
                                        int32_t cascade) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr || id < 0) return;
    // ANY 是算出来的状态，不接受写入（写它就是"请把子树弄成有的勾有的没勾"这种矛盾请求） */
    if (checked == ALGUI_TREE_CHECK_ANY) return;
    tree_apply_check(widget, *s, id, checked == ALGUI_TREE_CHECK_ON ? 1 : 0, cascade != 0);
    alg_widget_invalidate(widget);
}

int32_t ALG_CALL algui_tree_selected(alg_widget widget) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    return s != nullptr ? s->sel : -1;
}

void ALG_CALL algui_tree_set_selected(alg_widget widget, int32_t id) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return;
    tree_select_id(widget, *s, id);
}

void ALG_CALL algui_tree_on_select(alg_widget widget, algui_tree_select_fn fn, void* user) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return;
    s->on_select = fn;
    s->select_user = user;
}

void ALG_CALL algui_tree_on_activate(alg_widget widget, algui_tree_activate_fn fn, void* user) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return;
    s->on_activate = fn;
    s->activate_user = user;
}

void ALG_CALL algui_tree_on_double_click(alg_widget widget, algui_tree_activate_fn fn, void* user) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return;
    s->on_double_click = fn;
    s->double_click_user = user;
}

void ALG_CALL algui_tree_on_expand(alg_widget widget, algui_tree_expand_fn fn, void* user) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return;
    s->on_expand = fn;
    s->expand_user = user;
}

void ALG_CALL algui_tree_on_draw_row(alg_widget widget, algui_tree_draw_row_fn fn, void* user) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return;
    s->on_draw_row = fn;
    s->draw_user = user;
    alg_widget_invalidate(widget);
}

void ALG_CALL algui_tree_on_context_menu(alg_widget widget, algui_tree_context_fn fn,
                                          void* user) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return;
    s->on_context = fn;
    s->context_user = user;
}

void ALG_CALL algui_tree_ensure_visible(alg_widget widget, int32_t id) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return;
    const int32_t d = tree_display_of(*s, id);
    if (d < 0) return;
    tree_ensure_display(widget, *s, d);
    alg_widget_invalidate(widget);
}

float ALG_CALL algui_tree_scroll(alg_widget widget) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    return s != nullptr ? s->vp.y : 0.0f;
}

void ALG_CALL algui_tree_set_scroll(alg_widget widget, float y) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return;
    const alg_rect body = alg_widget_get_bounds(widget);
    tree_sync_vp(widget, *s, body);
    const float prev_y = s->vp.y;
    s->vp.y = y < 0.0f ? 0.0f : y;
    s->vp.clamp();
    if (s->vp.y != prev_y) s->content_w_dirty = true;
    tree_invalidate(widget, *s);
}

float ALG_CALL algui_tree_scroll_x(alg_widget widget) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    return s != nullptr ? s->vp.x : 0.0f;
}

void ALG_CALL algui_tree_set_scroll_x(alg_widget widget, float x) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return;
    const alg_rect body = alg_widget_get_bounds(widget);
    tree_sync_vp(widget, *s, body);
    s->vp.x = x < 0.0f ? 0.0f : x;
    s->vp.clamp();
    tree_invalidate(widget, *s);
}

float ALG_CALL algui_tree_content_width(alg_widget widget) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return 0.0f;
    const alg_rect body = alg_widget_get_bounds(widget);
    tree_sync_vp(widget, *s, body);        // 先同步（它负责按需重建文本缓存）
    return s->content_w;
}

float ALG_CALL algui_tree_content_height(alg_widget widget) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr) return 0.0f;
    return tree_content_h(widget, *s);
}

int32_t ALG_CALL algui_tree_visible_count(alg_widget widget) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    return s != nullptr ? static_cast<int32_t>(s->visible.size()) : 0;
}

/// 行、展开按钮及复选框的窗口坐标矩形。
static int32_t tree_rect_of(alg_widget widget, int32_t id, alg_rect* out, int32_t what) {
    auto* s = static_cast<TreeState*>(state_of(widget, kTreeMagic));
    if (s == nullptr || out == nullptr) return 0;
    const int32_t d = tree_display_of(*s, id);
    if (d < 0) return 0;
    const alg_rect body = alg_widget_get_bounds(widget);
    const TreeSlots sl = tree_slots(widget, *s, d);
    alg_rect r{};
    if (what == 0) {
        r = tree_row_rect_window(widget, *s, d);
    } else if (what == 1) {
        if (sl.box.w <= 0.0f) return 0;
        r = sl.box;
    } else {
        if (sl.check.w <= 0.0f) return 0;
        r = sl.check;
    }
    (void)body;
    *out = r;      // 槽位与行矩形都已经是窗口坐标（对外一律窗口坐标）
    return 1;
}

int32_t ALG_CALL algui_tree_node_rect(alg_widget widget, int32_t id, alg_rect* out_rect) {
    return tree_rect_of(widget, id, out_rect, 0);
}

int32_t ALG_CALL algui_tree_expand_rect(alg_widget widget, int32_t id, alg_rect* out_rect) {
    return tree_rect_of(widget, id, out_rect, 1);
}

int32_t ALG_CALL algui_tree_check_rect(alg_widget widget, int32_t id, alg_rect* out_rect) {
    return tree_rect_of(widget, id, out_rect, 2);
}

} // extern "C"

int32_t algui_tree_ctl_register_self(alg_engine engine) {
    alg_widget_class cls{};
    cls.struct_size = sizeof(cls);
    cls.class_name_utf8 = ALGUI_CLASS_TREE;
    cls.user_data_size = static_cast<uint32_t>(sizeof(TreeState));
    cls.flags = ALG_WCF_INTERACTIVE | ALG_WCF_FOCUSABLE;
    cls.cursor = ALG_CURSOR_ARROW;
    cls.proc = &tree_dispatch;
    cls.user = nullptr;
    return algui_register_scroll_host(engine, &cls, &make_tree_bar) ? 1 : 0;
}

alg_widget make_tree_bar(alg_widget host, bool vertical) {
    auto* state = static_cast<TreeState*>(state_of(host, kTreeMagic));
    return state && true ? algui::extras::bind_scrollbar(host, state->vp, vertical) : 0;
}
