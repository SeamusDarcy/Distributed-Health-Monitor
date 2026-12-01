#include "metric_readers.h"

#include <algorithm>
#include <cerrno>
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

absl::StatusOr<double> ReadMemoryUsedPercent(const std::filesystem::path& root) {
    const auto contents = ReadFile(root, "proc/meminfo");
    if (!contents.ok()) {
        return contents.status();
    }

    // each line looks like "MemTotal:  16019100 kB"
    std::istringstream lines(*contents);
    std::optional<double> total, available;
    std::string line;
    while (std::getline(lines, line)) {
        std::istringstream fields(line);
        std::string key;
        double kilobytes;
        if (!(fields >> key >> kilobytes)) {
            continue;
        }
        if (key == "MemTotal:") {
            total = kilobytes;
        } else if (key == "MemAvailable:") {
            available = kilobytes;
        }
    }
    if (!total || !available || *total <= 0) {
        return absl::InvalidArgumentError("unexpected format in proc/meminfo");
    }
    return 100.0 * (*total - *available) / *total;
}

absl::StatusOr<double> DiskUsedPercent(const struct statvfs& disk) {
    // matches df: blocks reserved for root count as neither used nor free
    const double used = disk.f_blocks - disk.f_bfree;
    const double usable = used + disk.f_bavail;
    if (usable <= 0) {
        return absl::InvalidArgumentError("disk has no usable space");
    }
    return 100.0 * used / usable;
}

absl::StatusOr<double> ReadDiskUsedPercent(const std::filesystem::path& path) {
    struct statvfs disk;
    if (statvfs(path.c_str(), &disk) != 0) {
        return absl::ErrnoToStatus(errno, absl::StrCat("statvfs failed on ", path.string()));
    }
    return DiskUsedPercent(disk);
}

absl::StatusOr<std::int64_t> ReadUptimeSeconds(const std::filesystem::path& root) {
    const auto contents = ReadFile(root, "proc/uptime");
    if (!contents.ok()) {
        return contents.status();
    }

    // the first number is the uptime, like "12.50 40.00"
    std::istringstream fields(*contents);
    double seconds;
    if (!(fields >> seconds)) {
        return absl::InvalidArgumentError("unexpected format in proc/uptime");
    }
    return static_cast<std::int64_t>(seconds);
}

absl::StatusOr<std::optional<double>> ReadTemperatureCelsius(const std::filesystem::path& root) {
    const auto contents = ReadFile(root, "sys/class/thermal/thermal_zone0/temp");
    if (absl::IsNotFound(contents.status())) {
        return std::nullopt;
    }
    if (!contents.ok()) {
        return contents.status();
    }

    std::istringstream fields(*contents);
    double millidegrees;
    if (!(fields >> millidegrees)) {
        return absl::InvalidArgumentError("unexpected format in thermal_zone0/temp");
    }
    return millidegrees / 1000;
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
