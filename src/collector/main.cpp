#include <chrono>
#include <string>
#include <thread>

#include <absl/flags/flag.h>
#include <absl/flags/parse.h>
#include <absl/log/globals.h>
#include <absl/log/initialize.h>
#include <absl/log/log.h>
#include <grpcpp/grpcpp.h>

#include "backup_check.h"
#include "collector_core.h"
#include "config.h"
#include "dns_check.h"
#include "http_check.h"
#include "monitor_service.h"
#include "scheduler.h"
#include "tcp_check.h"

ABSL_FLAG(std::string, config, "", "JSON config file with the agents");
ABSL_FLAG(std::string, listen, "0.0.0.0:50051", "address to serve gRPC on");

int main(int argc, char** argv) {
    absl::ParseCommandLine(argc, argv);
    absl::InitializeLog();
    absl::SetStderrThreshold(absl::LogSeverityAtLeast::kInfo);

    const std::string config_file = absl::GetFlag(FLAGS_config);
    if (config_file.empty()) {
        LOG(ERROR) << "--config is required";
        return 1;
    }
    const auto config = LoadConfig(config_file);
    if (!config.ok()) {
        LOG(ERROR) << "invalid config " << config_file << ": " << config.status().message();
        return 1;
    }
    LOG(INFO) << "loaded " << config->agents.size() << " agents from " << config_file;

    const std::string address = absl::GetFlag(FLAGS_listen);
    CollectorCore core(*config);
    MonitorService service(core);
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

    Scheduler scheduler(
        config->services,
        [](const Service& service) {
            if (service.type == "http") {
                return CheckHttp(service.url, service.min_status, service.max_status, service.timeout);
            }
            if (service.type == "dns") {
                return CheckDns(service.host, service.port, service.query, service.timeout);
            }
            if (service.type == "backup") return CheckBackup(service.status_file, absl::Now());
            return CheckTcp(service.host, service.port, service.timeout);
        },
        [&core](const Service& service, const CheckResult& result, absl::Time at) {
            if (const auto status = core.OnCheckResult(service.name, result, at); !status.ok()) {
                LOG(ERROR) << status.message();
            }
        });

    // checks once a second for agents that have gone quiet
    const std::jthread ticker([&core](const std::stop_token& stop) {
        while (!stop.stop_requested()) {
            core.Tick(absl::Now());
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
    });
    server->Wait();
}
