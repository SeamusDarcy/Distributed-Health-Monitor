#pragma once

#include <chrono>

#include <absl/status/status.h>
#include <grpcpp/grpcpp.h>

#include "monitor.grpc.pb.h"

inline absl::Status SendReport(dhm::Monitor::Stub& stub, const dhm::HealthReport& report) {
    grpc::ClientContext context;
    context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds(2));

    dhm::ReportAck ack;
    const grpc::Status status = stub.Report(&context, report, &ack);
    if (status.ok()) {
        return absl::OkStatus();
    }
    // gRPC and Abseil number their status codes the same way
    return absl::Status(static_cast<absl::StatusCode>(status.error_code()),
                        status.error_message());
}
