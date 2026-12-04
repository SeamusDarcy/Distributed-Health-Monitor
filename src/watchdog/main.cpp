#include <chrono>
#include <cstdlib>
#include <string>
#include <thread>

#include "absl/flags/flag.h"
#include "absl/flags/parse.h"
#include "absl/log/globals.h"
#include "absl/log/initialize.h"
#include "absl/log/log.h"
#include "absl/time/clock.h"
#include <grpcpp/grpcpp.h>

#include "collector/ntfy_sender.h"
#include "watchdog.h"

ABSL_FLAG(std::string, collector, "localhost:50051", "collector address");
ABSL_FLAG(std::string, ntfy_url, "https://ntfy.sh", "ntfy server");
ABSL_FLAG(std::string, ntfy_topic, "", "ntfy topic the alerts go to");

int main(int argc, char** argv) {
    // gRPC's own DNS lookup took up to 3s for the Tailscale name "pi", the system one answers at once
    setenv("GRPC_DNS_RESOLVER", "native", 0);
    absl::ParseCommandLine(argc, argv);
    absl::InitializeLog();
    absl::SetStderrThreshold(absl::LogSeverityAtLeast::kInfo);

    const std::string topic = absl::GetFlag(FLAGS_ntfy_topic);
    if (topic.empty()) {
        LOG(ERROR) << "--ntfy_topic is required";
        return 1;
    }

    const std::string address = absl::GetFlag(FLAGS_collector);
    // gRPC otherwise waits up to 2 minutes between reconnects and fails calls until then,
    // so a collector that is back would still look down
    grpc::ChannelArguments channel_args;
    channel_args.SetInt(GRPC_ARG_MAX_RECONNECT_BACKOFF_MS, 1000);
    const auto stub = dhm::Monitor::NewStub(
        grpc::CreateCustomChannel(address, grpc::InsecureChannelCredentials(), channel_args));
    NtfySender sender(absl::GetFlag(FLAGS_ntfy_url), topic);
    Watchdog watchdog([&stub] { return CallStatus(*stub); }, sender);

    LOG(INFO) << "watching " << address;
    auto next = std::chrono::steady_clock::now();
    while (true) {
        watchdog.Check(absl::Now());
        // counted from the last start, so a slow call doesn't stretch the 30s
        next += std::chrono::seconds(30);
        std::this_thread::sleep_until(next);
    }
}
