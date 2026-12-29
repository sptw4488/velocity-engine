#include "velocity/config.h"
#include "velocity/cpu.h"
#include "velocity/cpu_process.h"
#include "velocity/gpu.h"
#include "velocity/frame_trace.h"
#include "velocity/frame_stats.h"
#include "velocity/memory.h"
#include "velocity/platform.h"
#include "velocity/profiles.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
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

void test_config_defaults() {
    velocity::Config cfg = velocity::default_config();
    CHECK(cfg.profile == velocity::ProfileId::Diagnostics);
    CHECK(cfg.telemetry_enabled == false);
    CHECK(cfg.optimization_enabled == false);
    CHECK(cfg.velocity_memory_evaluation == false);
    CHECK(velocity::validate_config(cfg).ok);
    CHECK(velocity::config_to_text(cfg).find("[memory_evaluation]") !=
          std::string::npos);
}

void test_config_memory_evaluation() {
    velocity::Config cfg;
    auto st = velocity::parse_config_text(
        "[general]\nprofile = diagnostics\n"
        "[memory_evaluation]\nvelocity_memory = true\n", cfg);
    CHECK(st.ok);
    CHECK(cfg.velocity_memory_evaluation == true);
    CHECK(velocity::config_to_text(cfg).find("velocity_memory = true") !=
          std::string::npos);

    velocity::Config wrong;
    auto bad = velocity::parse_config_text(
        "[diagnostics]\nvelocity_memory = true\n", wrong);
    CHECK(!bad.ok);
    CHECK(bad.message.find("must be in [memory_evaluation]") !=
          std::string::npos);

    velocity::Config bad_bool;
    auto bad2 = velocity::parse_config_text(
        "[memory_evaluation]\nvelocity_memory = perhaps\n", bad_bool);
    CHECK(!bad2.ok);
}

void test_config_parse_valid() {
    const char* text =
        "[general]\n"
        "profile = gaming\n"
        "telemetry_interval_ms = 250\n"
        "telemetry_enabled = true\n"
        "[diagnostics]\n"
        "gpu = false\n";
    velocity::Config cfg;
    auto st = velocity::parse_config_text(text, cfg);
    CHECK(st.ok);
    CHECK(cfg.profile == velocity::ProfileId::Gaming);
    CHECK(cfg.telemetry_interval_ms == 250);
    CHECK(cfg.telemetry_enabled == true);
    CHECK(cfg.gpu_diagnostics == false);
}

void test_config_rejects_unknown_key() {
    velocity::Config cfg;
    auto st = velocity::parse_config_text("[general]\nnot_a_key = 1\n", cfg);
    CHECK(!st.ok);
    CHECK(st.message.find("unknown key") != std::string::npos);
}

void test_config_rejects_bad_bool() {
    velocity::Config cfg;
    auto st = velocity::parse_config_text("[general]\ntelemetry_enabled = maybe\n", cfg);
    CHECK(!st.ok);
}

void test_config_rejects_diagnostics_optimization() {
    velocity::Config cfg;
    auto st = velocity::parse_config_text(
        "[general]\nprofile = diagnostics\n"
        "[optimization]\nenabled = true\nlow_overhead_collector = true\n", cfg);
    CHECK(!st.ok);
}

void test_config_rejects_bad_range() {
    velocity::Config cfg;
    auto st = velocity::parse_config_text("[general]\ntelemetry_interval_ms = 1\n", cfg);
    CHECK(!st.ok);
}

void test_percentiles() {
    std::vector<double> times;
    for (int i = 1; i <= 100; ++i) times.push_back(static_cast<double>(i));
    auto s = velocity::compute_frame_stats(times);
    CHECK(s.sample_count == 100);
    CHECK(std::fabs(s.min_ms - 1.0) < 1e-9);
    CHECK(std::fabs(s.max_ms - 100.0) < 1e-9);
    CHECK(std::fabs(s.p50_ms - 50.5) < 1e-6);
    CHECK(std::fabs(s.p90_ms - 90.1) < 1e-6);
    CHECK(std::fabs(s.p99_ms - 99.01) < 1e-6);
    CHECK(s.low1_fps > 0.0);
}

void test_percentile_empty() {
    auto s = velocity::compute_frame_stats({});
    CHECK(s.sample_count == 0);
    CHECK(s.p99_ms == 0.0);
}

void test_low_fps_monotonic() {
    std::vector<double> times;
    for (int i = 0; i < 1000; ++i) times.push_back(10.0);
    times.back() = 100.0;
    auto s = velocity::compute_frame_stats(times);
    CHECK(s.low1_fps < 100.0); // 1% includes the slow frame
    CHECK(s.low01_fps < s.low1_fps + 1e-6);
}

void test_platform_parsing() {
    uint64_t v = 0;
    CHECK(velocity::parse_u64("12345", v) && v == 12345);
    CHECK(!velocity::parse_u64("12x", v));
    CHECK(!velocity::parse_u64("", v));
    double d = 0.0;
    CHECK(velocity::parse_double("1.5", d) && std::fabs(d - 1.5) < 1e-9);
    CHECK(velocity::trim_copy("  hi \n") == "hi");
}

void test_task_stat_parser() {
    const std::string line =
        "1234 (my (thread)) S 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 "
        "21 22 23 24 25 26 27 28 29 30 31 32 33 34 35 36 37 38 39";
    velocity::ThreadCpuStat ts;
    CHECK(velocity::parse_task_stat_line(line, ts));
    CHECK(ts.name == "my (thread)");
    CHECK(ts.state == 'S');
    CHECK(ts.minflt == 7);
    CHECK(ts.majflt == 9);
    CHECK(ts.utime_ticks == 11);
    CHECK(ts.stime_ticks == 12);
    CHECK(ts.last_cpu == 36);
    CHECK(!velocity::parse_task_stat_line("garbage", ts));
}

void test_schedstat_parser() {
    uint64_t run = 0, delay = 0;
    CHECK(velocity::parse_schedstat_line("100 200 3", run, delay));
    CHECK(run == 100);
    CHECK(delay == 200);
    CHECK(!velocity::parse_schedstat_line("bad", run, delay));
}

void test_process_sampler_self() {
    velocity::ProcessCpuSampler sampler(0);
    auto first = sampler.sample();
    CHECK(first.accessible);
    CHECK(first.pid == static_cast<int>(::getpid()));
    CHECK(first.thread_count >= 1);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    auto second = sampler.sample();
    CHECK(second.accessible);
    CHECK(second.thread_count >= 1);
    CHECK(second.process_cpu_percent >= 0.0);
    CHECK(second.interval_seconds > 0.0);
    bool found_self = false;
    for (const auto& t : second.threads) {
        if (t.tid == static_cast<int>(::getpid())) found_self = true;
        CHECK(t.cpu_percent >= 0.0);
    }
    CHECK(found_self);
    CHECK(second.perf.available || !second.perf.unavailable_reason.empty());
}

void test_process_sampler_thread_perf() {
    velocity::ProcessCpuSampler sampler(0, true);
    (void)sampler.sample();
    std::thread worker([]() {
        for (int i = 0; i < 20; ++i) {
            volatile unsigned long x = 0;
            for (int j = 0; j < 200000; ++j) x = x + static_cast<unsigned long>(j);
            (void)x;
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    auto snap = sampler.sample();
    worker.join();
    CHECK(snap.accessible);
    CHECK(snap.per_thread_perf_requested);
    CHECK(snap.thread_count >= 2);
    if (snap.per_thread_perf_available) {
        bool saw_thread_perf = false;
        for (const auto& t : snap.threads) {
            if (t.perf.available) {
                saw_thread_perf = true;
                CHECK(t.perf.page_faults >= t.perf.page_faults_delta);
            } else {
                CHECK(!t.perf.unavailable_reason.empty());
            }
        }
        CHECK(saw_thread_perf);
    } else {
        CHECK(!snap.per_thread_perf_reason.empty());
    }
    // Process-wide counters must remain functional independently.
    CHECK(snap.perf.available || !snap.perf.unavailable_reason.empty());
}

void test_process_sampler_invalid_pid() {
    velocity::ProcessCpuSampler sampler(99999999);
    auto snap = sampler.sample();
    CHECK(!snap.accessible);
    CHECK(!snap.error.empty());
}

void test_smaps_and_maps_parsers() {
    const char* smaps =
        "00400000-7ffc0000 r-xp 00000000 00:00 0\n"
        "Rss:               100 kB\n"
        "Pss:                80 kB\n"
        "Shared_Clean:       20 kB\n"
        "Shared_Dirty:        0 kB\n"
        "Private_Clean:      10 kB\n"
        "Private_Dirty:      70 kB\n"
        "Swap:                5 kB\n"
        "Anonymous:          60 kB\n"
        "AnonHugePages:       0 kB\n"
        "PageTables:          4 kB\n";
    velocity::ProcessMemory pm;
    CHECK(velocity::parse_smaps_rollup(smaps, pm));
    CHECK(pm.rss_kb == 100);
    CHECK(pm.pss_kb == 80);
    CHECK(pm.shared_clean_kb == 20);
    CHECK(pm.private_dirty_kb == 70);
    CHECK(pm.swap_kb == 5);
    CHECK(pm.page_tables_kb == 4);

    const char* maps =
        "00400000-00401000 r-xp 00000000 08:01 123 /usr/bin/app\n"
        "7f0000000000-7f0000001000 rw-p 00000000 00:00 0 \n"
        "7ffc00000000-7ffc00002000 rw-p 00000000 00:00 0 [stack]\n";
    velocity::ProcessMemory m;
    velocity::analyze_maps_text(maps, m);
    CHECK(m.maps_available);
    CHECK(m.mapping_count == 3);
    CHECK(m.file_mappings == 1);
    CHECK(m.anon_mappings == 2);
    CHECK(m.exec_mappings == 1);
}

void test_process_memory_self() {
    auto pm = velocity::collect_process_memory(0);
    CHECK(pm.accessible);
    CHECK(pm.pid == static_cast<int>(::getpid()));
    CHECK(pm.rss_kb > 0);
    CHECK(!pm.allocator_contention_note.empty());
}

void test_gpu_sysfs_fixture() {
    namespace fs = std::filesystem;
    fs::path dir = fs::temp_directory_path() / "velocity-gpu-fixture";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "hwmon" / "hwmon0", ec);
    {
        std::ofstream(dir / "gpu_busy_percent") << "42\n";
        std::ofstream(dir / "mem_info_vram_total") << "8589934592\n";
        std::ofstream(dir / "mem_info_vram_used") << "1073741824\n";
        std::ofstream(dir / "hwmon" / "hwmon0" / "temp1_input") << "55000\n";
        std::ofstream(dir / "hwmon" / "hwmon0" / "power1_average") << "25000000\n";
    }
    velocity::GpuTelemetry t;
    CHECK(velocity::probe_sysfs_telemetry(dir.string(), "amdgpu", t));
    CHECK(t.utilization_percent && *t.utilization_percent == 42.0);
    CHECK(t.vram_total_bytes && *t.vram_total_bytes == 8589934592.0);
    CHECK(t.temperature_c && *t.temperature_c == 55.0);
    CHECK(t.power_watts && *t.power_watts == 25.0);

    fs::path intel = fs::temp_directory_path() / "velocity-gpu-intel-fixture";
    fs::remove_all(intel, ec);
    fs::create_directories(intel / "gt" / "gt0", ec);
    { std::ofstream(intel / "gt" / "gt0" / "rps_cur_freq_mhz") << "900\n"; }
    velocity::GpuTelemetry ti;
    CHECK(velocity::probe_sysfs_telemetry(intel.string(), "i915", ti));
    CHECK(ti.frequency_mhz && *ti.frequency_mhz == 900.0);
    CHECK(!ti.utilization_percent);

    velocity::GpuTelemetry tu;
    CHECK(!velocity::probe_sysfs_telemetry(dir.string(), "unknown-driver", tu));
    CHECK(!tu.unavailable_reason.empty());
    fs::remove_all(dir, ec);
    fs::remove_all(intel, ec);

    auto info = velocity::detect_gpus();
    auto telemetry = velocity::collect_gpu_telemetry(info);
    CHECK(telemetry.size() == info.devices.size());
    for (const auto& g : telemetry) {
        CHECK(!g.device.card.empty());
    }
}

void test_config_and_trace_limits() {
    namespace fs = std::filesystem;
    fs::path tmp = fs::temp_directory_path() / "velocity-rc-limits-test";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp, ec);

    // Oversized config file must be rejected.
    fs::path big_cfg = tmp / "huge.conf";
    {
        std::ofstream o(big_cfg);
        o << "[general]\nprofile = diagnostics\n";
        std::string pad(1024 * 1024 + 64, '#');
        o << pad << "\n";
    }
    velocity::Config cfg;
    auto st = velocity::load_config_file(big_cfg.string(), cfg);
    CHECK(!st.ok);
    CHECK(st.message.find("exceeds") != std::string::npos);

    // Directory as config must be rejected (must be a regular file).
    auto dir_st = velocity::load_config_file(tmp.string(), cfg);
    CHECK(!dir_st.ok);

    // Malformed trace: non-finite/large values are rejected, missing file errors.
    auto tr = velocity::parse_frame_trace_text("frame,1e400\nframe,nan\nframe,16600000\n");
    CHECK(tr.frame_ms.size() == 1);
    CHECK(tr.invalid_lines == 2);
    velocity::FrameTrace loaded;
    std::string err;
    CHECK(!velocity::load_frame_trace_file((tmp / "missing.trace").string(), loaded, err));
    CHECK(!err.empty());

    // Bracket-prefixed mappings count as anonymous.
    velocity::ProcessMemory pm;
    velocity::analyze_maps_text(
        "7f0000000000-7f0000001000 rw-p 00000000 00:00 0 [anon:buf]\n", pm);
    CHECK(pm.mapping_count == 1);
    CHECK(pm.anon_mappings == 1);

    fs::remove_all(tmp, ec);
}

void test_frame_trace_parsing() {
    const std::string csv =
        "# comment\n"
        "frame,16600000\n"
        "frame,20000000\n"
        "submit,1000000\n"
        "present,500000\n"
        "wait,2000000\n"
        "gpu,3000000\n"
        "bogus,1\n"
        "notanumber\n";
    auto trace = velocity::parse_frame_trace_text(csv);
    CHECK(trace.format == "csv");
    CHECK(trace.frame_ms.size() == 2);
    CHECK(trace.submit_ms.size() == 1);
    CHECK(trace.present_ms.size() == 1);
    CHECK(trace.wait_ms.size() == 1);
    CHECK(trace.gpu_ms.size() == 1);
    CHECK(trace.invalid_lines == 2);
    auto a = velocity::analyze_frame_trace(trace);
    CHECK(a.frame.sample_count == 2);
    CHECK(a.has_gpu);
    CHECK(a.wait_total_ms > 1.9 && a.wait_total_ms < 2.1);

    const std::string json = "{\"intervals_ms\": [10.0, 20.0, 30.0]}";
    auto jt = velocity::parse_frame_trace_text(json);
    CHECK(jt.format == "json");
    CHECK(jt.frame_ms.size() == 3);
    CHECK(jt.frame_ms[1] == 20.0);

    std::string err;
    velocity::FrameTrace loaded;
    CHECK(velocity::load_frame_trace_file(
        std::string(VELOCITY_TEST_FIXTURE_DIR) + "/frames.csv", loaded, err));
    auto la = velocity::analyze_frame_trace(loaded);
    CHECK(la.frame.sample_count == 100);
    CHECK(la.invalid_lines == 1);
}

void test_cpu_collect_options() {
    velocity::CpuCollectOptions opts{true, true};
    velocity::CpuSampler sampler(opts);
    auto first = sampler.sample();
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    auto second = sampler.sample();
    CHECK(second.busy_percent >= 0.0 && second.busy_percent <= 100.0);
    CHECK(second.avg_freq_mhz == 0.0);
    CHECK(!second.pressure.available);
    CHECK(second.max_freq_mhz >= 0.0);
    (void)first;
}

void test_profiles() {
    auto profiles = velocity::list_profiles();
    CHECK(profiles.size() == 5);
    for (const auto& p : profiles) {
        CHECK(!p.name.empty());
        CHECK(p.name == velocity::profile_name(p.id));
    }
    const auto* gaming = velocity::find_profile(velocity::ProfileId::Gaming);
    CHECK(gaming != nullptr && gaming->name == "gaming");
}

void test_cpu_and_memory_available() {
    velocity::CpuTopology topo = velocity::detect_cpu_topology();
    CHECK(topo.logical_cpus > 0);
    velocity::CpuSampler sampler;
    (void)sampler.sample();
    velocity::CpuSnapshot s = sampler.sample();
    CHECK(s.busy_percent >= 0.0 && s.busy_percent <= 100.0);
    CHECK(s.load1 >= 0.0);
    velocity::MemorySnapshot m = velocity::collect_memory();
    CHECK(m.mem_total_kb > 0);
    CHECK(m.self_rss_kb > 0);
}

} // namespace

int main() {
    test_config_defaults();
    test_config_memory_evaluation();
    test_config_parse_valid();
    test_config_rejects_unknown_key();
    test_config_rejects_bad_bool();
    test_config_rejects_diagnostics_optimization();
    test_config_rejects_bad_range();
    test_percentiles();
    test_percentile_empty();
    test_low_fps_monotonic();
    test_platform_parsing();
    test_profiles();
    test_frame_trace_parsing();
    test_config_and_trace_limits();
    test_cpu_collect_options();
    test_task_stat_parser();
    test_schedstat_parser();
    test_process_sampler_self();
    test_process_sampler_thread_perf();
    test_process_sampler_invalid_pid();
    test_smaps_and_maps_parsers();
    test_process_memory_self();
    test_gpu_sysfs_fixture();
    test_cpu_and_memory_available();

    if (failures > 0) {
        std::fprintf(stderr, "%d test(s) failed\n", failures);
        return 1;
    }
    std::printf("all core tests passed\n");
    return 0;
}
