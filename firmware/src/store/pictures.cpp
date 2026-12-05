#include "pictures.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <sys/stat.h>

#include "app_log.h"
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "storage.h"

namespace {

constexpr char kTag[] = "pictures";
constexpr char kDir[] = "/data/pic";
constexpr char kIndex[] = "pic/index.json";  // relative to storage's base
constexpr size_t kMax = 8;

SemaphoreHandle_t s_mutex = nullptr;
std::vector<pictures::Picture> s_wanted;
std::atomic<uint32_t> s_revision{0};

// The id becomes a file name: only what the bridge is meant to send.
bool valid_id(const std::string &id)
{
    return id.size() == 16 && std::all_of(id.begin(), id.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}

std::string path_of(const std::string &id)
{
    return std::string(kDir) + "/" + id + ".bin";
}

bool present(const std::string &id)
{
    struct stat info = {};
    return stat(path_of(id).c_str(), &info) == 0 && static_cast<size_t>(info.st_size) == pictures::kBytes;
}

void save_index()  // call locked
{
    cJSON *root = cJSON_CreateArray();
    for (const pictures::Picture &picture : s_wanted) {
        cJSON *item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "id", picture.id.c_str());
        cJSON_AddStringToObject(item, "name", picture.name.c_str());
        cJSON_AddItemToArray(root, item);
    }
    char *text = cJSON_PrintUnformatted(root);
    storage::write_file(kIndex, text != nullptr ? text : "[]");
    cJSON_free(text);
    cJSON_Delete(root);
}

std::vector<pictures::Picture> parse(const cJSON *array)
{
    std::vector<pictures::Picture> result;
    const cJSON *item = nullptr;
    cJSON_ArrayForEach(item, array) {
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(item, "id");
        const cJSON *name = cJSON_GetObjectItemCaseSensitive(item, "name");
        if (cJSON_IsString(id) && valid_id(id->valuestring) && result.size() < kMax) {
            result.push_back({id->valuestring, cJSON_IsString(name) ? name->valuestring : "Image"});
        }
    }
    return result;
}

}  // namespace

namespace pictures {

void init()
{
    app_log_register_tag(kTag);
    s_mutex = xSemaphoreCreateMutex();
    mkdir(kDir, 0775);
    std::string text;
    if (storage::read_file(kIndex, text)) {
        cJSON *root = cJSON_Parse(text.c_str());
        s_wanted = parse(root);
        cJSON_Delete(root);
    }
    STICKY_LOGI(kTag, "pictures=ready listed=%u", static_cast<unsigned>(s_wanted.size()));
}

std::vector<Picture> list()
{
    std::vector<Picture> result;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    for (const Picture &picture : s_wanted) {
        if (present(picture.id)) {
            result.push_back(picture);
        }
    }
    xSemaphoreGive(s_mutex);
    return result;
}

void set_wanted(const std::vector<Picture> &wanted)
{
    std::vector<Picture> kept;
    for (const Picture &picture : wanted) {
        if (valid_id(picture.id) && kept.size() < kMax) {
            kept.push_back(picture);
        }
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const bool same = kept.size() == s_wanted.size() &&
                      std::equal(kept.begin(), kept.end(), s_wanted.begin(), [](const Picture &a, const Picture &b) {
                          return a.id == b.id && a.name == b.name;
                      });
    if (!same) {
        for (const Picture &old : s_wanted) {
            const bool stays = std::any_of(kept.begin(), kept.end(), [&](const Picture &p) { return p.id == old.id; });
            if (!stays) {
                std::remove(path_of(old.id).c_str());
            }
        }
        s_wanted = kept;
        save_index();
        ++s_revision;
        STICKY_LOGI(kTag, "pictures=listed count=%u", static_cast<unsigned>(kept.size()));
    }
    xSemaphoreGive(s_mutex);
}

std::vector<std::string> missing()
{
    std::vector<std::string> result;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    for (const Picture &picture : s_wanted) {
        if (!present(picture.id)) {
            result.push_back(picture.id);
        }
    }
    xSemaphoreGive(s_mutex);
    return result;
}

bool store(const std::string &id, const std::string &bits)
{
    if (!valid_id(id) || bits.size() != kBytes) {
        return false;
    }
    const bool ok = storage::write_file(("pic/" + id + ".bin").c_str(), bits);
    if (ok) {
        ++s_revision;
    }
    STICKY_LOGI(kTag, "pictures=store id=%s result=%s", id.c_str(), ok ? "ok" : "failed");
    return ok;
}

uint8_t *load_l8(const std::string &id)
{
    if (!valid_id(id)) {
        return nullptr;
    }
    FILE *file = std::fopen(path_of(id).c_str(), "rb");
    if (file == nullptr) {
        return nullptr;
    }
    uint8_t *pixels = static_cast<uint8_t *>(heap_caps_malloc(kWidth * kHeight, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    uint8_t row[kWidth / 8];
    bool ok = pixels != nullptr;
    for (int y = 0; ok && y < kHeight; ++y) {
        ok = std::fread(row, 1, sizeof(row), file) == sizeof(row);
        for (int x = 0; ok && x < kWidth; ++x) {
            pixels[y * kWidth + x] = (row[x / 8] & (0x80 >> (x % 8))) != 0 ? 255 : 0;
        }
    }
    std::fclose(file);
    if (!ok && pixels != nullptr) {
        heap_caps_free(pixels);
        pixels = nullptr;
    }
    return pixels;
}

uint32_t revision()
{
    return s_revision.load();
}

}  // namespace pictures
