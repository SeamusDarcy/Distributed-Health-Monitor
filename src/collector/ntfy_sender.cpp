#include "ntfy_sender.h"

#include <absl/log/log.h>
#include <absl/strings/str_cat.h>
#include <curl/curl.h>

namespace {

size_t Discard(char*, size_t size, size_t count, void*) { return size * count; }

std::string Title(const Alert& alert) {
    return absl::StrCat(alert.firing ? "[DOWN] " : "[RESOLVED] ", alert.subject);
}

std::string Body(const Alert& alert) {
    if (alert.firing) return alert.error.empty() ? "no error given" : alert.error;
    return absl::StrCat("Lasted ", absl::FormatDuration(absl::Trunc(alert.duration, absl::Seconds(1))));
}

}  // namespace

NtfySender::NtfySender(std::string url, std::string topic, std::vector<absl::Duration> retry_waits)
    : endpoint_(absl::StrCat(url, url.ends_with('/') ? "" : "/", topic)),
      retry_waits_(std::move(retry_waits)),
      thread_([this](const std::stop_token& stop) { Run(stop); }) {}

void NtfySender::Send(const Alert& alert) {
    {
        const std::lock_guard lock(mutex_);
        queue_.push_back(alert);
    }
    wake_.notify_one();
}

void NtfySender::Run(std::stop_token stop) {
    std::unique_lock lock(mutex_);
    while (true) {
        if (!wake_.wait(lock, stop, [this] { return !queue_.empty(); })) return;
        const Alert alert = queue_.front();
        queue_.pop_front();
        lock.unlock();

        bool sent = Post(alert);
        for (size_t retry = 0; !sent && retry < retry_waits_.size(); ++retry) {
            LOG(WARNING) << "could not send alert " << Title(alert) << ", retrying in "
                         << retry_waits_[retry];
            // the wait ends early when the sender is destroyed
            {
                std::unique_lock wait_lock(mutex_);
                wake_.wait_for(wait_lock, stop, absl::ToChronoMilliseconds(retry_waits_[retry]),
                               [] { return false; });
            }
            if (stop.stop_requested()) return;
            sent = Post(alert);
        }
        if (!sent) LOG(ERROR) << "gave up sending alert " << Title(alert);
        lock.lock();
    }
}

// true when ntfy answered with a 2xx
bool NtfySender::Post(const Alert& alert) const {
    // once only
    static const CURLcode init = curl_global_init(CURL_GLOBAL_DEFAULT);
    CURL* curl = init == CURLE_OK ? curl_easy_init() : nullptr;
    if (!curl) return false;
    const std::string body = Body(alert);
    const std::string title = "Title: " + Title(alert);
    curl_slist* headers = curl_slist_append(nullptr, title.c_str());
    if (alert.firing) headers = curl_slist_append(headers, "Priority: high");

    curl_easy_setopt(curl, CURLOPT_URL, endpoint_.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, Discard);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);  // a 4xx or 5xx is a failure
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    const CURLcode result = curl_easy_perform(curl);

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return result == CURLE_OK;
}
