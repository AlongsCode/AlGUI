/* 桌面集成。与窗口同一 UI 线程使用，窗口销毁时自动注销事件和托盘图标。 */
#ifndef ALGUI_DESKTOP_H
#define ALGUI_DESKTOP_H

#include <algui/algui.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 桌面物理像素。副屏位于主屏左侧或上方时 x / y 可以为负。 */
typedef struct alg_desktop_rect {
    int32_t x, y, w, h;
} alg_desktop_rect;

typedef struct alg_monitor_info {
    alg_desktop_rect bounds;
    alg_desktop_rect work_area;
    int32_t primary;
} alg_monitor_info;

/* 返回总数，最多写 capacity 项。传 NULL、0 查询数量。无显示器连接时返回 0。 */
ALG_API int32_t ALG_CALL alg_window_monitors(alg_window window, alg_monitor_info* out, int32_t capacity);
/* 保存普通窗口的桌面位置及尺寸。恢复时选择与原窗口重叠最多（否则最近）的工作区，
 * 缩小超出工作区的尺寸，再把整个窗口移回可见范围。建议在首次 show 前恢复。
 * 传 NULL 重新约束当前窗口，适合在 ALG_DESKTOP_DISPLAY_CHANGED 后调用。 */
ALG_API int32_t ALG_CALL alg_window_get_bounds_px(alg_window window, alg_desktop_rect* out);
ALG_API int32_t ALG_CALL alg_window_restore_bounds(alg_window window, const alg_desktop_rect* saved);
/* 客户区逻辑坐标转屏幕逻辑坐标；以及以不激活方式显示无边框/弹层窗口。 */
ALG_API alg_point ALG_CALL alg_window_client_to_screen(alg_window window, alg_point client);
ALG_API void ALG_CALL alg_window_show_no_activate(alg_window window);

typedef enum alg_system_theme {
    ALG_THEME_UNKNOWN = 0,
    ALG_THEME_LIGHT = 1,
    ALG_THEME_DARK = 2
} alg_system_theme;

typedef enum alg_desktop_event {
    ALG_DESKTOP_THEME_CHANGED = 1,
    ALG_DESKTOP_DISPLAY_CHANGED = 2,
    ALG_DESKTOP_SUSPEND = 3,
    ALG_DESKTOP_RESUME = 4,
    ALG_DESKTOP_TRAY_CLICK = 5,
    ALG_DESKTOP_TRAY_DOUBLE_CLICK = 6,
    ALG_DESKTOP_TRAY_CONTEXT = 7
} alg_desktop_event;

/* 托盘事件提供屏幕像素坐标，其余事件坐标为 0。主题变化后请重新查询系统偏好。
   Linux 通过桌面门户读取色彩模式，通过 logind 接收睡眠事件，依赖本机桌面服务。
   传 NULL 注销回调。 */
typedef void (ALG_CALL *alg_desktop_event_fn)(alg_window window, int32_t event,
                                               int32_t x, int32_t y, void* user);
ALG_API int32_t ALG_CALL alg_window_system_theme(alg_window window);
ALG_API int32_t ALG_CALL alg_window_on_desktop_event(alg_window window, alg_desktop_event_fn fn, void* user);

/* 每个窗口一个图标，再次设置会更新。bgra 是按行紧密排列、预乘 alpha 的 BGRA 数据，
 * 尺寸 1..256，函数返回前完成复制。tooltip_utf8 可空。无系统托盘时返回 0。
 * Linux 使用 XEmbed 托盘协议，提示由宿主面板决定。 */
ALG_API int32_t ALG_CALL alg_window_set_tray_icon(alg_window window, const void* bgra,
                                                  int32_t width, int32_t height, const char* tooltip_utf8);
ALG_API void ALG_CALL alg_window_remove_tray_icon(alg_window window);

#ifdef __cplusplus
}
#endif
#endif
