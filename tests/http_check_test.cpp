#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <atomic>
#include <string>
#include <thread>

#include <poll.h>

#include "collector/http_check.h"
#include "fixtures.h"

using testing::HasSubstr;

namespace {

// answers every request on localhost with one status, and counts the requests
class FakeHttpServer {
public:
    explicit FakeHttpServer(int status, std::string location = "")
        : response_("HTTP/1.1 " + std::to_string(status) + " X\r\nContent-Length: 0\r\nConnection: close\r\n" +
                    (location.empty() ? "" : "Location: " + location + "\r\n") + "\r\n"),
          thread_([this](const std::stop_token& stop) { Serve(stop); }) {}

    std::string url() const { return "http://127.0.0.1:" + std::to_string(listener_.port()) + "/"; }
    int requests() const { return requests_; }

private:
    void Serve(const std::stop_token& stop) {
        while (!stop.stop_requested()) {
            pollfd wait{.fd = listener_.fd(), .events = POLLIN};
            if (poll(&wait, 1, 50) <= 0) continue;
            const int client = accept(listener_.fd(), nullptr, nullptr);
            char request[2048];
            recv(client, request, sizeof(request), 0);
            ++requests_;
            send(client, response_.data(), response_.size(), 0);
            close(client);
        }
    }

    Listener listener_;
    const std::string response_;
    std::atomic<int> requests_ = 0;
    std::jthread thread_;  // last, so it stops before anything it uses is destroyed
};

CheckResult CheckStatus(int status, int min_status = 200, int max_status = 399) {
    FakeHttpServer server(status);
    return CheckHttp(server.url(), min_status, max_status, absl::Seconds(2));
}

}  // namespace

TEST(HttpCheck, PassesOnAStatusInRangeAndRecordsTheTime) {
    FakeHttpServer server(200);

    const CheckResult result = CheckHttp(server.url(), 200, 399, absl::Seconds(2));

    EXPECT_TRUE(result.passed);
    EXPECT_EQ(result.error, "");
    EXPECT_GT(result.latency, absl::ZeroDuration());
    EXPECT_EQ(server.requests(), 1);
}

TEST(HttpCheck, TheRangeIncludesBothEnds) {
    EXPECT_TRUE(CheckStatus(200).passed);
    EXPECT_TRUE(CheckStatus(399).passed);
    EXPECT_FALSE(CheckStatus(400).passed);
    EXPECT_FALSE(CheckStatus(200, 201, 299).passed);
    EXPECT_TRUE(CheckStatus(503, 500, 599).passed);
}

TEST(HttpCheck, FailsWithTheStatusItGot) {
    const CheckResult result = CheckStatus(404);

    EXPECT_FALSE(result.passed);
    EXPECT_THAT(result.error, HasSubstr("status 404"));
    EXPECT_THAT(result.error, HasSubstr("200 to 399"));
}

TEST(HttpCheck, RedirectIsJudgedByItsOwnStatus) {
    FakeHttpServer server(302, "/elsewhere");

    EXPECT_TRUE(CheckHttp(server.url(), 200, 399, absl::Seconds(2)).passed);
    const CheckResult strict = CheckHttp(server.url(), 200, 299, absl::Seconds(2));

    EXPECT_FALSE(strict.passed);
    EXPECT_THAT(strict.error, HasSubstr("status 302"));
    // one request per check, so the Location was never followed
    EXPECT_EQ(server.requests(), 2);
}

TEST(HttpCheck, FailsWithAConnectionErrorWhenNothingIsListening) {
    int closed_port;
    {
        Listener listener;
        closed_port = listener.port();
    }

    const CheckResult result =
        CheckHttp("http://127.0.0.1:" + std::to_string(closed_port) + "/", 200, 399, absl::Seconds(2));

    EXPECT_FALSE(result.passed);
    EXPECT_THAT(result.error, HasSubstr("connect"));
}

TEST(HttpCheck, FailsWithTimeoutWhenNoAnswerComes) {
    // the connection is made by the kernel, but nobody ever answers
    Listener listener;

    const CheckResult result = CheckHttp("http://127.0.0.1:" + std::to_string(listener.port()) + "/", 200, 399,
                                         absl::Milliseconds(200));

    EXPECT_FALSE(result.passed);
    EXPECT_THAT(result.error, HasSubstr("timed out"));
    EXPECT_GE(result.latency, absl::Milliseconds(150));
}
