#ifndef CRONIOT_NETWORK_STATUSLED_H
#define CRONIOT_NETWORK_STATUSLED_H

#include <cstdint>
#include <mutex>

#include "driver/gpio.h"
#include "esp_timer.h"

#include "StatusLedState.h"

namespace croniot::network {

// The board's network LED (GPIO13 in WifiNetworkConnectionController). It is
// lit while there is no WiFi. A firmware update borrows it to blink, so the
// person next to the board can see it is being updated.
//
// The pin is configured by the network controller (which calls setBase());
// until then blinking does nothing, which also keeps it out of the way on
// transports that have no such LED.
class StatusLed {
public:
    static StatusLed& instance();

    // The level the network state wants (lit = no connection). Applied
    // unless a blink is running, then kept for when it stops.
    void setBase(gpio_num_t pin, bool lit);

    // Blinks `halfPeriodMs` lit, `halfPeriodMs` dark, until stopBlink().
    // Calling it again only changes the speed.
    void startBlink(uint32_t halfPeriodMs);

    // Stops blinking and gives the LED back to the network state.
    void stopBlink();

private:
    StatusLed() = default;
    static void onTimer(void* arg);
    void apply();  // writes state_.level(); caller holds mutex_

    std::mutex mutex_;
    StatusLedState state_;
    gpio_num_t pin_ = GPIO_NUM_NC;
    esp_timer_handle_t timer_ = nullptr;
};

}  // namespace croniot::network

#endif  // CRONIOT_NETWORK_STATUSLED_H
