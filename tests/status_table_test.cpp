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

TEST(StatusTable, ListsServicesUnderTheAgents) {
    dhm::ClusterStatus status;
    SetReport(AddAgent(status, "pi"), 3);
    auto* passed = status.add_services();
    passed->set_name("web-local");
    passed->set_type("tcp");
    passed->set_last_check_passed(true);
    passed->set_last_latency_ms(12);
    auto* failed = status.add_services();
    failed->set_name("closed-port");
    failed->set_type("tcp");
    failed->set_last_check_passed(false);
    failed->set_last_latency_ms(1);
    failed->set_last_error("Connection refused");
    auto* unchecked = status.add_services();
    unchecked->set_name("new");
    unchecked->set_type("tcp");

    EXPECT_EQ(FormatStatusTable(status, kNow),
              "NAME  STATE  LAST SEEN  CPU   MEM    DISK   TEMP\n"
              "pi    UP     3s ago     6.1%  40.1%  79.8%  20.0C\n"
              "\n"
              "NAME         TYPE  RESULT  LATENCY  ERROR\n"
              "web-local    tcp   passed  12ms     -\n"
              "closed-port  tcp   failed  1ms      Connection refused\n"
              "new          tcp   -       -        -\n");
}
