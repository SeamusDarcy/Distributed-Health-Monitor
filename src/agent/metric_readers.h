#pragma once

#include <filesystem>
#include <string>

#include <absl/status/statusor.h>

// root is "/" on a real machine; file is relative to it, like "proc/uptime"
absl::StatusOr<std::string> ReadFile(const std::filesystem::path& root,
                                     const std::filesystem::path& file);
