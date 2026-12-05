#pragma once

// LVGL on the Sticky ePaper, portrait 480x800.
//
// LVGL renders into an 8-bit grayscale frame in PSRAM. When a frame is ready,
// it is reduced to black and white and rotated into the physical 800x480
// framebuffer. The interface has three tones only: black, white and dotted.
// Refresh policy:
//   - every frame goes out with the fast refresh, which does not flash;
//   - fast refreshes leave ghosts, so once in a while (after many of them, or
//     after a long time) a frame goes out with the flashing refresh instead,
//     never while the user is interacting;
//   - a screen can ask for that cleaning refresh (boot, business card).

#include <cstdint>

#include "esp_err.h"
#include "lvgl.h"

namespace lv_port {

constexpr int32_t kWidth = 480;
constexpr int32_t kHeight = 800;

// The dotted tone: a surface filled with exactly this gray is drawn as single
// black dots on white. Use it for surfaces only; text and lines are black or
// white, since dots would break them up.
constexpr uint8_t kDotted = 0xAA;

esp_err_t init();

// Runs LVGL timers and pushes frames to the panel. Call from the UI task only.
void tick();

// Sends the next frame with the flashing refresh that cleans the glass.
void request_clean_refresh();

// Turns the picture 180 degrees for the badge (business card), which is read
// hanging from its ring; false returns to the interface orientation.
void set_badge_orientation(bool badge);

// Time of the last interaction (esp_timer microseconds).
int64_t last_interaction_us();

// Renders and pushes the pending frame now (before going to sleep).
void flush_now();

// Records an interaction: no cleaning refresh while the user is at it.
void note_interaction();

// Takes one completed finger path (start and end in portrait coordinates).
// Returns false when no path is queued.
bool take_swipe(int32_t &start_x, int32_t &start_y, int32_t &end_x, int32_t &end_y);

}  // namespace lv_port
