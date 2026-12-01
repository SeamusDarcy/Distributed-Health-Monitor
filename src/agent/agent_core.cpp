#include "agent_core.h"

#include <algorithm>
#include <iostream>

namespace {

// a wait longer than the longest one possible means the clock was set back, so it's over
bool IsWaiting(absl::Time now, absl::Time until, absl::Duration longest) {
    return now < until && until - now <= longest;
}

}  // namespace

void AgentCore::SampleTick(absl::Time now) {
    if (IsWaiting(now, next_sample_, interval_)) {
        return;
    }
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
    const std::lock_guard lock(mutex_);
    unsent_.push_back(*std::move(report));
    if (unsent_.size() > kBufferSize) {
        unsent_.pop_front();
    }
}

void AgentCore::SendTick(absl::Time now) {
    // a send can take seconds to fail, so the wait starts on the next tick, not when it was sent
    if (new_wait_) {
        retry_at_ = now + *new_wait_;
        new_wait_.reset();
    }
    // jitter can make a retry wait up to 20% longer than the interval
    if (!IsWaiting(now, retry_at_, interval_ * 1.2)) {
        SendBuffered();
    }
}

void AgentCore::SendBuffered() {
    while (const auto report = OldestUnsent()) {
        const std::uint64_t seq = report->seq();
        const absl::Status status = transport_.Send(*report);
        if (!status.ok()) {
            // random, so agents that lost the collector together don't all retry together
            const absl::Duration wait = retry_delay_ * absl::Uniform(random_, 0.8, 1.2);
            retry_delay_ = std::min(retry_delay_ * 2, interval_);
            new_wait_ = wait;
            std::cerr << "could not send report " << seq << ", retrying in " << wait << ": "
                      << status << "\n";
            return;
        }
        std::cout << "report " << seq << " acknowledged" << std::endl;
        retry_delay_ = kFirstRetryDelay;

        const std::lock_guard lock(mutex_);
        // a full buffer may have dropped this report while it was being sent
        if (!unsent_.empty() && unsent_.front().seq() == seq) {
            unsent_.pop_front();
        }
    }
}

// a copy, so the lock isn't held while sending
std::optional<dhm::HealthReport> AgentCore::OldestUnsent() {
    const std::lock_guard lock(mutex_);
    if (unsent_.empty()) {
        return std::nullopt;
    }
    return unsent_.front();
}
