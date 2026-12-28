#pragma once

#include "velocity/config.h"

namespace velocity {

// Runs the monitoring loop. count == 0 means run until SIGINT/SIGTERM.
// Returns 0 on normal completion.
int run_monitor(const Config& cfg, int interval_override_ms, int count, bool json_lines = false);

} // namespace velocity
