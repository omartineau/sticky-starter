#pragma once

// Portrait UI: header (date, clock, sync state), body (Tasks or Agenda),
// footer tabs. Built with LVGL; call from the UI task only.

#include "sticky_button.h"

namespace screens {

void init();

// Rebuilds what changed (data, network status, clock). Call every loop.
void update();

// Side buttons page the body; the AI button is reserved for voice (step 5).
void on_button(StickyButtonEvent event);

// Sleep band: a black band with a moon, the time of the last sync and the
// battery level, over what the glass keeps during sleep (the screen, a
// picture or the card, as chosen in Configuration). Over the card it is a
// thin strip at the foot. A low battery turns it into a large warning, and
// an empty one into a full-screen notice that stays once the power is gone.
// `updating`: a timer wake is syncing; the band says so, still in black.
void show_sleep_band(bool visible, bool updating = false);

// True when the business card is in front (it sleeps sooner, no timer wake).
bool card_in_front();

#ifdef STICKY_SELFTEST_RECORD
// Bench test only: opens the business card as if picked in the dock.
void selftest_open_card();
#endif
#ifdef STICKY_SELFTEST_WIFI
// Bench test only: opens the Wi-Fi screen and its setup access point.
void selftest_open_wifi_setup();
#endif

}  // namespace screens
