#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include "collector/config.h"
#include "fixtures.h"

using testing::HasSubstr;

TEST(Config, ValidFileGivesTheAgentsInOrder) {
    const auto config = ParseConfig(R"({"agents": ["pi", "desktop", "laptop-2"]})");

    ASSERT_TRUE(config.ok()) << config.status();
    EXPECT_THAT(config->agents, testing::ElementsAre("pi", "desktop", "laptop-2"));
}

TEST(Config, MustBeJson) {
    const auto config = ParseConfig(R"({"agents": ["pi")");

    EXPECT_EQ(config.status().code(), absl::StatusCode::kInvalidArgument);
}

TEST(Config, MustBeAnObject) {
    EXPECT_EQ(ParseConfig(R"(["pi"])").status().code(), absl::StatusCode::kInvalidArgument);
}

TEST(Config, AgentsIsRequired) {
    const auto config = ParseConfig("{}");

    EXPECT_EQ(config.status().code(), absl::StatusCode::kInvalidArgument);
    EXPECT_THAT(config.status().message(), HasSubstr("agents"));
}

TEST(Config, MisspelledFieldIsNamed) {
    const auto config = ParseConfig(R"({"agents": ["pi"], "agnts": []})");

    EXPECT_EQ(config.status().code(), absl::StatusCode::kInvalidArgument);
    EXPECT_THAT(config.status().message(), HasSubstr("agnts"));
}

TEST(Config, AgentsMustBeAListWithAName) {
    EXPECT_FALSE(ParseConfig(R"({"agents": "pi"})").ok());
    EXPECT_FALSE(ParseConfig(R"({"agents": []})").ok());
}

TEST(Config, AgentNamesUseLowercaseDigitsAndDashes) {
    for (const char* name : {"", "Pi", "my pc", "pi_1"}) {
        const auto config = ParseConfig(std::string(R"({"agents": [")") + name + R"("]})");

        EXPECT_EQ(config.status().code(), absl::StatusCode::kInvalidArgument) << name;
        EXPECT_THAT(config.status().message(), HasSubstr("agents[0]")) << name;
    }
    EXPECT_FALSE(ParseConfig(R"({"agents": [5]})").ok());
}

TEST(Config, AgentNamesAreUnique) {
    const auto config = ParseConfig(R"({"agents": ["pi", "laptop", "pi"]})");

    EXPECT_EQ(config.status().code(), absl::StatusCode::kInvalidArgument);
    EXPECT_THAT(config.status().message(), HasSubstr("agents[2]"));
}

TEST(Config, LoadsAFile) {
    const auto root = NewFixtureRoot();
    WriteFixture(root, "config.json", R"({"agents": ["pi"]})");

    const auto config = LoadConfig(root / "config.json");

    ASSERT_TRUE(config.ok()) << config.status();
    EXPECT_THAT(config->agents, testing::ElementsAre("pi"));
}

TEST(Config, MissingFileIsNotFound) {
    EXPECT_EQ(LoadConfig(NewFixtureRoot() / "nope.json").status().code(),
              absl::StatusCode::kNotFound);
}
