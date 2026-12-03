#include "watchdog.h"

#include <chrono>
#include <string>

#include "absl/log/log.h"
#include <grpcpp/grpcpp.h>

absl::Status CallStatus(dhm::Monitor::Stub& stub) {
    grpc::ClientContext context;
    context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds(3));
    dhm::ClusterStatus reply;
    const grpc::Status status = stub.GetStatus(&context, dhm::StatusRequest(), &reply);
    if (status.ok()) return absl::OkStatus();
    // gRPC and Abseil number their status codes the same way
    return absl::Status(static_cast<absl::StatusCode>(status.error_code()), status.error_message());
}

void Watchdog::Check(absl::Time at) {
    const absl::Status result = call_();
    if (!result.ok()) LOG(WARNING) << "status call failed: " << result.message();
    if (const auto alert = incidents_.OnResult("collector", result.ok(),
                                               std::string(result.message()), at)) {
        notifier_.Send(*alert);
    }
}
