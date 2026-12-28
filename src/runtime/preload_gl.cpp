// Opt-in GLX/EGL swap instrumentation.
// Activated only when VELOCITY_GL_INSTRUMENT=1 is set in the process environment.
// Uses safe dlsym(RTLD_NEXT, ...) resolution and a thread-local recursion guard.
// No blocking work is done inside the rendering hook; telemetry is stored in a
// bounded lock-free buffer and written at process exit.

#include "velocity/frame_stats.h"
#include "velocity/json.h"
#include "velocity/platform.h"

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dlfcn.h>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace {

constexpr size_t kMaxIntervals = 8192;

struct GlState {
    std::atomic<int> init_state{0}; // 0 unknown, 1 inactive, 2 active
    std::atomic<uint64_t> swap_count{0};
    std::atomic<uint64_t> glx_swaps{0};
    std::atomic<uint64_t> egl_swaps{0};
    std::atomic<uint64_t> dropped{0};
    std::atomic<uint64_t> sample_counter{0};
    std::atomic<int64_t> last_ns{0};
    std::atomic<uint64_t> intervals[kMaxIntervals];
    std::atomic<bool> registered{false};
    std::mutex write_mutex;

    GlState() {
        for (auto& v : intervals) v.store(0, std::memory_order_relaxed);
    }
};

GlState& state() {
    static GlState s;
    return s;
}

int64_t monotonic_ns() {
    struct timespec ts {};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
}

void write_report() {
    GlState& s = state();
    const char* out = std::getenv("VELOCITY_GL_OUTPUT");
    if (!out || *out == '\0') return;
    std::lock_guard<std::mutex> lock(s.write_mutex);
    if (s.swap_count.load(std::memory_order_acquire) == 0) return;

    uint64_t count = s.sample_counter.load(std::memory_order_acquire);
    size_t available = count < kMaxIntervals ? static_cast<size_t>(count) : kMaxIntervals;
    std::vector<double> intervals_ms;
    intervals_ms.reserve(available);
    for (size_t i = 0; i < available; ++i) {
        uint64_t v = s.intervals[i].load(std::memory_order_relaxed);
        intervals_ms.push_back(static_cast<double>(v) / 1e6);
    }
    auto stats = velocity::compute_frame_stats(intervals_ms);

    std::ofstream o(out);
    if (!o) return;
    o << "{\n"
      << "  \"instrumentation\": \"glx_egl_swap\",\n"
      << "  \"swap_count\": " << s.swap_count.load() << ",\n"
      << "  \"glx_swaps\": " << s.glx_swaps.load() << ",\n"
      << "  \"egl_swaps\": " << s.egl_swaps.load() << ",\n"
      << "  \"recorded_intervals\": " << available << ",\n"
      << "  \"dropped_intervals\": " << s.dropped.load() << ",\n"
      << "  \"stats\": {\n"
      << "    \"samples\": " << stats.sample_count << ",\n"
      << "    \"mean_ms\": " << velocity::format_double(stats.mean_ms, 4) << ",\n"
      << "    \"p50_ms\": " << velocity::format_double(stats.p50_ms, 4) << ",\n"
      << "    \"p95_ms\": " << velocity::format_double(stats.p95_ms, 4) << ",\n"
      << "    \"p99_ms\": " << velocity::format_double(stats.p99_ms, 4) << ",\n"
      << "    \"p999_ms\": " << velocity::format_double(stats.p999_ms, 4) << ",\n"
      << "    \"1pct_low_fps\": " << velocity::format_double(stats.low1_fps, 2) << ",\n"
      << "    \"0.1pct_low_fps\": " << velocity::format_double(stats.low01_fps, 2) << "\n"
      << "  },\n"
      << "  \"intervals_ms\": [";
    for (size_t i = 0; i < intervals_ms.size(); ++i) {
        if (i) o << ", ";
        o << velocity::format_double(intervals_ms[i], 4);
    }
    o << "],\n"
      << "  \"limitations\": \"Swap intervals are CPU-side submission timestamps, not GPU execution or display timing.\"\n"
      << "}\n";
}

void ensure_registered() {
    GlState& s = state();
    if (!s.registered.exchange(true)) {
        std::atexit(write_report);
    }
}

bool is_active() {
    GlState& s = state();
    int st = s.init_state.load(std::memory_order_acquire);
    if (st == 0) {
        const char* enable = std::getenv("VELOCITY_GL_INSTRUMENT");
        bool active = enable != nullptr && enable[0] == '1';
        s.init_state.store(active ? 2 : 1, std::memory_order_release);
        if (active) ensure_registered();
        st = active ? 2 : 1;
    }
    return st == 2;
}

void record_swap(bool is_glx) {
    GlState& s = state();
    int64_t now = monotonic_ns();
    s.swap_count.fetch_add(1, std::memory_order_relaxed);
    if (is_glx) s.glx_swaps.fetch_add(1, std::memory_order_relaxed);
    else s.egl_swaps.fetch_add(1, std::memory_order_relaxed);
    int64_t prev = s.last_ns.exchange(now, std::memory_order_relaxed);
    if (prev != 0 && now > prev) {
        uint64_t interval = static_cast<uint64_t>(now - prev);
        uint64_t idx = s.sample_counter.fetch_add(1, std::memory_order_relaxed);
        if (idx < kMaxIntervals) {
            s.intervals[idx].store(interval, std::memory_order_relaxed);
        } else {
            s.dropped.fetch_add(1, std::memory_order_relaxed);
        }
    }
}

template <typename Fn>
Fn resolve_next(const char* name) {
    void* sym = dlsym(RTLD_NEXT, name);
    Fn fn = nullptr;
    static_assert(sizeof(fn) == sizeof(sym), "function pointer size mismatch");
    std::memcpy(&fn, &sym, sizeof(fn));
    return fn;
}

} // namespace

extern "C" {

// GLX signature: void glXSwapBuffers(Display* dpy, GLXDrawable drawable)
__attribute__((visibility("default"))) void glXSwapBuffers(void* dpy, unsigned long drawable) {
    static auto real = resolve_next<void (*)(void*, unsigned long)>("glXSwapBuffers");
    static thread_local bool in_hook = false;
    if (in_hook) {
        if (real) real(dpy, drawable);
        return;
    }
    in_hook = true;
    if (is_active()) record_swap(true);
    if (real) real(dpy, drawable);
    in_hook = false;
}

// EGL signature: EGLBoolean eglSwapBuffers(EGLDisplay dpy, EGLSurface surface)
__attribute__((visibility("default"))) unsigned int eglSwapBuffers(void* dpy, void* surface) {
    static auto real = resolve_next<unsigned int (*)(void*, void*)>("eglSwapBuffers");
    static thread_local bool in_hook = false;
    if (in_hook) {
        return real ? real(dpy, surface) : 0;
    }
    in_hook = true;
    if (is_active()) record_swap(false);
    unsigned int result = real ? real(dpy, surface) : 0;
    in_hook = false;
    return result;
}

} // extern "C"
