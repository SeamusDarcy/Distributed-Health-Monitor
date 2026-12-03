#pragma once

#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "absl/time/time.h"

#include "alert.h"

// Posts alerts to ntfy from one thread, so a slow or offline network never holds up a check
// or a report. A failed post is retried after each wait in `retry_waits`, then dropped.
class NtfySender final : public Notifier {
public:
    static std::vector<absl::Duration> DefaultWaits() {
        return {absl::Seconds(1), absl::Seconds(5), absl::Seconds(30)};
    }

    NtfySender(std::string url, std::string topic,
               std::vector<absl::Duration> retry_waits = DefaultWaits());

    // only queues the alert
    void Send(const Alert& alert) override;

private:
    void Run(std::stop_token stop);
    bool Post(const Alert& alert) const;

    const std::string endpoint_;
    const std::vector<absl::Duration> retry_waits_;

    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::deque<Alert> queue_;

    std::jthread thread_;  // last, so it stops before anything it uses is destroyed
};
