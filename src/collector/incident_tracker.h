#pragma once

#include <map>
#include <optional>
#include <string>

#include "absl/time/time.h"

#include "alert.h"

// One rule for every subject: OK -> FIRING after 3 failures in a row, FIRING -> OK after 2
// successes in a row. At most one incident is open per subject, and each change returns the
// alert to send. Not thread safe, the caller locks.
class IncidentTracker {
public:
    std::optional<Alert> OnResult(const std::string& subject, bool passed, const std::string& error,
                                  absl::Time at);

    // for a subject that has its own rule for going down and up, like an agent
    std::optional<Alert> Open(const std::string& subject, const std::string& error, absl::Time at);
    std::optional<Alert> Resolve(const std::string& subject, absl::Time at);

    bool IsOpen(const std::string& subject) const;

    // the open incidents and when each opened, so they can be saved and restored after a restart
    std::map<std::string, absl::Time> OpenIncidents() const;
    // marks the subject's incident open since `opened`, without an alert
    void Restore(const std::string& subject, absl::Time opened);

private:
    struct Subject {
        bool open = false;
        int failures = 0;   // in a row, while OK
        int successes = 0;  // in a row, while FIRING
        absl::Time opened;
    };

    std::map<std::string, Subject> subjects_;
};
