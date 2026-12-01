#include <chrono>
#include <cstdint>
#include <iostream>
#include <string>
#include <thread>

#include <absl/flags/flag.h>
#include <absl/flags/parse.h>
#include <absl/time/clock.h>
#include <grpcpp/grpcpp.h>

#include "report_builder.h"
#include "send_report.h"

ABSL_FLAG(std::string, name, "", "this agent's name");
ABSL_FLAG(std::string, collector, "localhost:50051", "collector address");
ABSL_FLAG(absl::Duration, interval, absl::Seconds(10), "time between reports, 1s to 5m");
ABSL_FLAG(std::string, disk_path, "/", "any folder on the disk to report");

int main(int argc, char** argv) {
    absl::ParseCommandLine(argc, argv);

    const std::string name = absl::GetFlag(FLAGS_name);
    if (name.empty()) {
        std::cerr << "--name is required\n";
        return 1;
    }
    const absl::Duration interval = absl::GetFlag(FLAGS_interval);
    if (interval < absl::Seconds(1) || interval > absl::Seconds(300)) {
        std::cerr << "--interval must be from 1s to 5m\n";
        return 1;
    }

    const std::string address = absl::GetFlag(FLAGS_collector);
    const auto stub = dhm::Monitor::NewStub(
        grpc::CreateChannel(address, grpc::InsecureChannelCredentials()));
    ReportBuilder builder(name, interval, "/", absl::GetFlag(FLAGS_disk_path));

    std::uint64_t seq = 0;
    // each wake-up is timed from the last one, so slow sends don't push reports later
    auto next = std::chrono::steady_clock::now();
    while (true) {
        auto report = builder.Build(absl::Now());
        if (!report.ok()) {
            std::cerr << "could not read metrics: " << report.status() << "\n";
        } else {
            report->set_seq(++seq);
            const absl::Status status = SendReport(*stub, *report);
            if (!status.ok()) {
                std::cerr << "could not send report to " << address << ": " << status << "\n";
            } else {
                std::cout << "report " << seq << " acknowledged by " << address << std::endl;
            }
        }
        next += absl::ToChronoMilliseconds(interval);
        std::this_thread::sleep_until(next);
    }
}
