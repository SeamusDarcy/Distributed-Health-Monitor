#include <limits>
#include <thread>
#include <vector>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include "collector/collector_core.h"

using testing::HasSubstr;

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
        const auto status = core.GetStatus();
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
    const auto status = core.GetStatus();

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
    const auto before = core.GetStatus().SerializeAsString();
    auto bad = ValidReport();
    bad.set_seq(2);
    bad.set_mem_used_percent(101);
    auto unknown = ValidReport();
    unknown.set_agent_name("lapotp");

    EXPECT_FALSE(Report(bad, 15).ok());
    EXPECT_FALSE(Report(unknown, 15).ok());

    EXPECT_EQ(core.GetStatus().SerializeAsString(), before);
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
                core.GetStatus();
            }
        });
    }
    threads.clear();

    EXPECT_EQ(Agent("pi").latest_report().seq(), 2000);
    EXPECT_EQ(Agent("laptop").latest_report().seq(), 2000);
}
