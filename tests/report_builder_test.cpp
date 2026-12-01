#include <gtest/gtest.h>

#include "agent/report_builder.h"
#include "fixtures.h"

// every file a report needs, apart from a thermal zone
std::filesystem::path ReportFixtures() {
    const auto root = NewFixtureRoot();
    WriteFixture(root, "proc/stat", "cpu 100 0 0 900 0 0 0 0\n");
    WriteFixture(root, "proc/meminfo", "MemTotal: 1000 kB\nMemAvailable: 250 kB\n");
    return WriteFixture(root, "proc/uptime", "3600.00 9000.00\n");
}

TEST(ReportBuilder, CarriesNameIntervalAndSendTime) {
    ReportBuilder builder("pi", absl::Seconds(5), ReportFixtures(), testing::TempDir());

    const auto report = builder.Build(absl::FromUnixMillis(1234567));

    ASSERT_TRUE(report.ok()) << report.status();
    EXPECT_EQ(report->agent_name(), "pi");
    EXPECT_EQ(report->interval_ms(), 5000);
    EXPECT_EQ(report->sent_at_ms(), 1234567);
    // the first report has no CPU value, and the fixtures have no thermal zone
    EXPECT_FALSE(report->has_cpu_percent());
    EXPECT_FALSE(report->has_temperature_c());
}

TEST(ReportBuilder, CarriesEveryMetric) {
    const auto root = ReportFixtures();
    WriteFixture(root, "sys/class/thermal/thermal_zone0/temp", "48000\n");
    ReportBuilder builder("pi", absl::Seconds(5), root, testing::TempDir());
    ASSERT_TRUE(builder.Build(absl::UnixEpoch()).ok());
    WriteFixture(root, "proc/stat", "cpu 150 0 0 950 0 0 0 0\n");

    const auto report = builder.Build(absl::UnixEpoch());

    ASSERT_TRUE(report.ok()) << report.status();
    EXPECT_DOUBLE_EQ(report->cpu_percent(), 50);
    EXPECT_DOUBLE_EQ(report->mem_used_percent(), 75);
    EXPECT_GT(report->disk_used_percent(), 0);
    EXPECT_EQ(report->uptime_s(), 3600);
    EXPECT_DOUBLE_EQ(report->temperature_c(), 48);
}

TEST(ReportBuilder, FailsWhenAReaderFails) {
    ReportBuilder builder("pi", absl::Seconds(5), ReportFixtures(), "/no/such/path");

    EXPECT_EQ(builder.Build(absl::UnixEpoch()).status().code(), absl::StatusCode::kNotFound);
}

TEST(IntervalRange, StartsAtOneSecond) {
    EXPECT_TRUE(IsValidInterval(absl::Seconds(1)));
    EXPECT_FALSE(IsValidInterval(absl::Milliseconds(999)));
}

TEST(IntervalRange, EndsAtFiveMinutes) {
    EXPECT_TRUE(IsValidInterval(absl::Minutes(5)));
    EXPECT_FALSE(IsValidInterval(absl::Minutes(5) + absl::Milliseconds(1)));
}
