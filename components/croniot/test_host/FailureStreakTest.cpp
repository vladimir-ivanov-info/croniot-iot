#include "log/FailureStreak.h"

#include <gtest/gtest.h>

using croniot::log::FailureStreak;

TEST(FailureStreakTest, StartsNotQuiet) {
    FailureStreak streak;
    EXPECT_FALSE(streak.quiet());
    EXPECT_EQ(streak.failures(), 0u);
}

TEST(FailureStreakTest, FirstFailureIsLoggedInFull) {
    FailureStreak streak;
    EXPECT_TRUE(streak.recordFailure("ESP_ERR_HTTP_CONNECT"));
    EXPECT_TRUE(streak.quiet());
    EXPECT_EQ(streak.failures(), 1u);
}

TEST(FailureStreakTest, SameCauseAgainIsNotLogged) {
    FailureStreak streak;
    streak.recordFailure("ESP_ERR_HTTP_CONNECT");
    EXPECT_FALSE(streak.recordFailure("ESP_ERR_HTTP_CONNECT"));
    EXPECT_FALSE(streak.recordFailure("ESP_ERR_HTTP_CONNECT"));
    EXPECT_EQ(streak.failures(), 3u);
}

TEST(FailureStreakTest, DifferentCauseIsLoggedAgain) {
    FailureStreak streak;
    streak.recordFailure("ESP_ERR_HTTP_CONNECT");
    EXPECT_TRUE(streak.recordFailure("empty body"));
    EXPECT_FALSE(streak.recordFailure("empty body"));
    // Going back to the first cause is also a change.
    EXPECT_TRUE(streak.recordFailure("ESP_ERR_HTTP_CONNECT"));
}

TEST(FailureStreakTest, SuccessEndsTheStreakAndReportsHowLongItWas) {
    FailureStreak streak;
    streak.recordFailure("x");
    streak.recordFailure("x");
    EXPECT_EQ(streak.recordSuccess(), 2u);
    EXPECT_FALSE(streak.quiet());
    EXPECT_EQ(streak.failures(), 0u);
}

TEST(FailureStreakTest, SuccessWithoutFailuresReportsZero) {
    FailureStreak streak;
    EXPECT_EQ(streak.recordSuccess(), 0u);
}

TEST(FailureStreakTest, AfterRecoveryTheNextFailureIsLoggedInFull) {
    FailureStreak streak;
    streak.recordFailure("x");
    streak.recordSuccess();
    EXPECT_TRUE(streak.recordFailure("x"));
}

TEST(FailureStreakTest, FailureCounterDoesNotWrap) {
    FailureStreak streak;
    for (int i = 0; i < 5; ++i) streak.recordFailure("x");
    EXPECT_EQ(streak.failures(), 5u);
}
