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

add_library(dhm-metric-readers src/agent/metric_readers.cpp)
target_link_libraries(dhm-metric-readers PUBLIC absl::status absl::statusor PRIVATE absl::strings)

add_executable(dhm-agent src/agent/main.cpp)
target_link_libraries(dhm-agent PRIVATE dhm-proto
        absl::flags absl::flags_parse absl::status)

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
target_link_libraries(metric_readers_test PRIVATE dhm-metric-readers GTest::gtest_main)
gtest_discover_tests(metric_readers_test)
