#include "velocity/log.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace velocity {
namespace {

std::atomic<int> g_level{static_cast<int>(LogLevel::Info)};
std::mutex g_log_mutex;

} // namespace

void log_set_level(LogLevel level) {
    g_level.store(static_cast<int>(level), std::memory_order_relaxed);
}

LogLevel log_get_level() {
    return static_cast<LogLevel>(g_level.load(std::memory_order_relaxed));
}

bool log_parse_level(std::string_view text, LogLevel& out) {
    if (text == "error") { out = LogLevel::Error; return true; }
    if (text == "warn" || text == "warning") { out = LogLevel::Warn; return true; }
    if (text == "info") { out = LogLevel::Info; return true; }
    if (text == "debug") { out = LogLevel::Debug; return true; }
    return false;
}

const char* log_level_name(LogLevel level) {
    switch (level) {
        case LogLevel::Error: return "error";
        case LogLevel::Warn: return "warn";
        case LogLevel::Info: return "info";
        case LogLevel::Debug: return "debug";
    }
    return "info";
}

void log_message(LogLevel level, std::string_view message) {
    if (static_cast<int>(level) > g_level.load(std::memory_order_relaxed)) {
        return;
    }
    std::lock_guard<std::mutex> lock(g_log_mutex);
    std::fprintf(stderr, "[velocity:%s] %.*s\n", log_level_name(level),
                 static_cast<int>(message.size()), message.data());
}

} // namespace velocity
