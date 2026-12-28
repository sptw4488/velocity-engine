#include "velocity/gpu.h"
#include "velocity/platform.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace velocity {
namespace {

namespace fs = std::filesystem;

std::string vendor_name_for(const std::string& vendor) {
    if (vendor == "0x8086") return "Intel";
    if (vendor == "0x1002") return "AMD";
    if (vendor == "0x10de") return "NVIDIA";
    if (vendor == "0x1af4") return "Virtio";
    return "Unknown";
}

std::string backend_for_driver(const std::string& driver) {
    if (driver == "i915") return "intel-i915";
    if (driver == "xe") return "intel-xe";
    if (driver == "amdgpu") return "amdgpu";
    if (driver == "nouveau") return "nouveau";
    if (driver == "nvidia") return "nvidia";
    if (driver.empty()) return "none";
    return driver;
}

std::string read_sys(const std::string& path) {
    auto line = read_first_line(path);
    return line ? trim_copy(*line) : std::string();
}

bool path_exists(const std::string& path) {
    return fs::exists(path);
}

std::string find_render_node(const std::string& card_device_real) {
    DIR* dir = ::opendir("/sys/class/drm");
    if (!dir) return {};
    std::string found;
    while (dirent* ent = ::readdir(dir)) {
        std::string name = ent->d_name;
        if (name.rfind("renderD", 0) != 0) continue;
        std::string link = "/sys/class/drm/" + name + "/device";
        std::error_code ec;
        auto real = fs::weakly_canonical(link, ec);
        if (!ec && real.string() == card_device_real) {
            found = "/dev/dri/" + name;
            break;
        }
    }
    ::closedir(dir);
    return found;
}

void inspect_metrics(GpuDevice& dev, const std::string& dev_sys) {
    auto has = [&](const std::string& rel, const char* metric) {
        if (path_exists(dev_sys + "/" + rel)) dev.metrics_available.push_back(metric);
        else dev.metrics_missing.push_back(metric);
    };

    if (dev.driver == "i915" || dev.driver == "xe") {
        has("gt/gt0/rps_cur_freq_mhz", "frequency_mhz");
        has("gt/gt0/rc6_residency_ms", "rc6_residency");
        has("hwmon", "hwmon_sensors");
        dev.limitation = "Intel iGPU telemetry is limited to sysfs; engine busyness and "
                         "power require privileged/perf interfaces and are not read.";
    } else if (dev.driver == "amdgpu") {
        has("gpu_busy_percent", "utilization_percent");
        has("mem_info_vram_total", "vram_total_bytes");
        has("mem_info_vram_used", "vram_used_bytes");
        has("hwmon", "hwmon_sensors");
        dev.limitation = "AMD sysfs provides utilization/VRAM; per-engine activity may vary by GPU.";
    } else if (dev.driver == "nvidia" || dev.driver == "nouveau") {
        if (dev.driver == "nvidia") {
            if (path_exists("/proc/driver/nvidia/gpus")) {
                dev.metrics_available.push_back("proc_driver_present");
            }
            dev.limitation = "NVIDIA proprietary telemetry requires NVML; sysfs does not expose "
                             "utilization/frequency/power on this path.";
        } else {
            dev.limitation = "nouveau exposes minimal telemetry; GPU metrics unavailable.";
        }
        dev.metrics_missing.push_back("utilization_percent");
        dev.metrics_missing.push_back("power_watts");
        dev.metrics_missing.push_back("temperature_celsius");
    } else {
        dev.limitation = "No supported telemetry backend for this driver.";
    }
    dev.telemetry_available = !dev.metrics_available.empty();
}

bool loadable(const char* soname) {
    void* h = ::dlopen(soname, RTLD_NOW | RTLD_LOCAL);
    if (!h) return false;
    ::dlclose(h);
    return true;
}

} // namespace

GpuInfo detect_gpus() {
    GpuInfo info;
    info.libdrm_present = loadable("libdrm.so.2");
    info.nvml_present = loadable("libnvidia-ml.so.1");
    info.vulkan_loader_present = loadable("libvulkan.so.1");

    const std::string icd_dir = "/usr/share/vulkan/icd.d";
    std::error_code ec;
    if (fs::is_directory(icd_dir, ec)) {
        for (const auto& entry : fs::directory_iterator(icd_dir, ec)) {
            if (entry.path().extension() == ".json") {
                info.vulkan_icds.push_back(entry.path().filename().string());
            }
        }
        std::sort(info.vulkan_icds.begin(), info.vulkan_icds.end());
    }

    DIR* dir = ::opendir("/sys/class/drm");
    if (!dir) return info;
    std::vector<std::string> cards;
    while (dirent* ent = ::readdir(dir)) {
        std::string name = ent->d_name;
        if (name.rfind("card", 0) != 0) continue;
        // Skip connectors like card1-DP-1.
        bool digits_only = name.size() > 4;
        for (size_t i = 4; i < name.size() && digits_only; ++i) {
            if (name[i] < '0' || name[i] > '9') digits_only = false;
        }
        if (!digits_only) continue;
        cards.push_back(name);
    }
    ::closedir(dir);
    std::sort(cards.begin(), cards.end());

    for (const auto& card : cards) {
        std::string link = "/sys/class/drm/" + card;
        std::string dev_sys = link + "/device";
        if (!fs::exists(dev_sys)) continue;
        GpuDevice dev;
        dev.card = card;
        dev.user_node = "/dev/dri/" + card;
        std::error_code ec2;
        auto real = fs::weakly_canonical(dev_sys, ec2);
        std::string real_str = ec2 ? dev_sys : real.string();
        dev.render_node = find_render_node(real_str);
        dev.pci_address = fs::path(real_str).filename().string();
        dev.pci_vendor = read_sys(dev_sys + "/vendor");
        dev.pci_device = read_sys(dev_sys + "/device");
        dev.vendor_name = vendor_name_for(dev.pci_vendor);
        std::error_code ec3;
        auto driver_link = fs::read_symlink(dev_sys + "/driver", ec3);
        if (!ec3) {
            dev.driver = driver_link.filename().string();
        } else {
            // readlink may still work even if fs::read_symlink has issues
            auto resolved = fs::weakly_canonical(dev_sys + "/driver", ec3);
            if (!ec3) dev.driver = resolved.filename().string();
        }
        dev.backend = backend_for_driver(dev.driver);
        inspect_metrics(dev, dev_sys);
        info.devices.push_back(std::move(dev));
    }
    return info;
}

} // namespace velocity

namespace velocity {
namespace {

std::optional<double> read_double_file(const std::string& path) {
    auto line = read_first_line(path);
    if (!line) return std::nullopt;
    double v = 0.0;
    if (!parse_double(trim_copy(*line), v)) return std::nullopt;
    return v;
}

std::optional<double> first_hwmon_value(const std::string& dev_sys, const char* pattern,
                                        double scale) {
    // Scan one level of hwmon subdirectories for a matching attribute file.
    namespace fs = std::filesystem;
    std::string hwmon_dir = dev_sys + "/hwmon";
    std::error_code ec;
    if (!fs::is_directory(hwmon_dir, ec)) return std::nullopt;
    for (const auto& entry : fs::directory_iterator(hwmon_dir, ec)) {
        if (!entry.is_directory(ec)) continue;
        std::string candidate = entry.path().string() + "/" + pattern;
        if (auto v = read_double_file(candidate)) return *v / scale;
    }
    return std::nullopt;
}

} // namespace

bool probe_sysfs_telemetry(const std::string& device_path, const std::string& driver,
                           GpuTelemetry& out) {
    out.source = "sysfs";
    bool any = false;
    auto set = [&](std::optional<double>& field, std::optional<double> value) {
        if (value) { field = value; any = true; }
    };

    if (driver == "amdgpu") {
        set(out.utilization_percent, read_double_file(device_path + "/gpu_busy_percent"));
        set(out.vram_total_bytes, read_double_file(device_path + "/mem_info_vram_total"));
        set(out.vram_used_bytes, read_double_file(device_path + "/mem_info_vram_used"));
        set(out.temperature_c, first_hwmon_value(device_path, "temp1_input", 1000.0));
        set(out.power_watts, first_hwmon_value(device_path, "power1_average", 1000000.0));
        if (!out.power_watts) {
            set(out.power_watts, first_hwmon_value(device_path, "power1_input", 1000000.0));
        }
        if (auto sclk = read_file(device_path + "/pp_dpm_sclk")) {
            std::istringstream in(*sclk);
            std::string line;
            while (std::getline(in, line)) {
                if (line.find('*') == std::string::npos) continue;
                size_t colon = line.find(':');
                if (colon == std::string::npos) continue;
                auto parts = split_ws(line.substr(colon + 1));
                if (!parts.empty() && parts[0].back() == 'z') parts[0].pop_back();
                double mhz = 0.0;
                if (parse_double(parts.empty() ? std::string() : parts[0], mhz)) {
                    out.frequency_mhz = mhz;
                    any = true;
                }
                break;
            }
        }
    } else if (driver == "i915" || driver == "xe") {
        // Intel exposes frequency under different paths across kernel versions.
        const char* freq_paths[] = {
            "/gt/gt0/rps_cur_freq_mhz",
            "/tile0/gt0/rps_cur_freq_mhz",
            "/gt_cur_freq_mhz",
            "/gt/gt0/rps_act_freq_mhz",
        };
        for (const char* rel : freq_paths) {
            if (auto v = read_double_file(device_path + rel)) {
                out.frequency_mhz = *v;
                any = true;
                break;
            }
        }
        set(out.temperature_c, first_hwmon_value(device_path, "temp1_input", 1000.0));
        set(out.power_watts, first_hwmon_value(device_path, "power1_average", 1000000.0));
    } else {
        out.unavailable_reason = "No sysfs telemetry backend for driver '" + driver + "'";
        return false;
    }

    if (!any) {
        out.unavailable_reason =
            "Driver '" + driver + "' exposes no readable telemetry attributes on this system";
    }
    return any;
}

namespace {

struct NvmlState {
    void* handle = nullptr;
    bool attempted = false;
    bool available = false;
    int (*init)() = nullptr;
    int (*shutdown)() = nullptr;
    int (*device_count)(unsigned int*) = nullptr;
    int (*get_handle)(unsigned int, void**) = nullptr;
    int (*get_util)(void*, void*) = nullptr;
    int (*get_temp)(void*, int, unsigned int*) = nullptr;
    int (*get_power)(void*, unsigned int*) = nullptr;
    int (*get_clock)(void*, int, unsigned int*) = nullptr;
    int (*get_mem)(void*, void*) = nullptr;
};

template <typename Fn>
void load_sym(void* handle, const char* name, Fn& out) {
    void* sym = ::dlsym(handle, name);
    if (sym) std::memcpy(&out, &sym, sizeof(out));
}

NvmlState& nvml() {
    static NvmlState s;
    return s;
}

void ensure_nvml() {
    NvmlState& s = nvml();
    if (s.attempted) return;
    s.attempted = true;
    s.handle = ::dlopen("libnvidia-ml.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!s.handle) return;
    load_sym(s.handle, "nvmlInit_v2", s.init);
    load_sym(s.handle, "nvmlShutdown", s.shutdown);
    load_sym(s.handle, "nvmlDeviceGetCount_v2", s.device_count);
    load_sym(s.handle, "nvmlDeviceGetHandleByIndex_v2", s.get_handle);
    load_sym(s.handle, "nvmlDeviceGetUtilizationRates", s.get_util);
    load_sym(s.handle, "nvmlDeviceGetTemperature", s.get_temp);
    load_sym(s.handle, "nvmlDeviceGetPowerUsage", s.get_power);
    load_sym(s.handle, "nvmlDeviceGetClockInfo", s.get_clock);
    load_sym(s.handle, "nvmlDeviceGetMemoryInfo", s.get_mem);
    if (!s.init || !s.device_count || !s.get_handle) return;
    if (s.init() != 0) return;
    s.available = true;
    std::atexit([]() {
        NvmlState& st = nvml();
        if (st.available && st.shutdown) st.shutdown();
    });
}

void query_nvml(unsigned int index, GpuTelemetry& out) {
    NvmlState& s = nvml();
    if (!s.available) return;
    void* dev = nullptr;
    if (s.get_handle(index, &dev) != 0 || dev == nullptr) return;
    out.source = "nvml";
    if (s.get_util) {
        struct { unsigned int gpu; unsigned int memory; } util {0, 0};
        if (s.get_util(dev, &util) == 0) out.utilization_percent = static_cast<double>(util.gpu);
    }
    if (s.get_temp) {
        unsigned int t = 0;
        if (s.get_temp(dev, 0, &t) == 0) out.temperature_c = static_cast<double>(t);
    }
    if (s.get_power) {
        unsigned int mw = 0;
        if (s.get_power(dev, &mw) == 0) out.power_watts = static_cast<double>(mw) / 1000.0;
    }
    if (s.get_clock) {
        unsigned int mhz = 0;
        if (s.get_clock(dev, 0, &mhz) == 0) out.frequency_mhz = static_cast<double>(mhz);
    }
    if (s.get_mem) {
        struct { unsigned long long total; unsigned long long free; unsigned long long used; } mem {0, 0, 0};
        if (s.get_mem(dev, &mem) == 0) {
            out.vram_total_bytes = static_cast<double>(mem.total);
            out.vram_used_bytes = static_cast<double>(mem.used);
        }
    }
}

} // namespace

std::vector<GpuTelemetry> collect_gpu_telemetry(const GpuInfo& info) {
    std::vector<GpuTelemetry> out;
    unsigned int nvml_index = 0;
    ensure_nvml();
    for (const auto& dev : info.devices) {
        GpuTelemetry t;
        t.device = dev;
        if (dev.driver == "nvidia" || dev.driver == "nouveau") {
            if (dev.driver == "nvidia" && nvml().available) {
                query_nvml(nvml_index++, t);
                if (!t.unavailable_reason.empty()) t.unavailable_reason.clear();
            } else if (dev.driver == "nvidia") {
                t.unavailable_reason = "NVML library not available; NVIDIA telemetry unavailable";
            } else {
                t.unavailable_reason = "nouveau telemetry unavailable through supported interfaces";
            }
        } else {
            std::string dev_sys = "/sys/class/drm/" + dev.card + "/device";
            if (!probe_sysfs_telemetry(dev_sys, dev.driver, t)) {
                if (t.unavailable_reason.empty()) {
                    t.unavailable_reason = "telemetry attributes not present";
                }
            }
        }
        out.push_back(std::move(t));
    }
    return out;
}

} // namespace velocity
