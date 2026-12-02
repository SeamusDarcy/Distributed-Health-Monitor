#pragma once

#include <string>

#include "check.h"

// Passes when a TCP connection to host:port is made within the timeout.
// Looking up the host name isn't covered by the timeout.
CheckResult CheckTcp(const std::string& host, int port, absl::Duration timeout);
