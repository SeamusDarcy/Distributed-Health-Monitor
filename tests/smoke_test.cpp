#include <string>
#include <vector>

#include <absl/log/log_entry.h>
#include <absl/log/log_sink.h>
#include <absl/log/log_sink_registry.h>
#include <absl/strings/str_cat.h>
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <grpcpp/grpcpp.h>

#include "agent/send_report.h"
#include "collector/monitor_service.h"

// keeps every log message, so the test can see what the collector received
class CapturedLogs : public absl::LogSink {
public:
    std::vector<std::string> messages;

    void Send(const absl::LogEntry& entry) override {
        messages.emplace_back(entry.text_message());
    }
};

TEST(Smoke, ReportReachesTheCollector) {
    MonitorService service;
    int port = 0;
    grpc::ServerBuilder builder;
    // port 0 means any free port, and the one picked is written to `port`
    builder.AddListeningPort("localhost:0", grpc::InsecureServerCredentials(), &port);
    builder.RegisterService(&service);
    const auto server = builder.BuildAndStart();
    ASSERT_TRUE(server);

    const auto stub = dhm::Monitor::NewStub(grpc::CreateChannel(
        absl::StrCat("localhost:", port), grpc::InsecureChannelCredentials()));
    dhm::HealthReport report;
    report.set_agent_name("test-agent");
    report.set_seq(7);

    CapturedLogs logs;
    absl::AddLogSink(&logs);
    const absl::Status status = SendReport(*stub, report);
    absl::RemoveLogSink(&logs);

    EXPECT_TRUE(status.ok()) << status;
    EXPECT_THAT(logs.messages,
                testing::Contains(testing::HasSubstr("report from test-agent: seq=7")));
}
