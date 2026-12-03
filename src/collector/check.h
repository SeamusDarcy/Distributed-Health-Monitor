#pragma once

#include <string>

#include "absl/time/time.h"

struct CheckResult {
    bool passed = false;
    absl::Duration latency;
    std::string error;  // empty when it passed
};
