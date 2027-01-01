/* AlGUI 公共 C 接口。
   句柄是按值传递的 64 位不透明编号，0 表示无效。
   文本使用 UTF-8，以 NUL 结尾或显式指定长度。颜色字段按 RGBA 排列。
   描述结构体的首字段 struct_size 应设置为调用方使用的结构体大小。 */
#ifndef ALGUI_ALGUI_H
#define ALGUI_ALGUI_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Windows 使用 __stdcall，其他平台通过可见性属性控制导出。 */
#if defined(_WIN32)
#  if defined(ALGUI_BUILD_SHARED)
#    define ALG_API __declspec(dllexport)
#  elif defined(ALGUI_USE_SHARED)
#    define ALG_API __declspec(dllimport)
#  else
#    define ALG_API
#  endif
#  define ALG_CALL __stdcall
#else
#  if defined(ALGUI_BUILD_SHARED)
#    define ALG_API __attribute__((visibility("default")))
#  else
#    define ALG_API
#  endif
#  define ALG_CALL
#endif

/* 不透明句柄 */
typedef uint64_t alg_engine;
typedef uint64_t alg_window;
typedef uint64_t alg_widget;

/* 基础类型 */
typedef struct alg_rect  { float x, y, w, h; } alg_rect;
typedef struct alg_size  { float w, h; } alg_size;
typedef struct alg_point { float x, y; } alg_point;
typedef struct alg_color { uint8_t r, g, b, a; } alg_color;   /* RGBA，非预乘 */

typedef enum alg_widget_kind {
    ALG_WIDGET_CONTAINER = 0,
    ALG_WIDGET_LABEL     = 1,
    ALG_WIDGET_BUTTON    = 2,
    /* alg_widget_create_ex 创建的扩展控件实例。 */
    ALG_WIDGET_CUSTOM    = 3,
    /* 编辑框。枚举值与 alg_widget_kind_of 的返回值对应。 */
    ALG_WIDGET_EDIT_BOX    = 4,
    /* 原生子窗口或视口的宿主，受父级裁剪和遮挡限制。 */
    ALG_WIDGET_NATIVE_HOST = 5
} alg_widget_kind;

typedef enum alg_halign { ALG_ALIGN_LEFT = 0, ALG_ALIGN_CENTER = 1, ALG_ALIGN_RIGHT = 2 } alg_halign;
typedef enum alg_valign { ALG_VALIGN_TOP = 0, ALG_VALIGN_MIDDLE = 1, ALG_VALIGN_BOTTOM = 2 } alg_valign;

/* 控件视觉状态（按此索引按钮调色板；解决顺序见 README） */
typedef enum alg_widget_state {
    ALG_STATE_NORMAL   = 0,
    ALG_STATE_HOVER    = 1,
    ALG_STATE_PRESSED  = 2,
    ALG_STATE_CHECKED  = 3,
    ALG_STATE_DISABLED = 4,
    ALG_STATE_FOCUSED  = 5,
    ALG_STATE_COUNT    = 6
} alg_widget_state;

/* 鼠标光标（跨平台抽象，平台后端各自映射） */
typedef enum alg_cursor {
    ALG_CURSOR_ARROW = 0,
    ALG_CURSOR_HAND  = 1,
    ALG_CURSOR_TEXT  = 2,
    /* 调整尺寸时的光标形状。可通过 ALG_WE_CURSOR_QUERY 按位置指定。 */
    ALG_CURSOR_SIZE_NS     = 3,   /* 上下箭头（水平分割条 / 横向可拖边界） */
    ALG_CURSOR_SIZE_WE     = 4,   /* 左右箭头（竖直分割条 / 列宽边界） */
    ALG_CURSOR_SIZE_ALL    = 5,   /* 四向箭头（可拖的角） */
    ALG_CURSOR_RIGHT_ARROW = 6,   /* 行号栏或装订栏的选行箭头 */
    ALG_CURSOR_SIZE_NWSE   = 7,   /* 左上-右下斜向缩放箭头（设计器 NW/SE 角控点） */
    ALG_CURSOR_SIZE_NESW   = 8,   /* 右上-左下斜向缩放箭头（设计器 NE/SW 角控点） */
    ALG_CURSOR_CROSS       = 9    /* 十字准星，用于定位控件 */
} alg_cursor;

/* 归一化按键（平台后端负责把原生键码映射过来） */
typedef enum alg_key {
    ALG_KEY_NONE   = 0,
    ALG_KEY_TAB    = 1,
    ALG_KEY_SPACE  = 2,
    ALG_KEY_ENTER  = 3,
    ALG_KEY_ESCAPE = 4,
    ALG_KEY_LEFT   = 5,
    ALG_KEY_RIGHT  = 6,
    ALG_KEY_UP     = 7,
    ALG_KEY_DOWN   = 8,
    /* 编辑控制键不产生 ALG_WE_TEXT_INPUT。 */
    ALG_KEY_BACKSPACE = 9,
    ALG_KEY_DELETE    = 10,
    ALG_KEY_HOME      = 11,
    ALG_KEY_END       = 12,
    /* 多行编辑框按可见行数减一翻页。 */
    ALG_KEY_PAGE_UP   = 13,
    ALG_KEY_PAGE_DOWN = 14,
    /* 单独按下修饰键时可设置仅含修饰键的热键，不产生 ALG_WE_TEXT_INPUT。 */
    ALG_KEY_SHIFT     = 15,
    ALG_KEY_CONTROL   = 16,
    ALG_KEY_MENU      = 17
    /* 通过 alg_widget_event_info.key_code 读取字母键、数字键和 F1 至 F24 的原生键码。 */
} alg_key;

/* 描述结构体（首字段 struct_size 用于版本演进） */
/* 输入和输出对象均先清零，再把 struct_size 设为调用方的 sizeof(对象)。
   传入比库更新的单个对象时，库只访问已知字段。输出容量不足时不写入。
   下文允许零尺寸的旧接口仍要求分配完整的当前对象。 */
/* 引擎描述必须完整，兼容零尺寸。 */
typedef struct alg_engine_desc {
    uint32_t    struct_size;        /* = sizeof(alg_engine_desc) */
    const char* default_font_utf8;  /* 可为 NULL → "Microsoft YaHei UI" */
    float       default_font_size;  /* <=0 → 14.0 */
} alg_engine_desc;

#define ALG_WINDOW_RESIZABLE 0x1u
/* 普通窗口默认用库内标题栏，原生客户区覆盖整窗。
   设置 ALG_WINDOW_FRAMELESS 可由应用自行布局标题栏和正文，并用
   alg_window_set_drag_band 标出应用标题栏的拖动范围。 */
#define ALG_WINDOW_FRAMELESS 0x2u
/* 跨窗口无边框非激活置顶弹出窗口（Win32 WS_POPUP|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_TOPMOST，
   X11 override_redirect）：不进任务栏、不抢宿主焦点、可越出宿主窗口边界。隐含 FRAMELESS 与不可缩放。 */
#define ALG_WINDOW_POPUP      0x4u
/* 固定尺寸窗口：禁止边缘缩放，并在内置标题栏隐藏最大化按钮。 */
#define ALG_WINDOW_FIXED_SIZE 0x8u
/* 模态窗口相对 desc.owner 居中。显示时禁用父窗口，销毁前恢复其可用状态与焦点。 */
#define ALG_WINDOW_MODAL      0x10u
/* Windows 上直接接收触摸与笔输入，交给控件树识别手势。默认保留系统鼠标兼容行为。
   外部宿主调用 alg_window_inject_pointer 无需设置此位。 */
#define ALG_WINDOW_TOUCH_INPUT 0x20u

/* 窗口描述至少包含完整的 flags。零尺寸沿用完整布局。 */
typedef struct alg_window_desc {
    uint32_t    struct_size;        /* = sizeof(alg_window_desc) */
    const char* title_utf8;
    int32_t     width;
    int32_t     height;
    uint32_t    flags;              /* ALG_WINDOW_* */
    alg_window owner;              /* 可选父窗口（末尾追加；旧 struct_size 自动按 NULL） */
} alg_window_desc;

/* 引擎（实例化，没有全局单例） */
/* 同一库实例内的所有引擎共用一个 UI 线程。首个引擎占用该线程，最后一个销毁后可更换。 */
ALG_API alg_engine ALG_CALL alg_engine_create(const alg_engine_desc* desc);
/* 由宿主直接派发事件时，请等事件回调返回后再销毁引擎。直接派发期间的销毁会被拒绝。 */
ALG_API void        ALG_CALL alg_engine_destroy(alg_engine engine);
/* 当前线程最近一次诊断的 UTF-8 文本。engine 仅为保留参数，可传 0。
 * 返回借用指针，有效期到下一次诊断或本线程退出。成功调用不清除诊断。 */
ALG_API const char* ALG_CALL alg_last_error(alg_engine engine);
ALG_API int         ALG_CALL alg_run(alg_engine engine);   /* 消息循环，窗口全关后返回 0 */
ALG_API void        ALG_CALL alg_quit(alg_engine engine);
/* 嵌套模态事件泵：可在 UI 事件回调中安全运行，直到 keep_running(user) 返回 0 或引擎退出。
   成功因条件结束返回 1，因引擎退出中止返回 0，参数无效返回 -1。 */
typedef int32_t (ALG_CALL *alg_modal_pred_fn)(void* user);
ALG_API int32_t     ALG_CALL alg_engine_run_modal(alg_engine engine, alg_modal_pred_fn keep_running,
                                                  void* user);

/* 宿主在 UI 线程调用一次，处理一批已就绪的事件、任务和定时器，不等待新事件。
 * 返回 1 可继续，0 已退出，-1 表示失败（包括与 alg_run 或本函数重入）。
 * 继续时，next_wait_ms 可接收最长等待毫秒数，0 应立即再处理，-1 无定时截止。
 * 可传 NULL 由宿主按帧调用。Win32 宿主仍须处理本线程的其他消息和 WM_QUIT。 */
ALG_API int32_t ALG_CALL alg_engine_pump(alg_engine engine, int32_t* next_wait_ms);

/* 宿主需要休眠时，在 pump 之后查询等待源。返回总数，最多写入 capacity 项，
 * (NULL, 0) 只查询数量。失败返回 -1，退出后返回 0。仅在 UI 线程使用。
 * Win32 的 value 是事件 HANDLE，events 为 0，同时等待系统消息（QS_ALLINPUT）。
 * Linux 和移动宿主的 value 是 fd，events 为 poll 事件掩码。只等待，勿读取或关闭。
 * 等待源由库持有，每轮重新查询。宿主改变定时器或窗口状态后应重新 pump。 */
typedef struct alg_wait_source {
    uintptr_t value;
    uint32_t  events;
} alg_wait_source;
ALG_API int32_t ALG_CALL alg_engine_wait_sources(alg_engine engine, alg_wait_source* out,
                                                 int32_t capacity);

/* 由外部视图承载的窗口。仅 ALG_CAP_HOSTED 可用，UI 线程调用。
 * 尺寸为正的物理像素，单边最多 16384，总像素最多 16777216，scale 为每逻辑单位
 * 对应的物理像素数（0.5 至 4）。成功返回 1。变更尺寸后需重新 pump 再取帧。 */
ALG_API int32_t ALG_CALL alg_host_resize(alg_window window, int32_t width_px, int32_t height_px, float scale);
typedef struct alg_host_frame {
    const uint8_t* bgra;  /* 顶行优先、预乘 Alpha。下次 pump、调整尺寸或销毁窗口前有效。 */
    int32_t width_px, height_px, stride_bytes;
    uint64_t serial;      /* 每次提交新帧时递增，未变化时宿主可跳过上传。 */
    alg_rect dirty_px;    /* 与上一帧相比的更新区域（物理像素）。跨过帧号时须复制整帧。 */
} alg_host_frame;
/* 返回 1 时 out 为最近一次完成的帧。尚无帧或不支持时返回 0。 */
ALG_API int32_t ALG_CALL alg_host_get_frame(alg_window window, alg_host_frame* out);
/* 单视图宿主在主窗注册展示回调，后续模态窗合成到同一画面，触摸仍注入主窗。
 * 每个引擎只有一个展示入口。回调在引擎线程执行，像素仅在回调期间有效，
 * 只做复制或提交，不在回调中操作窗口。传 NULL 注销。非 Hosted 后端返回 0。 */
typedef void (ALG_CALL *alg_host_present_fn)(const alg_host_frame* frame, void* user);
ALG_API int32_t ALG_CALL alg_host_set_present(alg_window window, alg_host_present_fn fn, void* user);
/* 宿主返回键请求关闭当前最上层窗口，经过 on_close_request。 */
ALG_API int32_t ALG_CALL alg_host_back(alg_window window);
/* 返回单视图宿主中接收键盘和输入法事件的顶层窗口，未注册、隐藏或正在关闭时返回 0。 */
ALG_API alg_window ALG_CALL alg_host_input_window(alg_window root);

/* 任意线程可投递。返回 1 表示入队，fn 在 UI 线程按入队顺序异步执行。
 * quit 或 destroy 会取消尚未执行的任务。post_ex 成功后，无论执行或取消，
 * release 都在 UI 线程调用一次；入队失败时 user 仍归调用者。回调不得抛出异常。 */
typedef void (ALG_CALL *alg_task_fn)(void* user);
ALG_API int32_t ALG_CALL alg_engine_post(alg_engine engine, alg_task_fn fn, void* user);
ALG_API int32_t ALG_CALL alg_engine_post_ex(alg_engine engine, alg_task_fn fn, void* user,
                                          alg_task_fn release);

/* 在 UI 线程登记资源释放。返回 1 后，每次登记的 release 都会在引擎销毁时恰好调用一次。
 * 调用次序与登记相反。此时控件、定时器和句柄均已释放，回调不得再访问该引擎。 */
ALG_API int32_t ALG_CALL alg_engine_on_release(alg_engine engine, alg_task_fn release, void* user);

/* 引擎级定时器，仅在 UI 线程操作。delay_ms 为首次延迟，interval_ms 为 0 时只触发一次。
 * 返回 0 表示失败。周期定时器跳过积压的节拍，允许在回调中取消自身。user 由调用方持有。 */
typedef uint64_t alg_timer;
typedef void (ALG_CALL *alg_timer_fn)(alg_engine engine, alg_timer timer, void* user);
ALG_API alg_timer ALG_CALL alg_timer_start(alg_engine engine, uint32_t delay_ms, uint32_t interval_ms,
                                          alg_timer_fn fn, void* user);
ALG_API int32_t ALG_CALL alg_timer_cancel(alg_engine engine, alg_timer timer);

/* 窗口 */
/* 窗口描述的尺寸和根控件坐标基于正文区域。平台原生坐标包含库内标题栏。 */
ALG_API alg_window ALG_CALL alg_window_create(alg_engine engine, const alg_window_desc* desc);
ALG_API void        ALG_CALL alg_window_show(alg_window window);
ALG_API void        ALG_CALL alg_window_destroy(alg_window window);
ALG_API alg_widget ALG_CALL alg_window_root(alg_window window);
ALG_API alg_size    ALG_CALL alg_window_client_size(alg_window window);
/* 窗口当前的 DPI 缩放倍率（1.0 = 96 DPI，1.5 = 144 DPI，2.0 = 192 DPI）。
 * 控件布局、客户区尺寸与字号均为逻辑像素（DIP）；渲染表面按此倍率光栅化为物理像素。 */
ALG_API float       ALG_CALL alg_window_dpi_scale(alg_window window);
/* 注入 DPI 缩放倍率，范围为 [0.5, 4.0]。 */
ALG_API void        ALG_CALL alg_window_inject_dpi_scale(alg_window window, float scale);
/* 窗口尺寸变化回调（在窗口自顶向下派发 ALG_WE_RESIZE 之后调用，传入逻辑像素宽/高）。 */
typedef void (ALG_CALL *alg_window_resize_fn)(alg_window window, float width, float height, void* user);
ALG_API void        ALG_CALL alg_window_on_resize(alg_window window, alg_window_resize_fn fn, void* user);
/* 注入窗口尺寸变化。重新布局后自顶向下发送 ALG_WE_RESIZE，再调用 on_resize。 */
ALG_API void        ALG_CALL alg_window_inject_resize(alg_window window, int32_t width, int32_t height);
/* 顶层窗口当前是否处于系统激活态（1 = 前台激活，0 = 未激活或句柄无效）。 */
ALG_API int         ALG_CALL alg_window_is_active(alg_window window);
/* 窗口系统激活/失焦状态变化回调（Win32 WM_ACTIVATE / X11 FocusIn/FocusOut 触发）。 */
typedef void (ALG_CALL *alg_window_activate_fn)(alg_window window, int32_t active, void* user);
ALG_API void        ALG_CALL alg_window_on_activate(alg_window window, alg_window_activate_fn fn, void* user);
/* 注入顶层窗口的激活或失焦事件。 */
ALG_API void        ALG_CALL alg_window_inject_activate(alg_window window, int32_t active);
/* 系统关闭、默认标题栏关闭按钮和 inject_close 触发。返回非零放行，0 取消，传 NULL 撤销回调。
 * 异步确认时先返回 0，获准后调用 alg_window_request_close，不会再次询问。 */
typedef int32_t (ALG_CALL *alg_window_close_request_fn)(alg_window window, void* user);
ALG_API void        ALG_CALL alg_window_on_close_request(alg_window window, alg_window_close_request_fn fn, void* user);
/* 窗口即将关闭回调（用户点关闭按钮、Alt+F4 或 alg_window_request_close 触发，在窗口销毁前调用）。 */
typedef void (ALG_CALL *alg_window_close_fn)(alg_window window, void* user);
ALG_API void        ALG_CALL alg_window_on_close(alg_window window, alg_window_close_fn fn, void* user);

/* 窗口级快捷键只处理按键按下事件，字符通过文本输入事件传递。
   默认在焦点控件之前处理快捷键，输入法组字期间跳过。
   设置 ALG_ACCEL_FALLBACK 后，只有焦点控件未处理该按键时才触发快捷键。
   回调返回非零值时消费按键并抑制紧随其后的匹配字符，返回 0 时继续派发。 */
#define ALG_ACCEL_SHIFT    (1u << 0)
#define ALG_ACCEL_CTRL     (1u << 1)
#define ALG_ACCEL_ALT      (1u << 2)
#define ALG_ACCEL_FALLBACK (1u << 4)

/* 快捷键数组按固定布局传递，元素没有独立步长。 */
typedef struct alg_accel_entry {
    uint32_t command_id;
    int32_t  key;       /* alg_key（ALG_KEY_NONE 表示按 key_code 匹配） */
    int32_t  key_code;  /* 跨平台归一化键码（'A'..'Z'、'0'..'9'、0x70..0x87 F1..F24、0x2D Insert、'/' 等；0 表示按 key 匹配） */
    uint32_t flags;     /* ALG_ACCEL_* 位组合 */
} alg_accel_entry;

typedef int32_t (ALG_CALL *alg_command_fn)(alg_window window, uint32_t command_id, void* user);

ALG_API void    ALG_CALL alg_window_set_accelerators(alg_window win, const alg_accel_entry* entries, int32_t count);
ALG_API void    ALG_CALL alg_window_clear_accelerators(alg_window win);
ALG_API void    ALG_CALL alg_window_on_command(alg_window win, alg_command_fn fn, void* user);
/* 键码归一化。X11 的小写字母转换为大写，F1 至 F24 映射为 0x70 至 0x87，
   0xFF63 和 0xFF9E 映射为 0x2D（Insert）。Windows 保留原生功能键码。
   0xBF 和 0x1F 对应斜杠键。 */
ALG_API int32_t ALG_CALL alg_accel_normalize_key_code(int32_t raw_key_code);
/* 将快捷键表项格式化为提示串，如 Ctrl+Shift+F。返回所需字节数，不含结尾 NUL。
   buf 非空且 cap 大于 0 时写入以 NUL 结尾的结果。 */
ALG_API int32_t ALG_CALL alg_accel_format_hint(const alg_accel_entry* entry, char* buf, int32_t cap);

ALG_API void        ALG_CALL alg_window_invalidate(alg_window window);
/* 离屏渲染正文到 PNG（width/height <=0 取正文尺寸）。 */
ALG_API int         ALG_CALL alg_window_render_to_png(alg_window window, const char* path_utf8,
                                                     int32_t width, int32_t height);
/* 注入鼠标事件。evt 取值 0 表示移动，1 表示按下，2 表示释放。 */
ALG_API void        ALG_CALL alg_window_inject_mouse(alg_window window, int32_t evt, float x, float y);

/* 输入源和阶段独立于操作系统的原生事件编号。 */
typedef enum alg_pointer_device {
    ALG_POINTER_MOUSE = 0, ALG_POINTER_TOUCH = 1, ALG_POINTER_PEN = 2
} alg_pointer_device;
typedef enum alg_pointer_phase {
    ALG_POINTER_DOWN = 1, ALG_POINTER_MOVE, ALG_POINTER_UP, ALG_POINTER_CANCEL
} alg_pointer_phase;

typedef struct alg_pointer_event {
    uint32_t struct_size;  /* sizeof(alg_pointer_event) */
    int32_t  device;       /* alg_pointer_device */
    int32_t  phase;        /* alg_pointer_phase */
    uint32_t pointer_id;   /* 同一设备上同时按下的触点编号不能重复 */
    float    x, y;         /* 与 alg_window_inject_mouse 相同的内容区坐标 */
    float    pressure;     /* 0..1，无压力数据时填 0 */
    uint32_t buttons;      /* ALG_MOUSE_BUTTON_* */
    uint64_t timestamp_ms; /* 单调毫秒，0 表示使用本机时钟 */
} alg_pointer_event;

/* 在界面线程提交一个采样。接受返回 1，无效参数、乱序或重复按下返回 0。
   触点在 DOWN 时命中控件，离开控件后仍由它接收 MOVE/UP/CANCEL。
   宿主失去触摸序列时须发送 CANCEL 或调用 alg_window_cancel_contacts。 */
ALG_API int32_t ALG_CALL alg_window_inject_pointer(alg_window window, const alg_pointer_event* event);
ALG_API void ALG_CALL alg_window_cancel_contacts(alg_window window);
/* 在窗口坐标 x、y 处直接触发 ALG_WE_DOUBLE_CLICK，不检测两次点击的时间间隔。 */
ALG_API void        ALG_CALL alg_window_inject_double_click(alg_window window, float x, float y);
/* 注入右键按下事件，等效于 evt=3。不会激活控件。 */
ALG_API void        ALG_CALL alg_window_inject_right_click(alg_window window, float x, float y);
/* 注入带修饰键的鼠标事件，可用于 Shift 连选和 Ctrl 切换选中项。 */
ALG_API void        ALG_CALL alg_window_inject_mouse_ex(alg_window window, int32_t evt, float x,
                                                        float y, int32_t shift, int32_t ctrl,
                                                        int32_t alt);
/* Windows 返回 HWND，Linux 返回后端内部窗口对象指针。
   需要 X11 的 XID 时请使用下方的跨平台原生句柄接口。 */
ALG_API void*       ALG_CALL alg_window_native_handle(alg_window window);

/* 自绘标题栏的无边框窗口。创建时指定 ALG_WINDOW_FRAMELESS。
   拖拽区使用客户区坐标，应避开标题栏按钮。传 NULL 关闭拖拽区。 */
ALG_API void ALG_CALL alg_window_set_drag_band(alg_window window, const alg_rect* band);
/* 原生窗口边缘的缩放带宽度（像素，0 = 不可缩放）。 */
ALG_API void ALG_CALL alg_window_set_resize_border(alg_window window, int32_t pixels);

/* 窗口动作（标题栏按钮用）。桌面环境没有窗口管理器时（比如 Xvfb）尽力而为，失败不报错 */
ALG_API void ALG_CALL alg_window_minimize(alg_window window);
ALG_API void ALG_CALL alg_window_toggle_maximize(alg_window window);
ALG_API int  ALG_CALL alg_window_is_maximized(alg_window window);
/* 确认关闭窗口。跳过 on_close_request，仍触发 on_close。仅关闭最后一个窗口时 alg_run 返回。
   对象在当前事件派发结束后、下次事件或帧派发前销毁。立即销毁请调用 alg_window_destroy。 */
ALG_API void ALG_CALL alg_window_request_close(alg_window window);
/* 返回存活窗口数，包括已请求关闭但尚未销毁的窗口。 */
ALG_API int32_t ALG_CALL alg_engine_window_count(alg_engine engine);
/* 注入窗口关闭请求，触发 Close 事件。 */
ALG_API void ALG_CALL alg_window_inject_close(alg_window window);

/* 置顶（监控类工具常驻前台）。toggle 版本返回切换后的状态 */
ALG_API void ALG_CALL alg_window_set_topmost(alg_window window, int topmost);
/* 窗口清屏色默认为 RGB(32, 33, 36)。控件未覆盖的区域显示此颜色。 */
ALG_API void ALG_CALL alg_window_set_background_color(alg_window window, alg_color color);
/* Reserve width in the built-in title bar and return its custom content slot.
 * Coordinates follow alg_widget_get_bounds; the slot is owned by the window.
 * Frameless windows have no built-in slot and return NULL. */
ALG_API alg_widget ALG_CALL alg_window_title_custom_slot(alg_window window, float width);
/* Borrowed parts of the built-in caption; absent on frameless windows.
 * Use widget styles for colors and typography. On the bar, title-height,
 * title-button-width, title-icon-margin, title-content-height and title-content-x
 * configure the layout in client pixels. A label background enables a fitted,
 * centered title badge using padding-x/y, border-color and border-radius. */
typedef enum alg_title_part {
    ALG_TITLE_BAR, ALG_TITLE_ICON, ALG_TITLE_LABEL, ALG_TITLE_MINIMIZE,
    ALG_TITLE_MAXIMIZE, ALG_TITLE_CLOSE
} alg_title_part;
ALG_API alg_widget ALG_CALL alg_window_title_part(alg_window window, int32_t part);
ALG_API int  ALG_CALL alg_window_toggle_topmost(alg_window window);

/* 控件 */
ALG_API alg_widget ALG_CALL alg_container_create(alg_widget parent, const alg_rect* rect);
ALG_API alg_widget ALG_CALL alg_label_create(alg_widget parent, const alg_rect* rect, const char* text_utf8);
ALG_API alg_widget ALG_CALL alg_button_create(alg_widget parent, const alg_rect* rect, const char* text_utf8);
ALG_API void        ALG_CALL alg_widget_destroy(alg_widget widget);

/* NULL 和空串均清空文本。 */
ALG_API void ALG_CALL alg_widget_set_text(alg_widget widget, const char* text_utf8);
ALG_API void ALG_CALL alg_widget_set_bounds(alg_widget widget, const alg_rect* rect);
/* 自顶向下向子树派发 ALG_WE_RESIZE（让内置与外部动态注册的自定义布局类统一落定几何）。 */
ALG_API void ALG_CALL alg_widget_notify_resize(alg_widget widget);
/* 查询给定可用宽度下的内容理想尺寸，max_width <= 0 表示不限宽。测量期间不得修改控件树。
 * 标签/按钮使用实际文本排版，自定义控件可注册测量函数。传 NULL 恢复默认测量。 */
typedef alg_size (ALG_CALL *alg_measure_fn)(alg_widget widget, float max_width, void* user);
ALG_API alg_size ALG_CALL alg_widget_measure(alg_widget widget, float max_width);
ALG_API void ALG_CALL alg_widget_on_measure(alg_widget widget, alg_measure_fn fn, void* user);
ALG_API void ALG_CALL alg_widget_set_visible(alg_widget widget, int visible);
ALG_API int32_t ALG_CALL alg_widget_is_visible(alg_widget widget);
ALG_API void ALG_CALL alg_widget_set_enabled(alg_widget widget, int enabled);
ALG_API void ALG_CALL alg_widget_set_bg_color(alg_widget widget, alg_color color);
ALG_API void ALG_CALL alg_widget_set_text_color(alg_widget widget, alg_color color);
ALG_API void ALG_CALL alg_widget_set_font_size(alg_widget widget, float size);
/* 字号、字体族、字重和斜体对应样式属性 font-size、font-family、font-weight 和 font-italic。
   这些属性与交互状态无关。设置图标字体时，使用相应码位的 UTF-8 文本绘制图标，颜色沿用文字色。 */
#define ALG_STYLE_FONT_FAMILY   "font-family"     /* 串：字体族（UTF-8） */
#define ALG_STYLE_FONT_WEIGHT   "font-weight"     /* 数：400 常规 / 600 半粗 / 700 粗 */
#define ALG_STYLE_FONT_ITALIC   "font-italic"     /* 数：非 0 = 斜体 */
/* 单行文本过长时在末尾显示省略号。 */
#define ALG_STYLE_TEXT_ELLIPSIS "text-ellipsis"   /* 数：非 0 = 超出可用宽度就省略号 */

/* NULL 保持原值。空串清空字体族样式，已有排版不会因此立即切换字体。 */
ALG_API void ALG_CALL alg_widget_set_font_family(alg_widget widget, const char* family_utf8);
ALG_API void ALG_CALL alg_widget_set_font_weight(alg_widget widget, int32_t weight);
ALG_API void ALG_CALL alg_widget_set_font_italic(alg_widget widget, int italic);
ALG_API void ALG_CALL alg_widget_set_text_ellipsis(alg_widget widget, int ellipsis);
ALG_API void ALG_CALL alg_widget_set_text_wrap(alg_widget widget, int wrap);
ALG_API void ALG_CALL alg_widget_set_text_align(alg_widget widget, alg_halign h, alg_valign v);
ALG_API int  ALG_CALL alg_widget_kind_of(alg_widget widget);   /* alg_widget_kind，非法句柄返回 -1 */
/* 视觉状态按禁用、按下、选中、悬停、焦点、正常的优先级返回。 */
ALG_API int32_t ALG_CALL alg_widget_get_state(alg_widget widget);

typedef void (ALG_CALL *alg_click_fn)(alg_widget widget, void* user);
ALG_API void ALG_CALL alg_widget_on_click(alg_widget widget, alg_click_fn fn, void* user);

/* 先从焦点控件沿父链调用按键钩子。钩子返回非零值时停止派发，
   否则交给控件过程处理按键。 */
typedef int32_t (ALG_CALL *alg_key_fn)(alg_widget widget, int32_t key, int32_t shift, int32_t ctrl,
                                       int32_t alt, void* user);
ALG_API void ALG_CALL alg_widget_on_key(alg_widget widget, alg_key_fn fn, void* user);
/* 焦点变化回调。focused 非零表示获得焦点，0 表示失去焦点。 */
typedef void (ALG_CALL *alg_focus_fn)(alg_widget widget, int32_t focused, void* user);
ALG_API void ALG_CALL alg_widget_on_focus(alg_widget widget, alg_focus_fn fn, void* user);

/* 按钮主题（按状态调色板；替代"用亮度系数猜"的做法） */
/* 设置主题须传入完整尺寸。读取默认主题也兼容整块清零的输出对象。 */
typedef struct alg_button_theme {
    uint32_t  struct_size;                        /* = sizeof(alg_button_theme) */
    alg_color bg[ALG_STATE_COUNT];                /* 背景，按 alg_widget_state 索引 */
    alg_color border[ALG_STATE_COUNT];            /* 边框 */
    alg_color text[ALG_STATE_COUNT];              /* 文本 */

    float     radius;                             /* 圆角 */
    float     border_width;                       /* 0 = 不画边框 */

    /* 两端颜色的 alpha 均大于 0 时，渐变覆盖 bg[state] 并叠加当前状态的反馈色。 */
    alg_color bg_gradient_begin;
    alg_color bg_gradient_end;
    uint32_t  gradient_axis;                      /* 0 = 竖直, 1 = 水平 */

    float     press_offset_x, press_offset_y;     /* 按下时的内容偏移 */
    float     text_padding_x;                     /* 文本左右内边距 */
} alg_button_theme;

ALG_API void ALG_CALL alg_button_get_default_theme(alg_button_theme* out_theme);
/* 应用按钮主题。成功返回 1，传入非按钮控件或全零主题时返回 0。
   先调用 alg_button_get_default_theme 获取默认主题，再修改需要的字段。
   全零主题会使所有状态透明，设置失败时可调用 alg_last_error 查询原因。 */
ALG_API int  ALG_CALL alg_button_set_theme(alg_widget widget, const alg_button_theme* theme);

/* 按钮选中状态 */
ALG_API void ALG_CALL alg_button_set_checkable(alg_widget widget, int checkable);
ALG_API void ALG_CALL alg_button_set_checked(alg_widget widget, int checked);
ALG_API int  ALG_CALL alg_button_is_checked(alg_widget widget);

/* 焦点与键盘 */
ALG_API void        ALG_CALL alg_widget_set_focusable(alg_widget widget, int focusable);
ALG_API void        ALG_CALL alg_widget_set_focus(alg_widget widget);
ALG_API alg_widget ALG_CALL alg_window_focused_widget(alg_window window);

/* 光标 */
/* 控件默认光标为 ARROW。若要针对不同区域使用不同光标，请响应 ALG_WE_CURSOR_QUERY。 */
ALG_API void ALG_CALL alg_widget_set_cursor(alg_widget widget, alg_cursor cursor);

/* 返回指定窗口坐标的 alg_cursor。查询从命中的最深层控件沿父链进行，
   以首个有效的 ALG_WE_CURSOR_QUERY 响应为准。无人处理时使用命中控件的类光标。 */
ALG_API int32_t ALG_CALL alg_window_cursor_at(alg_window window, float x, float y);

/* 读取指针的最后位置，使用窗口坐标。位置有效时返回 1。 */
ALG_API int32_t ALG_CALL alg_window_pointer_pos(alg_window window, float* x, float* y);

/* 在绘制回调外按 owner 的字体样式测量文本，返回像素尺寸。max_width <= 0 时不限宽。 */
ALG_API alg_size ALG_CALL alg_window_measure_text(alg_window window, alg_widget owner,
                                                  const char* text_utf8, float max_width);

/* 查询排版后的行数与最宽行的宽度。判断是否换行时请查看行数。
   out_lines 和 out_widest 均可为 NULL。成功返回 1。
   后端不支持时返回 0，并将非空的 out_lines 指向的值置为 0。 */
ALG_API int32_t ALG_CALL alg_window_measure_text_lines(alg_window window, alg_widget owner,
                                                       const char* text_utf8, float max_width,
                                                       int32_t* out_lines, float* out_widest);

/* 返回控件所属窗口的句柄。没有所属窗口时返回 0。 */
ALG_API alg_window ALG_CALL alg_widget_window(alg_widget widget);

/* 输入事件注入 */
ALG_API void ALG_CALL alg_window_inject_key(alg_window window, alg_key key, int shift);
/* 注入带 Shift、Ctrl 和 Alt 状态的按键。 */
ALG_API void ALG_CALL alg_window_inject_key_ex(alg_window window, alg_key key, int shift,
                                               int ctrl, int alt);
/* 注入原生键码。Windows 使用 VK_*，X11 使用 KeySym。无对应 alg_key 时，key 可传 ALG_KEY_NONE。 */
ALG_API void ALG_CALL alg_window_inject_key_code(alg_window window, alg_key key, int32_t key_code,
                                                 int shift, int ctrl, int alt);
/* 向焦点控件注入以 NUL 结尾的 UTF-8 文本。 */
ALG_API void ALG_CALL alg_window_inject_text(alg_window window, const char* text_utf8);
/* 注入带修饰键状态的文本。修饰键仅对此次事件有效。 */
ALG_API void ALG_CALL alg_window_inject_text_ex(alg_window window, const char* text_utf8,
                                                int shift, int ctrl, int alt);
ALG_API void ALG_CALL alg_window_inject_tick(alg_window window, float dt_ms);
/* 在指定窗口坐标注入滚轮事件。正格数表示向上或向前，未处理的事件沿父链传递。 */
ALG_API void ALG_CALL alg_window_inject_wheel(alg_window window, float x, float y, float notches);

/* 向焦点控件注入输入法组字事件。该路径不调用平台输入法。 */

/* 开始组字时触发 ALG_WE_IME_START，按插入符位置定位输入法窗口。flags 为 ALG_IME_* 标志组合。 */
ALG_API void ALG_CALL alg_window_inject_ime_start(alg_window window, int32_t flags);
/* 组字中：`text_utf8` = 组字串（UTF-8），`caret` = 串内光标（字节偏移，越界会被夹住）。
   触发 `ALG_WE_IME_COMPOSITION`（只投给焦点控件）。 */
ALG_API void ALG_CALL alg_window_inject_ime_composition(alg_window window, const char* text_utf8,
                                                        int32_t caret, int32_t flags);
/* 取消组字：触发 `ALG_WE_IME_CANCEL`（Esc 语义；控件把未提交那段丢掉）。 */
ALG_API void ALG_CALL alg_window_inject_ime_cancel(alg_window window);
/* 通知平台输入法结束组字。commit 非零表示提交，0 表示取消。
   控件收到 ALG_WE_IME_CANCEL 后清理本地组字状态。未安装输入法时及 X11 后端不执行操作。 */
ALG_API void ALG_CALL alg_window_ime_notify(alg_window window, int32_t commit);

/* 自定义控件的绘制、事件处理和动画。 */

/* 画布：后端无关的不透明句柄（内部是 D2D 设备上下文 / Cairo 上下文） -- */
typedef struct alg_canvas alg_canvas;

ALG_API void ALG_CALL alg_canvas_clear(alg_canvas* canvas, alg_color color);
ALG_API void ALG_CALL alg_canvas_fill_rect(alg_canvas* canvas, const alg_rect* rect, alg_color color);
ALG_API void ALG_CALL alg_canvas_fill_round_rect(alg_canvas* canvas, const alg_rect* rect,
                                                float radius, alg_color color);
ALG_API void ALG_CALL alg_canvas_stroke_round_rect(alg_canvas* canvas, const alg_rect* rect,
                                                  float radius, alg_color color, float width);
/* 绘制直角矩形边框。width <= 0 时使用 1 像素线宽。 */
ALG_API void ALG_CALL alg_canvas_stroke_rect(alg_canvas* canvas, const alg_rect* rect,
                                            alg_color color, float width);
ALG_API void ALG_CALL alg_canvas_fill_round_rect_gradient(alg_canvas* canvas, const alg_rect* rect,
                                                         float radius, alg_color begin,
                                                         alg_color end, int32_t horizontal);
/* 多色标线性渐变。positions 与 colors 均含 n_stops 项，位置按升序排列。
   渐变轴的端点使用绝对像素坐标，可位于 rect 外。两端重合、色标少于两个或数组为空时不绘制。
   extend_wrap 非零时重复渐变，为 0 时延伸端点颜色。 */
ALG_API void ALG_CALL alg_canvas_fill_round_rect_gradient_stops(
    alg_canvas* canvas, const alg_rect* rect, float radius, const float* positions,
    const alg_color* colors, int32_t n_stops, float x0, float y0, float x1, float y1,
    int32_t extend_wrap);
/* 线性渐变圆角矩形描边：支持任意 N 色标、CSS 方向角（angle_deg：0=下→上，90=左→右，45=左下→右上）、
   可选柔和外辉光（glow_sigma > 0 时先画高斯微光层再叠锐利主体边）。
   positions 可传 NULL（自动按色标数等距分布）；n_stops < 2 或 colors 为空时不画；width <= 0 按 1 处理。 */
ALG_API void ALG_CALL alg_canvas_stroke_round_rect_gradient(
    alg_canvas* canvas, const alg_rect* rect, float radius, float width,
    const float* positions, const alg_color* colors, int32_t n_stops,
    float angle_deg, float glow_sigma);
/* 旋转扫描渐变圆角矩形描边（流光华彩动态边框原语）：支持任意 N 色标、起始旋转角 angle_deg（顺时针）、
   长宽比匀速补偿与可选高斯外辉光 glow_sigma。首尾色标相同即可首尾无缝衔接，配合帧时钟递增 angle_deg 即可旋转。
   positions 可传 NULL（自动等距分布）；n_stops < 2 或 colors 为空时不画；width <= 0 按 1 处理。 */
ALG_API void ALG_CALL alg_canvas_stroke_round_rect_sweep(
    alg_canvas* canvas, const alg_rect* rect, float radius, float width,
    const float* positions, const alg_color* colors, int32_t n_stops,
    float angle_deg, float glow_sigma);
ALG_API void ALG_CALL alg_canvas_fill_ellipse(alg_canvas* canvas, const alg_rect* rect, alg_color color);
/* 径向渐变椭圆：内圈 inner → 外圈 outer（软边涟漪 / 发光效果） */
ALG_API void ALG_CALL alg_canvas_fill_ellipse_gradient(alg_canvas* canvas, const alg_rect* rect,
                                                       alg_color inner, alg_color outer);
/* 填充圆环扇区（真圆弧单路径，无接缝/无端帽凸耳）：
   rect 是外圆/外椭圆外接矩形；r_in 是内半径（<= 0 画实心扇形/整椭圆，>= 短半轴不画；
   非正方形时按 r_in / min(rx, ry) 等比缩内椭圆）。
   角度制：0° = 3 点钟，正值顺时针，-90° = 12 点钟；|sweep_deg| >= 360 画无缝整圈。 */
ALG_API void ALG_CALL alg_canvas_fill_ring_sector(alg_canvas* canvas, const alg_rect* rect,
                                                  float r_in, float start_deg,
                                                  float sweep_deg, alg_color color);
/* 填充多边形。count < 3 时不绘制。凹多边形和自相交多边形按后端填充规则处理。 */
ALG_API void ALG_CALL alg_canvas_fill_polygon(alg_canvas* canvas, const alg_point* points,
                                              int32_t count, alg_color color);
/* 矢量路径（贝塞尔曲线 / 圆弧 / 路径截取 / 虚线描边 / 路径裁剪） */
typedef enum alg_path_op {
    ALG_PATH_MOVE_TO  = 0,  /* 移动到 (x0, y0) */
    ALG_PATH_LINE_TO  = 1,  /* 直线到 (x0, y0) */
    ALG_PATH_QUAD_TO  = 2,  /* 二次贝塞尔：控制点 (x0, y0)，终点 (x1, y1) */
    ALG_PATH_CUBIC_TO = 3,  /* 三次贝塞尔：控制点1 (x0, y0)，控制点2 (x1, y1)，终点 (x2, y2) */
    ALG_PATH_ARC_TO   = 4,  /* 椭圆弧：外接矩形 (x0, y0, w=x1, h=y1)，起点角 x2(度)，扫过角 y2(度) */
    ALG_PATH_CLOSE    = 5   /* 闭合当前子路径 */
} alg_path_op;

typedef struct alg_path_cmd {
    int32_t op;             /* alg_path_op */
    float   x0, y0;
    float   x1, y1;
    float   x2, y2;
} alg_path_cmd;

typedef enum alg_stroke_cap {
    ALG_CAP_BUTT   = 0,
    ALG_CAP_ROUND  = 1,
    ALG_CAP_SQUARE = 2
} alg_stroke_cap;

typedef enum alg_stroke_join {
    ALG_JOIN_MITER = 0,
    ALG_JOIN_ROUND = 1,
    ALG_JOIN_BEVEL = 2
} alg_stroke_join;

typedef enum alg_fill_rule {
    ALG_FILL_WINDING  = 0,
    ALG_FILL_EVEN_ODD = 1
} alg_fill_rule;

/* 描边、透视和滤镜描述均要求完整布局，兼容零尺寸。 */
typedef struct alg_path_stroke_desc {
    uint32_t     struct_size;       /* = sizeof(alg_path_stroke_desc) */
    float        width;             /* 线宽（<= 0 按 1.0） */
    int32_t      cap;               /* alg_stroke_cap */
    int32_t      join;              /* alg_stroke_join */
    float        miter_limit;       /* <= 0 默认 4.0 */
    /* 路径截取（Trim，对应 SVG stroke-dashoffset 路径生长动画）：
     * trim_enable == 0 时不截取（画整条路径，零初始化安全）；
     * trim_enable != 0 时按 [trim_start, trim_end] ∈ [0, 1] 截取。 */
    int32_t      trim_enable;
    float        trim_start;
    float        trim_end;
    int32_t      trim_inverted;     /* 0 = 画 [start, end]，非 0 = 画补集 [0, start] + [end, 1] */
    /* 虚线（Dash，可选）：intervals 长度为偶数 >= 2（实/虚交替像素长），dash_phase 为相位偏移 */
    const float* dash_intervals;
    int32_t      dash_count;
    float        dash_phase;
    /* 可选高斯外辉光（> 0 时先画高斯微光层再叠锐利主描边） */
    float        glow_sigma;
} alg_path_stroke_desc;

ALG_API void ALG_CALL alg_canvas_fill_path(alg_canvas* canvas, const alg_path_cmd* cmds,
                                           int32_t count, alg_color color, int32_t fill_rule);
ALG_API void ALG_CALL alg_canvas_stroke_path(alg_canvas* canvas, const alg_path_cmd* cmds,
                                             int32_t count, alg_color color,
                                             const alg_path_stroke_desc* desc);
ALG_API void ALG_CALL alg_canvas_push_clip_path(alg_canvas* canvas, const alg_path_cmd* cmds,
                                                int32_t count, int32_t fill_rule);

/* 裁剪与变换栈：必须成对调用 */
ALG_API void ALG_CALL alg_canvas_push_clip_rect(alg_canvas* canvas, const alg_rect* rect);
ALG_API void ALG_CALL alg_canvas_push_clip_round_rect(alg_canvas* canvas, const alg_rect* rect, float radius);
ALG_API void ALG_CALL alg_canvas_pop_clip(alg_canvas* canvas);
/* 2D 平移 / 旋转 / 缩放 / 斜切变换（与对应 pop_* 成对调用） */
ALG_API void ALG_CALL alg_canvas_push_translation(alg_canvas* canvas, float dx, float dy);
ALG_API void ALG_CALL alg_canvas_pop_translation(alg_canvas* canvas);
/* 绕 (cx, cy) 顺时针旋转 angle_deg 度（供弧形文字、公章、旋转图元与斜向坐标轴标签复用） */
ALG_API void ALG_CALL alg_canvas_push_rotation(alg_canvas* canvas, float angle_deg,
                                               float cx, float cy);
ALG_API void ALG_CALL alg_canvas_pop_rotation(alg_canvas* canvas);
/* 绕锚点 (cx, cy) 2D 缩放（支持负值镜像与挤压弹性缩放） */
ALG_API void ALG_CALL alg_canvas_push_scale(alg_canvas* canvas, float sx, float sy,
                                            float cx, float cy);
ALG_API void ALG_CALL alg_canvas_pop_scale(alg_canvas* canvas);
/* 绕锚点 (cx, cy) 2D 斜切（skew_x/skew_y 为切变系数） */
ALG_API void ALG_CALL alg_canvas_push_skew(alg_canvas* canvas, float skew_x, float skew_y,
                                           float cx, float cy);
ALG_API void ALG_CALL alg_canvas_pop_skew(alg_canvas* canvas);

/* 3D 透视矩阵变换（卡片翻转 / 硬币 / 翻页时钟 / 手风琴折叠） */
typedef struct alg_transform_3d {
    uint32_t struct_size;    /* = sizeof(alg_transform_3d) */
    float    cx, cy;         /* 透视与旋转锚点（例如卡片中心或铰链边） */
    float    perspective;    /* 视距（px，如 600.0；<= 0 表示正交投影无透视畸变） */
    float    rotate_x_deg;   /* 绕 X 轴旋转（度，正值：顶边后仰、底边前翘，与 CSS rotateX 一致） */
    float    rotate_y_deg;   /* 绕 Y 轴旋转（度，正值：右边后转、左边前转，与 CSS rotateY 一致） */
    float    rotate_z_deg;   /* 绕 Z 轴旋转（度，正值：顺时针，与 CSS rotateZ 一致） */
    float    translate_x;    /* 3D 空间平移 X（px） */
    float    translate_y;    /* 3D 空间平移 Y（px） */
    float    translate_z;    /* 3D 空间平移 Z（px，正值朝观察者靠近放大，与 CSS translateZ 一致） */
} alg_transform_3d;

ALG_API void ALG_CALL alg_canvas_push_perspective_3d(alg_canvas* canvas,
                                                     const alg_transform_3d* desc);
/* 直接压入行优先 4x4 透视变换矩阵（Skia 原生 SkM44::RowMajor，与 pop_transform 成对调用） */
ALG_API void ALG_CALL alg_canvas_push_matrix_44(alg_canvas* canvas, const float row_major_16[16]);
ALG_API void ALG_CALL alg_canvas_pop_transform(alg_canvas* canvas);

/* 图层透明度 / 模糊 / 阴影 / ColorMatrix（Gooey 液态融合）/ 背景毛玻璃 */
typedef enum alg_layer_filter_flags {
    ALG_FILTER_NONE             = 0,
    ALG_FILTER_BLUR             = 1 << 0, /* 高斯模糊（blur_sigma_x, blur_sigma_y） */
    ALG_FILTER_DROP_SHADOW      = 1 << 1, /* 投影（含原内容：shadow_dx/dy/sigma/color） */
    ALG_FILTER_DROP_SHADOW_ONLY = 1 << 2, /* 仅投影（不含原内容） */
    ALG_FILTER_COLOR_MATRIX     = 1 << 3, /* 5x4 归一化颜色矩阵（与 SVG feColorMatrix 同约定） */
    ALG_FILTER_BACKDROP         = 1 << 4, /* 背景滤镜（毛玻璃：对图层下方既有画面施加模糊/调色） */
    ALG_FILTER_OPACITY          = 1 << 5  /* 显式启用图层整体透明度 opacity（未设此位默认 1.0） */
} alg_layer_filter_flags;

typedef struct alg_layer_filter_desc {
    uint32_t  struct_size;       /* = sizeof(alg_layer_filter_desc) */
    uint32_t  flags;             /* ALG_FILTER_* 位组合 */
    float     opacity;           /* 图层整体透明度 [0, 1]（仅 ALG_FILTER_OPACITY 置位时生效） */
    float     blur_sigma_x;      /* 高斯模糊横向标准差（px） */
    float     blur_sigma_y;      /* 高斯模糊纵向标准差（<= 0 时自动等于 blur_sigma_x） */
    float     shadow_dx;         /* 投影 X 偏移（px） */
    float     shadow_dy;         /* 投影 Y 偏移（px） */
    float     shadow_sigma_x;    /* 投影横向模糊半径（px） */
    float     shadow_sigma_y;    /* 投影纵向模糊半径（<= 0 时自动等于 shadow_sigma_x） */
    alg_color shadow_color;      /* 投影颜色 */
    /* 5x4 行优先颜色矩阵（20 float，输入输出均为 [0, 1] 归一化 RGBA；第 5 列为归一化偏移）。
     * 例：Gooey 液态融合 = ALG_FILTER_BLUR | ALG_FILTER_COLOR_MATRIX，
     * 矩阵设为单位阵且末行 [0, 0, 0, 22, -9]（即 a' = 22*a - 9）。 */
    float     color_matrix[20];
} alg_layer_filter_desc;

/* 压入透明度离屏图层（alpha ∈ [0, 1]，bounds 可为 NULL；必须与 pop_layer 成对调用） */
ALG_API void ALG_CALL alg_canvas_push_opacity(alg_canvas* canvas, float alpha,
                                              const alg_rect* bounds);
/* 压入滤镜离屏图层（模糊 / 阴影 / ColorMatrix / Gooey 融合 / 毛玻璃；与 pop_layer 成对调用） */
ALG_API void ALG_CALL alg_canvas_push_filter_layer(alg_canvas* canvas, const alg_rect* bounds,
                                                   const alg_layer_filter_desc* desc);
ALG_API void ALG_CALL alg_canvas_pop_layer(alg_canvas* canvas);
/* 高性能圆角矩形投影（等价于 CSS box-shadow，含 spread 扩张，无需整层离屏缓存） */
ALG_API void ALG_CALL alg_canvas_draw_round_rect_shadow(alg_canvas* canvas, const alg_rect* rect,
                                                        float radius, float dx, float dy,
                                                        float blur_sigma, float spread,
                                                        alg_color color);
/* 文本：字体族/字号/粗斜体取自 owner 控件（用 alg_widget_set_font_size 等设置） */
ALG_API void   ALG_CALL alg_canvas_draw_text(alg_canvas* canvas, alg_widget owner,
                                            const char* text_utf8, const alg_rect* rect,
                                            alg_color color, alg_halign h, alg_valign v);
/* 使用 size_pt 覆盖字号，字体族、字重和斜体沿用 owner 的样式。
   成功返回 1。后端不支持或 size_pt <= 0 时按 owner 的字号绘制并返回 0。 */
ALG_API int32_t ALG_CALL alg_canvas_draw_text_sized(alg_canvas* canvas, alg_widget owner,
                                                   const char* text_utf8, const alg_rect* rect,
                                                   alg_color color, alg_halign h, alg_valign v,
                                                   float size_pt);
/* 同上，但用 weight（100..900，如 600 半粗 / 700 粗体）临时覆盖 owner 字重，不修改控件样式状态。
   用于活动文档标签、属性框分组标题、列表分组头等单控件内双字重排版。返回 1 = 已应用 weight。 */
ALG_API int32_t ALG_CALL alg_canvas_draw_text_weighted(alg_canvas* canvas, alg_widget owner,
                                                      const char* text_utf8, const alg_rect* rect,
                                                      alg_color color, alg_halign h, alg_valign v,
                                                      int32_t weight);
/* 艺术字 / 特效文字种类 */
typedef enum alg_text_effect_kind {
    ALG_TEXT_FX_PLAIN    = 0,  /* 普通填充 */
    ALG_TEXT_FX_OUTLINE  = 1,  /* 空心/描边字（fill.a == 0 为纯空心描边，否则填色+描边） */
    ALG_TEXT_FX_SHADOW   = 2,  /* 投影字 */
    ALG_TEXT_FX_CUBE3D   = 3,  /* 3D 立体挤出字 */
    ALG_TEXT_FX_GRADIENT = 4,  /* 线性渐变填充字（可选描边/投影） */
    ALG_TEXT_FX_EMBOSS   = 5,  /* 阳文浮雕（左上高光 + 右下暗影） */
    ALG_TEXT_FX_ENGRAVE  = 6   /* 阴文雕刻（左上暗影 + 右下高光） */
} alg_text_effect_kind;

typedef struct alg_text_effect_desc {
    int32_t   kind;               /* alg_text_effect_kind */
    float     size_pt;            /* <= 0 继承 owner 字号 */
    int32_t   weight;             /* <= 0 继承 owner 字重（100..900） */
    int32_t   italic;             /* 0/1 */
    alg_color fill;               /* 主填充色（OUTLINE 时 a=0 表示纯空心） */
    alg_color fill_end;           /* GRADIENT 终点色 */
    alg_color stroke;             /* 描边色（a=0 不描边） */
    float     stroke_width;       /* 描边线宽（px） */
    alg_color shadow;             /* 阴影/挤出/暗面色 */
    float     shadow_dx;          /* 阴影水平偏移（px） */
    float     shadow_dy;          /* 阴影垂直偏移（px） */
    int32_t   extrude_steps;      /* CUBE3D 挤出层数（默认 4..8） */
    float     gradient_angle_deg; /* GRADIENT 方向角（0=下→上, 90=左→右, 180=上→下） */
} alg_text_effect_desc;

ALG_API int32_t ALG_CALL alg_canvas_draw_text_effect(alg_canvas* canvas, alg_widget owner,
                                                     const char* text_utf8, const alg_rect* rect,
                                                     alg_halign h, alg_valign v,
                                                     const alg_text_effect_desc* desc);
ALG_API alg_size ALG_CALL alg_canvas_measure_text(alg_canvas* canvas, alg_widget owner,
                                                 const char* text_utf8, float max_width);

/* 查询画布排版后的行数与最宽行宽。返回 1 成功；0 表示后端不提供。 */
ALG_API int32_t ALG_CALL alg_canvas_measure_text_lines(alg_canvas* canvas, alg_widget owner,
                                                       const char* text_utf8, float max_width,
                                                       int32_t* out_lines, float* out_widest);

/* 返回画布排版后每个可视行的 UTF-8 字节起始偏移（含首行 0），返回总行数。 */
ALG_API int32_t ALG_CALL alg_canvas_text_line_starts(alg_canvas* canvas, alg_widget owner,
                                                     const char* text_utf8, float max_width,
                                                     int32_t* out_offsets, int32_t cap);

/* 系统剪贴板的纯文本接口。内部使用 UTF-8，行尾为 LF，Windows 后端自动转换 CRLF。
   alg_clipboard_get_text(win, NULL, 0) 查询字节数，不包括结尾的 NUL。
   提供缓冲区时，成功返回写入字节数并补 NUL。无文本、空间不足或 X11 等待超时时返回 0。
   alg_clipboard_set_text 成功返回 1，失败返回 0。 */
ALG_API int32_t ALG_CALL alg_clipboard_get_text(alg_window window, char* buf, int32_t cap);
ALG_API int32_t ALG_CALL alg_clipboard_set_text(alg_window window, const char* text_utf8);

/* 控件事件与控件类注册 */
typedef enum alg_widget_event {
    ALG_WE_PAINT = 0,      /* 使用 info->canvas 绘制控件。 */
    ALG_WE_POINTER_DOWN,   /* info->x / info->y 为控件内局部坐标 */
    ALG_WE_POINTER_UP,
    ALG_WE_POINTER_MOVE,
    ALG_WE_POINTER_LEAVE,
    ALG_WE_KEY_DOWN,       /* info->key + 修饰键（仅焦点控件） */
    ALG_WE_TICK,           /* info->delta = dt(ms)；返回非 0 = 还需下一帧 */
    ALG_WE_ACTIVATE,       /* 点击 / 空格 / 回车 触发的激活 */
    ALG_WE_DESTROY,        /* 即将销毁：在这里释放自定义资源 */
    /* 实例初始化。user_data 为清零的原始内存，C++ 成员初始化器不会自动执行。
       请在此事件中初始化实例状态。事件编号与触发顺序无关。 */
    ALG_WE_INIT,
    /* 字符输入仅发送给焦点控件。text_utf8 为以 NUL 结尾的 UTF-8 文本，仅在回调期间有效。
       可打印字符可能同时产生按键事件和文本事件。请在按键事件中处理导航和控制键，
       在文本事件中插入字符。编辑控件应处理空格按键，以免触发默认激活动作。 */
    ALG_WE_TEXT_INPUT,
    /* 控件获得或失去焦点时各触发一次。 */
    ALG_WE_FOCUS_IN,
    ALG_WE_FOCUS_OUT,
    /* 滚轮事件的 delta 单位为格，正值表示向上或向前。x、y 为控件局部坐标。
       先发送给指针下方的控件，返回 0 时沿父链继续传递。ALG_WE_TICK 的 delta 单位为毫秒。 */
    ALG_WE_WHEEL,
    /* 按指针的控件局部坐标查询光标。返回有效的正数编号指定光标形状。
       默认返回 0 表示未处理。注册时设置 ALG_WCF_EXPLICIT_CURSOR 后，0 明确指定箭头。
       负值或越界值表示继续沿父链查询。所有控件都未处理时使用命中控件的类光标。 */
    ALG_WE_CURSOR_QUERY,
    /* 右键按下。x、y 为局部坐标，buttons 含 ALG_MOUSE_BUTTON_RIGHT。
       只发送到命中控件，不触发激活、切换选中状态或向父控件传递。 */
    ALG_WE_POINTER_DOWN_RIGHT,
    /* 左键双击。x、y 为局部坐标，buttons 含 ALG_MOUSE_BUTTON_LEFT。
       控件仍会收到单次按下和释放事件，可分别处理单击选择与双击编辑。 */
    ALG_WE_DOUBLE_CLICK,
    /* 为输入法查询插入符矩形。从焦点控件沿父链查询，返回非零值表示已处理。
       将插入符左上角的控件局部坐标及行高写入 info->rect。没有插入符时返回 0。 */
    ALG_WE_CARET_RECT,
    /* 组字事件只发送给焦点控件。
       ALG_WE_IME_START 开始组字，窗口查询插入符位置以定位候选窗。
       ALG_WE_IME_COMPOSITION 的 text_utf8 为以 NUL 结尾的未提交文本，caret 为字节偏移。
       ime_flags 含 ALG_IME_SYSTEM_DRAWN 时，由系统绘制组字串。
       ALG_WE_IME_CANCEL 取消组字并丢弃未提交文本。提交的字符通过 ALG_WE_TEXT_INPUT 传递。 */
    ALG_WE_IME_START,
    ALG_WE_IME_COMPOSITION,
    ALG_WE_IME_CANCEL,
    /* 窗口或布局尺寸变化（自顶向下派发，info->x/y 为控件当前宽/高）：
       布局容器借此在 WM_SIZE / ConfigureNotify 当场同步结算孩子几何，无需等到下一帧绘制。 */
    ALG_WE_RESIZE,

    /* 触点原始事件。DOWN 返回非零表示自行处理，关闭该触点的自动手势与轻触激活。 */
    ALG_WE_CONTACT_DOWN, ALG_WE_CONTACT_MOVE, ALG_WE_CONTACT_UP, ALG_WE_CONTACT_CANCEL,
    /* 拖动位移以手指移动方向为正负。UPDATE 可把未消耗的位移传给父控件。 */
    ALG_WE_PAN_BEGIN, ALG_WE_PAN_UPDATE, ALG_WE_PAN_END, ALG_WE_PAN_CANCEL,
    ALG_WE_LONG_PRESS,
    /* 双指事件发给两个命中控件的最近公共祖先，坐标为双指中心。 */
    ALG_WE_PINCH_BEGIN, ALG_WE_PINCH_UPDATE, ALG_WE_PINCH_END, ALG_WE_PINCH_CANCEL
} alg_widget_event;

/* 系统绘制组字串时设置此位。控件仍需计算光标和滚动位置，避免重复绘制组字串。 */
#define ALG_IME_SYSTEM_DRAWN 0x1

/* 指针按钮位（alg_widget_event_info.buttons） */
#define ALG_MOUSE_BUTTON_LEFT  0x1u
#define ALG_MOUSE_BUTTON_RIGHT 0x2u
#define ALG_MOUSE_BUTTON_MIDDLE 0x4u

typedef struct alg_widget_event_info {
    alg_canvas* canvas;       /* 仅 ALG_WE_PAINT 有效 */
    float       x, y;         /* 控件内局部坐标 */
    int32_t     key;          /* alg_key */
    int32_t     shift, ctrl, alt;
    float       delta;        /* ALG_WE_TICK 的帧间隔(ms) */
    /* 仅 ALG_WE_TEXT_INPUT 有效。UTF-8 文本以 NUL 结尾。 */
    const char* text_utf8;
    /* 指针事件中的 ALG_MOUSE_BUTTON_* 位。POINTER_DOWN 为 LEFT，POINTER_DOWN_RIGHT 为 RIGHT。 */
    uint32_t    buttons;
    /* 仅 ALG_WE_CARET_RECT 有效。控件可在回调中将插入符的局部矩形写入此指针。 */
    alg_rect*   rect;
    /* 仅 ALG_WE_IME_COMPOSITION 有效：组字串内的光标（字节偏移）、以及 ALG_IME_* 位。
       追加在末尾。 */
    int32_t     caret;
    int32_t     ime_flags;
    /* 仅 ALG_WE_KEY_DOWN 有效。Windows 使用 VK_*，X11 使用 KeySym。
       热键可保存此值和 shift、ctrl、alt 三个修饰键状态。 */
    int32_t     key_code;
    int32_t device;         /* alg_pointer_device */
    uint32_t pointer_id;
    float pressure;
    uint64_t timestamp_ms;
    float dx, dy;           /* PAN_UPDATE 在本控件可消费的位移 */
    float scale;            /* 双指距离与起始距离之比 */
    /* 仅 PAN_UPDATE 可写，生命周期至回调结束。返回 0 继续向父控件传递剩余值。 */
    float* remaining_dx;
    float* remaining_dy;
} alg_widget_event_info;

/* 控件过程：返回非 0 表示"已处理"；ALG_WE_TICK 返回非 0 表示"还要下一帧" */
typedef int32_t (ALG_CALL *alg_widget_proc)(alg_widget self, int32_t event,
                                            const alg_widget_event_info* info, void* user);

#define ALG_WCF_INTERACTIVE 0x1u   /* 参与鼠标命中 */
#define ALG_WCF_FOCUSABLE   0x2u   /* 可聚焦（Tab 导航 + 收键盘） */
/* 单一点击目标在触摸或笔落下时即可显示 PRESSED，滚动或取消时复原。
   不产生额外按下事件，多区域控件仍由自身决定如何高亮。 */
#define ALG_WCF_PRESS_PREVIEW 0x8u
#define ALG_WCF_EXPLICIT_CURSOR 0x4u  /* 光标查询返回 0 指定箭头，返回 -1 留给父控件 */

/* 至少包含完整的 proc。user 缺失或不完整时按 NULL 处理。零尺寸沿用完整布局。 */
typedef struct alg_widget_class {
    uint32_t        struct_size;      /* = sizeof(alg_widget_class) */
    const char*     class_name_utf8;
    uint32_t        user_data_size;   /* 每个实例的私有数据字节数 */
    uint32_t        flags;            /* ALG_WCF_* */
    int32_t         cursor;           /* alg_cursor */
    alg_widget_proc proc;
    void*           user;
} alg_widget_class;

ALG_API int32_t     ALG_CALL alg_widget_class_register(alg_engine engine, const alg_widget_class* cls);
/* 注册过同名类之后，用类名创建实例（返回的句柄就是普通 alg_widget，所有通用 API 都能用） */
ALG_API alg_widget ALG_CALL alg_widget_create_ex(alg_widget parent, const char* class_name_utf8,
                                                 const alg_rect* rect);
/* 实例私有数据，大小由类定义的 user_data_size 指定。 */
ALG_API void*       ALG_CALL alg_widget_user_data(alg_widget widget);
/* 按添加顺序查询子控件。下标越界时返回 0。 */
ALG_API int32_t     ALG_CALL alg_widget_child_count(alg_widget widget);
ALG_API alg_widget ALG_CALL alg_widget_child_at(alg_widget widget, int32_t index);
/* 父控件句柄。根控件返回 0。 */
ALG_API alg_widget ALG_CALL alg_widget_parent(alg_widget widget);
/* 将子控件裁剪到当前控件的矩形内。默认关闭，允许绘制超出边界的内容和阴影。 */
ALG_API void        ALG_CALL alg_widget_set_clip_children(alg_widget widget, int clip);
ALG_API alg_rect    ALG_CALL alg_widget_get_bounds(alg_widget widget);
ALG_API const char* ALG_CALL alg_widget_get_text(alg_widget widget);
/* 文本版本号从 0 开始，文本变化时单调递增。重复设置相同内容不改变版本号。 */
ALG_API uint64_t    ALG_CALL alg_widget_text_revision(alg_widget widget);
/* 请求下一帧，用于动画。 */
ALG_API void        ALG_CALL alg_widget_request_frame(alg_widget widget, float delay_ms);
/* 只失效该控件矩形（状态变化时用；由系统合并脏区，避免整窗重绘） */
ALG_API void        ALG_CALL alg_widget_invalidate(alg_widget widget);
/* 只失效控件内的局部矩形（坐标以控件左上角为原点）。
 * 大表/树这类控件一次只改几行时用它，避免整控件重画。 */
ALG_API void        ALG_CALL alg_widget_invalidate_rect(alg_widget widget, const alg_rect* rect);

/* 图像句柄，可用作样式属性值。 */
typedef uint64_t alg_image;

/* 命名样式属性可保存数字、颜色、字符串或图像句柄。值未改变时不更新版本或重绘。
   查找顺序为当前状态、任意状态、调用方给出的默认值。声明式层负责样式规则的优先级。
   可用 alg_widget_set_style_color_all 为所有状态设置同一颜色。 */
#define ALG_STYLE_ANY_STATE (-1)          /* 该值对所有状态生效；具体状态项优先 */
#define ALG_STYLE_BACKGROUND    "background-color"
#define ALG_STYLE_TEXT_COLOR    "color"
#define ALG_STYLE_BORDER_COLOR  "border-color"
#define ALG_STYLE_BORDER_RADIUS "border-radius"
#define ALG_STYLE_BORDER_WIDTH  "border-width"
#define ALG_STYLE_PADDING_X     "padding-x"
#define ALG_STYLE_PADDING_Y     "padding-y"
#define ALG_STYLE_GRADIENT_START "gradient-start"
#define ALG_STYLE_GRADIENT_END   "gradient-end"
#define ALG_STYLE_GRADIENT_AXIS  "gradient-axis"    /* 0 = 纵向，非 0 = 横向 */
#define ALG_STYLE_BORDER_GRADIENT "border-gradient" /* 串：linear([角度,] 色1, 色2...) 或 sweep([角度,] 色1, 色2...) */
#define ALG_STYLE_BORDER_GLOW     "border-glow"     /* 数：边框外辉光高斯半径（px，0 = 关闭） */
#define ALG_STYLE_BORDER_SPIN     "border-spin"     /* 数：流光/渐变边框旋转速度（度/秒，0 = 静止） */
#define ALG_STYLE_PRESS_OFFSET_X "press-offset-x"
#define ALG_STYLE_PRESS_OFFSET_Y "press-offset-y"
#define ALG_STYLE_PRESS_DURATION "press-duration" /* 按钮触摸释放的过渡毫秒数，默认 110，0 立即复原 */
#define ALG_STYLE_FONT_SIZE      "font-size"
/* 图像属性：值可以是图像句柄（下面两个函数），声明式层会把 `background-image: @名字`
   解析成图像再写进来。与 `bg-anim-*` 配合时可对任意控件驱动横向精灵图多帧动画 */
#define ALG_STYLE_BACKGROUND_IMAGE "background-image"
#define ALG_STYLE_BG_ANIM_FRAMES   "bg-anim-frames" /* 数：横向精灵图帧数（>=2 启用逐帧动画） */
#define ALG_STYLE_BG_ANIM_FPS      "bg-anim-fps"    /* 数：逐帧背景动画帧率（默认 12 fps） */
#define ALG_STYLE_BG_ANIM_MODE     "bg-anim-mode"   /* 串："loop" / "once" / "hover-pingpong" */

ALG_API void ALG_CALL alg_widget_set_style_number(alg_widget widget, const char* name_utf8,
                                                 float value, int32_t state);
ALG_API void ALG_CALL alg_widget_set_style_color(alg_widget widget, const char* name_utf8,
                                                alg_color color, int32_t state);
/* 为任意状态写入颜色并清除各状态的单独设置。 */
ALG_API void ALG_CALL alg_widget_set_style_color_all(alg_widget widget, const char* name_utf8,
                                                     alg_color color);
ALG_API void ALG_CALL alg_widget_set_style_string(alg_widget widget, const char* name_utf8,
                                                 const char* value_utf8, int32_t state);
/* 图像句柄为 0 时清除该状态的图像。读取时若句柄已失效，返回 fallback。 */
ALG_API void ALG_CALL alg_widget_set_style_image(alg_widget widget, const char* name_utf8,
                                                alg_image image, int32_t state);
ALG_API float ALG_CALL alg_widget_style_number(alg_widget widget, const char* name_utf8,
                                              float fallback, int32_t state);
ALG_API alg_color ALG_CALL alg_widget_style_color(alg_widget widget, const char* name_utf8,
                                                 alg_color fallback, int32_t state);
/* 返回的指针在下次改该属性前有效（内核里的字符串视图，不是调用方要释放的东西） */
ALG_API const char* ALG_CALL alg_widget_style_string(alg_widget widget,
                                                    const char* name_utf8,
                                                    const char* fallback_utf8, int32_t state);
/* 取图像值；句柄失效（图像已销毁）或该状态没设过 → 返回 fallback（通常是 nullptr） */
ALG_API alg_image ALG_CALL alg_widget_style_image(alg_widget widget, const char* name_utf8,
                                                  alg_image fallback, int32_t state);
/* 查询指定状态是否显式设置过此属性。只设置了任意状态时，查询 HOVER 返回 0。 */
ALG_API int ALG_CALL alg_widget_style_has(alg_widget widget, const char* name_utf8,
                                          int32_t state);
/* 删除属性的全部状态项。切换主题时可用此操作清除旧值。 */
ALG_API void ALG_CALL alg_widget_reset_style(alg_widget widget, const char* name_utf8);
ALG_API void ALG_CALL alg_widget_clear_style(alg_widget widget);
/* 版本号：每次真实变化 +1。样式层用它判断"要不要重新求值/是否发生战斗" */
ALG_API uint32_t ALG_CALL alg_widget_style_revision(alg_widget widget);

/* 边框渐变与流光效果，适用于所有控件。 */
/* 给任意控件在指定状态槽（或 ALG_STYLE_ANY_STATE）设置多色标线性渐变边框。 */
ALG_API void ALG_CALL alg_widget_set_border_gradient(
    alg_widget widget, const alg_color* colors, int32_t n_stops,
    float angle_deg, int32_t state);
/* 给任意控件在指定状态槽设置旋转流光华彩边框（支持首尾闭合流光、转速与外辉光；离开状态自动停帧）。 */
ALG_API void ALG_CALL alg_widget_set_border_sweep(
    alg_widget widget, const alg_color* colors, int32_t n_stops,
    float start_angle_deg, float spin_deg_per_sec, float glow_sigma, int32_t state);
/* 清除控件所有状态槽上的渐变/流光边框装饰，恢复普通 border-color。 */
ALG_API void ALG_CALL alg_widget_clear_border_effect(alg_widget widget);

/* 多帧背景动画与精灵图，适用于所有控件。 */
typedef enum alg_frame_anim_mode {
    ALG_FRAME_ANIM_LOOP = 0,           /* 持续循环播放（0 -> N-1 -> 0） */
    ALG_FRAME_ANIM_ONCE = 1,           /* 播放一遍停在末帧（重设 playing=1 可重播） */
    ALG_FRAME_ANIM_HOVER_PINGPONG = 2  /* 悬停/按下正播 0->N-1，离开倒播 N-1->0，到端自动停帧 */
} alg_frame_anim_mode;

/* 追加一帧独立图像（duration_ms 为单帧时长毫秒，<= 0 默认 100ms）；返回当前总帧数。 */
ALG_API int32_t ALG_CALL alg_widget_add_anim_frame(
    alg_widget widget, alg_image image, float duration_ms);
/* 设置横向等宽精灵图动画（frame_count >= 2；fps <= 0 默认 12）。 */
ALG_API void ALG_CALL alg_widget_set_sprite_anim(
    alg_widget widget, alg_image sheet, int32_t frame_count,
    float fps, alg_frame_anim_mode mode);
/* 切换多帧动画的播放模式与播放状态（playing=0 暂停，playing=1 播放或重播 ONCE）。 */
ALG_API void ALG_CALL alg_widget_set_anim_mode(
    alg_widget widget, alg_frame_anim_mode mode, int32_t playing);
/* 清空通过 API 添加的多帧列表与精灵图动画。 */
ALG_API void ALG_CALL alg_widget_clear_anim_frames(alg_widget widget);
/* 查询当前播放到的帧序号（0-based；未配置多帧动画返回 -1）。 */
ALG_API int32_t ALG_CALL alg_widget_anim_frame_index(alg_widget widget);

/* 图像资源 */

/* 从文件加载（UTF-8 路径）。Windows/WIC 支持 PNG/JPEG/BMP/GIF；Linux/cairo 自带只有 PNG，
   能力差异用 alg_engine_backend_info 的 ALG_CAP_PNG / ALG_CAP_JPEG 查询 */
ALG_API alg_image  ALG_CALL alg_image_load(alg_engine engine, const char* path_utf8);
ALG_API alg_image  ALG_CALL alg_image_load_memory(alg_engine engine, const void* data, size_t size);
/* SVG 图标以目标像素尺寸光栅化。两维均为 0 取文档原始尺寸，单维为 0 时等比缩放。
 * 普通 alg_image_load 也能直接读取 .svg，alg_image_load_memory 自动识别 SVG。 */
ALG_API alg_image ALG_CALL alg_image_load_svg(alg_engine engine, const char* path_utf8,
                                             int32_t width, int32_t height);
ALG_API alg_image ALG_CALL alg_image_load_svg_memory(alg_engine engine, const void* data, size_t size,
                                                    int32_t width, int32_t height);
/* 直接从顶行优先 32 位预乘 Alpha BGRA 原始像素创建图像（无解码开销，供跨进程离屏帧缓冲与程序化位图直接输出）。 */
ALG_API alg_image  ALG_CALL alg_image_create_bgra(alg_engine engine, int32_t width, int32_t height,
                                                  const void* bgra_pixels, int32_t stride);
ALG_API void        ALG_CALL alg_image_destroy(alg_image image);
ALG_API alg_size    ALG_CALL alg_image_size(alg_image image);
/* 取控件所属引擎（自定义控件里加载图像需要它） */
ALG_API alg_engine ALG_CALL alg_widget_engine(alg_widget widget);

/* 图像绘制。src 为 NULL 时使用整张图，适用于直接绘制、矩形绘制和九宫格绘制。 */
ALG_API void ALG_CALL alg_canvas_draw_image(alg_canvas* canvas, alg_image image,
                                           const alg_rect* dst, uint8_t opacity);
ALG_API void ALG_CALL alg_canvas_draw_image_rect(alg_canvas* canvas, alg_image image,
                                                const alg_rect* dst, const alg_rect* src,
                                                uint8_t opacity);
/* 九宫格拉伸：四角不缩放、四边单向缩放、中心双向缩放。
   src 可为 NULL（用整张图）；给 src 就能对"精灵图里的某一格"做九宫格。
   实现在核外（拼 9 次 draw_image_rect），后端不必各写一遍 */
ALG_API void ALG_CALL alg_canvas_draw_image_nine(alg_canvas* canvas, alg_image image,
                                                const alg_rect* dst, const alg_rect* src,
                                                float margin_left, float margin_top,
                                                float margin_right, float margin_bottom,
                                                uint8_t opacity);

/* 缓动函数的输入进度为 0 至 1。back、bounce、elastic、spring 和 punch 的返回值可能超出此范围。
   示例 float eased = alg_easing_eval(ALG_EASE_OUT_CUBIC, t); */
typedef enum alg_easing_curve {
    ALG_EASE_LINEAR = 0,
    ALG_EASE_IN_QUAD, ALG_EASE_OUT_QUAD, ALG_EASE_IN_OUT_QUAD,
    ALG_EASE_IN_CUBIC, ALG_EASE_OUT_CUBIC, ALG_EASE_IN_OUT_CUBIC,
    ALG_EASE_IN_QUART, ALG_EASE_OUT_QUART, ALG_EASE_IN_OUT_QUART,
    ALG_EASE_IN_QUINT, ALG_EASE_OUT_QUINT, ALG_EASE_IN_OUT_QUINT,
    ALG_EASE_IN_SINE, ALG_EASE_OUT_SINE, ALG_EASE_IN_OUT_SINE,
    ALG_EASE_IN_CIRC, ALG_EASE_OUT_CIRC, ALG_EASE_IN_OUT_CIRC,
    ALG_EASE_IN_EXPO, ALG_EASE_OUT_EXPO, ALG_EASE_IN_OUT_EXPO,
    ALG_EASE_IN_BACK, ALG_EASE_OUT_BACK, ALG_EASE_IN_OUT_BACK,
    ALG_EASE_IN_BOUNCE, ALG_EASE_OUT_BOUNCE, ALG_EASE_IN_OUT_BOUNCE,
    ALG_EASE_IN_ELASTIC, ALG_EASE_OUT_ELASTIC, ALG_EASE_IN_OUT_ELASTIC,
    ALG_EASE_SPRING, ALG_EASE_PUNCH,
    ALG_EASE_CURVE_COUNT
} alg_easing_curve;

ALG_API float ALG_CALL alg_easing_eval(int32_t curve, float t);

ALG_API float ALG_CALL alg_easing_linear(float t);
ALG_API float ALG_CALL alg_easing_in_cubic(float t);
ALG_API float ALG_CALL alg_easing_out_cubic(float t);
ALG_API float ALG_CALL alg_easing_in_out_quad(float t);
ALG_API float ALG_CALL alg_easing_out_back(float t);

/* 可打断阻尼弹簧物理（Retargetable Damped Spring，帧率无关解析解）
 * 用于微交互的弹性手感：运动中途改 target 会保留当前 velocity 平滑转弯，不会生硬重置。
 * alg_spring_step 的返回值（1=仍在运动 / 0=已静止收敛）可直接作为 ALG_WE_TICK 返回值。 */
typedef struct alg_spring {
    float value;          /* 当前位置 */
    float velocity;       /* 当前速度（单位/秒） */
    float target;         /* 目标位置 */
    float response;       /* 响应周期（秒，<= 0 默认 0.35；越小越快越紧致） */
    float damping_ratio;  /* 阻尼比（<1 欠阻尼过冲，=1 临界阻尼，>1 过阻尼；<0 默认 0.75） */
    float rest_epsilon;   /* 收敛阈值（<= 0 默认 0.001） */
} alg_spring;

ALG_API void    ALG_CALL alg_spring_init(alg_spring* spring, float initial, float response,
                                         float damping_ratio);
ALG_API void    ALG_CALL alg_spring_set_target(alg_spring* spring, float target);
ALG_API void    ALG_CALL alg_spring_impulse(alg_spring* spring, float delta_velocity);
ALG_API void    ALG_CALL alg_spring_snap(alg_spring* spring, float value);
ALG_API int32_t ALG_CALL alg_spring_step(alg_spring* spring, float dt_ms);
ALG_API int32_t ALG_CALL alg_spring_is_active(const alg_spring* spring);

/* 运行时查询后端能力。 */
#define ALG_CAP_GPU         0x1u
#define ALG_CAP_COLOR_EMOJI 0x2u
#define ALG_CAP_TIMERS      0x4u   /* 支持动画帧调度 */
#define ALG_CAP_DPI_AWARE   0x8u
#define ALG_CAP_PNG         0x10u  /* 能解码 PNG */
#define ALG_CAP_JPEG        0x20u  /* 能解码 JPEG */
#define ALG_CAP_HOSTED      0x80u  /* 由宿主视图提供尺寸、轮询并读取 BGRA 帧 */
#define ALG_CAP_DESKTOP     0x40u  /* 编入多屏、系统主题、托盘等桌面服务 */

/* 后端信息和字体族查询要求完整输出对象，兼容整块清零的缓冲区。 */
typedef struct alg_backend_info {
    uint32_t struct_size;      /* = sizeof(alg_backend_info) */
    char     name[64];         /* 形如 "direct2d-1.1 + directwrite + win32 + comctl32 v6" */
    uint32_t flags;            /* ALG_CAP_* */
} alg_backend_info;

ALG_API int32_t ALG_CALL alg_engine_backend_info(alg_engine engine, alg_backend_info* out_info);

/* 系统字体族。type 的标志与 Win32 nFontType 对应，未识别时为 0。 */
#define ALG_FONT_TYPE_RASTER      0x0001u  /* = RASTER_FONTTYPE：位图字体，不可缩放 */
#define ALG_FONT_TYPE_DEVICE      0x0002u  /* = DEVICE_FONTTYPE */
#define ALG_FONT_TYPE_TRUETYPE    0x0004u  /* = TRUETYPE_FONTTYPE */
#define ALG_FONT_TYPE_PS_OPENTYPE 0x10000u /* = PS_OPENTYPE_FONTTYPE：CFF/PostScript 轮廓 */
#define ALG_FONT_TYPE_TT_OPENTYPE 0x20000u /* = TT_OPENTYPE_FONTTYPE */
#define ALG_FONT_TYPE_TYPE1       0x40000u /* = TYPE1_FONTTYPE */

/* 字体族实际提供的字形，不包括引擎合成的字形。 */
#define ALG_FONT_FACE_REGULAR     0x1u
#define ALG_FONT_FACE_BOLD        0x2u
#define ALG_FONT_FACE_ITALIC      0x4u
#define ALG_FONT_FACE_BOLD_ITALIC 0x8u

typedef struct alg_font_family {
    uint32_t struct_size;    /* = sizeof(alg_font_family) */
    uint32_t type;           /* ALG_FONT_TYPE_*（族级位；未识别为 0） */
    uint32_t faces;          /* ALG_FONT_FACE_* */
    char     name_utf8[128]; /* 字体族名（UTF-8，NUL 结尾；超长截断） */
} alg_font_family;

/* 返回已安装的字体族数量。列表按族名排序，后端不支持时返回 0。 */
ALG_API int32_t ALG_CALL alg_engine_font_family_count(alg_engine engine);
/* 按序号取第 index 个字体族。返回 1 = 取到（写 `out_family`），0 = 越界或后端给不出。 */
ALG_API int32_t ALG_CALL alg_engine_font_family_at(alg_engine engine, int32_t index,
                                                   alg_font_family* out_family);

/* 线程与 DPI */
/* 允许跨线程投递任务、查询所属线程和读取本线程诊断。其他 UI 操作只限 UI 线程。
 * 返回注册时的所属线程 ID，未注册或已停止接收任务时返回 0。用户回调不得抛出异常。 */
ALG_API uint32_t ALG_CALL alg_engine_thread_id(alg_engine engine);

/* 跨平台原生客户区宿主（Native Host）
   平台无关的原生视图接入接口（公共头不引入任何 OS 头文件）：
 *   * Windows : ALG_NATIVE_WIN32      -> handle = (uintptr_t)HWND
 *   * Linux   : ALG_NATIVE_X11        -> handle = X11 Window XID, display = Display*
 *               （Qt winId / wxWidgets / GTK XID 均经此接入）
 *   * Wayland : ALG_NATIVE_WAYLAND    -> handle = wl_surface*, display = wl_display*（预留）
 *   * macOS   : ALG_NATIVE_MACOS_VIEW -> handle = NSView*（预留）
 * 宿主原生视口自动受祖先 clip_children（含 MDI 客户区 / Tab / Dock / ScrollView）与
 * 更高 Z-order 自绘控件（上层 MDI 子窗 / 弹层菜单）的遮挡裁剪约束。 */
typedef enum alg_native_kind {
    ALG_NATIVE_NONE       = 0,
    ALG_NATIVE_WIN32      = 1,
    ALG_NATIVE_X11        = 2,
    ALG_NATIVE_WAYLAND    = 3,
    ALG_NATIVE_MACOS_VIEW = 4,
    ALG_NATIVE_CUSTOM     = 100
} alg_native_kind;

typedef struct alg_native_handle {
    int32_t   kind;     /* alg_native_kind */
    uintptr_t handle;   /* OS 原生视图句柄或外部对象指针 */
    uintptr_t display;  /* 平台显示连接（如 X11 Display* / wl_display*；Win32/macOS 为 0） */
} alg_native_handle;

/* 挂载已有原生子窗口时的行为位（可按位或组合） */
typedef enum alg_native_attach_flags {
    ALG_NATIVE_ATTACH_FREE              = 0,       /* 自由画布模式：保留子窗自身位置与尺寸 */
    ALG_NATIVE_ATTACH_FILL              = 1 << 0,  /* 铺满模式：跟随原生客户区视口自动缩放 */
    ALG_NATIVE_ATTACH_STRIP_FRAME       = 1 << 1,  /* 剥离原标题栏/边框转为纯净子窗 */
    ALG_NATIVE_ATTACH_RESTORE_ON_DETACH = 1 << 2,  /* 脱离或关窗时还原原父窗/样式/位置 */
    ALG_NATIVE_ATTACH_DESTROY_ON_CLOSE  = 1 << 3   /* 关闭宿主时同步关闭/销毁已挂载子窗 */
} alg_native_attach_flags;

/* 原生宿主同步快照，包含逻辑 DIP、物理像素和遮挡区列表。 */
typedef struct alg_native_host_state {
    alg_native_handle host;           /* 宿主原生视口句柄 */
    alg_rect          logical_rect;   /* 宿主逻辑矩形（未裁剪） */
    alg_rect          clip_rect;      /* 经祖先 / MDI 视口裁剪后的逻辑可见矩形 */
    alg_rect          pixel_rect;     /* 对应顶层原生客户区的物理像素矩形（含 title_height 与 DPI） */
    alg_rect          pixel_clip;     /* 裁剪后的物理像素视口 */
    float             dpi_scale;      /* 当前 DPI 缩放倍率 */
    int32_t           visible;        /* 最终可见性（0/1，综合祖先显隐与全遮挡） */
    int32_t           z_order;        /* 在同窗所有可见原生宿主中的层叠次序（越大越靠上） */
    const alg_rect*   occluders;      /* 盖在其上的自绘遮挡区（物理像素，相对 pixel_clip 原点） */
    int32_t           occluder_count; /* occluders 个数 */
} alg_native_host_state;

typedef void (ALG_CALL *alg_native_host_sync_fn)(alg_widget host,
                                                 const alg_native_host_state* state, void* user);
typedef void (ALG_CALL *alg_native_host_focus_fn)(alg_widget host, int32_t focused, void* user);
typedef void (ALG_CALL *alg_native_host_event_fn)(alg_widget host, void* user);

/* 外部框架适配器。可为 Qt、wxWidgets、WebView 等宿主提供裁剪和遮挡信息。 */
/* 至少包含完整的 on_sync 字段。其后的回调只读取完整字段，缺失按 NULL 处理。
   零尺寸沿用完整布局。传 NULL 给 alg_native_host_set_adapter 可解除绑定。 */
typedef struct alg_native_host_adapter {
    uint32_t                 struct_size;           /* = sizeof(alg_native_host_adapter) */
    alg_native_host_sync_fn  on_sync;               /* 每次几何/裁剪/遮挡/Z-order/DPI 变更时触发 */
    alg_native_host_focus_fn on_focus;              /* 焦点进入/离开宿主时触发 */
    alg_native_host_event_fn on_activate;           /* 原生视口内被点击激活时触发 */
    alg_native_host_event_fn on_attached_destroyed; /* 已挂载外部窗口自行关闭销毁时触发 */
    alg_native_host_event_fn on_destroy;            /* 宿主控件析构前触发 */
} alg_native_host_adapter;

/* 引擎级底层原生消息前置过滤钩子（Win32: MSG* / X11: XEvent* / macOS: NSEvent*）。
 * 返回非 0 时跳过系统默认处理。窗体设计器可以在这里拦截子控件的点击和拖放。 */
typedef int32_t (ALG_CALL *alg_native_message_filter_fn)(void* native_event, void* user);

/* 获取顶层窗口的标准化跨平台原生句柄（Win32: HWND；X11: 真实 Window XID + Display*）。 */
ALG_API alg_native_handle ALG_CALL alg_window_native_handle_info(alg_window window);
/* 安装/卸载引擎级底层原生消息前置过滤钩子（fn 为 NULL 表示卸载）。 */
ALG_API void ALG_CALL alg_engine_set_native_message_filter(alg_engine engine,
                                                           alg_native_message_filter_fn fn,
                                                           void* user);
/* 立刻重算并同步窗口内所有原生宿主的视口裁剪、上层自绘遮挡区与 Z-order。 */
ALG_API void ALG_CALL alg_window_sync_native_hosts(alg_window window);

/* 在任意父容器（含 MDI 子窗、Tab、Dock、Flex 布局）内创建跨平台原生客户区宿主控件。 */
ALG_API alg_widget ALG_CALL alg_native_host_create(alg_widget parent, const alg_rect* rect);
/* 读取原生客户区宿主视口本身的跨平台原生句柄（业务可将其作为父句柄自由创建原生子窗口/控件树）。 */
ALG_API alg_native_handle ALG_CALL alg_native_host_handle(alg_widget host);
/* 将一个已存在的原生窗口挂载进宿主视口（flags 为 alg_native_attach_flags 组合）。返回 1 成功。 */
ALG_API int32_t ALG_CALL alg_native_host_attach(alg_widget host, alg_native_handle child,
                                                uint32_t flags);
/* 脱离当前挂载的原生子窗口（restore_original 非 0 时还原其原父窗/样式/位置）。 */
ALG_API void ALG_CALL alg_native_host_detach(alg_widget host, int32_t restore_original);
/* 查询当前已通过 alg_native_host_attach 挂载的原生子窗口句柄（未挂载时 kind == ALG_NATIVE_NONE）。 */
ALG_API alg_native_handle ALG_CALL alg_native_host_attached(alg_widget host);
/* 挂接/卸载跨平台外部框架自定义适配器（adapter 为 NULL 表示卸载）。 */
ALG_API void ALG_CALL alg_native_host_set_adapter(alg_widget host,
                                                  const alg_native_host_adapter* adapter,
                                                  void* user);
/* 读取原生宿主最近一次同步的几何/裁剪/遮挡快照；返回 1 成功（遮挡区写入 out_occluders，最多 cap 条）。 */
ALG_API int32_t ALG_CALL alg_native_host_get_state(alg_widget host,
                                                   alg_native_host_state* out_state,
                                                   alg_rect* out_occluders,
                                                   int32_t occluder_cap);

/* 32/64 位通用回调辅助：将 64 位 alg_widget 句柄映射为可经 void* user 透传的 ABA 安全令牌。 */
ALG_API void*      ALG_CALL alg_widget_to_user(alg_widget widget);
ALG_API alg_widget ALG_CALL alg_widget_from_user(void* user_token);

#ifdef __cplusplus
} /* extern "C" */
#endif

/* 传输与桌面集成子头依赖上方定义的 alg_window / alg_point / ALG_API 等基础类型与宏，
 * 放在核心声明结束后统一导出，以保持仅包含 <algui/algui.h> 的兼容用法。 */
#include <algui/algui_transfer.h>
#include <algui/algui_desktop.h>

#endif /* ALGUI_ALGUI_H */
