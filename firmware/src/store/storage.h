#pragma once

// Flash persistence: LittleFS on the "storage" partition for data files,
// NVS for small settings such as the bridge token.

#include <string>

#include "esp_err.h"

namespace storage {

esp_err_t init();

bool read_file(const char *name, std::string &out);
bool write_file(const char *name, const std::string &content);

std::string get_setting(const char *key);
bool set_setting(const char *key, const std::string &value);
void erase_setting(const char *key);

// Loads the persisted snapshot into the model; returns false if none.
bool load_snapshot();
// Persists the current model snapshot.
bool save_snapshot();

}  // namespace storage
