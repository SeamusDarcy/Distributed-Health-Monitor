#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include <absl/status/statusor.h>

struct Config {
    std::vector<std::string> agents;
};

// checks every rule before returning anything, so a bad file never gives half a config;
// each error names the field that's wrong
absl::StatusOr<Config> ParseConfig(std::string_view json_text);

absl::StatusOr<Config> LoadConfig(const std::filesystem::path& file);
