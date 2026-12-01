#pragma once

#include <cstdint>

#include <absl/time/time.h>

#include "report_builder.h"
#include "transport.h"

class AgentCore {
public:
    AgentCore(ReportBuilder builder, absl::Duration interval, Transport& transport)
        : builder_(std::move(builder)), interval_(interval), transport_(transport) {}

    // call often; samples and sends a report when one is due
    void Tick(absl::Time now);

private:
    ReportBuilder builder_;
    absl::Duration interval_;
    Transport& transport_;
    std::uint64_t seq_ = 0;
    absl::Time next_sample_ = absl::InfinitePast();
};
