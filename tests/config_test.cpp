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

TEST(Config, ServicesAreReadWithTheirFields) {
    const auto config = ParseConfig(R"({"agents": ["pi"], "services": [
        {"name": "ssh-pi", "type": "tcp", "host": "pi", "port": 22, "slo_target": 99.5,
         "interval_s": 10, "timeout_s": 2}]})");

    ASSERT_TRUE(config.ok()) << config.status();
    ASSERT_EQ(config->services.size(), 1);
    const Service& service = config->services[0];
    EXPECT_EQ(service.name, "ssh-pi");
    EXPECT_EQ(service.type, "tcp");
    EXPECT_EQ(service.host, "pi");
    EXPECT_EQ(service.port, 22);
    EXPECT_EQ(service.slo_target, 99.5);
    EXPECT_EQ(service.interval, absl::Seconds(10));
    EXPECT_EQ(service.timeout, absl::Seconds(2));
}

TEST(Config, ServiceIntervalAndTimeoutDefault) {
    const auto config = ParseConfig(R"({"agents": ["pi"], "services": [
        {"name": "ssh-pi", "type": "tcp", "host": "pi", "port": 22, "slo_target": 99}]})");

    ASSERT_TRUE(config.ok()) << config.status();
    EXPECT_EQ(config->services[0].interval, absl::Seconds(30));
    EXPECT_EQ(config->services[0].timeout, absl::Seconds(5));
}

TEST(Config, HttpServiceIsReadWithADefaultRange) {
    const auto config = ParseConfig(R"({"agents": ["pi"], "services": [
        {"name": "web", "type": "http", "url": "http://localhost/", "slo_target": 99},
        {"name": "api", "type": "http", "url": "https://pi/api", "slo_target": 99,
         "expected_status": [200, 204]}]})");

    ASSERT_TRUE(config.ok()) << config.status();
    EXPECT_EQ(config->services[0].url, "http://localhost/");
    EXPECT_EQ(config->services[0].min_status, 200);
    EXPECT_EQ(config->services[0].max_status, 399);
    EXPECT_EQ(config->services[1].min_status, 200);
    EXPECT_EQ(config->services[1].max_status, 204);
}

namespace {

void ExpectBadField(const std::string& json, const std::string& field) {
    const auto config = ParseConfig(json);
    EXPECT_EQ(config.status().code(), absl::StatusCode::kInvalidArgument) << json;
    EXPECT_THAT(config.status().message(), HasSubstr(field)) << json;
}

}  // namespace

TEST(Config, ServiceNameMustMatchThePattern) {
    ExpectBadField(R"({"agents": ["pi"], "services": [{"name": "Web Local", "type": "tcp",
        "host": "pi", "port": 22, "slo_target": 99}]})", "services[0].name");
}

TEST(Config, ServiceNamesMustBeUnique) {
    ExpectBadField(R"({"agents": ["pi"], "services": [
        {"name": "a", "type": "tcp", "host": "pi", "port": 22, "slo_target": 99},
        {"name": "a", "type": "tcp", "host": "pi", "port": 23, "slo_target": 99}]})", "services[1].name");
}

TEST(Config, ServiceTypeMustBeKnown) {
    ExpectBadField(R"({"agents": ["pi"], "services": [{"name": "a", "type": "ftp",
        "host": "pi", "port": 22, "slo_target": 99}]})", "services[0].type");
}

TEST(Config, TcpServiceNeedsHostAndPort) {
    ExpectBadField(R"({"agents": ["pi"], "services": [{"name": "a", "type": "tcp",
        "host": "pi", "slo_target": 99}]})", "services[0].port");
    ExpectBadField(R"({"agents": ["pi"], "services": [{"name": "a", "type": "tcp",
        "port": 22, "slo_target": 99}]})", "services[0].host");
    ExpectBadField(R"({"agents": ["pi"], "services": [
        {"name": "a", "type": "tcp", "host": "pi", "port": 70000, "slo_target": 99}]})", "port");
}

TEST(Config, ServiceTargetMustBeBetween0And100) {
    ExpectBadField(R"({"agents": ["pi"], "services": [{"name": "a", "type": "tcp",
        "host": "pi", "port": 22}]})", "services[0].slo_target");
    ExpectBadField(R"({"agents": ["pi"], "services": [{"name": "a", "type": "tcp",
        "host": "pi", "port": 22, "slo_target": 100.5}]})", "slo_target");
}

TEST(Config, ServiceIntervalAndTimeoutMustBeAtLeastAMillisecond) {
    ExpectBadField(R"({"agents": ["pi"], "services": [{"name": "a", "type": "tcp", "host": "pi",
        "port": 22, "slo_target": 99, "interval_s": 0.0005}]})", "interval_s");
    ExpectBadField(R"({"agents": ["pi"], "services": [{"name": "a", "type": "tcp", "host": "pi",
        "port": 22, "slo_target": 99, "timeout_s": 0.0005}]})", "timeout_s");
    EXPECT_TRUE(ParseConfig(R"({"agents": ["pi"], "services": [{"name": "a", "type": "tcp", "host": "pi",
        "port": 22, "slo_target": 99, "interval_s": 0.001, "timeout_s": 0.001}]})").ok());
}

TEST(Config, ServiceFieldsMustBeKnownAndTheRightType) {
    ExpectBadField(R"({"agents": ["pi"], "services": [{"name": "a", "type": "tcp", "host": "pi",
        "port": 22, "slo_target": 99, "hots": "x"}]})", "hots");
    ExpectBadField(R"({"agents": ["pi"], "services": [{"name": "a", "type": "tcp", "host": 5,
        "port": 22, "slo_target": 99}]})", "services[0].host");
    ExpectBadField(R"({"agents": ["pi"], "services": ["a"]})", "services[0]");
}

TEST(Config, HttpServiceNeedsAUrl) {
    ExpectBadField(R"({"agents": ["pi"], "services": [{"name": "a", "type": "http",
        "slo_target": 99}]})", "services[0].url");
    ExpectBadField(R"({"agents": ["pi"], "services": [{"name": "a", "type": "http",
        "url": "localhost/", "slo_target": 99}]})", "services[0].url");
}

TEST(Config, HttpStatusRangeMustBeTwoStatusesInOrder) {
    for (const char* range : {"[200]", "[200, 300, 400]", "[400, 200]", "[99, 200]", "[200, 600]", "[200.5, 300]",
                              "\"200-399\""}) {
        ExpectBadField(std::string(R"({"agents": ["pi"], "services": [{"name": "a", "type": "http",
            "url": "http://pi/", "slo_target": 99, "expected_status": )") + range + "}]}", "expected_status");
    }
}

TEST(Config, ServiceMayOnlyHaveTheFieldsOfItsType) {
    ExpectBadField(R"({"agents": ["pi"], "services": [{"name": "a", "type": "http", "url": "http://pi/",
        "host": "pi", "slo_target": 99}]})", "services[0].host");
    ExpectBadField(R"({"agents": ["pi"], "services": [{"name": "a", "type": "tcp", "host": "pi",
        "port": 22, "url": "http://pi/", "slo_target": 99}]})", "services[0].url");
    ExpectBadField(R"({"agents": ["pi"], "services": [{"name": "a", "type": "tcp", "host": "pi",
        "port": 22, "slo_target": 99, "bearer_token_file": "/x"}]})", "services[0].bearer_token_file");
}

TEST(Config, DnsAndBackupServicesAreReadAndNeedTheirFields) {
    const auto config = ParseConfig(R"({"agents": ["pi"], "services": [
        {"name": "dns", "type": "dns", "host": "localhost", "port": 5354, "query": "example.com", "slo_target": 99},
        {"name": "backup", "type": "backup", "status_file": "/var/lib/dhm/backup.json", "slo_target": 99}]})");

    ASSERT_TRUE(config.ok()) << config.status();
    EXPECT_EQ(config->services[0].host, "localhost");
    EXPECT_EQ(config->services[0].port, 5354);
    EXPECT_EQ(config->services[0].query, "example.com");
    EXPECT_EQ(config->services[1].status_file, "/var/lib/dhm/backup.json");

    ExpectBadField(R"({"agents": ["pi"], "services": [{"name": "a", "type": "dns", "port": 53,
        "query": "example.com", "slo_target": 99}]})", "services[0].host");
    ExpectBadField(R"({"agents": ["pi"], "services": [{"name": "a", "type": "dns", "host": "pi",
        "query": "example.com", "slo_target": 99}]})", "services[0].port");
    ExpectBadField(R"({"agents": ["pi"], "services": [{"name": "a", "type": "dns", "host": "pi",
        "port": 53, "slo_target": 99}]})", "services[0].query");
    ExpectBadField(R"({"agents": ["pi"], "services": [{"name": "a", "type": "backup",
        "slo_target": 99}]})", "services[0].status_file");
    ExpectBadField(R"({"agents": ["pi"], "services": [{"name": "a", "type": "backup",
        "status_file": "x", "host": "pi", "slo_target": 99}]})", "services[0].host");
}

TEST(Config, HttpServiceMayNameABearerTokenFile) {
    const auto config = ParseConfig(R"({"agents": ["pi"], "services": [
        {"name": "web", "type": "http", "url": "http://pi/", "slo_target": 99},
        {"name": "api", "type": "http", "url": "http://pi/", "slo_target": 99,
         "bearer_token_file": "/etc/dhm/grafana-token"}]})");

    ASSERT_TRUE(config.ok()) << config.status();
    EXPECT_EQ(config->services[0].bearer_token_file, "");
    ExpectBadField(R"({"agents": ["pi"], "services": [{"name": "a", "type": "http",
        "url": "http://pi/", "slo_target": 99, "bearer_token_file": 5}]})", "services[0].bearer_token_file");
}

TEST(Config, BearerTokenFileMustNotBeEmpty) {
    ExpectBadField(R"({"agents": ["pi"], "services": [{"name": "a", "type": "http",
        "url": "http://pi/", "slo_target": 99, "bearer_token_file": ""}]})", "services[0].bearer_token_file");
}

TEST(Config, SloWindowIsInHoursOrDaysAndDefaultsTo30Days) {
    const auto none = ParseConfig(R"({"agents": ["pi"]})");
    const auto hours = ParseConfig(R"({"agents": ["pi"], "slo_window": "24h"})");
    const auto days = ParseConfig(R"({"agents": ["pi"], "slo_window": "7d"})");

    ASSERT_TRUE(none.ok() && hours.ok() && days.ok());
    EXPECT_EQ(none->slo_window, absl::Hours(24 * 30));
    EXPECT_EQ(hours->slo_window, absl::Hours(24));
    EXPECT_EQ(days->slo_window, absl::Hours(24 * 7));
}

TEST(Config, SloWindowMustBeAWholeNumberOfHoursOrDays) {
    for (const char* window : {"\"banana\"", "\"0h\"", "\"24\"", "\"h\"", "\"1.5d\"", "\"-1h\"", "24", "\"9999999h\""}) {
        ExpectBadField(std::string(R"({"agents": ["pi"], "slo_window": )") + window + "}", "slo_window");
    }
}

TEST(Config, NtfyIsReadAndIsOptional) {
    const auto none = ParseConfig(R"({"agents": ["pi"]})");
    const auto set = ParseConfig(R"({"agents": ["pi"], "ntfy": {"url": "https://ntfy.sh", "topic": "my_topic-1"}})");

    ASSERT_TRUE(none.ok() && set.ok());
    EXPECT_FALSE(none->ntfy.has_value());
    EXPECT_EQ(set->ntfy->url, "https://ntfy.sh");
    EXPECT_EQ(set->ntfy->topic, "my_topic-1");
}

TEST(Config, NtfyNeedsAnHttpUrlAndATopicOfAllowedCharacters) {
    for (const char* ntfy : {R"({"topic": "t"})", R"({"url": "ntfy.sh", "topic": "t"})",
                             R"({"url": "http://x"})", R"({"url": "http://x", "topic": ""})",
                             R"({"url": "http://x", "topic": "a/b"})",
                             R"({"url": "http://x", "topic": 5})", "5"}) {
        ExpectBadField(std::string(R"({"agents": ["pi"], "ntfy": )") + ntfy + "}", "ntfy");
    }
    ExpectBadField(R"({"agents": ["pi"], "ntfy": {"url": "http://x", "topic": "t", "prio": 1}})", "ntfy.prio");
}

TEST(Config, ServiceCanNotShareAnAgentsName) {
    ExpectBadField(R"({"agents": ["pi"], "services": [{"name": "pi", "type": "tcp",
                      "host": "h", "port": 1, "slo_target": 99}]})", "services[0].name");
}
