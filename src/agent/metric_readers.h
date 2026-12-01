#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>

#include <absl/status/statusor.h>

// root is "/" on a real machine; file is relative to it, like "proc/uptime"
absl::StatusOr<std::string> ReadFile(const std::filesystem::path& root,
                                     const std::filesystem::path& file);

absl::StatusOr<double> ReadMemoryUsedPercent(const std::filesystem::path& root);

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
