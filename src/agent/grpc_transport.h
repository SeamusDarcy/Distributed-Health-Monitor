#pragma once

#include <chrono>
#include <memory>

#include <grpcpp/grpcpp.h>

#include "monitor.grpc.pb.h"
#include "transport.h"

class GrpcTransport final : public Transport {
public:
    explicit GrpcTransport(const std::shared_ptr<grpc::Channel>& channel)
        : stub_(dhm::Monitor::NewStub(channel)) {}

    absl::Status Send(const dhm::HealthReport& report) override {
        grpc::ClientContext context;
        context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds(2));

        dhm::ReportAck ack;
        const grpc::Status status = stub_->Report(&context, report, &ack);
        if (status.ok()) {
            return absl::OkStatus();
        }
        // gRPC and Abseil number their status codes the same way
        return absl::Status(static_cast<absl::StatusCode>(status.error_code()),
                            status.error_message());
    }

private:
    std::unique_ptr<dhm::Monitor::Stub> stub_;
};
