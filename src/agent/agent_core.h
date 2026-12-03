#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>

#include "absl/random/random.h"
#include "absl/time/time.h"

#include "report_builder.h"
#include "transport.h"

class AgentCore {
public:
    AgentCore(ReportBuilder builder, absl::Duration interval, Transport& transport)
        : builder_(std::move(builder)), interval_(interval), transport_(transport) {}

    static constexpr std::size_t kBufferSize = 30;

    // sending can block, so call these often, each from its own thread
    // makes a report when one is due
    void SampleTick(absl::Time now);
    // sends the unsent reports unless backing off
    void SendTick(absl::Time now);

private:
    static constexpr absl::Duration kFirstRetryDelay = absl::Seconds(1);

    void SendBuffered();
    std::optional<dhm::HealthReport> OldestUnsent();

    ReportBuilder builder_;
    absl::Duration interval_;
    Transport& transport_;
    std::uint64_t seq_ = 0;
    std::mutex mutex_;  // guards unsent_, the only thing both threads use
    std::deque<dhm::HealthReport> unsent_;  // oldest at the front
    absl::Duration retry_delay_ = kFirstRetryDelay;
    absl::Time retry_at_ = absl::InfinitePast();
    std::optional<absl::Duration> new_wait_;  // set by a failed send, not yet started
    absl::BitGen random_;
    absl::Time next_sample_ = absl::InfinitePast();
};
