#include <limits>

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
    CollectorCore core{Config{{"pi", "laptop"}}};

    absl::Status Report(const dhm::HealthReport& report) { return core.OnReport(report); }
};

TEST_F(CollectorCoreTest, AcceptsAValidReport) {
    EXPECT_TRUE(Report(ValidReport()).ok());
}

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
