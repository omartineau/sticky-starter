#pragma once

// Battery saving: a light sleep when the device is not in use.
//
// On battery, after kIdleBeforeSleep without a touch or a button (30 s on the
// business card), and never while recording: the header turns into a black
// band with a moon and the last sync time, Wi-Fi and touch are switched off,
// and the ESP32 light-sleeps. The ePaper keeps its picture without power.
//   - A click on the top button also puts it to sleep at once, on USB too.
//   - A button wakes it: Wi-Fi comes back and syncs, touch is back, the
//     press that woke it does nothing else.
//   - A timer wakes it every 30 min (not between 23:00 and 07:00, and not on
//     the business card): it syncs, sends what is pending, updates the band
//     and the screen, then sleeps again.
// Light sleep keeps RAM, so waking is instant: no reboot, no screen flash.

namespace power {

void init();

// Call from the UI loop; may block while the device sleeps.
void update();

// Sleeps at the next update(), whatever the power source (the top button).
// Ignored while recording.
void request_sleep();

// True for a short while after a button woke the device: that press is
// swallowed so it does not turn a page or start a dictation.
bool swallow_button();

}  // namespace power
