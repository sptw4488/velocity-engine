#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace velocity {

std::optional<std::string> read_file(const std::string& path);
std::optional<std::string> read_first_line(const std::string& path);
std::string trim_copy(std::string_view sv);
std::vector<std::string> split_ws(std::string_view sv);
bool parse_u64(std::string_view sv, uint64_t& out);
bool parse_double(std::string_view sv, double& out);
std::string format_double(double v, int precision = 2);
std::string expand_user(const std::string& path);
bool file_readable(const std::string& path);
bool dir_exists(const std::string& path);

} // namespace velocity
