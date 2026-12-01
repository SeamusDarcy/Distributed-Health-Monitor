#include <numeric>
#include <vector>

#include <gtest/gtest.h>

#include "agent/agent_core.h"
#include "fixtures.h"

// keeps reports instead of sending them, and fails while `up` is false
class FakeTransport : public Transport {
public:
    std::vector<dhm::HealthReport> sent;
    bool up = true;

    absl::Status Send(const dhm::HealthReport& report) override {
        if (!up) {
            return absl::UnavailableError("collector is down");
        }
        sent.push_back(report);
        return absl::OkStatus();
    }
};

class AgentCoreTest : public testing::Test {
protected:
    FakeTransport transport;
    AgentCore agent{ReportBuilder("pi", absl::Seconds(10), ReportFixtures(), testing::TempDir()),
                    absl::Seconds(10), transport};
    const absl::Time start = absl::FromUnixSeconds(1000);

    // ticks at this many seconds after the start, and returns how many reports have been sent
    std::size_t SentAfterTickAt(double seconds) {
        agent.Tick(start + absl::Seconds(seconds));
        return transport.sent.size();
    }

    // makes `missed` reports while the collector is down, then one more once it's back,
    // and returns the numbers of the reports that arrive
    std::vector<std::uint64_t> SeqsSentAfterOutage(int missed) {
        transport.up = false;
        for (int i = 0; i < missed; ++i) {
            SentAfterTickAt(i * 10);
        }
        transport.up = true;
        SentAfterTickAt(missed * 10);

        std::vector<std::uint64_t> seqs;
        for (const auto& report : transport.sent) {
            seqs.push_back(report.seq());
        }
        return seqs;
    }
};

// the whole numbers from first to last
std::vector<std::uint64_t> Range(std::uint64_t first, std::uint64_t last) {
    std::vector<std::uint64_t> numbers(last - first + 1);
    std::iota(numbers.begin(), numbers.end(), first);
    return numbers;
}

TEST_F(AgentCoreTest, SendsOnTheFirstTickThenEveryInterval) {
    EXPECT_EQ(SentAfterTickAt(0), 1);
    EXPECT_EQ(SentAfterTickAt(9.9), 1);
    EXPECT_EQ(SentAfterTickAt(10), 2);
    EXPECT_EQ(transport.sent.back().sent_at_ms(), 1010000);
}

TEST_F(AgentCoreTest, LateTickDoesNotMoveTheSchedule) {
    SentAfterTickAt(0);
    EXPECT_EQ(SentAfterTickAt(13), 2);
    EXPECT_EQ(SentAfterTickAt(20), 3);
}

TEST_F(AgentCoreTest, ClockJumpForwardSendsOnlyOneReport) {
    SentAfterTickAt(0);
    EXPECT_EQ(SentAfterTickAt(100), 2);
    EXPECT_EQ(SentAfterTickAt(100.1), 2);
    EXPECT_EQ(SentAfterTickAt(110), 3);
}

TEST_F(AgentCoreTest, ClockSetBackDoesNotStopReports) {
    SentAfterTickAt(0);
    EXPECT_EQ(SentAfterTickAt(-100), 2);
    EXPECT_EQ(SentAfterTickAt(-90), 3);
}

TEST_F(AgentCoreTest, NumbersReportsFromOne) {
    SentAfterTickAt(0);
    SentAfterTickAt(10);
    SentAfterTickAt(20);

    ASSERT_EQ(transport.sent.size(), 3);
    EXPECT_EQ(transport.sent[0].seq(), 1);
    EXPECT_EQ(transport.sent[1].seq(), 2);
    EXPECT_EQ(transport.sent[2].seq(), 3);
}

TEST_F(AgentCoreTest, KeepsThirtyUnsentReportsAndSendsOldestFirst) {
    EXPECT_EQ(SeqsSentAfterOutage(29), Range(1, 30));
}

TEST_F(AgentCoreTest, DropsTheOldestReportWhenFull) {
    EXPECT_EQ(SeqsSentAfterOutage(30), Range(2, 31));
}

TEST_F(AgentCoreTest, KeepsAReportUntilItIsAcknowledged) {
    transport.up = false;
    SentAfterTickAt(0);
    transport.up = true;
    EXPECT_EQ(SentAfterTickAt(10), 2);
    // acknowledged reports are gone, so only the new one is sent
    EXPECT_EQ(SentAfterTickAt(20), 3);
    EXPECT_EQ(transport.sent.back().seq(), 3);
}
