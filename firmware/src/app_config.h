#pragma once

#include <string>
#include "esp_err.h"

// Device settings shared by the example UI and network client. The bridge
// address is set from the Wi-Fi portal, so release binaries contain no endpoint.
namespace app_config {
constexpr const char *kAppName = "Sticky Starter";
void init();
const std::string &bridge_url();
// Persists the address; a restart activates it. Once configured, switching to
// another server requires a clean install to keep accounts and recordings apart.
esp_err_t save_bridge_url(std::string value);
}
