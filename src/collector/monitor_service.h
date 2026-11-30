#pragma once

#include <string>

#include <absl/log/log.h>
#include <absl/strings/str_cat.h>
#include <grpcpp/grpcpp.h>

#include "monitor.grpc.pb.h"

class MonitorService final : public dhm::Monitor::Service {
    grpc::Status Report(grpc::ServerContext*, const dhm::HealthReport* report,
                        dhm::ReportAck*) override {
        const std::string cpu =
            report->has_cpu_percent() ? absl::StrCat(report->cpu_percent()) : "n/a";
        const std::string temperature =
            report->has_temperature_c() ? absl::StrCat(report->temperature_c()) : "n/a";

        LOG(INFO) << "report from " << report->agent_name()
                  << ": seq=" << report->seq()
                  << " cpu=" << cpu
                  << " mem=" << report->mem_used_percent()
                  << " disk=" << report->disk_used_percent()
                  << " temp=" << temperature
                  << " uptime_s=" << report->uptime_s();
        return grpc::Status::OK;
    }
};
