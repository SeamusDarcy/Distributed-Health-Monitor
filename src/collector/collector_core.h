#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>

#include <absl/status/status.h>
#include <absl/time/time.h>

#include "alert.h"
#include "check.h"
#include "config.h"
#include "incident_tracker.h"
#include "monitor.pb.h"

// what the collector knows and decides, with no gRPC in it so tests can feed it reports
class CollectorCore {
public:
    // `notifier` gets the alerts and must outlive the core, none means no alerts are sent
    explicit CollectorCore(const Config& config, Notifier* notifier = nullptr)
        : notifier_(notifier) {
        for (const auto& name : config.agents) {
            agents_[name];
        }
        for (const auto& service : config.services) {
            services_[service.name].config = service;
        }
        slo_window_ = config.slo_window;
    }

    // `received` is when the collector got the report. InvalidArgument, with the reason,
    // when the report is malformed
    absl::Status OnReport(const dhm::HealthReport& report, absl::Time received);

    // NotFound when the service isn't in the config. `at` is when the check finished
    absl::Status OnCheckResult(const std::string& service, const CheckResult& result, absl::Time at);

    // moves agents that have gone quiet to DOWN and drops SLO buckets that left the window,
    // called about once a second with the time now
    void Tick(absl::Time now);

    // `now` is the time the SLO numbers are worked out for
    dhm::ClusterStatus GetStatus(absl::Time now) const;

    // writes the SLO buckets to a temporary file and renames it over `path`, so a crash
    // mid-save leaves the old file whole
    absl::Status SaveSlo(const std::string& path) const;

    // reads the buckets saved in `path`, dropping those that have left the window at `now`.
    // A missing file is fine (empty history), a file that can't be read or parsed is an error
    // naming it
    absl::Status LoadSlo(const std::string& path, absl::Time now);

private:
    struct Agent {
        std::optional<dhm::HealthReport> latest;
        absl::Time received;
        dhm::AgentState state = dhm::AGENT_STATE_UNKNOWN;
        int on_time_streak = 0;  // on-time reports in a row since the agent went DOWN
    };

    // the results of one service in one minute
    struct SloBucket {
        int passed = 0;
        int failed = 0;
    };

    struct ServiceState {
        Service config;
        std::optional<CheckResult> last;  // none until the first check finishes
        std::map<std::int64_t, SloBucket> buckets;  // by minute since the Unix epoch
    };

    // the results in the buckets still inside `span`
    static SloBucket Count(const ServiceState& service, absl::Time now, absl::Duration span);
    // how many checks the service may fail in one window
    double Budget(const ServiceState& service) const;
    // opens or resolves the incident for a machine's disk
    void CheckDisk(const dhm::HealthReport& report, absl::Time at);
    // opens or resolves the incident for a service using up its budget quickly
    void CheckFastBurn(const ServiceState& service, absl::Time now);
    // sends the alert, if there is one
    void Notify(const std::optional<Alert>& alert) const;
    void DropOldBuckets(ServiceState& service, absl::Time now);
    void FillSlo(const ServiceState& service, absl::Time now, dhm::ServiceStatus& entry) const;
    absl::Status Validate(const dhm::HealthReport& report) const;

    mutable std::mutex mutex_;  // guards agents_ and services_, as gRPC calls in on several threads
    std::map<std::string, Agent> agents_;  // every configured agent, whether heard from or not
    std::map<std::string, ServiceState> services_;  // every configured service, checked or not
    IncidentTracker incidents_;  // guarded by mutex_
    Notifier* const notifier_;   // called with mutex_ held, so Send must only queue
    absl::Duration slo_window_;
};
