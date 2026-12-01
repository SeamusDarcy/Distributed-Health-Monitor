#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>

#include <absl/time/time.h>

#include "report_builder.h"
#include "transport.h"

class AgentCore {
public:
    AgentCore(ReportBuilder builder, absl::Duration interval, Transport& transport)
        : builder_(std::move(builder)), interval_(interval), transport_(transport) {}

    static constexpr std::size_t kBufferSize = 30;

    // call often; when a report is due, samples it and sends every unsent one
    void Tick(absl::Time now);

private:
    void SendBuffered();

    ReportBuilder builder_;
    absl::Duration interval_;
    Transport& transport_;
    std::uint64_t seq_ = 0;
    std::deque<dhm::HealthReport> unsent_;  // oldest at the front
    absl::Time next_sample_ = absl::InfinitePast();
};
