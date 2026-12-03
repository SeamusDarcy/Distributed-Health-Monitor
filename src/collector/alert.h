#pragma once

#include <string>

#include "absl/time/time.h"

struct Alert {
    std::string subject;
    bool firing = false;  // false is a resolved message
    std::string error;    // the last error, for a firing alert
    absl::Duration duration;  // how long the incident lasted, for a resolved one
};

// where the collector sends alerts, Send must not block as checks and reports call it
class Notifier {
public:
    virtual ~Notifier() = default;
    virtual void Send(const Alert& alert) = 0;
};
