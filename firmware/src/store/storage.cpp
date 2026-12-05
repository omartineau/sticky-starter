#include "storage.h"

#include <cstdio>
#include <unistd.h>

#include "app_log.h"
#include "esp_littlefs.h"
#include "model.h"
#include "nvs.h"

namespace {

constexpr char kTag[] = "storage";
constexpr char kBasePath[] = "/data";
constexpr char kNamespace[] = "sticky_starter";
constexpr char kSnapshotFile[] = "snapshot.json";

std::string path_of(const char *name)
{
    return std::string(kBasePath) + "/" + name;
}

}  // namespace

namespace storage {

esp_err_t init()
{
    app_log_register_tag(kTag);
    esp_vfs_littlefs_conf_t config = {};
    config.base_path = kBasePath;
    config.partition_label = "storage";
    config.format_if_mount_failed = true;
    config.dont_mount = false;
    const esp_err_t result = esp_vfs_littlefs_register(&config);
    if (result != ESP_OK) {
        STICKY_LOGE(kTag, "littlefs=mount result=%s", esp_err_to_name(result));
        return result;
    }
    size_t total = 0, used = 0;
    esp_littlefs_info(config.partition_label, &total, &used);
    STICKY_LOGI(kTag, "littlefs=mounted total=%u used=%u", static_cast<unsigned>(total),
                static_cast<unsigned>(used));
    return ESP_OK;
}

bool read_file(const char *name, std::string &out)
{
    FILE *file = std::fopen(path_of(name).c_str(), "rb");
    if (file == nullptr) {
        return false;
    }
    out.clear();
    char buffer[1024];
    size_t count = 0;
    while ((count = std::fread(buffer, 1, sizeof(buffer), file)) > 0) {
        out.append(buffer, count);
    }
    std::fclose(file);
    return true;
}

bool write_file(const char *name, const std::string &content)
{
    // Write to a temporary file then rename, so a power loss never leaves a
    // half-written snapshot behind.
    const std::string final_path = path_of(name);
    const std::string temp_path = final_path + ".tmp";
    FILE *file = std::fopen(temp_path.c_str(), "wb");
    if (file == nullptr) {
        return false;
    }
    // A full flash often shows only when the buffer is flushed: check every
    // step, so a truncated file never replaces the good one.
    bool written = std::fwrite(content.data(), 1, content.size(), file) == content.size();
    written = std::fflush(file) == 0 && written;
    written = fsync(fileno(file)) == 0 && written;
    written = std::fclose(file) == 0 && written;
    if (!written) {
        std::remove(temp_path.c_str());
        STICKY_LOGW(kTag, "file=write name=%s result=failed", name);
        return false;
    }
    // LittleFS replaces the destination in one step: the old file stays until
    // the new one is in place.
    if (std::rename(temp_path.c_str(), final_path.c_str()) == 0) {
        return true;
    }
    std::remove(temp_path.c_str());
    return false;
}

std::string get_setting(const char *key)
{
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READONLY, &handle) != ESP_OK) {
        return "";
    }
    size_t length = 0;
    std::string value;
    if (nvs_get_str(handle, key, nullptr, &length) == ESP_OK && length > 0) {
        value.resize(length);
        nvs_get_str(handle, key, value.data(), &length);
        value.resize(length - 1);
    }
    nvs_close(handle);
    return value;
}

bool set_setting(const char *key, const std::string &value)
{
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK) {
        return false;
    }
    const bool ok = nvs_set_str(handle, key, value.c_str()) == ESP_OK && nvs_commit(handle) == ESP_OK;
    nvs_close(handle);
    return ok;
}

void erase_setting(const char *key)
{
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) == ESP_OK) {
        nvs_erase_key(handle, key);
        nvs_commit(handle);
        nvs_close(handle);
    }
}

bool load_snapshot()
{
    std::string json;
    if (!read_file(kSnapshotFile, json) || json.empty()) {
        return false;
    }
    const bool ok = model::from_json(json.c_str());
    STICKY_LOGI(kTag, "snapshot=load bytes=%u result=%s", static_cast<unsigned>(json.size()),
                ok ? "ok" : "invalid");
    return ok;
}

bool save_snapshot()
{
    const std::string json = model::to_json();
    const bool ok = write_file(kSnapshotFile, json);
    STICKY_LOGI(kTag, "snapshot=save bytes=%u result=%s", static_cast<unsigned>(json.size()),
                ok ? "ok" : "failed");
    return ok;
}

}  // namespace storage
