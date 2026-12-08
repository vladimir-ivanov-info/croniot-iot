#include <gtest/gtest.h>

#include "Tasks/ScheduledTask.h"

using namespace croniot::tasks;

namespace {
int hm(int h, int m) { return h * 60 + m; }
}  // namespace

// --- parseIntStrict ---------------------------------------------------------

TEST(ScheduledTaskParseInt, AcceptsPlainNumbersInRange) {
    int v = -1;
    EXPECT_TRUE(parseIntStrict("0", 0, 59, v));
    EXPECT_EQ(v, 0);
    EXPECT_TRUE(parseIntStrict("059", 0, 59, v));
    EXPECT_EQ(v, 59);
    EXPECT_TRUE(parseIntStrict("-12", -100, 100, v));
    EXPECT_EQ(v, -12);
}

TEST(ScheduledTaskParseInt, RejectsWhatStoiWouldAbortOrMisreadOn) {
    int v = 7;
    for (const char* bad : {"", "-", "x", "1x", " 1", "1 ", "+1", "1.5", "99999999999", "60"}) {
        EXPECT_FALSE(parseIntStrict(bad, 0, 59, v)) << bad;
    }
    EXPECT_EQ(v, 7);  // untouched
}

// --- parseTimeOfDay ---------------------------------------------------------

TEST(ScheduledTaskTime, AcceptsTheAppFormatWithoutPadding) {
    // The app sends "${hour}:${minute}" without zeros: "7:5" for 07:05.
    int m = -1;
    EXPECT_TRUE(parseTimeOfDay("7:5", m));
    EXPECT_EQ(m, hm(7, 5));
    EXPECT_TRUE(parseTimeOfDay("07:05", m));
    EXPECT_EQ(m, hm(7, 5));
    EXPECT_TRUE(parseTimeOfDay("23:59", m));
    EXPECT_EQ(m, hm(23, 59));
    EXPECT_TRUE(parseTimeOfDay("0:0", m));
    EXPECT_EQ(m, 0);
    EXPECT_TRUE(parseTimeOfDay("12:30:45", m));
    EXPECT_EQ(m, hm(12, 30));
}

TEST(ScheduledTaskTime, RejectsMalformedTimesWithoutAborting) {
    int m = 3;
    for (const char* bad : {"", ":", "7", "7:", ":5", "24:00", "7:60", "-1:00", "7:-5", "aa:bb", "7:5:", "7:5:60",
                            "007:05", "7:5:1:2", " 7:05", "7:05 ", "7h05"}) {
        EXPECT_FALSE(parseTimeOfDay(bad, m)) << bad;
    }
    EXPECT_EQ(m, 3);
}

TEST(ScheduledTaskTime, FormatsWithZeros) {
    EXPECT_EQ(formatTimeOfDay(hm(7, 5)), "07:05");
    EXPECT_EQ(formatTimeOfDay(0), "00:00");
    EXPECT_EQ(formatTimeOfDay(hm(23, 59)), "23:59");
}

TEST(ScheduledTaskTime, SecondOfDayFollowsTheUptimeAndWrapsAtMidnight) {
    const int64_t s = 1000000;
    EXPECT_EQ(secondOfDayAfter(hm(7, 5) * 60, 0), hm(7, 5) * 60);
    EXPECT_EQ(secondOfDayAfter(hm(7, 5) * 60, 90 * s), hm(7, 6) * 60 + 30);
    EXPECT_EQ(secondOfDayAfter(86399, 1 * s), 0);
    EXPECT_EQ(secondOfDayAfter(0, 3LL * 86400 * s + 5 * s), 5);  // days of uptime
    EXPECT_EQ(secondOfDayAfter(10, 999999), 10);                 // whole seconds only
}

// --- serialize / deserialize ------------------------------------------------

TEST(ScheduledTaskFormat, RoundTripsTypeUidTimeAndEveryParameter) {
    ScheduledTask task;
    task.taskTypeUid = 1;
    task.taskUid = 9876543;
    task.minuteOfDay = hm(7, 5);
    task.parametersValues = {{1, "60"}, {2, "7:5"}, {7, "a=b\nc\\d\r"}, {-3, ""}};

    const std::string text = serialize(task);
    ScheduledTask back;
    ASSERT_TRUE(deserialize(text, back)) << text;
    EXPECT_EQ(back.taskTypeUid, 1);
    EXPECT_EQ(back.taskUid, 9876543);
    EXPECT_EQ(back.minuteOfDay, hm(7, 5));
    EXPECT_EQ(back.parametersValues, task.parametersValues);
}

TEST(ScheduledTaskFormat, IsReadableText) {
    ScheduledTask task;
    task.taskTypeUid = 2;
    task.taskUid = 15;
    task.minuteOfDay = hm(21, 0);
    task.parametersValues = {{1, "3"}, {2, "21:0"}};
    EXPECT_EQ(serialize(task), "v=1\ntype=2\nuid=15\nat=21:00\np1=3\np2=21:0\n");
}

TEST(ScheduledTaskFormat, RejectsDamagedOrIncompleteFiles) {
    ScheduledTask out;
    out.taskUid = 42;
    for (const char* bad : {
             "",
             "v=1\ntype=1\nuid=5\n",                  // no time
             "v=1\ntype=1\nat=07:05\n",               // no uid
             "v=1\nuid=5\nat=07:05\n",                // no type
             "type=1\nuid=5\nat=07:05\n",             // no version
             "v=2\ntype=1\nuid=5\nat=07:05\n",        // future version
             "v=1\ntype=x\nuid=5\nat=07:05\n",        // bad number
             "v=1\ntype=1\nuid=5\nat=25:00\n",        // bad time
             "v=1\ntype=1\nuid=5\nat=07:05\npx=1\n",  // bad parameter uid
             "v=1\ntype=1\nuid=5\nat=07:05\np1=a\\q\n",  // bad escape
             "v=1\ntype=1\nuid=5\nat=07:05\np1=a\\\n",   // dangling escape
             "v=1\ntype=1\nuid=5\nat=07:05\ngarbage\n",
             "v=1\ntype=1\nuid=5\nat=07:05\nother=1\n",
             "v=1\ntype=1\nuid=5\nat=07:05\n=1\n",
         }) {
        EXPECT_FALSE(deserialize(bad, out)) << bad;
    }
    EXPECT_EQ(out.taskUid, 42);  // untouched
}

TEST(ScheduledTaskFormat, ToleratesWindowsLineEndingsAndBlankLines) {
    ScheduledTask out;
    ASSERT_TRUE(deserialize("v=1\r\n\r\ntype=1\r\nuid=5\r\nat=07:05\r\np1=60\r\n", out));
    EXPECT_EQ(out.parametersValues.at(1), "60");
}

TEST(ScheduledTaskFormat, FileNameUsesTheTaskUidSoDuplicatesOverwrite) {
    ScheduledTask task;
    task.taskTypeUid = 1;
    task.taskUid = 123;
    EXPECT_EQ(fileNameFor(task, 0xabcdef01), "1_123");
    EXPECT_EQ(fileNameFor(task, 0x12345678), "1_123");
}

TEST(ScheduledTaskFormat, FileNameWithoutTaskUidUsesTheSuffix) {
    // Orders over BLE come with taskUid 0: two of them must not collide.
    ScheduledTask task;
    task.taskTypeUid = 3;
    task.taskUid = 0;
    EXPECT_EQ(fileNameFor(task, 0xabcdef01), "3_0_abcdef01");
    EXPECT_NE(fileNameFor(task, 1), fileNameFor(task, 2));
}

// --- runsNow ----------------------------------------------------------------

TEST(ScheduledTaskRunsNow, CurrentMinuteAndTheGraceWindowRunNow) {
    EXPECT_TRUE(runsNow(hm(7, 5), hm(7, 5)));
    EXPECT_TRUE(runsNow(hm(7, 5) - kGraceMinutes, hm(7, 5)));
    EXPECT_FALSE(runsNow(hm(7, 5) - kGraceMinutes - 1, hm(7, 5)));  // tomorrow
    EXPECT_FALSE(runsNow(hm(7, 6), hm(7, 5)));                      // later today
}

TEST(ScheduledTaskRunsNow, GraceWindowCrossesMidnight) {
    EXPECT_TRUE(runsNow(hm(23, 58), hm(0, 1)));
    EXPECT_FALSE(runsNow(hm(0, 2), hm(0, 1)));
}

// --- DueWindow --------------------------------------------------------------

TEST(ScheduledTaskDueWindow, FirstCallCatchesUpTheGraceWindow) {
    DueWindow w;
    MinuteRange r = w.advance(hm(7, 10));
    EXPECT_EQ(r.count, kGraceMinutes + 1);
    EXPECT_TRUE(r.contains(hm(7, 10)));
    EXPECT_TRUE(r.contains(hm(7, 10) - kGraceMinutes));
    EXPECT_FALSE(r.contains(hm(7, 10) - kGraceMinutes - 1));
    EXPECT_FALSE(r.contains(hm(7, 11)));
}

TEST(ScheduledTaskDueWindow, SameMinuteTwiceIsEmpty) {
    DueWindow w;
    w.advance(hm(7, 10));
    EXPECT_EQ(w.advance(hm(7, 10)).count, 0);
}

TEST(ScheduledTaskDueWindow, NormalTickChecksOnlyTheNewMinute) {
    DueWindow w;
    w.advance(hm(7, 10));
    MinuteRange r = w.advance(hm(7, 11));
    EXPECT_EQ(r.count, 1);
    EXPECT_TRUE(r.contains(hm(7, 11)));
    EXPECT_FALSE(r.contains(hm(7, 10)));
}

TEST(ScheduledTaskDueWindow, ForwardJumpChecksEveryMinuteThatWentBy) {
    DueWindow w;
    w.advance(hm(1, 58));
    MinuteRange r = w.advance(hm(3, 1));  // e.g. the spring DST change
    EXPECT_EQ(r.count, 63);
    EXPECT_TRUE(r.contains(hm(1, 59)));
    EXPECT_TRUE(r.contains(hm(2, 30)));
    EXPECT_TRUE(r.contains(hm(3, 1)));
    EXPECT_FALSE(r.contains(hm(1, 58)));  // already checked
}

TEST(ScheduledTaskDueWindow, ForwardAcrossMidnight) {
    DueWindow w;
    w.advance(hm(23, 59));
    MinuteRange r = w.advance(hm(0, 1));
    EXPECT_EQ(r.count, 2);
    EXPECT_TRUE(r.contains(0));
    EXPECT_TRUE(r.contains(1));
    EXPECT_FALSE(r.contains(hm(23, 59)));
}

TEST(ScheduledTaskDueWindow, BackwardJumpIsEmptyThenResumesFromThere) {
    DueWindow w;
    w.advance(hm(3, 0));
    EXPECT_EQ(w.advance(hm(2, 0)).count, 0);  // autumn DST change
    MinuteRange r = w.advance(hm(2, 1));
    EXPECT_EQ(r.count, 1);
    EXPECT_TRUE(r.contains(hm(2, 1)));
}

// A task stored "for tomorrow" (its minute was just outside the grace window
// when it arrived) is not in any window until that minute really comes.
TEST(ScheduledTaskDueWindow, TaskStoredForTomorrowDoesNotFireToday) {
    const int arrival = hm(7, 20);
    const int scheduled = hm(7, 10);
    ASSERT_FALSE(runsNow(scheduled, arrival));

    DueWindow w;
    for (int m = arrival; m < arrival + kMinutesPerDay; ++m) {
        MinuteRange r = w.advance(m % kMinutesPerDay);
        if (r.contains(scheduled)) {
            EXPECT_EQ(m % kMinutesPerDay, scheduled);
            return;
        }
    }
    ADD_FAILURE() << "never due";
}

TEST(ScheduledTaskDueWindow, EveryMinuteOfADayIsCheckedExactlyOnce) {
    DueWindow w;
    w.advance(0);
    int hits[kMinutesPerDay] = {};
    for (int m = 1; m <= kMinutesPerDay; ++m) {
        MinuteRange r = w.advance(m % kMinutesPerDay);
        for (int x = 0; x < kMinutesPerDay; ++x) {
            if (r.contains(x)) ++hits[x];
        }
    }
    for (int x = 0; x < kMinutesPerDay; ++x) EXPECT_EQ(hits[x], 1) << x;
}
