#include "cli_internal.h"

#include "velocity/cpu.h"
#include "velocity/cpu_process.h"
#include "velocity/frame_stats.h"
#include "velocity/frame_trace.h"
#include "velocity/gpu.h"
#include "velocity/json.h"
#include "velocity/log.h"
#include "velocity/memory.h"
#include "velocity/memory_eval.h"
#include "velocity/monitor.h"
#include "velocity/platform.h"
#include "velocity/profiles.h"
#include "velocity/version.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <fstream>
#include <sstream>
#include <thread>
#include <unistd.h>
#include <sys/wait.h>
#include <fcntl.h>

namespace velocity::cli {
namespace {

bool loadable(const char* soname) {
    void* h = ::dlopen(soname, RTLD_NOW | RTLD_LOCAL);
    if (!h) return false;
    ::dlclose(h);
    return true;
}

std::string pressure_text(bool available, double v) {
    return available ? format_double(v, 2) : std::string("unavailable");
}

std::string snapshot_json(const Config& cfg, const CpuSnapshot& cpu, const MemorySnapshot& mem,
                          const GpuInfo& gpu) {
    std::ostringstream o;
    o << "{\n";
    o << "  \"version\": " << json_string(VELOCITY_VERSION_STRING) << ",\n";
    o << "  \"profile\": " << json_string(profile_name(cfg.profile)) << ",\n";
    o << "  \"diagnostics_only\": " << json_bool(!cfg.optimization_enabled) << ",\n";
    o << "  \"cpu\": {\n";
    o << "    \"busy_percent\": " << format_double(cpu.busy_percent, 2) << ",\n";
    o << "    \"load1\": " << format_double(cpu.load1, 2) << ",\n";
    o << "    \"load5\": " << format_double(cpu.load5, 2) << ",\n";
    o << "    \"load15\": " << format_double(cpu.load15, 2) << ",\n";
    o << "    \"avg_freq_mhz\": " << format_double(cpu.avg_freq_mhz, 1) << ",\n";
    o << "    \"max_freq_mhz\": " << format_double(cpu.max_freq_mhz, 1) << ",\n";
    o << "    \"pressure_available\": " << json_bool(cpu.pressure.available) << ",\n";
    o << "    \"pressure_some_avg10\": " << format_double(cpu.pressure.some_avg10, 2) << ",\n";
    o << "    \"self_voluntary_ctxt\": " << cpu.self_voluntary_ctxt << ",\n";
    o << "    \"self_involuntary_ctxt\": " << cpu.self_involuntary_ctxt << ",\n";
    o << "    \"self_run_delay_ns\": " << cpu.self_run_delay_ns << ",\n";
    o << "    \"perf_available\": " << json_bool(cpu.perf_available) << ",\n";
    o << "    \"perf_unavailable_reason\": " << json_string(cpu.perf_unavailable_reason) << ",\n";
    o << "    \"per_cpu_busy_percent\": [";
    for (size_t i = 0; i < cpu.per_cpu_busy_percent.size(); ++i) {
        if (i) o << ", ";
        o << format_double(cpu.per_cpu_busy_percent[i], 1);
    }
    o << "]\n  },\n";
    o << "  \"memory\": {\n";
    o << "    \"mem_total_kb\": " << mem.mem_total_kb << ",\n";
    o << "    \"mem_available_kb\": " << mem.mem_available_kb << ",\n";
    o << "    \"swap_total_kb\": " << mem.swap_total_kb << ",\n";
    o << "    \"swap_free_kb\": " << mem.swap_free_kb << ",\n";
    o << "    \"self_rss_kb\": " << mem.self_rss_kb << ",\n";
    o << "    \"self_vmsize_kb\": " << mem.self_vmsize_kb << ",\n";
    o << "    \"self_minor_faults\": " << mem.self_minor_faults << ",\n";
    o << "    \"self_major_faults\": " << mem.self_major_faults << ",\n";
    o << "    \"pressure_available\": " << json_bool(mem.pressure_available) << ",\n";
    o << "    \"pressure_some_avg10\": " << format_double(mem.pressure_some_avg10, 2) << ",\n";
    o << "    \"thp_available\": " << json_bool(mem.thp_available) << ",\n";
    o << "    \"thp_mode\": " << json_string(mem.thp_mode) << ",\n";
    o << "    \"numa_nodes\": " << mem.numa_nodes << "\n";
    o << "  },\n";
    o << "  \"gpu\": {\n";
    o << "    \"vulkan_loader_present\": " << json_bool(gpu.vulkan_loader_present) << ",\n";
    o << "    \"libdrm_present\": " << json_bool(gpu.libdrm_present) << ",\n";
    o << "    \"nvml_present\": " << json_bool(gpu.nvml_present) << ",\n";
    o << "    \"devices\": [";
    for (size_t i = 0; i < gpu.devices.size(); ++i) {
        const auto& d = gpu.devices[i];
        if (i) o << ",";
        o << "\n      {\"card\": " << json_string(d.card)
          << ", \"vendor\": " << json_string(d.vendor_name)
          << ", \"pci_vendor\": " << json_string(d.pci_vendor)
          << ", \"pci_device\": " << json_string(d.pci_device)
          << ", \"driver\": " << json_string(d.driver)
          << ", \"backend\": " << json_string(d.backend)
          << ", \"render_node\": " << json_string(d.render_node)
          << ", \"telemetry_available\": " << json_bool(d.telemetry_available)
          << ", \"limitation\": " << json_string(d.limitation) << "}";
    }
    if (!gpu.devices.empty()) o << "\n    ";
    o << "]\n  }\n}\n";
    return o.str();
}

void print_snapshot_text(const Config& cfg, const CpuSnapshot& cpu, const MemorySnapshot& mem,
                         const GpuInfo& gpu) {
    std::printf("Velocity Engine %s  profile=%s  diagnostics_only=%s\n",
                VELOCITY_VERSION_STRING, profile_name(cfg.profile),
                cfg.optimization_enabled ? "false" : "true");
    std::printf("\n[CPU]\n");
    std::printf("  utilization: %s%%  load: %s / %s / %s\n",
                format_double(cpu.busy_percent, 1).c_str(),
                format_double(cpu.load1, 2).c_str(),
                format_double(cpu.load5, 2).c_str(),
                format_double(cpu.load15, 2).c_str());
    std::printf("  frequency: avg %s MHz, max %s MHz\n",
                format_double(cpu.avg_freq_mhz, 1).c_str(),
                format_double(cpu.max_freq_mhz, 1).c_str());
    std::printf("  pressure(cpu some avg10): %s\n",
                pressure_text(cpu.pressure.available, cpu.pressure.some_avg10).c_str());
    std::printf("  self ctxt switches: vol=%llu nonvol=%llu  run_delay=%llu ns\n",
                static_cast<unsigned long long>(cpu.self_voluntary_ctxt),
                static_cast<unsigned long long>(cpu.self_involuntary_ctxt),
                static_cast<unsigned long long>(cpu.self_run_delay_ns));
    std::printf("  perf counters: %s%s\n", cpu.perf_available ? "available" : "unavailable",
                cpu.perf_available ? "" : (" (" + cpu.perf_unavailable_reason + ")").c_str());
    if (!cpu.per_cpu_busy_percent.empty()) {
        std::printf("  per-cpu busy%%:");
        for (double v : cpu.per_cpu_busy_percent) {
            std::printf(" %s", format_double(v, 1).c_str());
        }
        std::printf("\n");
    }

    std::printf("\n[MEMORY]\n");
    if (mem.mem_total_kb > 0) {
        double used_pct = 100.0 * static_cast<double>(mem.mem_total_kb - mem.mem_available_kb) /
                          static_cast<double>(mem.mem_total_kb);
        std::printf("  ram: %.2f GiB total, %.2f GiB available (%.1f%% used)\n",
                    static_cast<double>(mem.mem_total_kb) / 1048576.0,
                    static_cast<double>(mem.mem_available_kb) / 1048576.0, used_pct);
        std::printf("  swap: %.2f GiB total, %.2f GiB free\n",
                    static_cast<double>(mem.swap_total_kb) / 1048576.0,
                    static_cast<double>(mem.swap_free_kb) / 1048576.0);
    }
    std::printf("  self: RSS %llu kB, VmSize %llu kB, page faults minor=%llu major=%llu\n",
                static_cast<unsigned long long>(mem.self_rss_kb),
                static_cast<unsigned long long>(mem.self_vmsize_kb),
                static_cast<unsigned long long>(mem.self_minor_faults),
                static_cast<unsigned long long>(mem.self_major_faults));
    std::printf("  pressure(memory some avg10): %s\n",
                pressure_text(mem.pressure_available, mem.pressure_some_avg10).c_str());
    std::printf("  THP: %s  NUMA nodes: %s\n",
                mem.thp_available ? mem.thp_mode.c_str() : "unavailable",
                mem.numa_available ? std::to_string(mem.numa_nodes).c_str() : "unavailable");

    std::printf("\n[GPU]\n");
    std::printf("  vulkan loader: %s  libdrm: %s  NVML: %s\n",
                gpu.vulkan_loader_present ? "present" : "absent",
                gpu.libdrm_present ? "present" : "absent",
                gpu.nvml_present ? "present" : "absent");
    if (gpu.devices.empty()) {
        std::printf("  no DRM GPU devices detected\n");
    }
    for (const auto& d : gpu.devices) {
        std::printf("  %s: %s %s (driver=%s backend=%s render=%s)\n",
                    d.card.c_str(), d.vendor_name.c_str(), d.pci_device.c_str(),
                    d.driver.c_str(), d.backend.c_str(),
                    d.render_node.empty() ? "none" : d.render_node.c_str());
        std::printf("    telemetry=%s  metrics available:", d.telemetry_available ? "yes" : "no");
        if (d.metrics_available.empty()) std::printf(" none");
        for (const auto& m : d.metrics_available) std::printf(" %s", m.c_str());
        std::printf("\n    missing:");
        if (d.metrics_missing.empty()) std::printf(" none");
        for (const auto& m : d.metrics_missing) std::printf(" %s", m.c_str());
        std::printf("\n");
        if (!d.limitation.empty()) std::printf("    note: %s\n", d.limitation.c_str());
    }
}

} // namespace

bool parse_args(int argc, char** argv, Options& out, std::string& error) {
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto take_value = [&](const char* opt, std::string& dest) -> bool {
            if (a == opt) {
                if (i + 1 >= argc) { error = std::string("missing value for ") + opt; return false; }
                dest = argv[++i];
                return true;
            }
            std::string prefix = std::string(opt) + "=";
            if (a.rfind(prefix, 0) == 0) {
                dest = a.substr(prefix.size());
                return true;
            }
            return false;
        };
        auto take_int = [&](const char* opt, int& dest) -> bool {
            std::string v;
            if (!take_value(opt, v)) return false;
            char* end = nullptr;
            long parsed = std::strtol(v.c_str(), &end, 10);
            if (end == nullptr || *end != '\0') { error = std::string("invalid integer for ") + opt; return false; }
            dest = static_cast<int>(parsed);
            return true;
        };

        std::string v;
        if (take_value("--config", v)) {
            out.config_path = v;
            out.config_explicit = true;
        } else if (a == "--json") {
            out.json = true;
        } else if (a == "--allocators") {
            out.allocators = true;
        } else if (a == "--compare-optimizations") {
            out.compare_optimizations = true;
        } else if (a == "--perf-threads") {
            out.perf_threads = true;
        } else if (a == "--modes") {
            out.modes_benchmark = true;
        } else if (take_int("--interval", out.interval_ms)) {
            // handled
        } else if (take_int("--count", out.count)) {
            // handled
        } else if (take_int("--iterations", out.iterations)) {
            // handled
        } else if (take_int("--pid", out.pid)) {
            // handled
        } else if (a == "--velocity-memory" || a == "--enable-velocity-memory") {
            out.memory_velocity_set = true;
            out.memory_velocity = true;
        } else if (a == "--no-velocity-memory" || a == "--disable-velocity-memory") {
            out.memory_velocity_set = true;
            out.memory_velocity = false;
        } else if (take_int("--operations", out.eval_operations)) {
            // handled
        } else if (take_int("--frag-blocks", out.eval_frag_blocks)) {
            // handled
        } else if (take_int("--runs", out.eval_runs)) {
            // handled
        } else if (take_value("--threads", out.eval_threads)) {
            // handled
        } else if (take_int("--timeout", out.eval_timeout)) {
            // handled
        } else if (take_value("--eval-allocators", out.eval_allocators)) {
            // handled
        } else if (a == "--help" || a == "-h") {
            out.help = true;
        } else if (a == "--version" || a == "-V") {
            out.version = true;
        } else if (!a.empty() && a[0] == '-' && a != "-") {
            error = "unknown option: " + a;
            return false;
        } else {
            out.positional.push_back(a);
            if (a == "--") {
                // Treat remaining as positional.
                for (int j = i + 1; j < argc; ++j) out.positional.push_back(argv[j]);
                break;
            }
        }
        if (!error.empty()) return false;
    }
    return true;
}

bool load_config(const Options& opts, Config& cfg, std::string& source, std::string& error) {
    if (opts.config_explicit) {
        Status st = load_config_file(opts.config_path, cfg);
        source = opts.config_path;
        if (!st) { error = st.message; return false; }
        return true;
    }
    std::string path = default_config_path();
    if (file_readable(path)) {
        Status st = load_config_file(path, cfg);
        source = path;
        if (!st) { error = st.message; return false; }
        return true;
    }
    cfg = default_config();
    Status st = validate_config(cfg);
    source = "built-in defaults";
    if (!st) { error = st.message; return false; }
    return true;
}

int command_doctor(const Options& opts, const Config& cfg, const std::string& cfg_source) {
    (void)opts;
    struct Check {
        std::string name;
        bool ok = false;
        std::string detail;
    };
    std::vector<Check> checks;

    auto check_file = [&](const std::string& name, const std::string& path) {
        Check c;
        c.name = name;
        c.ok = file_readable(path);
        c.detail = c.ok ? path + " readable" : path + " unavailable";
        checks.push_back(c);
    };
    check_file("proc.stat", "/proc/stat");
    check_file("proc.meminfo", "/proc/meminfo");
    check_file("proc.self.status", "/proc/self/status");
    check_file("proc.self.stat", "/proc/self/stat");
    check_file("proc.self.schedstat", "/proc/self/schedstat");
    check_file("pressure.cpu", "/proc/pressure/cpu");
    check_file("pressure.memory", "/proc/pressure/memory");
    check_file("pressure.io", "/proc/pressure/io");
    check_file("cpu.cpufreq", "/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq");
    check_file("memory.thp", "/sys/kernel/mm/transparent_hugepage/enabled");
    check_file("numa.online", "/sys/devices/system/node/online");
    {
        const char* steam_id = std::getenv("SteamGameId");
        if (!steam_id) steam_id = std::getenv("SteamAppId");
        checks.push_back({"steam.session", steam_id != nullptr,
                          steam_id ? std::string("Steam app id ") + steam_id : "not running from Steam"});
        const char* compat = std::getenv("STEAM_COMPAT_DATA_PATH");
        checks.push_back({"proton.env", compat != nullptr,
                          compat ? "Proton compatibility environment detected"
                                 : "not a Proton/Wine process"});
    }

    std::string perf_reason;
    bool perf = probe_perf_counters(&perf_reason);
    checks.push_back({"perf_event_open", perf,
                      perf ? "self user-space counter allowed" : perf_reason});

    GpuInfo gpu = detect_gpus();
    checks.push_back({"vulkan.loader", gpu.vulkan_loader_present,
                      gpu.vulkan_loader_present ? "libvulkan loadable" : "libvulkan not loadable"});
    checks.push_back({"libdrm", gpu.libdrm_present,
                      gpu.libdrm_present ? "libdrm loadable" : "libdrm not loadable"});
    checks.push_back({"glx", loadable("libGL.so.1"),
                      loadable("libGL.so.1") ? "libGL loadable" : "libGL not loadable"});
    checks.push_back({"egl", loadable("libEGL.so.1"),
                      loadable("libEGL.so.1") ? "libEGL loadable" : "libEGL not loadable"});
    checks.push_back({"nvml", gpu.nvml_present,
                      gpu.nvml_present ? "libnvidia-ml loadable" : "libnvidia-ml unavailable"});

    if (opts.json) {
        std::ostringstream o;
        o << "{\n  \"version\": " << json_string(VELOCITY_VERSION_STRING) << ",\n"
          << "  \"config_source\": " << json_string(cfg_source) << ",\n"
          << "  \"config_valid\": " << json_bool(cfg.valid()) << ",\n"
          << "  \"profile\": " << json_string(profile_name(cfg.profile)) << ",\n"
          << "  \"checks\": [\n";
        for (size_t i = 0; i < checks.size(); ++i) {
            const auto& c = checks[i];
            o << "    {\"name\": " << json_string(c.name)
              << ", \"ok\": " << json_bool(c.ok)
              << ", \"detail\": " << json_string(c.detail) << "}"
              << (i + 1 < checks.size() ? "," : "") << "\n";
        }
        o << "  ],\n  \"gpus\": [\n";
        for (size_t i = 0; i < gpu.devices.size(); ++i) {
            const auto& d = gpu.devices[i];
            o << "    {\"card\": " << json_string(d.card)
              << ", \"vendor\": " << json_string(d.vendor_name)
              << ", \"driver\": " << json_string(d.driver)
              << ", \"backend\": " << json_string(d.backend)
              << ", \"telemetry_available\": " << json_bool(d.telemetry_available) << ","
              << " \"limitation\": " << json_string(d.limitation) << "}"
              << (i + 1 < gpu.devices.size() ? "," : "") << "\n";
        }
        o << "  ]\n}\n";
        std::fputs(o.str().c_str(), stdout);
        return 0;
    }

    std::printf("Velocity Engine doctor %s\n", VELOCITY_VERSION_STRING);
    std::printf("config: %s (%s)\n", cfg_source.c_str(), cfg.valid() ? "valid" : "invalid");
    std::printf("profile: %s (diagnostics-only by default)\n\n", profile_name(cfg.profile));
    for (const auto& c : checks) {
        std::printf("[%s] %-18s %s\n", c.ok ? " ok " : "n/a ", c.name.c_str(), c.detail.c_str());
    }
    std::printf("\nGPU devices: %zu\n", gpu.devices.size());
    for (const auto& d : gpu.devices) {
        std::printf("  %s: %s (driver=%s, telemetry=%s)\n", d.card.c_str(), d.vendor_name.c_str(),
                    d.driver.c_str(), d.telemetry_available ? "available" : "limited/unavailable");
        if (!d.limitation.empty()) std::printf("    %s\n", d.limitation.c_str());
    }
    std::printf("\nOptional capabilities missing (n/a) do not prevent diagnostics.\n");
    return 0;
}

int command_inspect(const Options& opts, const Config& cfg) {
    CpuCollectOptions copts{cfg.opt_cache_static_queries, cfg.opt_low_overhead_collector};
    CpuSampler sampler(copts);
    CpuTopology topo = sampler.topology();
    (void)sampler.sample();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CpuSnapshot cpu = sampler.sample();
    MemorySnapshot mem = collect_memory();
    GpuInfo gpu = detect_gpus();

    if (opts.json) {
        std::ostringstream o;
        o << "{\n";
        o << "  \"cpu_topology\": {\"model\": " << json_string(topo.model)
          << ", \"vendor\": " << json_string(topo.vendor)
          << ", \"architecture\": " << json_string(topo.architecture)
          << ", \"logical_cpus\": " << topo.logical_cpus
          << ", \"physical_cores\": " << topo.physical_cores
          << ", \"sockets\": " << topo.sockets
          << ", \"threads_per_core\": " << topo.threads_per_core << "},\n";
        o << snapshot_json(cfg, cpu, mem, gpu).substr(2);
        std::fputs(o.str().c_str(), stdout);
        return 0;
    }

    std::printf("Velocity Engine inspect\n\n[TOPOLOGY]\n");
    std::printf("  model: %s\n", topo.model.empty() ? "unknown" : topo.model.c_str());
    std::printf("  vendor: %s  architecture: %s\n", topo.vendor.c_str(), topo.architecture.c_str());
    std::printf("  logical cpus: %u  physical cores: %u  sockets: %u  threads/core: %u\n",
                topo.logical_cpus, topo.physical_cores, topo.sockets, topo.threads_per_core);
    std::printf("\n");
    print_snapshot_text(cfg, cpu, mem, gpu);
    std::printf("\n[CAPABILITIES]\n");
    std::printf("  cpu pressure: %s\n", cpu.pressure.available ? "available" : "unavailable");
    std::printf("  memory pressure: %s\n", mem.pressure_available ? "available" : "unavailable");
    std::printf("  perf_event_open: %s\n", cpu.perf_available ? "available" : "unavailable");
    if (!gpu.vulkan_icds.empty()) {
        std::printf("  vulkan ICDs:");
        for (const auto& icd : gpu.vulkan_icds) std::printf(" %s", icd.c_str());
        std::printf("\n");
    }
    return 0;
}

int command_status(const Options& opts, const Config& cfg) {
    CpuCollectOptions copts{cfg.opt_cache_static_queries, cfg.opt_low_overhead_collector};
    CpuSampler sampler(copts);
    (void)sampler.sample();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CpuSnapshot cpu = sampler.sample();
    MemorySnapshot mem = collect_memory();
    GpuInfo gpu = detect_gpus();
    if (opts.json) {
        std::fputs(snapshot_json(cfg, cpu, mem, gpu).c_str(), stdout);
        return 0;
    }
    print_snapshot_text(cfg, cpu, mem, gpu);
    return 0;
}

int command_report(const Options& opts, const Config& cfg) {
    // Report always emits a structured JSON snapshot; text is the same JSON for now
    // to keep the output machine-readable and lossless.
    (void)opts;
    CpuCollectOptions copts{cfg.opt_cache_static_queries, cfg.opt_low_overhead_collector};
    CpuSampler sampler(copts);
    (void)sampler.sample();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CpuSnapshot cpu = sampler.sample();
    MemorySnapshot mem = collect_memory();
    GpuInfo gpu = detect_gpus();
    std::fputs(snapshot_json(cfg, cpu, mem, gpu).c_str(), stdout);
    return 0;
}


struct AllocBenchResult {
    std::string label;
    std::string preload;
    bool ok = false;
    long iterations = 0;
    double ns_per_op = 0.0;
    uint64_t peak_rss_kb = 0;
    std::string error;
};

std::string current_exe_dir() {
    char buf[4096];
    ssize_t n = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return {};
    buf[n] = '\0';
    std::string p(buf);
    size_t slash = p.rfind('/');
    return slash == std::string::npos ? std::string() : p.substr(0, slash);
}

bool run_alloc_child(const std::string& bench_path, const std::string& preload,
                     const std::string& label, int iterations, AllocBenchResult& out) {
    int pipefd[2];
    if (::pipe(pipefd) != 0) { out.error = "pipe failed"; return false; }
    pid_t pid = ::fork();
    if (pid < 0) { ::close(pipefd[0]); ::close(pipefd[1]); out.error = "fork failed"; return false; }
    if (pid == 0) {
        ::close(pipefd[0]);
        ::dup2(pipefd[1], STDOUT_FILENO);
        ::close(pipefd[1]);
        int devnull = ::open("/dev/null", O_WRONLY);
        if (devnull >= 0) { ::dup2(devnull, STDERR_FILENO); ::close(devnull); }
        if (!preload.empty()) ::setenv("LD_PRELOAD", preload.c_str(), 1);
        ::setenv("VELOCITY_ALLOC_LABEL", label.c_str(), 1);
        std::string it = std::to_string(iterations);
        ::execl(bench_path.c_str(), bench_path.c_str(), "--iterations", it.c_str(),
                static_cast<char*>(nullptr));
        ::_exit(127);
    }
    ::close(pipefd[1]);
    std::string output;
    char buf[512];
    ssize_t n;
    while ((n = ::read(pipefd[0], buf, sizeof(buf))) > 0) output.append(buf, static_cast<size_t>(n));
    ::close(pipefd[0]);
    int status = 0;
    ::waitpid(pid, &status, 0);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        out.error = "allocator benchmark child failed";
        return false;
    }
    std::istringstream in(output);
    std::string line;
    while (std::getline(in, line)) {
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        if (k == "iterations") out.iterations = std::strtol(v.c_str(), nullptr, 10);
        else if (k == "ns_per_op") parse_double(v, out.ns_per_op);
        else if (k == "peak_rss_kb") { uint64_t u = 0; if (parse_u64(v, u)) out.peak_rss_kb = u; }
    }
    out.ok = out.iterations > 0;
    if (!out.ok) out.error = "could not parse allocator benchmark output";
    return out.ok;
}

int command_allocator_benchmark(const Options& opts) {
    int iterations = opts.iterations > 0 ? opts.iterations : 200000;
    std::string dir = current_exe_dir();
    std::string bench_path = dir.empty() ? "velocity-alloc-bench" : dir + "/velocity-alloc-bench";
    if (!file_readable(bench_path)) {
        std::fprintf(stderr, "helper not found: %s\n", bench_path.c_str());
        return 1;
    }
    struct Candidate { std::string label; std::string lib; };
    const std::vector<Candidate> candidates = {
        {"glibc", ""},
        {"jemalloc", "libjemalloc.so.2"},
        {"mimalloc", "libmimalloc.so.2"},
        {"tcmalloc", "libtcmalloc_minimal.so.4"},
    };
    std::vector<AllocBenchResult> results;
    for (const auto& c : candidates) {
        if (!c.lib.empty() && !loadable(c.lib.c_str())) continue;
        AllocBenchResult r;
        r.label = c.label;
        r.preload = c.lib;
        run_alloc_child(bench_path, c.lib, c.label, iterations, r);
        results.push_back(std::move(r));
    }

    if (opts.json) {
        std::ostringstream o;
        o << "{\n  \"benchmark\": \"allocator_microbenchmark\",\n"
          << "  \"note\": \"Standalone child process per allocator; application allocators are never replaced.\",\n"
          << "  \"iterations\": " << iterations << ",\n  \"results\": [\n";
        for (size_t i = 0; i < results.size(); ++i) {
            const auto& r = results[i];
            o << "    {\"allocator\": " << json_string(r.label)
              << ", \"preload\": " << json_string(r.preload)
              << ", \"ok\": " << json_bool(r.ok)
              << ", \"ns_per_op\": " << format_double(r.ns_per_op, 2)
              << ", \"peak_rss_kb\": " << r.peak_rss_kb
              << ", \"error\": " << json_string(r.error) << "}"
              << (i + 1 < results.size() ? "," : "") << "\n";
        }
        o << "  ]\n}\n";
        std::fputs(o.str().c_str(), stdout);
        return 0;
    }
    std::printf("Allocator microbenchmark (isolated child process per allocator)\n");
    std::printf("  iterations: %d\n", iterations);
    std::printf("  %-12s %-12s %-12s %-10s %s\n", "ALLOCATOR", "NS/OP", "PEAK_RSS_KB", "STATUS", "NOTE");
    for (const auto& r : results) {
        std::printf("  %-12s %-12s %-12llu %-10s %s\n", r.label.c_str(),
                    format_double(r.ns_per_op, 2).c_str(),
                    static_cast<unsigned long long>(r.peak_rss_kb),
                    r.ok ? "ok" : "failed", r.error.c_str());
    }
    std::printf("  note: LD_PRELOAD was used only in the benchmark child process.\n");
    return 0;
}



struct ModeStats {
    FrameStats stats;
    double drift_percent = 0.0;
    double first_mean_us = 0.0;
    double last_mean_us = 0.0;
};

ModeStats summarize_mode(const std::vector<double>& samples) {
    ModeStats out;
    out.stats = compute_frame_stats(samples);
    if (!samples.empty()) {
        size_t n = samples.size();
        size_t slice = n >= 10 ? n / 10 : 1;
        double first = 0.0, last = 0.0;
        for (size_t i = 0; i < slice; ++i) first += samples[i];
        for (size_t i = n - slice; i < n; ++i) last += samples[i];
        out.first_mean_us = first / static_cast<double>(slice);
        out.last_mean_us = last / static_cast<double>(slice);
        if (out.first_mean_us > 0.0) {
            out.drift_percent = (out.last_mean_us - out.first_mean_us) / out.first_mean_us * 100.0;
        }
    }
    return out;
}

void append_mode_json(std::ostringstream& o, const char* name, const ModeStats& m) {
    o << "    " << json_string(name) << ": {"
      << "\"samples\": " << m.stats.sample_count
      << ", \"mean_us\": " << format_double(m.stats.mean_ms, 3)
      << ", \"stddev_us\": " << format_double(m.stats.stddev_ms, 3)
      << ", \"p50_us\": " << format_double(m.stats.p50_ms, 3)
      << ", \"p95_us\": " << format_double(m.stats.p95_ms, 3)
      << ", \"p99_us\": " << format_double(m.stats.p99_ms, 3)
      << ", \"min_us\": " << format_double(m.stats.min_ms, 3)
      << ", \"max_us\": " << format_double(m.stats.max_ms, 3)
      << ", \"first10pct_mean_us\": " << format_double(m.first_mean_us, 3)
      << ", \"last10pct_mean_us\": " << format_double(m.last_mean_us, 3)
      << ", \"drift_percent\": " << format_double(m.drift_percent, 3) << "}";
}

int command_modes_benchmark(const Options& opts) {
    int iterations = opts.iterations > 0 ? opts.iterations : 300;
    if (iterations > 100000) iterations = 100000;
    MemorySnapshot rss_before = collect_memory();

    std::vector<double> off_us, diag_us, opt_us;
    off_us.reserve(static_cast<size_t>(iterations));
    diag_us.reserve(static_cast<size_t>(iterations));
    opt_us.reserve(static_cast<size_t>(iterations));

    // Velocity off: bare measurement loop (not an application benchmark).
    volatile uint64_t sink = 0;
    for (int i = 0; i < iterations; ++i) {
        auto t0 = std::chrono::steady_clock::now();
        sink = sink + static_cast<uint64_t>(i);
        auto t1 = std::chrono::steady_clock::now();
        off_us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
    }

    // Diagnostics enabled (default sampler + memory snapshot).
    {
        CpuSampler sampler;
        (void)sampler.sample();
        (void)collect_memory();
        for (int i = 0; i < iterations; ++i) {
            auto t0 = std::chrono::steady_clock::now();
            (void)sampler.sample();
            (void)collect_memory();
            auto t1 = std::chrono::steady_clock::now();
            diag_us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
        }
    }

    // Opt-in optimization enabled (low_overhead + cache_static).
    {
        CpuCollectOptions copts{true, true};
        CpuSampler sampler(copts);
        (void)sampler.sample();
        (void)collect_memory();
        for (int i = 0; i < iterations; ++i) {
            auto t0 = std::chrono::steady_clock::now();
            (void)sampler.sample();
            (void)collect_memory();
            auto t1 = std::chrono::steady_clock::now();
            opt_us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
        }
    }
    (void)sink;
    MemorySnapshot rss_after = collect_memory();

    ModeStats off = summarize_mode(off_us);
    ModeStats diag = summarize_mode(diag_us);
    ModeStats opt = summarize_mode(opt_us);

    if (opts.json) {
        std::ostringstream o;
        o << "{\n  \"benchmark\": \"modes_comparison\",\n"
          << "  \"iterations\": " << iterations << ",\n"
          << "  \"modes\": {\n";
        append_mode_json(o, "off", off); o << ",\n";
        append_mode_json(o, "diagnostics", diag); o << ",\n";
        append_mode_json(o, "optimized", opt); o << "\n  },\n"
          << "  \"rss_before_kb\": " << rss_before.self_rss_kb << ",\n"
          << "  \"rss_after_kb\": " << rss_after.self_rss_kb << ",\n"
          << "  \"rss_delta_kb\": " << (static_cast<long long>(rss_after.self_rss_kb) - static_cast<long long>(rss_before.self_rss_kb)) << ",\n"
          << "  \"note\": \"Measures framework sampling overhead only. 'off' is a bare timer loop, not an application runtime. Diagnostics and optimized sample CPU+memory; optimized sets low_overhead_collector and cache_static_queries. Non-isolated host.\"\n"
          << "}\n";
        std::fputs(o.str().c_str(), stdout);
        return 0;
    }
    std::printf("Velocity Engine overhead modes benchmark (framework sampling only)\n");
    std::printf("  iterations: %d per mode, sequential phases, non-isolated host\n", iterations);
    std::printf("  %-12s %10s %10s %10s %10s %10s %10s\n",
                "MODE", "MEAN_US", "STDDEV", "P95_US", "P99_US", "RSS_DELTA", "DRIFT%");
    auto row = [&](const char* name, const ModeStats& m) {
        std::printf("  %-12s %10s %10s %10s %10s %6lld kB %9s%%\n", name,
                    format_double(m.stats.mean_ms, 2).c_str(),
                    format_double(m.stats.stddev_ms, 2).c_str(),
                    format_double(m.stats.p95_ms, 2).c_str(),
                    format_double(m.stats.p99_ms, 2).c_str(),
                    static_cast<long long>(rss_after.self_rss_kb) - static_cast<long long>(rss_before.self_rss_kb),
                    format_double(m.drift_percent, 2).c_str());
    };
    row("off", off);
    row("diagnostics", diag);
    row("optimized", opt);
    std::printf("  note: 'off' is a bare timer loop. These numbers measure framework overhead,\n");
    std::printf("        not application frame-time impact; optimized switches are opt-in.\n");
    return 0;
}

int command_optimization_benchmark(const Options& opts) {
    int iterations = opts.iterations > 0 ? opts.iterations : 200;
    if (iterations > 100000) iterations = 100000;
    CpuSampler baseline;
    CpuCollectOptions opt{true, true};
    CpuSampler optimized(opt);
    (void)baseline.sample();
    (void)optimized.sample();
    std::vector<double> base_us, opt_us;
    base_us.reserve(static_cast<size_t>(iterations));
    opt_us.reserve(static_cast<size_t>(iterations));
    for (int i = 0; i < iterations; ++i) {
        auto t0 = std::chrono::steady_clock::now();
        (void)baseline.sample();
        auto t1 = std::chrono::steady_clock::now();
        (void)optimized.sample();
        auto t2 = std::chrono::steady_clock::now();
        base_us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
        opt_us.push_back(std::chrono::duration<double, std::micro>(t2 - t1).count());
    }
    FrameStats bs = compute_frame_stats(base_us);
    FrameStats os = compute_frame_stats(opt_us);
    double ratio = os.mean_ms > 0.0 ? bs.mean_ms / os.mean_ms : 0.0;
    if (opts.json) {
        std::ostringstream o;
        o << "{\n  \"benchmark\": \"cpu_collection_diagnostics_vs_low_overhead\",\n"
          << "  \"iterations\": " << iterations << ",\n"
          << "  \"diagnostics_mean_us\": " << format_double(bs.mean_ms, 2) << ",\n"
          << "  \"diagnostics_p95_us\": " << format_double(bs.p95_ms, 2) << ",\n"
          << "  \"low_overhead_mean_us\": " << format_double(os.mean_ms, 2) << ",\n"
          << "  \"low_overhead_p95_us\": " << format_double(os.p95_ms, 2) << ",\n"
          << "  \"speedup_mean_ratio\": " << format_double(ratio, 3) << ",\n"
          << "  \"note\": \"low_overhead + cache_static skip optional per-sample cpufreq/pressure reads; static topology is cached. Not an application frame-time measurement.\"\n"
          << "}\n";
        std::fputs(o.str().c_str(), stdout);
        return 0;
    }
    std::printf("CPU collection benchmark: diagnostics vs low_overhead+cache_static\n");
    std::printf("  iterations: %d (interleaved per iteration)\n", iterations);
    std::printf("  diagnostics: mean %.2f us, p95 %.2f us\n", bs.mean_ms, bs.p95_ms);
    std::printf("  low_overhead: mean %.2f us, p95 %.2f us\n", os.mean_ms, os.p95_ms);
    std::printf("  mean speedup ratio: %.2fx\n", ratio);
    std::printf("  note: low_overhead skips optional per-sample frequency/pressure queries;\n");
    std::printf("        cache_static caches static topology/frequency limits. Reversible via config.\n");
    return 0;
}

int command_benchmark(const Options& opts, const Config& cfg) {
    if (opts.allocators) return command_allocator_benchmark(opts);
    if (opts.compare_optimizations) return command_optimization_benchmark(opts);
    if (opts.modes_benchmark) return command_modes_benchmark(opts);
    int iterations = opts.iterations > 0 ? opts.iterations : 100;
    if (iterations > 100000) iterations = 100000;
    (void)cfg;

    MemorySnapshot before = collect_memory();
    std::vector<double> times_us;
    times_us.reserve(static_cast<size_t>(iterations));

    CpuSampler sampler;
    for (int i = 0; i < iterations; ++i) {
        auto t0 = std::chrono::steady_clock::now();
        (void)sampler.sample();
        (void)collect_memory();
        auto t1 = std::chrono::steady_clock::now();
        double us = std::chrono::duration<double, std::micro>(t1 - t0).count();
        times_us.push_back(us);
    }
    MemorySnapshot after = collect_memory();
    FrameStats s = compute_frame_stats(times_us);

    if (opts.json) {
        std::ostringstream o;
        o << "{\n"
          << "  \"benchmark\": \"internal_diagnostics_collection\",\n"
          << "  \"note\": \"Measures CPU sample + memory sample cost in the CLI process; not an application frame-time benchmark.\",\n"
          << "  \"iterations\": " << iterations << ",\n"
          << "  \"mean_us\": " << format_double(s.mean_ms, 2) << ",\n"
          << "  \"p50_us\": " << format_double(s.p50_ms, 2) << ",\n"
          << "  \"p95_us\": " << format_double(s.p95_ms, 2) << ",\n"
          << "  \"p99_us\": " << format_double(s.p99_ms, 2) << ",\n"
          << "  \"max_us\": " << format_double(s.max_ms, 2) << ",\n"
          << "  \"self_rss_before_kb\": " << before.self_rss_kb << ",\n"
          << "  \"self_rss_after_kb\": " << after.self_rss_kb << "\n"
          << "}\n";
        std::fputs(o.str().c_str(), stdout);
        return 0;
    }

    std::printf("Internal diagnostics collection benchmark\n");
    std::printf("  iterations: %d  (CPU sample + memory sample per iteration)\n", iterations);
    std::printf("  mean: %.2f us  p50: %.2f us  p95: %.2f us  p99: %.2f us  max: %.2f us\n",
                s.mean_ms, s.p50_ms, s.p95_ms, s.p99_ms, s.max_ms);
    std::printf("  self RSS: before %llu kB, after %llu kB (delta %lld kB)\n",
                static_cast<unsigned long long>(before.self_rss_kb),
                static_cast<unsigned long long>(after.self_rss_kb),
                static_cast<long long>(after.self_rss_kb) - static_cast<long long>(before.self_rss_kb));
    std::printf("  note: this measures framework collection overhead only; application instrumentation\n");
    std::printf("        benchmarks require the preload/layer phases and are not claimed here.\n");
    return 0;
}

int command_memory_eval(const Options& opts, const Config& cfg,
                        const std::string& cfg_source) {
    std::string sub = "status";
    if (opts.positional.size() >= 2) sub = opts.positional[1];
    if (sub != "status" && sub != "run") {
        std::fprintf(stderr,
                     "usage: velocity memory-eval [status|run] "
                     "[--velocity-memory|--no-velocity-memory] [--eval-allocators LIST] "
                     "[--operations N] [--frag-blocks N] [--runs N] [--threads N] "
                     "[--timeout SEC]\n");
        return 2;
    }
    const bool cfg_enabled = cfg.velocity_memory_evaluation;
    const bool effective_enabled =
        opts.memory_velocity_set ? opts.memory_velocity : cfg_enabled;
    const std::string config_source =
        opts.memory_velocity_set ? "cli-override" : cfg_source;
    const std::string override_state =
        opts.memory_velocity_set ? (opts.memory_velocity ? "enabled" : "disabled")
                                 : "none";
    const std::string helper = find_memory_eval_helper();
    std::vector<AllocatorAvailability> allocators =
        probe_memory_allocators(helper, effective_enabled);

    auto append_config_json = [&](std::ostringstream& o) {
        o << "  \"configuration\": {\n"
          << "    \"source\": " << json_string(config_source) << ",\n"
          << "    \"config_velocity_memory\": "
          << json_bool(cfg_enabled) << ",\n"
          << "    \"effective_velocity_memory\": "
          << json_bool(effective_enabled) << ",\n"
          << "    \"cli_override\": " << json_string(override_state) << "\n"
          << "  },\n";
    };
    auto append_allocators_json = [&](std::ostringstream& o,
                                      bool comma_after) {
        o << "  \"allocators\": [\n";
        for (size_t i = 0; i < allocators.size(); ++i) {
            const auto& a = allocators[i];
            o << "    {\"name\": " << json_string(a.name)
              << ", \"mode\": " << json_string(a.mode)
              << ", \"library\": " << json_string(a.library)
              << ", \"available\": " << json_bool(a.available)
              << ", \"enabled\": " << json_bool(a.enabled)
              << ", \"status\": " << json_string(a.status)
              << ", \"reason\": " << json_string(a.reason) << "}"
              << (i + 1 < allocators.size() ? "," : "") << "\n";
        }
        o << "  ]" << (comma_after ? "," : "") << "\n";
    };
    auto append_isolation_json = [&](std::ostringstream& o) {
        o << "  \"process_allocator_replaced\": false,\n"
          << "  \"isolation\": {\n"
          << "    \"workloads_in_child_processes\": true,\n"
          << "    \"inherited_ld_preload_forwarded\": false,\n"
          << "    \"validated_library_paths\": true,\n"
          << "    \"child_environment_allowlist\": "
             "[\"PATH\", \"LC_ALL\", \"LANG\", \"ASAN_OPTIONS\", "
             "\"UBSAN_OPTIONS\", \"LSAN_OPTIONS\", \"MSAN_OPTIONS\"]\n"
          << "  },\n"
          << "  \"experimental_preload_shim\": {\n"
          << "    \"auto_injected\": false,\n"
          << "    \"status\": \"disabled_by_default\",\n"
          << "    \"note\": \"Separate CMake opt-in target "
             "(VELOCITY_BUILD_MEMORY_SHIM=ON); never installed or "
             "auto-preloaded by normal commands\"\n"
          << "  },\n"
          << "  \"helper\": {\"path\": " << json_string(helper)
          << ", \"available\": " << json_bool(!helper.empty()) << "}";
    };

    if (sub == "status") {
        if (opts.json) {
            std::ostringstream o;
            o << "{\n"
              << "  \"evaluation\": \"isolated_memory_allocator_evaluation\",\n"
              << "  \"mode\": \"status\",\n";
            append_config_json(o);
            append_isolation_json(o);
            o << ",\n";
            append_allocators_json(o, false);
            o << "}\n";
            std::fputs(o.str().c_str(), stdout);
            return 0;
        }
        std::printf("Isolated memory evaluation status\n");
        std::printf("  configuration: [memory_evaluation] velocity_memory = %s "
                    "(effective: %s; source: %s; cli override: %s)\n",
                    cfg_enabled ? "true" : "false",
                    effective_enabled ? "enabled" : "disabled",
                    config_source.c_str(), override_state.c_str());
        std::printf("  process allocator replacement: never (this process keeps its allocator)\n");
        std::printf("  helper: %s (%s)\n",
                    helper.empty() ? "(not found)" : helper.c_str(),
                    helper.empty() ? "unavailable" : "available");
        std::printf("  experimental preload shim: disabled by default, never auto-injected\n");
        std::printf("  %-18s %-18s %-10s %-8s %-12s %s\n",
                    "ALLOCATOR", "MODE", "AVAILABLE", "ENABLED", "STATUS", "DETAIL");
        for (const auto& a : allocators) {
            std::printf("  %-18s %-18s %-10s %-8s %-12s %s\n",
                        a.name.c_str(), a.mode.c_str(),
                        a.available ? "yes" : "no",
                        a.enabled ? "yes" : "no", a.status.c_str(),
                        (a.reason.empty() ? a.library : a.reason).c_str());
        }
        return 0;
    }

    if (opts.eval_operations < 0 || opts.eval_frag_blocks < 0 ||
        opts.eval_runs < 0 || opts.eval_timeout < 0) {
        std::fprintf(stderr, "memory-eval: numeric options must be positive\n");
        return 2;
    }
    long operations = opts.eval_operations > 0 ? opts.eval_operations : 100000;
    if (operations < 100) operations = 100;
    if (operations > 5000000) operations = 5000000;
    long frag_blocks =
        opts.eval_frag_blocks > 0 ? opts.eval_frag_blocks : 4096;
    if (frag_blocks < 4) frag_blocks = 4;
    if (frag_blocks > 1000000) frag_blocks = 1000000;
    int runs = opts.eval_runs > 0 ? opts.eval_runs : 3;
    if (runs < 1) runs = 1;
    if (runs > 20) runs = 20;
    int timeout_seconds =
        opts.eval_timeout > 0 ? opts.eval_timeout : 120;
    if (timeout_seconds < 1) timeout_seconds = 1;
    if (timeout_seconds > 3600) timeout_seconds = 3600;
    std::string threads_arg = "1,2,4,8";
    if (!opts.eval_threads.empty()) {
        std::vector<std::string> parsed_threads;
        size_t pos = 0;
        while (pos <= opts.eval_threads.size()) {
            size_t comma = opts.eval_threads.find(',', pos);
            if (comma == std::string::npos) comma = opts.eval_threads.size();
            std::string token = opts.eval_threads.substr(pos, comma - pos);
            size_t b = token.find_first_not_of(" \t");
            size_t e = token.find_last_not_of(" \t");
            token = (b == std::string::npos) ? "" : token.substr(b, e - b + 1);
            if (!token.empty()) {
                char* end = nullptr;
                long v = std::strtol(token.c_str(), &end, 10);
                if (!end || *end != '\0' || v < 1 || v > 32) {
                    std::fprintf(stderr,
                                 "memory-eval: invalid --threads entry '%s' "
                                 "(expected 1..32)\n",
                                 token.c_str());
                    return 2;
                }
                if (std::find(parsed_threads.begin(), parsed_threads.end(),
                              token) == parsed_threads.end()) {
                    parsed_threads.push_back(token);
                }
            }
            if (comma == opts.eval_threads.size()) break;
            pos = comma + 1;
        }
        if (parsed_threads.empty()) {
            std::fprintf(stderr,
                         "memory-eval: --threads requires a value\n");
            return 2;
        }
        if (parsed_threads.size() > 8u) {
            std::fprintf(stderr,
                         "memory-eval: --threads accepts at most 8 entries\n");
            return 2;
        }
        threads_arg.clear();
        for (size_t i = 0; i < parsed_threads.size(); ++i) {
            if (i) threads_arg += ",";
            threads_arg += parsed_threads[i];
        }
    }

    const std::vector<std::string> known = {
        "glibc", "velocity", "jemalloc", "tcmalloc",
        "tcmalloc-minimal", "mimalloc"};
    std::vector<std::string> requested;
    if (!opts.eval_allocators.empty()) {
        size_t pos = 0;
        while (pos <= opts.eval_allocators.size()) {
            size_t comma = opts.eval_allocators.find(',', pos);
            if (comma == std::string::npos) comma = opts.eval_allocators.size();
            std::string token = opts.eval_allocators.substr(pos, comma - pos);
            size_t b = token.find_first_not_of(" \t");
            size_t e = token.find_last_not_of(" \t");
            token = (b == std::string::npos) ? "" : token.substr(b, e - b + 1);
            if (!token.empty()) {
                if (std::find(known.begin(), known.end(), token) ==
                    known.end()) {
                    std::fprintf(stderr,
                                 "memory-eval: unknown allocator '%s'\n",
                                 token.c_str());
                    return 2;
                }
                requested.push_back(token);
            }
            if (comma == opts.eval_allocators.size()) break;
            pos = comma + 1;
        }
        if (requested.empty()) {
            std::fprintf(stderr,
                         "memory-eval: --eval-allocators requires a name\n");
            return 2;
        }
        if (effective_enabled == false &&
            std::find(requested.begin(), requested.end(), "velocity") !=
                requested.end()) {
            std::fprintf(stderr,
                         "memory-eval: Velocity Memory evaluation is disabled; "
                         "pass --velocity-memory or set "
                         "[memory_evaluation] velocity_memory = true\n");
            return 2;
        }
    }

    const auto find_availability =
        [&](const std::string& name) -> const AllocatorAvailability* {
        for (const auto& a : allocators) {
            if (a.name == name) return &a;
        }
        return nullptr;
    };

    struct RunOutcome {
        std::string name;
        std::string mode;
        std::string library;
        bool ok = false;
        long pid = 0;
        int exit_code = -1;
        int term_signal = 0;
        bool timed_out = false;
        std::string error;
        std::string benchmark_json;
        std::string human_out;
    };
    struct Skipped {
        std::string name;
        std::string reason;
    };
    std::vector<RunOutcome> results;
    std::vector<Skipped> skipped;

    auto run_candidate = [&](const AllocatorAvailability& a) {
        RunOutcome r;
        r.name = a.name;
        r.mode = a.mode;
        r.library = a.library;
        std::string preload_path;
        std::string preload_allocator;
        std::string preload_lib;
        if (a.name == "jemalloc") {
            preload_path = a.library;
            preload_allocator = "jemalloc";
            preload_lib = a.library;
            size_t slash = a.library.find_last_of('/');
            if (slash != std::string::npos) {
                preload_lib = a.library.substr(slash + 1);
            }
        }
        std::vector<std::string> env;
        std::string env_error;
        if (!build_isolated_child_env(preload_path, preload_allocator,
                                      preload_lib, env, env_error)) {
            r.error = "invalid child environment: " + env_error;
            return r;
        }
        std::vector<std::string> args = {
            "--allocator", a.name,
            "--operations", std::to_string(operations),
            "--frag-blocks", std::to_string(frag_blocks),
            "--runs", std::to_string(runs),
            "--threads", threads_arg};
        if (opts.json) args.push_back("--json");
        MemoryEvalChildResult child;
        bool ran = run_isolated_child(helper, args, env, timeout_seconds,
                                      child);
        r.pid = child.pid;
        r.exit_code = child.exit_code;
        r.term_signal = child.term_signal;
        r.timed_out = child.timed_out;
        if (!ran || !child.ok) {
            r.error = child.error;
            if (r.error.empty()) r.error = "child evaluation failed";
            return r;
        }
        if (opts.json) {
            size_t b = child.out.find_first_not_of(" \t\r\n");
            size_t e = child.out.find_last_not_of(" \t\r\n");
            if (b == std::string::npos || e == std::string::npos ||
                child.out[b] != '{' || child.out[e] != '}') {
                r.error = "child returned non-JSON benchmark output";
                return r;
            }
            r.benchmark_json = child.out.substr(b, e - b + 1);
        } else {
            r.human_out = child.out;
        }
        r.ok = true;
        return r;
    };

    if (!requested.empty()) {
        for (const auto& name : requested) {
            const AllocatorAvailability* a = find_availability(name);
            if (!a) {
                RunOutcome r;
                r.name = name;
                r.error = "allocator availability entry missing";
                results.push_back(std::move(r));
                continue;
            }
            if (!a->available) {
                RunOutcome r;
                r.name = a->name;
                r.mode = a->mode;
                r.library = a->library;
                r.error = a->reason.empty() ? "allocator unavailable"
                                            : a->reason;
                results.push_back(std::move(r));
                continue;
            }
            if (!a->enabled) {
                skipped.push_back({a->name, a->reason});
                continue;
            }
            results.push_back(run_candidate(*a));
        }
    } else {
        for (const auto& a : allocators) {
            if (!a.available) {
                skipped.push_back({a.name, a.reason});
                continue;
            }
            if (!a.enabled) {
                skipped.push_back({a.name, a.reason});
                continue;
            }
            results.push_back(run_candidate(a));
        }
    }

    size_t ok_count = 0;
    for (const auto& r : results) {
        if (r.ok) ++ok_count;
    }
    int exit_code = ok_count > 0 ? 0 : 1;

    if (opts.json) {
        std::ostringstream o;
        o << "{\n"
          << "  \"evaluation\": \"isolated_memory_allocator_evaluation\",\n"
          << "  \"mode\": \"run\",\n";
        append_config_json(o);
        append_isolation_json(o);
        o << ",\n";
        append_allocators_json(o, true);
        o << "  \"parameters\": {\n"
          << "    \"operations\": " << operations << ",\n"
          << "    \"frag_blocks\": " << frag_blocks << ",\n"
          << "    \"runs\": " << runs << ",\n"
          << "    \"threads\": " << json_string(threads_arg) << ",\n"
          << "    \"timeout_seconds\": " << timeout_seconds << "\n"
          << "  },\n";
        o << "  \"skipped\": [\n";
        for (size_t i = 0; i < skipped.size(); ++i) {
            o << "    {\"name\": " << json_string(skipped[i].name)
              << ", \"reason\": " << json_string(skipped[i].reason) << "}"
              << (i + 1 < skipped.size() ? "," : "") << "\n";
        }
        o << "  ],\n";
        o << "  \"results\": [\n";
        for (size_t i = 0; i < results.size(); ++i) {
            const auto& r = results[i];
            o << "    {\n"
              << "      \"allocator\": " << json_string(r.name) << ",\n"
              << "      \"mode\": " << json_string(r.mode) << ",\n"
              << "      \"library\": " << json_string(r.library) << ",\n"
              << "      \"ok\": " << json_bool(r.ok) << ",\n"
              << "      \"pid\": " << r.pid << ",\n"
              << "      \"exit_code\": " << r.exit_code << ",\n"
              << "      \"term_signal\": " << r.term_signal << ",\n"
              << "      \"timed_out\": " << json_bool(r.timed_out) << ",\n"
              << "      \"error\": " << json_string(r.error) << ",\n"
              << "      \"benchmark\": ";
            if (r.ok) {
                o << r.benchmark_json;
            } else {
                o << "null";
            }
            o << "\n    }" << (i + 1 < results.size() ? "," : "") << "\n";
        }
        o << "  ]\n}\n";
        std::fputs(o.str().c_str(), stdout);
        return exit_code;
    }

    std::printf("Isolated memory allocator evaluation (child process per allocator)\n");
    std::printf("  configuration: [memory_evaluation] velocity_memory = %s "
                "(effective: %s; source: %s)\n",
                cfg_enabled ? "true" : "false",
                effective_enabled ? "enabled" : "disabled",
                config_source.c_str());
    std::printf("  helper: %s\n",
                helper.empty() ? "(not found)" : helper.c_str());
    std::printf("  process allocator replacement: never\n");
    std::printf("  parameters: operations=%ld frag_blocks=%ld runs=%d threads=%s timeout=%ds\n",
                operations, frag_blocks, runs, threads_arg.c_str(),
                timeout_seconds);
    for (const auto& s : skipped) {
        std::printf("  skipped %s: %s\n", s.name.c_str(), s.reason.c_str());
    }
    for (const auto& r : results) {
        std::printf("\n[%s] mode=%s status=%s pid=%ld exit=%d signal=%d timeout=%s\n",
                    r.name.c_str(), r.mode.c_str(), r.ok ? "ok" : "failed",
                    r.pid, r.exit_code, r.term_signal,
                    r.timed_out ? "yes" : "no");
        if (!r.ok) {
            std::printf("  error: %s\n", r.error.c_str());
            continue;
        }
        std::istringstream in(r.human_out);
        std::string line;
        while (std::getline(in, line)) {
            std::printf("  %s\n", line.c_str());
        }
    }
    return exit_code;
}

int command_config(const Options& opts) {
    if (opts.positional.size() < 2) {
        std::fprintf(stderr, "usage: velocity config show|validate [--config PATH]\n");
        return 2;
    }
    const std::string& sub = opts.positional[1];
    if (sub == "show") {
        Config cfg;
        std::string source, err;
        if (!load_config(opts, cfg, source, err)) {
            std::fprintf(stderr, "config error: %s\n", err.c_str());
            return 1;
        }
        if (opts.json) {
            std::ostringstream o;
            o << "{\"source\": " << json_string(source) << ", \"config\": {\n"
              << "  \"profile\": " << json_string(profile_name(cfg.profile)) << ",\n"
              << "  \"log_level\": " << json_string(cfg.log_level) << ",\n"
              << "  \"output_format\": " << json_string(cfg.output_format == OutputFormat::Json ? "json" : "text") << ",\n"
              << "  \"telemetry_enabled\": " << json_bool(cfg.telemetry_enabled) << ",\n"
              << "  \"telemetry_interval_ms\": " << cfg.telemetry_interval_ms << ",\n"
              << "  \"telemetry_buffer_frames\": " << cfg.telemetry_buffer_frames << ",\n"
              << "  \"vulkan_layer\": " << json_bool(cfg.vulkan_layer) << ",\n"
              << "  \"opengl_preload\": " << json_bool(cfg.opengl_preload) << ",\n"
              << "  \"capture_frametimes\": " << json_bool(cfg.capture_frametimes) << ",\n"
              << "  \"cpu\": " << json_bool(cfg.cpu_diagnostics) << ",\n"
              << "  \"memory\": " << json_bool(cfg.memory_diagnostics) << ",\n"
              << "  \"gpu\": " << json_bool(cfg.gpu_diagnostics) << ",\n"
              << "  \"pressure\": " << json_bool(cfg.pressure_diagnostics) << ",\n"
              << "  \"perf_counters\": " << json_bool(cfg.perf_counters) << ",\n"
              << "  \"optimization_enabled\": " << json_bool(cfg.optimization_enabled) << ",\n"
              << "  \"opt_low_overhead_collector\": " << json_bool(cfg.opt_low_overhead_collector) << ",\n"
              << "  \"opt_cache_static_queries\": " << json_bool(cfg.opt_cache_static_queries) << ",\n"
              << "  \"velocity_memory_evaluation\": " << json_bool(cfg.velocity_memory_evaluation) << "\n"
              << "}}\n";
            std::fputs(o.str().c_str(), stdout);
            return 0;
        }
        std::printf("# source: %s\n%s", source.c_str(), config_to_text(cfg).c_str());
        return 0;
    }
    if (sub == "validate") {
        Config cfg;
        std::string source, err;
        if (!load_config(opts, cfg, source, err)) {
            if (opts.json) {
                std::printf("{\"valid\": false, \"source\": %s, \"error\": %s}\n",
                            json_string(source).c_str(), json_string(err).c_str());
            } else {
                std::fprintf(stderr, "invalid configuration: %s\n", err.c_str());
            }
            return 1;
        }
        if (opts.json) {
            std::printf("{\"valid\": true, \"source\": %s, \"profile\": %s}\n",
                        json_string(source).c_str(), json_string(profile_name(cfg.profile)).c_str());
        } else {
            std::printf("config valid: %s (profile=%s)\n", source.c_str(),
                        profile_name(cfg.profile));
        }
        return 0;
    }
    std::fprintf(stderr, "unknown config subcommand: %s\n", sub.c_str());
    return 2;
}

int command_profile(const Options& opts) {
    if (opts.positional.size() < 2) {
        std::fprintf(stderr, "usage: velocity profile list|show <name>\n");
        return 2;
    }
    const std::string& sub = opts.positional[1];
    if (sub == "list") {
        auto profiles = list_profiles();
        if (opts.json) {
            std::ostringstream o;
            o << "{\"profiles\": [";
            for (size_t i = 0; i < profiles.size(); ++i) {
                if (i) o << ", ";
                o << json_string(profiles[i].name);
            }
            o << "]}\n";
            std::fputs(o.str().c_str(), stdout);
            return 0;
        }
        for (const auto& p : profiles) {
            std::printf("%-12s %s\n", p.name.c_str(), p.summary.c_str());
        }
        return 0;
    }
    if (sub == "show") {
        if (opts.positional.size() < 3) {
            std::fprintf(stderr, "usage: velocity profile show <name>\n");
            return 2;
        }
        auto id = parse_profile(opts.positional[2]);
        if (!id) {
            std::fprintf(stderr, "unknown profile: %s\n", opts.positional[2].c_str());
            return 2;
        }
        const ProfileInfo* info = find_profile(*id);
        if (!info) return 1;
        if (opts.json) {
            std::ostringstream o;
            o << "{\"name\": " << json_string(info->name)
              << ", \"summary\": " << json_string(info->summary)
              << ", \"settings\": [";
            for (size_t i = 0; i < info->settings.size(); ++i) {
                if (i) o << ", ";
                o << "{\"key\": " << json_string(info->settings[i].key)
                  << ", \"value\": " << json_string(info->settings[i].value)
                  << ", \"explanation\": " << json_string(info->settings[i].explanation) << "}";
            }
            o << "], \"limitations\": [";
            for (size_t i = 0; i < info->limitations.size(); ++i) {
                if (i) o << ", ";
                o << json_string(info->limitations[i]);
            }
            o << "]}\n";
            std::fputs(o.str().c_str(), stdout);
            return 0;
        }
        std::fputs(profile_info_to_text(*info).c_str(), stdout);
        return 0;
    }
    std::fprintf(stderr, "unknown profile subcommand: %s\n", sub.c_str());
    return 2;
}

int command_frames(const Options& opts, const Config& cfg) {
    (void)cfg;
    if (opts.positional.size() < 2) {
        std::fprintf(stderr, "usage: velocity frames <trace-file> [--json]\n");
        return 2;
    }
    FrameTrace trace;
    std::string err;
    if (!load_frame_trace_file(opts.positional[1], trace, err)) {
        std::fprintf(stderr, "frames error: %s\n", err.c_str());
        return 1;
    }
    FrameAnalysis a = analyze_frame_trace(trace);
    if (opts.json) {
        auto stats_json = [](std::ostringstream& o, const FrameStats& s) {
            o << "{\"samples\": " << s.sample_count
              << ", \"mean_ms\": " << format_double(s.mean_ms, 4)
              << ", \"min_ms\": " << format_double(s.min_ms, 4)
              << ", \"max_ms\": " << format_double(s.max_ms, 4)
              << ", \"p50_ms\": " << format_double(s.p50_ms, 4)
              << ", \"p90_ms\": " << format_double(s.p90_ms, 4)
              << ", \"p95_ms\": " << format_double(s.p95_ms, 4)
              << ", \"p99_ms\": " << format_double(s.p99_ms, 4)
              << ", \"p99_9_ms\": " << format_double(s.p999_ms, 4)
              << ", \"low1_fps\": " << format_double(s.low1_fps, 2)
              << ", \"low01_fps\": " << format_double(s.low01_fps, 2)
              << ", \"stddev_ms\": " << format_double(s.stddev_ms, 4) << "}";
        };
        std::ostringstream o;
        o << "{\n  \"format\": " << json_string(trace.format) << ",\n  \"invalid_lines\": " << a.invalid_lines << ",\n";
        o << "  \"frame_intervals\": "; stats_json(o, a.frame); o << ",\n";
        o << "  \"cpu_submission\": "; stats_json(o, a.submit); o << ",\n";
        o << "  \"presentation\": "; stats_json(o, a.present); o << ",\n";
        o << "  \"gpu_execution_provided\": " << json_bool(a.has_gpu) << ",\n";
        o << "  \"gpu_execution\": "; stats_json(o, a.gpu); o << ",\n";
        o << "  \"synchronization_waits\": "; stats_json(o, a.wait); o << ",\n";
        o << "  \"total_wait_ms\": " << format_double(a.wait_total_ms, 3) << ",\n";
        o << "  \"limitations\": \"Only categories present in the trace are measured. Frame intervals are CPU-side timestamps; GPU execution and display timing are not inferred.\"\n}\n";
        std::fputs(o.str().c_str(), stdout);
        return 0;
    }
    std::fputs(frame_analysis_to_text(a).c_str(), stdout);
    return 0;
}

int command_gpu(const Options& opts, const Config& cfg) {
    (void)cfg;
    GpuInfo info = detect_gpus();
    auto telemetry = collect_gpu_telemetry(info);

    if (opts.json) {
        std::ostringstream o;
        o << "{\n  \"vulkan_loader_present\": " << json_bool(info.vulkan_loader_present) << ",\n"
          << "  \"libdrm_present\": " << json_bool(info.libdrm_present) << ",\n"
          << "  \"nvml_present\": " << json_bool(info.nvml_present) << ",\n"
          << "  \"devices\": [";
        for (size_t i = 0; i < telemetry.size(); ++i) {
            const auto& t = telemetry[i];
            if (i) o << ",";
            auto opt = [&](const std::optional<double>& v, int prec) -> std::string {
                return v ? format_double(*v, prec) : std::string("null");
            };
            o << "\n    {\"card\": " << json_string(t.device.card)
              << ", \"vendor\": " << json_string(t.device.vendor_name)
              << ", \"pci_device\": " << json_string(t.device.pci_device)
              << ", \"driver\": " << json_string(t.device.driver)
              << ", \"backend\": " << json_string(t.device.backend)
              << ", \"source\": " << json_string(t.source)
              << ", \"utilization_percent\": " << opt(t.utilization_percent, 2)
              << ", \"frequency_mhz\": " << opt(t.frequency_mhz, 1)
              << ", \"vram_used_bytes\": " << opt(t.vram_used_bytes, 0)
              << ", \"vram_total_bytes\": " << opt(t.vram_total_bytes, 0)
              << ", \"power_watts\": " << opt(t.power_watts, 2)
              << ", \"temperature_c\": " << opt(t.temperature_c, 1)
              << ", \"unavailable_reason\": " << json_string(t.unavailable_reason) << "}";
        }
        if (!telemetry.empty()) o << "\n  ";
        o << "]\n}\n";
        std::fputs(o.str().c_str(), stdout);
        return 0;
    }

    std::printf("Velocity Engine GPU telemetry\n");
    std::printf("vulkan loader: %s  libdrm: %s  NVML: %s\n",
                info.vulkan_loader_present ? "present" : "absent",
                info.libdrm_present ? "present" : "absent",
                info.nvml_present ? "present" : "absent");
    if (telemetry.empty()) {
        std::printf("no DRM GPU devices detected\n");
        return 0;
    }
    for (const auto& t : telemetry) {
        std::printf("\n%s: %s 0x%s driver=%s backend=%s\n", t.device.card.c_str(),
                    t.device.vendor_name.c_str(), t.device.pci_device.c_str(),
                    t.device.driver.c_str(), t.device.backend.c_str());
        auto show = [](const char* name, const std::optional<double>& v, const char* unit,
                       int prec) {
            if (v) std::printf("  %-16s %s %s\n", name, format_double(*v, prec).c_str(), unit);
            else std::printf("  %-16s unavailable\n", name);
        };
        show("utilization", t.utilization_percent, "%", 1);
        show("frequency", t.frequency_mhz, "MHz", 1);
        show("vram_used", t.vram_used_bytes, "bytes", 0);
        show("vram_total", t.vram_total_bytes, "bytes", 0);
        show("power", t.power_watts, "W", 2);
        show("temperature", t.temperature_c, "C", 1);
        if (!t.source.empty()) std::printf("  source: %s\n", t.source.c_str());
        if (!t.unavailable_reason.empty())
            std::printf("  note: %s\n", t.unavailable_reason.c_str());
        if (!t.device.limitation.empty())
            std::printf("  limitation: %s\n", t.device.limitation.c_str());
    }
    return 0;
}

int command_memory(const Options& opts, const Config& cfg) {
    (void)cfg;
    MemorySnapshot sys = collect_memory();
    ProcessMemory proc = collect_process_memory(opts.pid);

    if (opts.json) {
        std::ostringstream o;
        o << "{\n  \"system\": {\n"
          << "    \"mem_total_kb\": " << sys.mem_total_kb << ",\n"
          << "    \"mem_available_kb\": " << sys.mem_available_kb << ",\n"
          << "    \"swap_total_kb\": " << sys.swap_total_kb << ",\n"
          << "    \"swap_free_kb\": " << sys.swap_free_kb << ",\n"
          << "    \"pressure_available\": " << json_bool(sys.pressure_available) << ",\n"
          << "    \"pressure_some_avg10\": " << format_double(sys.pressure_some_avg10, 2) << ",\n"
          << "    \"thp_available\": " << json_bool(sys.thp_available) << ",\n"
          << "    \"thp_mode\": " << json_string(sys.thp_mode) << ",\n"
          << "    \"numa_nodes\": " << sys.numa_nodes << "\n  },\n"
          << "  \"process\": {\n"
          << "    \"pid\": " << proc.pid << ",\n"
          << "    \"accessible\": " << json_bool(proc.accessible) << ",\n"
          << "    \"error\": " << json_string(proc.error) << ",\n"
          << "    \"smaps_available\": " << json_bool(proc.smaps_available) << ",\n"
          << "    \"smaps_note\": " << json_string(proc.smaps_note) << ",\n"
          << "    \"rss_kb\": " << proc.rss_kb << ",\n"
          << "    \"pss_kb\": " << proc.pss_kb << ",\n"
          << "    \"shared_clean_kb\": " << proc.shared_clean_kb << ",\n"
          << "    \"shared_dirty_kb\": " << proc.shared_dirty_kb << ",\n"
          << "    \"private_clean_kb\": " << proc.private_clean_kb << ",\n"
          << "    \"private_dirty_kb\": " << proc.private_dirty_kb << ",\n"
          << "    \"swap_kb\": " << proc.swap_kb << ",\n"
          << "    \"anonymous_kb\": " << proc.anonymous_kb << ",\n"
          << "    \"anon_huge_kb\": " << proc.anon_huge_kb << ",\n"
          << "    \"page_tables_kb\": " << proc.page_tables_kb << ",\n"
          << "    \"mapping_count\": " << proc.mapping_count << ",\n"
          << "    \"file_mappings\": " << proc.file_mappings << ",\n"
          << "    \"anon_mappings\": " << proc.anon_mappings << ",\n"
          << "    \"exec_mappings\": " << proc.exec_mappings << ",\n"
          << "    \"allocator_contention_note\": " << json_string(proc.allocator_contention_note) << "\n"
          << "  }\n}\n";
        std::fputs(o.str().c_str(), stdout);
        return proc.accessible ? 0 : 1;
    }

    std::printf("Velocity Engine memory diagnostics\n\n[SYSTEM]\n");
    if (sys.mem_total_kb > 0) {
        std::printf("  RAM: %.2f GiB total, %.2f GiB available\n",
                    static_cast<double>(sys.mem_total_kb) / 1048576.0,
                    static_cast<double>(sys.mem_available_kb) / 1048576.0);
        std::printf("  Swap: %.2f GiB total, %.2f GiB free\n",
                    static_cast<double>(sys.swap_total_kb) / 1048576.0,
                    static_cast<double>(sys.swap_free_kb) / 1048576.0);
    }
    std::printf("  pressure: %s\n", sys.pressure_available
                    ? ("some avg10=" + format_double(sys.pressure_some_avg10, 2)).c_str()
                    : "unavailable");
    std::printf("  THP: %s  NUMA nodes: %u\n",
                sys.thp_available ? sys.thp_mode.c_str() : "unavailable", sys.numa_nodes);
    std::printf("\n[PROCESS pid=%d]\n", proc.pid);
    if (!proc.accessible) {
        std::printf("  unavailable: %s\n", proc.error.c_str());
        return 1;
    }
    std::printf("  RSS: %llu kB  PSS: %llu kB  Anonymous: %llu kB  Swap: %llu kB\n",
                static_cast<unsigned long long>(proc.rss_kb),
                static_cast<unsigned long long>(proc.pss_kb),
                static_cast<unsigned long long>(proc.anonymous_kb),
                static_cast<unsigned long long>(proc.swap_kb));
    std::printf("  shared clean/dirty: %llu / %llu kB\n",
                static_cast<unsigned long long>(proc.shared_clean_kb),
                static_cast<unsigned long long>(proc.shared_dirty_kb));
    std::printf("  private clean/dirty: %llu / %llu kB\n",
                static_cast<unsigned long long>(proc.private_clean_kb),
                static_cast<unsigned long long>(proc.private_dirty_kb));
    std::printf("  AnonHugePages: %llu kB  PageTables: %llu kB\n",
                static_cast<unsigned long long>(proc.anon_huge_kb),
                static_cast<unsigned long long>(proc.page_tables_kb));
    if (proc.maps_available) {
        std::printf("  mappings: %llu total (%llu file, %llu anon, %llu executable)\n",
                    static_cast<unsigned long long>(proc.mapping_count),
                    static_cast<unsigned long long>(proc.file_mappings),
                    static_cast<unsigned long long>(proc.anon_mappings),
                    static_cast<unsigned long long>(proc.exec_mappings));
    }
    if (!proc.smaps_available && !proc.smaps_note.empty()) {
        std::printf("  note: %s\n", proc.smaps_note.c_str());
    }
    std::printf("  note: %s\n", proc.allocator_contention_note.c_str());
    return 0;
}

int command_cpu(const Options& opts, const Config& cfg) {
    (void)cfg;
    int interval = opts.interval_ms > 0 ? opts.interval_ms : 250;
    if (interval < 10) interval = 10;
    int samples = opts.count > 0 ? opts.count : 1;
    if (samples > 1000) samples = 1000;

    ProcessCpuSampler proc_sampler(opts.pid, opts.perf_threads);
    CpuSampler sys_sampler;
    (void)sys_sampler.sample();
    (void)proc_sampler.sample();

    ProcessCpuSnapshot ps;
    CpuSnapshot sys;
    for (int i = 0; i < samples; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(interval));
        ps = proc_sampler.sample();
        sys = sys_sampler.sample();
    }

    if (opts.json) {
        std::ostringstream o;
        o << "{\n"
          << "  \"system\": {\"busy_percent\": " << format_double(sys.busy_percent, 2)
          << ", \"load1\": " << format_double(sys.load1, 2) << "},\n"
          << "  \"process\": {\n"
          << "    \"pid\": " << ps.pid << ",\n"
          << "    \"accessible\": " << json_bool(ps.accessible) << ",\n"
          << "    \"error\": " << json_string(ps.error) << ",\n"
          << "    \"interval_seconds\": " << format_double(ps.interval_seconds, 4) << ",\n"
          << "    \"thread_count\": " << ps.thread_count << ",\n"
          << "    \"cpu_percent\": " << format_double(ps.process_cpu_percent, 2) << ",\n"
          << "    \"observed_migrations_interval\": " << ps.migrations_interval << ",\n"
          << "    \"run_delay_interval_ns\": " << ps.run_delay_interval_ns << ",\n"
          << "    \"avg_run_delay_ms\": " << format_double(ps.avg_run_delay_ms, 3) << ",\n"
          << "    \"max_run_delay_ms\": " << format_double(ps.max_run_delay_ms, 3) << ",\n"
          << "    \"per_thread_perf_requested\": " << json_bool(ps.per_thread_perf_requested) << ",\n"
          << "    \"per_thread_perf_available\": " << json_bool(ps.per_thread_perf_available) << ",\n"
          << "    \"per_thread_perf_reason\": " << json_string(ps.per_thread_perf_reason) << ",\n"
          << "    \"perf\": {\"available\": " << json_bool(ps.perf.available)
          << ", \"reason\": " << json_string(ps.perf.unavailable_reason)
          << ", \"task_clock_ms\": " << (ps.perf.task_clock_ns / 1000000ULL)
          << ", \"task_clock_delta_ms\": " << (ps.perf.task_clock_delta_ns / 1000000ULL)
          << ", \"context_switches\": " << ps.perf.context_switches
          << ", \"context_switches_delta\": " << ps.perf.context_switches_delta
          << ", \"cpu_migrations\": " << ps.perf.cpu_migrations
          << ", \"cpu_migrations_delta\": " << ps.perf.cpu_migrations_delta
          << ", \"page_faults\": " << ps.perf.page_faults
          << ", \"page_faults_delta\": " << ps.perf.page_faults_delta << "},\n"
          << "    \"threads\": [";
        for (size_t i = 0; i < ps.threads.size(); ++i) {
            const auto& t = ps.threads[i];
            if (i) o << ",";
            o << "\n      {\"tid\": " << t.tid
              << ", \"name\": " << json_string(t.name)
              << ", \"state\": " << json_string(std::string(1, t.state))
              << ", \"last_cpu\": " << t.last_cpu
              << ", \"cpu_percent\": " << format_double(t.cpu_percent, 2)
              << ", \"migrations\": " << t.migrations
              << ", \"run_delay_delta_ms\": " << format_double(static_cast<double>(t.run_delay_delta_ns) / 1e6, 3)
              << ", \"voluntary_ctxt\": " << t.voluntary_ctxt
              << ", \"nonvoluntary_ctxt\": " << t.nonvoluntary_ctxt
              << ", \"perf\": {\"available\": " << json_bool(t.perf.available)
              << ", \"reason\": " << json_string(t.perf.unavailable_reason)
              << ", \"task_clock_delta_ms\": " << (t.perf.task_clock_delta_ns / 1000000ULL)
              << ", \"context_switches_delta\": " << t.perf.context_switches_delta
              << ", \"cpu_migrations_delta\": " << t.perf.cpu_migrations_delta
              << ", \"page_faults_delta\": " << t.perf.page_faults_delta << "}}";
        }
        if (!ps.threads.empty()) o << "\n    ";
        o << "]\n  }\n}\n";
        std::fputs(o.str().c_str(), stdout);
        return ps.accessible ? 0 : 1;
    }

    std::printf("Velocity Engine CPU diagnostics\n");
    std::printf("system: busy %.1f%%  load %s\n", sys.busy_percent,
                format_double(sys.load1, 2).c_str());
    std::printf("process pid=%d: %s\n", ps.pid, ps.accessible ? "accessible" : ps.error.c_str());
    if (ps.accessible) {
        std::printf("  cpu: %.1f%%  threads: %zu  interval: %.3fs\n", ps.process_cpu_percent,
                    ps.thread_count, ps.interval_seconds);
        std::printf("  observed migrations (between samples): %llu\n",
                    static_cast<unsigned long long>(ps.migrations_interval));
        std::printf("  run delay: avg %.3f ms, max %.3f ms\n", ps.avg_run_delay_ms,
                    ps.max_run_delay_ms);
        if (ps.perf.available) {
            std::printf("  perf(software): task-clock delta %llu ms, ctxt-switch delta %llu, "
                        "migration delta %llu, page-fault delta %llu\n",
                        static_cast<unsigned long long>(ps.perf.task_clock_delta_ns / 1000000ULL),
                        static_cast<unsigned long long>(ps.perf.context_switches_delta),
                        static_cast<unsigned long long>(ps.perf.cpu_migrations_delta),
                        static_cast<unsigned long long>(ps.perf.page_faults_delta));
        } else {
            std::printf("  perf: unavailable (%s)\n", ps.perf.unavailable_reason.c_str());
        }
        if (ps.per_thread_perf_requested) {
            if (ps.per_thread_perf_available) {
                std::printf("  per-thread perf: available (see table / JSON deltas)\n");
            } else {
                std::printf("  per-thread perf: unavailable (%s)\n",
                            ps.per_thread_perf_reason.c_str());
            }
        }
        std::printf("\n  %-7s %-16s %-5s %-4s %-7s %-6s %-9s %-9s %-9s\n",
                    "TID", "NAME", "STATE", "CPU", "CPU%", "MIGR", "DELAY_MS", "VOL_CTX", "NONVOL");
        for (const auto& t : ps.threads) {
            std::printf("  %-7d %-16.16s %-5c %-4d %-7.1f %-6llu %-9.3f %-9llu %-9llu\n",
                        t.tid, t.name.c_str(), t.state, t.last_cpu, t.cpu_percent,
                        static_cast<unsigned long long>(t.migrations),
                        static_cast<double>(t.run_delay_delta_ns) / 1e6,
                        static_cast<unsigned long long>(t.voluntary_ctxt),
                        static_cast<unsigned long long>(t.nonvoluntary_ctxt));
        }
        std::printf("\nnote: migrations are those observed between samples; short-lived\n"
                    "      migrations inside the sampling interval are not visible.\n");
    }
    return ps.accessible ? 0 : 1;
}

void print_help() {
    std::printf(
        "Velocity Engine %s — Linux gaming diagnostics (diagnostics-only default)\n\n"
        "usage: velocity [--config PATH] [--json] <command> [options]\n\n"
        "commands:\n"
        "  doctor                 Check available interfaces and capabilities\n"
        "  inspect                Show CPU/memory/GPU topology and capabilities\n"
        "  status                 Show a current process/system snapshot\n"
        "  monitor                Live monitor (--interval MS, --count N)\n"
        "  report                 Emit structured JSON snapshot\n"
        "  benchmark              Measure internal diagnostics collection overhead\n"
        "    --allocators         Compare glibc malloc with loadable allocators in child processes\n"
        "    --compare-optimizations  Compare diagnostics vs low-overhead collection\n"
        "    --modes              Compare off vs diagnostics vs opt-in optimized overhead\n"
        "  cpu [--pid PID] [--perf-threads]  Per-thread CPU diagnostics and scheduling delays\n"
        "  memory [--pid PID]     Memory diagnostics (smaps_rollup, mappings, pressure)\n"
        "  memory-eval [status|run]  Isolated child-process allocator evaluation\n"
        "    --velocity-memory / --no-velocity-memory  Override config for this command only\n"
        "    --eval-allocators LIST  Subset of glibc,velocity,jemalloc,tcmalloc,tcmalloc-minimal,mimalloc\n"
        "  gpu                    GPU detection and telemetry backends\n"
        "  frames <trace>         Analyze frame-time/latency trace (CSV or JSON)\n"
        "  profile list           List built-in profiles\n"
        "  profile show <name>    Show profile details\n"
        "  config show            Show effective configuration\n"
        "  config validate        Validate configuration\n"
        "  version                Print version\n"
        "  help                   Show this help\n",
        VELOCITY_VERSION_STRING);
}

int run(int argc, char** argv) {
    Options opts;
    std::string parse_error;
    if (!parse_args(argc, argv, opts, parse_error)) {
        std::fprintf(stderr, "error: %s\n", parse_error.c_str());
        return 2;
    }
    if (opts.version) {
        std::printf("velocity %s (abi %d)\n", VELOCITY_VERSION_STRING, VELOCITY_ABI_VERSION);
        return 0;
    }
    if (opts.help || opts.positional.empty() || opts.positional[0] == "help") {
        print_help();
        return opts.positional.empty() && !opts.help ? 2 : 0;
    }

    const std::string& command = opts.positional[0];
    if (command == "version") {
        std::printf("velocity %s (abi %d)\n", VELOCITY_VERSION_STRING, VELOCITY_ABI_VERSION);
        return 0;
    }
    if (command == "config") return command_config(opts);
    if (command == "profile") return command_profile(opts);

    Config cfg;
    std::string source, err;
    if (!load_config(opts, cfg, source, err)) {
        std::fprintf(stderr, "config error: %s\n", err.c_str());
        return 1;
    }
    LogLevel level = LogLevel::Info;
    if (log_parse_level(cfg.log_level, level)) log_set_level(level);

    if (command == "doctor") return command_doctor(opts, cfg, source);
    if (command == "inspect") return command_inspect(opts, cfg);
    if (command == "status") return command_status(opts, cfg);
    if (command == "report") return command_report(opts, cfg);
    if (command == "benchmark") return command_benchmark(opts, cfg);
    if (command == "cpu") return command_cpu(opts, cfg);
    if (command == "memory") return command_memory(opts, cfg);
    if (command == "memory-eval") return command_memory_eval(opts, cfg, source);
    if (command == "gpu") return command_gpu(opts, cfg);
    if (command == "frames") return command_frames(opts, cfg);
    if (command == "monitor") return run_monitor(cfg, opts.interval_ms, opts.count, opts.json);

    std::fprintf(stderr, "unknown command: %s\n", command.c_str());
    print_help();
    return 2;
}

} // namespace velocity::cli
