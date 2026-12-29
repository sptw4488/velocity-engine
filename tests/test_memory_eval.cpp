#include "velocity/memory_eval.h"

#include <chrono>
#include <cstdio>
#include <dlfcn.h>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

int failures = 0;

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

bool env_has_prefix(const std::vector<std::string>& env,
                    const std::string& prefix) {
    for (const auto& item : env) {
        if (item.rfind(prefix, 0) == 0) return true;
    }
    return false;
}

void test_library_path_validation() {
    std::string error;
    CHECK(!velocity::validate_memory_eval_library_path("", error));
    CHECK(!velocity::validate_memory_eval_library_path("libc.so.6", error));
    CHECK(!velocity::validate_memory_eval_library_path("/usr/lib", error));
    CHECK(!velocity::validate_memory_eval_library_path(
        "/usr/lib/libc.so.6:bad", error));
    CHECK(!velocity::validate_memory_eval_library_path(
        "/etc/hosts", error));
    std::string jemalloc = velocity::find_memory_eval_library("jemalloc");
    if (!jemalloc.empty()) {
        CHECK(velocity::validate_memory_eval_library_path(jemalloc, error));
        CHECK(jemalloc.front() == '/');
    }
    CHECK(velocity::find_memory_eval_library("unknown-allocator").empty());
    CHECK(velocity::find_memory_eval_library("glibc").empty());
}

std::string current_malloc_provider() {
    void* sym = ::dlsym(RTLD_DEFAULT, "malloc");
    if (!sym) return "";
    Dl_info info;
    if (::dladdr(sym, &info) == 0 || !info.dli_fname) return "";
    return info.dli_fname;
}

void test_parent_allocator_not_replaced() {
    std::string before = current_malloc_provider();
    CHECK(!before.empty());
    CHECK(before.find("velocityalloc") == std::string::npos);

    ::setenv("LD_PRELOAD", "/tmp/parent-preload-must-stay.so", 1);
    std::vector<std::string> env;
    std::string error;
    CHECK(velocity::build_isolated_child_env("", "", "", env, error));
    velocity::MemoryEvalChildResult child;
    CHECK(velocity::run_isolated_child("/bin/true", {}, env, 10, child));
    std::string jemalloc = velocity::find_memory_eval_library("jemalloc");
    (void)velocity::probe_memory_allocators("", false);
    const char* after_preload = std::getenv("LD_PRELOAD");
    CHECK(after_preload &&
          std::string(after_preload) == "/tmp/parent-preload-must-stay.so");
    CHECK(current_malloc_provider() == before);
    ::unsetenv("LD_PRELOAD");
    (void)jemalloc;
}

void test_isolated_env() {
    ::setenv("LD_PRELOAD", "/tmp/parent-should-not-leak.so", 1);
    ::setenv("LD_LIBRARY_PATH", "/tmp/parent-library-path", 1);
    ::setenv("VELOCITY_BENCH_PRELOAD_ALLOCATOR", "jemalloc", 1);
    ::setenv("VELOCITY_BENCH_PRELOAD_LIB", "libjemalloc.so.2", 1);
    ::setenv("VELOCITY_TEST_SECRET", "must-not-leak", 1);

    std::vector<std::string> env;
    std::string error;
    CHECK(velocity::build_isolated_child_env("", "", "", env, error));
    CHECK(env_has_prefix(env, "PATH="));
    CHECK(env_has_prefix(env, "LC_ALL=C"));
    CHECK(!env_has_prefix(env, "LD_PRELOAD="));
    CHECK(!env_has_prefix(env, "LD_LIBRARY_PATH="));
    CHECK(!env_has_prefix(env, "VELOCITY_BENCH_"));
    CHECK(!env_has_prefix(env, "VELOCITY_TEST_SECRET="));
    const char* parent_preload = std::getenv("LD_PRELOAD");
    CHECK(parent_preload &&
          std::string(parent_preload) == "/tmp/parent-should-not-leak.so");

    CHECK(!velocity::build_isolated_child_env(
        "/tmp/not-a-real-library.so", "jemalloc", "libjemalloc.so.2", env,
        error));
    CHECK(!velocity::build_isolated_child_env(
        "/tmp/not-a-real-library.so", "", "", env, error));
    CHECK(!velocity::build_isolated_child_env("", "jemalloc", "", env, error));
    CHECK(!velocity::build_isolated_child_env(
        "", "", "bad\nvalue", env, error));

    std::string jemalloc = velocity::find_memory_eval_library("jemalloc");
    if (!jemalloc.empty()) {
        CHECK(velocity::build_isolated_child_env(
            jemalloc, "jemalloc", "libjemalloc.so.2", env, error));
        CHECK(env_has_prefix(env, "LD_PRELOAD="));
        CHECK(env_has_prefix(env, "VELOCITY_BENCH_PRELOAD_ALLOCATOR=jemalloc"));
        CHECK(env_has_prefix(env, "VELOCITY_BENCH_PRELOAD_LIB=libjemalloc.so.2"));
    }
    ::unsetenv("LD_PRELOAD");
    ::unsetenv("LD_LIBRARY_PATH");
    ::unsetenv("VELOCITY_BENCH_PRELOAD_ALLOCATOR");
    ::unsetenv("VELOCITY_BENCH_PRELOAD_LIB");
    ::unsetenv("VELOCITY_TEST_SECRET");
}

void test_child_isolation_and_failures() {
    std::vector<std::string> env;
    std::string error;
    CHECK(velocity::build_isolated_child_env("", "", "", env, error));
    ::setenv("VELOCITY_TEST_SECRET", "must-not-leak", 1);

    velocity::MemoryEvalChildResult out;
    bool ok = velocity::run_isolated_child("/usr/bin/env", {}, env, 10, out);
    CHECK(ok);
    CHECK(out.ok);
    CHECK(out.pid > 0);
    CHECK(out.exit_code == 0);
    CHECK(contains(out.out, "LC_ALL=C"));
    CHECK(!contains(out.out, "VELOCITY_TEST_SECRET"));
    CHECK(!contains(out.out, "LD_PRELOAD="));
    ::unsetenv("VELOCITY_TEST_SECRET");

    out = velocity::MemoryEvalChildResult();
    CHECK(!velocity::run_isolated_child("/bin/false", {}, env, 10, out));
    CHECK(!out.ok);
    CHECK(out.exit_code == 1);
    CHECK(!out.error.empty());

    out = velocity::MemoryEvalChildResult();
    CHECK(!velocity::run_isolated_child("/no/such/helper", {}, env, 10, out));
    CHECK(!out.ok);
    CHECK(!out.error.empty());

    out = velocity::MemoryEvalChildResult();
    auto t0 = std::chrono::steady_clock::now();
    CHECK(!velocity::run_isolated_child("/bin/sleep", {"4"}, env, 1, out));
    auto t1 = std::chrono::steady_clock::now();
    CHECK(out.timed_out);
    CHECK(!out.ok);
    CHECK(out.pid > 0);
    double seconds = std::chrono::duration<double>(t1 - t0).count();
    CHECK(seconds < 3.5);
    CHECK(out.error.find("timed out") != std::string::npos);

    if (::access("/usr/bin/yes", X_OK) == 0) {
        out = velocity::MemoryEvalChildResult();
        CHECK(!velocity::run_isolated_child("/usr/bin/yes", {}, env, 5, out));
        CHECK(!out.ok);
        CHECK(out.error.find("capture limit") != std::string::npos);
    }
}

void test_probe() {
#ifdef VELOCITY_TEST_ALLOCATOR_BENCH
    const std::string helper = VELOCITY_TEST_ALLOCATOR_BENCH;
#else
    const std::string helper = "";
#endif
    auto disabled = velocity::probe_memory_allocators(helper, false);
    CHECK(disabled.size() >= 2u);
    bool saw_glibc = false;
    bool saw_velocity = false;
    for (const auto& a : disabled) {
        if (a.name == "glibc") {
            saw_glibc = true;
            CHECK(a.available);
            CHECK(a.enabled);
            CHECK(a.status == "ready");
        } else if (a.name == "velocity") {
            saw_velocity = true;
            CHECK(a.available);
            CHECK(!a.enabled);
            CHECK(a.status == "disabled");
        }
    }
    CHECK(saw_glibc);
    CHECK(saw_velocity);

    auto enabled = velocity::probe_memory_allocators(helper, true);
    for (const auto& a : enabled) {
        if (a.name == "velocity") {
            CHECK(a.available);
            CHECK(a.enabled);
            CHECK(a.status == "ready");
        }
    }

    auto missing = velocity::probe_memory_allocators("", false);
    for (const auto& a : missing) {
        CHECK(!a.available);
        CHECK(a.status == "unavailable");
        CHECK(!a.reason.empty());
    }
}

} // namespace

int main() {
    test_library_path_validation();
    test_parent_allocator_not_replaced();
    test_isolated_env();
    test_child_isolation_and_failures();
    test_probe();
    if (failures != 0) {
        std::fprintf(stderr, "%d memory_eval checks failed\n", failures);
        return 1;
    }
    std::printf("memory_eval unit tests passed\n");
    return 0;
}
