#include "config.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include "absl/strings/str_cat.h"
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

// the two numbers of expected_status, a missing key leaves the default in place
absl::Status ReadStatusRange(const nlohmann::json& entry, const std::string& where, Service& service) {
    const auto it = entry.find("expected_status");
    if (it == entry.end()) return absl::OkStatus();
    const auto whole = [](const nlohmann::json& n) { return n.is_number_integer() && n >= 100 && n <= 599; };
    if (!it->is_array() || it->size() != 2 || !whole((*it)[0]) || !whole((*it)[1]) || (*it)[0] > (*it)[1]) {
        return BadField(where, "expected_status", "must be [min, max], whole numbers from 100 to 599");
    }
    service.min_status = (*it)[0].get<int>();
    service.max_status = (*it)[1].get<int>();
    return absl::OkStatus();
}

absl::StatusOr<Service> ParseService(const nlohmann::json& entry, const std::string& where) {
    if (!entry.is_object()) return absl::InvalidArgumentError(absl::StrCat(where, ": must be an object"));
    static const std::set<std::string> known = {"name", "type", "host", "port",
                                                "slo_target", "interval_s", "timeout_s", "url", "expected_status",
                                                "query", "status_file", "bearer_token_file"};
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
                               ReadString(entry, where, "url", service.url),
                               ReadString(entry, where, "query", service.query),
                               ReadString(entry, where, "status_file", service.status_file),
                               ReadString(entry, where, "bearer_token_file", service.bearer_token_file),
                               ReadStatusRange(entry, where, service),
                               ReadNumber(entry, where, "port", port),
                               ReadNumber(entry, where, "slo_target", slo_target),
                               ReadNumber(entry, where, "interval_s", interval_s),
                               ReadNumber(entry, where, "timeout_s", timeout_s)}) {
        if (!status.ok()) return status;
    }

    if (!IsValidName(service.name)) return BadField(where, "name", "must be a name of a-z, 0-9 and -");
    // the fields each type may have, and the ones it needs
    static const std::map<std::string, std::set<std::string>> fields_of_type = {
        {"tcp", {"host", "port"}},
        {"http", {"url", "expected_status", "bearer_token_file"}},
        {"dns", {"host", "port", "query"}},
        {"backup", {"status_file"}}};
    const auto type_fields = fields_of_type.find(service.type);
    if (type_fields == fields_of_type.end()) {
        return BadField(where, "type", "must be \"tcp\", \"http\", \"dns\" or \"backup\"");
    }
    for (const std::string key :
         {"host", "port", "url", "expected_status", "query", "status_file", "bearer_token_file"}) {
        if (entry.contains(key) && !type_fields->second.contains(key)) {
            return BadField(where, key, absl::StrCat("not used by ", service.type));
        }
    }
    if (type_fields->second.contains("host") && service.host.empty()) return BadField(where, "host", "required");
    if (type_fields->second.contains("port") &&
        (port < 1 || port > 65535 || port != static_cast<int>(port))) {
        return BadField(where, "port", "required, a whole number from 1 to 65535");
    }
    if (service.type == "http" && !service.url.starts_with("http://") && !service.url.starts_with("https://")) {
        return BadField(where, "url", "required, starting with http:// or https://");
    }
    if (entry.contains("bearer_token_file") && service.bearer_token_file.empty()) {
        return BadField(where, "bearer_token_file", "must be a path");
    }
    if (service.type == "dns" && service.query.empty()) return BadField(where, "query", "required");
    if (service.type == "backup" && service.status_file.empty()) return BadField(where, "status_file", "required");
    if (slo_target < 0 || slo_target > 100) return BadField(where, "slo_target", "required, from 0 to 100");

    service.port = static_cast<int>(port);
    service.slo_target = slo_target;
    service.interval = absl::Seconds(interval_s);
    service.timeout = absl::Seconds(timeout_s);
    // both are cut to whole milliseconds later, and libcurl reads a timeout of 0 as no limit
    if (service.interval < absl::Milliseconds(1)) return BadField(where, "interval_s", "must be at least 0.001");
    if (service.timeout < absl::Milliseconds(1)) return BadField(where, "timeout_s", "must be at least 0.001");
    return service;
}

absl::StatusOr<Ntfy> ParseNtfy(const nlohmann::json& entry) {
    if (!entry.is_object()) return absl::InvalidArgumentError("ntfy: must be an object");
    for (const auto& [key, value] : entry.items()) {
        if (key != "url" && key != "topic") return BadField("ntfy", key, "unknown field");
    }
    Ntfy ntfy;
    if (const auto status = ReadString(entry, "ntfy", "url", ntfy.url); !status.ok()) return status;
    if (const auto status = ReadString(entry, "ntfy", "topic", ntfy.topic); !status.ok()) return status;
    if (!ntfy.url.starts_with("http://") && !ntfy.url.starts_with("https://")) {
        return BadField("ntfy", "url", "required, starting with http:// or https://");
    }
    // the characters ntfy allows in a topic, and the topic is part of the address
    const bool topic_ok = !ntfy.topic.empty() && ntfy.topic.size() <= 64 &&
        std::ranges::all_of(ntfy.topic, [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-'; });
    if (!topic_ok) return BadField("ntfy", "topic", "required, up to 64 of a-z, A-Z, 0-9, _ and -");
    return ntfy;
}

// "24h" or "30d": whole numbers only, as the window is a choice between a test and real use
absl::StatusOr<absl::Duration> ParseWindow(const nlohmann::json& value) {
    const std::string text = value.is_string() ? value.get<std::string>() : "";
    const bool shape_ok = text.size() >= 2 && text.size() <= 6 &&
        std::all_of(text.begin(), text.end() - 1, [](unsigned char c) { return c >= '0' && c <= '9'; }) &&
        (text.back() == 'h' || text.back() == 'd');
    const int count = shape_ok ? std::stoi(text.substr(0, text.size() - 1)) : 0;
    if (count < 1) {
        return absl::InvalidArgumentError("slo_window: must be a whole number of hours or days like \"24h\" or \"30d\"");
    }
    return count * (text.back() == 'h' ? absl::Hours(1) : absl::Hours(24));
}

}  // namespace

absl::StatusOr<Config> ParseConfig(std::string_view json_text) {
    // the third argument stops parse from throwing, a bad file gives a "discarded" value
    const auto json = nlohmann::json::parse(json_text, nullptr, false);
    if (json.is_discarded() || !json.is_object()) {
        return absl::InvalidArgumentError("the config must be a JSON object");
    }
    for (const auto& [key, value] : json.items()) {
        if (key != "agents" && key != "services" && key != "slo_window" && key != "ntfy") {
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
    if (const auto window = json.find("slo_window"); window != json.end()) {
        const auto parsed = ParseWindow(*window);
        if (!parsed.ok()) return parsed.status();
        config.slo_window = *parsed;
    }
    if (const auto ntfy = json.find("ntfy"); ntfy != json.end()) {
        auto parsed = ParseNtfy(*ntfy);
        if (!parsed.ok()) return parsed.status();
        config.ntfy = *std::move(parsed);
    }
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
            // an agent and a service with one name would share an incident
            if (seen.contains(service->name)) {
                return BadField(where, "name", absl::StrCat("\"", service->name, "\" is also an agent"));
            }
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
