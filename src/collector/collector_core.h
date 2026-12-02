#pragma once

#include <map>
#include <mutex>
#include <optional>
#include <string>

#include <absl/status/status.h>
#include <absl/time/time.h>

#include "config.h"
#include "monitor.pb.h"

// what the collector knows and decides, with no gRPC in it so tests can feed it reports
class CollectorCore {
public:
    explicit CollectorCore(const Config& config) {
        for (const auto& name : config.agents) {
            agents_[name];
        }
    }

    // `received` is when the collector got the report. InvalidArgument, with the reason,
    // when the report is malformed
    absl::Status OnReport(const dhm::HealthReport& report, absl::Time received);

    // moves agents that have gone quiet to DOWN, called about once a second with the time now
    void Tick(absl::Time now);

    dhm::ClusterStatus GetStatus() const;

private:
    struct Agent {
        std::optional<dhm::HealthReport> latest;
        absl::Time received;
        dhm::AgentState state = dhm::AGENT_STATE_UNKNOWN;
        int on_time_streak = 0;  // on-time reports in a row since the agent went DOWN
    };

    absl::Status Validate(const dhm::HealthReport& report) const;

    mutable std::mutex mutex_;  // guards agents_, as gRPC calls in on several threads
    std::map<std::string, Agent> agents_;  // every configured agent, whether heard from or not
};
