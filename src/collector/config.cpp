#include "config.h"

#include <algorithm>
#include <fstream>
#include <set>
#include <sstream>

#include <absl/strings/str_cat.h>
#include <nlohmann/json.hpp>

namespace {

bool IsValidName(const std::string& name) {
    return !name.empty() && std::ranges::all_of(name, [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
    });
}

absl::Status BadField(const std::string& where, const std::string& key, std::string_view why) {
    return absl::InvalidArgumentError(absl::StrCat(where, ".", key, ": ", why));
}

// a missing key leaves the default in place
absl::Status ReadString(const nlohmann::json& entry, const std::string& where, const std::string& key,
                        std::string& out) {
    const auto it = entry.find(key);
    if (it == entry.end()) return absl::OkStatus();
    if (!it->is_string()) return BadField(where, key, "must be a string");
    out = it->get<std::string>();
    return absl::OkStatus();
}

absl::Status ReadNumber(const nlohmann::json& entry, const std::string& where, const std::string& key,
                        double& out) {
    const auto it = entry.find(key);
    if (it == entry.end()) return absl::OkStatus();
    if (!it->is_number()) return BadField(where, key, "must be a number");
    out = it->get<double>();
    return absl::OkStatus();
}

absl::StatusOr<Service> ParseService(const nlohmann::json& entry, const std::string& where) {
    if (!entry.is_object()) return absl::InvalidArgumentError(absl::StrCat(where, ": must be an object"));
    static const std::set<std::string> known = {"name", "type", "host", "port",
                                                "slo_target", "interval_s", "timeout_s"};
    for (const auto& [key, value] : entry.items()) {
        if (!known.contains(key)) return BadField(where, key, "unknown field");
    }

    Service service;
    double port = 0;
    double slo_target = -1;  // out of range, so a missing target is refused
    double interval_s = absl::ToDoubleSeconds(service.interval);
    double timeout_s = absl::ToDoubleSeconds(service.timeout);
    for (const auto& status : {ReadString(entry, where, "name", service.name),
                               ReadString(entry, where, "type", service.type),
                               ReadString(entry, where, "host", service.host),
                               ReadNumber(entry, where, "port", port),
                               ReadNumber(entry, where, "slo_target", slo_target),
                               ReadNumber(entry, where, "interval_s", interval_s),
                               ReadNumber(entry, where, "timeout_s", timeout_s)}) {
        if (!status.ok()) return status;
    }

    if (!IsValidName(service.name)) return BadField(where, "name", "must be a name of a-z, 0-9 and -");
    if (service.type != "tcp") return BadField(where, "type", "must be \"tcp\"");
    if (service.host.empty()) return BadField(where, "host", "required");
    if (port != static_cast<int>(port) || port < 1 || port > 65535) {
        return BadField(where, "port", "required, a whole number from 1 to 65535");
    }
    if (slo_target < 0 || slo_target > 100) return BadField(where, "slo_target", "required, from 0 to 100");
    if (interval_s <= 0) return BadField(where, "interval_s", "must be more than 0");
    if (timeout_s <= 0) return BadField(where, "timeout_s", "must be more than 0");

    service.port = static_cast<int>(port);
    service.slo_target = slo_target;
    service.interval = absl::Seconds(interval_s);
    service.timeout = absl::Seconds(timeout_s);
    return service;
}

}  // namespace

absl::StatusOr<Config> ParseConfig(std::string_view json_text) {
    // the third argument stops parse from throwing, a bad file gives a "discarded" value
    const auto json = nlohmann::json::parse(json_text, nullptr, false);
    if (json.is_discarded() || !json.is_object()) {
        return absl::InvalidArgumentError("the config must be a JSON object");
    }
    for (const auto& [key, value] : json.items()) {
        if (key != "agents" && key != "services") {
            return absl::InvalidArgumentError(absl::StrCat("unknown field \"", key, "\""));
        }
    }

    const auto agents = json.find("agents");
    if (agents == json.end()) {
        return absl::InvalidArgumentError("agents: required");
    }
    if (!agents->is_array() || agents->empty()) {
        return absl::InvalidArgumentError("agents: must be a list with at least one name");
    }

    Config config;
    std::set<std::string> seen;
    for (const auto& entry : *agents) {
        const std::string name = entry.is_string() ? entry.get<std::string>() : "";
        const std::string where = absl::StrCat("agents[", config.agents.size(), "]");
        if (!IsValidName(name)) {
            return absl::InvalidArgumentError(
                absl::StrCat(where, ": must be a name of a-z, 0-9 and -"));
        }
        if (!seen.insert(name).second) {
            return absl::InvalidArgumentError(
                absl::StrCat(where, ": \"", name, "\" is listed twice"));
        }
        config.agents.push_back(name);
    }

    if (const auto services = json.find("services"); services != json.end()) {
        if (!services->is_array()) return absl::InvalidArgumentError("services: must be a list");
        std::set<std::string> seen_services;
        for (const auto& entry : *services) {
            const std::string where = absl::StrCat("services[", config.services.size(), "]");
            auto service = ParseService(entry, where);
            if (!service.ok()) return service.status();
            if (!seen_services.insert(service->name).second) {
                return BadField(where, "name", absl::StrCat("\"", service->name, "\" is listed twice"));
            }
            config.services.push_back(*std::move(service));
        }
    }
    return config;
}

absl::StatusOr<Config> LoadConfig(const std::filesystem::path& file) {
    std::ifstream in(file);
    if (!in) {
        return absl::NotFoundError(absl::StrCat("can't read ", file.string()));
    }
    std::ostringstream text;
    text << in.rdbuf();
    return ParseConfig(text.str());
}
