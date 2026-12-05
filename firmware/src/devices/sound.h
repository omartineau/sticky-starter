#pragma once

// Sound feedback on the passive buzzer (GPIO48), driven by the LEDC.
//
// The buzzer only plays square waves: it cannot reproduce recorded sounds
// (PCM through the sigma-delta modulator was tried and only gave hiss). The
// cues are therefore low notes and smooth glides, which sound less like a
// beep than short high tones.

#include <cstddef>
#include <cstdint>

#include "esp_err.h"

namespace sound {

// Interface cues, played from the touch and button drivers so they answer at
// once even while the ePaper refreshes.
enum class Cue : uint8_t {
    Tap,
    Page,
    MenuOpen,
    MenuClose,
    Confirm,
    Denied,
    RecordStart,
    RecordStop,
};

esp_err_t init();

// Plays an interface cue in the background (unless cues are muted).
void play(Cue cue);

// Mutes the interface cues, e.g. while the sound test screen is open.
void set_cues_enabled(bool enabled);

// Sound test catalogue. The name says which cue uses the sound, if any.
size_t tone_count();
const char *tone_name(size_t index);
void play_tone(size_t index);

}  // namespace sound
