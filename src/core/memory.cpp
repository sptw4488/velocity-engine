#include "velocity/memory.h"
#include "velocity/platform.h"

#include <cctype>
#include <fstream>
#include <sstream>
#include <unistd.h>
#include <vector>

namespace velocity {
namespace {

uint64_t parse_kb(const std::string& line) {
    // Format: "Key:   12345 kB"
    size_t colon = line.find(':');
    if (colon == std::string::npos) return 0;
    auto parts = split_ws(std::string_view(line).substr(colon + 1));
    if (parts.empty()) return 0;
    uint64_t v = 0;
    parse_u64(parts[0], v);
    return v;
}

} // namespace

MemorySnapshot collect_memory() {
    MemorySnapshot m;

    if (auto text = read_file("/proc/meminfo")) {
        std::istringstream in(*text);
        std::string line;
        while (std::getline(in, line)) {
            uint64_t v = parse_kb(line);
            if (line.rfind("MemTotal:", 0) == 0) m.mem_total_kb = v;
            else if (line.rfind("MemAvailable:", 0) == 0) m.mem_available_kb = v;
            else if (line.rfind("MemFree:", 0) == 0) m.mem_free_kb = v;
            else if (line.rfind("SwapTotal:", 0) == 0) m.swap_total_kb = v;
            else if (line.rfind("SwapFree:", 0) == 0) m.swap_free_kb = v;
            else if (line.rfind("Cached:", 0) == 0) m.cached_kb = v;
            else if (line.rfind("Dirty:", 0) == 0) m.dirty_kb = v;
            else if (line.rfind("Writeback:", 0) == 0) m.writeback_kb = v;
            else if (line.rfind("AnonPages:", 0) == 0) m.anon_kb = v;
        }
    }

    if (auto status = read_file("/proc/self/status")) {
        std::istringstream in(*status);
        std::string line;
        while (std::getline(in, line)) {
            if (line.rfind("VmRSS:", 0) == 0) m.self_rss_kb = parse_kb(line);
            else if (line.rfind("VmSize:", 0) == 0) m.self_vmsize_kb = parse_kb(line);
        }
    }
    if (auto stat = read_file("/proc/self/stat")) {
        // Fields after the comm field (which may contain spaces/parens).
        size_t rp = stat->rfind(')');
        if (rp != std::string::npos) {
            auto parts = split_ws(std::string_view(*stat).substr(rp + 1));
            // After comm: state is field 3; minflt field 10, majflt field 12.
            // Index in parts: minflt = 7, majflt = 9.
            if (parts.size() > 9) {
                parse_u64(parts[7], m.self_minor_faults);
                parse_u64(parts[9], m.self_major_faults);
            }
        }
    }

    if (auto text = read_file("/proc/pressure/memory")) {
        std::istringstream in(*text);
        std::string line;
        while (std::getline(in, line)) {
            auto parts = split_ws(line);
            if (parts.empty()) continue;
            bool some = parts[0] == "some";
            bool full = parts[0] == "full";
            for (size_t i = 1; i < parts.size(); ++i) {
                size_t eq = parts[i].find('=');
                if (eq == std::string::npos) continue;
                std::string key = parts[i].substr(0, eq);
                std::string val = parts[i].substr(eq + 1);
                double d = 0.0;
                uint64_t u = 0;
                if (key == "avg10") {
                    parse_double(val, d);
                    if (some) m.pressure_some_avg10 = d;
                    else if (full) m.pressure_full_avg10 = d;
                } else if (key == "total" && some) {
                    if (parse_u64(val, u)) m.pressure_some_total_us = u;
                }
            }
        }
        m.pressure_available = true;
    }

    if (auto line = read_first_line("/sys/kernel/mm/transparent_hugepage/enabled")) {
        m.thp_available = true;
        m.thp_mode = trim_copy(*line);
    }

    if (auto nodes = read_file("/sys/devices/system/node/online")) {
        m.numa_available = true;
        std::string s = trim_copy(*nodes);
        size_t i = 0;
        unsigned count = 0;
        while (i < s.size()) {
            size_t comma = s.find(',', i);
            std::string token = s.substr(i, comma == std::string::npos ? std::string::npos : comma - i);
            token = trim_copy(token);
            size_t dash = token.find('-');
            if (dash == std::string::npos) {
                uint64_t v = 0;
                if (parse_u64(token, v)) ++count;
            } else {
                uint64_t a = 0, b = 0;
                if (parse_u64(token.substr(0, dash), a) &&
                    parse_u64(token.substr(dash + 1), b) && b >= a) {
                    count += static_cast<unsigned>(b - a + 1);
                }
            }
            if (comma == std::string::npos) break;
            i = comma + 1;
        }
        m.numa_nodes = count;
    }
    return m;
}

} // namespace velocity

namespace velocity {
namespace {

uint64_t smaps_kb(const std::string& line) {
    size_t colon = line.find(':');
    if (colon == std::string::npos) return 0;
    auto parts = split_ws(std::string_view(line).substr(colon + 1));
    if (parts.empty()) return 0;
    uint64_t v = 0;
    return parse_u64(parts[0], v) ? v : 0;
}

} // namespace

bool parse_smaps_rollup(const std::string& text, ProcessMemory& out) {
    std::istringstream in(text);
    std::string line;
    bool any = false;
    while (std::getline(in, line)) {
        uint64_t v = 0;
        if (line.rfind("Rss:", 0) == 0) { v = smaps_kb(line); out.rss_kb = v; any = true; }
        else if (line.rfind("Pss:", 0) == 0) { out.pss_kb = smaps_kb(line); any = true; }
        else if (line.rfind("Shared_Clean:", 0) == 0) { out.shared_clean_kb = smaps_kb(line); any = true; }
        else if (line.rfind("Shared_Dirty:", 0) == 0) { out.shared_dirty_kb = smaps_kb(line); any = true; }
        else if (line.rfind("Private_Clean:", 0) == 0) { out.private_clean_kb = smaps_kb(line); any = true; }
        else if (line.rfind("Private_Dirty:", 0) == 0) { out.private_dirty_kb = smaps_kb(line); any = true; }
        else if (line.rfind("Swap:", 0) == 0) { out.swap_kb = smaps_kb(line); any = true; }
        else if (line.rfind("Anonymous:", 0) == 0) { out.anonymous_kb = smaps_kb(line); any = true; }
        else if (line.rfind("AnonHugePages:", 0) == 0) { out.anon_huge_kb = smaps_kb(line); any = true; }
        else if (line.rfind("PageTables:", 0) == 0) { out.page_tables_kb = smaps_kb(line); any = true; }
    }
    return any;
}

void analyze_maps_text(const std::string& text, ProcessMemory& out) {
    std::istringstream in(text);
    std::string line;
    out.mapping_count = out.file_mappings = out.anon_mappings = out.exec_mappings = 0;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        auto parts = split_ws(line);
        if (parts.size() < 5) continue;
        ++out.mapping_count;
        const std::string& perms = parts[1];
        if (perms.find('x') != std::string::npos) ++out.exec_mappings;
        std::string path;
        if (parts.size() > 5) {
            for (size_t i = 5; i < parts.size(); ++i) {
                if (i > 5) path += ' ';
                path += parts[i];
            }
        }
        bool anon = path.empty() || path[0] == '[';
        if (anon) ++out.anon_mappings;
        else ++out.file_mappings;
    }
    out.maps_available = out.mapping_count > 0;
}

ProcessMemory collect_process_memory(int pid) {
    ProcessMemory pm;
    if (pid <= 0) pid = static_cast<int>(::getpid());
    pm.pid = pid;
    std::string base = "/proc/" + std::to_string(pid);

    auto rollup = read_file(base + "/smaps_rollup");
    if (rollup) {
        pm.smaps_available = parse_smaps_rollup(*rollup, pm);
        if (!pm.smaps_available) pm.smaps_note = "smaps_rollup present but unparseable";
    } else {
        pm.smaps_note = "smaps_rollup unavailable (kernel or permission restriction)";
    }

    auto maps = read_file(base + "/maps");
    if (maps) {
        analyze_maps_text(*maps, pm);
    } else if (pm.smaps_available) {
        pm.maps_available = false;
    }

    // Fall back to VmRSS if smaps_rollup is unavailable.
    if (!pm.smaps_available) {
        if (auto status = read_file(base + "/status")) {
            std::istringstream in(*status);
            std::string line;
            while (std::getline(in, line)) {
                if (line.rfind("VmRSS:", 0) == 0) pm.rss_kb = smaps_kb(line);
            }
        }
    }
    pm.accessible = pm.smaps_available || pm.maps_available || pm.rss_kb != 0;
    if (!pm.accessible) {
        auto test = read_file(base + "/status");
        if (!test) pm.error = "cannot read " + base + "/status: permission or missing process";
        else pm.error = "no readable memory information";
    }
    return pm;
}

} // namespace velocity
