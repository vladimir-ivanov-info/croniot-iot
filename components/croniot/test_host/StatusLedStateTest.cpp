#include "network/StatusLedState.h"

#include <gtest/gtest.h>

using croniot::network::StatusLedState;

TEST(StatusLedStateTest, StartsDark) {
    StatusLedState led;
    EXPECT_FALSE(led.level());
    EXPECT_FALSE(led.blinking());
}

TEST(StatusLedStateTest, ShowsTheNetworkStateWhenNotBlinking) {
    StatusLedState led;
    led.setBase(true);  // no connection: lit
    EXPECT_TRUE(led.level());
    led.setBase(false);
    EXPECT_FALSE(led.level());
}

TEST(StatusLedStateTest, BlinkStartsLitThenAlternates) {
    StatusLedState led;
    led.startBlink();
    EXPECT_TRUE(led.blinking());
    EXPECT_TRUE(led.level());
    EXPECT_FALSE(led.tick());
    EXPECT_TRUE(led.tick());
    EXPECT_FALSE(led.tick());
}

TEST(StatusLedStateTest, BlinkOverridesTheNetworkState) {
    StatusLedState led;
    led.setBase(false);  // connected: dark
    led.startBlink();
    EXPECT_TRUE(led.level());  // lit by the blink, not by the network
}

TEST(StatusLedStateTest, NetworkChangesDuringABlinkAreKeptForLater) {
    StatusLedState led;
    led.startBlink();
    led.setBase(true);  // WiFi dropped while updating
    led.tick();         // dark half of the blink
    EXPECT_FALSE(led.level());
    led.stopBlink();
    EXPECT_TRUE(led.level());  // back to "no connection"
}

TEST(StatusLedStateTest, StoppingGivesTheLedBackToTheNetworkState) {
    StatusLedState led;
    led.setBase(false);
    led.startBlink();
    led.stopBlink();
    EXPECT_FALSE(led.blinking());
    EXPECT_FALSE(led.level());
}

TEST(StatusLedStateTest, StartingAgainKeepsThePhase) {
    StatusLedState led;
    led.startBlink();
    led.tick();  // dark
    led.startBlink();  // only the speed changes
    EXPECT_FALSE(led.level());
}

TEST(StatusLedStateTest, TickWithoutBlinkJustReportsTheNetworkState) {
    StatusLedState led;
    led.setBase(true);
    EXPECT_TRUE(led.tick());
    EXPECT_TRUE(led.tick());
}

TEST(StatusLedStateTest, CanBlinkAgainAfterStopping) {
    StatusLedState led;
    led.startBlink();
    led.tick();
    led.stopBlink();
    led.startBlink();
    EXPECT_TRUE(led.level());  // lit first again
}
