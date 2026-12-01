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

}  // namespace

absl::StatusOr<Config> ParseConfig(std::string_view json_text) {
    // the third argument stops parse from throwing, a bad file gives a "discarded" value
    const auto json = nlohmann::json::parse(json_text, nullptr, false);
    if (json.is_discarded() || !json.is_object()) {
        return absl::InvalidArgumentError("the config must be a JSON object");
    }
    for (const auto& [key, value] : json.items()) {
        if (key != "agents") {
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
