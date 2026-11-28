#ifndef CRONIOT_LOG_FAILURESTREAK_H
#define CRONIOT_LOG_FAILURESTREAK_H

#include <atomic>
#include <cstdint>
#include <string_view>

namespace croniot::log {

// Keeps a call that keeps failing from filling the Journal. The first
// failure of a streak is logged in full; while the same call keeps failing
// the same way, callers log nothing (or one line) per attempt. A success
// ends the streak.
//
// Why: with the server down, a device retries its registration every few
// minutes for days. At ~25 log lines per attempt that was ~100 000 queued
// records, which then had to be uploaded in one go when the server came
// back.
//
// Pure and lock-free (atomics only) because several tasks may share one
// instance. Two tasks racing on the same instant can at worst log one extra
// or one fewer line.
class FailureStreak {
public:
    // True while the previous call failed: the caller should not repeat
    // the detail it already logged.
    bool quiet() const { return failures_.load(std::memory_order_relaxed) > 0; }

    // Failed calls since the last success.
    uint32_t failures() const { return failures_.load(std::memory_order_relaxed); }

    // Notes a failure. True when it deserves a full log line: the first
    // of a streak, or a different cause than the one before (so a new
    // problem is never hidden behind an old one).
    bool recordFailure(std::string_view cause) {
        const uint32_t hash = fnv1a(cause);
        const uint32_t previousHash = lastCause_.exchange(hash, std::memory_order_relaxed);
        const uint32_t previousFailures = failures_.load(std::memory_order_relaxed);
        if (previousFailures < UINT32_MAX) failures_.store(previousFailures + 1, std::memory_order_relaxed);
        return previousFailures == 0 || previousHash != hash;
    }

    // Ends the streak. Returns how many calls had failed, so the caller
    // can log one "recovered after N failures" line.
    uint32_t recordSuccess() { return failures_.exchange(0, std::memory_order_relaxed); }

private:
    static uint32_t fnv1a(std::string_view text) {
        uint32_t hash = 2166136261u;
        for (const char c : text) {
            hash ^= static_cast<uint8_t>(c);
            hash *= 16777619u;
        }
        return hash;
    }

    std::atomic<uint32_t> failures_{0};
    std::atomic<uint32_t> lastCause_{0};
};

}  // namespace croniot::log

#endif  // CRONIOT_LOG_FAILURESTREAK_H
