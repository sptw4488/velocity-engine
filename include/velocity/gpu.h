#pragma once

#include <optional>
#include <string>
#include <vector>

namespace velocity {

struct GpuDevice {
    std::string card;
    std::string user_node;
    std::string render_node;
    std::string pci_address;
    std::string pci_vendor;
    std::string pci_device;
    std::string vendor_name;
    std::string driver;
    std::string backend;
    bool telemetry_available = false;
    std::vector<std::string> metrics_available;
    std::vector<std::string> metrics_missing;
    std::string limitation;
};

struct GpuInfo {
    std::vector<GpuDevice> devices;
    bool libdrm_present = false;
    bool nvml_present = false;
    bool vulkan_loader_present = false;
    std::vector<std::string> vulkan_icds;
};

struct GpuTelemetry {
    GpuDevice device;
    std::optional<double> utilization_percent;
    std::optional<double> frequency_mhz;
    std::optional<double> vram_used_bytes;
    std::optional<double> vram_total_bytes;
    std::optional<double> power_watts;
    std::optional<double> temperature_c;
    std::string source;
    std::string unavailable_reason;
};

GpuInfo detect_gpus();
std::vector<GpuTelemetry> collect_gpu_telemetry(const GpuInfo& info);
// Reads sysfs telemetry from a base device directory (exposed for fixture tests).
bool probe_sysfs_telemetry(const std::string& device_path, const std::string& driver,
                           GpuTelemetry& out);

} // namespace velocity
