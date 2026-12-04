#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include "absl/flags/flag.h"
#include "absl/flags/parse.h"
#include "absl/time/clock.h"
#include <grpcpp/grpcpp.h>

#include "monitor.grpc.pb.h"
#include "status_table.h"

ABSL_FLAG(std::string, collector, "localhost:50051", "collector address");

int main(int argc, char** argv) {
    // gRPC's own DNS lookup took up to 3s for the Tailscale name "pi", the system one answers at once
    setenv("GRPC_DNS_RESOLVER", "native", 0);
    // the first one is the program's own name
    const std::vector<char*> args = absl::ParseCommandLine(argc, argv);
    if (args.size() != 2 || std::string(args[1]) != "status") {
        std::cerr << "usage: dhmctl [--collector=host:port] status\n";
        return 1;
    }

    const auto stub = dhm::Monitor::NewStub(grpc::CreateChannel(
        absl::GetFlag(FLAGS_collector), grpc::InsecureChannelCredentials()));
    grpc::ClientContext context;
    // without a deadline, a collector that is down would leave dhmctl waiting for ever
    context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds(3));
    dhm::ClusterStatus status;
    const grpc::Status result = stub->GetStatus(&context, dhm::StatusRequest(), &status);
    if (!result.ok()) {
        std::cerr << "can't get the status from " << absl::GetFlag(FLAGS_collector) << ": "
                  << result.error_message() << "\n";
        return 1;
    }
    std::cout << FormatStatusTable(status, absl::Now());
}
