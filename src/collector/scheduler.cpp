#include "scheduler.h"

#include <algorithm>

Scheduler::Scheduler(std::vector<Service> services, RunCheck run_check, OnResult on_result)
    : services_(std::move(services)),
      run_check_(std::move(run_check)),
      on_result_(std::move(on_result)),
      running_(services_.size(), false) {
    for (int i = 0; i < kWorkers; ++i) {
        workers_.emplace_back([this](std::stop_token stop) { WorkerLoop(stop); });
    }
    scheduler_ = std::jthread([this](std::stop_token stop) { SchedulerLoop(stop); });
}

void Scheduler::SchedulerLoop(std::stop_token stop) {
    using Clock = std::chrono::steady_clock;
    std::vector<Clock::time_point> next_due(services_.size(), Clock::now());

    std::unique_lock lock(mutex_);
    while (!stop.stop_requested()) {
        const auto now = Clock::now();
        for (size_t i = 0; i < services_.size(); ++i) {
            if (next_due[i] > now) continue;
            next_due[i] += absl::ToChronoMilliseconds(services_[i].interval);
            if (running_[i]) continue;  // still busy, skip this round
            running_[i] = true;
            queue_.push_back(i);
            wake_.notify_one();
        }
        if (services_.empty()) {
            wake_.wait(lock, stop, [] { return false; });
        } else {
            wake_.wait_until(lock, stop, *std::ranges::min_element(next_due), [] { return false; });
        }
    }
}

void Scheduler::WorkerLoop(std::stop_token stop) {
    std::unique_lock lock(mutex_);
    while (wake_.wait(lock, stop, [this] { return !queue_.empty(); })) {
        const size_t index = queue_.front();
        queue_.pop_front();

        lock.unlock();
        const CheckResult result = run_check_(services_[index]);
        on_result_(services_[index], result, absl::Now());
        lock.lock();

        running_[index] = false;
    }
}
