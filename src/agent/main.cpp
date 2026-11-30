#include <iostream>
#include <string>

#include <absl/flags/flag.h>
#include <absl/flags/parse.h>
#include <grpcpp/grpcpp.h>

#include "send_report.h"

ABSL_FLAG(std::string, name, "", "this agent's name");
ABSL_FLAG(std::string, collector, "localhost:50051", "collector address");

int main(int argc, char** argv) {
    absl::ParseCommandLine(argc, argv);

    const std::string name = absl::GetFlag(FLAGS_name);
    if (name.empty()) {
        std::cerr << "--name is required\n";
        return 1;
    }

    const std::string address = absl::GetFlag(FLAGS_collector);
    const auto stub = dhm::Monitor::NewStub(
        grpc::CreateChannel(address, grpc::InsecureChannelCredentials()));

    // made-up values, sent as they are
    dhm::HealthReport report;
    report.set_agent_name(name);
    report.set_seq(1);
    report.set_interval_ms(10000);
    report.set_cpu_percent(12.5);
    report.set_mem_used_percent(42.5);
    report.set_disk_used_percent(61);
    report.set_uptime_s(3600);

    const absl::Status status = SendReport(*stub, report);
    if (!status.ok()) {
        std::cerr << "could not send report to " << address << ": " << status << "\n";
        return 1;
    }
    std::cout << "report acknowledged by " << address << "\n";
}
