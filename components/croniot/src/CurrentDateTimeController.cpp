// CurrentDateTimeController.cpp
#include "CurrentDateTimeController.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"

#include "Tasks/ScheduledTask.h"
#include "log/FailureStreak.h"

static const char* TAG = "CurrentDateTime";

namespace {

constexpr int kResyncSeconds = 600;
constexpr int kRetrySecondsUntilSynced = 30;

// With the server down the sync is retried every 30 s: log it once per
// streak (ADR 0011).
croniot::log::FailureStreak g_syncFailures;

void reportSyncFailure(const std::string& cause) {
    if (g_syncFailures.recordFailure(cause)) {
        ESP_LOGW(TAG, "Time sync failed: %s (repeats are not logged until it works again)", cause.c_str());
    }
}

// One of /hour, /minute, /second, as an integer in [0, max].
bool fetchTimeField(HttpController* http, const char* route, int max, int& out) {
    Result result = http->sendHttpPost("", route);
    if (!result.success) {
        reportSyncFailure(std::string(route) + ": " + result.message);
        return false;
    }
    if (!croniot::tasks::parseIntStrict(result.message, 0, max, out)) {
        reportSyncFailure(std::string(route) + " answered '" + result.message.substr(0, 32) + "', not a number in 0.." + std::to_string(max));
        return false;
    }
    return true;
}

}  // namespace

void CurrentDateTimeController::taskFunction(void* pvParameters) {
    CurrentDateTimeController* self = static_cast<CurrentDateTimeController*>(pvParameters);

    bool synced = self->synchronizeWithServer();
    int secondsUntilNextSync = synced ? kResyncSeconds : kRetrySecondsUntilSynced;

    while (true) {
        vTaskDelay(pdMS_TO_TICKS(1000));

        if (--secondsUntilNextSync <= 0) {
            synced = self->synchronizeWithServer();
            secondsUntilNextSync = synced || self->isSynced() ? kResyncSeconds : kRetrySecondsUntilSynced;
        }

        int secondOfDay = 0;
        if (self->currentSecondOfDay(secondOfDay)) {
            self->dateTime->hour = secondOfDay / 3600;
            self->dateTime->minute = (secondOfDay / 60) % 60;
            self->dateTime->second = secondOfDay % 60;
        }
    }
}

bool CurrentDateTimeController::isSynced() {
    std::lock_guard<std::mutex> lock(mutex_);
    return synced_;
}

bool CurrentDateTimeController::currentSecondOfDay(int& secondOfDay) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!synced_) return false;
    secondOfDay = croniot::tasks::secondOfDayAfter(secondOfDayAtSync_, esp_timer_get_time() - uptimeUsAtSync_);
    return true;
}

bool CurrentDateTimeController::currentMinuteOfDay(int& minuteOfDay) {
    int secondOfDay = 0;
    if (!currentSecondOfDay(secondOfDay)) return false;
    minuteOfDay = secondOfDay / 60;
    return true;
}

bool CurrentDateTimeController::isCurrentTime(const std::string& time) {
    int wanted = 0;
    int now = 0;
    if (!croniot::tasks::parseTimeOfDay(time, wanted)) return false;
    if (!currentMinuteOfDay(now)) return false;
    return wanted == now;
}

bool CurrentDateTimeController::synchronizeWithServer() {
    HttpController* http = HttpProvider::get();
    if (http == nullptr) {
        reportSyncFailure("no HTTP channel (tasks with a start time will not run)");
        return false;
    }

    // Three requests: if the minute changes between them the result could be
    // off by up to an hour (hour read at 06:59:59, minute at 07:00:00). Read
    // the hour again at the end and retry once if it moved.
    for (int attempt = 0; attempt < 2; ++attempt) {
        int hour = 0, minute = 0, second = 0, hourAfter = 0;
        int64_t uptimeUs = 0;
        if (!fetchTimeField(http, "/hour", 23, hour)) return false;
        if (!fetchTimeField(http, "/minute", 59, minute)) return false;
        if (!fetchTimeField(http, "/second", 59, second)) return false;
        uptimeUs = esp_timer_get_time();
        if (!fetchTimeField(http, "/hour", 23, hourAfter)) return false;
        if (hourAfter != hour) continue;

        {
            std::lock_guard<std::mutex> lock(mutex_);
            synced_ = true;
            secondOfDayAtSync_ = hour * 3600 + minute * 60 + second;
            uptimeUsAtSync_ = uptimeUs;
        }
        if (const uint32_t failedBefore = g_syncFailures.recordSuccess(); failedBefore > 0) {
            ESP_LOGI(TAG, "Time sync works again after %u failed attempts", static_cast<unsigned>(failedBefore));
        }
        ESP_LOGI(TAG, "Time from server: %02d:%02d:%02d", hour, minute, second);
        return true;
    }
    reportSyncFailure("the hour changed while reading it");
    return false;
}

void CurrentDateTimeController::run() {
    xTaskCreate(taskFunction, "TaskDateTime", 4096, this, 1, &taskHandle);
}
