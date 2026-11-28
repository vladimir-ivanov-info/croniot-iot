#ifndef CRONIOT_NETWORK_STATUSLEDSTATE_H
#define CRONIOT_NETWORK_STATUSLEDSTATE_H

namespace croniot::network {

// What the status LED should show, without touching hardware (so it is
// host-testable). The LED has two jobs:
//   - the network state ("base"): lit while there is no connection;
//   - a blink, while a firmware update is running.
// A blink takes the LED over; the network state is remembered meanwhile and
// comes back when the blink stops.
class StatusLedState {
public:
    // What the network wants: lit = no connection.
    void setBase(bool lit) { base_ = lit; }

    // Starts blinking, lit first. Calling it while already blinking keeps
    // the current phase (a change of speed must not look like a restart).
    void startBlink() {
        if (blinking_) return;
        blinking_ = true;
        blinkLit_ = true;
    }

    void stopBlink() { blinking_ = false; }

    bool blinking() const { return blinking_; }

    // One blink step (the caller's timer fires it every half period).
    // Returns the level to drive.
    bool tick() {
        if (blinking_) blinkLit_ = !blinkLit_;
        return level();
    }

    // What the pin should show now.
    bool level() const { return blinking_ ? blinkLit_ : base_; }

private:
    bool base_ = false;
    bool blinking_ = false;
    bool blinkLit_ = false;
};

}  // namespace croniot::network

#endif  // CRONIOT_NETWORK_STATUSLEDSTATE_H
