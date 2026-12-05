#include "app_config.h"
#include "bridge_url.h"
#include "storage.h"

namespace {
std::string s_bridge;
}
namespace app_config {
void init()
{
    s_bridge = storage::get_setting("bridge_url");
    if (!s_bridge.empty() && !normalize_bridge_url(s_bridge)) s_bridge.clear();
}
const std::string &bridge_url() { return s_bridge; }
esp_err_t save_bridge_url(std::string value)
{
    if (!normalize_bridge_url(value)) return ESP_ERR_INVALID_ARG;
    if (!s_bridge.empty() && value != s_bridge) return ESP_ERR_INVALID_STATE;
    return storage::set_setting("bridge_url", value) ? ESP_OK : ESP_FAIL;
}
}
