cmake_minimum_required(VERSION 3.25)
project(Distributed-Health-Monitor LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Protobuf REQUIRED)
find_package(gRPC CONFIG REQUIRED)
find_package(absl CONFIG REQUIRED)
find_package(GTest CONFIG REQUIRED)

add_executable(dhm-agent src/agent/main.cpp)
target_link_libraries(dhm-agent PRIVATE gRPC::grpc++ protobuf::libprotobuf)

add_executable(dhm-collector src/collector/main.cpp)
target_link_libraries(dhm-collector PRIVATE gRPC::grpc++ protobuf::libprotobuf)

enable_testing()
include(GoogleTest)

add_executable(smoke_test tests/smoke_test.cpp)
target_link_libraries(smoke_test PRIVATE GTest::gtest_main)
gtest_discover_tests(smoke_test)