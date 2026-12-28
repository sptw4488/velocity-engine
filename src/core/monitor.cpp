#include "velocity/monitor.h"

#include "velocity/cpu.h"
#include "velocity/memory.h"
#include "velocity/platform.h"

#include <chrono>
#include <csignal>
#include <cstdio>
#include <ctime>
#include <sys/time.h>
#include <sstream>
#include <thread>

namespace velocity {
namespace {

volatile sig_atomic_t g_stop = 0;

void handle_signal(int) {
    g_stop = 1;
}

std::string wall_clock() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm {};
    localtime_r(&t, &tm);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%H:%M:%S", &tm);
    return std::string(buf);
}

} // namespace

int run_monitor(const Config& cfg, int interval_override_ms, int count, bool json_lines) {
    int interval = interval_override_ms > 0 ? interval_override_ms : cfg.telemetry_interval_ms;
    if (interval < 10) interval = 10;

    g_stop = 0;
    struct sigaction sa {};
    sa.sa_handler = handle_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    struct sigaction old_int {}, old_term {};
    sigaction(SIGINT, &sa, &old_int);
    sigaction(SIGTERM, &sa, &old_term);

    CpuCollectOptions copts;
    copts.cache_static = cfg.opt_cache_static_queries;
    copts.low_overhead = cfg.opt_low_overhead_collector;
    CpuSampler cpu_sampler(copts);
    (void)cpu_sampler.sample();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    if (!json_lines) {
        std::printf("# velocity-monitor profile=%s interval_ms=%d\n",
                    profile_name(cfg.profile), interval);
        std::printf("time     cpu%%   load1  mem_used%%  swap_used%%  cpu_pressure(mem)\n");
    }

    int samples = 0;
    while (!g_stop && (count <= 0 || samples < count)) {
        CpuSnapshot cpu = cpu_sampler.sample();
        MemorySnapshot mem = collect_memory();
        double mem_pct = mem.mem_total_kb > 0
                             ? 100.0 * static_cast<double>(mem.mem_total_kb - mem.mem_available_kb) /
                                   static_cast<double>(mem.mem_total_kb)
                             : 0.0;
        double swap_pct = mem.swap_total_kb > 0
                              ? 100.0 * static_cast<double>(mem.swap_total_kb - mem.swap_free_kb) /
                                    static_cast<double>(mem.swap_total_kb)
                              : 0.0;
        std::string cpu_p = cpu.pressure.available
                                ? format_double(cpu.pressure.some_avg10, 2)
                                : std::string("n/a");
        std::string mem_p = mem.pressure_available
                                ? format_double(mem.pressure_some_avg10, 2)
                                : std::string("n/a");
        std::string line;
        if (json_lines) {
            struct timeval tv {};
            gettimeofday(&tv, nullptr);
            long long epoch_ms = static_cast<long long>(tv.tv_sec) * 1000LL + tv.tv_usec / 1000;
            std::ostringstream o;
            o << "{\"timestamp_ms\": " << epoch_ms
              << ", \"cpu_percent\": " << format_double(cpu.busy_percent, 2)
              << ", \"load1\": " << format_double(cpu.load1, 2)
              << ", \"mem_used_percent\": " << format_double(mem_pct, 2)
              << ", \"swap_used_percent\": " << format_double(swap_pct, 2)
              << ", \"cpu_pressure_some_avg10\": "
              << (cpu.pressure.available ? format_double(cpu.pressure.some_avg10, 2) : std::string("null"))
              << ", \"memory_pressure_some_avg10\": "
              << (mem.pressure_available ? format_double(mem.pressure_some_avg10, 2) : std::string("null"))
              << "}\n";
            line = o.str();
        } else {
            line = wall_clock() + "  " + format_double(cpu.busy_percent, 1) + "  " +
                   format_double(cpu.load1, 2) + "  " + format_double(mem_pct, 1) + "  " +
                   format_double(swap_pct, 1) + "  " + cpu_p + "/" + mem_p + "\n";
        }
        std::fwrite(line.data(), 1, line.size(), stdout);
        std::fflush(stdout);
        ++samples;
        if (count > 0 && samples >= count) break;
        // Sleep in small slices so signal handling is responsive.
        int remaining = interval;
        while (remaining > 0 && !g_stop) {
            int slice = remaining > 50 ? 50 : remaining;
            std::this_thread::sleep_for(std::chrono::milliseconds(slice));
            remaining -= slice;
        }
    }

    sigaction(SIGINT, &old_int, nullptr);
    sigaction(SIGTERM, &old_term, nullptr);
    return 0;
}

} // namespace velocity
