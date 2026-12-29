#include "velocity/config.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <sys/stat.h>

namespace velocity {
namespace {

std::string trim(std::string_view sv) {
    size_t b = 0;
    while (b < sv.size() && std::isspace(static_cast<unsigned char>(sv[b]))) ++b;
    size_t e = sv.size();
    while (e > b && std::isspace(static_cast<unsigned char>(sv[e - 1]))) --e;
    return std::string(sv.substr(b, e - b));
}

bool parse_bool(const std::string& v, bool& out) {
    if (v == "true" || v == "1" || v == "yes" || v == "on") { out = true; return true; }
    if (v == "false" || v == "0" || v == "no" || v == "off") { out = false; return true; }
    return false;
}

bool parse_int(const std::string& v, int min_v, int max_v, int& out) {
    if (v.empty()) return false;
    char* end = nullptr;
    long parsed = std::strtol(v.c_str(), &end, 10);
    if (end == nullptr || *end != '\0') return false;
    if (parsed < min_v || parsed > max_v) return false;
    out = static_cast<int>(parsed);
    return true;
}

std::string env_or(const char* name, const std::string& fallback) {
    const char* v = std::getenv(name);
    if (v == nullptr || *v == '\0') return fallback;
    return std::string(v);
}

void add_error(Config& cfg, const std::string& msg) {
    cfg.validation_errors.push_back(msg);
}

} // namespace

const char* profile_name(ProfileId id) {
    switch (id) {
        case ProfileId::Diagnostics: return "diagnostics";
        case ProfileId::Balanced: return "balanced";
        case ProfileId::LowLatency: return "low-latency";
        case ProfileId::Gaming: return "gaming";
        case ProfileId::Custom: return "custom";
    }
    return "diagnostics";
}

std::optional<ProfileId> parse_profile(std::string_view text) {
    if (text == "diagnostics") return ProfileId::Diagnostics;
    if (text == "balanced") return ProfileId::Balanced;
    if (text == "low-latency") return ProfileId::LowLatency;
    if (text == "gaming") return ProfileId::Gaming;
    if (text == "custom") return ProfileId::Custom;
    return std::nullopt;
}

Config default_config() {
    Config cfg;
    cfg.profile = ProfileId::Diagnostics;
    cfg.log_level = "info";
    cfg.output_format = OutputFormat::Text;
    cfg.telemetry_enabled = false;
    cfg.telemetry_interval_ms = 1000;
    cfg.telemetry_buffer_frames = 2048;
    cfg.vulkan_layer = false;
    cfg.opengl_preload = false;
    cfg.capture_frametimes = false;
    cfg.cpu_diagnostics = true;
    cfg.memory_diagnostics = true;
    cfg.gpu_diagnostics = true;
    cfg.pressure_diagnostics = true;
    cfg.perf_counters = false;
    cfg.optimization_enabled = false;
    cfg.opt_low_overhead_collector = false;
    cfg.opt_cache_static_queries = false;
    cfg.velocity_memory_evaluation = false;
    return cfg;
}

Status validate_config(Config& cfg) {
    cfg.validation_errors.clear();

    if (!parse_profile(profile_name(cfg.profile))) {
        add_error(cfg, "general.profile: invalid profile");
    }
    {
        // log level validation
        if (cfg.log_level != "error" && cfg.log_level != "warn" &&
            cfg.log_level != "warning" && cfg.log_level != "info" &&
            cfg.log_level != "debug") {
            add_error(cfg, "general.log_level: expected error|warn|info|debug");
        }
    }
    if (cfg.telemetry_interval_ms < 10 || cfg.telemetry_interval_ms > 600000) {
        add_error(cfg, "general.telemetry_interval_ms: expected 10..600000");
    }
    if (cfg.telemetry_buffer_frames < 16 || cfg.telemetry_buffer_frames > 1048576) {
        add_error(cfg, "general.telemetry_buffer_frames: expected 16..1048576");
    }
    if (cfg.optimization_enabled) {
        // Optimization profiles must not silently override diagnostics-only defaults.
        if (cfg.profile == ProfileId::Diagnostics &&
            (cfg.opt_low_overhead_collector || cfg.opt_cache_static_queries)) {
            add_error(cfg, "optimization: diagnostics profile cannot enable optimizations");
        }
    }
    if (!cfg.valid()) {
        std::string joined;
        for (size_t i = 0; i < cfg.validation_errors.size(); ++i) {
            if (i) joined += "; ";
            joined += cfg.validation_errors[i];
        }
        return Status::error(joined);
    }
    return Status::success();
}

Status parse_config_text(std::string_view text, Config& cfg) {
    cfg = default_config();

    std::string section;
    size_t line_no = 0;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) end = text.size();
        std::string raw(text.substr(pos, end - pos));
        pos = end + 1;
        ++line_no;

        if (!raw.empty() && raw.back() == '\r') raw.pop_back();
        std::string line = trim(raw);
        if (line.empty() || line[0] == '#' || line[0] == ';') {
            if (end == text.size()) break;
            continue;
        }
        if (line.front() == '[') {
            if (line.back() != ']') {
                return Status::error("line " + std::to_string(line_no) +
                                     ": malformed section header");
            }
            section = trim(std::string_view(line).substr(1, line.size() - 2));
            if (section != "general" && section != "instrumentation" &&
                section != "diagnostics" && section != "optimization" &&
                section != "memory_evaluation") {
                return Status::error("line " + std::to_string(line_no) +
                                     ": unknown section [" + section + "]");
            }
            if (end == text.size()) break;
            continue;
        }
        size_t eq = line.find('=');
        if (eq == std::string::npos) {
            return Status::error("line " + std::to_string(line_no) + ": expected key = value");
        }
        std::string key = trim(std::string_view(line).substr(0, eq));
        std::string value = trim(std::string_view(line).substr(eq + 1));

        auto require_section = [&](const char* expected) -> Status {
            if (section != expected) {
                return Status::error("line " + std::to_string(line_no) + ": key '" + key +
                                     "' must be in [" + expected + "]");
            }
            return Status::success();
        };

        if (key == "profile") {
            if (auto s = require_section("general"); !s) return s;
            auto p = parse_profile(value);
            if (!p) return Status::error("line " + std::to_string(line_no) +
                                         ": invalid profile '" + value + "'");
            cfg.profile = *p;
        } else if (key == "log_level") {
            if (auto s = require_section("general"); !s) return s;
            cfg.log_level = value;
        } else if (key == "output_format") {
            if (auto s = require_section("general"); !s) return s;
            if (value == "text") cfg.output_format = OutputFormat::Text;
            else if (value == "json") cfg.output_format = OutputFormat::Json;
            else return Status::error("line " + std::to_string(line_no) +
                                      ": invalid output_format '" + value + "'");
        } else if (key == "telemetry_enabled" || key == "vulkan_layer" ||
                   key == "opengl_preload" || key == "capture_frametimes" ||
                   key == "cpu" || key == "memory" || key == "gpu" ||
                   key == "pressure" || key == "perf_counters" ||
                   key == "enabled" || key == "low_overhead_collector" ||
                   key == "cache_static_queries" || key == "velocity_memory") {
            const char* expected = "diagnostics";
            if (key == "telemetry_enabled") expected = "general";
            else if (key == "vulkan_layer" || key == "opengl_preload" ||
                     key == "capture_frametimes") expected = "instrumentation";
            else if (key == "enabled" || key == "low_overhead_collector" ||
                     key == "cache_static_queries") expected = "optimization";
            else if (key == "velocity_memory") expected = "memory_evaluation";
            if (auto s = require_section(expected); !s) return s;
            bool b = false;
            if (!parse_bool(value, b)) {
                return Status::error("line " + std::to_string(line_no) + ": '" + key +
                                     "' expects boolean, got '" + value + "'");
            }
            if (key == "telemetry_enabled") cfg.telemetry_enabled = b;
            else if (key == "vulkan_layer") cfg.vulkan_layer = b;
            else if (key == "opengl_preload") cfg.opengl_preload = b;
            else if (key == "capture_frametimes") cfg.capture_frametimes = b;
            else if (key == "cpu") cfg.cpu_diagnostics = b;
            else if (key == "memory") cfg.memory_diagnostics = b;
            else if (key == "gpu") cfg.gpu_diagnostics = b;
            else if (key == "pressure") cfg.pressure_diagnostics = b;
            else if (key == "perf_counters") cfg.perf_counters = b;
            else if (key == "enabled") cfg.optimization_enabled = b;
            else if (key == "low_overhead_collector") cfg.opt_low_overhead_collector = b;
            else if (key == "cache_static_queries") cfg.opt_cache_static_queries = b;
            else if (key == "velocity_memory") cfg.velocity_memory_evaluation = b;
        } else if (key == "telemetry_interval_ms" || key == "telemetry_buffer_frames") {
            if (auto s = require_section("general"); !s) return s;
            int v = 0;
            int min_v = key == "telemetry_interval_ms" ? 10 : 16;
            int max_v = key == "telemetry_interval_ms" ? 600000 : 1048576;
            if (!parse_int(value, min_v, max_v, v)) {
                return Status::error("line " + std::to_string(line_no) + ": '" + key +
                                     "' out of range or invalid: '" + value + "'");
            }
            if (key == "telemetry_interval_ms") cfg.telemetry_interval_ms = v;
            else cfg.telemetry_buffer_frames = v;
        } else {
            return Status::error("line " + std::to_string(line_no) + ": unknown key '" +
                                 key + "'");
        }

        if (end == text.size()) break;
    }

    return validate_config(cfg);
}

Status load_config_file(const std::string& path, Config& cfg) {
    struct stat st {};
    if (::stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
        return Status::error("cannot open config: " + path);
    }
    if (static_cast<uint64_t>(st.st_size) > 1024ULL * 1024ULL) {
        return Status::error("config exceeds 1 MiB limit: " + path);
    }
    std::ifstream in(path);
    if (!in) {
        return Status::error("cannot open config: " + path);
    }
    std::ostringstream buf;
    buf << in.rdbuf();
    return parse_config_text(buf.str(), cfg);
}

std::string config_to_text(const Config& cfg) {
    std::ostringstream out;
    out << "# Velocity Engine configuration\n"
        << "[general]\n"
        << "profile = " << profile_name(cfg.profile) << "\n"
        << "log_level = " << cfg.log_level << "\n"
        << "output_format = " << (cfg.output_format == OutputFormat::Json ? "json" : "text") << "\n"
        << "telemetry_enabled = " << (cfg.telemetry_enabled ? "true" : "false") << "\n"
        << "telemetry_interval_ms = " << cfg.telemetry_interval_ms << "\n"
        << "telemetry_buffer_frames = " << cfg.telemetry_buffer_frames << "\n"
        << "\n[instrumentation]\n"
        << "vulkan_layer = " << (cfg.vulkan_layer ? "true" : "false") << "\n"
        << "opengl_preload = " << (cfg.opengl_preload ? "true" : "false") << "\n"
        << "capture_frametimes = " << (cfg.capture_frametimes ? "true" : "false") << "\n"
        << "\n[diagnostics]\n"
        << "cpu = " << (cfg.cpu_diagnostics ? "true" : "false") << "\n"
        << "memory = " << (cfg.memory_diagnostics ? "true" : "false") << "\n"
        << "gpu = " << (cfg.gpu_diagnostics ? "true" : "false") << "\n"
        << "pressure = " << (cfg.pressure_diagnostics ? "true" : "false") << "\n"
        << "perf_counters = " << (cfg.perf_counters ? "true" : "false") << "\n"
        << "\n[optimization]\n"
        << "enabled = " << (cfg.optimization_enabled ? "true" : "false") << "\n"
        << "low_overhead_collector = " << (cfg.opt_low_overhead_collector ? "true" : "false") << "\n"
        << "cache_static_queries = " << (cfg.opt_cache_static_queries ? "true" : "false") << "\n"
        << "\n[memory_evaluation]\n"
        << "velocity_memory = " << (cfg.velocity_memory_evaluation ? "true" : "false") << "\n";
    return out.str();
}

std::string config_dir() {
    return env_or("XDG_CONFIG_HOME", env_or("HOME", ".") + "/.config") +
           "/velocity-engine";
}

std::string state_dir() {
    return env_or("XDG_STATE_HOME", env_or("HOME", ".") + "/.local/state") +
           "/velocity-engine";
}

std::string data_dir() {
    return env_or("XDG_DATA_HOME", env_or("HOME", ".") + "/.local/share") +
           "/velocity-engine";
}

std::string default_config_path() {
    return config_dir() + "/velocity.conf";
}

} // namespace velocity
