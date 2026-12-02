#include <memory>
#include <vector>

#include <gtest/gtest.h>
#include <grpcpp/grpcpp.h>

#include "fixtures.h"
#include "watchdog/watchdog.h"

namespace {

class FakeNotifier : public Notifier {
public:
    void Send(const Alert& alert) override { alerts.push_back(alert); }
    std::vector<Alert> alerts;
};

class FakeCollector final : public dhm::Monitor::Service {
    grpc::Status GetStatus(grpc::ServerContext*, const dhm::StatusRequest*,
                           dhm::ClusterStatus*) override {
        return grpc::Status::OK;
    }
};

std::unique_ptr<dhm::Monitor::Stub> StubFor(int port) {
    return dhm::Monitor::NewStub(grpc::CreateChannel("127.0.0.1:" + std::to_string(port),
                                                     grpc::InsecureChannelCredentials()));
}

}  // namespace

TEST(Watchdog, AReplyIsASuccess) {
    FakeCollector collector;
    int port = 0;
    grpc::ServerBuilder builder;
    builder.AddListeningPort("127.0.0.1:0", grpc::InsecureServerCredentials(), &port);
    builder.RegisterService(&collector);
    const auto server = builder.BuildAndStart();

    EXPECT_TRUE(CallStatus(*StubFor(port)).ok());
}

TEST(Watchdog, ACallWithNoReplyFailsAfter3s) {
    Listener silent;  // takes the connection and never answers, like a frozen collector

    const absl::Time start = absl::Now();
    const absl::Status result = CallStatus(*StubFor(silent.port()));

    EXPECT_EQ(result.code(), absl::StatusCode::kDeadlineExceeded);
    EXPECT_GE(absl::Now() - start, absl::Seconds(3) - absl::Milliseconds(50));
    EXPECT_LT(absl::Now() - start, absl::Seconds(4));
}

TEST(Watchdog, ThreeFailuresAlertOnceAndTwoSuccessesResolve) {
    FakeNotifier notifier;
    absl::Status next;
    Watchdog watchdog([&next] { return next; }, notifier);
    absl::Time at = absl::UnixEpoch();
    const auto call = [&](const absl::Status& result) {
        next = result;
        watchdog.Check(at += absl::Seconds(30));
    };
    const absl::Status down = absl::UnavailableError("Connection refused");

    call(down);
    call(down);
    EXPECT_TRUE(notifier.alerts.empty());
    call(down);
    call(down);
    ASSERT_EQ(notifier.alerts.size(), 1);
    EXPECT_EQ(notifier.alerts[0].subject, "collector");
    EXPECT_TRUE(notifier.alerts[0].firing);
    EXPECT_EQ(notifier.alerts[0].error, "Connection refused");

    call(absl::OkStatus());
    EXPECT_EQ(notifier.alerts.size(), 1);
    call(absl::OkStatus());
    ASSERT_EQ(notifier.alerts.size(), 2);
    EXPECT_FALSE(notifier.alerts[1].firing);
    EXPECT_EQ(notifier.alerts[1].duration, absl::Seconds(90));
}
