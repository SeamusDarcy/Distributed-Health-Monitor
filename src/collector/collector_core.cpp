#include "collector_core.h"

#include <absl/strings/str_cat.h>

namespace {

constexpr std::int64_t kMinIntervalMs = 1000;
constexpr std::int64_t kMaxIntervalMs = 300000;
// the agent buffers 30 reports and sends them in order, so a real late report is under 30 behind
constexpr std::uint64_t kRestartDrop = 30;
// an agent is DOWN once this many intervals pass with no report
constexpr int kMissedIntervals = 3;
// a DOWN agent is UP again after this many on-time reports in a row
constexpr int kReturnReports = 2;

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
    if (agent.state == dhm::AGENT_STATE_DOWN) {
        // the first report after DOWN starts the count, as the gap before it is always long
        const bool on_time = agent.on_time_streak > 0 &&
            received - agent.received < kMissedIntervals * absl::Milliseconds(report.interval_ms());
        agent.on_time_streak = on_time ? agent.on_time_streak + 1 : 1;
    }
    agent.latest = report;
    agent.received = received;
    if (agent.state != dhm::AGENT_STATE_DOWN || agent.on_time_streak >= kReturnReports) {
        agent.state = dhm::AGENT_STATE_UP;
    }
    return absl::OkStatus();
}

absl::Status CollectorCore::OnCheckResult(const std::string& service, const CheckResult& result,
                                          absl::Time at) {
    const std::lock_guard lock(mutex_);
    const auto found = services_.find(service);
    if (found == services_.end()) {
        return absl::NotFoundError(absl::StrCat("unknown service \"", service, "\""));
    }
    found->second.last = result;
    return absl::OkStatus();
}

void CollectorCore::Tick(absl::Time now) {
    const std::lock_guard lock(mutex_);
    for (auto& [name, agent] : agents_) {
        // only an agent that has reported can go DOWN, as an unheard one has no interval to miss
        if (agent.state == dhm::AGENT_STATE_UP &&
            now - agent.received >=
                kMissedIntervals * absl::Milliseconds(agent.latest->interval_ms())) {
            agent.state = dhm::AGENT_STATE_DOWN;
        }
    }
}

dhm::ClusterStatus CollectorCore::GetStatus() const {
    dhm::ClusterStatus status;
    const std::lock_guard lock(mutex_);
    for (const auto& [name, agent] : agents_) {
        dhm::AgentStatus* entry = status.add_agents();
        entry->set_name(name);
        entry->set_state(agent.state);
        if (agent.latest) {
            entry->set_last_seen_ms(absl::ToUnixMillis(agent.received));
            *entry->mutable_latest_report() = *agent.latest;
        }
    }
    for (const auto& [name, service] : services_) {
        dhm::ServiceStatus* entry = status.add_services();
        entry->set_name(name);
        entry->set_type(service.config.type);
        entry->set_slo_target_percent(service.config.slo_target);
        if (service.last) {
            entry->set_last_check_passed(service.last->passed);
            entry->set_last_latency_ms(absl::ToInt64Milliseconds(service.last->latency));
            entry->set_last_error(service.last->error);
        }
    }
    return status;
}
