#include "metric_readers.h"

#include <algorithm>
#include <fstream>
#include <sstream>

#include <absl/strings/str_cat.h>

absl::StatusOr<std::string> ReadFile(const std::filesystem::path& root,
                                     const std::filesystem::path& file) {
    const std::filesystem::path path = root / file;
    std::ifstream stream(path);
    if (!stream) {
        return absl::NotFoundError(absl::StrCat("could not open ", path.string()));
    }
    std::ostringstream contents;
    contents << stream.rdbuf();
    return contents.str();
}

absl::StatusOr<std::optional<double>> CpuReader::Read() {
    const auto contents = ReadFile(root_, "proc/stat");
    if (!contents.ok()) {
        return contents.status();
    }

    // the first line adds up all cores; guest time is left out as user already includes it
    std::istringstream line(*contents);
    std::string label;
    std::int64_t user, nice, system, idle, iowait, irq, softirq, steal;
    line >> label >> user >> nice >> system >> idle >> iowait >> irq >> softirq >> steal;
    if (!line || label != "cpu") {
        return absl::InvalidArgumentError("unexpected format in proc/stat");
    }
    const std::int64_t busy = user + nice + system + irq + softirq + steal;
    const Times now{busy, busy + idle + iowait};

    const std::optional<Times> before = std::exchange(previous_, now);
    if (!before || now.total <= before->total) {
        return std::nullopt;
    }
    const double percent =
        100.0 * (now.busy - before->busy) / (now.total - before->total);
    // the kernel's iowait counter can go backwards, which could push this out of range
    return std::clamp(percent, 0.0, 100.0);
}
