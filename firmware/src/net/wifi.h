#pragma once

// Wi-Fi: remembered networks, automatic choice, and a setup portal.
//
// Up to eight networks are kept in NVS. The device joins the last one that
// worked, or else scans and takes the strongest one it knows. A network is
// added from a phone: the Sticky opens its own access point (shown as a QR
// code on the Wi-Fi screen) and serves a page listing the networks around,
// where the user picks one and types its password.
//
// The network of firmware/wifi.local, if any, seeds the list on first boot.

#include <cstdint>
#include <string>
#include <vector>

namespace wifi {

struct State {
    bool setup = false;          // the access point and its page are up
    std::string ap_ssid;         // "Sticky-233C"
    std::string ap_password;     // new at each setup
    std::string connected;       // network joined, "" if none
    std::string trying;          // network being joined, "" if none
    std::string failed;          // network just added that refused us, "" otherwise
    std::vector<std::string> saved;
};

// Called from the Wi-Fi task when the link comes up (an address was
// obtained) or goes down.
using LinkCallback = void (*)(bool up);

void start(LinkCallback on_link);

// True when at least one network is remembered.
bool configured();

State state();

// Incremented whenever state() changes.
uint32_t revision();

// Sleep support: radio off, then on again (it reconnects by itself).
void suspend();
void resume();

// Opens / closes the access point and its page. Setup closes by itself
// once a network was added, or after ten minutes.
void start_setup();
void stop_setup();
bool setup_active();

}  // namespace wifi
