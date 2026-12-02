#include <sys/wait.h>

#include <array>
#include <cstdio>
#include <string>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include "fixtures.h"

struct RunResult {
    int exit_code;
    std::string output;
};

RunResult RunCollector(const std::string& arguments) {
    // popen only captures stdout, so 2>&1 sends error messages there too
    FILE* pipe = popen((COLLECTOR_PATH " " + arguments + " 2>&1").c_str(), "r");
    EXPECT_TRUE(pipe);
    std::string output;
    std::array<char, 256> line;
    while (std::fgets(line.data(), line.size(), pipe)) {
        output += line.data();
    }
    const int status = pclose(pipe);
    EXPECT_TRUE(WIFEXITED(status));
    return {WEXITSTATUS(status), output};
}

TEST(CollectorBinary, RefusesToStartWithoutAConfig) {
    const auto result = RunCollector("");

    EXPECT_EQ(result.exit_code, 1);
    EXPECT_THAT(result.output, testing::HasSubstr("--config is required"));
}

TEST(CollectorBinary, RefusesToStartOnAnInvalidConfigAndNamesTheField) {
    const auto root = NewFixtureRoot();
    WriteFixture(root, "config.json", R"({"agnets": ["pi"]})");

    const auto result = RunCollector("--config=" + (root / "config.json").string());

    EXPECT_EQ(result.exit_code, 1);
    EXPECT_THAT(result.output, testing::HasSubstr("agnets"));
}

TEST(CollectorBinary, RefusesToStartOnABrokenSloFileAndNamesIt) {
    const auto root = NewFixtureRoot();
    WriteFixture(root, "config.json", R"({"agents": ["pi"]})");
    WriteFixture(root, "slo.json", "garbage");

    const auto result = RunCollector("--config=" + (root / "config.json").string() +
                                     " --slo_file=" + (root / "slo.json").string());

    EXPECT_EQ(result.exit_code, 1);
    EXPECT_THAT(result.output, testing::HasSubstr((root / "slo.json").string()));
}
