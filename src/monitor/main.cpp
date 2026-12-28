#include "velocity/config.h"
#include "velocity/monitor.h"
#include "velocity/platform.h"
#include "velocity/version.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

int main(int argc, char** argv) {
    int interval_ms = 0;
    int count = 0;
    bool json = false;
    std::string config_path;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&](const char* opt, std::string& dest) -> bool {
            if (a == opt && i + 1 < argc) { dest = argv[++i]; return true; }
            std::string prefix = std::string(opt) + "=";
            if (a.rfind(prefix, 0) == 0) { dest = a.substr(prefix.size()); return true; }
            return false;
        };
        std::string v;
        if (a == "--help" || a == "-h") {
            std::printf("usage: velocity-monitor [--config PATH] [--interval MS] [--count N] [--json]\n");
            return 0;
        } else if (a == "--json") {
            json = true;
        } else if (a == "--version") {
            std::printf("velocity-monitor %s\n", VELOCITY_VERSION_STRING);
            return 0;
        } else if (next("--config", v)) {
            config_path = v;
        } else if (next("--interval", v)) {
            char* end = nullptr;
            interval_ms = static_cast<int>(std::strtol(v.c_str(), &end, 10));
        } else if (next("--count", v)) {
            char* end = nullptr;
            count = static_cast<int>(std::strtol(v.c_str(), &end, 10));
        } else {
            std::fprintf(stderr, "unknown argument: %s\n", a.c_str());
            return 2;
        }
    }

    velocity::Config cfg;
    if (!config_path.empty()) {
        auto st = velocity::load_config_file(velocity::expand_user(config_path), cfg);
        if (!st) {
            std::fprintf(stderr, "config error: %s\n", st.message.c_str());
            return 1;
        }
    } else {
        std::string path = velocity::default_config_path();
        if (velocity::file_readable(path)) {
            auto st = velocity::load_config_file(path, cfg);
            if (!st) {
                std::fprintf(stderr, "config error: %s\n", st.message.c_str());
                return 1;
            }
        } else {
            cfg = velocity::default_config();
        }
    }
    return velocity::run_monitor(cfg, interval_ms, count, json);
}
