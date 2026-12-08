#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "absl/status/status.h"
#include "absl/time/time.h"
#include <prometheus/histogram.h>
#include <prometheus/metric_family.h>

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

    // everything the metrics endpoint serves, with `now` as for GetStatus
    std::vector<prometheus::MetricFamily> Metrics(absl::Time now) const;

    // writes the SLO buckets and the open incidents to a temporary file and renames it over
    // `path`, so a crash mid-save leaves the old file whole
    absl::Status SaveSlo(const std::string& path) const;

    // reads the buckets saved in `path`, dropping those that have left the window at `now`, and
    // reopens the saved incidents without alerting again. A missing file is fine (empty
    // history), a file that can't be read or parsed is an error naming it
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
        // seconds each check took, in buckets from 5ms to 10s
        prometheus::Histogram durations{prometheus::Histogram::BucketBoundaries{
            0.005, 0.01, 0.025, 0.05, 0.1, 0.25, 0.5, 1, 2.5, 5, 10}};
    };

    struct Rejection {
        std::string reason;  // a fixed word, counted in the metrics
        std::string message;
    };

    // a burn incident opens when the failures in the long span reach `share` of the window's
    // budget and the burn rate over the short span is at least `burn_rate`, and resolves as soon
    // as either is below its line
    struct BurnRule {
        const char* name;  // ends the incident's subject, as in "web fast burn"
        absl::Duration long_span;
        double share;
        double burn_rate;
        absl::Duration short_span;
    };
    // the two paging rules of Google's SRE Workbook
    static constexpr BurnRule kBurnRules[] = {
        {"fast burn", absl::Hours(1), 0.02, 14.4, absl::Minutes(5)},
        {"slow burn", absl::Hours(6), 0.05, 6, absl::Minutes(30)},
    };

    // incident subjects, shared by the alerts and the metrics
    static std::string DiskSubject(const std::string& agent) { return agent + " disk"; }
    static std::string BurnSubject(const std::string& service, const BurnRule& rule) {
        return service + " " + rule.name;
    }
    // whether the subject belongs to an agent or service in the config
    bool KnowsSubject(const std::string& subject) const;
    // the results in the buckets still inside `span`
    static SloBucket Count(const ServiceState& service, absl::Time now, absl::Duration span);
    // how many checks the service may fail in one window
    double Budget(const ServiceState& service) const;
    // the failure ratio in `span` over the ratio the target allows, none with no results in it
    static std::optional<double> BurnRate(const ServiceState& service, absl::Time now,
                                          absl::Duration span);
    // opens or resolves the incident for a machine's disk
    void CheckDisk(const dhm::HealthReport& report, absl::Time at);
    // opens or resolves the service's incident for one burn rule
    void CheckBurn(const ServiceState& service, const BurnRule& rule, absl::Time now);
    // sends the alert, if there is one
    void Notify(const std::optional<Alert>& alert) const;
    void DropOldBuckets(ServiceState& service, absl::Time now);
    void FillSlo(const ServiceState& service, absl::Time now, dhm::ServiceStatus& entry) const;
    std::optional<Rejection> Validate(const dhm::HealthReport& report) const;

    mutable std::mutex mutex_;  // guards agents_ and services_, as gRPC calls in on several threads
    std::map<std::string, Agent> agents_;  // every configured agent, whether heard from or not
    std::map<std::string, ServiceState> services_;  // every configured service, checked or not
    IncidentTracker incidents_;  // guarded by mutex_
    // by reason, guarded by mutex_. Every reason starts at 0, so each is exported from the start
    std::map<std::string, int> rejected_{{"empty_name", 0},        {"unknown_agent", 0},
                                         {"cpu_percent", 0},       {"mem_used_percent", 0},
                                         {"disk_used_percent", 0}, {"interval_ms", 0}};
    Notifier* const notifier_;   // called with mutex_ held, so Send must only queue
    absl::Duration slo_window_;
};
