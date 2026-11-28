#include "StatusLed.h"

#include "esp_log.h"

namespace croniot::network {

namespace {
constexpr const char* TAG = "StatusLed";
}

StatusLed& StatusLed::instance() {
    static StatusLed led;
    return led;
}

void StatusLed::apply() {
    if (pin_ != GPIO_NUM_NC) gpio_set_level(pin_, state_.level() ? 1 : 0);
}

void StatusLed::setBase(gpio_num_t pin, bool lit) {
    std::lock_guard<std::mutex> lock(mutex_);
    pin_ = pin;
    state_.setBase(lit);
    apply();
}

void StatusLed::startBlink(uint32_t halfPeriodMs) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (pin_ == GPIO_NUM_NC || halfPeriodMs == 0) return;

    if (!timer_) {
        esp_timer_create_args_t args = {};
        args.callback = &StatusLed::onTimer;
        args.arg = this;
        args.name = "status_led";
        if (esp_timer_create(&args, &timer_) != ESP_OK) {
            ESP_LOGW(TAG, "could not create the blink timer");
            timer_ = nullptr;
            return;
        }
    }
    esp_timer_stop(timer_);  // no-op when it is not running
    state_.startBlink();
    apply();
    esp_timer_start_periodic(timer_, static_cast<uint64_t>(halfPeriodMs) * 1000);
}

void StatusLed::stopBlink() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (timer_) esp_timer_stop(timer_);
    state_.stopBlink();
    apply();
}

void StatusLed::onTimer(void* arg) {
    auto* self = static_cast<StatusLed*>(arg);
    std::lock_guard<std::mutex> lock(self->mutex_);
    self->state_.tick();
    self->apply();
}

}  // namespace croniot::network
