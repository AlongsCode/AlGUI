#include "access.h"
#include "result.h"
#include "core/engine.h"
#include "backend/backend.h"
#include "../../extras/base/edit_box_builtin.h"
#include "../../extras/rich_text/rich_text_ctl.h"
#include <cstdio>
#include <cstring>
#include <memory>
#include <unordered_map>

using namespace algui::abi;

namespace {
struct NativeMsgFilterBridge {
    alg_native_message_filter_fn fn = nullptr;
    void*                        user = nullptr;
};

std::unordered_map<const alg::Engine*, NativeMsgFilterBridge>& native_msg_filters() {
    static std::unordered_map<const alg::Engine*, NativeMsgFilterBridge> map;
    return map;
}

alg::Result<void> post_task(alg_engine engine, alg_task_fn fn, void* user, alg_task_fn release) {
    if (!fn) return alg::fail(alg::ErrorCode::invalid_argument, "alg_engine_post_ex");
    alg::Dispatcher::Callback cleanup;
    if (release) cleanup = [=] { release(user); };
    if (!alg::Dispatcher::post(engine, [=] { fn(user); }, std::move(cleanup)))
        return alg::fail(alg::ErrorCode::unavailable, "alg_engine_post_ex");
    return {};
}
} // namespace

extern "C" {

// 引擎
alg_engine ALG_CALL alg_engine_create(const alg_engine_desc* desc) {
    if (desc != nullptr && desc->struct_size != 0 && desc->struct_size < sizeof(alg_engine_desc)) {
        set_global_error("alg_engine_create: struct_size 过小");
        return 0;
    }
    alg::EngineConfig cfg;
    if (desc != nullptr && desc->default_font_utf8 != nullptr) cfg.default_font_utf8 = desc->default_font_utf8;
    if (desc != nullptr && desc->default_font_size > 0.0f) cfg.default_font_size = desc->default_font_size;

    auto engine = std::make_unique<alg::Engine>();
    if (!engine->init(cfg)) {
        return 0;
    }
    const auto handle = engine_handle(engine.get());
    if (!algui_edit_box_register_builtin(handle) || !algui_rich_text_register_builtin(handle))
        return 0;
    engine.release();
    return handle;
}

void ALG_CALL alg_engine_destroy(alg_engine engine) {
    alg::Engine* eng = as_engine(engine);
    if (!eng || eng->dispatcher.destroy_requested) return;
    // A host may deliver input outside run/pump. There is no outer drive_engine
    // call to defer deletion to in that case.
    if (!eng->dispatcher.running && eng->delivering()) {
        alg::report_error(alg::ErrorCode::unavailable, "alg_engine_destroy");
        return;
    }
    eng->dispatcher.destroy_requested = true;
    if (eng->dispatcher.running) {
        eng->quit();
        return;
    }
    native_msg_filters().erase(eng);
    delete eng;
}

int32_t ALG_CALL alg_engine_on_release(alg_engine engine, alg_task_fn release, void* user) {
    auto* e = as_engine(engine);
    if (!e || !release || e->dispatcher.destroy_requested) return 0;
    e->on_release([=] { release(user); });
    return 1;
}

const char* ALG_CALL alg_last_error(alg_engine engine) {
    (void)engine;
    return alg::last_diagnostic;
}

static int drive_engine(alg_engine engine, int* next_wait_ms) {
    alg::Engine* e = as_engine(engine);
    if (!e) return -1;
    const int rc = e->run(next_wait_ms);
    if (e->dispatcher.destroy_requested && !e->dispatcher.running) {
        native_msg_filters().erase(e);
        delete e;
    }
    return rc;
}

int ALG_CALL alg_run(alg_engine engine) {
    return drive_engine(engine, nullptr);
}

int32_t ALG_CALL alg_engine_run_modal(alg_engine engine, alg_modal_pred_fn keep_running,
                                      void* user) {
    alg::Engine* e = as_engine(engine);
    if (!e || !keep_running) return -1;
    return e->run_modal([keep_running, user]() { return keep_running(user) != 0; });
}

int32_t ALG_CALL alg_engine_pump(alg_engine engine, int32_t* next_wait_ms) {
    int wait = -1;
    const int result = drive_engine(engine, &wait);
    if (next_wait_ms) *next_wait_ms = result == 1 ? wait : -1;
    return result;
}

int32_t ALG_CALL alg_engine_wait_sources(alg_engine engine, alg_wait_source* out, int32_t capacity) {
    auto* e = as_engine(engine);
    if (!e) return -1;
    if (capacity < 0 || (!out && capacity)) {
        alg::report_error(alg::ErrorCode::invalid_argument, "alg_engine_wait_sources");
        return -1;
    }
    if (!e->dispatcher.attached()) return 0;
    const auto sources = e->platform().wait_sources();
    for (int i = 0; i < capacity && i < sources.count; ++i)
        out[i] = {sources.entries[i].value, sources.entries[i].events};
    return sources.count;
}

void ALG_CALL alg_quit(alg_engine engine) {
    if (alg::Engine* e = as_engine(engine)) e->quit();
}

int32_t ALG_CALL alg_engine_post_ex(alg_engine engine, alg_task_fn fn, void* user, alg_task_fn release) {
    return alg::to_abi(post_task(engine, fn, user, release));
}

int32_t ALG_CALL alg_engine_post(alg_engine engine, alg_task_fn fn, void* user) {
    return alg_engine_post_ex(engine, fn, user, nullptr);
}

alg_timer ALG_CALL alg_timer_start(alg_engine engine, uint32_t delay, uint32_t interval,
                                  alg_timer_fn fn, void* user) {
    auto* e = as_engine(engine);
    if (!e) return 0;
    if (!fn) {
        alg::report_error(alg::ErrorCode::invalid_argument, "alg_timer_start");
        return 0;
    }
    return e->dispatcher.start_timer(delay, interval, [=](uint64_t id) { fn(engine, id, user); });
}

int32_t ALG_CALL alg_timer_cancel(alg_engine engine, alg_timer timer) {
    auto* e = as_engine(engine);
    return e && timer && e->dispatcher.cancel_timer(timer);
}

uint32_t ALG_CALL alg_engine_thread_id(alg_engine engine) {
    return alg::Dispatcher::owner_thread(engine);
}

// 多窗口查询与关闭事件注入
int32_t ALG_CALL alg_engine_window_count(alg_engine engine) {
    const auto* e = reinterpret_cast<const alg::Engine*>(
        alg::engine_handles().get(static_cast<alg::Handle>(engine), alg::HandleTag::Engine));
    return e != nullptr ? e->window_count() : 0;
}

// 后端能力
int32_t ALG_CALL alg_engine_backend_info(alg_engine engine, alg_backend_info* out_info) {
    if (engine == 0 || out_info == 0) return 0;
    if (out_info->struct_size != 0 && out_info->struct_size < sizeof(alg_backend_info)) {
        set_global_error("alg_engine_backend_info: struct_size 过小");
        return 0;
    }
    const auto* e = reinterpret_cast<const alg::Engine*>(
        alg::engine_handles().get(static_cast<alg::Handle>(engine), alg::HandleTag::Engine));
    if (e == nullptr) {
        set_global_error("alg_engine_backend_info: engine 句柄无效");
        return 0;
    }
    const alg::Capabilities caps = e->capabilities();

    std::memset(out_info->name, 0, sizeof(out_info->name));
    if (caps.backend_name != nullptr) {
        std::snprintf(out_info->name, sizeof(out_info->name), "%s", caps.backend_name);
    }
    out_info->struct_size = sizeof(alg_backend_info);
    out_info->flags = (caps.gpu_accelerated ? ALG_CAP_GPU : 0u) |
                      (caps.color_emoji ? ALG_CAP_COLOR_EMOJI : 0u) |
                      (caps.frame_scheduling ? ALG_CAP_TIMERS : 0u) |
                      (caps.dpi_awareness ? ALG_CAP_DPI_AWARE : 0u) |
                      (caps.image_png ? ALG_CAP_PNG : 0u) |
                      (caps.image_jpeg ? ALG_CAP_JPEG : 0u) |
#ifdef ALGUI_HOSTED
                      ALG_CAP_HOSTED |
#endif
                      (ALGUI_DESKTOP_SERVICES ? ALG_CAP_DESKTOP : 0u);
    return 1;
}

// 系统字体族
int32_t ALG_CALL alg_engine_font_family_count(alg_engine engine) {
    // `engine == nullptr` 不当错误处理：契约里 0 就是"给不出"（照 measure_text_lines 的哨兵）
    if (engine == 0) return 0;
    const auto* e = reinterpret_cast<const alg::Engine*>(
        alg::engine_handles().get(static_cast<alg::Handle>(engine), alg::HandleTag::Engine));
    if (e == nullptr) return 0;
    return e->font_family_count();
}

int32_t ALG_CALL alg_engine_font_family_at(alg_engine engine, int32_t index,
                                           alg_font_family* out_family) {
    if (engine == 0 || out_family == 0) return 0;
    if (out_family->struct_size != 0 && out_family->struct_size < sizeof(alg_font_family)) {
        set_global_error("alg_engine_font_family_at: struct_size 过小");
        return 0;
    }
    const auto* e = reinterpret_cast<const alg::Engine*>(
        alg::engine_handles().get(static_cast<alg::Handle>(engine), alg::HandleTag::Engine));
    if (e == nullptr) return 0;

    alg::FontFamilyInfo info;
    if (!e->font_family_at(index, info)) return 0;

    std::memset(out_family, 0, sizeof(*out_family));
    out_family->struct_size = sizeof(alg_font_family);
    out_family->type  = info.type;
    out_family->faces = info.faces;
    const size_t n = info.name_utf8.size() < sizeof(out_family->name_utf8) - 1
                         ? info.name_utf8.size()
                         : sizeof(out_family->name_utf8) - 1;
    std::memcpy(out_family->name_utf8, info.name_utf8.data(), n);
    out_family->name_utf8[n] = '\0';
    return 1;
}
} // extern "C"

namespace {
bool native_msg_filter_thunk(void* native_event, void* user) {
    auto* eng = static_cast<const alg::Engine*>(user);
    auto& map = native_msg_filters();
    auto it = map.find(eng);
    if (it == map.end() || it->second.fn == nullptr) return false;
    return alg::invoke_callback("native_msg_filter", [&] { return it->second.fn(native_event, it->second.user); }) != 0;
}
} // namespace

extern "C" {

void ALG_CALL alg_engine_set_native_message_filter(alg_engine engine,
                                                   alg_native_message_filter_fn fn,
                                                   void* user) {
    alg::Engine* eng = as_engine(engine);
    if (eng == nullptr) return;
    auto& map = native_msg_filters();
    if (fn == nullptr) {
        map.erase(eng);
        eng->set_native_message_filter(nullptr, nullptr);
    } else {
        map[eng] = NativeMsgFilterBridge{fn, user};
        eng->set_native_message_filter(&native_msg_filter_thunk, eng);
    }
}

} // extern "C"
