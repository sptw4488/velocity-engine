#pragma once

#include "velocity/status.h"

#include <string>
#include <vector>

namespace velocity {

// Explicit, opt-in isolated memory evaluation. No function in this module
// replaces or mutates the calling process's allocator or environment.

struct MemoryEvalSettings {
    int operations = 100000;
    int frag_blocks = 4096;
    int runs = 3;
    int warmup = -1; // -1 => helper default max(1000, operations/10)
    int threads = 0; // 0 => caller chooses default scaling thread count
    int timeout_seconds = 120;
};

struct MemoryEvalSelection {
    bool configured = false;
    bool enabled = false;
    std::string source;
};

struct AllocatorAvailability {
    std::string name;
    std::string library;
    std::string mode;
    bool available = false;
    bool enabled = true;
    std::string status; // ready | disabled | unavailable
    std::string reason;
};

struct MemoryEvalChildResult {
    bool ok = false;
    long pid = 0;
    int exit_code = -1;
    int term_signal = 0;
    bool timed_out = false;
    std::string out;
    std::string err;
    std::string error;
};

// Locates velocity-allocator-bench next to /proc/self/exe. Returns empty when
// the helper is missing or not executable.
std::string find_memory_eval_helper();

// Validates an absolute ELF shared-object path before using it in a child-only
// LD_PRELOAD environment. Rejects relative paths, directories, non-ELF files,
// separators/control characters and non-ET_DYN files.
bool validate_memory_eval_library_path(const std::string& path,
                                       std::string& error);

// Finds and validates an optional preloadable production allocator library in
// standard system library directories. Returns an empty string if absent.
std::string find_memory_eval_library(const std::string& allocator);

// Builds the minimal environment for an isolated evaluation child. Inherited
// LD_PRELOAD, LD_LIBRARY_PATH and VELOCITY_BENCH_* variables are never copied;
// a validated preload path is added only for the child that asks for it.
bool build_isolated_child_env(const std::string& preload_path,
                              const std::string& preload_allocator,
                              const std::string& preload_lib,
                              std::vector<std::string>& out,
                              std::string& error);

// Runs a child without a shell, captures bounded stdout/stderr, reaps it, and
// kills its process group if it exceeds timeout_seconds.
bool run_isolated_child(const std::string& executable,
                        const std::vector<std::string>& args,
                        const std::vector<std::string>& env,
                        int timeout_seconds, MemoryEvalChildResult& out);

// Probes allocator availability by running a tiny isolated --probe child per
// candidate. The parent process never loads or installs an allocator.
std::vector<AllocatorAvailability> probe_memory_allocators(
    const std::string& helper_path, bool velocity_enabled);

} // namespace velocity
