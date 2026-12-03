#pragma once

#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

#include "absl/time/time.h"

#include "check.h"
#include "config.h"

// Runs each service's check on its own interval, on a fixed pool of workers, so a slow check
// only holds up its own worker. Starts on construction and stops (waiting for running checks)
// on destruction.
class Scheduler {
public:
    using RunCheck = std::function<CheckResult(const Service&)>;
    // called on a worker thread, with the time the check finished
    using OnResult = std::function<void(const Service&, const CheckResult&, absl::Time)>;

    static constexpr int kWorkers = 4;

    Scheduler(std::vector<Service> services, RunCheck run_check, OnResult on_result);

private:
    void SchedulerLoop(std::stop_token stop);
    void WorkerLoop(std::stop_token stop);

    const std::vector<Service> services_;
    const RunCheck run_check_;
    const OnResult on_result_;

    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::deque<size_t> queue_;     // indexes of services waiting for a worker
    std::vector<bool> running_;    // queued or running, so a slow service never piles up runs

    // last, so the threads stop before anything they use is destroyed
    std::jthread scheduler_;
    std::vector<std::jthread> workers_;
};
