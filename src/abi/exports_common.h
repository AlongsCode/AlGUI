#pragma once

#include "core/error.h"

#include <new>

// Calls inside the library keep their original C++ unwinding semantics. Catch
// only at the outer C boundary, after local RAII cleanup has run.
namespace alg::abi_detail {
template<typename T>
inline T failure() noexcept { return T{}; }
template<> inline void failure<void>() noexcept {}
} // namespace alg::abi_detail

#define ALGUI_ENTRY(result, name, params, args, fallback)                                      \
    extern "C" result ALG_CALL alg_private_##name params;                                      \
    extern "C" ALG_API result ALG_CALL name params {                                           \
        try { return alg_private_##name args; }                                                \
        catch (const std::bad_alloc&) { alg::report_error(alg::ErrorCode::out_of_memory, #name); } \
        catch (...) { alg::report_error(alg::ErrorCode::internal, #name); }                    \
        return fallback;                                                                       \
    }
