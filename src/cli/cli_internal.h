#pragma once

#include "velocity/cli.h"
#include "velocity/config.h"

#include <string>
#include <vector>

namespace velocity::cli {

struct Options {
    std::string config_path;
    bool config_explicit = false;
    bool json = false;
    bool allocators = false;
    bool compare_optimizations = false;
    bool perf_threads = false;
    bool modes_benchmark = false;
    int interval_ms = 0;
    int count = 0;
    int iterations = 100;
    int pid = 0;
    bool memory_velocity_set = false;
    bool memory_velocity = false;
    int eval_operations = 0;
    int eval_frag_blocks = 0;
    int eval_runs = 0;
    std::string eval_threads;
    int eval_timeout = 0;
    std::string eval_allocators;
    bool help = false;
    bool version = false;
    std::vector<std::string> positional;
};

bool parse_args(int argc, char** argv, Options& out, std::string& error);
bool load_config(const Options& opts, Config& cfg, std::string& source, std::string& error);
int command_doctor(const Options& opts, const Config& cfg, const std::string& cfg_source);
int command_inspect(const Options& opts, const Config& cfg);
int command_status(const Options& opts, const Config& cfg);
int command_report(const Options& opts, const Config& cfg);
int command_benchmark(const Options& opts, const Config& cfg);
int command_cpu(const Options& opts, const Config& cfg);
int command_memory(const Options& opts, const Config& cfg);
int command_memory_eval(const Options& opts, const Config& cfg,
                        const std::string& cfg_source);
int command_gpu(const Options& opts, const Config& cfg);
int command_frames(const Options& opts, const Config& cfg);
int command_config(const Options& opts);
int command_profile(const Options& opts);
void print_help();

} // namespace velocity::cli
