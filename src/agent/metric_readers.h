#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>

#include <sys/statvfs.h>

#include <absl/status/statusor.h>

// root is "/" on a real machine; file is relative to it, like "proc/uptime"
absl::StatusOr<std::string> ReadFile(const std::filesystem::path& root,
                                     const std::filesystem::path& file);

absl::StatusOr<double> ReadMemoryUsedPercent(const std::filesystem::path& root);

// split from the call to statvfs so the sum can be tested with made-up numbers
absl::StatusOr<double> DiskUsedPercent(const struct statvfs& disk);

// path is any folder on the disk to measure
absl::StatusOr<double> ReadDiskUsedPercent(const std::filesystem::path& path);

// whole seconds since the machine started
absl::StatusOr<std::int64_t> ReadUptimeSeconds(const std::filesystem::path& root);

// degrees Celsius from the first thermal zone, empty when there's none or it can't be read,
// so a bad sensor never stops the rest of the report
std::optional<double> ReadTemperatureCelsius(const std::filesystem::path& root);

class CpuReader {
public:
    explicit CpuReader(std::filesystem::path root) : root_(std::move(root)) {}

    // CPU % since the previous call, empty when there's nothing to compare with
    absl::StatusOr<std::optional<double>> Read();

private:
    struct Times {
        std::int64_t busy;
        std::int64_t total;
    };

    std::filesystem::path root_;
    std::optional<Times> previous_;
};
