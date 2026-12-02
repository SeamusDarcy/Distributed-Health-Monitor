#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <atomic>
#include <thread>

#include <poll.h>

#include "collector/dns_check.h"
#include "fixtures.h"

using testing::HasSubstr;

namespace {

// a reply header: the ID, flags, 1 question, then the number of answers
std::string Reply(int id, int flags, int answers) {
    std::string reply;
    for (const int value : {id, flags, 1, answers, 0, 0}) {
        reply.push_back(static_cast<char>(value >> 8));
        reply.push_back(static_cast<char>(value & 0xFF));
    }
    return reply;
}

// a UDP socket on localhost that answers each query with the reply built from the query's ID
class FakeDnsServer {
public:
    explicit FakeDnsServer(std::function<std::string(int)> make_reply)
        : fd_(socket(AF_INET, SOCK_DGRAM, 0)), make_reply_(std::move(make_reply)) {
        sockaddr_in address{.sin_family = AF_INET, .sin_port = 0};
        inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
        bind(fd_, reinterpret_cast<sockaddr*>(&address), sizeof(address));
        socklen_t size = sizeof(address);
        getsockname(fd_, reinterpret_cast<sockaddr*>(&address), &size);
        port_ = ntohs(address.sin_port);
        thread_ = std::jthread([this](const std::stop_token& stop) {
            while (!stop.stop_requested()) {
                pollfd wait{.fd = fd_, .events = POLLIN};
                if (poll(&wait, 1, 20) <= 0) continue;
                char buffer[512];
                sockaddr_storage from{};
                socklen_t from_size = sizeof(from);
                const ssize_t size = recvfrom(fd_, buffer, sizeof(buffer), 0, reinterpret_cast<sockaddr*>(&from), &from_size);
                if (size < 2) continue;
                queries_ = std::string(buffer, size);
                const int id = (static_cast<unsigned char>(buffer[0]) << 8) | static_cast<unsigned char>(buffer[1]);
                const std::string reply = make_reply_(id);
                if (!reply.empty()) sendto(fd_, reply.data(), reply.size(), 0, reinterpret_cast<sockaddr*>(&from), from_size);
            }
        });
    }
    ~FakeDnsServer() {
        thread_.request_stop();
        thread_.join();
        close(fd_);
    }
    int port() const { return port_; }
    // the last query received, only read after the check has finished
    std::string last_query() const { return queries_; }

private:
    int fd_;
    int port_ = 0;
    std::function<std::string(int)> make_reply_;
    std::string queries_;
    std::jthread thread_;
};

}  // namespace

TEST(DnsCheck, BuildsAnARecordQueryFromBytes) {
    const auto query = BuildDnsQuery(0x1234, "example.com");

    ASSERT_TRUE(query.ok());
    const std::string expected("\x12\x34\x01\x00\x00\x01\x00\x00\x00\x00\x00\x00"
                               "\x07" "example\x03" "com\x00"
                               "\x00\x01\x00\x01", 29);
    EXPECT_EQ(*query, expected);
    EXPECT_EQ(*BuildDnsQuery(0x1234, "example.com."), expected);
}

TEST(DnsCheck, RefusesANameDnsCantCarry) {
    for (const std::string& name : {std::string(""), std::string("."), std::string("a..b"),
                                    std::string(64, 'a') + ".com", std::string(130, 'a') + "." + std::string(130, 'b')}) {
        EXPECT_FALSE(BuildDnsQuery(1, name).ok()) << name;
    }
}

TEST(DnsCheck, AReplyPassesOnlyWithTheIdNoerrorAndAnAnswer) {
    EXPECT_EQ(JudgeDnsReply(Reply(7, 0x8180, 1), 7), "");
    EXPECT_THAT(JudgeDnsReply(Reply(8, 0x8180, 1), 7), HasSubstr("ID 8, expected 7"));
    EXPECT_THAT(JudgeDnsReply(Reply(7, 0x8183, 0), 7), HasSubstr("NXDOMAIN"));
    EXPECT_THAT(JudgeDnsReply(Reply(7, 0x8182, 0), 7), HasSubstr("SERVFAIL"));
    EXPECT_THAT(JudgeDnsReply(Reply(7, 0x8185, 0), 7), HasSubstr("REFUSED"));
    EXPECT_THAT(JudgeDnsReply(Reply(7, 0x8180, 0), 7), HasSubstr("no answers"));
    EXPECT_THAT(JudgeDnsReply("short", 7), HasSubstr("too short"));
}

TEST(DnsCheck, PassesAgainstAServerThatAnswers) {
    FakeDnsServer server([](int id) { return Reply(id, 0x8180, 1); });

    const CheckResult result = CheckDns("127.0.0.1", server.port(), "example.com", absl::Seconds(2));

    EXPECT_TRUE(result.passed) << result.error;
    EXPECT_GT(result.latency, absl::ZeroDuration());
    EXPECT_EQ(server.last_query().substr(12, 8), "\x07" "example");
}

TEST(DnsCheck, FailsWithTheReasonTheServerGives) {
    FakeDnsServer nxdomain([](int id) { return Reply(id, 0x8183, 0); });
    FakeDnsServer wrong_id([](int id) { return Reply(id + 1, 0x8180, 1); });

    EXPECT_THAT(CheckDns("127.0.0.1", nxdomain.port(), "no-such-name.invalid", absl::Seconds(2)).error,
                HasSubstr("NXDOMAIN"));
    EXPECT_THAT(CheckDns("127.0.0.1", wrong_id.port(), "example.com", absl::Seconds(2)).error, HasSubstr("ID"));
}

TEST(DnsCheck, FailsWithTimeoutWhenNothingAnswers) {
    FakeDnsServer silent([](int) { return std::string(); });

    const CheckResult result = CheckDns("127.0.0.1", silent.port(), "example.com", absl::Milliseconds(200));

    EXPECT_FALSE(result.passed);
    EXPECT_THAT(result.error, HasSubstr("timed out"));
    EXPECT_GE(result.latency, absl::Milliseconds(150));
}
