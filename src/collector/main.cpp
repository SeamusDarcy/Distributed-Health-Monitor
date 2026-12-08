#include <chrono>
#include <csignal>
#include <memory>
#include <string>
#include <thread>

#include "absl/flags/flag.h"
#include "absl/flags/parse.h"
#include "absl/log/globals.h"
#include "absl/log/initialize.h"
#include "absl/log/log.h"
#include "absl/strings/str_cat.h"
#include <grpcpp/grpcpp.h>
#include <prometheus/exposer.h>

#include "backup_check.h"
#include "collector_core.h"
#include "config.h"
#include "dns_check.h"
#include "http_check.h"
#include "monitor_service.h"
#include "ntfy_sender.h"
#include "scheduler.h"
#include "tcp_check.h"

ABSL_FLAG(std::string, config, "", "JSON config file with the agents");
ABSL_FLAG(std::string, slo_file, "slo.json", "file the SLO history is saved to and loaded from");
ABSL_FLAG(std::string, listen, "0.0.0.0:50051", "address to serve gRPC on");
ABSL_FLAG(int, metrics_port, 9400, "port to serve Prometheus metrics on");

namespace {

// hands the core's numbers to prometheus-cpp each time the endpoint is scraped
class CoreMetrics final : public prometheus::Collectable {
public:
    explicit CoreMetrics(const CollectorCore& core) : core_(core) {}
    std::vector<prometheus::MetricFamily> Collect() const override {
        return core_.Metrics(absl::Now());
    }

private:
    const CollectorCore& core_;
};

}  // namespace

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

    // blocked before any thread starts, so every thread inherits it and only the signal thread
    // below receives Ctrl+C and SIGTERM
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGINT);
    sigaddset(&signals, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &signals, nullptr);

    const std::string address = absl::GetFlag(FLAGS_listen);
    const std::string slo_file = absl::GetFlag(FLAGS_slo_file);
    // declared before the core, so it outlives it
    std::unique_ptr<NtfySender> sender;
    if (config->ntfy) sender = std::make_unique<NtfySender>(config->ntfy->url, config->ntfy->topic);
    else LOG(WARNING) << "no ntfy in the config, alerts are not sent";
    CollectorCore core(*config, sender.get());
    // a broken file stops startup, as starting empty would overwrite it at the next save
    if (const auto status = core.LoadSlo(slo_file, absl::Now()); !status.ok()) {
        LOG(ERROR) << status.message();
        return 1;
    }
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

    const int metrics_port = absl::GetFlag(FLAGS_metrics_port);
    const auto metrics = std::make_shared<CoreMetrics>(core);
    std::unique_ptr<prometheus::Exposer> exposer;
    // the library reports a port it can't use by throwing
    try {
        exposer = std::make_unique<prometheus::Exposer>(absl::StrCat("0.0.0.0:", metrics_port));
    } catch (const std::exception& error) {
        LOG(ERROR) << "could not serve metrics on port " << metrics_port << ": " << error.what();
        return 1;
    }
    exposer->RegisterCollectable(metrics);
    LOG(INFO) << "serving metrics on port " << metrics_port;

    auto scheduler = std::make_unique<Scheduler>(
        config->services,
        [](const Service& service) {
            if (service.type == "http") {
                return CheckHttp(service.url, service.min_status, service.max_status, service.timeout,
                                 service.bearer_token_file);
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

    const auto save = [&] {
        if (const auto status = core.SaveSlo(slo_file); !status.ok()) LOG(ERROR) << status.message();
    };
    {
        // once a second checks for agents that have gone quiet, and every 60s saves the SLO history
        const std::jthread ticker([&](const std::stop_token& stop) {
            int seconds = 0;
            while (!stop.stop_requested()) {
                core.Tick(absl::Now());
                if (++seconds % 60 == 0) save();
                std::this_thread::sleep_for(std::chrono::seconds(1));
            }
        });
        const std::jthread signal_thread([&] {
            int signal = 0;
            sigwait(&signals, &signal);
            LOG(INFO) << "shutting down";
            server->Shutdown();
        });
        server->Wait();
    }
    scheduler.reset();  // waits for running checks, so the final save has every result
    save();
}
