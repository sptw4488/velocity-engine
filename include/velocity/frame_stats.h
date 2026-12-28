#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace velocity {

struct FrameStats {
    size_t sample_count = 0;
    double mean_ms = 0.0;
    double min_ms = 0.0;
    double max_ms = 0.0;
    double p50_ms = 0.0;
    double p90_ms = 0.0;
    double p95_ms = 0.0;
    double p99_ms = 0.0;
    double p999_ms = 0.0;
    double low1_fps = 0.0;   // average FPS over slowest 1% frames
    double low01_fps = 0.0;  // average FPS over slowest 0.1% frames
    double stddev_ms = 0.0;
};

FrameStats compute_frame_stats(const std::vector<double>& frame_times_ms);
double percentile_sorted(const std::vector<double>& sorted, double p);
std::string frame_stats_to_text(const FrameStats& s);

} // namespace velocity
