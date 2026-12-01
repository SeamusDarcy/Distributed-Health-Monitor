#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>

#include <absl/random/random.h>
#include <absl/time/time.h>

#include "report_builder.h"
#include "transport.h"

class AgentCore {
public:
    AgentCore(ReportBuilder builder, absl::Duration interval, Transport& transport)
        : builder_(std::move(builder)), interval_(interval), transport_(transport) {}

    static constexpr std::size_t kBufferSize = 30;

    // call often; samples a report when one is due, and sends unsent ones unless backing off
    void Tick(absl::Time now);

private:
    static constexpr absl::Duration kFirstRetryDelay = absl::Seconds(1);

    void Sample(absl::Time now);
    void SendBuffered(absl::Time now);

    ReportBuilder builder_;
    absl::Duration interval_;
    Transport& transport_;
    std::uint64_t seq_ = 0;
    std::deque<dhm::HealthReport> unsent_;  // oldest at the front
    absl::Duration retry_delay_ = kFirstRetryDelay;
    absl::Time retry_at_ = absl::InfinitePast();
    absl::BitGen random_;
    absl::Time next_sample_ = absl::InfinitePast();
};
