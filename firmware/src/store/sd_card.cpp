#include "sd_card.h"

#include "app_log.h"
#include "driver/gpio.h"
#include "driver/sdspi_host.h"
#include "esp_vfs_fat.h"
#include "pin_config.h"
#include "sdmmc_cmd.h"

namespace {

constexpr char kTag[] = "sd_card";
constexpr char kMountPoint[] = "/sd";

sdmmc_card_t *s_card = nullptr;

}  // namespace

namespace sd_card {

esp_err_t init()
{
    app_log_register_tag(kTag);
    // The detect switch pulls the line low when a card is in the slot.
    const bool present = gpio_get_level(static_cast<gpio_num_t>(PIN_SD_DETECT)) == 0;
    if (!present) {
        STICKY_LOGI(kTag, "sd=absent");
        return ESP_ERR_NOT_FOUND;
    }
    gpio_set_level(static_cast<gpio_num_t>(PIN_SD_EN), 1);  // card power

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI2_HOST;
    host.max_freq_khz = 20000;
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.host_id = SPI2_HOST;
    slot.gpio_cs = static_cast<gpio_num_t>(PIN_SD_CS);
    esp_vfs_fat_mount_config_t mount = {};
    mount.format_if_mount_failed = false;  // never wipe a card the user brought
    mount.max_files = 4;
    mount.allocation_unit_size = 16 * 1024;
    const esp_err_t result = esp_vfs_fat_sdspi_mount(kMountPoint, &host, &slot, &mount, &s_card);
    if (result != ESP_OK) {
        s_card = nullptr;
        STICKY_LOGW(kTag, "sd=mount result=%s", esp_err_to_name(result));
        return result;
    }
    STICKY_LOGI(kTag, "sd=mounted name=%s size_mb=%llu free_mb=%u", s_card->cid.name,
                static_cast<unsigned long long>(s_card->csd.capacity) * s_card->csd.sector_size / (1024 * 1024),
                static_cast<unsigned>(free_bytes() / (1024 * 1024)));
    // (The size above is in MiB; cards report sectors of 512 bytes.)
    return ESP_OK;
}

bool mounted()
{
    return s_card != nullptr;
}

uint64_t free_bytes()
{
    if (s_card == nullptr) {
        return 0;
    }
    uint64_t total = 0;
    uint64_t free = 0;
    if (esp_vfs_fat_info(kMountPoint, &total, &free) != ESP_OK) {
        return 0;
    }
    return free;
}

}  // namespace sd_card
