#include "ScheduledTask.h"

#include <cstdio>
#include <limits>
#include <vector>

namespace croniot::tasks {

namespace {

constexpr int kFormatVersion = 1;

int wrapMinute(int minute) {
    int m = minute % kMinutesPerDay;
    return m < 0 ? m + kMinutesPerDay : m;
}

std::string escape(const std::string& value) {
    std::string out;
    out.reserve(value.size());
    for (char c : value) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            default: out += c; break;
        }
    }
    return out;
}

bool unescape(const std::string& value, std::string& out) {
    out.clear();
    out.reserve(value.size());
    for (size_t i = 0; i < value.size(); ++i) {
        char c = value[i];
        if (c != '\\') {
            out += c;
            continue;
        }
        if (++i >= value.size()) return false;
        switch (value[i]) {
            case '\\': out += '\\'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            default: return false;
        }
    }
    return true;
}

std::vector<std::string> splitLines(const std::string& text) {
    std::vector<std::string> lines;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        if (end > start) lines.emplace_back(text.substr(start, end - start));
        start = end + 1;
    }
    return lines;
}

}  // namespace

bool parseIntStrict(const std::string& text, int min, int max, int& out) {
    if (text.empty() || text.size() > 11) return false;
    size_t i = 0;
    bool negative = false;
    if (text[0] == '-') {
        negative = true;
        i = 1;
        if (text.size() == 1) return false;
    }
    long long value = 0;
    for (; i < text.size(); ++i) {
        char c = text[i];
        if (c < '0' || c > '9') return false;
        value = value * 10 + (c - '0');
    }
    if (negative) value = -value;
    if (value < min || value > max) return false;
    out = static_cast<int>(value);
    return true;
}

bool parseTimeOfDay(const std::string& text, int& minuteOfDay) {
    size_t first = text.find(':');
    if (first == std::string::npos) return false;
    size_t second = text.find(':', first + 1);

    std::string hourText = text.substr(0, first);
    std::string minuteText = second == std::string::npos
                                 ? text.substr(first + 1)
                                 : text.substr(first + 1, second - first - 1);
    // Optional seconds, validated and then ignored.
    if (second != std::string::npos) {
        int ignored = 0;
        if (!parseIntStrict(text.substr(second + 1), 0, 59, ignored)) return false;
    }

    // At most two digits each: "007:5" is not a time.
    if (hourText.size() > 2 || minuteText.size() > 2) return false;
    if (hourText.find('-') != std::string::npos || minuteText.find('-') != std::string::npos) return false;

    int hour = 0;
    int minute = 0;
    if (!parseIntStrict(hourText, 0, 23, hour)) return false;
    if (!parseIntStrict(minuteText, 0, 59, minute)) return false;
    minuteOfDay = hour * 60 + minute;
    return true;
}

std::string formatTimeOfDay(int minuteOfDay) {
    int m = wrapMinute(minuteOfDay);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02d:%02d", m / 60, m % 60);
    return buf;
}

int secondOfDayAfter(int secondOfDayAtSync, int64_t elapsedUs) {
    constexpr int64_t kSecondsPerDay = 24 * 60 * 60;
    int64_t elapsedSeconds = elapsedUs / 1000000;
    int64_t s = (secondOfDayAtSync + elapsedSeconds) % kSecondsPerDay;
    if (s < 0) s += kSecondsPerDay;
    return static_cast<int>(s);
}

std::string serialize(const ScheduledTask& task) {
    std::string out;
    out += "v=" + std::to_string(kFormatVersion) + "\n";
    out += "type=" + std::to_string(task.taskTypeUid) + "\n";
    out += "uid=" + std::to_string(task.taskUid) + "\n";
    out += "at=" + formatTimeOfDay(task.minuteOfDay) + "\n";
    for (const auto& [key, value] : task.parametersValues) {
        out += "p" + std::to_string(key) + "=" + escape(value) + "\n";
    }
    return out;
}

bool deserialize(const std::string& text, ScheduledTask& out) {
    constexpr int kIntMin = std::numeric_limits<int>::min() + 1;
    constexpr int kIntMax = std::numeric_limits<int>::max();

    ScheduledTask task;
    bool hasVersion = false, hasType = false, hasUid = false, hasAt = false;

    for (const std::string& rawLine : splitLines(text)) {
        std::string line = rawLine;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;

        size_t eq = line.find('=');
        if (eq == std::string::npos || eq == 0) return false;
        std::string key = line.substr(0, eq);
        std::string value = line.substr(eq + 1);

        if (key == "v") {
            int version = 0;
            if (!parseIntStrict(value, 0, kIntMax, version) || version != kFormatVersion) return false;
            hasVersion = true;
        } else if (key == "type") {
            if (!parseIntStrict(value, kIntMin, kIntMax, task.taskTypeUid)) return false;
            hasType = true;
        } else if (key == "uid") {
            if (!parseIntStrict(value, kIntMin, kIntMax, task.taskUid)) return false;
            hasUid = true;
        } else if (key == "at") {
            if (!parseTimeOfDay(value, task.minuteOfDay)) return false;
            hasAt = true;
        } else if (key[0] == 'p') {
            int parameterUid = 0;
            if (!parseIntStrict(key.substr(1), kIntMin, kIntMax, parameterUid)) return false;
            std::string unescaped;
            if (!unescape(value, unescaped)) return false;
            task.parametersValues[parameterUid] = unescaped;
        } else {
            return false;
        }
    }

    if (!hasVersion || !hasType || !hasUid || !hasAt) return false;
    out = task;
    return true;
}

std::string fileNameFor(const ScheduledTask& task, uint32_t uniqueSuffix) {
    std::string name = std::to_string(task.taskTypeUid) + "_" + std::to_string(task.taskUid);
    if (task.taskUid <= 0) {
        char buf[9];
        std::snprintf(buf, sizeof(buf), "%08x", static_cast<unsigned>(uniqueSuffix));
        name += "_";
        name += buf;
    }
    return name;
}

bool MinuteRange::contains(int minuteOfDay) const {
    if (count <= 0) return false;
    return wrapMinute(minuteOfDay - first) < count;
}

bool runsNow(int scheduledMinute, int nowMinute) {
    MinuteRange recent{wrapMinute(nowMinute - kGraceMinutes), kGraceMinutes + 1};
    return recent.contains(scheduledMinute);
}

MinuteRange DueWindow::advance(int nowMinute) {
    int now = wrapMinute(nowMinute);
    if (last_ < 0) {
        last_ = now;
        return MinuteRange{wrapMinute(now - kGraceMinutes), kGraceMinutes + 1};
    }
    int delta = wrapMinute(now - last_);
    if (delta == 0) return MinuteRange{now, 0};
    last_ = now;
    if (delta > kMinutesPerDay / 2) {
        // The clock went back: nothing new is due.
        return MinuteRange{now, 0};
    }
    return MinuteRange{wrapMinute(now - delta + 1), delta};
}

}  // namespace croniot::tasks
