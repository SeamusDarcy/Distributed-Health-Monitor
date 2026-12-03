#pragma once

#include <filesystem>
#include <string>

#include "absl/status/statusor.h"
#include "absl/time/time.h"

#include "metric_readers.h"
#include "monitor.pb.h"

// the collector treats intervals outside this range as malformed
inline bool IsValidInterval(absl::Duration interval) {
    return interval >= absl::Seconds(1) && interval <= absl::Seconds(300);
}

class ReportBuilder {
public:
    ReportBuilder(std::string name, absl::Duration interval,
                  const std::filesystem::path& root, std::filesystem::path disk_path)
        : name_(std::move(name)), interval_(interval), root_(root),
          disk_path_(std::move(disk_path)), cpu_(root) {}

    // reads every metric; the caller sets seq
    absl::StatusOr<dhm::HealthReport> Build(absl::Time now);

private:
    std::string name_;
    absl::Duration interval_;
    std::filesystem::path root_;
    std::filesystem::path disk_path_;
    CpuReader cpu_;
};
