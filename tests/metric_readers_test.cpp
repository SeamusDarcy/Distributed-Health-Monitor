#include <filesystem>
#include <fstream>

#include <gtest/gtest.h>

#include "agent/metric_readers.h"

TEST(MetricReaders, ReadsAFileUnderTheRoot) {
    const std::filesystem::path root = std::filesystem::path(testing::TempDir()) / "reads_root";
    std::filesystem::create_directories(root / "proc");
    std::ofstream(root / "proc/uptime") << "12.5 40.0\n";

    const auto contents = ReadFile(root, "proc/uptime");

    ASSERT_TRUE(contents.ok()) << contents.status();
    EXPECT_EQ(*contents, "12.5 40.0\n");
}

TEST(MetricReaders, MissingFileIsNotFound) {
    const auto contents = ReadFile(testing::TempDir(), "no/such/file");

    EXPECT_EQ(contents.status().code(), absl::StatusCode::kNotFound);
}
