#pragma once

#include <string>

#include <absl/status/statusor.h>

#include "check.h"

// An A-record query for the name, as the bytes of a UDP packet. Fails for a name DNS can't carry.
absl::StatusOr<std::string> BuildDnsQuery(int id, const std::string& name);

// An empty string when the reply passes: its ID matches, the answer code is NOERROR and it has at
// least one answer. Otherwise the reason.
std::string JudgeDnsReply(const std::string& reply, int expected_id);

// Sends the query over UDP to the server and port itself, not through the system resolver, and
// passes when the reply does. The timeout covers the wait for the reply, not the lookup of the server name.
CheckResult CheckDns(const std::string& server, int port, const std::string& name, absl::Duration timeout);
