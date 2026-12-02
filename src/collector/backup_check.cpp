#include "backup_check.h"

#include <fstream>
#include <sstream>

#include <absl/strings/str_cat.h>
#include <nlohmann/json.hpp>

namespace {

constexpr absl::Duration kMaxAge = absl::Hours(25);

// an empty string when the file says the last run was good
std::string Judge(const std::filesystem::path& file, absl::Time now) {
    std::ifstream in(file);
    if (!in) return absl::StrCat("status file ", file.string(), " is missing");
    std::ostringstream text;
    text << in.rdbuf();

    const auto json = nlohmann::json::parse(text.str(), nullptr, false);
    if (!json.is_object() || !json.contains("finished_at") || !json["finished_at"].is_number_integer() ||
        !json.contains("exit_code") || !json["exit_code"].is_number_integer()) {
        return absl::StrCat("status file ", file.string(), " is malformed");
    }

    const int exit_code = json["exit_code"].get<int>();
    if (exit_code != 0) return absl::StrCat("last run exited with code ", exit_code);
    const absl::Duration age = now - absl::FromUnixSeconds(json["finished_at"].get<int64_t>());
    if (age >= kMaxAge) return absl::StrCat("last run is too old, it finished ", absl::FormatDuration(age), " ago");
    return "";
}

}  // namespace

CheckResult CheckBackup(const std::filesystem::path& status_file, absl::Time now) {
    CheckResult result;
    result.error = Judge(status_file, now);
    result.passed = result.error.empty();
    return result;
}
