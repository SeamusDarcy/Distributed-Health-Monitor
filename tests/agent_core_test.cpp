#include <functional>
#include <numeric>
#include <set>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "agent/agent_core.h"
#include "fixtures.h"

// keeps reports instead of sending them, and fails while `up` is false
class FakeTransport : public Transport {
public:
    std::vector<dhm::HealthReport> sent;
    bool up = true;
    int attempts = 0;
    std::function<void()> during_next_send;

    absl::Status Send(const dhm::HealthReport& report) override {
        ++attempts;
        if (const auto action = std::exchange(during_next_send, nullptr)) {
            action();
        }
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
        agent.SampleTick(start + absl::Seconds(seconds));
        agent.SendTick(start + absl::Seconds(seconds));
        // ticks come every 100ms, so another follows straight after a failed send
        agent.SendTick(start + absl::Seconds(seconds));
        return transport.sent.size();
    }

    // checks that after an attempt at `last`, the next comes `delay` later, give or take 20%,
    // and returns the time it was seen
    double ExpectRetry(double last, double delay) {
        const int attempts = transport.attempts;
        SentAfterTickAt(last + delay * 0.79);
        EXPECT_EQ(transport.attempts, attempts) << "retried early, delay " << delay;
        SentAfterTickAt(last + delay * 1.21);
        EXPECT_EQ(transport.attempts, attempts + 1) << "retried late, delay " << delay;
        return last + delay * 1.21;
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
        // the last retry wait can run up to 2s past the interval
        SentAfterTickAt(missed * 10 + 2);
        return SentSeqs();
    }

    std::vector<std::uint64_t> SentSeqs() const {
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

TEST_F(AgentCoreTest, RetryDelayDoublesFromOneSecondUpToTheInterval) {
    transport.up = false;
    SentAfterTickAt(0);

    double last = 0;
    for (const double delay : {1, 2, 4, 8, 10, 10}) {
        last = ExpectRetry(last, delay);
    }
}

TEST_F(AgentCoreTest, RetryDelayStartsWhenTheSendHasFailed) {
    transport.up = false;
    agent.SampleTick(start);
    agent.SendTick(start);
    // the send took 2s to fail, so this is the first tick after it
    agent.SendTick(start + absl::Seconds(2));

    EXPECT_EQ(transport.attempts, 1);
    ExpectRetry(2, 1);
}

TEST_F(AgentCoreTest, SuccessResetsTheRetryDelay) {
    transport.up = false;
    SentAfterTickAt(0);
    const double second = ExpectRetry(0, 1);
    transport.up = true;
    ExpectRetry(second, 2);

    transport.up = false;
    SentAfterTickAt(10);
    ExpectRetry(10, 1);
}

TEST_F(AgentCoreTest, RetryDelaysAreJittered) {
    transport.up = false;
    std::set<int> waits;  // in tenths of a second
    int last = 0;
    for (int tenth = 0; tenth <= 2000; ++tenth) {
        const int attempts = transport.attempts;
        SentAfterTickAt(tenth / 10.0);
        if (transport.attempts > attempts) {
            waits.insert(tenth - last);
            last = tenth;
        }
    }
    // without jitter there would only be the waits 0, 1s, 2s, 4s, 8s and 10s
    EXPECT_GT(waits.size(), 6);
}

TEST_F(AgentCoreTest, KeepsSamplingWhileASendIsStuck) {
    // calling SampleTick here would hang if the lock was held while sending
    transport.during_next_send = [this] {
        for (const int seconds : {10, 20, 30}) {
            agent.SampleTick(start + absl::Seconds(seconds));
        }
    };

    SentAfterTickAt(0);

    EXPECT_EQ(SentSeqs(), Range(1, 4));
}

TEST_F(AgentCoreTest, ReportDroppedWhileSendingDoesNotTakeAnotherWithIt) {
    // 30 new reports fill the buffer, which drops report 1 while it's being sent
    transport.during_next_send = [this] {
        for (int i = 1; i <= 30; ++i) {
            agent.SampleTick(start + absl::Seconds(i * 10));
        }
    };

    SentAfterTickAt(0);

    EXPECT_EQ(SentSeqs(), Range(1, 31));
}
