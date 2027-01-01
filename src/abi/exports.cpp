#include "algui_host_api_init_gen.h"

extern "C" ALG_API const alg_host_api* ALG_CALL alg_host_api_get(void) {
    return &alg::abi_detail::host_api_table();
}
