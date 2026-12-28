#include "velocity/cpu_process.h"
#include "velocity/platform.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <linux/perf_event.h>
#include <set>
#include <sstream>
#include <sys/syscall.h>
#include <unistd.h>

namespace velocity {
namespace {

long perf_open(struct perf_event_attr* attr, pid_t pid, int cpu, int group_fd,
               unsigned long flags) {
    return syscall(SYS_perf_event_open, attr, pid, cpu, group_fd, flags);
}

bool parse_thread_status(const std::string& path, uint64_t& vol, uint64_t& nonvol) {
    auto text = read_file(path);
    if (!text) return false;
    std::istringstream in(*text);
    std::string line;
    bool ok = false;
    while (std::getline(in, line)) {
        if (line.rfind("voluntary_ctxt_switches:", 0) == 0) {
            if (parse_u64(trim_copy(line.substr(24)), vol)) ok = true;
        } else if (line.rfind("nonvoluntary_ctxt_switches:", 0) == 0) {
            if (parse_u64(trim_copy(line.substr(27)), nonvol)) ok = true;
        }
    }
    return ok;
}

} // namespace

bool parse_task_stat_line(const std::string& line, ThreadCpuStat& out) {
    size_t lp = line.find('(');
    size_t rp = line.rfind(')');
    if (lp == std::string::npos || rp == std::string::npos || rp < lp) return false;
    out.name = line.substr(lp + 1, rp - lp - 1);
    auto parts = split_ws(std::string_view(line).substr(rp + 1));
    if (parts.size() < 37) return false;
    out.state = parts[0].empty() ? '?' : parts[0][0];
    parse_u64(parts[7], out.minflt);
    parse_u64(parts[9], out.majflt);
    parse_u64(parts[11], out.utime_ticks);
    parse_u64(parts[12], out.stime_ticks);
    uint64_t cpu = 0;
    if (parse_u64(parts[36], cpu)) out.last_cpu = static_cast<int>(cpu);
    return true;
}

bool parse_schedstat_line(const std::string& line, uint64_t& run_ns, uint64_t& delay_ns) {
    auto parts = split_ws(line);
    if (parts.size() < 2) return false;
    return parse_u64(parts[0], run_ns) && parse_u64(parts[1], delay_ns);
}

ProcessCpuSampler::ProcessCpuSampler(int pid, bool per_thread_perf)
    : pid_(pid), per_thread_perf_(per_thread_perf) {
    if (pid_ <= 0) pid_ = static_cast<int>(::getpid());
    prev_time_ = std::chrono::steady_clock::now();
}

ProcessCpuSampler::~ProcessCpuSampler() {
    close_perf();
    for (auto& entry : thread_perf_) close_thread_perf(entry.second);
    thread_perf_.clear();
}

void ProcessCpuSampler::close_thread_perf(ThreadPerfState& state) {
    for (int& fd : state.fds) {
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
    }
}

void ProcessCpuSampler::close_perf() {
    for (int& fd : perf_fds_) {
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
    }
}

void ProcessCpuSampler::open_perf() {
    if (perf_probed_) return;
    perf_probed_ = true;

    struct Counter {
        uint64_t config;
        bool required;
    };
    const Counter counters[4] = {
        {PERF_COUNT_SW_TASK_CLOCK, true},
        {PERF_COUNT_SW_CONTEXT_SWITCHES, true},
        {PERF_COUNT_SW_CPU_MIGRATIONS, true},
        {PERF_COUNT_SW_PAGE_FAULTS, true},
    };

    for (int i = 0; i < 4; ++i) {
        struct perf_event_attr attr {};
        attr.type = PERF_TYPE_SOFTWARE;
        attr.size = sizeof(attr);
        attr.config = counters[i].config;
        attr.disabled = 0;
        attr.exclude_kernel = 1;
        attr.exclude_hv = 1;
        attr.inherit = 0;
        long fd = perf_open(&attr, static_cast<pid_t>(pid_), -1, -1, 0);
        if (fd < 0) {
            perf_reason_ = std::string("perf_event_open failed: ") + std::strerror(errno);
            close_perf();
            perf_available_ = false;
            return;
        }
        perf_fds_[i] = static_cast<int>(fd);
    }
    perf_available_ = true;
}

ProcessCpuSnapshot ProcessCpuSampler::sample() {
    ProcessCpuSnapshot snap;
    snap.pid = pid_;
    snap.per_thread_perf_requested = per_thread_perf_;

    const long clk_tck = ::sysconf(_SC_CLK_TCK);
    const double clk = clk_tck > 0 ? static_cast<double>(clk_tck) : 100.0;

    std::string task_dir = "/proc/" + std::to_string(pid_) + "/task";
    DIR* dir = ::opendir(task_dir.c_str());
    if (!dir) {
        snap.accessible = false;
        snap.error = std::string("cannot read ") + task_dir + ": " + std::strerror(errno);
        return snap;
    }

    std::vector<int> tids;
    while (dirent* ent = ::readdir(dir)) {
        uint64_t tid = 0;
        if (parse_u64(ent->d_name, tid) && tid > 0) tids.push_back(static_cast<int>(tid));
    }
    ::closedir(dir);
    std::sort(tids.begin(), tids.end());

    const bool had_prev = has_prev_;
    auto now = std::chrono::steady_clock::now();
    double interval_s = std::chrono::duration<double>(now - prev_time_).count();
    if (!had_prev || interval_s <= 0.0) interval_s = 0.0;
    snap.interval_seconds = interval_s;

    uint64_t total_ticks_delta = 0;
    for (int tid : tids) {
        std::string base = task_dir + "/" + std::to_string(tid);
        auto stat_line = read_first_line(base + "/stat");
        if (!stat_line) continue;
        ThreadCpuStat ts;
        ts.tid = tid;
        if (!parse_task_stat_line(*stat_line, ts)) continue;

        if (auto sched = read_first_line(base + "/schedstat")) {
            parse_schedstat_line(*sched, ts.run_time_ns, ts.run_delay_ns);
        }
        parse_thread_status(base + "/status", ts.voluntary_ctxt, ts.nonvoluntary_ctxt);

        auto it = prev_threads_.find(tid);
        if (had_prev && it != prev_threads_.end()) {
            const ThreadPrev& p = it->second;
            if (ts.last_cpu >= 0 && p.last_cpu >= 0 && ts.last_cpu != p.last_cpu) {
                ts.migrations = 1;
            }
            uint64_t du = ts.utime_ticks >= p.utime_ticks ? ts.utime_ticks - p.utime_ticks : 0;
            uint64_t ds = ts.stime_ticks >= p.stime_ticks ? ts.stime_ticks - p.stime_ticks : 0;
            uint64_t dt = du + ds;
            total_ticks_delta += dt;
            if (interval_s > 0.0) {
                ts.cpu_percent = 100.0 * static_cast<double>(dt) / (clk * interval_s);
            }
            if (ts.run_delay_ns >= p.run_delay_ns) {
                ts.run_delay_delta_ns = ts.run_delay_ns - p.run_delay_ns;
            }
        }
        if (per_thread_perf_) {
            auto& tps = thread_perf_[tid];
            if (tps.fds[0] < 0 && !tps.available && tps.reason.empty()) {
                static const uint64_t configs[4] = {
                    PERF_COUNT_SW_TASK_CLOCK,
                    PERF_COUNT_SW_CONTEXT_SWITCHES,
                    PERF_COUNT_SW_CPU_MIGRATIONS,
                    PERF_COUNT_SW_PAGE_FAULTS,
                };
                bool ok = true;
                std::string reason;
                for (int i = 0; i < 4; ++i) {
                    struct perf_event_attr attr {};
                    attr.type = PERF_TYPE_SOFTWARE;
                    attr.size = sizeof(attr);
                    attr.config = configs[i];
                    attr.disabled = 0;
                    attr.exclude_kernel = 1;
                    attr.exclude_hv = 1;
                    long fd = perf_open(&attr, static_cast<pid_t>(tid), -1, -1, 0);
                    if (fd < 0) {
                        reason = std::string("perf_event_open(tid) failed: ") + std::strerror(errno);
                        ok = false;
                        break;
                    }
                    tps.fds[i] = static_cast<int>(fd);
                }
                if (!ok) {
                    close_thread_perf(tps);
                    tps.reason = reason;
                    tps.available = false;
                } else {
                    tps.available = true;
                }
            }
            ts.perf.available = tps.available;
            if (!tps.available) {
                ts.perf.unavailable_reason = tps.reason;
                if (snap.per_thread_perf_reason.empty()) snap.per_thread_perf_reason = tps.reason;
            } else {
                uint64_t values[4] = {0, 0, 0, 0};
                bool read_ok = true;
                for (int i = 0; i < 4; ++i) {
                    ssize_t n = ::read(tps.fds[i], &values[i], sizeof(values[i]));
                    if (n != static_cast<ssize_t>(sizeof(values[i]))) {
                        read_ok = false;
                        break;
                    }
                }
                if (!read_ok) {
                    ts.perf.available = false;
                    ts.perf.unavailable_reason = "perf thread counter read failed";
                    if (snap.per_thread_perf_reason.empty())
                        snap.per_thread_perf_reason = ts.perf.unavailable_reason;
                } else {
                    uint64_t deltas[4] = {0, 0, 0, 0};
                    if (tps.prev_valid) {
                        for (int i = 0; i < 4; ++i) {
                            deltas[i] = values[i] >= tps.prev[i] ? values[i] - tps.prev[i] : 0;
                        }
                    }
                    ts.perf.task_clock_ns = values[0];
                    ts.perf.context_switches = values[1];
                    ts.perf.cpu_migrations = values[2];
                    ts.perf.page_faults = values[3];
                    ts.perf.task_clock_delta_ns = deltas[0];
                    ts.perf.context_switches_delta = deltas[1];
                    ts.perf.cpu_migrations_delta = deltas[2];
                    ts.perf.page_faults_delta = deltas[3];
                    for (int i = 0; i < 4; ++i) tps.prev[i] = values[i];
                    tps.prev_valid = true;
                    snap.per_thread_perf_available = true;
                }
            }
        }
        snap.migrations_interval += ts.migrations;
        snap.run_delay_interval_ns += ts.run_delay_delta_ns;
        snap.threads.push_back(ts);
    }
    if (per_thread_perf_) {
        std::set<int> alive;
        for (const auto& t : snap.threads) alive.insert(t.tid);
        for (auto it = thread_perf_.begin(); it != thread_perf_.end();) {
            if (alive.find(it->first) == alive.end()) {
                close_thread_perf(it->second);
                it = thread_perf_.erase(it);
            } else {
                ++it;
            }
        }
        if (!snap.per_thread_perf_available && snap.per_thread_perf_reason.empty()) {
            snap.per_thread_perf_reason = "per-thread perf counters unavailable";
        }
    }
    snap.thread_count = snap.threads.size();
    snap.accessible = !snap.threads.empty();
    if (!snap.accessible) snap.error = "no readable threads in " + task_dir;

    if (had_prev && interval_s > 0.0) {
        snap.process_cpu_percent =
            100.0 * static_cast<double>(total_ticks_delta) / (clk * interval_s);
    }
    if (!snap.threads.empty()) {
        double sum_ms = 0.0;
        double max_ms = 0.0;
        for (const auto& t : snap.threads) {
            double ms = static_cast<double>(t.run_delay_delta_ns) / 1e6;
            sum_ms += ms;
            if (ms > max_ms) max_ms = ms;
        }
        snap.avg_run_delay_ms = sum_ms / static_cast<double>(snap.threads.size());
        snap.max_run_delay_ms = max_ms;
    }

    prev_threads_.clear();
    for (const auto& t : snap.threads) {
        prev_threads_[t.tid] = ThreadPrev{t.last_cpu, t.utime_ticks, t.stime_ticks, t.run_delay_ns};
    }
    prev_time_ = now;
    has_prev_ = true;

    // Optional perf counters (per process).
    if (!perf_probed_) open_perf();
    snap.perf.available = perf_available_;
    if (!perf_available_) {
        snap.perf.unavailable_reason = perf_reason_;
    } else {
        uint64_t values[4] = {0, 0, 0, 0};
        bool ok = true;
        for (int i = 0; i < 4; ++i) {
            ssize_t n = ::read(perf_fds_[i], &values[i], sizeof(values[i]));
            if (n != static_cast<ssize_t>(sizeof(values[i]))) {
                ok = false;
                break;
            }
        }
        if (!ok) {
            snap.perf.available = false;
            snap.perf.unavailable_reason = "perf counter read failed";
        } else {
            uint64_t deltas[4] = {0, 0, 0, 0};
            if (had_prev) {
                for (int i = 0; i < 4; ++i) {
                    deltas[i] = values[i] >= prev_perf_values_[i]
                                    ? values[i] - prev_perf_values_[i]
                                    : 0;
                }
            }
            snap.perf.task_clock_ns = values[0];
            snap.perf.context_switches = values[1];
            snap.perf.cpu_migrations = values[2];
            snap.perf.page_faults = values[3];
            snap.perf.task_clock_delta_ns = deltas[0];
            snap.perf.context_switches_delta = deltas[1];
            snap.perf.cpu_migrations_delta = deltas[2];
            snap.perf.page_faults_delta = deltas[3];
            for (int i = 0; i < 4; ++i) prev_perf_values_[i] = values[i];
        }
    }

    return snap;
}

} // namespace velocity
