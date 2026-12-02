#pragma once

#include <filesystem>

#include "check.h"

// Passes when the status file the backup job writes says the last run exited with 0 and finished
// less than 25 hours before now.
CheckResult CheckBackup(const std::filesystem::path& status_file, absl::Time now);
