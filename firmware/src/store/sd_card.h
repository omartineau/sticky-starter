#pragma once

// microSD card on the panel's SPI bus (SPI2, CS GPIO8, power GPIO10, detect
// GPIO11, MISO GPIO12). Mounted as FAT at /sd when a card is present.
// Must be called after the display, which creates the SPI bus.

#include <cstdint>

#include "esp_err.h"

namespace sd_card {

esp_err_t init();

bool mounted();

// Free bytes on the card (0 if not mounted).
uint64_t free_bytes();

}  // namespace sd_card
