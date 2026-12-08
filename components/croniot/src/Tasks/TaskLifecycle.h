#ifndef CRONIOT_TASKS_TASKLIFECYCLE_H
#define CRONIOT_TASKS_TASKLIFECYCLE_H

#include <string>

// States a task goes through on the device, as the strings the server and
// the app understand (croniot-kmp shared/.../TaskState.kt). Pure code, so
// it is host-tested (test_host/TaskLifecycleTest.cpp).
//
// Every task that reports RUNNING must end in one of the terminal states:
// - COMPLETED: it finished.
// - ERROR: it could not run or failed (errorMessage says why).
// - ABORTED: the board restarted while it was running; reported on the
//   next boot (TaskController::reportInterruptedTasks()).
namespace croniot::task {

inline constexpr const char* kStateReceived = "RECEIVED";
inline constexpr const char* kStateRunning = "RUNNING";
inline constexpr const char* kStateCompleted = "COMPLETED";
inline constexpr const char* kStateError = "ERROR";
inline constexpr const char* kStateAborted = "ABORTED";

// Event tag of the durable copy of a terminal state (Journal + Uplink with
// the server's ack), at most kMaxTagLen (15) characters.
inline constexpr const char* kFinalStateEvent = "task_final";

inline bool isTerminalState(const std::string& state) {
    return state == kStateCompleted || state == kStateError || state == kStateAborted;
}

}  // namespace croniot::task

#endif
