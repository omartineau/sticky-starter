#include "power_mode.h"

#include <ctime>

#include "app_log.h"
#include "board_charger.h"
#include "driver/gpio.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lv_port.h"
#include "net.h"
#include "pin_config.h"
#include "recorder.h"
#include "screens.h"
#include "sticky_button.h"
#include "sticky_touch.h"
#include "wifi.h"

namespace {

constexpr char kTag[] = "power";
#ifdef STICKY_SLEEP_BENCH
// Bench build: sleeps on USB too, quickly, and wakes every minute.
#define STICKY_SLEEP_ON_USB 1
constexpr int64_t kIdleBeforeSleepUs = 20LL * 1000 * 1000;
constexpr int64_t kCardIdleBeforeSleepUs = 10LL * 1000 * 1000;
constexpr int64_t kWakeEveryUs = 60LL * 1000 * 1000;
#else
constexpr int64_t kIdleBeforeSleepUs = 3LL * 60 * 1000 * 1000;
constexpr int64_t kCardIdleBeforeSleepUs = 30LL * 1000 * 1000;
constexpr int64_t kWakeEveryUs = 30LL * 60 * 1000 * 1000;
#endif
constexpr int kNightStartHour = 23;
constexpr int kNightEndHour = 7;
constexpr int64_t kTimerWakeBudgetUs = 45LL * 1000 * 1000;  // sync and send, at most
constexpr int64_t kUploadBudgetUs = 10LL * 60 * 1000 * 1000;  // a recording that is going out may finish
constexpr int64_t kSwallowAfterWakeUs = 800LL * 1000;

const gpio_num_t kWakeButtons[] = {static_cast<gpio_num_t>(PIN_TOP_BUTTON),
                                   static_cast<gpio_num_t>(PIN_SIDE_BUTTON_LEFT),
                                   static_cast<gpio_num_t>(PIN_SIDE_BUTTON_RIGHT)};

int64_t s_swallow_until_us = 0;
bool s_sleep_requested = false;  // the user asked for sleep (top button)

bool on_battery()
{
#ifdef STICKY_SLEEP_ON_USB
    return true;  // bench builds: sleep on USB too, to test it
#else
    return !board_charger_external_power_present();
#endif
}

// Time until the next timer wake: 30 min, or the end of the night.
uint64_t next_timer_wake_us()
{
    const time_t now = time(nullptr);
    if (now < 1700000000) {
        return kWakeEveryUs;
    }
    struct tm local = {};
    localtime_r(&now, &local);
    const bool night = local.tm_hour >= kNightStartHour || local.tm_hour < kNightEndHour;
    if (!night) {
        return kWakeEveryUs;
    }
    struct tm morning = local;
    morning.tm_hour = kNightEndHour;
    morning.tm_min = 0;
    morning.tm_sec = 0;
    if (local.tm_hour >= kNightStartHour) {
        morning.tm_mday += 1;
    }
    const time_t wake = mktime(&morning);
    return static_cast<uint64_t>(wake - now) * 1000000ULL;
}

// Sleeps until a button or the timer; returns true if a button woke it.
bool light_sleep(uint64_t timer_us)
{
    for (gpio_num_t pin : kWakeButtons) {
        gpio_wakeup_enable(pin, GPIO_INTR_LOW_LEVEL);
    }
    esp_sleep_enable_gpio_wakeup();
    if (timer_us > 0) {
        esp_sleep_enable_timer_wakeup(timer_us);
    }
    STICKY_LOGI(kTag, "sleep=enter timer_s=%llu", static_cast<unsigned long long>(timer_us / 1000000ULL));
    fflush(stdout);
    esp_light_sleep_start();
    const esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    for (gpio_num_t pin : kWakeButtons) {
        gpio_wakeup_disable(pin);
        gpio_set_intr_type(pin, GPIO_INTR_DISABLE);
    }
    STICKY_LOGI(kTag, "sleep=wake cause=%s", cause == ESP_SLEEP_WAKEUP_GPIO ? "button" : "timer");
    return cause == ESP_SLEEP_WAKEUP_GPIO;
}

// Timer wake: sync, send what is pending, refresh the band and the screen.
// Returns true if the user pressed a button meanwhile: then stay awake.
bool timer_wake_round()
{
    const int64_t started = esp_timer_get_time();
    auto pressed = [&] { return sticky_button_last_press_us() > started; };
    const int64_t synced_before = net::status().last_sync_ms;
    screens::show_sleep_band(true, true);  // "Mise à jour en cours…", still black
    lv_port::flush_now();
    net::resume();
    while (esp_timer_get_time() - started < (net::uploading() ? kUploadBudgetUs : kTimerWakeBudgetUs)) {
        screens::update();
        lv_port::tick();
        const net::Status status = net::status();
        if (status.last_sync_ms != synced_before && net::idle()) {
            break;
        }
        if (pressed()) {
            STICKY_LOGI(kTag, "sleep=wake cause=button_during_round");
            return true;  // Wi-Fi is already on; the caller wakes the rest
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    if (pressed()) {
        return true;
    }
    net::suspend();
    screens::update();
    screens::show_sleep_band(true);  // new "last update" time, battery level
    lv_port::flush_now();
    return pressed();
}

}  // namespace

namespace power {

void init()
{
    app_log_register_tag(kTag);
    // In light sleep, ESP-IDF may switch pins to their sleep configuration
    // (floating), which would cut the battery latch, the panel and SD power
    // and the charger enable. Keep their output levels through sleep, as
    // muse-gadget-sdk does on this board.
    const gpio_num_t kept[] = {static_cast<gpio_num_t>(PIN_POWER_HOLD), static_cast<gpio_num_t>(PIN_POWER_LOCK),
                               static_cast<gpio_num_t>(PIN_EPD_EN),     static_cast<gpio_num_t>(PIN_SD_EN),
                               static_cast<gpio_num_t>(PIN_BAT_CHG_EN), static_cast<gpio_num_t>(PIN_TOUCH_EN),
                               static_cast<gpio_num_t>(PIN_BUZZER)};
    for (gpio_num_t pin : kept) {
        gpio_sleep_sel_dis(pin);
    }
}

bool swallow_button()
{
    return esp_timer_get_time() < s_swallow_until_us;
}

void request_sleep()
{
    s_sleep_requested = true;
}

void update()
{
    // Asked by the user: now, on USB too, even if a recording is being sent
    // (it resumes at the next wake). By itself: on battery, after a while.
    const bool asked = s_sleep_requested;
    s_sleep_requested = false;
    if (recorder::state().recording) {
        return;
    }
    const bool card = screens::card_in_front();
    if (!asked) {
        if (!on_battery() || net::uploading() || wifi::setup_active()) {
            return;
        }
        const int64_t idle_for = esp_timer_get_time() - lv_port::last_interaction_us();
        if (idle_for < (card ? kCardIdleBeforeSleepUs : kIdleBeforeSleepUs)) {
            return;
        }
    }
    const bool on_battery_at_start = on_battery();

    // Going to sleep: black band, everything that draws power off.
    screens::show_sleep_band(true);
    lv_port::flush_now();
    sticky_touch_suspend();
    net::suspend();

    while (true) {
        // The card wakes on the timer too: its band tells when it last
        // synced and how the battery is, which is how one knows it works.
        const uint64_t timer_us = next_timer_wake_us();
        if (light_sleep(timer_us)) {
            break;  // a button: back to normal
        }
        if (on_battery_at_start && !on_battery()) {
            break;  // plugged in while asleep
        }
        if (timer_wake_round()) {
            break;  // a button pressed while it was syncing
        }
    }

    s_swallow_until_us = esp_timer_get_time() + kSwallowAfterWakeUs;
    // Drop the button events of the press that woke it.
    StickyButtonEvent stale;
    while (sticky_button_take_event(stale)) {
    }
    sticky_touch_resume();
    net::resume();  // the connection triggers a sync
    screens::show_sleep_band(false);
    lv_port::note_interaction();
}

}  // namespace power
