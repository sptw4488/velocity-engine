#pragma once

#include "velocity/status.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace velocity {

enum class OutputFormat { Text, Json };
enum class ProfileId { Diagnostics, Balanced, LowLatency, Gaming, Custom };

const char* profile_name(ProfileId id);
std::optional<ProfileId> parse_profile(std::string_view text);

struct Config {
    // general
    ProfileId profile = ProfileId::Diagnostics;
    std::string log_level = "info";
    OutputFormat output_format = OutputFormat::Text;
    bool telemetry_enabled = false;
    int telemetry_interval_ms = 1000;
    int telemetry_buffer_frames = 2048;

    // instrumentation
    bool vulkan_layer = false;
    bool opengl_preload = false;
    bool capture_frametimes = false;

    // diagnostics
    bool cpu_diagnostics = true;
    bool memory_diagnostics = true;
    bool gpu_diagnostics = true;
    bool pressure_diagnostics = true;
    bool perf_counters = false;

    // optimization (all default off; user-local userspace only)
    bool optimization_enabled = false;
    bool opt_low_overhead_collector = false;
    bool opt_cache_static_queries = false;

    // memory evaluation (explicit opt-in; never replaces the process allocator)
    bool velocity_memory_evaluation = false;

    std::vector<std::string> validation_errors;

    bool valid() const { return validation_errors.empty(); }
};

Config default_config();
Status validate_config(Config& cfg);
Status parse_config_text(std::string_view text, Config& cfg);
Status load_config_file(const std::string& path, Config& cfg);
std::string config_to_text(const Config& cfg);

// User-level paths (XDG-aware)
std::string config_dir();
std::string state_dir();
std::string data_dir();
std::string default_config_path();

} // namespace velocity
