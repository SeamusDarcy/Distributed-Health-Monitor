#pragma once

#include <string>

#include <absl/time/time.h>

#include "monitor.pb.h"

// the agents as a table, then the services as a second one, with last seen worked out against the time passed in
std::string FormatStatusTable(const dhm::ClusterStatus& status, absl::Time now);
