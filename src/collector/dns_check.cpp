#include "dns_check.h"

#include <cerrno>
#include <cstring>
#include <random>

#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <absl/strings/str_cat.h>
#include <absl/strings/str_split.h>
#include <absl/time/clock.h>

namespace {

constexpr int kHeaderSize = 12;
constexpr int kTypeA = 1;
constexpr int kClassIn = 1;
constexpr int kRecursionDesired = 0x0100;

void AppendUint16(std::string& out, int value) {
    out.push_back(static_cast<char>(value >> 8));
    out.push_back(static_cast<char>(value & 0xFF));
}

int ReadUint16(const std::string& bytes, int at) {
    return (static_cast<unsigned char>(bytes[at]) << 8) | static_cast<unsigned char>(bytes[at + 1]);
}

std::string AnswerCodeName(int code) {
    switch (code) {
        case 1: return "FORMERR";
        case 2: return "SERVFAIL";
        case 3: return "NXDOMAIN";
        case 4: return "NOTIMP";
        case 5: return "REFUSED";
        default: return absl::StrCat("code ", code);
    }
}

// sends the query and waits for one reply, returns an empty string and fills reply, or the reason
std::string Exchange(const addrinfo& address, const std::string& query, absl::Duration timeout,
                     std::string& reply) {
    const int fd = socket(address.ai_family, address.ai_socktype, address.ai_protocol);
    if (fd < 0) return std::strerror(errno);

    std::string error;
    char buffer[512];  // the size DNS allows over UDP without EDNS
    if (connect(fd, address.ai_addr, address.ai_addrlen) != 0 ||
        send(fd, query.data(), query.size(), 0) < 0) {
        error = std::strerror(errno);
    } else {
        pollfd wait{.fd = fd, .events = POLLIN};
        const int ready = poll(&wait, 1, static_cast<int>(absl::ToInt64Milliseconds(timeout)));
        if (ready == 0) {
            error = absl::StrCat("timed out after ", absl::FormatDuration(timeout));
        } else if (const ssize_t size = ready < 0 ? -1 : recv(fd, buffer, sizeof(buffer), 0); size < 0) {
            error = std::strerror(errno);  // a refused port shows up here as ICMP "connection refused"
        } else {
            reply.assign(buffer, size);
        }
    }
    close(fd);
    return error;
}

}  // namespace

absl::StatusOr<std::string> BuildDnsQuery(int id, const std::string& name) {
    std::string query;
    AppendUint16(query, id);
    AppendUint16(query, kRecursionDesired);
    AppendUint16(query, 1);  // one question
    AppendUint16(query, 0);  // answers, authority and extra records: none
    AppendUint16(query, 0);
    AppendUint16(query, 0);

    // a name is labels split at the dots, each led by its length, ended by a zero
    std::string_view text = name;
    if (text.ends_with('.')) text.remove_suffix(1);
    if (text.empty() || text.size() > 253) return absl::InvalidArgumentError("name must be 1 to 253 characters");
    for (const std::string_view label : absl::StrSplit(text, '.')) {
        if (label.empty() || label.size() > 63) {
            return absl::InvalidArgumentError("each part of the name must be 1 to 63 characters");
        }
        query.push_back(static_cast<char>(label.size()));
        query.append(label);
    }
    query.push_back('\0');
    AppendUint16(query, kTypeA);
    AppendUint16(query, kClassIn);
    return query;
}

std::string JudgeDnsReply(const std::string& reply, int expected_id) {
    if (reply.size() < kHeaderSize) return "reply is too short";
    const int id = ReadUint16(reply, 0);
    if (id != expected_id) return absl::StrCat("reply has ID ", id, ", expected ", expected_id);
    const int code = ReadUint16(reply, 2) & 0xF;
    if (code != 0) return absl::StrCat("answer code ", AnswerCodeName(code));
    if (ReadUint16(reply, 6) == 0) return "no answers";
    return "";
}

CheckResult CheckDns(const std::string& server, int port, const std::string& name, absl::Duration timeout) {
    const absl::Time start = absl::Now();
    CheckResult result;
    const auto finish = [&](std::string error) {
        result.passed = error.empty();
        result.error = std::move(error);
        result.latency = absl::Now() - start;
        return result;
    };

    static thread_local std::mt19937 random{std::random_device{}()};
    const int id = std::uniform_int_distribution<int>(0, 0xFFFF)(random);
    const auto query = BuildDnsQuery(id, name);
    if (!query.ok()) return finish(std::string(query.status().message()));

    addrinfo hints{.ai_family = AF_UNSPEC, .ai_socktype = SOCK_DGRAM};
    addrinfo* addresses = nullptr;
    const int lookup = getaddrinfo(server.c_str(), std::to_string(port).c_str(), &hints, &addresses);
    if (lookup != 0) return finish(absl::StrCat("can't resolve ", server, ": ", gai_strerror(lookup)));

    std::string reply;
    std::string error = Exchange(*addresses, *query, timeout, reply);
    freeaddrinfo(addresses);
    if (error.empty()) error = JudgeDnsReply(reply, id);
    return finish(std::move(error));
}
