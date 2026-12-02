#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include <absl/status/statusor.h>
#include <absl/time/time.h>

struct Service {
    std::string name;
    std::string type;  // only "tcp" so far
    std::string host;
    int port = 0;
    double slo_target = 0;  // percent
    absl::Duration interval = absl::Seconds(30);
    absl::Duration timeout = absl::Seconds(5);
};

struct Config {
    std::vector<std::string> agents;
    std::vector<Service> services;
};

// checks every rule before returning anything, so a bad file never gives half a config;
// each error names the field that's wrong
absl::StatusOr<Config> ParseConfig(std::string_view json_text);

absl::StatusOr<Config> LoadConfig(const std::filesystem::path& file);
