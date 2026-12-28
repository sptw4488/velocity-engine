#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace velocity {

struct CpuTopology {
    std::string model;
    std::string vendor;
    std::string architecture;
    unsigned logical_cpus = 0;
    unsigned physical_cores = 0;
    unsigned sockets = 0;
    unsigned threads_per_core = 0;
    bool topology_available = false;
};

struct CpuPressure {
    bool available = false;
    double some_avg10 = 0.0;
    double some_avg60 = 0.0;
    double some_avg300 = 0.0;
    uint64_t some_total_us = 0;
    double full_avg10 = 0.0;
    uint64_t full_total_us = 0;
};

struct CpuSnapshot {
    double busy_percent = 0.0;
    std::vector<double> per_cpu_busy_percent;
    double load1 = 0.0, load5 = 0.0, load15 = 0.0;
    double avg_freq_mhz = 0.0;
    double max_freq_mhz = 0.0;
    CpuPressure pressure;
    uint64_t self_voluntary_ctxt = 0;
    uint64_t self_involuntary_ctxt = 0;
    uint64_t self_run_delay_ns = 0;
    bool perf_available = false;
    std::string perf_unavailable_reason;
    std::string source_note;
};

struct CpuTimes {
    uint64_t total = 0;
    uint64_t idle = 0;
};

struct CpuCollectOptions {
    bool cache_static = false;   // cache static topology/frequency limits
    bool low_overhead = false;   // skip optional per-sample frequency/pressure reads
};

class CpuSampler {
public:
    explicit CpuSampler(CpuCollectOptions options = {});
    CpuTopology topology() const;
    CpuSnapshot sample();

private:
    bool read_times(std::vector<CpuTimes>& out) const;
    std::vector<CpuTimes> prev_;
    bool has_prev_ = false;
    CpuTopology topo_;
    CpuCollectOptions options_;
    double cached_max_freq_mhz_ = 0.0;
};

CpuTopology detect_cpu_topology();
CpuPressure read_cpu_pressure();
bool probe_perf_counters(std::string* reason);

} // namespace velocity
