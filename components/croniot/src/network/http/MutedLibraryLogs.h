#ifndef CRONIOT_NETWORK_HTTP_MUTEDLIBRARYLOGS_H
#define CRONIOT_NETWORK_HTTP_MUTEDLIBRARYLOGS_H

#include <array>
#include <cstddef>

#include "esp_log.h"

// ESP-IDF's HTTP stack logs every failed connect at error level under these
// tags. When the caller already reports the failure, those lines only repeat
// it. While an instance built with `mute = true` is alive the tags are off;
// the destructor puts back the levels they had.
class MutedLibraryLogs {
public:
    explicit MutedLibraryLogs(bool mute) : mute_(mute) {
        if (!mute_) return;
        for (size_t i = 0; i < kTags.size(); ++i) {
            previous_[i] = esp_log_level_get(kTags[i]);
            esp_log_level_set(kTags[i], ESP_LOG_NONE);
        }
    }

    ~MutedLibraryLogs() {
        if (!mute_) return;
        for (size_t i = 0; i < kTags.size(); ++i) esp_log_level_set(kTags[i], previous_[i]);
    }

    MutedLibraryLogs(const MutedLibraryLogs&) = delete;
    MutedLibraryLogs& operator=(const MutedLibraryLogs&) = delete;

private:
    static constexpr std::array<const char*, 3> kTags = {"esp-tls", "transport_base", "HTTP_CLIENT"};

    bool mute_;
    std::array<esp_log_level_t, 3> previous_{};
};

#endif  // CRONIOT_NETWORK_HTTP_MUTEDLIBRARYLOGS_H
