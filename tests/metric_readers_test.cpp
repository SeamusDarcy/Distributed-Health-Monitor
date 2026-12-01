#include <filesystem>
#include <fstream>

#include <gtest/gtest.h>

#include "agent/metric_readers.h"

// writes a fixture file under a fresh root for this test and returns the root
std::filesystem::path WriteFixture(const std::string& file, const std::string& contents) {
    const std::filesystem::path root =
        std::filesystem::path(testing::TempDir()) /
        testing::UnitTest::GetInstance()->current_test_info()->name();
    std::filesystem::create_directories((root / file).parent_path());
    std::ofstream(root / file) << contents;
    return root;
}

TEST(MetricReaders, ReadsAFileUnderTheRoot) {
    const auto root = WriteFixture("proc/uptime", "12.5 40.0\n");

    const auto contents = ReadFile(root, "proc/uptime");

    ASSERT_TRUE(contents.ok()) << contents.status();
    EXPECT_EQ(*contents, "12.5 40.0\n");
}

TEST(MetricReaders, MissingFileIsNotFound) {
    const auto contents = ReadFile(testing::TempDir(), "no/such/file");

    EXPECT_EQ(contents.status().code(), absl::StatusCode::kNotFound);
}

TEST(MemoryReader, IsTotalMinusAvailableOverTotal) {
    const auto root = WriteFixture("proc/meminfo",
                                   "MemTotal:       1000 kB\n"
                                   "MemFree:         100 kB\n"
                                   "MemAvailable:    250 kB\n");

    const auto percent = ReadMemoryUsedPercent(root);

    ASSERT_TRUE(percent.ok()) << percent.status();
    EXPECT_DOUBLE_EQ(*percent, 75.0);
}

TEST(MemoryReader, MissingAvailableIsAnError) {
    const auto root = WriteFixture("proc/meminfo", "MemTotal: 1000 kB\nMemFree: 100 kB\n");

    EXPECT_EQ(ReadMemoryUsedPercent(root).status().code(),
              absl::StatusCode::kInvalidArgument);
}

TEST(DiskReader, LeavesOutBlocksReservedForRoot) {
    struct statvfs disk{};
    disk.f_blocks = 1000;
    disk.f_bfree = 400;
    disk.f_bavail = 200;  // the other 200 free blocks are reserved

    const auto percent = DiskUsedPercent(disk);

    ASSERT_TRUE(percent.ok()) << percent.status();
    EXPECT_DOUBLE_EQ(*percent, 75.0);
}

TEST(DiskReader, NoUsableSpaceIsAnError) {
    const struct statvfs disk{};

    EXPECT_EQ(DiskUsedPercent(disk).status().code(), absl::StatusCode::kInvalidArgument);
}

TEST(DiskReader, ReadsTheDiskHoldingThePath) {
    const auto percent = ReadDiskUsedPercent(testing::TempDir());

    ASSERT_TRUE(percent.ok()) << percent.status();
    EXPECT_GE(*percent, 0.0);
    EXPECT_LE(*percent, 100.0);
}

TEST(DiskReader, MissingPathIsNotFound) {
    EXPECT_EQ(ReadDiskUsedPercent("/no/such/path").status().code(),
              absl::StatusCode::kNotFound);
}

TEST(UptimeReader, IsTheFirstNumberInWholeSeconds) {
    const auto uptime = ReadUptimeSeconds(WriteFixture("proc/uptime", "3600.95 9000.00\n"));

    ASSERT_TRUE(uptime.ok()) << uptime.status();
    EXPECT_EQ(*uptime, 3600);
}

TEST(UptimeReader, UnexpectedFormatIsAnError) {
    const auto uptime = ReadUptimeSeconds(WriteFixture("proc/uptime", "\n"));

    EXPECT_EQ(uptime.status().code(), absl::StatusCode::kInvalidArgument);
}

TEST(TemperatureReader, IsMillidegreesOverAThousand) {
    const auto root = WriteFixture("sys/class/thermal/thermal_zone0/temp", "48312\n");

    const auto temperature = ReadTemperatureCelsius(root);

    ASSERT_TRUE(temperature.ok()) << temperature.status();
    EXPECT_DOUBLE_EQ(temperature->value(), 48.312);
}

TEST(TemperatureReader, NoThermalZoneHasNoValue) {
    const auto temperature = ReadTemperatureCelsius(WriteFixture("proc/uptime", ""));

    ASSERT_TRUE(temperature.ok()) << temperature.status();
    EXPECT_FALSE(temperature->has_value());
}

TEST(TemperatureReader, UnexpectedFormatIsAnError) {
    const auto root = WriteFixture("sys/class/thermal/thermal_zone0/temp", "\n");

    EXPECT_EQ(ReadTemperatureCelsius(root).status().code(),
              absl::StatusCode::kInvalidArgument);
}

TEST(CpuReader, FirstSampleHasNoValue) {
    CpuReader reader(WriteFixture("proc/stat", "cpu 100 0 100 800 0 0 0 0 0 0\n"));

    const auto percent = reader.Read();

    ASSERT_TRUE(percent.ok()) << percent.status();
    EXPECT_FALSE(percent->has_value());
}

TEST(CpuReader, IsBusyOverTotalOfTheChange) {
    CpuReader reader(WriteFixture("proc/stat", "cpu 100 10 100 800 50 5 5 0 40 0\n"));
    ASSERT_TRUE(reader.Read().ok());
    // busy rises by 60, 10 in each busy counter; idle and iowait by 70 and 70; guest is ignored
    WriteFixture("proc/stat", "cpu 110 20 110 870 120 15 15 10 90 0\n");

    const auto percent = reader.Read();

    ASSERT_TRUE(percent.ok()) << percent.status();
    EXPECT_DOUBLE_EQ(percent->value(), 30.0);
}

TEST(CpuReader, UnchangedCountersHaveNoValue) {
    CpuReader reader(WriteFixture("proc/stat", "cpu 100 0 100 800 0 0 0 0 0 0\n"));
    ASSERT_TRUE(reader.Read().ok());

    const auto percent = reader.Read();

    ASSERT_TRUE(percent.ok()) << percent.status();
    EXPECT_FALSE(percent->has_value());
}

TEST(CpuReader, StaysInRangeWhenIowaitGoesBackwards) {
    CpuReader reader(WriteFixture("proc/stat", "cpu 100 0 0 800 100 0 0 0\n"));
    ASSERT_TRUE(reader.Read().ok());
    // busy rises by 100 but total only by 50
    WriteFixture("proc/stat", "cpu 200 0 0 800 50 0 0 0\n");

    const auto percent = reader.Read();

    ASSERT_TRUE(percent.ok()) << percent.status();
    EXPECT_DOUBLE_EQ(percent->value(), 100.0);
}

TEST(CpuReader, UnexpectedFormatIsAnError) {
    CpuReader reader(WriteFixture("proc/stat", "cpu 100 0\n"));

    EXPECT_EQ(reader.Read().status().code(), absl::StatusCode::kInvalidArgument);
}
