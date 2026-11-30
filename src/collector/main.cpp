#include <string>

#include <absl/flags/flag.h>
#include <absl/flags/parse.h>
#include <absl/log/globals.h>
#include <absl/log/initialize.h>
#include <absl/log/log.h>
#include <grpcpp/grpcpp.h>

#include "monitor_service.h"

ABSL_FLAG(std::string, listen, "0.0.0.0:50051", "address to serve gRPC on");

int main(int argc, char** argv) {
    absl::ParseCommandLine(argc, argv);
    absl::InitializeLog();
    absl::SetStderrThreshold(absl::LogSeverityAtLeast::kInfo);

    const std::string address = absl::GetFlag(FLAGS_listen);
    MonitorService service;
    grpc::ServerBuilder builder;
    // gRPC otherwise lets a second collector share the port, splitting the reports between them
    builder.AddChannelArgument(GRPC_ARG_ALLOW_REUSEPORT, 0);
    builder.AddListeningPort(address, grpc::InsecureServerCredentials());
    builder.RegisterService(&service);

    const auto server = builder.BuildAndStart();
    if (!server) {
        LOG(ERROR) << "could not listen on " << address;
        return 1;
    }
    LOG(INFO) << "listening on " << address;
    server->Wait();
}
