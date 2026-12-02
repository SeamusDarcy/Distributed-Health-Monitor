#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <vector>

#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>

#include "collector/tcp_check.h"
#include "fixtures.h"

using testing::HasSubstr;

TEST(TcpCheck, PassesWhenSomethingIsListening) {
    Listener listener;

    const CheckResult result = CheckTcp("127.0.0.1", listener.port(), absl::Seconds(2));

    EXPECT_TRUE(result.passed);
    EXPECT_EQ(result.error, "");
    EXPECT_GE(result.latency, absl::ZeroDuration());
}

TEST(TcpCheck, FailsWithRefusedWhenNothingIsListening) {
    int closed_port;
    {
        Listener listener;
        closed_port = listener.port();
    }

    const CheckResult result = CheckTcp("127.0.0.1", closed_port, absl::Seconds(2));

    EXPECT_FALSE(result.passed);
    EXPECT_THAT(result.error, HasSubstr("refused"));
}

TEST(TcpCheck, FailsWithTimeoutWhenTheConnectNeverFinishes) {
    // nobody accepts and the backlog is 0, so the extra connections are left waiting
    Listener listener(0);
    std::vector<int> fillers;
    for (int i = 0; i < 4; ++i) {
        const int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
        sockaddr_in address{.sin_family = AF_INET, .sin_port = htons(listener.port())};
        inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
        connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address));
        fillers.push_back(fd);
    }

    const CheckResult result = CheckTcp("127.0.0.1", listener.port(), absl::Milliseconds(200));

    for (const int fd : fillers) close(fd);
    EXPECT_FALSE(result.passed);
    EXPECT_THAT(result.error, HasSubstr("timed out"));
    EXPECT_GE(result.latency, absl::Milliseconds(150));
}
