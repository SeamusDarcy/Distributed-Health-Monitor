#include "collector_core.h"

#include <absl/strings/str_cat.h>

namespace {

constexpr std::int64_t kMinIntervalMs = 1000;
constexpr std::int64_t kMaxIntervalMs = 300000;
// the agent buffers 30 reports and sends them in order, so a real late report is under 30 behind
constexpr std::uint64_t kRestartDrop = 30;

// an agent starts again at 1, so that's a restart too; anything else at or below the latest
// number, but less than a restart's drop below it, is a late or duplicate report
bool IsLateOrDuplicate(std::uint64_t seq, std::uint64_t latest) {
    return seq != 1 && seq <= latest && latest - seq < kRestartDrop;
}

absl::Status CheckPercent(const char* field, double value) {
    // written so that NaN fails too
    if (value >= 0 && value <= 100) {
        return absl::OkStatus();
    }
    return absl::InvalidArgumentError(absl::StrCat(field, ": ", value, " is outside 0 to 100"));
}

}  // namespace

absl::Status CollectorCore::Validate(const dhm::HealthReport& report) const {
    if (report.agent_name().empty()) {
        return absl::InvalidArgumentError("agent_name: must not be empty");
    }
    // the names never change after the start, so no lock is needed here
    if (!agents_.contains(report.agent_name())) {
        return absl::InvalidArgumentError(
            absl::StrCat("agent_name: unknown agent \"", report.agent_name(), "\""));
    }
    if (report.has_cpu_percent()) {
        if (auto status = CheckPercent("cpu_percent", report.cpu_percent()); !status.ok()) {
            return status;
        }
    }
    if (auto status = CheckPercent("mem_used_percent", report.mem_used_percent()); !status.ok()) {
        return status;
    }
    if (auto status = CheckPercent("disk_used_percent", report.disk_used_percent());
        !status.ok()) {
        return status;
    }
    if (report.interval_ms() < kMinIntervalMs || report.interval_ms() > kMaxIntervalMs) {
        return absl::InvalidArgumentError(absl::StrCat(
            "interval_ms: ", report.interval_ms(), " is outside ", kMinIntervalMs, " to ",
            kMaxIntervalMs));
    }
    return absl::OkStatus();
}

absl::Status CollectorCore::OnReport(const dhm::HealthReport& report, absl::Time received) {
    // nothing is changed before the report has passed every check
    if (const auto status = Validate(report); !status.ok()) {
        return status;
    }
    const std::lock_guard lock(mutex_);
    Agent& agent = agents_.at(report.agent_name());
    // acknowledged, so the agent stops resending it, but not applied
    if (agent.latest && IsLateOrDuplicate(report.seq(), agent.latest->seq())) {
        return absl::OkStatus();
    }
    agent.latest = report;
    agent.received = received;
    return absl::OkStatus();
}

dhm::ClusterStatus CollectorCore::GetStatus() const {
    dhm::ClusterStatus status;
    const std::lock_guard lock(mutex_);
    for (const auto& [name, agent] : agents_) {
        dhm::AgentStatus* entry = status.add_agents();
        entry->set_name(name);
        if (agent.latest) {
            entry->set_last_seen_ms(absl::ToUnixMillis(agent.received));
            *entry->mutable_latest_report() = *agent.latest;
        }
    }
    return status;
}
