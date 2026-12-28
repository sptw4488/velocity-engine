#pragma once

#include <string>
#include <string_view>

namespace velocity {

std::string json_escape(std::string_view s);
std::string json_string(std::string_view s);
std::string json_bool(bool b);

} // namespace velocity
