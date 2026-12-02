#include <atomic>
#include <condition_variable>
#include <future>
#include <map>
#include <mutex>

#include <gtest/gtest.h>

#include "collector/scheduler.h"

namespace {

Service MakeService(const std::string& name, absl::Duration interval) {
    Service service;
    service.name = name;
    service.type = "tcp";
    service.interval = interval;
    return service;
}

// counts results per service and lets a test wait for a count, with no sleeps
class Results {
public:
    void Add(const Service& service) {
        std::lock_guard lock(mutex_);
        ++counts_[service.name];
        changed_.notify_all();
    }

    bool WaitFor(const std::string& name, int count) {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, std::chrono::seconds(5), [&] { return counts_[name] >= count; });
    }

    int Count(const std::string& name) {
        std::lock_guard lock(mutex_);
        return counts_[name];
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    std::map<std::string, int> counts_;
};

}  // namespace

TEST(Scheduler, RunsEachServiceRepeatedlyOnItsOwnInterval) {
    Results results;
    Scheduler scheduler(
        {MakeService("a", absl::Milliseconds(10)), MakeService("b", absl::Milliseconds(10))},
        [](const Service&) { return CheckResult{.passed = true}; },
        [&](const Service& service, const CheckResult&, absl::Time) { results.Add(service); });

    EXPECT_TRUE(results.WaitFor("a", 3));
    EXPECT_TRUE(results.WaitFor("b", 3));
}

TEST(Scheduler, ASlowCheckDoesNotDelayOthers) {
    Results results;
    std::promise<void> release_slow;
    auto released = release_slow.get_future().share();
    {
        Scheduler scheduler(
            {MakeService("slow", absl::Milliseconds(10)), MakeService("fast", absl::Milliseconds(10))},
            [&](const Service& service) {
                if (service.name == "slow") released.wait();
                return CheckResult{.passed = true};
            },
            [&](const Service& service, const CheckResult&, absl::Time) { results.Add(service); });

        EXPECT_TRUE(results.WaitFor("fast", 3));
        EXPECT_EQ(results.Count("slow"), 0);
        release_slow.set_value();  // lets the destructor finish
    }
}

TEST(Scheduler, ServiceNeverRunsTwiceAtOnce) {
    std::atomic<int> running = 0;
    std::atomic<int> most = 0;
    Results results;
    Scheduler scheduler(
        {MakeService("a", absl::Milliseconds(1))},
        [&](const Service&) {
            most = std::max(most.load(), ++running);
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            --running;
            return CheckResult{.passed = true};
        },
        [&](const Service& service, const CheckResult&, absl::Time) { results.Add(service); });

    EXPECT_TRUE(results.WaitFor("a", 3));
    EXPECT_EQ(most, 1);
}
