#include <fstream>
#include <set>
#include <sstream>
#include <tuple>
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
        // 100000 expected checks in 24h, so the budget is 1000 failures, a fast burn is 20 and a
        // slow burn is 50
        service.interval = absl::Milliseconds(864);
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

TEST_F(IncidentTest, AFastBurnOpensAtTwoPercentOfTheBudgetWhileTheLastFiveMinutesBurnToo) {
    Fail(19);
    EXPECT_TRUE(About("web fast burn").empty());

    Fail();  // at 1100s
    ASSERT_EQ(About("web fast burn").size(), 1);
    EXPECT_TRUE(About("web fast burn")[0].firing);
    EXPECT_EQ(About("web fast burn")[0].error, "20 failed checks in the last 1h, the budget is 1000");

    // the minute holding the last failures starts at 1080s and leaves the short window at 1380s,
    // so one pass then resolves it while the hour still holds all 20
    at = absl::FromUnixSeconds(1375);
    Pass();
    ASSERT_EQ(About("web fast burn").size(), 2);
    EXPECT_FALSE(About("web fast burn")[1].firing);
    EXPECT_EQ(About("web fast burn")[1].duration, absl::Seconds(280));

    // 1 failure in 7 results is a burn rate of 14.3, and 2 in 8 is 25
    Pass(5);
    Fail();
    EXPECT_EQ(About("web fast burn").size(), 2);
    Fail();
    ASSERT_EQ(About("web fast burn").size(), 3);
    EXPECT_TRUE(About("web fast burn")[2].firing);
}

TEST_F(IncidentTest, ASlowBurnOpensAtFivePercentOfTheBudgetWhileTheLastThirtyMinutesBurnToo) {
    Fail(49);
    EXPECT_TRUE(About("web slow burn").empty());

    Fail();  // at 1250s, in the minute starting at 1200s, which leaves the short window at 3000s
    ASSERT_EQ(About("web slow burn").size(), 1);
    EXPECT_TRUE(About("web slow burn")[0].firing);
    EXPECT_EQ(About("web slow burn")[0].error, "50 failed checks in the last 6h, the budget is 1000");

    at = absl::FromUnixSeconds(2990);
    Pass();
    EXPECT_EQ(About("web slow burn").size(), 1);
    Pass();
    ASSERT_EQ(About("web slow burn").size(), 2);
    EXPECT_FALSE(About("web slow burn")[1].firing);
    EXPECT_EQ(About("web slow burn")[1].duration, absl::Seconds(1750));
}

TEST_F(IncidentTest, ABurnResolvesWhenTheLongWindowDropsBelowItsLine) {
    Fail(20);  // 3 of them in the minute starting at 960s, which leaves the hour at 4560s
    at = absl::FromUnixSeconds(4550);
    Fail();    // keeps the short window burning
    core.Tick(absl::FromUnixSeconds(4559));
    EXPECT_EQ(About("web fast burn").size(), 1);
    core.Tick(absl::FromUnixSeconds(4560));  // 18 failures left in the hour
    ASSERT_EQ(About("web fast burn").size(), 2);
    EXPECT_FALSE(About("web fast burn")[1].firing);
}

TEST_F(IncidentTest, AShortWindowWithNoResultsIsBelowTheLine) {
    Fail(20);  // the last failure is in the minute starting at 1080s
    core.Tick(absl::FromUnixSeconds(1379));
    EXPECT_EQ(About("web fast burn").size(), 1);
    core.Tick(absl::FromUnixSeconds(1380));
    ASSERT_EQ(About("web fast burn").size(), 2);
    EXPECT_FALSE(About("web fast burn")[1].firing);
}

TEST_F(IncidentTest, AShortWindowIsAtLeastTwoCheckIntervals) {
    Config config = MakeConfig();
    config.slo_window = absl::Hours(24 * 30);
    config.services[0].slo_target = 95;
    config.services[0].interval = absl::Seconds(300);  // a budget of 432, so a fast burn is 9
    CollectorCore slow(config, &notifier);
    for (int i = 0; i < 9; ++i) {
        const absl::Time when = absl::FromUnixSeconds(60030 + 300 * i);
        ASSERT_TRUE(slow.OnCheckResult("web", {.passed = false}, when).ok());
    }
    ASSERT_EQ(About("web fast burn").size(), 1);

    // the last failure's minute starts at 62400s, so a 5-minute window would be empty at 62700s
    slow.Tick(absl::FromUnixSeconds(62999));
    EXPECT_EQ(About("web fast burn").size(), 1);
    slow.Tick(absl::FromUnixSeconds(63000));
    EXPECT_EQ(About("web fast burn").size(), 2);
}

TEST_F(IncidentTest, TheExampleConfigsLowTargetsAreCovered) {
    // desktop-ssh, backup and laptop-ssh as in systemd/config.json.example
    Config config;
    config.slo_window = absl::Hours(24 * 30);
    for (const auto& [name, target, seconds] :
         {std::tuple{"desktop", 95.0, 30}, {"backup", 95.0, 300}, {"laptop", 90.0, 30}}) {
        Service service;
        service.name = name;
        service.slo_target = target;
        service.interval = absl::Seconds(seconds);
        config.services.push_back(service);
    }
    CollectorCore example(config, &notifier);

    // every check fails for 6 hours
    for (int s = 0; s < 6 * 3600; s += 30) {
        const absl::Time when = absl::FromUnixSeconds(60000 + s);
        ASSERT_TRUE(example.OnCheckResult("desktop", {.passed = false}, when).ok());
        ASSERT_TRUE(example.OnCheckResult("laptop", {.passed = false}, when).ok());
        if (s % 300 == 0) ASSERT_TRUE(example.OnCheckResult("backup", {.passed = false}, when).ok());
    }
    std::set<std::string> burns;
    for (const auto& alert : notifier.alerts) {
        if (alert.subject.ends_with("burn")) burns.insert(alert.subject);
    }
    // laptop's fast burn line is 173 failures in an hour, which holds only 120 checks
    EXPECT_EQ(burns, (std::set<std::string>{"backup fast burn", "backup slow burn", "desktop fast burn",
                                            "desktop slow burn", "laptop slow burn"}));
}

TEST_F(IncidentTest, WithNoBudgetOneFailureIsABurnAndNoneIsNot) {
    Config config = MakeConfig();
    config.services[0].slo_target = 100;
    CollectorCore strict(config, &notifier);

    ASSERT_TRUE(strict.OnCheckResult("web", {.passed = true}, at).ok());
    strict.Tick(at);
    EXPECT_TRUE(notifier.alerts.empty());

    ASSERT_TRUE(strict.OnCheckResult("web", {.passed = false}, at).ok());
    ASSERT_EQ(notifier.alerts.size(), 2);
    EXPECT_EQ(notifier.alerts[0].subject, "web fast burn");
    EXPECT_EQ(notifier.alerts[1].subject, "web slow burn");
}

TEST_F(IncidentTest, ATargetWithRoundingErrorStillOpensAtExactlyTwoPercent) {
    Config config = MakeConfig();
    config.services[0].slo_target = 99.8;  // a fast burn line of 4, worked out as a hair more
    CollectorCore rounded(config, &notifier);

    for (int i = 0; i < 3; ++i) ASSERT_TRUE(rounded.OnCheckResult("web", {.passed = false}, at).ok());
    EXPECT_TRUE(About("web fast burn").empty());
    ASSERT_TRUE(rounded.OnCheckResult("web", {.passed = false}, at).ok());
    EXPECT_EQ(About("web fast burn").size(), 1);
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

TEST_F(IncidentTest, BurnIncidentsSurviveARestartWithoutAlertingAgain) {
    const std::string file = (NewFixtureRoot() / "slo.json").string();
    Fail(50);  // the fast burn opens at 1100s and the slow burn at 1250s
    ASSERT_TRUE(core.SaveSlo(file).ok());

    FakeNotifier after;
    CollectorCore restarted{MakeConfig(), &after};
    ASSERT_TRUE(restarted.LoadSlo(file, absl::FromUnixSeconds(1300)).ok());
    restarted.Tick(absl::FromUnixSeconds(1300));
    EXPECT_TRUE(after.alerts.empty());

    // both short windows are empty once the minute starting at 1200s has left the slow one
    restarted.Tick(absl::FromUnixSeconds(3000));
    ASSERT_EQ(after.alerts.size(), 2);
    EXPECT_EQ(after.alerts[0].subject, "web fast burn");
    EXPECT_EQ(after.alerts[0].duration, absl::Seconds(1900));
    EXPECT_EQ(after.alerts[1].subject, "web slow burn");
    EXPECT_EQ(after.alerts[1].duration, absl::Seconds(1750));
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
