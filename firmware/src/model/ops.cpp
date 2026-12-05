#include "ops.h"

#include <algorithm>
#include <cstdio>
#include <ctime>

#include "app_log.h"
#include "cJSON.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "model.h"
#include "storage.h"

namespace {

constexpr char kTag[] = "ops";
constexpr char kFile[] = "ops.json";

SemaphoreHandle_t s_mutex = nullptr;
std::vector<ops::Op> s_queue;

void save()
{
    cJSON *root = cJSON_CreateArray();
    for (const ops::Op &op : s_queue) {
        cJSON *item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "id", op.id.c_str());
        cJSON_AddStringToObject(item, "op", op.op.c_str());
        cJSON_AddStringToObject(item, "key", op.key.c_str());
        cJSON_AddStringToObject(item, "at", op.at.c_str());
        cJSON_AddItemToArray(root, item);
    }
    char *text = cJSON_PrintUnformatted(root);
    storage::write_file(kFile, text != nullptr ? text : "[]");
    cJSON_free(text);
    cJSON_Delete(root);
}

std::string field(const cJSON *item, const char *name)
{
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(item, name);
    return cJSON_IsString(value) ? value->valuestring : "";
}

std::string new_id()
{
    char id[24];
    std::snprintf(id, sizeof(id), "%08lx%08lx", static_cast<unsigned long>(esp_random()),
                  static_cast<unsigned long>(esp_random()));
    return id;
}

std::string now_iso()
{
    const time_t now = time(nullptr);
    if (now < 1700000000) {
        return "";
    }
    struct tm local = {};
    localtime_r(&now, &local);
    char text[32];
    strftime(text, sizeof(text), "%Y-%m-%dT%H:%M:%S%z", &local);
    return text;
}

// Applies one action to the local copy. Call with the model locked.
void apply_locally(const ops::Op &op)
{
    for (Task &task : model::snapshot().tasks) {
        if (task.key == op.key) {
            task.done = op.op == "task.done";
        }
    }
}

}  // namespace

namespace ops {

void init()
{
    s_mutex = xSemaphoreCreateMutex();
    std::string text;
    if (storage::read_file(kFile, text)) {
        cJSON *root = cJSON_Parse(text.c_str());
        const cJSON *item = nullptr;
        cJSON_ArrayForEach(item, root) {
            Op op{field(item, "id"), field(item, "op"), field(item, "key"), field(item, "at")};
            if (!op.id.empty()) {
                s_queue.push_back(op);
            }
        }
        cJSON_Delete(root);
    }
    app_log_register_tag(kTag);
    STICKY_LOGI(kTag, "ops=ready pending=%u", static_cast<unsigned>(s_queue.size()));
}

void set_task_done(const std::string &key, bool done)
{
    const Op op{new_id(), done ? "task.done" : "task.reopen", key, now_iso()};
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    // A tick then an untick before sending cancel out: keep only the last.
    s_queue.erase(std::remove_if(s_queue.begin(), s_queue.end(), [&](const Op &other) { return other.key == key; }),
                  s_queue.end());
    s_queue.push_back(op);
    save();
    xSemaphoreGive(s_mutex);

    model::lock();
    apply_locally(op);
    model::touch();
    model::unlock();
    storage::save_snapshot();
    STICKY_LOGI(kTag, "op=queued kind=%s key=%s", op.op.c_str(), key.c_str());
}

std::vector<Op> pending()
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    std::vector<Op> copy = s_queue;
    xSemaphoreGive(s_mutex);
    return copy;
}

void remove(const std::vector<std::string> &ids)
{
    if (ids.empty()) {
        return;
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_queue.erase(std::remove_if(s_queue.begin(), s_queue.end(),
                                 [&](const Op &op) { return std::find(ids.begin(), ids.end(), op.id) != ids.end(); }),
                  s_queue.end());
    save();
    xSemaphoreGive(s_mutex);
}

void clear()
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (!s_queue.empty()) {
        s_queue.clear();
        save();
    }
    xSemaphoreGive(s_mutex);
}

void reapply_pending()
{
    const std::vector<Op> queue = pending();
    if (queue.empty()) {
        return;
    }
    model::lock();
    for (const Op &op : queue) {
        apply_locally(op);
    }
    model::touch();
    model::unlock();
}

std::string request_body()
{
    const std::vector<Op> queue = pending();
    cJSON *root = cJSON_CreateObject();
    cJSON *list = cJSON_AddArrayToObject(root, "ops");
    for (const Op &op : queue) {
        cJSON *item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "id", op.id.c_str());
        cJSON_AddStringToObject(item, "op", op.op.c_str());
        cJSON_AddStringToObject(item, "key", op.key.c_str());
        if (!op.at.empty()) {
            cJSON_AddStringToObject(item, "at", op.at.c_str());
        }
        cJSON_AddItemToArray(list, item);
    }
    char *text = cJSON_PrintUnformatted(root);
    std::string body = text != nullptr ? text : "{\"ops\":[]}";
    cJSON_free(text);
    cJSON_Delete(root);
    return body;
}

}  // namespace ops
