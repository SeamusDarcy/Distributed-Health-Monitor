#pragma once

#include <string>

#include "check.h"

// Passes when a GET to the url answers with a status from min_status to max_status within the
// timeout. Redirects aren't followed, so a redirect is judged by its own status code.
// The timeout covers the whole request, name lookup included.
CheckResult CheckHttp(const std::string& url, int min_status, int max_status, absl::Duration timeout);
