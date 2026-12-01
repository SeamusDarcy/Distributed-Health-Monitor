cmake_minimum_required(VERSION 3.25)
project(Distributed-Health-Monitor LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Protobuf REQUIRED)
find_package(gRPC CONFIG REQUIRED)
find_package(absl CONFIG REQUIRED)
find_package(GTest CONFIG REQUIRED)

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

add_executable(dhm-collector src/collector/main.cpp)
target_link_libraries(dhm-collector PRIVATE dhm-proto
        absl::flags absl::flags_parse absl::log absl::log_globals absl::log_initialize absl::strings)

enable_testing()
include(GoogleTest)

add_executable(smoke_test tests/smoke_test.cpp)
target_include_directories(smoke_test PRIVATE src)
target_link_libraries(smoke_test PRIVATE dhm-proto GTest::gmock GTest::gtest_main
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

add_executable(agent_binary_test tests/agent_binary_test.cpp)
target_compile_definitions(agent_binary_test PRIVATE AGENT_PATH="$<TARGET_FILE:dhm-agent>")
target_link_libraries(agent_binary_test PRIVATE GTest::gtest_main)
add_dependencies(agent_binary_test dhm-agent)
# without the check the agent would run forever, so the test needs a time limit
gtest_discover_tests(agent_binary_test PROPERTIES TIMEOUT 10)
