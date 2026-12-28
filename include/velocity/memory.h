#pragma once

#include <cstdint>
#include <string>

namespace velocity {

struct MemorySnapshot {
    uint64_t mem_total_kb = 0;
    uint64_t mem_available_kb = 0;
    uint64_t mem_free_kb = 0;
    uint64_t swap_total_kb = 0;
    uint64_t swap_free_kb = 0;
    uint64_t cached_kb = 0;
    uint64_t dirty_kb = 0;
    uint64_t writeback_kb = 0;
    uint64_t anon_kb = 0;

    uint64_t self_rss_kb = 0;
    uint64_t self_vmsize_kb = 0;
    uint64_t self_minor_faults = 0;
    uint64_t self_major_faults = 0;

    bool pressure_available = false;
    double pressure_some_avg10 = 0.0;
    double pressure_full_avg10 = 0.0;
    uint64_t pressure_some_total_us = 0;

    bool thp_available = false;
    std::string thp_mode;
    bool numa_available = false;
    unsigned numa_nodes = 0;
};

struct ProcessMemory {
    int pid = 0;
    bool accessible = false;
    std::string error;
    bool smaps_available = false;
    std::string smaps_note;

    uint64_t rss_kb = 0;
    uint64_t pss_kb = 0;
    uint64_t shared_clean_kb = 0;
    uint64_t shared_dirty_kb = 0;
    uint64_t private_clean_kb = 0;
    uint64_t private_dirty_kb = 0;
    uint64_t swap_kb = 0;
    uint64_t anonymous_kb = 0;
    uint64_t anon_huge_kb = 0;
    uint64_t page_tables_kb = 0;

    uint64_t mapping_count = 0;
    uint64_t file_mappings = 0;
    uint64_t anon_mappings = 0;
    uint64_t exec_mappings = 0;
    bool maps_available = false;

    std::string allocator_contention_note =
        "Allocator contention is not observable through portable procfs interfaces.";
};

MemorySnapshot collect_memory();
ProcessMemory collect_process_memory(int pid);
bool parse_smaps_rollup(const std::string& text, ProcessMemory& out);
void analyze_maps_text(const std::string& text, ProcessMemory& out);

} // namespace velocity
