#pragma once

#include <set>
#include <string>

#include <absl/status/status.h>

#include "config.h"
#include "monitor.pb.h"

// what the collector knows and decides, with no gRPC in it so tests can feed it reports
class CollectorCore {
public:
    explicit CollectorCore(const Config& config)
        : agents_(config.agents.begin(), config.agents.end()) {}

    // InvalidArgument, with the reason, when the report is malformed
    absl::Status OnReport(const dhm::HealthReport& report);

private:
    absl::Status Validate(const dhm::HealthReport& report) const;

    std::set<std::string> agents_;
};
