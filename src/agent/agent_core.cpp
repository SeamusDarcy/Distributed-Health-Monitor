#include "agent_core.h"

#include <iostream>

void AgentCore::Tick(absl::Time now) {
    // a wait longer than the interval means the clock was set back, so sample now
    if (now < next_sample_ && next_sample_ - now <= interval_) {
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
    unsent_.push_back(*std::move(report));
    if (unsent_.size() > kBufferSize) {
        unsent_.pop_front();
    }
    SendBuffered();
}

void AgentCore::SendBuffered() {
    while (!unsent_.empty()) {
        const std::uint64_t seq = unsent_.front().seq();
        const absl::Status status = transport_.Send(unsent_.front());
        if (!status.ok()) {
            std::cerr << "could not send report " << seq << ": " << status << "\n";
            return;
        }
        std::cout << "report " << seq << " acknowledged" << std::endl;
        unsent_.pop_front();
    }
}
