#include <limits>
#include <thread>
#include <vector>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include "collector/collector_core.h"
#include "fixtures.h"

using testing::HasSubstr;

const absl::Time kNow = absl::FromUnixSeconds(1000);

// a report that passes every rule, with no CPU value as on a first sample
dhm::HealthReport ValidReport() {
    dhm::HealthReport report;
    report.set_agent_name("pi");
    report.set_seq(1);
    report.set_interval_ms(10000);
    report.set_mem_used_percent(40);
    report.set_disk_used_percent(60);
    return report;
}

class CollectorCoreTest : public testing::Test {
protected:
    // spelled out, as two bare strings in braces would be read as the start and end of a list
    CollectorCore core{Config{std::vector<std::string>{"pi", "laptop"}}};

    const absl::Time start = absl::FromUnixSeconds(1000);

    absl::Status Report(const dhm::HealthReport& report, double seconds = 0) {
        return core.OnReport(report, start + absl::Seconds(seconds));
    }

    // the status entry of one configured agent
    dhm::AgentStatus Agent(const std::string& name) {
        // kept in a variable, as a loop over a part of a temporary would use it after it's gone
        const auto status = core.GetStatus(kNow);
        for (const auto& agent : status.agents()) {
            if (agent.name() == name) {
                return agent;
            }
        }
        ADD_FAILURE() << "no agent " << name;
        return {};
    }
};

TEST_F(CollectorCoreTest, RejectsAnEmptyName) {
    auto report = ValidReport();
    report.set_agent_name("");

    const auto status = Report(report);

    EXPECT_EQ(status.code(), absl::StatusCode::kInvalidArgument);
    EXPECT_THAT(status.message(), HasSubstr("agent_name"));
}

TEST_F(CollectorCoreTest, RejectsAnUnknownNameAndSaysWhich) {
    auto report = ValidReport();
    report.set_agent_name("lapotp");

    const auto status = Report(report);

    EXPECT_EQ(status.code(), absl::StatusCode::kInvalidArgument);
    EXPECT_THAT(status.message(), HasSubstr("lapotp"));
}

TEST_F(CollectorCoreTest, PercentagesMustBeFromZeroToOneHundred) {
    using Setter = void (dhm::HealthReport::*)(double);
    const std::pair<const char*, Setter> fields[] = {
        {"cpu_percent", &dhm::HealthReport::set_cpu_percent},
        {"mem_used_percent", &dhm::HealthReport::set_mem_used_percent},
        {"disk_used_percent", &dhm::HealthReport::set_disk_used_percent}};
    for (const auto& [name, set] : fields) {
        for (const double ok : {0.0, 100.0}) {
            auto report = ValidReport();
            (report.*set)(ok);
            EXPECT_TRUE(Report(report).ok()) << name << " " << ok;
        }
        for (const double bad : {-0.1, 100.1, std::numeric_limits<double>::quiet_NaN()}) {
            auto report = ValidReport();
            (report.*set)(bad);
            const auto status = Report(report);
            EXPECT_EQ(status.code(), absl::StatusCode::kInvalidArgument) << name << " " << bad;
            EXPECT_THAT(status.message(), HasSubstr(name));
        }
    }
}

TEST_F(CollectorCoreTest, IntervalMustBeOneSecondToFiveMinutes) {
    for (const int ok : {1000, 300000}) {
        auto report = ValidReport();
        report.set_interval_ms(ok);
        EXPECT_TRUE(Report(report).ok()) << ok;
    }
    for (const int bad : {999, 300001}) {
        auto report = ValidReport();
        report.set_interval_ms(bad);
        const auto status = Report(report);
        EXPECT_EQ(status.code(), absl::StatusCode::kInvalidArgument) << bad;
        EXPECT_THAT(status.message(), HasSubstr("interval_ms"));
    }
}

TEST_F(CollectorCoreTest, AgentNeverHeardFromIsListedWithNothingToShow) {
    const auto status = core.GetStatus(kNow);

    ASSERT_EQ(status.agents_size(), 2);
    for (const auto& agent : status.agents()) {
        EXPECT_FALSE(agent.has_last_seen_ms()) << agent.name();
        EXPECT_FALSE(agent.has_latest_report()) << agent.name();
        EXPECT_EQ(agent.state(), dhm::AGENT_STATE_UNKNOWN) << agent.name();
    }
}

TEST_F(CollectorCoreTest, FirstReportMakesAnAgentUpAndOnlyAHeardOneGoesDown) {
    Report(ValidReport());
    EXPECT_EQ(Agent("pi").state(), dhm::AGENT_STATE_UP);

    core.Tick(start + absl::Hours(1));

    EXPECT_EQ(Agent("laptop").state(), dhm::AGENT_STATE_UNKNOWN);
    EXPECT_EQ(Agent("pi").state(), dhm::AGENT_STATE_DOWN);
}

TEST_F(CollectorCoreTest, DownUsesTheLastIntervalAndTheReceiveTimeNotTheSendTime) {
    auto first = ValidReport();
    first.set_interval_ms(10000);
    Report(first, 0);
    auto second = ValidReport();
    second.set_seq(2);
    second.set_interval_ms(2000);
    second.set_sent_at_ms(1);  // a send time far in the past must not count
    Report(second, 1);

    core.Tick(start + absl::Seconds(1 + 6) - absl::Milliseconds(1));
    EXPECT_EQ(Agent("pi").state(), dhm::AGENT_STATE_UP);

    core.Tick(start + absl::Seconds(1 + 6));
    EXPECT_EQ(Agent("pi").state(), dhm::AGENT_STATE_DOWN);
}

TEST_F(CollectorCoreTest, DownAgentNeedsTwoOnTimeReportsInARowToBeUp) {
    auto report = ValidReport();  // 10s interval, so late is 30s or more after the last report
    Report(report, 0);
    core.Tick(start + absl::Seconds(30));
    ASSERT_EQ(Agent("pi").state(), dhm::AGENT_STATE_DOWN);

    report.set_seq(2);
    Report(report, 100);
    EXPECT_EQ(Agent("pi").state(), dhm::AGENT_STATE_DOWN);

    report.set_seq(3);
    Report(report, 130);  // late again, so the count starts over
    EXPECT_EQ(Agent("pi").state(), dhm::AGENT_STATE_DOWN);

    report.set_seq(4);
    Report(report, 139.999);
    EXPECT_EQ(Agent("pi").state(), dhm::AGENT_STATE_UP);
}

TEST_F(CollectorCoreTest, EachAgentGoesDownOnItsOwnInterval) {
    auto pi = ValidReport();
    pi.set_interval_ms(2000);
    auto laptop = ValidReport();
    laptop.set_agent_name("laptop");
    laptop.set_interval_ms(10000);
    Report(pi);
    Report(laptop);

    core.Tick(start + absl::Seconds(6));

    EXPECT_EQ(Agent("pi").state(), dhm::AGENT_STATE_DOWN);
    EXPECT_EQ(Agent("laptop").state(), dhm::AGENT_STATE_UP);
}

TEST_F(CollectorCoreTest, KeepsTheLatestReportAndWhenItArrived) {
    auto first = ValidReport();
    first.set_mem_used_percent(10);
    auto second = ValidReport();
    second.set_seq(2);
    second.set_mem_used_percent(20);
    Report(first, 5);
    Report(second, 15);

    const auto pi = Agent("pi");

    EXPECT_EQ(pi.latest_report().seq(), 2);
    EXPECT_DOUBLE_EQ(pi.latest_report().mem_used_percent(), 20);
    EXPECT_EQ(pi.last_seen_ms(), 1015000);
}

TEST_F(CollectorCoreTest, AgentsAreKeptApart) {
    auto from_laptop = ValidReport();
    from_laptop.set_agent_name("laptop");
    Report(ValidReport());
    Report(from_laptop, 3);

    EXPECT_EQ(Agent("pi").last_seen_ms(), 1000000);
    EXPECT_EQ(Agent("laptop").last_seen_ms(), 1003000);
}

TEST_F(CollectorCoreTest, RejectedReportLeavesTheStatusUnchanged) {
    Report(ValidReport(), 5);
    const auto before = core.GetStatus(kNow).SerializeAsString();
    auto bad = ValidReport();
    bad.set_seq(2);
    bad.set_mem_used_percent(101);
    auto unknown = ValidReport();
    unknown.set_agent_name("lapotp");

    EXPECT_FALSE(Report(bad, 15).ok());
    EXPECT_FALSE(Report(unknown, 15).ok());

    EXPECT_EQ(core.GetStatus(kNow).SerializeAsString(), before);
    EXPECT_FALSE(Agent("laptop").has_last_seen_ms());
}

// a report for the pi with this sequence number and memory use
dhm::HealthReport PiReport(std::uint64_t seq, double mem_used_percent) {
    auto report = ValidReport();
    report.set_seq(seq);
    report.set_mem_used_percent(mem_used_percent);
    return report;
}

TEST_F(CollectorCoreTest, DuplicateReportIsAcknowledgedButNotApplied) {
    Report(PiReport(10, 10), 5);

    EXPECT_TRUE(Report(PiReport(10, 99), 15).ok());

    EXPECT_DOUBLE_EQ(Agent("pi").latest_report().mem_used_percent(), 10);
    EXPECT_EQ(Agent("pi").last_seen_ms(), 1005000);
}

TEST_F(CollectorCoreTest, LateReportIsAcknowledgedButNotApplied) {
    Report(PiReport(10, 10), 5);

    EXPECT_TRUE(Report(PiReport(9, 99), 15).ok());

    EXPECT_EQ(Agent("pi").latest_report().seq(), 10);
    EXPECT_EQ(Agent("pi").last_seen_ms(), 1005000);
}

TEST_F(CollectorCoreTest, DropOfThirtyOrMoreIsARestart) {
    Report(PiReport(100, 10), 5);

    EXPECT_TRUE(Report(PiReport(71, 20), 15).ok());
    EXPECT_EQ(Agent("pi").latest_report().seq(), 100);
    EXPECT_TRUE(Report(PiReport(70, 30), 25).ok());
    EXPECT_EQ(Agent("pi").latest_report().seq(), 70);
    EXPECT_EQ(Agent("pi").last_seen_ms(), 1025000);
}

TEST_F(CollectorCoreTest, AgentStartingAgainAtOneIsAcceptedAtOnce) {
    Report(PiReport(5, 10), 5);

    EXPECT_TRUE(Report(PiReport(1, 20), 15).ok());

    EXPECT_EQ(Agent("pi").latest_report().seq(), 1);
    EXPECT_EQ(Agent("pi").last_seen_ms(), 1015000);
}

// can't prove the lock is right without a thread checker, but a missing one would likely crash
TEST_F(CollectorCoreTest, ManyThreadsCanReportAndReadAtOnce) {
    std::vector<std::jthread> threads;
    for (const char* name : {"pi", "laptop"}) {
        threads.emplace_back([this, name] {
            auto report = ValidReport();
            report.set_agent_name(name);
            for (int seq = 1; seq <= 2000; ++seq) {
                report.set_seq(seq);
                Report(report, seq);
            }
        });
        threads.emplace_back([this] {
            for (int i = 0; i < 2000; ++i) {
                core.GetStatus(kNow);
            }
        });
    }
    threads.clear();

    EXPECT_EQ(Agent("pi").latest_report().seq(), 2000);
    EXPECT_EQ(Agent("laptop").latest_report().seq(), 2000);
}

class CollectorCoreServicesTest : public testing::Test {
protected:
    static Service Tcp(const std::string& name, double slo_target) {
        Service service;
        service.name = name;
        service.type = "tcp";
        service.slo_target = slo_target;
        return service;
    }

    CollectorCore core{Config{.agents = {"pi"}, .services = {Tcp("ssh-pi", 99.5), Tcp("web", 99)}}};

    dhm::ServiceStatus Find(const std::string& name) {
        const auto status = core.GetStatus(kNow);
        for (const auto& service : status.services()) {
            if (service.name() == name) return service;
        }
        ADD_FAILURE() << "no service " << name;
        return {};
    }
};

TEST_F(CollectorCoreServicesTest, ServiceNotYetCheckedIsListedWithNoResult) {
    EXPECT_EQ(core.GetStatus(kNow).services_size(), 2);
    const auto service = Find("ssh-pi");

    EXPECT_EQ(service.type(), "tcp");
    EXPECT_EQ(service.slo_target_percent(), 99.5);
    EXPECT_FALSE(service.has_last_check_passed());
    EXPECT_FALSE(service.has_last_latency_ms());
    EXPECT_EQ(service.last_error(), "");
}

TEST_F(CollectorCoreServicesTest, LatestResultIsKeptPerService) {
    const absl::Time at = absl::FromUnixSeconds(1000);
    ASSERT_TRUE(core.OnCheckResult("ssh-pi", {.passed = true, .latency = absl::Milliseconds(12)}, at).ok());
    ASSERT_TRUE(core.OnCheckResult("web", {.passed = false, .error = "Connection refused"}, at).ok());

    EXPECT_TRUE(Find("ssh-pi").last_check_passed());
    EXPECT_EQ(Find("ssh-pi").last_latency_ms(), 12);
    EXPECT_FALSE(Find("web").last_check_passed());
    EXPECT_EQ(Find("web").last_error(), "Connection refused");

    ASSERT_TRUE(core.OnCheckResult("web", {.passed = true}, at + absl::Seconds(5)).ok());
    EXPECT_TRUE(Find("web").last_check_passed());
    EXPECT_EQ(Find("web").last_error(), "");
}

TEST_F(CollectorCoreServicesTest, ResultForAnUnknownServiceIsRefused) {
    const auto status = core.OnCheckResult("nope", {.passed = true}, absl::FromUnixSeconds(1000));

    EXPECT_EQ(status.code(), absl::StatusCode::kNotFound);
    EXPECT_EQ(core.GetStatus(kNow).services_size(), 2);
}

// a 24h window and one service checked every 5s with a 99% target, so 17280 checks are expected
// and 172.8 of them may fail
class CollectorCoreSloTest : public testing::Test {
public:
    static Config MakeConfig() {
        Service service;
        service.name = "web";
        service.type = "tcp";
        service.slo_target = 99;
        service.interval = absl::Seconds(5);
        return Config{.agents = {"pi"}, .services = {service}, .slo_window = absl::Hours(24)};
    }

    void Result(bool passed, absl::Time at) { ASSERT_TRUE(core.OnCheckResult("web", {.passed = passed}, at).ok()); }

    dhm::ServiceStatus Web(absl::Time now) { return core.GetStatus(now).services(0); }

    CollectorCore core{MakeConfig()};

    // the first second of a minute
    const absl::Time start = absl::FromUnixSeconds(60000);
};

TEST_F(CollectorCoreSloTest, UptimeIsPassedOverTotalAndUnsetUntilTheFirstResult) {
    EXPECT_FALSE(Web(start).has_uptime_percent());
    EXPECT_EQ(Web(start).budget_remaining_percent(), 100);

    for (int i = 0; i < 3; ++i) Result(true, start + absl::Seconds(5 * i));
    Result(false, start + absl::Seconds(15));

    EXPECT_DOUBLE_EQ(Web(start).uptime_percent(), 75);
}

TEST_F(CollectorCoreSloTest, BudgetRemainingIsOneMinusFailedOverTheBudgetAndCanGoNegative) {
    for (int i = 0; i < 12; ++i) Result(false, start + absl::Seconds(5 * i));
    EXPECT_NEAR(Web(start).budget_remaining_percent(), 93.0556, 0.0001);  // 1 - 12 / 172.8

    for (int i = 0; i < 200; ++i) Result(false, start + absl::Seconds(5 * i));
    EXPECT_NEAR(Web(start).budget_remaining_percent(), -22.7, 0.1);  // 1 - 212 / 172.8
}

TEST_F(CollectorCoreSloTest, ABucketLeavesTheWindowAtItsExactStartPlusTheWindow) {
    Result(false, start + absl::Seconds(10));  // two results in the minute starting at `start`
    Result(true, start + absl::Seconds(20));
    Result(true, start + absl::Seconds(70));   // the next minute, so a bucket of its own
    const absl::Time leaves = start + absl::Hours(24);

    EXPECT_DOUBLE_EQ(Web(leaves - absl::Seconds(1)).uptime_percent(), 200.0 / 3);
    EXPECT_DOUBLE_EQ(Web(leaves).uptime_percent(), 100);

    core.Tick(leaves + absl::Minutes(1));  // both gone for good, so an earlier time sees nothing
    EXPECT_FALSE(Web(start + absl::Minutes(5)).has_uptime_percent());
}

TEST_F(CollectorCoreSloTest, BurnRatesCountOnlyTheirWindowAndAreUnsetWithoutResults) {
    const absl::Time now = start + absl::Hours(7);
    Result(false, now - absl::Hours(6));  // starts exactly 6 hours ago, so it has left both
    EXPECT_FALSE(Web(now).has_burn_rate_1h());
    EXPECT_FALSE(Web(now).has_burn_rate_6h());
    EXPECT_DOUBLE_EQ(Web(now).uptime_percent(), 0);  // but it still counts in the window

    Result(false, now - absl::Hours(1));  // left the last hour, but in the last 6
    EXPECT_FALSE(Web(now).has_burn_rate_1h());
    EXPECT_NEAR(Web(now).burn_rate_6h(), 100, 1e-9);

    Result(false, now - absl::Minutes(10));
    Result(true, now - absl::Minutes(5));
    EXPECT_NEAR(Web(now).burn_rate_1h(), 50, 1e-9);  // a failure ratio of 0.5 over the allowed 0.01
    EXPECT_NEAR(Web(now).burn_rate_6h(), 2.0 / 3 * 100, 1e-9);
}

TEST(CollectorCoreSlo, ATargetOf100AllowsNoFailures) {
    Config config = CollectorCoreSloTest::MakeConfig();
    config.services[0].slo_target = 100;
    CollectorCore core(config);
    const absl::Time start = absl::FromUnixSeconds(60000);

    ASSERT_TRUE(core.OnCheckResult("web", {.passed = true}, start).ok());
    EXPECT_EQ(core.GetStatus(start).services(0).budget_remaining_percent(), 100);
    EXPECT_EQ(core.GetStatus(start).services(0).burn_rate_1h(), 0);

    ASSERT_TRUE(core.OnCheckResult("web", {.passed = false}, start + absl::Seconds(5)).ok());
    EXPECT_EQ(core.GetStatus(start).services(0).budget_remaining_percent(),
              -std::numeric_limits<double>::infinity());
    EXPECT_EQ(core.GetStatus(start).services(0).burn_rate_1h(), std::numeric_limits<double>::infinity());
}

class CollectorCoreSloFileTest : public CollectorCoreSloTest {
protected:
    const std::string file = (NewFixtureRoot() / "slo.json").string();
};

TEST_F(CollectorCoreSloFileTest, SavedBucketsLoadBackAsTheSameNumbersAndOldOnesAreDropped) {
    Result(false, start);                                // leaves the window below
    Result(true, start + absl::Hours(20));
    Result(false, start + absl::Hours(20) + absl::Seconds(5));
    Result(true, start + absl::Hours(20) + absl::Seconds(10));
    ASSERT_TRUE(core.SaveSlo(file).ok());
    EXPECT_FALSE(std::filesystem::exists(file + ".tmp"));  // renamed, not left behind

    CollectorCore restarted{MakeConfig()};
    const absl::Time now = start + absl::Hours(20) + absl::Minutes(1);
    ASSERT_TRUE(restarted.LoadSlo(file, now).ok());
    const auto before = core.GetStatus(now).services(0), after = restarted.GetStatus(now).services(0);
    EXPECT_NEAR(after.uptime_percent(), 50, 1e-9);
    EXPECT_EQ(after.uptime_percent(), before.uptime_percent());
    EXPECT_EQ(after.budget_remaining_percent(), before.budget_remaining_percent());
    EXPECT_EQ(after.burn_rate_1h(), before.burn_rate_1h());

    CollectorCore later{MakeConfig()};
    const absl::Time far_later = start + absl::Hours(24) + absl::Minutes(1);  // the first bucket is out
    ASSERT_TRUE(later.LoadSlo(file, far_later).ok());
    EXPECT_NEAR(later.GetStatus(far_later).services(0).uptime_percent(), 200.0 / 3, 1e-9);
}

TEST_F(CollectorCoreSloFileTest, AMissingFileIsEmptyHistoryAndABrokenOneIsAnErrorNamingIt) {
    ASSERT_TRUE(core.LoadSlo(file, start).ok());
    EXPECT_FALSE(Web(start).has_uptime_percent());

    for (const char* text : {"garbage", R"({"services": {"web": {"1": [1]}}})", R"({"services": {"web": {"1": [-1, 0]}}})"}) {
        WriteFixture(std::filesystem::path(file).parent_path(), "slo.json", text);
        const auto status = core.LoadSlo(file, start);
        EXPECT_FALSE(status.ok()) << text;
        EXPECT_THAT(std::string(status.message()), HasSubstr(file));
    }
}
