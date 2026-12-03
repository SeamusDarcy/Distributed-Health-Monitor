#pragma once

#include "absl/status/status.h"

#include "monitor.pb.h"

// how the agent core sends reports, so tests can use a fake one
class Transport {
public:
    virtual ~Transport() = default;
    virtual absl::Status Send(const dhm::HealthReport& report) = 0;
};
