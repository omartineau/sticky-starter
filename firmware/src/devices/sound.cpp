#include "sound.h"

#include <algorithm>
#include <atomic>
#include <cmath>

#include "app_log.h"
#include "driver/ledc.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "pin_config.h"

namespace {

constexpr char kTag[] = "sound";
constexpr ledc_mode_t kMode = LEDC_LOW_SPEED_MODE;
constexpr ledc_timer_t kTimer = LEDC_TIMER_1;
constexpr ledc_channel_t kChannel = LEDC_CHANNEL_1;
constexpr uint32_t kGlideStepMs = 4;
// Overall loudness applied to every duty value, in percent.
constexpr uint32_t kVolumePercent = 25;

// One segment of a sound: a held note, or a glide from one pitch to another.
// Duty (loudness) moves linearly from duty_from to duty_to over the segment.
struct Segment {
    uint16_t hz_from;  // 0 = silence
    uint16_t hz_to;    // same as hz_from for a held note
    uint16_t ms;
    uint16_t duty_from;  // 1/1024; the buzzer is loud, keep it low
    uint16_t duty_to;
};

struct Tone {
    const char *name;
    const Segment *segments;
    uint8_t count;
};

// The ones the user liked, then graver glides for the menu.
constexpr Segment kPouce[] = {{262, 262, 30, 80, 60}};
constexpr Segment kToc[] = {{523, 523, 18, 60, 40}};
constexpr Segment kCarillonGrave[] = {
    {392, 392, 50, 60, 40}, {0, 0, 20, 0, 0}, {494, 494, 50, 60, 40}, {0, 0, 20, 0, 0}, {587, 587, 110, 60, 10}};
constexpr Segment kClocheDouce[] = {{523, 523, 260, 80, 4}};
constexpr Segment kRefus[] = {{196, 196, 110, 80, 60}};
// Rising "bubble" and falling "drop", one octave lower than before, as glides.
constexpr Segment kBulleGrave[] = {{196, 392, 90, 30, 70}};
constexpr Segment kBulleTresGrave[] = {{131, 262, 110, 40, 80}};
constexpr Segment kGoutteGrave[] = {{392, 196, 90, 70, 20}};
constexpr Segment kGoutteTresGrave[] = {{262, 131, 110, 80, 25}};
// Two-note versions with a glide between them.
constexpr Segment kMonteeDouce[] = {{220, 220, 40, 60, 60}, {220, 330, 40, 60, 60}, {330, 330, 70, 60, 10}};
constexpr Segment kDescenteDouce[] = {{330, 330, 40, 60, 60}, {330, 220, 40, 60, 60}, {220, 220, 70, 60, 10}};
constexpr Segment kVague[] = {{196, 294, 70, 30, 70}, {294, 196, 90, 70, 10}};

const Tone kTones[] = {
    {"Pouce · toucher", kPouce, 1},
    {"Toc · page", kToc, 1},
    {"Montée douce · ouvrir", kMonteeDouce, 3},
    {"Descente douce · fermer", kDescenteDouce, 3},
    {"Carillon grave · synchro", kCarillonGrave, 5},
    {"Refus · indisponible", kRefus, 1},
    {"Cloche douce", kClocheDouce, 1},
    {"Bulle très grave", kBulleTresGrave, 1},
    {"Goutte très grave", kGoutteTresGrave, 1},
    {"Bulle grave · dictée", kBulleGrave, 1},
    {"Goutte grave · fin dictée", kGoutteGrave, 1},
    {"Vague", kVague, 2},
};
constexpr size_t kToneCount = sizeof(kTones) / sizeof(kTones[0]);

// Interface cue -> tone index in kTones.
constexpr uint8_t kCueTone[] = {
    0,  // Tap: Pouce
    1,  // Page: Toc
    2,  // MenuOpen: Montée douce
    3,  // MenuClose: Descente douce
    4,  // Confirm: Carillon grave
    5,  // Denied: Refus
    9,  // RecordStart: Bulle grave
    10, // RecordStop: Goutte grave
};

QueueHandle_t s_queue = nullptr;
std::atomic<bool> s_cues_enabled{true};

void output(uint32_t hz, uint32_t duty)
{
    if (hz == 0 || duty == 0) {
        ledc_set_duty(kMode, kChannel, 0);
    } else {
        ledc_set_freq(kMode, kTimer, hz);
        ledc_set_duty(kMode, kChannel, std::max<uint32_t>(1, duty * kVolumePercent / 100));
    }
    ledc_update_duty(kMode, kChannel);
}

// Waits, returning true if another sound was requested meanwhile.
bool interrupted(uint32_t wait_ms)
{
    uint8_t next = 0;
    return xQueuePeek(s_queue, &next, pdMS_TO_TICKS(wait_ms)) == pdTRUE;
}

bool play_segment(const Segment &segment)
{
    const uint32_t steps = std::max<uint32_t>(1, segment.ms / kGlideStepMs);
    const uint32_t step_ms = segment.ms / steps;
    for (uint32_t i = 0; i < steps; ++i) {
        const float t = steps > 1 ? static_cast<float>(i) / (steps - 1) : 0.0f;
        uint32_t hz = 0;
        if (segment.hz_from != 0) {
            // Exponential glide: equal musical steps.
            hz = static_cast<uint32_t>(segment.hz_from *
                                       std::pow(static_cast<float>(segment.hz_to) / segment.hz_from, t));
        }
        const uint32_t duty = static_cast<uint32_t>(segment.duty_from + (segment.duty_to - segment.duty_from) * t);
        output(hz, duty);
        if (interrupted(step_ms)) {
            return false;
        }
    }
    return true;
}

void player_task(void *)
{
    uint8_t index = 0;
    while (true) {
        if (xQueueReceive(s_queue, &index, portMAX_DELAY) != pdTRUE || index >= kToneCount) {
            continue;
        }
        const Tone &tone = kTones[index];
        for (uint8_t i = 0; i < tone.count && play_segment(tone.segments[i]); ++i) {
        }
        output(0, 0);
    }
}

void enqueue(uint8_t index)
{
    if (s_queue == nullptr) {
        return;
    }
    xQueueReset(s_queue);
    xQueueSend(s_queue, &index, 0);
}

}  // namespace

namespace sound {

esp_err_t init()
{
    app_log_register_tag(kTag);
    ledc_timer_config_t timer = {};
    timer.speed_mode = kMode;
    timer.timer_num = kTimer;
    timer.duty_resolution = LEDC_TIMER_10_BIT;
    timer.freq_hz = 1000;
    timer.clk_cfg = LEDC_AUTO_CLK;
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), kTag, "ledc timer");

    ledc_channel_config_t channel = {};
    channel.gpio_num = PIN_BUZZER;
    channel.speed_mode = kMode;
    channel.channel = kChannel;
    channel.timer_sel = kTimer;
    channel.duty = 0;
    ESP_RETURN_ON_ERROR(ledc_channel_config(&channel), kTag, "ledc channel");

    s_queue = xQueueCreate(2, sizeof(uint8_t));
    if (s_queue == nullptr) {
        return ESP_ERR_NO_MEM;
    }
    xTaskCreatePinnedToCore(player_task, "sound", 3072, nullptr, 6, nullptr, 1);
    STICKY_LOGI(kTag, "sound=ready pin=%d tones=%u", PIN_BUZZER, static_cast<unsigned>(kToneCount));
    return ESP_OK;
}

void play(Cue cue)
{
    if (s_cues_enabled.load()) {
        enqueue(kCueTone[static_cast<uint8_t>(cue)]);
    }
}

void set_cues_enabled(bool enabled)
{
    s_cues_enabled.store(enabled);
}

size_t tone_count() { return kToneCount; }
const char *tone_name(size_t index) { return index < kToneCount ? kTones[index].name : ""; }
void play_tone(size_t index) { enqueue(static_cast<uint8_t>(index)); }

}  // namespace sound
