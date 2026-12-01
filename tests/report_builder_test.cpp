#include <filesystem>
#include <fstream>

#include <gtest/gtest.h>

#include "agent/report_builder.h"

// a fresh fixture root holding every file a report needs, apart from a thermal zone
std::filesystem::path FixtureRoot() {
    const std::filesystem::path root =
        std::filesystem::path(testing::TempDir()) /
        testing::UnitTest::GetInstance()->current_test_info()->name();
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "proc");
    std::ofstream(root / "proc/stat") << "cpu 100 0 0 900 0 0 0 0\n";
    std::ofstream(root / "proc/meminfo") << "MemTotal: 1000 kB\nMemAvailable: 250 kB\n";
    std::ofstream(root / "proc/uptime") << "3600.00 9000.00\n";
    return root;
}

TEST(ReportBuilder, CarriesNameIntervalAndSendTime) {
    ReportBuilder builder("pi", absl::Seconds(5), FixtureRoot(), testing::TempDir());

    const auto report = builder.Build(absl::FromUnixMillis(1234567));

    ASSERT_TRUE(report.ok()) << report.status();
    EXPECT_EQ(report->agent_name(), "pi");
    EXPECT_EQ(report->interval_ms(), 5000);
    EXPECT_EQ(report->sent_at_ms(), 1234567);
}

TEST(ReportBuilder, LeavesOutValuesThatDontExist) {
    ReportBuilder builder("pi", absl::Seconds(5), FixtureRoot(), testing::TempDir());

    const auto report = builder.Build(absl::UnixEpoch());

    ASSERT_TRUE(report.ok()) << report.status();
    EXPECT_FALSE(report->has_cpu_percent());
    EXPECT_FALSE(report->has_temperature_c());
}

TEST(ReportBuilder, CarriesEveryMetric) {
    const auto root = FixtureRoot();
    std::filesystem::create_directories(root / "sys/class/thermal/thermal_zone0");
    std::ofstream(root / "sys/class/thermal/thermal_zone0/temp") << "48000\n";
    ReportBuilder builder("pi", absl::Seconds(5), root, testing::TempDir());
    ASSERT_TRUE(builder.Build(absl::UnixEpoch()).ok());
    std::ofstream(root / "proc/stat") << "cpu 150 0 0 950 0 0 0 0\n";

    const auto report = builder.Build(absl::UnixEpoch());

    ASSERT_TRUE(report.ok()) << report.status();
    EXPECT_DOUBLE_EQ(report->cpu_percent(), 50);
    EXPECT_DOUBLE_EQ(report->mem_used_percent(), 75);
    EXPECT_GT(report->disk_used_percent(), 0);
    EXPECT_EQ(report->uptime_s(), 3600);
    EXPECT_DOUBLE_EQ(report->temperature_c(), 48);
}

TEST(ReportBuilder, FailsWhenAReaderFails) {
    ReportBuilder builder("pi", absl::Seconds(5), FixtureRoot(), "/no/such/path");

    EXPECT_EQ(builder.Build(absl::UnixEpoch()).status().code(), absl::StatusCode::kNotFound);
}
