// 停靠面板布局的 JSON 导出与恢复。
#include "dock_internal.h"
#include "../shared/container_content.h"
#include "../shared/window_services.h"

#include <cstdlib>
#include <cstring>
#include <functional>

#ifdef ALGUI_DOCK_HAVE_YYJSON
#include <yyjson.h>
#endif

using namespace algui::dock_detail;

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

} // namespace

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

    // 回收现有浮动窗口并把所有停靠面板放回主宿主，随后整体重建布局。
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

    // 重建浮动窗口，保持各自的几何、页签树与回归停靠位置。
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
