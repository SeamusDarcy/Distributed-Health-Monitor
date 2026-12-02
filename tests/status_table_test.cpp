#include <gtest/gtest.h>

#include "ctl/status_table.h"

namespace {

const absl::Time kNow = absl::FromUnixSeconds(1000);

dhm::AgentStatus* AddAgent(dhm::ClusterStatus& status, const std::string& name) {
    auto* agent = status.add_agents();
    agent->set_name(name);
    return agent;
}

dhm::AgentStatus* SetReport(dhm::AgentStatus* agent, int seconds_ago) {
    agent->set_state(dhm::AGENT_STATE_UP);
    agent->set_last_seen_ms(absl::ToUnixMillis(kNow - absl::Seconds(seconds_ago)));
    auto* report = agent->mutable_latest_report();
    report->set_cpu_percent(6.14);
    report->set_mem_used_percent(40.06);
    report->set_disk_used_percent(79.8);
    report->set_temperature_c(20);
    return agent;
}

}  // namespace

TEST(StatusTable, ListsHeardAndSilentAgentsInColumns) {
    dhm::ClusterStatus status;
    SetReport(AddAgent(status, "laptop"), 3);
    AddAgent(status, "pi");
    SetReport(AddAgent(status, "server"), 30)->set_state(dhm::AGENT_STATE_DOWN);

    EXPECT_EQ(FormatStatusTable(status, kNow),
              "NAME    STATE    LAST SEEN  CPU   MEM    DISK   TEMP\n"
              "laptop  UP       3s ago     6.1%  40.1%  79.8%  20.0C\n"
              "pi      UNKNOWN  never      -     -      -      -\n"
              "server  DOWN     30s ago    6.1%  40.1%  79.8%  20.0C\n");
}

TEST(StatusTable, MissingCpuAndTemperatureShowAsDashes) {
    dhm::ClusterStatus status;
    auto* agent = AddAgent(status, "laptop");
    SetReport(agent, 0);
    agent->mutable_latest_report()->clear_cpu_percent();
    agent->mutable_latest_report()->clear_temperature_c();

    EXPECT_EQ(FormatStatusTable(status, kNow),
              "NAME    STATE  LAST SEEN  CPU  MEM    DISK   TEMP\n"
              "laptop  UP     just now   -    40.1%  79.8%  -\n");
}

TEST(StatusTable, LongAgesShowMinutes) {
    dhm::ClusterStatus status;
    SetReport(AddAgent(status, "pi"), 125);

    EXPECT_NE(FormatStatusTable(status, kNow).find("2m5s ago"), std::string::npos);
}
