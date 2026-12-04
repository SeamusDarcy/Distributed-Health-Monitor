#include "incident_tracker.h"

namespace {

constexpr int kFailuresToOpen = 3;
constexpr int kSuccessesToResolve = 2;

}  // namespace

std::optional<Alert> IncidentTracker::OnResult(const std::string& subject, bool passed,
                                               const std::string& error, absl::Time at) {
    Subject& state = subjects_[subject];
    if (state.open) {
        state.successes = passed ? state.successes + 1 : 0;
        return state.successes >= kSuccessesToResolve ? Resolve(subject, at) : std::nullopt;
    }
    state.failures = passed ? 0 : state.failures + 1;
    return state.failures >= kFailuresToOpen ? Open(subject, error, at) : std::nullopt;
}

std::optional<Alert> IncidentTracker::Open(const std::string& subject, const std::string& error,
                                           absl::Time at) {
    Subject& state = subjects_[subject];
    if (state.open) return std::nullopt;
    state = {.open = true, .opened = at};
    return Alert{.subject = subject, .firing = true, .error = error};
}

std::optional<Alert> IncidentTracker::Resolve(const std::string& subject, absl::Time at) {
    Subject& state = subjects_[subject];
    if (!state.open) return std::nullopt;
    const absl::Duration lasted = at - state.opened;
    state = {};
    return Alert{.subject = subject, .firing = false, .duration = lasted};
}

bool IncidentTracker::IsOpen(const std::string& subject) const {
    const auto found = subjects_.find(subject);
    return found != subjects_.end() && found->second.open;
}

std::map<std::string, absl::Time> IncidentTracker::OpenIncidents() const {
    std::map<std::string, absl::Time> open;
    for (const auto& [subject, state] : subjects_) {
        if (state.open) open[subject] = state.opened;
    }
    return open;
}

void IncidentTracker::Restore(const std::string& subject, absl::Time opened) {
    subjects_[subject] = {.open = true, .opened = opened};
}
