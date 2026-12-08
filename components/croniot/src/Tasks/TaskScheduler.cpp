#include "Tasks/TaskScheduler.h"

#include "esp_log.h"
#include "esp_random.h"

#include "CommonConstants.h"
#include "CurrentDateTimeController.h"
#include "Storage.h"

static const char* TAG = "TaskScheduler";

using croniot::tasks::formatTimeOfDay;

TaskScheduler::Decision TaskScheduler::accept(const TaskData& taskData, std::string& error) {
    auto timeIt = taskData.parametersValues.find(COMMON_TASK_PARAMETER_TIME);
    if (timeIt == taskData.parametersValues.end()) return Decision::RunNow;

    croniot::tasks::ScheduledTask task;
    task.taskTypeUid = taskData.taskTypeUid;
    task.taskUid = taskData.taskUid;
    task.parametersValues = taskData.parametersValues;
    if (!croniot::tasks::parseTimeOfDay(timeIt->second, task.minuteOfDay)) {
        error = "invalid start time '" + timeIt->second.substr(0, 16) + "' (expected H:M)";
        ESP_LOGW(TAG, "Task %d/%d rejected: %s", task.taskTypeUid, task.taskUid, error.c_str());
        return Decision::Rejected;
    }

    std::lock_guard<std::mutex> lock(mutex_);

    int now = 0;
    const bool clockKnown = CurrentDateTimeController::instance().currentMinuteOfDay(now);
    if (clockKnown && croniot::tasks::runsNow(task.minuteOfDay, now)) {
        ESP_LOGI(TAG, "Task %d/%d for %s runs now (it is %s)", task.taskTypeUid, task.taskUid,
                 formatTimeOfDay(task.minuteOfDay).c_str(), formatTimeOfDay(now).c_str());
        return Decision::RunNow;
    }
    if (!clockKnown) {
        // Stored, not run: it may be for later. If it was for "now", the
        // catch-up window runs it once the clock is synced (kGraceMinutes).
        ESP_LOGW(TAG, "Clock not synced yet: task %d/%d for %s is stored", task.taskTypeUid, task.taskUid,
                 formatTimeOfDay(task.minuteOfDay).c_str());
    }
    if (pending_.size() >= kMaxPending) {
        error = "too many tasks waiting to be stored";
        ESP_LOGE(TAG, "Task %d/%d rejected: %s", task.taskTypeUid, task.taskUid, error.c_str());
        return Decision::Rejected;
    }
    pending_.push_back(std::move(task));
    return Decision::Deferred;
}

std::vector<TaskScheduler::StoreOutcome> TaskScheduler::storePending() {
    std::vector<StoreOutcome> outcomes;
    std::lock_guard<std::mutex> lock(mutex_);
    for (const croniot::tasks::ScheduledTask& task : pending_) {
        StoreOutcome outcome;
        outcome.task.taskTypeUid = task.taskTypeUid;
        outcome.task.taskUid = task.taskUid;
        outcome.stored = Storage::instance().saveScheduledTask(task, esp_random(), outcome.error);
        if (!outcome.stored) {
            ESP_LOGE(TAG, "Task %d/%d for %s not stored: %s", task.taskTypeUid, task.taskUid,
                     formatTimeOfDay(task.minuteOfDay).c_str(), outcome.error.c_str());
        }
        outcomes.push_back(std::move(outcome));
    }
    pending_.clear();
    return outcomes;
}

std::vector<TaskData> TaskScheduler::takeDue() {
    std::vector<TaskData> due;

    int now = 0;
    if (!CurrentDateTimeController::instance().currentMinuteOfDay(now)) return due;

    std::lock_guard<std::mutex> lock(mutex_);

    croniot::tasks::MinuteRange range = window_.advance(now);
    if (range.count == 0) return due;
    if (range.count > 1) {
        ESP_LOGI(TAG, "Checking %d minutes from %s", range.count, formatTimeOfDay(range.first).c_str());
    }

    for (const Storage::StoredScheduledTask& stored : Storage::instance().readScheduledTasks()) {
        if (!range.contains(stored.task.minuteOfDay)) continue;

        // Removed before it runs: if the file cannot be deleted the task
        // is skipped rather than risk running it twice (a watering that
        // runs twice is worse than one that waits a day).
        if (!Storage::instance().removeScheduledTask(stored.fileName)) {
            ESP_LOGE(TAG, "Could not remove %s; not running it now", stored.fileName.c_str());
            continue;
        }
        ESP_LOGI(TAG, "Task %d/%d scheduled for %s is due", stored.task.taskTypeUid, stored.task.taskUid,
                 formatTimeOfDay(stored.task.minuteOfDay).c_str());

        TaskData taskData;
        taskData.taskTypeUid = stored.task.taskTypeUid;
        taskData.taskUid = stored.task.taskUid;
        taskData.parametersValues = stored.task.parametersValues;
        due.push_back(std::move(taskData));
    }
    return due;
}
