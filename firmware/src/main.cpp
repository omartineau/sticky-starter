// Sticky Starter: reusable device firmware and example productivity app.
//
// Boot order: power latch, buses, storage, display, input, local snapshot,
// UI, then the network task. The UI shows the persisted snapshot right away,
// network or not; the network task syncs with the bridge in the background.

#include "app_log.h"
#include "app_config.h"
#include "board_charger.h"
#include "board_power.h"
#include "board_sensor_bus.h"
#include "board_shared_spi.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lv_port.h"
#include "net.h"
#include "nvs_flash.h"
#include "power_mode.h"
#include "ops.h"
#include "screens.h"
#include "recorder.h"
#include "sound.h"
#include "sticky_battery.h"
#include "sticky_button.h"
#include "sticky_display.h"
#include "sticky_touch.h"
#include "sd_card.h"
#include "storage.h"
#include "pictures.h"

#ifndef STICKY_FIRMWARE_VERSION
#define STICKY_FIRMWARE_VERSION "dev"
#endif

namespace {

constexpr char kTag[] = "sticky_starter";

[[noreturn]] void halt(const char *component, esp_err_t result)
{
    STICKY_LOGE(kTag, "phase=halt component=%s result=%s", component, esp_err_to_name(result));
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

void check(const char *component, esp_err_t result)
{
    if (result != ESP_OK) {
        halt(component, result);
    }
}

}  // namespace

extern "C" void app_main()
{
    app_log_init();
    app_log_register_tag(kTag);
    STICKY_LOGI(kTag, "phase=start firmware=%s", STICKY_FIRMWARE_VERSION);

    check("board_power", board_power_init());
    check("board_charger", board_charger_init());
    check("board_shared_spi", board_shared_spi_prepare());
    check("board_sensor_bus", board_sensor_bus_init());
    if (sticky_battery_init(board_sensor_i2c_bus()) != ESP_OK) {
        STICKY_LOGW(kTag, "component=battery result=unavailable");
    }

    esp_err_t nvs = nvs_flash_init();
    if (nvs == ESP_ERR_NVS_NO_FREE_PAGES || nvs == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs = nvs_flash_init();
    }
    check("nvs", nvs);
    check("storage", storage::init());
    app_config::init();

    check("display", sticky_display_init());
    sticky_display_set_battery_overlay_enabled(false);
    sd_card::init();  // after the display, which creates the shared SPI bus
    check("touch", sticky_touch_init());
    check("button", sticky_button_init());
    if (sound::init() != ESP_OK) {
        STICKY_LOGW(kTag, "component=sound result=unavailable");
    }

    if (recorder::init() != ESP_OK) {
        STICKY_LOGW(kTag, "component=recorder result=unavailable");
    }
    pictures::init();
    storage::load_snapshot();
    ops::init();
    ops::reapply_pending();
    check("lvgl", lv_port::init());
    screens::init();
    net::start();
    power::init();
    STICKY_LOGI(kTag, "phase=ready");
#ifdef STICKY_SELFTEST_RECORD
    // Bench test: a dictation as the user does it (AI button held 5 s, with
    // the "listening" screen refreshing), 5 s after boot.
    const int64_t selftest_start_us = esp_timer_get_time() + 5000000LL;
    int selftest_step = 0;
#endif

    while (true) {
        StickyButtonEvent event;
        while (sticky_button_take_event(event)) {
            if (power::swallow_button()) {
                continue;  // the press that woke the device
            }
            lv_port::note_interaction();
            screens::on_button(event);
        }
#ifdef STICKY_SELFTEST_RECORD
        if (selftest_step == 0 && esp_timer_get_time() > selftest_start_us - 3000000LL) {
            STICKY_LOGI(kTag, "selftest=open_card");
            screens::selftest_open_card();
            selftest_step = 10;
        } else if (selftest_step == 10 && esp_timer_get_time() > selftest_start_us) {
            STICKY_LOGI(kTag, "selftest=hold_start");
            screens::on_button(StickyButtonEvent::HoldStart);
            selftest_step = 1;
        } else if (selftest_step == 1 && esp_timer_get_time() > selftest_start_us + 5000000LL) {
            STICKY_LOGI(kTag, "selftest=hold_end");
            screens::on_button(StickyButtonEvent::HoldEnd);
            selftest_step = 2;
        }
#endif
#ifdef STICKY_SELFTEST_WIFI
        // Bench test: the Wi-Fi setup (access point, page, QR code) 15 s after boot.
        static bool wifi_selftest_done = false;
        if (!wifi_selftest_done && esp_timer_get_time() > 15000000LL) {
            wifi_selftest_done = true;
            STICKY_LOGI(kTag, "selftest=wifi_setup");
            screens::selftest_open_wifi_setup();
        }
#endif
        screens::update();
        lv_port::tick();
        power::update();
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
