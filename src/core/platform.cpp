#include "velocity/platform.h"

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

namespace velocity {

std::optional<std::string> read_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream buf;
    buf << in.rdbuf();
    if (in.bad()) return std::nullopt;
    return buf.str();
}

std::optional<std::string> read_first_line(const std::string& path) {
    std::ifstream in(path);
    if (!in) return std::nullopt;
    std::string line;
    if (!std::getline(in, line)) return std::nullopt;
    return line;
}

std::string trim_copy(std::string_view sv) {
    size_t b = 0;
    while (b < sv.size() && std::isspace(static_cast<unsigned char>(sv[b]))) ++b;
    size_t e = sv.size();
    while (e > b && std::isspace(static_cast<unsigned char>(sv[e - 1]))) --e;
    return std::string(sv.substr(b, e - b));
}

std::vector<std::string> split_ws(std::string_view sv) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < sv.size()) {
        while (i < sv.size() && std::isspace(static_cast<unsigned char>(sv[i]))) ++i;
        if (i >= sv.size()) break;
        size_t j = i;
        while (j < sv.size() && !std::isspace(static_cast<unsigned char>(sv[j]))) ++j;
        out.emplace_back(sv.substr(i, j - i));
        i = j;
    }
    return out;
}

bool parse_u64(std::string_view sv, uint64_t& out) {
    if (sv.empty()) return false;
    uint64_t value = 0;
    for (char c : sv) {
        if (c < '0' || c > '9') return false;
        uint64_t digit = static_cast<uint64_t>(c - '0');
        if (value > (UINT64_MAX - digit) / 10) return false;
        value = value * 10 + digit;
    }
    out = value;
    return true;
}

bool parse_double(std::string_view sv, double& out) {
    if (sv.empty()) return false;
    std::string s(sv);
    char* end = nullptr;
    double v = std::strtod(s.c_str(), &end);
    if (end == nullptr || *end != '\0') return false;
    out = v;
    return true;
}

std::string format_double(double v, int precision) {
    std::ostringstream o;
    o.precision(precision);
    o << std::fixed << v;
    return o.str();
}

std::string expand_user(const std::string& path) {
    if (!path.empty() && path[0] == '~') {
        if (path.size() == 1 || path[1] == '/') {
            const char* home = std::getenv("HOME");
            if (home != nullptr) return std::string(home) + path.substr(1);
        }
    }
    return path;
}

bool file_readable(const std::string& path) {
    return ::access(path.c_str(), R_OK) == 0;
}

bool dir_exists(const std::string& path) {
    struct stat st {};
    if (::stat(path.c_str(), &st) != 0) return false;
    return S_ISDIR(st.st_mode);
}

} // namespace velocity
