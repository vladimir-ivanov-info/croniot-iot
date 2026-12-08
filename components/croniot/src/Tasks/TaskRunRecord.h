#ifndef CRONIOT_TASKS_TASKRUNRECORD_H
#define CRONIOT_TASKS_TASKRUNRECORD_H

// Which task of each type is running right now, kept in NVS so that the
// next boot can report the one a restart interrupted (as ABORTED) instead
// of leaving it RUNNING forever on the server.
//
// One record per task type: a type runs one task at a time (one FreeRTOS
// task and one queue per type, see TaskBase). NVS is written once when a
// task starts and once when it ends, never per progress update.
//
// Platform-only (NVS); the state rules live in TaskLifecycle.h.
namespace croniot::task::runrecord {

// Remembers that `taskUid` of `taskTypeUid` started. Repeated calls for the
// same task (one per progress update) do not touch NVS again.
void markRunning(int taskTypeUid, int taskUid);

// Forgets the record of `taskTypeUid` if it belongs to `taskUid`.
void clear(int taskTypeUid, int taskUid);

// True if `taskUid` of `taskTypeUid` started in this boot and has not
// reported a terminal state yet.
bool isRunning(int taskTypeUid, int taskUid);

// For boot: the task of `taskTypeUid` that was running when the board
// restarted, if there is one. Erases the record, so it is reported once.
bool takeInterrupted(int taskTypeUid, int* taskUid);

}  // namespace croniot::task::runrecord

#endif
