#pragma once

#include <string_view>

namespace velocity {

enum class LogLevel { Error = 0, Warn = 1, Info = 2, Debug = 3 };

void log_set_level(LogLevel level);
LogLevel log_get_level();
bool log_parse_level(std::string_view text, LogLevel& out);
const char* log_level_name(LogLevel level);

void log_message(LogLevel level, std::string_view message);

inline void log_error(std::string_view m) { log_message(LogLevel::Error, m); }
inline void log_warn(std::string_view m) { log_message(LogLevel::Warn, m); }
inline void log_info(std::string_view m) { log_message(LogLevel::Info, m); }
inline void log_debug(std::string_view m) { log_message(LogLevel::Debug, m); }

} // namespace velocity
