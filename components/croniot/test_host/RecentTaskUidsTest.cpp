#include <gtest/gtest.h>

#include "Tasks/RecentTaskUids.h"

using croniot::task::RecentTaskUids;

TEST(RecentTaskUids, ADuplicateIsRecognised) {
    RecentTaskUids recent;

    EXPECT_TRUE(recent.add(10000001));
    EXPECT_TRUE(recent.contains(10000001));
    EXPECT_FALSE(recent.add(10000001));
}

TEST(RecentTaskUids, OrdersWithoutIdentityAreNeverDuplicates) {
    RecentTaskUids recent;

    // -1: state-sync request; 0: an order that came over BLE.
    EXPECT_FALSE(recent.add(-1));
    EXPECT_FALSE(recent.add(0));
    EXPECT_FALSE(recent.contains(0));
    EXPECT_FALSE(recent.contains(-1));
}

TEST(RecentTaskUids, RemembersTheLastCapacityUidsOnly) {
    RecentTaskUids recent;
    const int32_t first = 100;
    for (int32_t i = 0; i < static_cast<int32_t>(RecentTaskUids::kCapacity); ++i) {
        ASSERT_TRUE(recent.add(first + i));
    }
    EXPECT_TRUE(recent.contains(first));

    recent.add(first + static_cast<int32_t>(RecentTaskUids::kCapacity));

    EXPECT_FALSE(recent.contains(first));  // the oldest one made room
    EXPECT_TRUE(recent.contains(first + 1));
    EXPECT_TRUE(recent.contains(first + static_cast<int32_t>(RecentTaskUids::kCapacity)));
}

TEST(RecentTaskUids, SurvivesARestartThroughItsSnapshot) {
    RecentTaskUids before;
    before.add(7);
    before.add(8);
    RecentTaskUids::Snapshot saved = before.snapshot();

    RecentTaskUids after;
    ASSERT_TRUE(after.restore(&saved, sizeof(saved)));

    EXPECT_TRUE(after.contains(7));
    EXPECT_TRUE(after.contains(8));
    EXPECT_FALSE(after.add(8));
    EXPECT_TRUE(after.add(9));
}

TEST(RecentTaskUids, ABlobOfAnotherSizeIsIgnored) {
    RecentTaskUids recent;
    int32_t tooSmall[3] = {1, 2, 3};

    EXPECT_FALSE(recent.restore(tooSmall, sizeof(tooSmall)));
    EXPECT_FALSE(recent.contains(1));
}

TEST(RecentTaskUids, ACorruptWritePositionIsKeptInRange) {
    RecentTaskUids::Snapshot corrupt{};
    corrupt.next = 1000;
    RecentTaskUids recent;
    ASSERT_TRUE(recent.restore(&corrupt, sizeof(corrupt)));

    EXPECT_TRUE(recent.add(42));
    EXPECT_TRUE(recent.contains(42));
}
