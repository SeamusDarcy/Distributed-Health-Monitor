cmake_minimum_required(VERSION 3.25)
project(Distributed-Health-Monitor LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Protobuf REQUIRED)
find_package(gRPC CONFIG REQUIRED)
find_package(absl CONFIG REQUIRED)
find_package(CURL REQUIRED)
find_package(GTest CONFIG REQUIRED)

# the system package is preferred, and a pinned copy is downloaded only when it's missing
find_package(nlohmann_json 3.2.0 CONFIG QUIET)
if(NOT nlohmann_json_FOUND)
    include(FetchContent)
    FetchContent_Declare(nlohmann_json
            URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz)
    FetchContent_MakeAvailable(nlohmann_json)
endif()

find_package(prometheus-cpp CONFIG QUIET)
if(NOT prometheus-cpp_FOUND)
    include(FetchContent)
    # only the core and pull libraries are needed
    set(ENABLE_PUSH OFF)
    set(ENABLE_COMPRESSION OFF)
    set(ENABLE_TESTING OFF)
    set(GENERATE_PKGCONFIG OFF)
    FetchContent_Declare(prometheus-cpp
            URL https://github.com/jupp0r/prometheus-cpp/releases/download/v1.3.0/prometheus-cpp-with-submodules.tar.gz)
    FetchContent_MakeAvailable(prometheus-cpp)
endif()

add_library(dhm-proto proto/monitor.proto)
target_link_libraries(dhm-proto PUBLIC gRPC::grpc++ protobuf::libprotobuf)

protobuf_generate(TARGET dhm-proto LANGUAGE cpp
        IMPORT_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/proto)

protobuf_generate(TARGET dhm-proto LANGUAGE grpc
        IMPORT_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/proto
        PLUGIN protoc-gen-grpc=$<TARGET_FILE:gRPC::grpc_cpp_plugin>
        GENERATE_EXTENSIONS .grpc.pb.h .grpc.pb.cc)

target_include_directories(dhm-proto PUBLIC ${CMAKE_CURRENT_BINARY_DIR})

add_library(dhm-agent-lib src/agent/agent_core.cpp src/agent/metric_readers.cpp
        src/agent/report_builder.cpp)
target_link_libraries(dhm-agent-lib
        PUBLIC dhm-proto absl::random_random absl::status absl::statusor absl::time
        PRIVATE absl::strings)

add_executable(dhm-agent src/agent/main.cpp)
target_link_libraries(dhm-agent PRIVATE dhm-agent-lib
        absl::flags absl::flags_parse)

add_library(dhm-collector-lib src/collector/collector_core.cpp src/collector/config.cpp
        src/collector/scheduler.cpp src/collector/tcp_check.cpp src/collector/http_check.cpp
        src/collector/dns_check.cpp src/collector/backup_check.cpp
        src/collector/incident_tracker.cpp src/collector/ntfy_sender.cpp src/collector/metrics.cpp)
target_link_libraries(dhm-collector-lib
        PUBLIC dhm-proto absl::status absl::statusor absl::time prometheus-cpp::core
        PRIVATE nlohmann_json::nlohmann_json CURL::libcurl absl::strings absl::time absl::log)

add_executable(dhm-collector src/collector/main.cpp)
target_link_libraries(dhm-collector PRIVATE dhm-proto dhm-collector-lib prometheus-cpp::pull
        absl::flags absl::flags_parse absl::log absl::log_globals absl::log_initialize absl::strings)

add_library(dhm-watchdog-lib src/watchdog/watchdog.cpp)
target_include_directories(dhm-watchdog-lib PUBLIC src)
# the incident tracker and the ntfy sender are in the collector's library
target_link_libraries(dhm-watchdog-lib PUBLIC dhm-proto dhm-collector-lib absl::status absl::time
        PRIVATE absl::log)

add_executable(dhm-watchdog src/watchdog/main.cpp)
target_link_libraries(dhm-watchdog PRIVATE dhm-watchdog-lib
        absl::flags absl::flags_parse absl::log absl::log_globals absl::log_initialize)

add_library(dhm-ctl-lib src/ctl/status_table.cpp)
target_link_libraries(dhm-ctl-lib PUBLIC dhm-proto absl::time PRIVATE absl::str_format absl::strings)

add_executable(dhmctl src/ctl/main.cpp)
target_link_libraries(dhmctl PRIVATE dhm-ctl-lib absl::flags absl::flags_parse)

include(GNUInstallDirs)
# a component of our own, so installing it leaves out the downloaded libraries
install(TARGETS dhm-agent dhm-collector dhm-watchdog dhmctl RUNTIME COMPONENT dhm)
install(PROGRAMS scripts/dhm-backup DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT dhm)
install(FILES systemd/dhm-agent.service systemd/dhm-collector.service systemd/dhm-watchdog.service
        systemd/dhm-backup.service systemd/dhm-backup.timer
        DESTINATION lib/systemd/system COMPONENT dhm)

enable_testing()
include(GoogleTest)

add_executable(smoke_test tests/smoke_test.cpp)
target_include_directories(smoke_test PRIVATE src)
target_link_libraries(smoke_test PRIVATE dhm-proto dhm-collector-lib GTest::gmock GTest::gtest_main
        absl::log absl::log_sink absl::log_sink_registry absl::status absl::strings)
gtest_discover_tests(smoke_test)

add_executable(metric_readers_test tests/metric_readers_test.cpp)
target_include_directories(metric_readers_test PRIVATE src)
target_link_libraries(metric_readers_test PRIVATE dhm-agent-lib GTest::gtest_main)
gtest_discover_tests(metric_readers_test)

add_executable(report_builder_test tests/report_builder_test.cpp)
target_include_directories(report_builder_test PRIVATE src)
target_link_libraries(report_builder_test PRIVATE dhm-agent-lib GTest::gtest_main)
gtest_discover_tests(report_builder_test)

add_executable(agent_core_test tests/agent_core_test.cpp)
target_include_directories(agent_core_test PRIVATE src)
target_link_libraries(agent_core_test PRIVATE dhm-agent-lib GTest::gtest_main)
gtest_discover_tests(agent_core_test PROPERTIES TIMEOUT 10)

add_executable(collector_core_test tests/collector_core_test.cpp)
target_include_directories(collector_core_test PRIVATE src)
target_link_libraries(collector_core_test PRIVATE dhm-collector-lib GTest::gmock GTest::gtest_main)
gtest_discover_tests(collector_core_test)

add_executable(config_test tests/config_test.cpp)
target_include_directories(config_test PRIVATE src)
target_link_libraries(config_test PRIVATE dhm-collector-lib GTest::gmock GTest::gtest_main)
gtest_discover_tests(config_test)

add_executable(agent_binary_test tests/agent_binary_test.cpp)
target_compile_definitions(agent_binary_test PRIVATE AGENT_PATH="$<TARGET_FILE:dhm-agent>")
target_link_libraries(agent_binary_test PRIVATE GTest::gtest_main)
add_dependencies(agent_binary_test dhm-agent)
# without the check the agent would run forever, so the test needs a time limit
gtest_discover_tests(agent_binary_test PROPERTIES TIMEOUT 10)

add_executable(collector_binary_test tests/collector_binary_test.cpp)
target_compile_definitions(collector_binary_test PRIVATE COLLECTOR_PATH="$<TARGET_FILE:dhm-collector>")
target_link_libraries(collector_binary_test PRIVATE GTest::gmock GTest::gtest_main)
add_dependencies(collector_binary_test dhm-collector)
# a collector that did start would run forever, so the test needs a time limit
gtest_discover_tests(collector_binary_test PROPERTIES TIMEOUT 10)

add_executable(status_table_test tests/status_table_test.cpp)
target_include_directories(status_table_test PRIVATE src)
target_link_libraries(status_table_test PRIVATE dhm-ctl-lib GTest::gmock GTest::gtest_main)
gtest_discover_tests(status_table_test)

add_executable(scheduler_test tests/scheduler_test.cpp)
target_include_directories(scheduler_test PRIVATE src)
target_link_libraries(scheduler_test PRIVATE dhm-collector-lib GTest::gtest_main)
gtest_discover_tests(scheduler_test PROPERTIES TIMEOUT 20)

add_executable(tcp_check_test tests/tcp_check_test.cpp)
target_include_directories(tcp_check_test PRIVATE src)
target_link_libraries(tcp_check_test PRIVATE dhm-collector-lib GTest::gmock GTest::gtest_main)
gtest_discover_tests(tcp_check_test PROPERTIES TIMEOUT 10)

add_executable(http_check_test tests/http_check_test.cpp)
target_include_directories(http_check_test PRIVATE src)
target_link_libraries(http_check_test PRIVATE dhm-collector-lib GTest::gmock GTest::gtest_main)
gtest_discover_tests(http_check_test PROPERTIES TIMEOUT 10)

add_executable(dns_check_test tests/dns_check_test.cpp)
target_include_directories(dns_check_test PRIVATE src)
target_link_libraries(dns_check_test PRIVATE dhm-collector-lib GTest::gmock GTest::gtest_main)
gtest_discover_tests(dns_check_test PROPERTIES TIMEOUT 10)

add_executable(backup_check_test tests/backup_check_test.cpp)
target_include_directories(backup_check_test PRIVATE src)
target_link_libraries(backup_check_test PRIVATE dhm-collector-lib GTest::gmock GTest::gtest_main)
gtest_discover_tests(backup_check_test PROPERTIES TIMEOUT 10)

add_test(NAME BackupWrapper.ReplacesStatusFileAtomically
        COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/tests/backup_wrapper_test.sh
                   ${CMAKE_CURRENT_SOURCE_DIR}/scripts/dhm-backup)

add_executable(incident_test tests/incident_test.cpp)
target_include_directories(incident_test PRIVATE src)
target_link_libraries(incident_test PRIVATE dhm-collector-lib GTest::gmock GTest::gtest_main)
gtest_discover_tests(incident_test)

add_executable(ntfy_sender_test tests/ntfy_sender_test.cpp)
target_include_directories(ntfy_sender_test PRIVATE src)
target_link_libraries(ntfy_sender_test PRIVATE dhm-collector-lib GTest::gmock GTest::gtest_main)
gtest_discover_tests(ntfy_sender_test PROPERTIES TIMEOUT 20)

add_executable(metrics_test tests/metrics_test.cpp)
target_include_directories(metrics_test PRIVATE src)
target_compile_definitions(metrics_test PRIVATE
    DASHBOARD_PATH="${CMAKE_SOURCE_DIR}/docker/grafana/dashboards/health.json")
target_link_libraries(metrics_test PRIVATE dhm-collector-lib GTest::gmock GTest::gtest_main)
gtest_discover_tests(metrics_test)

add_executable(watchdog_test tests/watchdog_test.cpp)
target_include_directories(watchdog_test PRIVATE src)
target_link_libraries(watchdog_test PRIVATE dhm-watchdog-lib GTest::gtest_main)
gtest_discover_tests(watchdog_test PROPERTIES TIMEOUT 15)
