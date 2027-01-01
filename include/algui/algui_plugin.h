/* AlGUI 外部控件插件统一头文件（一份源码，同时支持静态直连与动态函数表注入）。
   - 静态库构建（定义 ALGUI_PLUGIN_STATIC）：
       插件不打包也不链接 algui 本体，直接引用普通 C 符号 alg_*，
       最终由宿主链接器统一解析到进程唯一的 algui 静态库（零符号重定义、零体积膨胀）。
   - 动态模块构建（未定义 ALGUI_PLUGIN_STATIC）：
       通过宿主传入的 alg_plugin_host_ctx::host_api 函数表转发调用
       （零共享库依赖、与宿主共享同一个 alg_engine、句柄表与渲染画布）。 */
#ifndef ALGUI_ALGUI_PLUGIN_H
#define ALGUI_ALGUI_PLUGIN_H

#include <algui/algui_host_api.h>

#if defined(ALGUI_PLUGIN_STATIC)

static inline const alg_host_api* alg_plugin_host_api_(void) {
    return alg_host_api_get();
}
static inline int32_t alg_plugin_is_ready(void) { return 1; }

static inline alg_engine alg_plugin_bind_host_min(const alg_plugin_host_ctx* ctx, uint32_t min_size) {
    return alg_plugin_host_compatible(ctx, min_size) && ctx->host_api == alg_host_api_get()
        ? ctx->engine : 0;
}

#else /* 动态插件模式 */

/* 一个动态模块共享一个状态，不能让不同 .fne 或 .so 意外共用存储。
 * 绑定与释放都在宿主 UI 线程进行，同一宿主的多个引擎可同时存活。 */
typedef struct alg_plugin_binding_ {
    const alg_host_api* api;
    uint32_t refs;
} alg_plugin_binding_;

#if defined(_MSC_VER)
__declspec(selectany) alg_plugin_binding_ alg_plugin_state_ = { NULL, 0 };
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((weak, visibility("hidden"))) alg_plugin_binding_ alg_plugin_state_ = { NULL, 0 };
#else
static alg_plugin_binding_ alg_plugin_state_ = { NULL, 0 };
#endif

static inline const alg_host_api* alg_plugin_host_api_(void) {
    return alg_plugin_state_.api;
}
static inline int32_t alg_plugin_is_ready(void) { return alg_plugin_state_.api != NULL; }

static inline void ALG_CALL alg_plugin_release_host_(void* user) {
    alg_plugin_binding_* binding = (alg_plugin_binding_*)user;
    if (binding->refs && --binding->refs == 0) binding->api = NULL;
}

/* 需要兼容较短的 v2 函数表时，以 ALG_HOST_API_SIZE_THROUGH(最后所需的函数) 指定最小长度。
 * 其他可选接口必须先用 ALG_HOST_API_HAS 检查。失败不改变其他存活引擎的绑定。 */
static inline alg_engine alg_plugin_bind_host_min(const alg_plugin_host_ctx* ctx, uint32_t min_size) {
    if (!alg_plugin_host_compatible(ctx, min_size)) return 0;
    const alg_host_api* api = ctx->host_api;
    alg_plugin_binding_* binding = &alg_plugin_state_;
    if ((binding->api && binding->api != api) || binding->refs == UINT32_MAX) return 0;
    if (!api->pfn_alg_engine_on_release(ctx->engine, alg_plugin_release_host_, binding)) return 0;
    binding->api = api;
    ++binding->refs;
    return ctx->engine;
}

#endif /* ALGUI_PLUGIN_STATIC */

static inline alg_engine alg_plugin_bind_host(const alg_plugin_host_ctx* ctx) {
    return alg_plugin_bind_host_min(ctx, (uint32_t)sizeof(alg_host_api));
}

#if !defined(ALGUI_PLUGIN_STATIC)
/* 动态插件分发宏依赖 algui_host_api.h 中的原始原型声明与上方定义的 alg_plugin_host_api_()，
 * 因此必须在全部内联辅助函数定义之后再展开，避免宏改写本文件内的符号。 */
#include <algui/algui_plugin_dispatch.h>
#endif

#endif /* ALGUI_ALGUI_PLUGIN_H */
