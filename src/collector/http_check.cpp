#include "http_check.h"

#include <fstream>
#include <memory>
#include <sstream>

#include <curl/curl.h>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/time/clock.h"

namespace {

// the body doesn't matter, but libcurl would print it without this
size_t DiscardBody(char*, size_t size, size_t count, void*) { return size * count; }

// the token without its trailing newline, or an error naming the file and never its contents
absl::StatusOr<std::string> ReadToken(const std::filesystem::path& file) {
    std::ifstream in(file);
    if (!in) return absl::NotFoundError(absl::StrCat("can't read token file ", file.string()));
    std::ostringstream text;
    text << in.rdbuf();
    std::string token = text.str();
    while (!token.empty() && (token.back() == '\n' || token.back() == '\r')) token.pop_back();
    if (token.empty()) return absl::InvalidArgumentError(absl::StrCat("token file ", file.string(), " is empty"));
    return token;
}

}  // namespace

CheckResult CheckHttp(const std::string& url, int min_status, int max_status, absl::Duration timeout,
                      const std::filesystem::path& bearer_token_file) {
    // once only, and safe to call from several workers
    static const CURLcode init = curl_global_init(CURL_GLOBAL_DEFAULT);

    const absl::Time start = absl::Now();
    CheckResult result;
    const auto finish = [&](std::string error) {
        result.passed = error.empty();
        result.error = std::move(error);
        result.latency = absl::Now() - start;
        return result;
    };
    if (init != CURLE_OK) return finish(curl_easy_strerror(init));

    const std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle(curl_easy_init(), curl_easy_cleanup);
    if (!handle) return finish("can't start libcurl");

    char error_text[CURL_ERROR_SIZE] = "";
    curl_easy_setopt(handle.get(), CURLOPT_URL, url.c_str());
    curl_easy_setopt(handle.get(), CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(handle.get(), CURLOPT_TIMEOUT_MS, static_cast<long>(absl::ToInt64Milliseconds(timeout)));
    curl_easy_setopt(handle.get(), CURLOPT_WRITEFUNCTION, DiscardBody);
    curl_easy_setopt(handle.get(), CURLOPT_ERRORBUFFER, error_text);
    // libcurl would otherwise use signals for its timeouts, which breaks in threads
    curl_easy_setopt(handle.get(), CURLOPT_NOSIGNAL, 1L);
    if (!bearer_token_file.empty()) {
        const auto token = ReadToken(bearer_token_file);
        if (!token.ok()) return finish(std::string(token.status().message()));
        curl_easy_setopt(handle.get(), CURLOPT_HTTPAUTH, CURLAUTH_BEARER);
        // libcurl keeps its own copy of the token
        curl_easy_setopt(handle.get(), CURLOPT_XOAUTH2_BEARER, token->c_str());
    }

    const CURLcode code = curl_easy_perform(handle.get());
    if (code == CURLE_OPERATION_TIMEDOUT) {
        return finish(absl::StrCat("timed out after ", absl::FormatDuration(timeout)));
    }
    if (code != CURLE_OK) {
        return finish(error_text[0] != '\0' ? error_text : curl_easy_strerror(code));
    }

    long status = 0;
    curl_easy_getinfo(handle.get(), CURLINFO_RESPONSE_CODE, &status);
    if (status < min_status || status > max_status) {
        return finish(absl::StrCat("status ", status, ", expected ", min_status, " to ", max_status));
    }
    return finish("");
}
