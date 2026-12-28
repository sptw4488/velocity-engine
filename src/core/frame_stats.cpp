#include "velocity/frame_stats.h"
#include "velocity/platform.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <sstream>

namespace velocity {

double percentile_sorted(const std::vector<double>& sorted, double p) {
    if (sorted.empty()) return 0.0;
    if (p <= 0.0) return sorted.front();
    if (p >= 100.0) return sorted.back();
    double rank = (p / 100.0) * static_cast<double>(sorted.size() - 1);
    size_t lo = static_cast<size_t>(std::floor(rank));
    size_t hi = static_cast<size_t>(std::ceil(rank));
    if (lo == hi) return sorted[lo];
    double frac = rank - static_cast<double>(lo);
    return sorted[lo] * (1.0 - frac) + sorted[hi] * frac;
}

FrameStats compute_frame_stats(const std::vector<double>& frame_times_ms) {
    FrameStats s;
    s.sample_count = frame_times_ms.size();
    if (frame_times_ms.empty()) return s;

    std::vector<double> sorted = frame_times_ms;
    std::sort(sorted.begin(), sorted.end());

    double sum = std::accumulate(sorted.begin(), sorted.end(), 0.0);
    s.mean_ms = sum / static_cast<double>(sorted.size());
    s.min_ms = sorted.front();
    s.max_ms = sorted.back();
    s.p50_ms = percentile_sorted(sorted, 50.0);
    s.p90_ms = percentile_sorted(sorted, 90.0);
    s.p95_ms = percentile_sorted(sorted, 95.0);
    s.p99_ms = percentile_sorted(sorted, 99.0);
    s.p999_ms = percentile_sorted(sorted, 99.9);

    double variance = 0.0;
    for (double v : sorted) {
        double d = v - s.mean_ms;
        variance += d * d;
    }
    s.stddev_ms = std::sqrt(variance / static_cast<double>(sorted.size()));

    auto low_fps = [&](double fraction) -> double {
        if (sorted.empty()) return 0.0;
        size_t count = static_cast<size_t>(std::ceil(static_cast<double>(sorted.size()) * fraction));
        if (count < 1) count = 1;
        if (count > sorted.size()) count = sorted.size();
        double total_ms = 0.0;
        for (size_t i = sorted.size() - count; i < sorted.size(); ++i) total_ms += sorted[i];
        if (total_ms <= 0.0) return 0.0;
        double avg_ms = total_ms / static_cast<double>(count);
        return 1000.0 / avg_ms;
    };
    s.low1_fps = low_fps(0.01);
    s.low01_fps = low_fps(0.001);
    return s;
}

std::string frame_stats_to_text(const FrameStats& s) {
    std::ostringstream out;
    out << "samples: " << s.sample_count << "\n"
        << "mean_ms: " << format_double(s.mean_ms, 3) << "\n"
        << "min_ms: " << format_double(s.min_ms, 3) << "\n"
        << "max_ms: " << format_double(s.max_ms, 3) << "\n"
        << "p50_ms: " << format_double(s.p50_ms, 3) << "\n"
        << "p90_ms: " << format_double(s.p90_ms, 3) << "\n"
        << "p95_ms: " << format_double(s.p95_ms, 3) << "\n"
        << "p99_ms: " << format_double(s.p99_ms, 3) << "\n"
        << "p99.9_ms: " << format_double(s.p999_ms, 3) << "\n"
        << "1%_low_fps: " << format_double(s.low1_fps, 2) << "\n"
        << "0.1%_low_fps: " << format_double(s.low01_fps, 2) << "\n"
        << "stddev_ms: " << format_double(s.stddev_ms, 3) << "\n";
    return out.str();
}

} // namespace velocity
