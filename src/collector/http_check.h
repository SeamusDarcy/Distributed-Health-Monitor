#pragma once

#include <filesystem>
#include <string>

#include "check.h"

// Passes when a GET to the url answers with a status from min_status to max_status within the
// timeout. Redirects aren't followed, so a redirect is judged by its own status code.
// The timeout covers the whole request, name lookup included.
// With a bearer_token_file the file is read on every check and sent as "Authorization: Bearer";
// errors name the file, never its contents.
CheckResult CheckHttp(const std::string& url, int min_status, int max_status, absl::Duration timeout,
                      const std::filesystem::path& bearer_token_file = {});
