#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>

#include "absl/flags/flag.h"
#include "absl/flags/parse.h"
#include "absl/time/clock.h"
#include <grpcpp/grpcpp.h>

#include "agent_core.h"
#include "grpc_transport.h"

ABSL_FLAG(std::string, name, "", "this agent's name");
ABSL_FLAG(std::string, collector, "localhost:50051", "collector address");
ABSL_FLAG(absl::Duration, interval, absl::Seconds(10), "time between reports, 1s to 5m");
ABSL_FLAG(std::string, disk_path, "/", "any folder on the disk to report");

int main(int argc, char** argv) {
    // gRPC's own DNS lookup took up to 3s for the Tailscale name "pi", the system one answers at once
    setenv("GRPC_DNS_RESOLVER", "native", 0);
    absl::ParseCommandLine(argc, argv);

    const std::string name = absl::GetFlag(FLAGS_name);
    if (name.empty()) {
        std::cerr << "--name is required\n";
        return 1;
    }
    const absl::Duration interval = absl::GetFlag(FLAGS_interval);
    if (!IsValidInterval(interval)) {
        std::cerr << "--interval must be from 1s to 5m\n";
        return 1;
    }

    const std::string address = absl::GetFlag(FLAGS_collector);
    // gRPC waits between reconnects, up to 2 minutes by default, and fails sends until then,
    // so keep that wait no longer than the interval like our own retries
    grpc::ChannelArguments channel_args;
    channel_args.SetInt(GRPC_ARG_INITIAL_RECONNECT_BACKOFF_MS, 1000);
    channel_args.SetInt(GRPC_ARG_MIN_RECONNECT_BACKOFF_MS, 1000);
    channel_args.SetInt(GRPC_ARG_MAX_RECONNECT_BACKOFF_MS,
                        static_cast<int>(absl::ToInt64Milliseconds(interval)));
    GrpcTransport transport(
        grpc::CreateCustomChannel(address, grpc::InsecureChannelCredentials(), channel_args));
    AgentCore agent(ReportBuilder(name, interval, "/", absl::GetFlag(FLAGS_disk_path)),
                    interval, transport);

    std::cout << "sending reports to " << address << std::endl;
    const auto tick_pause = std::chrono::milliseconds(100);
    // sending has its own thread, so a slow send never delays the next sample
    const std::jthread sender([&](const std::stop_token& stop) {
        while (!stop.stop_requested()) {
            agent.SendTick(absl::Now());
            std::this_thread::sleep_for(tick_pause);
        }
    });
    while (true) {
        agent.SampleTick(absl::Now());
        std::this_thread::sleep_for(tick_pause);
    }
}
