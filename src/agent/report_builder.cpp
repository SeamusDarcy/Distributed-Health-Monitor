#include "report_builder.h"

absl::StatusOr<dhm::HealthReport> ReportBuilder::Build(absl::Time now) {
    const auto cpu = cpu_.Read();
    if (!cpu.ok()) {
        return cpu.status();
    }
    const auto memory = ReadMemoryUsedPercent(root_);
    if (!memory.ok()) {
        return memory.status();
    }
    const auto disk = ReadDiskUsedPercent(disk_path_);
    if (!disk.ok()) {
        return disk.status();
    }
    const auto uptime = ReadUptimeSeconds(root_);
    if (!uptime.ok()) {
        return uptime.status();
    }
    const auto temperature = ReadTemperatureCelsius(root_);
    if (!temperature.ok()) {
        return temperature.status();
    }

    dhm::HealthReport report;
    report.set_agent_name(name_);
    report.set_interval_ms(absl::ToInt64Milliseconds(interval_));
    report.set_sent_at_ms(absl::ToUnixMillis(now));
    if (cpu->has_value()) {
        report.set_cpu_percent(**cpu);
    }
    report.set_mem_used_percent(*memory);
    report.set_disk_used_percent(*disk);
    report.set_uptime_s(*uptime);
    if (temperature->has_value()) {
        report.set_temperature_c(**temperature);
    }
    return report;
}
