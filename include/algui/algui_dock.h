#ifndef ALGUI_DOCK_H
#define ALGUI_DOCK_H
#include <algui/algui.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ALGUI_CLASS_DOCK_PANE "algui.dock_pane"
/* Numeric style on the content slot. Set to 0 to omit the docked group's
 * close and auto-hide buttons while this pane is selected (e.g. an MDI area). */
#define ALGUI_STYLE_DOCK_PANE_TOOLS     "dock-pane-tools"
/* Numeric style on a solo docked content slot. Set to 1 to omit its redundant
 * docked header strip (e.g. a center document tab well) while keeping splitters
 * and dock drop targets active. */
#define ALGUI_STYLE_DOCK_PANE_NO_HEADER "dock-pane-no-header"
/* A positive content height makes a lone toolbar a fixed-height top/bottom
 * strip with a draggable grip. Merged groups retain normal tab navigation.
 * WIDTH includes the grip and is also the preferred floating client width. */
#define ALGUI_STYLE_DOCK_TOOLBAR_HEIGHT "dock-toolbar-height"
#define ALGUI_STYLE_DOCK_TOOLBAR_WIDTH  "dock-toolbar-width"
/* Numeric style on the dock host. Set to 1 for VS / IDE ToolWindow chrome on
 * multi-tab groups: top single-line caption (active title + pin/close) and a
 * compact left-aligned tab strip along the bottom edge. Default 0 (top tabs). */
#define ALGUI_STYLE_DOCK_TABS_BOTTOM    "dock-tabs-bottom"

/* Color styles on the dock host (automatically inherited by all floating windows
 * and auto-hide flyout surfaces spawned from that host). */
#define ALGUI_STYLE_DOCK_TAB_BG         "dock-tab-background"
#define ALGUI_STYLE_DOCK_TAB_SELECTED   "dock-tab-selected"
#define ALGUI_STYLE_DOCK_TAB_HOVER      "dock-tab-hover"
#define ALGUI_STYLE_DOCK_TAB_TEXT       "dock-tab-text"
#define ALGUI_STYLE_DOCK_TAB_ACTIVE_TEXT "dock-tab-active-text"
#define ALGUI_STYLE_DOCK_TAB_ACCENT     "dock-tab-accent"
#define ALGUI_STYLE_DOCK_BORDER         "dock-border-color"
#define ALGUI_STYLE_DOCK_ACTIVE_BORDER  "dock-active-border-color"
#define ALGUI_STYLE_DOCK_CLOSE_HOVER    "dock-close-hover"
#define ALGUI_STYLE_DOCK_GUIDE_COLOR    "dock-guide-color"
#define ALGUI_STYLE_DOCK_GUIDE_BG       "dock-guide-bg"
#define ALGUI_STYLE_DOCK_PREVIEW_COLOR  "dock-preview-color"

typedef enum algui_dock_side {
    ALGUI_DOCK_CENTER, ALGUI_DOCK_LEFT, ALGUI_DOCK_RIGHT, ALGUI_DOCK_TOP, ALGUI_DOCK_BOTTOM
} algui_dock_side;

ALG_API alg_widget ALG_CALL algui_dock_create(alg_widget parent, const alg_rect* rect);
/* The host owns each returned content slot. Its first child fills the slot.
 * Nest a layout container there to arrange multiple widgets. Slots and their
 * children keep their identities when docking or switching tabs.
 * Start with CENTER and NULL. A direction and NULL split the entire host;
 * a direction and another slot split its group. CENTER appends to a group,
 * preserving its selected tab. Use algui_dock_select to activate the new tab. */
ALG_API alg_widget ALG_CALL algui_dock_add(alg_widget host, const char* title_utf8,
                                            alg_widget relative_body, int32_t side);
ALG_API int32_t ALG_CALL algui_dock_select(alg_widget host, alg_widget body);
/* Hide a pane without destroying its content. Showing a hidden pane restores
 * its dock position while neighboring groups survive, otherwise it uses an
 * available group or edge. Showing an existing pane activates it, including floats.
 * Pass the original dock host and the slot returned by algui_dock_add. */
ALG_API int32_t ALG_CALL algui_dock_set_pane_visible(alg_widget host, alg_widget body, int32_t visible);
ALG_API alg_widget ALG_CALL algui_dock_selected(alg_widget host, alg_widget body);
/* Rectangles use the same client coordinates as alg_widget_get_bounds.
 * pane includes the group's tab strip. splitter returns its nearest divider.
 * A guide or preview is available only during a drag and only for a valid target. */
ALG_API int32_t ALG_CALL algui_dock_pane_rect(alg_widget host, alg_widget body, alg_rect* out);
ALG_API int32_t ALG_CALL algui_dock_tab_rect(alg_widget host, alg_widget body, alg_rect* out);
ALG_API int32_t ALG_CALL algui_dock_splitter_rect(alg_widget host, alg_widget body, alg_rect* out);
ALG_API int32_t ALG_CALL algui_dock_indicator_rect(alg_widget host, int32_t side,
                                                   int32_t outer, alg_rect* out);
ALG_API int32_t ALG_CALL algui_dock_preview_rect(alg_widget host, alg_rect* out);
/* Assign a stable UTF-8 key to a pane body for layout snapshots. Keys must be
 * unique within the main dock host. */
ALG_API int32_t ALG_CALL algui_dock_set_pane_key(alg_widget host, alg_widget body, const char* key_utf8);
/* Export/import the complete dock layout as UTF-8 JSON: docked split tree,
 * tab groups and selection, split fractions, parked/auto-hidden panes, and
 * floating windows with their bounds and contents. Import matches panes by
 * key (falling back to their title) and restores the layout in place.
 * The export pointer is owned by the host and remains valid until the next
 * export or import call on that host. */
ALG_API const char* ALG_CALL algui_dock_export_layout(alg_widget host);
ALG_API int32_t ALG_CALL algui_dock_import_layout(alg_widget host, const char* layout_utf8);

#ifdef __cplusplus
}
#endif
#endif
