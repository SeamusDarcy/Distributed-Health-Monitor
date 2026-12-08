#include "collector_core.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>

#include "absl/strings/str_cat.h"
#include <nlohmann/json.hpp>

namespace {

constexpr std::int64_t kMinIntervalMs = 1000;
constexpr std::int64_t kMaxIntervalMs = 300000;
// the agent buffers 30 reports and sends them in order, so a real late report is under 30 behind
constexpr std::uint64_t kRestartDrop = 30;
// an agent is DOWN once this many intervals pass with no report
constexpr int kMissedIntervals = 3;
// a DOWN agent is UP again after this many on-time reports in a row
constexpr int kReturnReports = 2;
// a disk this full is a failure, and an open incident only counts a report below the lower one
// as a success, so a disk hovering around one line can't keep alerting
constexpr double kDiskFullPercent = 90;
constexpr double kDiskClearPercent = 85;
// targets like 99.8 have no exact binary form, so the line can come out a hair above a whole number
constexpr double kRounding = 1e-9;

// an agent starts again at 1, so that's a restart too; anything else at or below the latest
// number, but less than a restart's drop below it, is a late or duplicate report
bool IsLateOrDuplicate(std::uint64_t seq, std::uint64_t latest) {
    return seq != 1 && seq <= latest && latest - seq < kRestartDrop;
}

// written so that NaN fails too
bool IsPercent(double value) { return value >= 0 && value <= 100; }

std::int64_t MinuteOf(absl::Time t) { return absl::ToUnixSeconds(t) / 60; }

// a bucket counts while it starts after now - span, so one that starts exactly a span ago has left
bool InSpan(std::int64_t minute, absl::Time now, absl::Duration span) {
    return absl::FromUnixSeconds(minute * 60) > now - span;
}

// failed / allowed, where allowed is 0 for a 100% target: any failure is then infinite
double Over(double failed, double allowed) {
    if (failed == 0) return 0;
    return allowed > 0 ? failed / allowed : std::numeric_limits<double>::infinity();
}

}  // namespace

std::optional<CollectorCore::Rejection> CollectorCore::Validate(
    const dhm::HealthReport& report) const {
    if (report.agent_name().empty()) {
        return Rejection{"empty_name", "agent_name: must not be empty"};
    }
    // the names never change after the start, so no lock is needed here
    if (!agents_.contains(report.agent_name())) {
        return Rejection{"unknown_agent", absl::StrCat("agent_name: unknown agent \"",
                                                       report.agent_name(), "\"")};
    }
    const std::pair<const char*, double> percents[] = {
        // an unset CPU value is checked as 0, which passes
        {"cpu_percent", report.cpu_percent()},
        {"mem_used_percent", report.mem_used_percent()},
        {"disk_used_percent", report.disk_used_percent()}};
    for (const auto& [field, value] : percents) {
        if (!IsPercent(value)) {
            return Rejection{field, absl::StrCat(field, ": ", value, " is outside 0 to 100")};
        }
    }
    if (report.interval_ms() < kMinIntervalMs || report.interval_ms() > kMaxIntervalMs) {
        return Rejection{"interval_ms",
                         absl::StrCat("interval_ms: ", report.interval_ms(), " is outside ",
                                      kMinIntervalMs, " to ", kMaxIntervalMs)};
    }
    return std::nullopt;
}

absl::Status CollectorCore::OnReport(const dhm::HealthReport& report, absl::Time received) {
    // nothing but the rejection count changes before the report has passed every check
    if (const auto rejection = Validate(report)) {
        const std::lock_guard lock(mutex_);
        ++rejected_[rejection->reason];
        return absl::InvalidArgumentError(rejection->message);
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
    CheckDisk(report, received);
    agent.latest = report;
    agent.received = received;
    if (agent.state != dhm::AGENT_STATE_DOWN || agent.on_time_streak >= kReturnReports) {
        // also resolves an incident restored at start, while the agent was still UNKNOWN
        Notify(incidents_.Resolve(report.agent_name(), received));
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
    ServiceState& service_state = found->second;
    service_state.last = result;
    service_state.durations.Observe(absl::ToDoubleSeconds(result.latency));
    SloBucket& bucket = service_state.buckets[MinuteOf(at)];
    ++(result.passed ? bucket.passed : bucket.failed);
    Notify(incidents_.OnResult(service, result.passed, result.error, at));
    for (const BurnRule& rule : kBurnRules) CheckBurn(service_state, rule, at);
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
            const absl::Duration quiet = absl::Trunc(now - agent.received, absl::Seconds(1));
            Notify(incidents_.Open(name, absl::StrCat("no report for ", absl::FormatDuration(quiet)), now));
        }
    }
    for (auto& [name, service] : services_) {
        DropOldBuckets(service, now);
        // failures leave the windows with time, not only when a result arrives
        for (const BurnRule& rule : kBurnRules) CheckBurn(service, rule, now);
    }
}

void CollectorCore::CheckDisk(const dhm::HealthReport& report, absl::Time at) {
    const std::string subject = DiskSubject(report.agent_name());
    const double used = report.disk_used_percent();
    const double limit = incidents_.IsOpen(subject) ? kDiskClearPercent : kDiskFullPercent;
    Notify(incidents_.OnResult(subject, used < limit,
                               absl::StrCat("disk ", used, "% used"), at));
}

void CollectorCore::CheckBurn(const ServiceState& service, const BurnRule& rule, absl::Time now) {
    const std::string subject = BurnSubject(service.config.name, rule);
    const int failed = Count(service, now, rule.long_span).failed;
    const double budget = Budget(service);
    // at least 2 checks long, so a slow check always has a result in it
    const auto short_rate =
        BurnRate(service, now, std::max(rule.short_span, 2 * service.config.interval));
    // a 100% target has no budget, so any failure in both windows is a burn, but none is not
    if (failed > 0 && failed >= rule.share * budget - kRounding && short_rate &&
        *short_rate >= rule.burn_rate - kRounding) {
        Notify(incidents_.Open(subject,
                               absl::StrCat(failed, " failed checks in the last ",
                                            absl::FormatDuration(rule.long_span),
                                            ", the budget is ", budget),
                               now));
    } else {
        Notify(incidents_.Resolve(subject, now));
    }
}

CollectorCore::SloBucket CollectorCore::Count(const ServiceState& service, absl::Time now,
                                              absl::Duration span) {
    SloBucket total;
    for (const auto& [minute, bucket] : service.buckets) {
        if (!InSpan(minute, now, span)) continue;
        total.passed += bucket.passed;
        total.failed += bucket.failed;
    }
    return total;
}

double CollectorCore::Budget(const ServiceState& service) const {
    return (100 - service.config.slo_target) *
           absl::FDivDuration(slo_window_, service.config.interval) / 100;
}

std::optional<double> CollectorCore::BurnRate(const ServiceState& service, absl::Time now,
                                              absl::Duration span) {
    const auto [passed, failed] = Count(service, now, span);
    if (passed + failed == 0) return std::nullopt;
    return Over(static_cast<double>(failed) / (passed + failed), 1 - service.config.slo_target / 100);
}

void CollectorCore::Notify(const std::optional<Alert>& alert) const {
    if (alert && notifier_) notifier_->Send(*alert);
}

void CollectorCore::DropOldBuckets(ServiceState& service, absl::Time now) {
    std::erase_if(service.buckets, [&](const auto& bucket) { return !InSpan(bucket.first, now, slo_window_); });
}

void CollectorCore::FillSlo(const ServiceState& service, absl::Time now, dhm::ServiceStatus& entry) const {
    const auto [passed, failed] = Count(service, now, slo_window_);
    if (passed + failed > 0) entry.set_uptime_percent(100.0 * passed / (passed + failed));
    entry.set_budget_remaining_percent(100 * (1 - Over(failed, Budget(service))));
    if (const auto rate = BurnRate(service, now, absl::Hours(1))) entry.set_burn_rate_1h(*rate);
    if (const auto rate = BurnRate(service, now, absl::Hours(6))) entry.set_burn_rate_6h(*rate);
}

dhm::ClusterStatus CollectorCore::GetStatus(absl::Time now) const {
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
        entry->set_incident_open(incidents_.IsOpen(name));
        FillSlo(service, now, *entry);
        if (service.last) {
            entry->set_last_check_passed(service.last->passed);
            entry->set_last_latency_ms(absl::ToInt64Milliseconds(service.last->latency));
            entry->set_last_error(service.last->error);
        }
    }
    return status;
}

bool CollectorCore::KnowsSubject(const std::string& subject) const {
    for (const auto& [name, agent] : agents_) {
        if (subject == name || subject == DiskSubject(name)) return true;
    }
    for (const auto& [name, service] : services_) {
        if (subject == name) return true;
        for (const BurnRule& rule : kBurnRules) {
            if (subject == BurnSubject(name, rule)) return true;
        }
    }
    return false;
}

// the file is {"services": {"<name>": {"<minute>": [passed, failed]}},
//              "incidents": {"<subject>": <Unix seconds it opened>}}
absl::Status CollectorCore::SaveSlo(const std::string& path) const {
    nlohmann::json services = nlohmann::json::object();
    nlohmann::json incidents = nlohmann::json::object();
    {
        const std::lock_guard lock(mutex_);
        for (const auto& [subject, opened] : incidents_.OpenIncidents()) {
            incidents[subject] = absl::ToUnixSeconds(opened);
        }
        for (const auto& [name, service] : services_) {
            nlohmann::json minutes = nlohmann::json::object();
            for (const auto& [minute, bucket] : service.buckets) {
                minutes[std::to_string(minute)] = {bucket.passed, bucket.failed};
            }
            services[name] = minutes;
        }
    }
    const std::string temporary = path + ".tmp";
    {
        std::ofstream out(temporary, std::ios::trunc);
        out << nlohmann::json{{"services", services}, {"incidents", incidents}}.dump();
        if (!out.flush()) {
            return absl::InternalError(absl::StrCat("could not write ", temporary));
        }
    }
    std::error_code error;
    std::filesystem::rename(temporary, path, error);
    if (error) {
        return absl::InternalError(absl::StrCat("could not rename ", temporary, " to ", path, ": ",
                                                error.message()));
    }
    return absl::OkStatus();
}

absl::Status CollectorCore::LoadSlo(const std::string& path, absl::Time now) {
    if (!std::filesystem::exists(path)) return absl::OkStatus();
    const auto broken = [&](std::string_view why) {
        return absl::InvalidArgumentError(absl::StrCat("SLO file ", path, ": ", why));
    };
    std::ifstream in(path);
    std::stringstream text;
    text << in.rdbuf();
    if (!in) return broken("could not be read");

    std::map<std::string, std::map<std::int64_t, SloBucket>> loaded;
    std::map<std::string, absl::Time> incidents;
    try {
        const auto file = nlohmann::json::parse(text.str());
        // a file saved before incidents were kept has none
        const auto saved = file.value("incidents", nlohmann::json::object());
        for (const auto& [subject, opened] : saved.items()) {
            incidents[subject] = absl::FromUnixSeconds(opened.get<std::int64_t>());
        }
        for (const auto& [name, minutes] : file.at("services").items()) {
            for (const auto& [minute, counts] : minutes.items()) {
                if (counts.size() != 2) return broken("bad bucket counts");
                const int passed = counts.at(0).get<int>(), failed = counts.at(1).get<int>();
                if (passed < 0 || failed < 0) return broken("bad bucket counts");
                loaded[name][std::stoll(minute)] = {passed, failed};
            }
        }
    } catch (const std::exception& error) {
        return broken(error.what());
    }

    const std::lock_guard lock(mutex_);
    for (auto& [name, buckets] : loaded) {
        // a service that has left the config has nothing to show its history in
        const auto service = services_.find(name);
        if (service == services_.end()) continue;
        service->second.buckets = std::move(buckets);
        DropOldBuckets(service->second, now);
    }
    for (const auto& [subject, opened] : incidents) {
        // an incident of something that has left the config could never resolve
        if (KnowsSubject(subject)) incidents_.Restore(subject, opened);
    }
    return absl::OkStatus();
}
