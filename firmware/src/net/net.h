#pragma once

// Background network task: Wi-Fi, clock (SNTP), pairing with the bridge and
// periodic sync. The UI reads net::status() and the model; it never blocks on
// the network.

#include <cstdint>
#include <string>

namespace net {

enum class Link : uint8_t {
    NoConfig,      // no Wi-Fi network remembered
    Connecting,    // Wi-Fi not up yet
    Online,        // Wi-Fi up, last bridge call succeeded
    BridgeDown,    // Wi-Fi up, bridge unreachable or failing
};

enum class Pairing : uint8_t {
    Unknown,
    Paired,
    WaitingCode,   // a code is shown, waiting for the user to confirm it
};

struct Status {
    Link link = Link::Connecting;
    Pairing pairing = Pairing::Unknown;
    std::string code;        // pairing code to display
    std::string device_id;   // MAC address, lowercase with colons
    bool clock_set = false;
    int64_t last_sync_ms = 0;  // esp_log_timestamp() of the last good sync
};

void start();

// Copy of the current status (thread-safe).
Status status();

// Asks the network task to sync as soon as possible.
void request_sync();

// Sleep support: stops Wi-Fi (suspend) and starts it again (resume); the
// connection triggers a sync on its own.
void suspend();
void resume();

// True while a recording is being sent: sleep waits for it, since an upload
// cut by sleep only resumes at the next timer wake.
bool uploading();

// True when the action queue and the recordings to send are all done.
bool idle();

}  // namespace net
