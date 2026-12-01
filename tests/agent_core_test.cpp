#include <vector>

#include <gtest/gtest.h>

#include "agent/agent_core.h"
#include "fixtures.h"

// keeps every report it's given instead of sending it
class FakeTransport : public Transport {
public:
    std::vector<dhm::HealthReport> sent;

    absl::Status Send(const dhm::HealthReport& report) override {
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
};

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
