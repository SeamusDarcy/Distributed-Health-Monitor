#include "agent_core.h"

#include <algorithm>
#include <iostream>

namespace {

// a wait longer than the longest one possible means the clock was set back, so it's over
bool IsWaiting(absl::Time now, absl::Time until, absl::Duration longest) {
    return now < until && until - now <= longest;
}

}  // namespace

void AgentCore::Tick(absl::Time now) {
    if (!IsWaiting(now, next_sample_, interval_)) {
        Sample(now);
    }
    // jitter can make a retry wait up to 20% longer than the interval
    if (!IsWaiting(now, retry_at_, interval_ * 1.2)) {
        SendBuffered(now);
    }
}

void AgentCore::Sample(absl::Time now) {
    // timed from when the sample was due, so late ticks don't push reports later
    next_sample_ += interval_;
    // first sample, or the clock jumped: start the schedule again from now
    if (next_sample_ <= now || next_sample_ - now > interval_) {
        next_sample_ = now + interval_;
    }

    auto report = builder_.Build(now);
    if (!report.ok()) {
        std::cerr << "could not read metrics: " << report.status() << "\n";
        return;
    }
    report->set_seq(++seq_);
    unsent_.push_back(*std::move(report));
    if (unsent_.size() > kBufferSize) {
        unsent_.pop_front();
    }
}

void AgentCore::SendBuffered(absl::Time now) {
    while (!unsent_.empty()) {
        const std::uint64_t seq = unsent_.front().seq();
        const absl::Status status = transport_.Send(unsent_.front());
        if (!status.ok()) {
            // random, so agents that lost the collector together don't all retry together
            const absl::Duration wait = retry_delay_ * absl::Uniform(random_, 0.8, 1.2);
            retry_delay_ = std::min(retry_delay_ * 2, interval_);
            retry_at_ = now + wait;
            std::cerr << "could not send report " << seq << ", retrying in " << wait << ": "
                      << status << "\n";
            return;
        }
        std::cout << "report " << seq << " acknowledged" << std::endl;
        retry_delay_ = kFirstRetryDelay;
        unsent_.pop_front();
    }
}
