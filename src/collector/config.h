#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/time/time.h"

struct Service {
    std::string name;
    std::string type;  // "tcp", "http", "dns" or "backup"
    std::string host;  // tcp and dns, for dns the server to ask
    int port = 0;      // tcp and dns
    std::string url;   // http only
    int min_status = 200;  // http only, the expected status range
    int max_status = 399;
    std::string bearer_token_file;  // http only, empty for no token
    std::string query;  // dns only, the name looked up
    std::string status_file;  // backup only
    double slo_target = 0;  // percent
    absl::Duration interval = absl::Seconds(30);
    absl::Duration timeout = absl::Seconds(5);
};

struct Ntfy {
    std::string url;
    std::string topic;
};

struct Config {
    std::vector<std::string> agents;
    std::vector<Service> services;
    std::optional<Ntfy> ntfy;  // none means no alerts are sent
    absl::Duration slo_window = absl::Hours(24 * 30);  // how far back uptime and the error budget count
};

// checks every rule before returning anything, so a bad file never gives half a config;
// each error names the field that's wrong
absl::StatusOr<Config> ParseConfig(std::string_view json_text);

absl::StatusOr<Config> LoadConfig(const std::filesystem::path& file);
