#ifndef CRONIOT_TASKS_TASKDEDUP_H
#define CRONIOT_TASKS_TASKDEDUP_H

// Ignores a task order this device already accepted (same taskUid), also
// across restarts. The ring is RecentTaskUids (pure, host-tested); this is
// the NVS glue. Platform-only.
namespace croniot::task::dedup {

// True the first time a taskUid is seen (and remembers it, in RAM and NVS);
// false for a repeat. Orders without identity (taskUid <= 0: state sync,
// BLE) are always accepted.
bool acceptOnce(int taskUid);

}  // namespace croniot::task::dedup

#endif
