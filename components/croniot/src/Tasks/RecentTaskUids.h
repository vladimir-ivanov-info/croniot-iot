#ifndef CRONIOT_TASKS_RECENTTASKUIDS_H
#define CRONIOT_TASKS_RECENTTASKUIDS_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

// The last task uids this device accepted, to ignore a repeated order. The
// server resends a task until the device reports a state for it, and the
// device subscribes with QoS 1 (at least once), so the same order can
// arrive twice; without this, a duplicate waters twice.
//
// A fixed ring (no heap), saved as a blob in NVS by TaskController so it
// survives a restart: a task resent after a reboot is still recognised.
// Pure code, host-tested (test_host/RecentTaskUidsTest.cpp).
//
// Only real uids count (> 0): -1 is a state-sync request and 0 an order
// that came over BLE, which has no identity.
namespace croniot::task {

class RecentTaskUids {
public:
    static constexpr size_t kCapacity = 16;

    // What goes to NVS: the uids in order of arrival plus the write position.
    struct Snapshot {
        int32_t uids[kCapacity];
        uint32_t next;
    };

    static bool hasIdentity(int32_t taskUid) { return taskUid > 0; }

    bool contains(int32_t taskUid) const {
        if (!hasIdentity(taskUid)) return false;
        for (size_t i = 0; i < kCapacity; ++i) {
            if (snapshot_.uids[i] == taskUid) return true;
        }
        return false;
    }

    // Records `taskUid`. Returns false (and records nothing) if it was
    // already there or has no identity.
    bool add(int32_t taskUid) {
        if (!hasIdentity(taskUid) || contains(taskUid)) return false;
        snapshot_.uids[snapshot_.next % kCapacity] = taskUid;
        snapshot_.next = (snapshot_.next + 1) % kCapacity;
        return true;
    }

    const Snapshot& snapshot() const { return snapshot_; }

    // Restores what snapshot() returned before a restart. A blob of another
    // size (another firmware version) is ignored.
    bool restore(const void* data, size_t size) {
        if (data == nullptr || size != sizeof(Snapshot)) return false;
        std::memcpy(&snapshot_, data, sizeof(Snapshot));
        snapshot_.next %= kCapacity;
        return true;
    }

private:
    Snapshot snapshot_{};  // zeros: 0 is never a recorded uid
};

}  // namespace croniot::task

#endif
