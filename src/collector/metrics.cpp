#include <vector>

#include "collector_core.h"

namespace {

using prometheus::ClientMetric;
using prometheus::MetricFamily;
using prometheus::MetricType;
using Labels = std::vector<ClientMetric::Label>;

MetricFamily Gauge(const char* name, const char* help) { return {name, help, MetricType::Gauge, {}}; }

void Add(MetricFamily& family, Labels labels, double value) {
    ClientMetric metric;
    metric.label = std::move(labels);
    metric.gauge.value = value;
    family.metric.push_back(std::move(metric));
}

}  // namespace

// built fresh on every scrape, so a value that no longer exists just stops being exported
std::vector<MetricFamily> CollectorCore::Metrics(absl::Time now) const {
    auto up = Gauge("dhm_agent_up", "1 for UP, 0 for DOWN, -1 for UNKNOWN");
    auto cpu = Gauge("dhm_agent_cpu_percent", "CPU busy");
    auto memory = Gauge("dhm_agent_memory_used_percent", "Memory used");
    auto disk = Gauge("dhm_agent_disk_used_percent", "Disk used");
    auto temperature = Gauge("dhm_agent_temperature_celsius", "Temperature");
    auto uptime = Gauge("dhm_agent_uptime_seconds", "Time since the machine started");
    MetricFamily rejected{"dhm_rejected_reports_total", "Health reports rejected",
                          MetricType::Counter, {}};
    auto success = Gauge("dhm_check_success", "1 if the last check passed, 0 if it failed");
    MetricFamily duration{"dhm_check_duration_seconds", "Time a check took", MetricType::Histogram,
                          {}};
    auto slo_uptime = Gauge("dhm_slo_uptime_percent", "Checks passed in the SLO window");
    auto target = Gauge("dhm_slo_target_percent", "SLO target");
    auto budget = Gauge("dhm_slo_budget_remaining_percent", "Error budget left");
    auto burn = Gauge("dhm_slo_burn_rate", "Error budget burn rate over the last window");
    auto incident = Gauge("dhm_incident_open", "1 while the subject has an open incident");

    const std::lock_guard lock(mutex_);
    const auto add_incident = [&](const std::string& subject) {
        Add(incident, {{"subject", subject}}, incidents_.IsOpen(subject));
    };
    for (const auto& [name, agent] : agents_) {
        const Labels labels{{"agent", name}};
        Add(up, labels,
            agent.state == dhm::AGENT_STATE_UP     ? 1
            : agent.state == dhm::AGENT_STATE_DOWN ? 0
                                                   : -1);
        add_incident(name);
        add_incident(DiskSubject(name));
        // a DOWN agent's last numbers are old, and would be graphed as if they were current
        if (!agent.latest || agent.state == dhm::AGENT_STATE_DOWN) continue;
        const dhm::HealthReport& report = *agent.latest;
        if (report.has_cpu_percent()) Add(cpu, labels, report.cpu_percent());
        Add(memory, labels, report.mem_used_percent());
        Add(disk, labels, report.disk_used_percent());
        if (report.has_temperature_c()) Add(temperature, labels, report.temperature_c());
        Add(uptime, labels, report.uptime_s());
    }
    for (const auto& [reason, count] : rejected_) {
        ClientMetric metric;
        metric.label = {{"reason", reason}};
        metric.counter.value = count;
        rejected.metric.push_back(std::move(metric));
    }
    for (const auto& [name, service] : services_) {
        const Labels labels{{"service", name}, {"type", service.config.type}};
        if (service.last) Add(success, labels, service.last->passed);
        ClientMetric histogram = service.durations.Collect();
        histogram.label = labels;
        duration.metric.push_back(std::move(histogram));

        dhm::ServiceStatus slo;
        FillSlo(service, now, slo);
        const Labels by_service{{"service", name}};
        if (slo.has_uptime_percent()) Add(slo_uptime, by_service, slo.uptime_percent());
        Add(target, by_service, service.config.slo_target);
        Add(budget, by_service, slo.budget_remaining_percent());
        if (slo.has_burn_rate_1h()) Add(burn, {{"service", name}, {"window", "1h"}}, slo.burn_rate_1h());
        if (slo.has_burn_rate_6h()) Add(burn, {{"service", name}, {"window", "6h"}}, slo.burn_rate_6h());
        add_incident(name);
        for (const BurnRule& rule : kBurnRules) add_incident(BurnSubject(name, rule));
    }
    return {up,      cpu,        memory,   disk,   temperature, uptime, rejected,
            success, duration,   slo_uptime, target, budget,    burn,   incident};
}
