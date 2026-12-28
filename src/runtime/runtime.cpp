#include "velocity/runtime.h"

#include "velocity/config.h"
#include "velocity/version.h"

#include <cstring>
#include <new>
#include <string>

struct velocity_runtime {
    velocity::Config cfg;
    bool initialized = false;
};

namespace {

void write_err(char* buf, size_t len, const std::string& msg) {
    if (buf == nullptr || len == 0) return;
    size_t n = msg.size() < len - 1 ? msg.size() : len - 1;
    std::memcpy(buf, msg.data(), n);
    buf[n] = '\0';
}

} // namespace

extern "C" {

int velocity_runtime_init(velocity_runtime** out, const char* config_path) {
    if (out == nullptr) return -1;
    *out = nullptr;
    auto* rt = new (std::nothrow) velocity_runtime();
    if (rt == nullptr) return -2;

    velocity::Status st = velocity::Status::success();
    if (config_path != nullptr) {
        st = velocity::load_config_file(config_path, rt->cfg);
    } else {
        rt->cfg = velocity::default_config();
        st = velocity::validate_config(rt->cfg);
    }
    if (!st) {
        delete rt;
        return -3;
    }
    rt->initialized = true;
    *out = rt;
    return 0;
}

void velocity_runtime_destroy(velocity_runtime* rt) {
    delete rt;
}

const char* velocity_runtime_version(void) {
    return VELOCITY_VERSION_STRING;
}

int velocity_runtime_abi_version(void) {
    return VELOCITY_ABI_VERSION;
}

int velocity_runtime_validate_config(const char* path, char* errbuf, size_t errlen) {
    if (path == nullptr) {
        write_err(errbuf, errlen, "null config path");
        return -1;
    }
    velocity::Config cfg;
    velocity::Status st = velocity::load_config_file(path, cfg);
    if (!st) {
        write_err(errbuf, errlen, st.message);
        return -1;
    }
    return 0;
}

int velocity_runtime_is_diagnostics_only(const velocity_runtime* rt) {
    if (rt == nullptr) return 1;
    const auto& c = rt->cfg;
    bool optimizations = c.optimization_enabled || c.opt_low_overhead_collector ||
                         c.opt_cache_static_queries;
    return optimizations ? 0 : 1;
}

} // extern "C"
