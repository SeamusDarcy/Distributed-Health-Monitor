#include "tcp_check.h"

#include <algorithm>
#include <cerrno>
#include <cstring>

#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include "absl/strings/str_cat.h"
#include "absl/time/clock.h"

namespace {

// tries one address for the time remaining, returns an empty string when connected, otherwise the
// reason, which names the whole timeout
std::string TryConnect(const addrinfo& address, absl::Duration remaining, absl::Duration timeout) {
    const int fd = socket(address.ai_family, address.ai_socktype | SOCK_NONBLOCK, address.ai_protocol);
    if (fd < 0) return std::strerror(errno);

    std::string error;
    if (connect(fd, address.ai_addr, address.ai_addrlen) != 0) {
        if (errno != EINPROGRESS) {
            error = std::strerror(errno);
        } else {
            pollfd wait{.fd = fd, .events = POLLOUT};
            const int ready = poll(&wait, 1, static_cast<int>(absl::ToInt64Milliseconds(remaining)));
            int socket_error = 0;
            socklen_t size = sizeof(socket_error);
            if (ready == 0) {
                error = absl::StrCat("timed out after ", absl::FormatDuration(timeout));
            } else if (ready < 0) {
                error = std::strerror(errno);
            } else if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &socket_error, &size) == 0 && socket_error != 0) {
                error = std::strerror(socket_error);
            }
        }
    }
    close(fd);
    return error;
}

}  // namespace

CheckResult CheckTcp(const std::string& host, int port, absl::Duration timeout) {
    const absl::Time start = absl::Now();
    CheckResult result;

    addrinfo hints{.ai_family = AF_UNSPEC, .ai_socktype = SOCK_STREAM};
    addrinfo* addresses = nullptr;
    const int lookup = getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &addresses);
    if (lookup != 0) {
        result.error = absl::StrCat("can't resolve ", host, ": ", gai_strerror(lookup));
        result.latency = absl::Now() - start;
        return result;
    }

    // a name like localhost can give several addresses, and the first may not be the one listening
    for (const addrinfo* address = addresses; address != nullptr; address = address->ai_next) {
        // never negative, as poll would wait forever on that
        const absl::Duration remaining = std::max(absl::ZeroDuration(), timeout - (absl::Now() - start));
        result.error = TryConnect(*address, remaining, timeout);
        if (result.error.empty()) {
            result.passed = true;
            break;
        }
    }
    freeaddrinfo(addresses);
    result.latency = absl::Now() - start;
    return result;
}
