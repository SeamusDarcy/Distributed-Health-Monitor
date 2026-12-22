#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include "collector/backup_check.h"
#include "fixtures.h"

using testing::HasSubstr;

namespace {

const absl::Time kNow = absl::FromUnixSeconds(1764633600);

CheckResult CheckStatusFile(const std::string& contents) {
    const auto root = WriteFixture(NewFixtureRoot(), "backup.json", contents);
    return CheckBackup(root / "backup.json", kNow);
}

std::string Status(int64_t seconds_ago, int exit_code) {
    return "{\"finished_at\": " + std::to_string(1764633600 - seconds_ago) +
           ", \"exit_code\": " + std::to_string(exit_code) + "}";
}

}  // namespace

TEST(BackupCheck, PassesOnExitCodeZeroLessThan25HoursAgo) {
    const CheckResult result = CheckStatusFile(Status(25 * 3600 - 1, 0));

    EXPECT_TRUE(result.passed);
    EXPECT_EQ(result.error, "");
}

TEST(BackupCheck, FailsAtExactly25Hours) {
    const CheckResult result = CheckStatusFile(Status(25 * 3600, 0));

    EXPECT_FALSE(result.passed);
    EXPECT_THAT(result.error, HasSubstr("too old"));
}

TEST(BackupCheck, FailsMoreThan5MinutesInTheFuture) {
    EXPECT_TRUE(CheckStatusFile(Status(-300, 0)).passed);

    const CheckResult result = CheckStatusFile(Status(-301, 0));

    EXPECT_FALSE(result.passed);
    EXPECT_THAT(result.error, HasSubstr("5m1s in the future"));
}

TEST(BackupCheck, FailsNamingTheExitCode) {
    const CheckResult result = CheckStatusFile(Status(60, 1));

    EXPECT_FALSE(result.passed);
    EXPECT_THAT(result.error, HasSubstr("exited with code 1"));
}

TEST(BackupCheck, FailsWhenTheFileIsMissing) {
    const CheckResult result = CheckBackup(NewFixtureRoot() / "none.json", kNow);

    EXPECT_FALSE(result.passed);
    EXPECT_THAT(result.error, HasSubstr("missing"));
}

TEST(BackupCheck, FailsWhenTheFileIsMalformed) {
    for (const char* contents : {"", "not json", "[]", R"({"exit_code": 0})", R"({"finished_at": 1764633000})",
                                 R"({"finished_at": "now", "exit_code": 0})"}) {
        const CheckResult result = CheckStatusFile(contents);

        EXPECT_FALSE(result.passed) << contents;
        EXPECT_THAT(result.error, HasSubstr("malformed")) << contents;
    }
}
