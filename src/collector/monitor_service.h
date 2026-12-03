#pragma once

#include <string>

#include "absl/log/log.h"
#include "absl/time/clock.h"
#include "absl/strings/str_cat.h"
#include <grpcpp/grpcpp.h>

#include "collector_core.h"
#include "monitor.grpc.pb.h"

class MonitorService final : public dhm::Monitor::Service {
public:
    explicit MonitorService(CollectorCore& core) : core_(core) {}

private:
    grpc::Status Report(grpc::ServerContext*, const dhm::HealthReport* report,
                        dhm::ReportAck*) override {
        const absl::Status status = core_.OnReport(*report, absl::Now());
        if (!status.ok()) {
            LOG(WARNING) << "rejected report from \"" << report->agent_name()
                         << "\": " << status.message();
            // gRPC and Abseil number their status codes the same way
            return grpc::Status(static_cast<grpc::StatusCode>(status.code()),
                                std::string(status.message()));
        }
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

    grpc::Status GetStatus(grpc::ServerContext*, const dhm::StatusRequest*,
                           dhm::ClusterStatus* status) override {
        *status = core_.GetStatus(absl::Now());
        return grpc::Status::OK;
    }

    CollectorCore& core_;
};
