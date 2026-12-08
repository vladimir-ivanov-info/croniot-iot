#ifndef CRONIOT_TASKS_TASKSCHEDULER_H
#define CRONIOT_TASKS_TASKSCHEDULER_H

// Tasks with a start time (parameter COMMON_TASK_PARAMETER_TIME, "H:M"):
// decides whether an order runs now or is kept in flash for later, and once
// a minute hands back the ones that are due. Rules in Tasks/ScheduledTask.h;
// files in Storage (/littlefs/scheduled_tasks/).
//
// - Any task type, several per minute, each with its real taskUid and all
//   its parameters.
// - Survives a restart (one file per task). Runs once: the file is deleted
//   before the task is handed to its TaskBase.
// - Nothing runs while the clock is unknown (CurrentDateTimeController).
//
// accept() runs in whichever task delivered the order (mqtt_worker,
// NimBLE), whose stacks are small, so it touches no files: orders for later
// wait in RAM until storePending(), called from the TaskController task
// about a second later.

#include <mutex>
#include <string>
#include <vector>

#include "Tasks/ScheduledTask.h"
#include "Tasks/TaskData.h"

class TaskScheduler {
public:
    static TaskScheduler& instance() {
        static TaskScheduler _instance;
        return _instance;
    }

    enum class Decision {
        RunNow,    // no start time, or it is now (within kGraceMinutes)
        Deferred,  // for later: storePending() saves it and reports it
        Rejected,  // malformed start time or too many waiting; see `error`
    };

    Decision accept(const TaskData& taskData, std::string& error);

    struct StoreOutcome {
        TaskData task;
        bool stored = false;  // true: STORED_LOCALLY_IN_DESTINATION; false: ERROR with `error`
        std::string error;
    };

    // Writes the deferred orders to flash. Call from the TaskController
    // task, before takeDue().
    std::vector<StoreOutcome> storePending();

    // Tasks whose minute has come since the last call, already removed from
    // flash. Call about once a second: it does nothing until the minute
    // changes.
    std::vector<TaskData> takeDue();

private:
    TaskScheduler() = default;

    static constexpr size_t kMaxPending = 16;

    std::mutex mutex_;  // accept() and the TaskController task run apart
    std::vector<croniot::tasks::ScheduledTask> pending_;
    croniot::tasks::DueWindow window_;
};

#endif  // CRONIOT_TASKS_TASKSCHEDULER_H
