#include "status_table.h"

#include <algorithm>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/strip.h"

namespace {

std::string LastSeen(const dhm::AgentStatus& agent, absl::Time now) {
    if (!agent.has_last_seen_ms()) {
        return "never";
    }
    const absl::Duration age =
        std::max(absl::ZeroDuration(), now - absl::FromUnixMillis(agent.last_seen_ms()));
    if (age < absl::Seconds(1)) {
        return "just now";
    }
    return absl::StrCat(absl::FormatDuration(absl::Trunc(age, absl::Seconds(1))), " ago");
}

const char* State(dhm::AgentState state) {
    switch (state) {
        case dhm::AGENT_STATE_UP: return "UP";
        case dhm::AGENT_STATE_DOWN: return "DOWN";
        default: return "UNKNOWN";
    }
}

std::string Value(bool present, double value, const char* unit) {
    return present ? absl::StrFormat("%.1f%s", value, unit) : "-";
}

std::string FormatTable(const std::vector<std::vector<std::string>>& rows) {
    std::vector<size_t> widths(rows[0].size(), 0);
    for (const auto& row : rows) {
        for (size_t i = 0; i < row.size(); ++i) {
            widths[i] = std::max(widths[i], row[i].size());
        }
    }
    std::string table;
    for (const auto& row : rows) {
        std::string line;
        for (size_t i = 0; i < row.size(); ++i) {
            absl::StrAppendFormat(&line, "%-*s  ", widths[i], row[i]);
        }
        // the last column's padding would only leave spaces at the end of the line
        table += absl::StrCat(absl::StripTrailingAsciiWhitespace(line), "\n");
    }
    return table;
}

}  // namespace

std::string FormatStatusTable(const dhm::ClusterStatus& status, absl::Time now) {
    std::vector<std::vector<std::string>> agents = {
        {"NAME", "STATE", "LAST SEEN", "CPU", "MEM", "DISK", "TEMP"}};
    for (const auto& agent : status.agents()) {
        const auto& report = agent.latest_report();
        // a silent agent has no report, so its numbers show as -
        const bool heard = agent.has_last_seen_ms();
        agents.push_back({agent.name(), State(agent.state()), LastSeen(agent, now),
                          Value(report.has_cpu_percent(), report.cpu_percent(), "%"),
                          Value(heard, report.mem_used_percent(), "%"),
                          Value(heard, report.disk_used_percent(), "%"),
                          Value(report.has_temperature_c(), report.temperature_c(), "C")});
    }
    std::string table = FormatTable(agents);

    if (status.services_size() > 0) {
        std::vector<std::vector<std::string>> services = {
            {"NAME", "TYPE", "RESULT", "LATENCY", "UPTIME", "TARGET", "BUDGET", "BURN 1H", "BURN 6H", "INCIDENT", "ERROR"}};
        for (const auto& service : status.services()) {
            const bool checked = service.has_last_check_passed();
            services.push_back(
                {service.name(), service.type(),
                 checked ? (service.last_check_passed() ? "passed" : "failed") : "-",
                 checked ? absl::StrCat(service.last_latency_ms(), "ms") : "-",
                 Value(service.has_uptime_percent(), service.uptime_percent(), "%"),
                 Value(true, service.slo_target_percent(), "%"),
                 Value(true, service.budget_remaining_percent(), "%"),
                 Value(service.has_burn_rate_1h(), service.burn_rate_1h(), ""),
                 Value(service.has_burn_rate_6h(), service.burn_rate_6h(), ""),
                 service.incident_open() ? "open" : "-",
                 service.last_error().empty() ? "-" : service.last_error()});
        }
        absl::StrAppend(&table, "\n", FormatTable(services));
    }
    return table;
}
