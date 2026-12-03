#include <memory>
#include <string>
#include <vector>

#include "absl/log/log_entry.h"
#include "absl/log/log_sink.h"
#include "absl/log/log_sink_registry.h"
#include "absl/strings/str_cat.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <grpcpp/grpcpp.h>

#include "agent/grpc_transport.h"
#include "collector/collector_core.h"
#include "collector/monitor_service.h"

// keeps every log message, so the test can see what the collector received
class CapturedLogs : public absl::LogSink {
public:
    std::vector<std::string> messages;

    void Send(const absl::LogEntry& entry) override {
        messages.emplace_back(entry.text_message());
    }
};

// a collector listening on a free port, and a transport connected to it
class SmokeTest : public testing::Test {
protected:
    // spelled out, as two bare strings in braces would be read as the start and end of a list
    CollectorCore core{Config{std::vector<std::string>{"test-agent", "silent-agent"}}};
    MonitorService service{core};
    std::unique_ptr<grpc::Server> server;
    std::unique_ptr<GrpcTransport> transport;
    std::unique_ptr<dhm::Monitor::Stub> stub;

    void SetUp() override {
        int port = 0;
        grpc::ServerBuilder builder;
        // port 0 means any free port, and the one picked is written to `port`
        builder.AddListeningPort("localhost:0", grpc::InsecureServerCredentials(), &port);
        builder.RegisterService(&service);
        server = builder.BuildAndStart();
        ASSERT_TRUE(server);
        const auto channel = grpc::CreateChannel(absl::StrCat("localhost:", port),
                                                 grpc::InsecureChannelCredentials());
        transport = std::make_unique<GrpcTransport>(channel);
        stub = dhm::Monitor::NewStub(channel);
    }

    static dhm::HealthReport ValidReport() {
        dhm::HealthReport report;
        report.set_agent_name("test-agent");
        report.set_seq(7);
        report.set_interval_ms(10000);
        return report;
    }
};

TEST_F(SmokeTest, ReportReachesTheCollector) {
    CapturedLogs logs;
    absl::AddLogSink(&logs);
    const absl::Status status = transport->Send(ValidReport());
    absl::RemoveLogSink(&logs);

    EXPECT_TRUE(status.ok()) << status;
    EXPECT_THAT(logs.messages,
                testing::Contains(testing::HasSubstr("report from test-agent: seq=7")));
}

TEST_F(SmokeTest, BadReportIsRejectedAndTheCollectorKeepsRunning) {
    auto bad = ValidReport();
    bad.set_agent_name("lapotp");

    const absl::Status rejected = transport->Send(bad);

    EXPECT_EQ(rejected.code(), absl::StatusCode::kInvalidArgument);
    EXPECT_THAT(rejected.message(), testing::HasSubstr("lapotp"));
    EXPECT_TRUE(transport->Send(ValidReport()).ok());
}

TEST_F(SmokeTest, StatusListsEveryConfiguredAgentIncludingSilentOnes) {
    ASSERT_TRUE(transport->Send(ValidReport()).ok());

    grpc::ClientContext context;
    dhm::ClusterStatus status;
    ASSERT_TRUE(stub->GetStatus(&context, dhm::StatusRequest(), &status).ok());

    ASSERT_EQ(status.agents_size(), 2);
    EXPECT_EQ(status.agents(0).name(), "silent-agent");
    EXPECT_FALSE(status.agents(0).has_last_seen_ms());
    EXPECT_EQ(status.agents(1).name(), "test-agent");
    EXPECT_TRUE(status.agents(1).has_last_seen_ms());
    EXPECT_EQ(status.agents(1).latest_report().seq(), 7);
}
