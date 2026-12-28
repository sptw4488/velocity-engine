#pragma once

#include "velocity/frame_stats.h"

#include <string>
#include <vector>

namespace velocity {

struct FrameTrace {
    std::string format;
    std::vector<double> frame_ms;     // frame / swap / present interval timestamps
    std::vector<double> submit_ms;    // CPU submission durations
    std::vector<double> gpu_ms;       // GPU execution durations (only if provided)
    std::vector<double> present_ms;   // presentation call durations
    std::vector<double> wait_ms;      // CPU-side synchronization waits
    size_t invalid_lines = 0;
};

struct FrameAnalysis {
    FrameStats frame;
    FrameStats submit;
    FrameStats gpu;
    FrameStats present;
    FrameStats wait;
    double wait_total_ms = 0.0;
    bool has_gpu = false;
    size_t invalid_lines = 0;
};

FrameTrace parse_frame_trace_text(const std::string& text);
bool load_frame_trace_file(const std::string& path, FrameTrace& out, std::string& error);
FrameAnalysis analyze_frame_trace(const FrameTrace& trace);
std::string frame_analysis_to_text(const FrameAnalysis& analysis);

} // namespace velocity
