#include "velocity/cpu.h"
#include "velocity/platform.h"

#include <algorithm>
#include <cerrno>
#include <set>
#include <cstring>
#include <fstream>
#include <linux/perf_event.h>
#include <sstream>
#include <sys/syscall.h>
#include <unistd.h>

namespace velocity {
namespace {

unsigned count_online_cpus() {
    auto text = read_file("/sys/devices/system/cpu/online");
    if (!text) return 0;
    // Parse forms like "0-7" or "0".
    unsigned count = 0;
    std::string s = trim_copy(*text);
    size_t i = 0;
    while (i < s.size()) {
        size_t dash = s.find('-', i);
        size_t comma = s.find(',', i);
        size_t end = std::min(dash == std::string::npos ? s.size() : dash,
                              comma == std::string::npos ? s.size() : comma);
        uint64_t a = 0;
        if (!parse_u64(std::string_view(s).substr(i, end - i), a)) break;
        if (dash != std::string::npos && (comma == std::string::npos || dash < comma)) {
            size_t end2 = (comma == std::string::npos) ? s.size() : comma;
            uint64_t b = 0;
            if (parse_u64(std::string_view(s).substr(dash + 1, end2 - dash - 1), b) && b >= a) {
                count += static_cast<unsigned>(b - a + 1);
            }
            i = end2 + 1;
        } else {
            count += 1;
            i = end + 1;
        }
    }
    return count;
}

double read_cpu_freq_mhz(const std::string& path) {
    auto line = read_first_line(path);
    if (!line) return 0.0;
    uint64_t khz = 0;
    if (!parse_u64(trim_copy(*line), khz)) return 0.0;
    return static_cast<double>(khz) / 1000.0;
}

uint64_t read_self_schedstat_delay() {
    auto line = read_first_line("/proc/self/schedstat");
    if (!line) return 0;
    auto parts = split_ws(*line);
    if (parts.size() < 2) return 0;
    uint64_t v = 0;
    return parse_u64(parts[1], v) ? v : 0;
}

} // namespace

CpuTopology detect_cpu_topology() {
    CpuTopology t;
    auto cpuinfo = read_file("/proc/cpuinfo");
    if (cpuinfo) {
        std::istringstream in(*cpuinfo);
        std::string line;
        unsigned processor_count = 0;
        std::set<std::string> seen_cores;
        std::set<std::string> seen_phys;
        std::string current_phys;
        while (std::getline(in, line)) {
            if (line.rfind("processor", 0) == 0) ++processor_count;
            else if (line.rfind("model name", 0) == 0 && t.model.empty()) {
                size_t c = line.find(':');
                if (c != std::string::npos) t.model = trim_copy(line.substr(c + 1));
            } else if (line.rfind("vendor_id", 0) == 0 && t.vendor.empty()) {
                size_t c = line.find(':');
                if (c != std::string::npos) t.vendor = trim_copy(line.substr(c + 1));
            } else if (line.rfind("core id", 0) == 0) {
                size_t c = line.find(':');
                if (c != std::string::npos) {
                    std::string v = trim_copy(line.substr(c + 1));
                    seen_cores.insert(current_phys + ":" + v);
                }
            } else if (line.rfind("physical id", 0) == 0) {
                size_t c = line.find(':');
                if (c != std::string::npos) {
                    current_phys = trim_copy(line.substr(c + 1));
                    seen_phys.insert(current_phys);
                }
            }
        }
        t.logical_cpus = processor_count;
        t.sockets = seen_phys.empty() ? 1 : static_cast<unsigned>(seen_phys.size());
        t.physical_cores = seen_cores.empty() ? 0 : static_cast<unsigned>(seen_cores.size());
        if (t.physical_cores == 0 && processor_count > 0) {
            // Fall back to sysfs topology if /proc/cpuinfo lacks core ids.
            t.topology_available = false;
        } else {
            t.topology_available = true;
            t.threads_per_core = t.physical_cores ? t.logical_cpus / t.physical_cores : 0;
        }
    }
    unsigned online = count_online_cpus();
    if (online > 0) t.logical_cpus = online;
    if (t.vendor.empty()) {
#if defined(__x86_64__) || defined(__i386__)
        t.vendor = "GenuineIntel/AMD";
#elif defined(__aarch64__)
        t.vendor = "ARM";
#endif
    }
#if defined(__x86_64__)
    t.architecture = "x86_64";
#elif defined(__i386__)
    t.architecture = "x86";
#elif defined(__aarch64__)
    t.architecture = "aarch64";
#elif defined(__riscv)
    t.architecture = "riscv64";
#else
    t.architecture = "unknown";
#endif
    return t;
}

CpuPressure read_cpu_pressure() {
    CpuPressure p;
    auto text = read_file("/proc/pressure/cpu");
    if (!text) return p;
    std::istringstream in(*text);
    std::string line;
    while (std::getline(in, line)) {
        auto parts = split_ws(line);
        if (parts.empty()) continue;
        bool is_some = parts[0] == "some";
        bool is_full = parts[0] == "full";
        if (!is_some && !is_full) continue;
        for (size_t i = 1; i < parts.size(); ++i) {
            size_t eq = parts[i].find('=');
            if (eq == std::string::npos) continue;
            std::string key = parts[i].substr(0, eq);
            std::string val = parts[i].substr(eq + 1);
            double d = 0.0;
            uint64_t u = 0;
            if (key == "avg10") { parse_double(val, d); if (is_some) p.some_avg10 = d; else p.full_avg10 = d; }
            else if (key == "avg60") { parse_double(val, d); if (is_some) p.some_avg60 = d; }
            else if (key == "avg300") { parse_double(val, d); if (is_some) p.some_avg300 = d; }
            else if (key == "total") {
                if (parse_u64(val, u)) {
                    if (is_some) p.some_total_us = u;
                    else p.full_total_us = u;
                }
            }
        }
    }
    p.available = true;
    return p;
}

bool probe_perf_counters(std::string* reason) {
    struct perf_event_attr attr {};
    attr.type = PERF_TYPE_SOFTWARE;
    attr.size = sizeof(attr);
    attr.config = PERF_COUNT_SW_TASK_CLOCK;
    attr.disabled = 1;
    attr.exclude_kernel = 1;
    attr.exclude_hv = 1;
    long fd = syscall(SYS_perf_event_open, &attr, 0, -1, -1, 0);
    if (fd >= 0) {
        ::close(static_cast<int>(fd));
        return true;
    }
    if (reason) {
        if (errno == EACCES || errno == EPERM) {
            *reason = "perf_event_open denied (perf_event_paranoid or permissions)";
        } else if (errno == ENOENT) {
            *reason = "perf_event_open unavailable on this kernel";
        } else {
            *reason = std::string("perf_event_open failed: ") + std::strerror(errno);
        }
    }
    return false;
}

CpuSampler::CpuSampler(CpuCollectOptions options)
    : topo_(detect_cpu_topology()), options_(options) {
    if (options_.cache_static) {
        double max_mhz = 0.0;
        for (unsigned cpu = 0; cpu < topo_.logical_cpus; ++cpu) {
            std::string base = "/sys/devices/system/cpu/cpu" + std::to_string(cpu) + "/cpufreq/";
            double maxf = read_cpu_freq_mhz(base + "cpuinfo_max_freq");
            if (maxf > max_mhz) max_mhz = maxf;
        }
        cached_max_freq_mhz_ = max_mhz;
    }
}

CpuTopology CpuSampler::topology() const { return topo_; }

bool CpuSampler::read_times(std::vector<CpuTimes>& out) const {
    out.clear();
    std::ifstream in("/proc/stat");
    if (!in) return false;
    std::string line;
    while (std::getline(in, line)) {
        if (line.rfind("cpu", 0) != 0) continue;
        auto parts = split_ws(line);
        if (parts.empty()) continue;
        if (parts[0] == "cpu") {
            uint64_t user = 0, nice = 0, system = 0, idle = 0, iowait = 0, irq = 0, softirq = 0, steal = 0;
            if (parts.size() < 5) return false;
            parse_u64(parts[1], user);
            parse_u64(parts[2], nice);
            parse_u64(parts[3], system);
            parse_u64(parts[4], idle);
            if (parts.size() > 5) parse_u64(parts[5], iowait);
            if (parts.size() > 6) parse_u64(parts[6], irq);
            if (parts.size() > 7) parse_u64(parts[7], softirq);
            if (parts.size() > 8) parse_u64(parts[8], steal);
            CpuTimes t;
            t.idle = idle + iowait;
            t.total = user + nice + system + irq + softirq + steal + t.idle;
            if (out.empty()) out.push_back(t);
            else out[0] = t;
        } else {
            uint64_t user = 0, nice = 0, system = 0, idle = 0, iowait = 0, irq = 0, softirq = 0, steal = 0;
            if (parts.size() < 5) continue;
            parse_u64(parts[1], user);
            parse_u64(parts[2], nice);
            parse_u64(parts[3], system);
            parse_u64(parts[4], idle);
            if (parts.size() > 5) parse_u64(parts[5], iowait);
            if (parts.size() > 6) parse_u64(parts[6], irq);
            if (parts.size() > 7) parse_u64(parts[7], softirq);
            if (parts.size() > 8) parse_u64(parts[8], steal);
            CpuTimes t;
            t.idle = idle + iowait;
            t.total = user + nice + system + irq + softirq + steal + t.idle;
            out.push_back(t);
        }
    }
    return out.size() >= 2;
}

CpuSnapshot CpuSampler::sample() {
    CpuSnapshot s;
    std::vector<CpuTimes> cur;
    if (read_times(cur)) {
        if (has_prev_ && prev_.size() == cur.size()) {
            auto pct = [](const CpuTimes& a, const CpuTimes& b) -> double {
                if (b.total <= a.total) return 0.0;
                uint64_t dt = b.total - a.total;
                uint64_t di = b.idle >= a.idle ? b.idle - a.idle : 0;
                return 100.0 * static_cast<double>(dt - std::min(di, dt)) / static_cast<double>(dt);
            };
            if (!cur.empty()) s.busy_percent = pct(prev_[0], cur[0]);
            for (size_t i = 1; i < cur.size(); ++i) {
                s.per_cpu_busy_percent.push_back(pct(prev_[i], cur[i]));
            }
        }
        prev_ = cur;
        has_prev_ = true;
    }

    if (auto load = read_file("/proc/loadavg")) {
        auto parts = split_ws(*load);
        if (parts.size() >= 3) {
            parse_double(parts[0], s.load1);
            parse_double(parts[1], s.load5);
            parse_double(parts[2], s.load15);
        }
    }

    // Average current frequency across online CPUs, if cpufreq is exposed.
    // low_overhead intentionally skips optional per-CPU frequency and pressure queries.
    if (!options_.low_overhead) {
        unsigned online = topo_.logical_cpus;
        double sum_mhz = 0.0;
        double max_mhz = 0.0;
        unsigned freq_count = 0;
        for (unsigned cpu = 0; cpu < online; ++cpu) {
            std::string base = "/sys/devices/system/cpu/cpu" + std::to_string(cpu) + "/cpufreq/";
            double cur = read_cpu_freq_mhz(base + "scaling_cur_freq");
            if (cur == 0.0) cur = read_cpu_freq_mhz(base + "cpuinfo_cur_freq");
            if (cur > 0.0) { sum_mhz += cur; ++freq_count; }
            if (!options_.cache_static) {
                double maxf = read_cpu_freq_mhz(base + "cpuinfo_max_freq");
                if (maxf > max_mhz) max_mhz = maxf;
            }
        }
        if (freq_count > 0) s.avg_freq_mhz = sum_mhz / static_cast<double>(freq_count);
        s.max_freq_mhz = options_.cache_static ? cached_max_freq_mhz_ : max_mhz;
        s.pressure = read_cpu_pressure();
    } else {
        s.max_freq_mhz = options_.cache_static ? cached_max_freq_mhz_ : 0.0;
        s.source_note = "procfs/sysfs (low_overhead: optional frequency/pressure skipped)";
    }

    if (auto status = read_file("/proc/self/status")) {
        std::istringstream in(*status);
        std::string line;
        while (std::getline(in, line)) {
            uint64_t v = 0;
            if (line.rfind("voluntary_ctxt_switches:", 0) == 0) {
                if (parse_u64(trim_copy(line.substr(24)), v)) s.self_voluntary_ctxt = v;
            } else if (line.rfind("nonvoluntary_ctxt_switches:", 0) == 0) {
                if (parse_u64(trim_copy(line.substr(27)), v)) s.self_involuntary_ctxt = v;
            }
        }
    }
    s.self_run_delay_ns = read_self_schedstat_delay();

    std::string reason;
    s.perf_available = probe_perf_counters(&reason);
    if (!s.perf_available) s.perf_unavailable_reason = reason;
    s.source_note = "procfs/sysfs";
    return s;
}

} // namespace velocity
