#ifndef CRONIOT_LOG_WDTSNAPSHOT_H
#define CRONIOT_LOG_WDTSNAPSHOT_H

#include <cstddef>

namespace croniot::log {

// What the interrupt controller and the scheduler looked like when the task
// watchdog fired, kept in RTC memory across the panic restart and reported
// on the next boot as a `wdt_snapshot` event.
//
// Why it exists: the board hangs with the `wifi` task spinning in
// vPortYield (port.c:649), waiting for the yield interrupt that never
// comes (documentation/PENDIENTES.md, "Cuelgue task_wdt en vPortYield").
// The coredump keeps the task stacks but not the interrupt registers or
// FreeRTOS's globals, so it cannot tell whether that interrupt was pending,
// disabled or masked. This captures exactly that.
//
// The SDK defines esp_task_wdt_isr_user_handler() (a weak hook ESP-IDF
// calls from the watchdog interrupt, right before the panic). A firmware
// must not define its own.
class WdtSnapshot {
public:
    // Writes the snapshot left by the previous boot into `out` and forgets
    // it. Returns false when there is none (or when it was left corrupt).
    static bool take(char* out, size_t outSize);
};

}  // namespace croniot::log

#endif
