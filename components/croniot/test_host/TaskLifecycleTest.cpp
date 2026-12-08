#include <gtest/gtest.h>

#include "Tasks/TaskLifecycle.h"

using namespace croniot::task;

TEST(TaskLifecycle, CompletedErrorAndAbortedAreTerminal) {
    EXPECT_TRUE(isTerminalState(kStateCompleted));
    EXPECT_TRUE(isTerminalState(kStateError));
    EXPECT_TRUE(isTerminalState(kStateAborted));
}

TEST(TaskLifecycle, ProgressAndSwitchValuesAreNotTerminal) {
    EXPECT_FALSE(isTerminalState(kStateReceived));
    EXPECT_FALSE(isTerminalState(kStateRunning));
    // Switch tasks report their value in the state field.
    EXPECT_FALSE(isTerminalState("on"));
    EXPECT_FALSE(isTerminalState("off"));
    EXPECT_FALSE(isTerminalState(""));
}

TEST(TaskLifecycle, FinalStateEventTagFitsTheJournalTagLimit) {
    // log/LogRecord.h kMaxTagLen: a longer tag is cut and the server would
    // not recognise it.
    EXPECT_LE(std::string(kFinalStateEvent).size(), 15u);
}
