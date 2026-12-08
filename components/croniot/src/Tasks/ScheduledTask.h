#ifndef CRONIOT_TASKS_SCHEDULEDTASK_H
#define CRONIOT_TASKS_SCHEDULEDTASK_H

// Pure logic of the tasks programmed for later on the board (no ESP-IDF,
// no FreeRTOS, no files): parsing the start time, the on-flash format of a
// stored task and the decision of which minutes are due. Tested on the host
// (test_host/ScheduledTaskTest.cpp). The file I/O is in Storage and the
// wiring in TaskScheduler.
//
// Time model: a start time is a wall-clock "H:M" of the day, in the same
// local time the server's clock reports (the device learns it from
// /hour, /minute, /second - CurrentDateTimeController). There is no date:
// a task runs at the next occurrence of that minute, once.

#include <cstdint>
#include <map>
#include <string>

namespace croniot::tasks {

constexpr int kMinutesPerDay = 24 * 60;

// A task whose start time is at most this many minutes in the past when it
// arrives runs right away instead of waiting a day. The app always sends a
// start time (the picker defaults to "now"), so a task sent a minute after
// opening the screen would otherwise be stored for tomorrow. The same window
// catches, once the clock is known after a boot, the tasks whose minute went
// by while the board was restarting.
constexpr int kGraceMinutes = 5;

// Upper bound on stored tasks, so a flood of orders cannot fill the
// partition or make the once-a-minute scan slow.
constexpr int kMaxScheduledTasks = 64;

// Upper bound on the size of one stored task, checked before reading it.
constexpr size_t kMaxScheduledTaskBytes = 2048;

// Strict decimal integer in [min, max]: digits only (an optional leading
// '-'), nothing else, no overflow. Never aborts (no std::stoi: exceptions
// are disabled, ADR 0001).
bool parseIntStrict(const std::string& text, int min, int max, int& out);

// "H:M", "HH:MM" or "HH:MM:SS" (seconds ignored) -> minute of the day.
// Anything else (empty, letters, 24:00, 7:60, extra fields) is rejected.
bool parseTimeOfDay(const std::string& text, int& minuteOfDay);

// "07:05" for 425.
std::string formatTimeOfDay(int minuteOfDay);

// Second of the day `elapsedUs` microseconds after a moment that was
// `secondOfDayAtSync` (CurrentDateTimeController keeps the clock this way,
// from the uptime timer, instead of adding one per vTaskDelay(1000)).
int secondOfDayAfter(int secondOfDayAtSync, int64_t elapsedUs);

struct ScheduledTask {
    int taskTypeUid = 0;
    int taskUid = 0;
    int minuteOfDay = 0;
    std::map<int, std::string> parametersValues;
};

// Text format, one "key=value" per line, values escaped (\\, \n, \r):
//   v=1
//   type=1
//   uid=12345
//   at=07:05
//   p1=60
//   p2=7:5
std::string serialize(const ScheduledTask& task);

// False (and `out` untouched) for anything that is not a complete, valid
// version-1 task.
bool deserialize(const std::string& text, ScheduledTask& out);

// File name of a stored task. With a real taskUid (> 0) it is
// "<type>_<uid>", so a duplicate delivery of the same order overwrites the
// same file instead of adding a second run. Without one (BLE sends 0) the
// caller's `uniqueSuffix` keeps two orders apart.
std::string fileNameFor(const ScheduledTask& task, uint32_t uniqueSuffix);

// The minutes of the day m with (m - first) mod 1440 < count.
struct MinuteRange {
    int first = 0;
    int count = 0;
    bool contains(int minuteOfDay) const;
};

// True when a task for `scheduledMinute` that arrives at `nowMinute` runs
// right away: `scheduledMinute` is `nowMinute` or up to kGraceMinutes
// before it.
bool runsNow(int scheduledMinute, int nowMinute);

// Which minutes of the day became due since the last check. One instance
// lives for the whole boot; `advance` is called with the current minute
// (only once the clock is known).
//
// - First call: the last kGraceMinutes and the current one (catch-up after
//   a restart).
// - Clock moved forward by up to 12 h (normal ticking, a re-sync that skips
//   minutes, the spring DST change): every minute that went by, so none is
//   skipped.
// - Clock moved backward (a re-sync that corrects it, the autumn DST
//   change): nothing; the repeated minutes are checked again as they come,
//   and tasks that already ran are not there any more.
class DueWindow {
public:
    MinuteRange advance(int nowMinute);

private:
    int last_ = -1;
};

}  // namespace croniot::tasks

#endif  // CRONIOT_TASKS_SCHEDULEDTASK_H
