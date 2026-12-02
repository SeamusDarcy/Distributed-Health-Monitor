#pragma once

#include <filesystem>
#include <fstream>
#include <string>

#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>

#include <gtest/gtest.h>

// an empty folder that only the current test uses
inline std::filesystem::path NewFixtureRoot() {
    const auto* test = testing::UnitTest::GetInstance()->current_test_info();
    const std::filesystem::path root =
        std::filesystem::path(testing::TempDir()) /
        (std::string(test->test_suite_name()) + "." + test->name());
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    return root;
}

// writes a fake file under root and returns root
inline std::filesystem::path WriteFixture(const std::filesystem::path& root,
                                          const std::filesystem::path& file,
                                          const std::string& contents) {
    std::filesystem::create_directories((root / file).parent_path());
    std::ofstream(root / file) << contents;
    return root;
}

// every file a report needs, apart from a thermal zone
inline std::filesystem::path ReportFixtures() {
    const auto root = NewFixtureRoot();
    WriteFixture(root, "proc/stat", "cpu 100 0 0 900 0 0 0 0\n");
    WriteFixture(root, "proc/meminfo", "MemTotal: 1000 kB\nMemAvailable: 250 kB\n");
    return WriteFixture(root, "proc/uptime", "3600.00 9000.00\n");
}

// a listening socket on localhost, closed when it goes out of scope
class Listener {
public:
    explicit Listener(int backlog = 5) : fd_(socket(AF_INET, SOCK_STREAM, 0)) {
        sockaddr_in address{.sin_family = AF_INET, .sin_port = 0};
        inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
        bind(fd_, reinterpret_cast<sockaddr*>(&address), sizeof(address));
        listen(fd_, backlog);
        socklen_t size = sizeof(address);
        getsockname(fd_, reinterpret_cast<sockaddr*>(&address), &size);
        port_ = ntohs(address.sin_port);
    }
    ~Listener() { close(fd_); }
    int fd() const { return fd_; }
    int port() const { return port_; }

private:
    int fd_;
    int port_ = 0;
};
