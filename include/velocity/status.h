#pragma once

#include <string>
#include <utility>

namespace velocity {

struct Status {
    bool ok = true;
    std::string message;

    static Status success() { return Status{true, {}}; }
    static Status error(std::string msg) { return Status{false, std::move(msg)}; }
    explicit operator bool() const { return ok; }
};

} // namespace velocity
