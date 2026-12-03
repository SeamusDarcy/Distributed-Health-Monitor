#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <poll.h>

#include "absl/time/clock.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include "collector/ntfy_sender.h"
#include "fixtures.h"

using testing::HasSubstr;

namespace {

// answers the first `failures` requests with 500 and the rest with 200, keeping each request
class FakeNtfy {
public:
    explicit FakeNtfy(int failures) : failures_(failures), thread_([this](const std::stop_token& stop) { Serve(stop); }) {}

    std::string url() const { return "http://127.0.0.1:" + std::to_string(listener_.port()); }

    std::vector<std::string> requests() {
        const std::lock_guard lock(mutex_);
        return requests_;
    }

private:
    void Serve(const std::stop_token& stop) {
        while (!stop.stop_requested()) {
            pollfd wait{.fd = listener_.fd(), .events = POLLIN};
            if (poll(&wait, 1, 50) <= 0) continue;
            const int client = accept(listener_.fd(), nullptr, nullptr);
            char buffer[4096];
            const ssize_t size = recv(client, buffer, sizeof(buffer), 0);
            size_t count;
            {
                const std::lock_guard lock(mutex_);
                requests_.emplace_back(buffer, std::max<ssize_t>(size, 0));
                count = requests_.size();
            }
            const std::string response = count <= static_cast<size_t>(failures_)
                ? "HTTP/1.1 500 X\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"
                : "HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            send(client, response.data(), response.size(), 0);
            close(client);
        }
    }

    Listener listener_;
    const int failures_;
    std::mutex mutex_;
    std::vector<std::string> requests_;
    std::jthread thread_;  // last, so it stops before anything it uses is destroyed
};

const std::vector<absl::Duration> kShortWaits = {absl::Milliseconds(10), absl::Milliseconds(20),
                                                 absl::Milliseconds(30)};

// waits until the server has `count` requests, or gives up after 5s
std::vector<std::string> WaitForRequests(FakeNtfy& server, size_t count) {
    for (int i = 0; i < 500 && server.requests().size() < count; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return server.requests();
}

}  // namespace

TEST(NtfySender, PostsAFiringAlertAsHighPriorityWithTheError) {
    FakeNtfy server(0);
    NtfySender sender(server.url(), "my-topic", kShortWaits);

    sender.Send({.subject = "web", .firing = true, .error = "Connection refused"});

    const auto requests = WaitForRequests(server, 1);
    ASSERT_EQ(requests.size(), 1);
    EXPECT_THAT(requests[0], HasSubstr("POST /my-topic HTTP/1.1"));
    EXPECT_THAT(requests[0], HasSubstr("Title: [DOWN] web"));
    EXPECT_THAT(requests[0], HasSubstr("Priority: high"));
    EXPECT_THAT(requests[0], testing::EndsWith("Connection refused"));
}

TEST(NtfySender, PostsAResolvedAlertWithTheDuration) {
    FakeNtfy server(0);
    NtfySender sender(server.url(), "my-topic", kShortWaits);

    sender.Send({.subject = "web", .firing = false, .duration = absl::Seconds(125)});

    const auto requests = WaitForRequests(server, 1);
    ASSERT_EQ(requests.size(), 1);
    EXPECT_THAT(requests[0], HasSubstr("Title: [RESOLVED] web"));
    EXPECT_THAT(requests[0], testing::Not(HasSubstr("Priority: high")));
    EXPECT_THAT(requests[0], testing::EndsWith("Lasted 2m5s"));
}

TEST(NtfySender, RetriesAFailedPostUntilItWorksThenStops) {
    FakeNtfy server(2);
    NtfySender sender(server.url(), "t", kShortWaits);

    sender.Send({.subject = "web", .firing = true});

    EXPECT_EQ(WaitForRequests(server, 3).size(), 3);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    EXPECT_EQ(server.requests().size(), 3);  // no fourth try after it worked
}

TEST(NtfySender, GivesUpAfterTheLastRetryAndGoesOnWithTheNextAlert) {
    FakeNtfy server(4);  // the first alert's 4 tries all fail
    NtfySender sender(server.url(), "t", kShortWaits);

    sender.Send({.subject = "first", .firing = true});
    sender.Send({.subject = "second", .firing = true});

    const auto requests = WaitForRequests(server, 5);
    ASSERT_EQ(requests.size(), 5);
    EXPECT_THAT(requests[3], HasSubstr("[DOWN] first"));
    EXPECT_THAT(requests[4], HasSubstr("[DOWN] second"));
}

TEST(NtfySender, SendReturnsAtOnceWhileTheServerIsDown) {
    NtfySender sender("http://127.0.0.1:1", "t");  // the default waits, 1s then 5s then 30s

    const absl::Time start = absl::Now();
    sender.Send({.subject = "web", .firing = true});

    EXPECT_LT(absl::Now() - start, absl::Milliseconds(100));
}  // and the destructor doesn't wait out the 30s either

TEST(NtfySender, RetriesAfter1s5sAnd30sByDefault) {
    EXPECT_THAT(NtfySender::DefaultWaits(),
                testing::ElementsAre(absl::Seconds(1), absl::Seconds(5), absl::Seconds(30)));
}
