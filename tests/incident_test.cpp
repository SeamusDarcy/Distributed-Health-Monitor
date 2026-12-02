#include <vector>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include "collector/collector_core.h"
#include "fixtures.h"

using testing::HasSubstr;

namespace {

class FakeNotifier : public Notifier {
public:
    void Send(const Alert& alert) override { alerts.push_back(alert); }
    std::vector<Alert> alerts;
};

class IncidentTest : public testing::Test {
protected:
    static Config MakeConfig() {
        Config config;
        config.agents = {"pi"};
        Service service;
        service.name = "web";
        service.type = "tcp";
        service.slo_target = 99;
        config.services = {service};
        return config;
    }

    // one check result, 5 seconds after the one before
    void Result(bool passed, const std::string& error = "") {
        at += absl::Seconds(5);
        ASSERT_TRUE(core.OnCheckResult("web", {.passed = passed, .error = error}, at).ok());
    }
    void Fail(int times = 1) { for (int i = 0; i < times; ++i) Result(false, "Connection refused"); }
    void Pass(int times = 1) { for (int i = 0; i < times; ++i) Result(true); }

    bool IncidentOpen() { return core.GetStatus(at).services(0).incident_open(); }

    dhm::HealthReport Report(int seq) {
        dhm::HealthReport report;
        report.set_agent_name("pi");
        report.set_seq(seq);
        report.set_interval_ms(10000);
        report.set_mem_used_percent(40);
        report.set_disk_used_percent(60);
        return report;
    }

    FakeNotifier notifier;
    CollectorCore core{MakeConfig(), &notifier};
    absl::Time at = absl::FromUnixSeconds(1000);
};

}  // namespace

TEST_F(IncidentTest, ThreeFailuresInARowAlertOnceAndNoMoreWhileOpen) {
    Fail(2);
    EXPECT_TRUE(notifier.alerts.empty());
    EXPECT_FALSE(IncidentOpen());

    Fail();
    ASSERT_EQ(notifier.alerts.size(), 1);
    EXPECT_EQ(notifier.alerts[0].subject, "web");
    EXPECT_TRUE(notifier.alerts[0].firing);
    EXPECT_EQ(notifier.alerts[0].error, "Connection refused");
    EXPECT_TRUE(IncidentOpen());

    Fail(5);
    EXPECT_EQ(notifier.alerts.size(), 1);
}

TEST_F(IncidentTest, TwoSuccessesInARowResolveWithTheDuration) {
    Fail(3);  // opens at 15s
    Pass();
    EXPECT_EQ(notifier.alerts.size(), 1);
    EXPECT_TRUE(IncidentOpen());

    Pass();  // 10s after it opened
    ASSERT_EQ(notifier.alerts.size(), 2);
    EXPECT_FALSE(notifier.alerts[1].firing);
    EXPECT_EQ(notifier.alerts[1].subject, "web");
    EXPECT_EQ(notifier.alerts[1].duration, absl::Seconds(10));
    EXPECT_FALSE(IncidentOpen());
}

TEST_F(IncidentTest, AResultOfTheOtherKindStartsTheCountOver) {
    Fail(2);
    Pass();
    Fail(2);
    EXPECT_TRUE(notifier.alerts.empty());  // 2 and 2, never 3 in a row

    Fail();
    Pass();
    Fail();  // the failure in between
    Pass();
    EXPECT_EQ(notifier.alerts.size(), 1);  // still open, one success is not enough
    EXPECT_TRUE(IncidentOpen());
    Pass();
    EXPECT_EQ(notifier.alerts.size(), 2);
}

TEST_F(IncidentTest, AnAgentGoingDownOpensAnIncidentAndComingBackResolvesIt) {
    ASSERT_TRUE(core.OnReport(Report(1), at).ok());
    core.Tick(at + absl::Seconds(29));
    EXPECT_TRUE(notifier.alerts.empty());

    core.Tick(at + absl::Seconds(30));
    ASSERT_EQ(notifier.alerts.size(), 1);
    EXPECT_EQ(notifier.alerts[0].subject, "pi");
    EXPECT_TRUE(notifier.alerts[0].firing);
    EXPECT_THAT(notifier.alerts[0].error, HasSubstr("no report for 30s"));
    core.Tick(at + absl::Seconds(40));
    EXPECT_EQ(notifier.alerts.size(), 1);

    // the first report after DOWN is not enough, the second on-time one brings it back
    ASSERT_TRUE(core.OnReport(Report(2), at + absl::Seconds(50)).ok());
    EXPECT_EQ(notifier.alerts.size(), 1);
    ASSERT_TRUE(core.OnReport(Report(3), at + absl::Seconds(60)).ok());
    ASSERT_EQ(notifier.alerts.size(), 2);
    EXPECT_FALSE(notifier.alerts[1].firing);
    EXPECT_EQ(notifier.alerts[1].subject, "pi");
    EXPECT_EQ(notifier.alerts[1].duration, absl::Seconds(30));
}
