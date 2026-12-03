#pragma once

#include <functional>

#include "absl/status/status.h"
#include "absl/time/time.h"

#include "collector/alert.h"
#include "collector/incident_tracker.h"
#include "monitor.grpc.pb.h"

// asks the collector for its status, any reply within 3s is OK
absl::Status CallStatus(dhm::Monitor::Stub& stub);

// calls the collector and turns the results into alerts about it
class Watchdog {
public:
    Watchdog(std::function<absl::Status()> call, Notifier& notifier)
        : call_(std::move(call)), notifier_(notifier) {}

    // makes one call, `at` is the time it is made
    void Check(absl::Time at);

private:
    const std::function<absl::Status()> call_;
    Notifier& notifier_;
    IncidentTracker incidents_;
};
