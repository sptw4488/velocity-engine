#pragma once

#include <chrono>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace velocity {

struct PerfCounterValues {
    bool available = false;
    std::string unavailable_reason;
    uint64_t task_clock_ns = 0;
    uint64_t context_switches = 0;
    uint64_t cpu_migrations = 0;
    uint64_t page_faults = 0;
    // Interval deltas.
    uint64_t task_clock_delta_ns = 0;
    uint64_t context_switches_delta = 0;
    uint64_t cpu_migrations_delta = 0;
    uint64_t page_faults_delta = 0;
};

struct ThreadCpuStat {
    int tid = 0;
    std::string name;
    char state = '?';
    int last_cpu = -1;
    uint64_t utime_ticks = 0;
    uint64_t stime_ticks = 0;
    uint64_t minflt = 0;
    uint64_t majflt = 0;
    uint64_t voluntary_ctxt = 0;
    uint64_t nonvoluntary_ctxt = 0;
    uint64_t run_time_ns = 0;
    uint64_t run_delay_ns = 0;
    // Interval delta values (0 on first sample).
    uint64_t migrations = 0;
    uint64_t run_delay_delta_ns = 0;
    double cpu_percent = 0.0;
    PerfCounterValues perf;
};

struct ProcessCpuSnapshot {
    int pid = 0;
    bool accessible = false;
    std::string error;
    double interval_seconds = 0.0;
    size_t thread_count = 0;
    double process_cpu_percent = 0.0;
    uint64_t migrations_interval = 0;
    uint64_t run_delay_interval_ns = 0;
    double avg_run_delay_ms = 0.0;
    double max_run_delay_ms = 0.0;
    std::vector<ThreadCpuStat> threads;
    PerfCounterValues perf;
    bool per_thread_perf_requested = false;
    bool per_thread_perf_available = false;
    std::string per_thread_perf_reason;
};

// Parses one /proc/<pid>/task/<tid>/stat line. Exposed for unit testing.
bool parse_task_stat_line(const std::string& line, ThreadCpuStat& out);
// Parses /proc/<pid>/task/<tid>/schedstat ("run_ns delay_ns slices").
bool parse_schedstat_line(const std::string& line, uint64_t& run_ns, uint64_t& delay_ns);

class ProcessCpuSampler {
public:
    explicit ProcessCpuSampler(int pid, bool per_thread_perf = false);
    ~ProcessCpuSampler();
    ProcessCpuSampler(const ProcessCpuSampler&) = delete;
    ProcessCpuSampler& operator=(const ProcessCpuSampler&) = delete;

    int pid() const { return pid_; }
    ProcessCpuSnapshot sample();

private:
    struct ThreadPrev {
        int last_cpu = -1;
        uint64_t utime_ticks = 0;
        uint64_t stime_ticks = 0;
        uint64_t run_delay_ns = 0;
    };
    int pid_ = 0;
    bool has_prev_ = false;
    uint64_t prev_ticks_ = 0;
    std::chrono::steady_clock::time_point prev_time_{};
    std::map<int, ThreadPrev> prev_threads_;
    int perf_fds_[4] = {-1, -1, -1, -1};
    bool per_thread_perf_ = false;
    struct ThreadPerfState {
        int fds[4] = {-1, -1, -1, -1};
        uint64_t prev[4] = {0, 0, 0, 0};
        bool prev_valid = false;
        bool available = false;
        std::string reason;
    };
    std::map<int, ThreadPerfState> thread_perf_;
    void close_thread_perf(ThreadPerfState& state);
    bool perf_probed_ = false;
    bool perf_available_ = false;
    std::string perf_reason_;
    uint64_t prev_perf_values_[4] = {0, 0, 0, 0};

    void close_perf();
    void open_perf();
};

} // namespace velocity
