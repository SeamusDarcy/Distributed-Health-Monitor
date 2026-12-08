#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <prometheus/text_serializer.h>

#include "collector/collector_core.h"

using testing::HasSubstr;
using testing::Not;

const absl::Time kStart = absl::FromUnixSeconds(60000);

class MetricsTest : public testing::Test {
protected:
    static Config TestConfig() {
        Config config;
        config.agents = {"pi", "laptop"};
        config.services = {{.name = "web", .type = "http", .slo_target = 99}};
        return config;
    }

    CollectorCore core{TestConfig()};

    // the text the endpoint would serve
    std::string Text() const { return prometheus::TextSerializer().Serialize(core.Metrics(kStart)); }

    void Report(const std::string& name) {
        dhm::HealthReport report;
        report.set_agent_name(name);
        report.set_seq(1);
        report.set_interval_ms(10000);
        report.set_cpu_percent(25);
        report.set_mem_used_percent(40);
        report.set_disk_used_percent(60);
        report.set_temperature_c(51);
        report.set_uptime_s(3600);
        core.OnReport(report, kStart).IgnoreError();
    }

    void Check(bool passed, int latency_ms) {
        const CheckResult result{passed, absl::Milliseconds(latency_ms), passed ? "" : "refused"};
        ASSERT_TRUE(core.OnCheckResult("web", result, kStart).ok());
    }
};

TEST_F(MetricsTest, AgentUpIsOneForUpAndMinusOneForUnknown) {
    Report("pi");

    EXPECT_THAT(Text(), HasSubstr("dhm_agent_up{agent=\"pi\"} 1\n"));
    EXPECT_THAT(Text(), HasSubstr("dhm_agent_up{agent=\"laptop\"} -1\n"));
}

TEST_F(MetricsTest, ADownAgentIsZeroAndItsOldNumbersAreLeftOut) {
    Report("pi");
    core.Tick(kStart + absl::Seconds(30));

    EXPECT_THAT(Text(), HasSubstr("dhm_agent_up{agent=\"pi\"} 0\n"));
    EXPECT_THAT(Text(), HasSubstr("dhm_incident_open{subject=\"pi\"} 1\n"));
    EXPECT_THAT(Text(), Not(HasSubstr("dhm_agent_cpu_percent{")));
}

TEST_F(MetricsTest, ExportsEachMachineMetricByAgent) {
    Report("pi");

    for (const char* line :
         {"dhm_agent_cpu_percent{agent=\"pi\"} 25\n",
          "dhm_agent_memory_used_percent{agent=\"pi\"} 40\n",
          "dhm_agent_disk_used_percent{agent=\"pi\"} 60\n",
          "dhm_agent_temperature_celsius{agent=\"pi\"} 51\n",
          "dhm_agent_uptime_seconds{agent=\"pi\"} 3600\n"}) {
        EXPECT_THAT(Text(), HasSubstr(line));
    }
}

TEST_F(MetricsTest, AnUnsetCpuAndTemperatureAreLeftOut) {
    dhm::HealthReport report;
    report.set_agent_name("pi");
    report.set_interval_ms(10000);
    ASSERT_TRUE(core.OnReport(report, kStart).ok());

    EXPECT_THAT(Text(), Not(HasSubstr("dhm_agent_cpu_percent{")));
    EXPECT_THAT(Text(), Not(HasSubstr("dhm_agent_temperature_celsius{")));
}

TEST_F(MetricsTest, CountsRejectedReportsByReason) {
    Report("lapotp");

    EXPECT_THAT(Text(), HasSubstr("dhm_rejected_reports_total{reason=\"unknown_agent\"} 1\n"));
    EXPECT_THAT(Text(), HasSubstr("dhm_rejected_reports_total{reason=\"interval_ms\"} 0\n"));
}

TEST_F(MetricsTest, ExportsCheckSuccessSloNumbersAndIncidents) {
    for (int i = 0; i < 3; ++i) Check(false, 20);

    for (const char* line : {"dhm_check_success{service=\"web\",type=\"http\"} 0\n",
                             "dhm_slo_uptime_percent{service=\"web\"} 0\n",
                             "dhm_slo_target_percent{service=\"web\"} 99\n",
                             "dhm_slo_budget_remaining_percent{service=\"web\"} ",
                             "dhm_slo_burn_rate{service=\"web\",window=\"1h\"} ",
                             "dhm_slo_burn_rate{service=\"web\",window=\"6h\"} ",
                             "dhm_incident_open{subject=\"web\"} 1\n",
                             "dhm_incident_open{subject=\"pi disk\"} 0\n",
                             "dhm_incident_open{subject=\"web fast burn\"} 0\n",
                             "dhm_incident_open{subject=\"web slow burn\"} 0\n"}) {
        EXPECT_THAT(Text(), HasSubstr(line));
    }
}

TEST_F(MetricsTest, CheckDurationIsAHistogramByServiceAndType) {
    Check(true, 20);
    Check(true, 2000);

    for (const char* line :
         {"# TYPE dhm_check_duration_seconds histogram\n",
          "dhm_check_duration_seconds_count{service=\"web\",type=\"http\"} 2\n",
          "dhm_check_duration_seconds_bucket{service=\"web\",type=\"http\",le=\"0.025\"} 1\n",
          "dhm_check_duration_seconds_bucket{service=\"web\",type=\"http\",le=\"2.5\"} 2\n"}) {
        EXPECT_THAT(Text(), HasSubstr(line));
    }
}

TEST_F(MetricsTest, TheDashboardOnlyQueriesExportedMetrics) {
    std::ostringstream file;
    file << std::ifstream(DASHBOARD_PATH).rdbuf();
    const std::string dashboard = file.str();
    const std::string text = Text();
    const std::regex query("\"expr\": \"([^\"]*)\"");
    const std::regex name("dhm_[a-z0-9_]+");

    std::sregex_iterator expr(dashboard.begin(), dashboard.end(), query);
    ASSERT_NE(expr, std::sregex_iterator());
    for (; expr != std::sregex_iterator(); ++expr) {
        const std::string promql = (*expr)[1];
        std::smatch metric;
        ASSERT_TRUE(std::regex_search(promql, metric, name)) << promql;
        EXPECT_THAT(text, HasSubstr("# TYPE " + metric.str() + " "));
    }
}
