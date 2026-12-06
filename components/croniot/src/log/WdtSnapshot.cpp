#include "WdtSnapshot.h"

#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "esp_attr.h"  // RTC_NOINIT_ATTR
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#if CONFIG_IDF_TARGET_ESP32C6
#include "soc/soc.h"
#include "soc/interrupt_matrix_reg.h"
#include "soc/interrupts.h"
#include "soc/intpri_reg.h"
#include "soc/plic_reg.h"
#endif

// Defined (not static) in ESP-IDF's FreeRTOS RISC-V port, port.c.
extern "C" volatile UBaseType_t port_uxCriticalNesting[];
extern "C" volatile UBaseType_t port_uxInterruptNesting[];
extern "C" volatile UBaseType_t port_xSchedulerRunning[];

namespace croniot::log {

namespace {

constexpr uint32_t kMagic = 0x57445453;  // "WDTS"

// Plain data only: it lives in RTC memory that no constructor runs on.
struct Snapshot {
    uint32_t magic;
    uint32_t uptimeMs;
    char task[16];
    uint32_t criticalNesting;
    uint32_t interruptNesting;
    uint32_t schedulerRunning;
    int32_t schedulerState;  // xTaskGetSchedulerState()
    // ESP32-C6 interrupt controller (PLIC: enable/pending/threshold/priorities; the
    // INTPRI_CORE0_CPU_INT_* registers are NOT the live ones and always read 0)
    // and matrix (INTMTX). Only the yield request lives in INTPRI.
    uint32_t enabledLines;   // PLIC_MXINT_ENABLE: CPU lines enabled
    uint32_t pendingLines;   // PLIC_EMIP_STATUS: CPU lines pending
    uint32_t threshold;      // PLIC_MXINT_THRESH (here: the watchdog ISR's own level)
    uint32_t yieldRequest;   // INTPRI_CPU_INTR_FROM_CPU_0: 1 = a yield is requested and not taken
    uint32_t yieldLine;      // CPU line the yield interrupt is routed to
    uint32_t yieldPriority;  // priority of that line
    uint32_t wdtLine;        // CPU line the task watchdog interrupt is routed to
    uint32_t wdtPriority;
    uint32_t checksum;
};

RTC_NOINIT_ATTR Snapshot g_snapshot;

uint32_t checksumOf(const Snapshot& s) {
    // FNV-1a over everything but the checksum itself.
    const auto* bytes = reinterpret_cast<const uint8_t*>(&s);
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < offsetof(Snapshot, checksum); ++i) {
        hash ^= bytes[i];
        hash *= 16777619u;
    }
    return hash;
}

#if CONFIG_IDF_TARGET_ESP32C6
inline uint32_t lineOf(int source) {
    return REG_READ(DR_REG_INTMTX_BASE + 4 * source) & 0x1f;
}
inline uint32_t priorityOf(uint32_t line) {
    return REG_READ(PLIC_MXINT_PRI_REG(line));
}
#endif

}  // namespace

bool WdtSnapshot::take(char* out, size_t outSize) {
    const Snapshot s = g_snapshot;
    g_snapshot.magic = 0;
    if (s.magic != kMagic || s.checksum != checksumOf(s)) return false;

    char task[sizeof(s.task) + 1];
    std::memcpy(task, s.task, sizeof(s.task));
    task[sizeof(s.task)] = '\0';

    std::snprintf(out, outSize,
                  "task=%s up=%" PRIu32 " crit=%" PRIu32 " isr=%" PRIu32 " run=%" PRIu32 " sched=%" PRId32
                  " xc=%" PRIu32 " yline=%" PRIu32 " ypri=%" PRIu32 " wline=%" PRIu32 " wpri=%" PRIu32
                  " en=0x%08" PRIx32 " pend=0x%08" PRIx32 " thr=%" PRIu32,
                  task, s.uptimeMs, s.criticalNesting, s.interruptNesting, s.schedulerRunning, s.schedulerState,
                  s.yieldRequest, s.yieldLine, s.yieldPriority, s.wdtLine, s.wdtPriority, s.enabledLines,
                  s.pendingLines, s.threshold);
    return true;
}

}  // namespace croniot::log

// Called by ESP-IDF from the task watchdog interrupt, just before it panics
// (components/esp_system/task_wdt/task_wdt.c). Only register and memory
// reads: no locks, no logging, nothing that can block. Not IRAM: the
// watchdog interrupt itself is not IRAM-safe (esp_intr_alloc flags 0), so
// it never runs while the flash cache is off.
extern "C" void esp_task_wdt_isr_user_handler(void) {
    using croniot::log::Snapshot;
    Snapshot s{};
    s.magic = croniot::log::kMagic;
    s.uptimeMs = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    const char* name = pcTaskGetName(nullptr);
    if (name) std::strncpy(s.task, name, sizeof(s.task));
    s.criticalNesting = port_uxCriticalNesting[0];
    s.interruptNesting = port_uxInterruptNesting[0];
    s.schedulerRunning = port_xSchedulerRunning[0];
    s.schedulerState = static_cast<int32_t>(xTaskGetSchedulerState());
#if CONFIG_IDF_TARGET_ESP32C6
    s.enabledLines = REG_READ(PLIC_MXINT_ENABLE_REG);
    s.pendingLines = REG_READ(PLIC_EMIP_STATUS_REG);
    s.threshold = REG_READ(PLIC_MXINT_THRESH_REG);
    s.yieldRequest = REG_READ(INTPRI_CPU_INTR_FROM_CPU_0_REG);
    s.yieldLine = croniot::log::lineOf(ETS_FROM_CPU_INTR0_SOURCE);
    s.yieldPriority = croniot::log::priorityOf(s.yieldLine);
    s.wdtLine = croniot::log::lineOf(ETS_TG0_WDT_LEVEL_INTR_SOURCE);
    s.wdtPriority = croniot::log::priorityOf(s.wdtLine);
#endif
    s.checksum = croniot::log::checksumOf(s);
    croniot::log::g_snapshot = s;
}
