#include <fstream>
#include <sstream>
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
        // 10000 expected checks in 24h, so the budget is 100 failures and a fast burn is 10
        service.interval = absl::Milliseconds(8640);
        config.slo_window = absl::Hours(24);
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

    // one report with this disk use, 10 seconds after the one before
    void Disk(double percent) {
        at += absl::Seconds(10);
        dhm::HealthReport report = Report(++seq);
        report.set_disk_used_percent(percent);
        ASSERT_TRUE(core.OnReport(report, at).ok());
    }

    // the alerts about one subject
    std::vector<Alert> About(const std::string& subject) {
        std::vector<Alert> found;
        for (const auto& alert : notifier.alerts) {
            if (alert.subject == subject) found.push_back(alert);
        }
        return found;
    }

    int seq = 0;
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

TEST_F(IncidentTest, ADiskAtNinetyForThreeReportsAlertsAndTwoBelowEightyFiveResolve) {
    Disk(90);
    Disk(90);
    Disk(89.9);  // starts the count over
    Disk(90);
    Disk(90);
    EXPECT_TRUE(notifier.alerts.empty());

    Disk(90);
    ASSERT_EQ(notifier.alerts.size(), 1);
    EXPECT_EQ(notifier.alerts[0].subject, "pi disk");  // not the agent's own "pi"
    EXPECT_TRUE(notifier.alerts[0].firing);
    EXPECT_EQ(notifier.alerts[0].error, "disk 90% used");

    Disk(84.9);
    Disk(85);  // not below 85, so the resolve count starts over
    Disk(84.9);
    EXPECT_EQ(notifier.alerts.size(), 1);

    Disk(84.9);
    ASSERT_EQ(notifier.alerts.size(), 2);
    EXPECT_EQ(notifier.alerts[1].subject, "pi disk");
    EXPECT_FALSE(notifier.alerts[1].firing);
}

TEST_F(IncidentTest, AFastBurnOpensAtATenthOfTheBudgetAndResolvesWhenTheHourPasses) {
    Fail(9);
    EXPECT_TRUE(About("web fast burn").empty());

    Fail();
    ASSERT_EQ(About("web fast burn").size(), 1);
    EXPECT_TRUE(About("web fast burn")[0].firing);

    // the service's own incident resolves, the fast burn doesn't
    Pass(2);
    EXPECT_EQ(About("web").size(), 2);
    EXPECT_EQ(About("web fast burn").size(), 1);

    // the failures are in the minutes starting at 960s and 1020s, so the first leaves at 4560s
    core.Tick(absl::FromUnixSeconds(4559));
    EXPECT_EQ(About("web fast burn").size(), 1);
    core.Tick(absl::FromUnixSeconds(4560));
    ASSERT_EQ(About("web fast burn").size(), 2);
    EXPECT_FALSE(About("web fast burn")[1].firing);
}

TEST_F(IncidentTest, WithNoBudgetOneFailureIsAFastBurnAndNoneIsNot) {
    Config config = MakeConfig();
    config.services[0].slo_target = 100;
    CollectorCore strict(config, &notifier);

    ASSERT_TRUE(strict.OnCheckResult("web", {.passed = true}, at).ok());
    strict.Tick(at);
    EXPECT_TRUE(notifier.alerts.empty());

    ASSERT_TRUE(strict.OnCheckResult("web", {.passed = false}, at).ok());
    ASSERT_EQ(notifier.alerts.size(), 1);
    EXPECT_EQ(notifier.alerts[0].subject, "web fast burn");
}

TEST_F(IncidentTest, ATargetWithRoundingErrorStillOpensAtExactlyATenth) {
    Config config = MakeConfig();
    config.services[0].slo_target = 99.8;  // a budget of 20, worked out as a hair more
    CollectorCore rounded(config, &notifier);

    ASSERT_TRUE(rounded.OnCheckResult("web", {.passed = false}, at).ok());
    EXPECT_TRUE(notifier.alerts.empty());
    ASSERT_TRUE(rounded.OnCheckResult("web", {.passed = false}, at).ok());
    ASSERT_EQ(notifier.alerts.size(), 1);
    EXPECT_EQ(notifier.alerts[0].subject, "web fast burn");
}

TEST_F(IncidentTest, OpenIncidentsSurviveARestartWithoutAlertingAgain) {
    const std::string file = (NewFixtureRoot() / "slo.json").string();
    ASSERT_TRUE(core.OnReport(Report(1), at).ok());  // at 1000s
    Fail(3);                                          // web opens at 1015s
    core.Tick(absl::FromUnixSeconds(1030));           // pi goes DOWN at 1030s
    ASSERT_TRUE(core.SaveSlo(file).ok());

    FakeNotifier after;
    CollectorCore restarted{MakeConfig(), &after};
    ASSERT_TRUE(restarted.LoadSlo(file, absl::FromUnixSeconds(1100)).ok());
    for (int s : {1100, 1105, 1110}) {
        ASSERT_TRUE(restarted.OnCheckResult("web", {.passed = false}, absl::FromUnixSeconds(s)).ok());
    }
    EXPECT_TRUE(after.alerts.empty());

    for (int s : {1115, 1120}) {
        ASSERT_TRUE(restarted.OnCheckResult("web", {.passed = true}, absl::FromUnixSeconds(s)).ok());
    }
    // pi starts UNKNOWN after the restart, so its first report brings it back
    ASSERT_TRUE(restarted.OnReport(Report(1), absl::FromUnixSeconds(1125)).ok());
    ASSERT_EQ(after.alerts.size(), 2);
    EXPECT_EQ(after.alerts[0].subject, "web");
    EXPECT_FALSE(after.alerts[0].firing);
    EXPECT_EQ(after.alerts[0].duration, absl::Seconds(105));
    EXPECT_EQ(after.alerts[1].subject, "pi");
    EXPECT_FALSE(after.alerts[1].firing);
    EXPECT_EQ(after.alerts[1].duration, absl::Seconds(95));
}

TEST_F(IncidentTest, AFileSavedBeforeIncidentsWereKeptStillLoads) {
    const std::string file =
        (WriteFixture(NewFixtureRoot(), "slo.json", R"({"services": {}})") / "slo.json").string();
    ASSERT_TRUE(core.LoadSlo(file, at).ok());
    EXPECT_FALSE(IncidentOpen());
}

TEST_F(IncidentTest, ASavedIncidentOutsideTheConfigIsDropped) {
    const std::string file = (WriteFixture(NewFixtureRoot(), "slo.json",
                                           R"({"services": {}, "incidents": {"gone": 5, "web": 5}})") /
                              "slo.json").string();
    ASSERT_TRUE(core.LoadSlo(file, at).ok());
    EXPECT_TRUE(IncidentOpen());
    ASSERT_TRUE(core.SaveSlo(file).ok());
    std::stringstream saved;
    saved << std::ifstream(file).rdbuf();
    EXPECT_THAT(saved.str(), HasSubstr(R"("incidents":{"web":5})"));
}
