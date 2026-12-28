#include "velocity/profiles.h"

#include <sstream>

namespace velocity {

std::vector<ProfileInfo> list_profiles() {
    std::vector<ProfileInfo> out;

    ProfileInfo diagnostics;
    diagnostics.id = ProfileId::Diagnostics;
    diagnostics.name = "diagnostics";
    diagnostics.summary = "Read-only diagnostics. No system changes, no telemetry unless enabled.";
    diagnostics.default_profile = "diagnostics";
    diagnostics.settings = {
        {"telemetry_enabled", "false", "Telemetry collection is off unless explicitly enabled."},
        {"vulkan_layer", "false", "Vulkan layer is not injected."},
        {"opengl_preload", "false", "OpenGL preload instrumentation is not injected."},
        {"capture_frametimes", "false", "Frame-time capture is not active."},
        {"optimization_enabled", "false", "Optimization engine disabled."},
    };
    diagnostics.limitations = {
        "Prefers stable diagnostics over overhead reduction; diagnostics only.",
    };
    out.push_back(std::move(diagnostics));

    ProfileInfo balanced;
    balanced.id = ProfileId::Balanced;
    balanced.name = "balanced";
    balanced.summary = "Diagnostics with lower sampling overhead; opt-in userspace only.";
    balanced.settings = {
        {"telemetry_interval_ms", "1000", "1 Hz sampling."},
        {"low_overhead_collector", "true", "Skip optional per-sample cpufreq/pressure queries."},
        {"cache_static_queries", "true", "Cache static topology/frequency-limit queries."},
    };
    balanced.limitations = {
        "Requires explicit configuration; does not alter system or application behavior.",
    };
    out.push_back(std::move(balanced));

    ProfileInfo low_latency;
    low_latency.id = ProfileId::LowLatency;
    low_latency.name = "low-latency";
    low_latency.summary = "Low-overhead diagnostics focused on scheduling delays; no forced sync.";
    low_latency.settings = {
        {"telemetry_interval_ms", "250", "Higher sampling rate for latency diagnosis."},
        {"low_overhead_collector", "true", "Skip optional per-sample cpufreq/pressure queries."},
        {"capture_frametimes", "false", "Capturing requires explicit instrumentation opt-in."},
    };
    low_latency.limitations = {
        "Never forces V-Sync or an FPS limiter; no input-to-photon claims without hardware measurement.",
    };
    out.push_back(std::move(low_latency));

    ProfileInfo gaming;
    gaming.id = ProfileId::Gaming;
    gaming.name = "gaming";
    gaming.summary = "Opt-in gaming diagnostics profile; optimizations require explicit enablement.";
    gaming.default_profile = "diagnostics";
    gaming.settings = {
        {"optimization_enabled", "false", "Individual optimizations must be enabled separately."},
        {"low_overhead_collector", "true", "Skip optional per-sample cpufreq/pressure queries."},
        {"cache_static_queries", "true", "Cache static topology/frequency-limit queries."},
    };
    gaming.limitations = {
        "Does not modify clocks, governors, affinity, or scheduler settings.",
    };
    out.push_back(std::move(gaming));

    ProfileInfo custom;
    custom.id = ProfileId::Custom;
    custom.name = "custom";
    custom.summary = "Reserved for user-defined per-application settings.";
    custom.settings = {
        {"note", "manual", "Custom settings are loaded from user configuration by subsystem."},
    };
    custom.limitations = {
        "Per-application profiles are supported by configuration layout; full matching is a later phase.",
    };
    out.push_back(std::move(custom));

    return out;
}

const ProfileInfo* find_profile(ProfileId id) {
    static const std::vector<ProfileInfo> profiles = list_profiles();
    for (const auto& p : profiles) {
        if (p.id == id) return &p;
    }
    return nullptr;
}

std::string profile_info_to_text(const ProfileInfo& info) {
    std::ostringstream out;
    out << "profile: " << info.name << "\n"
        << "summary: " << info.summary << "\n";
    if (!info.default_profile.empty()) {
        out << "default: " << info.default_profile << "\n";
    }
    out << "settings:\n";
    for (const auto& s : info.settings) {
        out << "  " << s.key << " = " << s.value << "  (" << s.explanation << ")\n";
    }
    out << "limitations:\n";
    for (const auto& l : info.limitations) {
        out << "  - " << l << "\n";
    }
    return out.str();
}

} // namespace velocity
