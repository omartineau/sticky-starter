#pragma once

// Audio recorder: PDM microphone -> Opus (16 kHz mono, 24 kbit/s) -> Ogg
// Opus file on LittleFS. Two kinds of recordings:
//   - dictation: while the AI button is held;
//   - meeting: started from the Meeting screen, stops by itself after the
//     planned duration (or when stopped, or when storage runs out).
//
// Each recording is listed in /data/rec/index.json with its status, so the
// lists survive a restart and the bridge upload (next step) can resume.

#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

#include "esp_err.h"

namespace recorder {

enum class Kind : uint8_t { Dictation, Meeting };

enum class Status : uint8_t {
    Local,        // on the device, waiting to be sent
    Sent,         // received by the bridge
    Transcribed,  // transcript processed by the server
    Failed,       // the bridge refused it, or its file is gone: not retried
};

struct Recording {
    std::string id;       // also the file name: /data/rec/<id>.opus
    Kind kind = Kind::Dictation;
    time_t started_at = 0;
    uint32_t duration_ms = 0;
    uint32_t planned_s = 0;  // meetings only
    uint32_t bytes = 0;      // 0 once the audio was removed to make room
    Status status = Status::Local;
    bool on_sd = false;  // stored on the microSD card, else in internal flash
};

struct State {
    bool recording = false;
    Kind kind = Kind::Dictation;
    uint32_t elapsed_ms = 0;
    uint32_t planned_s = 0;
    int level = 0;  // 0..100, recent input level
};

esp_err_t init();

// Starts a recording; fails if one is already running or storage is full.
esp_err_t start(Kind kind, uint32_t planned_s = 0);

// Stops the current recording (no-op if none). The file is finalised by the
// recording task shortly after.
void stop();

State state();

// Recordings of one kind, newest first.
std::vector<Recording> list(Kind kind);

// Path of a recording's audio file.
std::string file_path(const Recording &recording);

// Records a new status (e.g. Sent once the bridge has the whole file).
void set_status(const std::string &id, Status status);

// True when the recording still has to go to the bridge and its storage is
// there (a recording on a microSD card that was taken out waits).
bool to_send(const Recording &recording);

// True when new recordings go to the microSD card.
bool using_sd();

// Seconds of audio that still fit in storage.
uint32_t free_seconds();

// Incremented whenever the list changes.
uint32_t revision();

}  // namespace recorder
