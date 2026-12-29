#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "velocity/memory_eval.h"

#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace velocity {
namespace {

constexpr size_t kMaxCapturedBytes = 4u * 1024u * 1024u;

uint64_t monotonic_ms() {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return static_cast<uint64_t>(ts.tv_sec) * 1000u +
           static_cast<uint64_t>(ts.tv_nsec) / 1000000u;
}

bool has_unsafe_env_chars(const std::string& value) {
    for (unsigned char c : value) {
        if (c <= 0x20u || c == 0x7fu || c == ':' || c == ',' || c == '\'' ||
            c == '"' || c == '\\') {
            return true;
        }
    }
    return false;
}

bool read_elf_and_validate(const std::string& resolved, std::string& error) {
    int fd = ::open(resolved.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        error = "cannot open library: " + std::string(std::strerror(errno));
        return false;
    }
    struct stat st;
    if (::fstat(fd, &st) != 0) {
        error = "cannot stat library: " + std::string(std::strerror(errno));
        ::close(fd);
        return false;
    }
    if (!S_ISREG(st.st_mode)) {
        error = "library path is not a regular file";
        ::close(fd);
        return false;
    }
    Elf64_Ehdr ehdr;
    ssize_t got = ::read(fd, &ehdr, sizeof(ehdr));
    ::close(fd);
    if (got != static_cast<ssize_t>(sizeof(ehdr))) {
        error = "library is too small to be an ELF shared object";
        return false;
    }
    if (ehdr.e_ident[EI_MAG0] != ELFMAG0 ||
        ehdr.e_ident[EI_MAG1] != ELFMAG1 ||
        ehdr.e_ident[EI_MAG2] != ELFMAG2 ||
        ehdr.e_ident[EI_MAG3] != ELFMAG3) {
        error = "library is not an ELF file";
        return false;
    }
    if (ehdr.e_ident[EI_CLASS] != ELFCLASS64) {
        error = "library is not a 64-bit ELF object";
        return false;
    }
    if (ehdr.e_type != ET_DYN) {
        error = "library is not a shared object (ET_DYN)";
        return false;
    }
    uint16_t expected_machine = 0;
#if defined(__x86_64__)
    expected_machine = EM_X86_64;
#elif defined(__aarch64__)
    expected_machine = EM_AARCH64;
#elif defined(__riscv) && __riscv_xlen == 64
    expected_machine = EM_RISCV;
#endif
    if (expected_machine != 0 && ehdr.e_machine != expected_machine) {
        error = "library ELF machine does not match this host";
        return false;
    }
    return true;
}

std::string basename_of(const std::string& path) {
    size_t pos = path.find_last_of('/');
    return pos == std::string::npos ? path : path.substr(pos + 1);
}

std::string trim_copy(const std::string& text, size_t limit) {
    size_t b = 0;
    while (b < text.size() &&
           std::isspace(static_cast<unsigned char>(text[b]))) {
        ++b;
    }
    size_t e = text.size();
    while (e > b &&
           std::isspace(static_cast<unsigned char>(text[e - 1]))) {
        --e;
    }
    std::string out = text.substr(b, e - b);
    if (out.size() > limit) out.resize(limit);
    return out;
}

void copy_sanitizer_env(const char* name, std::vector<std::string>& out) {
    const char* value = std::getenv(name);
    if (value && *value && std::strpbrk(value, "\n\r") == nullptr) {
        out.push_back(std::string(name) + "=" + value);
    }
}

const char* const kStandardLibraryDirs[] = {
    "/usr/lib/x86_64-linux-gnu", "/lib/x86_64-linux-gnu",
    "/usr/lib/aarch64-linux-gnu", "/lib/aarch64-linux-gnu",
    "/usr/lib64",                "/lib64",
    "/usr/lib",                  "/lib",
};

} // namespace

std::string find_memory_eval_helper() {
    char exe[4096];
    ssize_t n = ::readlink("/proc/self/exe", exe, sizeof(exe) - 1u);
    if (n <= 0 || n >= static_cast<ssize_t>(sizeof(exe))) return "";
    exe[n] = '\0';
    std::string path(exe);
    size_t slash = path.find_last_of('/');
    if (slash == std::string::npos) return "";
    path.resize(slash + 1u);
    path += "velocity-allocator-bench";
    if (::access(path.c_str(), X_OK) != 0) return "";
    struct stat st;
    if (::stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return "";
    return path;
}

bool validate_memory_eval_library_path(const std::string& path,
                                       std::string& error) {
    error.clear();
    if (path.empty()) {
        error = "library path is empty";
        return false;
    }
    if (path.size() >= 4096u) {
        error = "library path is too long";
        return false;
    }
    if (path.front() != '/') {
        error = "library path must be absolute";
        return false;
    }
    if (has_unsafe_env_chars(path)) {
        error = "library path contains unsafe environment characters";
        return false;
    }
    char resolved[4096];
    if (!::realpath(path.c_str(), resolved)) {
        error = "library path cannot be resolved: " +
                std::string(std::strerror(errno));
        return false;
    }
    std::string canonical(resolved);
    if (has_unsafe_env_chars(canonical)) {
        error = "resolved library path contains unsafe characters";
        return false;
    }
    return read_elf_and_validate(canonical, error);
}

std::string find_memory_eval_library(const std::string& allocator) {
    const char* candidates[4] = {nullptr, nullptr, nullptr, nullptr};
    if (allocator == "jemalloc") {
        candidates[0] = "libjemalloc.so.2";
        candidates[1] = "libjemalloc.so.1";
        candidates[2] = "libjemalloc.so";
    } else if (allocator == "tcmalloc") {
        candidates[0] = "libtcmalloc.so.4";
        candidates[1] = "libtcmalloc_minimal.so.4";
        candidates[2] = "libtcmalloc.so";
    } else if (allocator == "tcmalloc-minimal") {
        candidates[0] = "libtcmalloc_minimal.so.4";
        candidates[1] = "libtcmalloc_minimal.so";
    } else if (allocator == "mimalloc") {
        candidates[0] = "libmimalloc.so.2";
        candidates[1] = "libmimalloc.so.1";
        candidates[2] = "libmimalloc.so";
    } else {
        return "";
    }
    for (const char* dir : kStandardLibraryDirs) {
        for (const char* name : candidates) {
            if (!name) continue;
            std::string path = std::string(dir) + "/" + name;
            std::string error;
            if (::access(path.c_str(), R_OK) == 0 &&
                validate_memory_eval_library_path(path, error)) {
                char resolved[4096];
                if (::realpath(path.c_str(), resolved)) return resolved;
                return path;
            }
        }
    }
    return "";
}

bool build_isolated_child_env(const std::string& preload_path,
                              const std::string& preload_allocator,
                              const std::string& preload_lib,
                              std::vector<std::string>& out,
                              std::string& error) {
    out.clear();
    error.clear();
    if (!preload_path.empty()) {
        if (!validate_memory_eval_library_path(preload_path, error)) {
            return false;
        }
    }
    if (!preload_allocator.empty()) {
        if (has_unsafe_env_chars(preload_allocator) ||
            preload_allocator.find('=') != std::string::npos) {
            error = "invalid preload allocator label";
            return false;
        }
        if (preload_path.empty()) {
            error = "preload allocator requires a validated library path";
            return false;
        }
    }
    if (!preload_lib.empty()) {
        if (has_unsafe_env_chars(preload_lib) ||
            preload_lib.find('\n') != std::string::npos) {
            error = "invalid preload library label";
            return false;
        }
        if (preload_path.empty()) {
            error = "preload library label requires a validated library path";
            return false;
        }
    }
    out.push_back("PATH=/usr/bin:/bin:/usr/sbin:/sbin");
    out.push_back("LC_ALL=C");
    out.push_back("LANG=C");
    copy_sanitizer_env("ASAN_OPTIONS", out);
    copy_sanitizer_env("UBSAN_OPTIONS", out);
    copy_sanitizer_env("LSAN_OPTIONS", out);
    copy_sanitizer_env("MSAN_OPTIONS", out);
    if (!preload_path.empty()) {
        std::string resolved = preload_path;
        char canonical[4096];
        if (::realpath(preload_path.c_str(), canonical)) {
            resolved = canonical;
        }
        if (has_unsafe_env_chars(resolved)) {
            error = "resolved preload path contains unsafe characters";
            return false;
        }
        out.push_back("LD_PRELOAD=" + resolved);
    }
    if (!preload_allocator.empty()) {
        out.push_back("VELOCITY_BENCH_PRELOAD_ALLOCATOR=" + preload_allocator);
    }
    if (!preload_lib.empty()) {
        out.push_back("VELOCITY_BENCH_PRELOAD_LIB=" + preload_lib);
    }
    return true;
}

bool run_isolated_child(const std::string& executable,
                        const std::vector<std::string>& args,
                        const std::vector<std::string>& env,
                        int timeout_seconds, MemoryEvalChildResult& out) {
    out = MemoryEvalChildResult();
    out.exit_code = -1;
    if (executable.empty() || executable.front() != '/') {
        out.error = "child executable path must be absolute";
        return false;
    }
    if (::access(executable.c_str(), X_OK) != 0) {
        out.error = "child executable is not accessible: " + executable;
        return false;
    }
    if (timeout_seconds <= 0) timeout_seconds = 1;
    if (timeout_seconds > 3600) timeout_seconds = 3600;

    std::vector<std::string> argv_storage;
    argv_storage.reserve(args.size() + 1u);
    argv_storage.push_back(executable);
    for (const auto& a : args) argv_storage.push_back(a);
    std::vector<char*> argv_ptrs;
    argv_ptrs.reserve(argv_storage.size() + 1u);
    for (auto& s : argv_storage) argv_ptrs.push_back(s.data());
    argv_ptrs.push_back(nullptr);
    std::vector<std::string> env_storage = env;
    std::vector<char*> env_ptrs;
    env_ptrs.reserve(env_storage.size() + 1u);
    for (auto& s : env_storage) env_ptrs.push_back(s.data());
    env_ptrs.push_back(nullptr);

    int out_pipe[2] = {-1, -1};
    int err_pipe[2] = {-1, -1};
    if (::pipe(out_pipe) != 0) {
        out.error = "pipe failed: " + std::string(std::strerror(errno));
        return false;
    }
    if (::pipe(err_pipe) != 0) {
        out.error = "pipe failed: " + std::string(std::strerror(errno));
        ::close(out_pipe[0]);
        ::close(out_pipe[1]);
        return false;
    }

    pid_t pid = ::fork();
    if (pid < 0) {
        out.error = "fork failed: " + std::string(std::strerror(errno));
        ::close(out_pipe[0]);
        ::close(out_pipe[1]);
        ::close(err_pipe[0]);
        ::close(err_pipe[1]);
        return false;
    }
    if (pid == 0) {
        (void)::setpgid(0, 0);
        ::close(out_pipe[0]);
        ::close(err_pipe[0]);
        if (::dup2(out_pipe[1], STDOUT_FILENO) < 0 ||
            ::dup2(err_pipe[1], STDERR_FILENO) < 0) {
            ::_exit(126);
        }
        ::close(out_pipe[1]);
        ::close(err_pipe[1]);
        int devnull = ::open("/dev/null", O_RDONLY);
        if (devnull >= 0) {
            (void)::dup2(devnull, STDIN_FILENO);
            if (devnull > STDERR_FILENO) ::close(devnull);
        }
        ::execve(executable.c_str(), argv_ptrs.data(), env_ptrs.data());
        ::_exit(127);
    }

    (void)::setpgid(pid, pid);
    ::close(out_pipe[1]);
    ::close(err_pipe[1]);
    out_pipe[1] = -1;
    err_pipe[1] = -1;

    struct pollfd fds[2];
    fds[0].fd = out_pipe[0];
    fds[0].events = POLLIN;
    fds[1].fd = err_pipe[0];
    fds[1].events = POLLIN;
    for (auto& f : fds) {
        int flags = ::fcntl(f.fd, F_GETFL, 0);
        if (flags >= 0) (void)::fcntl(f.fd, F_SETFL, flags | O_NONBLOCK);
    }

    bool reaped = false;
    bool timed_out = false;
    bool output_limit = false;
    int status = 0;
    uint64_t deadline =
        monotonic_ms() + static_cast<uint64_t>(timeout_seconds) * 1000u;

    auto drain_fd = [&](struct pollfd& pfd, std::string& target) {
        if (pfd.fd < 0) return;
        char buf[8192];
        for (;;) {
            ssize_t n = ::read(pfd.fd, buf, sizeof(buf));
            if (n > 0) {
                if (target.size() + static_cast<size_t>(n) >
                    kMaxCapturedBytes) {
                    output_limit = true;
                    return;
                }
                target.append(buf, static_cast<size_t>(n));
                continue;
            }
            if (n == 0) {
                ::close(pfd.fd);
                pfd.fd = -1;
                return;
            }
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) return;
            ::close(pfd.fd);
            pfd.fd = -1;
            return;
        }
    };

    while (!reaped || fds[0].fd >= 0 || fds[1].fd >= 0) {
        if (!reaped) {
            pid_t waited = ::waitpid(pid, &status, WNOHANG);
            if (waited == pid) {
                reaped = true;
            } else if (waited < 0 && errno != EINTR) {
                reaped = true;
            }
        }
        uint64_t now = monotonic_ms();
        if (!reaped && now >= deadline) {
            timed_out = true;
            (void)::kill(-pid, SIGKILL);
            (void)::kill(pid, SIGKILL);
            for (;;) {
                pid_t waited = ::waitpid(pid, &status, 0);
                if (waited == pid || (waited < 0 && errno != EINTR)) break;
            }
            reaped = true;
        }
        if (output_limit) {
            if (!reaped) {
                (void)::kill(-pid, SIGKILL);
                (void)::kill(pid, SIGKILL);
                for (;;) {
                    pid_t waited = ::waitpid(pid, &status, 0);
                    if (waited == pid || (waited < 0 && errno != EINTR)) {
                        break;
                    }
                }
                reaped = true;
            }
            break;
        }
        int timeout_ms = 0;
        if (!reaped) {
            uint64_t left = now < deadline ? deadline - now : 0u;
            timeout_ms = left > 100u ? 100 : static_cast<int>(left);
        }
        int ready = ::poll(fds, 2, timeout_ms);
        if (ready > 0) {
            if (fds[0].revents & (POLLIN | POLLHUP | POLLERR)) {
                drain_fd(fds[0], out.out);
            }
            if (fds[1].revents & (POLLIN | POLLHUP | POLLERR)) {
                drain_fd(fds[1], out.err);
            }
            if (output_limit) continue;
        } else if (ready < 0 && errno != EINTR) {
            if (!reaped) {
                (void)::kill(-pid, SIGKILL);
                (void)::kill(pid, SIGKILL);
                for (;;) {
                    pid_t waited = ::waitpid(pid, &status, 0);
                    if (waited == pid || (waited < 0 && errno != EINTR)) {
                        break;
                    }
                }
                reaped = true;
            }
            break;
        }
    }
    for (auto& f : fds) {
        if (f.fd >= 0) {
            ::close(f.fd);
            f.fd = -1;
        }
    }

    out.pid = static_cast<long>(pid);
    out.timed_out = timed_out;
    if (reaped) {
        if (WIFEXITED(status)) {
            out.exit_code = WEXITSTATUS(status);
        } else if (WIFSIGNALED(status)) {
            out.term_signal = WTERMSIG(status);
            out.exit_code = -1;
        }
    }
    if (output_limit) {
        out.error = "child output exceeded capture limit";
        return false;
    }
    if (timed_out) {
        out.error = "child timed out after " + std::to_string(timeout_seconds) +
                    "s";
        return false;
    }
    if (!reaped || out.exit_code != 0) {
        if (out.term_signal != 0) {
            out.error = "child terminated by signal " +
                        std::to_string(out.term_signal);
        } else if (out.exit_code >= 0) {
            out.error = "child exited with code " +
                        std::to_string(out.exit_code);
        } else {
            out.error = "child did not exit normally";
        }
        return false;
    }
    out.ok = true;
    return true;
}

std::vector<AllocatorAvailability> probe_memory_allocators(
    const std::string& helper_path, bool velocity_enabled) {
    struct Candidate {
        const char* name;
        const char* mode;
        const char* library;
        bool production;
    };
    const Candidate candidates[] = {
        {"glibc", "libc-child", "libc", true},
        {"velocity", "direct-abi-child",
         "linked libvelocityalloc (standalone C ABI)", false},
        {"jemalloc", "preload-child", "", true},
        {"tcmalloc", "dlopen-child", "", true},
        {"tcmalloc-minimal", "dlopen-child", "", true},
        {"mimalloc", "dlopen-child", "", true},
    };
    std::vector<AllocatorAvailability> results;
    for (const auto& c : candidates) {
        AllocatorAvailability a;
        a.name = c.name;
        a.mode = c.mode;
        a.enabled = (std::strcmp(c.name, "velocity") == 0)
                        ? velocity_enabled
                        : true;
        std::string preload_path;
        std::string preload_allocator;
        std::string preload_lib;
        if (c.production) {
            a.library = c.library;
            if (std::strcmp(c.name, "glibc") != 0) {
                a.library = find_memory_eval_library(a.name);
                if (a.library.empty()) {
                    a.available = false;
                    a.status = "unavailable";
                    a.reason =
                        "library not found in standard system library dirs";
                    results.push_back(std::move(a));
                    continue;
                }
                if (std::strcmp(c.name, "jemalloc") == 0) {
                    preload_path = a.library;
                    preload_allocator = "jemalloc";
                    preload_lib = basename_of(a.library);
                }
            }
        } else {
            a.library = c.library;
        }
        if (helper_path.empty()) {
            a.available = false;
            a.status = "unavailable";
            a.reason = "velocity-allocator-bench helper not found";
            results.push_back(std::move(a));
            continue;
        }
        std::vector<std::string> env;
        std::string env_error;
        if (!build_isolated_child_env(preload_path, preload_allocator,
                                      preload_lib, env, env_error)) {
            a.available = false;
            a.status = "unavailable";
            a.reason = env_error;
            results.push_back(std::move(a));
            continue;
        }
        MemoryEvalChildResult child;
        bool ran = run_isolated_child(
            helper_path, {"--allocator", a.name, "--probe", "--json"}, env,
            30, child);
        if (ran && child.out.find("\"probe_ok\": true") != std::string::npos) {
            a.available = true;
            if (!a.enabled) {
                a.status = "disabled";
                a.reason =
                    "velocity_memory evaluation disabled in configuration";
            } else {
                a.status = "ready";
            }
        } else {
            a.available = false;
            a.status = "unavailable";
            std::string detail = trim_copy(child.err, 180);
            if (detail.empty()) detail = trim_copy(child.error, 180);
            if (detail.empty()) detail = "allocator probe failed";
            a.reason = detail;
        }
        results.push_back(std::move(a));
    }
    return results;
}

} // namespace velocity
