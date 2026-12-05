#include "net.h"
#include "app_config.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "app_log.h"
#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "model.h"
#include "ops.h"
#include "pictures.h"
#include "recorder.h"
#include "storage.h"
#include "wifi.h"


namespace {

constexpr char kTag[] = "net";
constexpr char kTokenKey[] = "token";
constexpr EventBits_t kWifiUp = BIT0;
constexpr EventBits_t kSyncNow = BIT1;
constexpr TickType_t kSyncInterval = pdMS_TO_TICKS(120 * 1000);
constexpr TickType_t kPairPollInterval = pdMS_TO_TICKS(3000);
constexpr int kHttpTimeoutMs = 15000;
// The largest answer is a full sync (50 notes of 4 000 characters): beyond
// this, the answer is not the bridge's and would only exhaust the memory.
constexpr size_t kMaxResponseBytes = 1024 * 1024;

EventGroupHandle_t s_events = nullptr;
SemaphoreHandle_t s_status_mutex = nullptr;
net::Status s_status;
std::string s_token;
std::string s_pair_secret;  // proves this device asked for the code
std::atomic<bool> s_uploading{false};  // a recording is on its way to the bridge

void set_status(void (*update)(net::Status &))
{
    xSemaphoreTake(s_status_mutex, portMAX_DELAY);
    update(s_status);
    xSemaphoreGive(s_status_mutex);
}

void set_link(net::Link link)
{
    xSemaphoreTake(s_status_mutex, portMAX_DELAY);
    s_status.link = link;
    xSemaphoreGive(s_status_mutex);
}

// ---- Wi-Fi -------------------------------------------------------------

// Called by the Wi-Fi module when the link comes up or goes down.
void on_link(bool up)
{
    if (up) {
        xEventGroupSetBits(s_events, kWifiUp | kSyncNow);
    } else {
        xEventGroupClearBits(s_events, kWifiUp);
        set_link(net::Link::Connecting);
    }
}

void start_clock()
{
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
    tzset();
    esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    esp_netif_sntp_init(&config);
}

void check_clock()
{
    if (s_status.clock_set) {
        return;
    }
    if (time(nullptr) > 1700000000) {
        set_status([](net::Status &status) { status.clock_set = true; });
        STICKY_LOGI(kTag, "clock=set");
    }
}

// ---- HTTP --------------------------------------------------------------

struct Response {
    int status = 0;
    std::string body;
};

esp_err_t on_http_event(esp_http_client_event_t *event)
{
    if (event->event_id == HTTP_EVENT_ON_DATA && event->user_data != nullptr) {
        std::string *body = static_cast<std::string *>(event->user_data);
        if (body->size() + static_cast<size_t>(event->data_len) > kMaxResponseBytes) {
            return ESP_FAIL;  // aborts the request
        }
        body->append(static_cast<const char *>(event->data), event->data_len);
    }
    return ESP_OK;
}

bool http(const char *method, const std::string &path, const std::string &body, Response &out,
          const std::string &bearer)
{
    const std::string url = std::string(app_config::bridge_url().c_str()) + path;
    esp_http_client_config_t config = {};
    config.url = url.c_str();
    config.timeout_ms = kHttpTimeoutMs;
    config.event_handler = on_http_event;
    config.user_data = &out.body;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.method = std::strcmp(method, "POST") == 0 ? HTTP_METHOD_POST : HTTP_METHOD_GET;

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == nullptr) {
        return false;
    }
    if (!bearer.empty()) {
        const std::string auth = "Bearer " + bearer;
        esp_http_client_set_header(client, "Authorization", auth.c_str());
    }
    if (!body.empty()) {
        esp_http_client_set_header(client, "Content-Type", "application/json");
        esp_http_client_set_post_field(client, body.c_str(), static_cast<int>(body.size()));
    }
    const esp_err_t result = esp_http_client_perform(client);
    out.status = result == ESP_OK ? esp_http_client_get_status_code(client) : 0;
    esp_http_client_cleanup(client);
    if (result != ESP_OK) {
        STICKY_LOGW(kTag, "http=%s path=%s result=%s", method, path.c_str(), esp_err_to_name(result));
        return false;
    }
    return true;
}

std::string json_string(const std::string &body, const char *name)
{
    cJSON *root = cJSON_Parse(body.c_str());
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, name);
    std::string value = cJSON_IsString(item) ? item->valuestring : "";
    cJSON_Delete(root);
    return value;
}

// ---- Pairing and sync --------------------------------------------------

// The device leaves its account (token refused) or joins one: nothing of the
// previous account stays on screen, in flash or in the action queue.
void forget_account_data()
{
    ops::clear();
    model::clear();
    pictures::set_wanted({});
    storage::save_snapshot();
}

// Returns true once a token is available.
bool ensure_paired()
{
    if (!s_token.empty()) {
        return true;
    }
    const std::string device_id = s_status.device_id;
    Response response;
    if (s_status.pairing != net::Pairing::WaitingCode) {
        const std::string body = std::string("{\"device_id\":\"") + device_id + "\"}";
        if (!http("POST", "/v1/pair", body, response, "") || response.status != 200) {
            set_link(net::Link::BridgeDown);
            return false;
        }
        const std::string code = json_string(response.body, "code");
        s_pair_secret = json_string(response.body, "secret");
        xSemaphoreTake(s_status_mutex, portMAX_DELAY);
        s_status.pairing = net::Pairing::WaitingCode;
        s_status.code = code;
        s_status.link = net::Link::Online;
        xSemaphoreGive(s_status_mutex);
        STICKY_LOGI(kTag, "pair=code_shown");
        return false;
    }

    response = {};
    if (!http("GET", "/v1/pair/" + device_id, "", response, s_pair_secret)) {
        set_link(net::Link::BridgeDown);
        return false;
    }
    if (response.status == 404 || response.status == 410) {
        // Code expired or unknown: ask for a new one on the next pass.
        set_status([](net::Status &status) { status.pairing = net::Pairing::Unknown; });
        return false;
    }
    const std::string state = json_string(response.body, "status");
    if (state != "paired") {
        return false;
    }
    s_token = json_string(response.body, "token");
    s_pair_secret.clear();
    if (s_token.empty()) {
        return false;
    }
    forget_account_data();
    storage::set_setting(kTokenKey, s_token);
    set_status([](net::Status &status) {
        status.pairing = net::Pairing::Paired;
        status.code.clear();
    });
    STICKY_LOGI(kTag, "pair=done");
    return true;
}

void sync_once()
{
    model::lock();
    int64_t since = model::snapshot().version;
    const bool has_card = !model::snapshot().card.first_name.empty() || !model::snapshot().card.last_name.empty();
    model::unlock();
    // Once per boot without a card: ask for a full sync, which carries the
    // card (it is otherwise only sent when it changes).
    static bool s_card_asked = false;
    if (!has_card && !s_card_asked) {
        s_card_asked = true;
        since = -1;
    }

    Response response;
    const std::string path = since >= 0 ? "/v1/sync?since=" + std::to_string(since) : "/v1/sync";
    if (!http("GET", path, "", response, s_token)) {
        set_link(net::Link::BridgeDown);
        return;
    }
    if (response.status == 401) {
        STICKY_LOGW(kTag, "sync=unauthorized action=pair_again");
        s_token.clear();
        storage::erase_setting(kTokenKey);
        forget_account_data();
        set_status([](net::Status &status) { status.pairing = net::Pairing::Unknown; });
        return;
    }
    if (response.status != 200) {
        STICKY_LOGW(kTag, "sync=http_status status=%d", response.status);
        set_link(net::Link::BridgeDown);
        return;
    }
    bool changed = false;
    if (!model::apply_sync_json(response.body.c_str(), changed)) {
        STICKY_LOGW(kTag, "sync=invalid bytes=%u", static_cast<unsigned>(response.body.size()));
        set_link(net::Link::BridgeDown);
        return;
    }
    ops::reapply_pending();  // actions not yet acknowledged stay visible
    if (changed) {
        storage::save_snapshot();
    }
    xSemaphoreTake(s_status_mutex, portMAX_DELAY);
    s_status.link = net::Link::Online;
    s_status.last_sync_ms = esp_log_timestamp();
    xSemaphoreGive(s_status_mutex);
    STICKY_LOGI(kTag, "sync=ok bytes=%u changed=%d", static_cast<unsigned>(response.body.size()),
                changed ? 1 : 0);
}

// Fetches the sleep-screen pictures the bridge listed and the device lacks.
void fetch_pictures()
{
    for (const std::string &id : pictures::missing()) {
        Response response;
        if (!http("GET", "/v1/pictures/" + id, "", response, s_token)) {
            return;  // network trouble: next sync
        }
        if (response.status != 200 || !pictures::store(id, response.body)) {
            STICKY_LOGW(kTag, "picture=fetch id=%s status=%d bytes=%u", id.c_str(), response.status,
                        static_cast<unsigned>(response.body.size()));
        }
    }
}

// ---- Queued actions ------------------------------------------------------

// Sends the action queue; returns false if the bridge could not be reached.
bool send_ops()
{
    const std::vector<ops::Op> queue = ops::pending();
    if (queue.empty()) {
        return true;
    }
    Response response;
    if (!http("POST", "/v1/ops", ops::request_body(), response, s_token) || response.status != 200) {
        STICKY_LOGW(kTag, "ops=send result=failed status=%d", response.status);
        return false;
    }
    std::vector<std::string> done;
    cJSON *root = cJSON_Parse(response.body.c_str());
    const cJSON *result = nullptr;
    cJSON_ArrayForEach(result, cJSON_GetObjectItemCaseSensitive(root, "results")) {
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(result, "id");
        const cJSON *status = cJSON_GetObjectItemCaseSensitive(result, "status");
        const bool retry = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(result, "retry"));
        if (!cJSON_IsString(id) || !cJSON_IsString(status)) {
            continue;
        }
        // Applied or already applied: done. Failed: keep only if worth retrying.
        if (std::strcmp(status->valuestring, "failed") != 0 || !retry) {
            done.push_back(id->valuestring);
        }
        STICKY_LOGI(kTag, "ops=result id=%s status=%s", id->valuestring, status->valuestring);
    }
    cJSON_Delete(root);
    ops::remove(done);
    return true;
}

// ---- Recording upload ----------------------------------------------------
//
// GET /v1/recordings/{id} tells how many bytes the bridge has; the rest is
// sent with PUT ?offset=N in chunks. A 409 carries the bridge's count and
// the upload resumes from there. See docs/architecture.md.

constexpr size_t kChunkBytes = 32 * 1024;

int64_t received_from(const std::string &body, bool &complete)
{
    cJSON *root = cJSON_Parse(body.c_str());
    const cJSON *received = cJSON_GetObjectItemCaseSensitive(root, "received");
    complete = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "complete"));
    const int64_t value = cJSON_IsNumber(received) ? static_cast<int64_t>(received->valuedouble) : -1;
    cJSON_Delete(root);
    return value;
}

bool put_chunk(const recorder::Recording &item, size_t offset, const uint8_t *data, size_t length,
               size_t total, Response &out)
{
    const std::string url = std::string(app_config::bridge_url().c_str()) + "/v1/recordings/" + item.id +
                            "?offset=" + std::to_string(offset);
    esp_http_client_config_t config = {};
    config.url = url.c_str();
    config.timeout_ms = kHttpTimeoutMs;
    config.event_handler = on_http_event;
    config.user_data = &out.body;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.method = HTTP_METHOD_PUT;
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == nullptr) {
        return false;
    }
    const std::string auth = "Bearer " + s_token;
    esp_http_client_set_header(client, "Authorization", auth.c_str());
    esp_http_client_set_header(client, "Content-Type", "application/octet-stream");
    esp_http_client_set_header(client, "X-Kind", item.kind == recorder::Kind::Meeting ? "meeting" : "dictation");
    esp_http_client_set_header(client, "X-Started-At", std::to_string(static_cast<long long>(item.started_at)).c_str());
    esp_http_client_set_header(client, "X-Duration-Ms", std::to_string(item.duration_ms).c_str());
    esp_http_client_set_header(client, "X-Total-Bytes", std::to_string(total).c_str());
    if (item.planned_s > 0) {
        esp_http_client_set_header(client, "X-Planned-S", std::to_string(item.planned_s).c_str());
    }
    esp_http_client_set_post_field(client, reinterpret_cast<const char *>(data), static_cast<int>(length));
    const esp_err_t result = esp_http_client_perform(client);
    out.status = result == ESP_OK ? esp_http_client_get_status_code(client) : 0;
    esp_http_client_cleanup(client);
    return result == ESP_OK;
}

// Returns false when the network failed (stop for now, retry later).
bool upload_one(const recorder::Recording &item, uint8_t *buffer)
{
    const std::string path = recorder::file_path(item);
    FILE *file = std::fopen(path.c_str(), "rb");
    long size = 0;
    if (file != nullptr) {
        std::fseek(file, 0, SEEK_END);
        size = std::ftell(file);
    }
    if (file == nullptr || size <= 0) {
        // Nothing to send, now or later: do not try again at every sync.
        STICKY_LOGW(kTag, "upload=failed id=%s reason=%s", item.id.c_str(), file == nullptr ? "file_missing" : "empty");
        if (file != nullptr) {
            std::fclose(file);
        }
        recorder::set_status(item.id, recorder::Status::Failed);
        return true;
    }
    const size_t total = static_cast<size_t>(size);

    Response status;
    bool complete = false;
    if (!http("GET", "/v1/recordings/" + item.id, "", status, s_token) || status.status != 200) {
        std::fclose(file);
        return false;
    }
    int64_t offset = received_from(status.body, complete);
    while (!complete && offset >= 0 && static_cast<size_t>(offset) < total) {
        std::fseek(file, static_cast<long>(offset), SEEK_SET);
        const size_t length = std::fread(buffer, 1, std::min(kChunkBytes, total - static_cast<size_t>(offset)), file);
        if (length == 0) {
            break;
        }
        Response response;
        if (!put_chunk(item, static_cast<size_t>(offset), buffer, length, total, response)) {
            std::fclose(file);
            return false;
        }
        if (response.status == 200 || response.status == 409) {
            offset = received_from(response.body, complete);  // 409: resume where the bridge is
        } else {
            STICKY_LOGW(kTag, "upload=refused id=%s status=%d body=%s", item.id.c_str(), response.status,
                        response.body.c_str());
            std::fclose(file);
            if (response.status >= 500 || response.status == 401) {
                return false;  // bridge trouble, or pair again: the next sync sorts it out
            }
            // Other 4xx never succeed by retrying (see docs/architecture.md).
            recorder::set_status(item.id, recorder::Status::Failed);
            return true;
        }
    }
    std::fclose(file);
    if (complete) {
        recorder::set_status(item.id, recorder::Status::Sent);
        STICKY_LOGI(kTag, "upload=done id=%s bytes=%u", item.id.c_str(), static_cast<unsigned>(total));
    }
    return true;
}

void upload_recordings()
{
    std::vector<recorder::Recording> pending;
    for (recorder::Kind kind : {recorder::Kind::Dictation, recorder::Kind::Meeting}) {
        for (const recorder::Recording &item : recorder::list(kind)) {
            if (recorder::to_send(item)) {
                pending.push_back(item);
            }
        }
    }
    if (pending.empty()) {
        return;
    }
    uint8_t *buffer = static_cast<uint8_t *>(heap_caps_malloc(kChunkBytes, MALLOC_CAP_SPIRAM));
    if (buffer == nullptr) {
        return;
    }
    // Oldest first, so a long meeting does not hold back older dictations.
    std::reverse(pending.begin(), pending.end());
    s_uploading.store(true);
    for (const recorder::Recording &item : pending) {
        if (!upload_one(item, buffer)) {
            set_link(net::Link::BridgeDown);
            break;
        }
    }
    s_uploading.store(false);
    heap_caps_free(buffer);
}

void network_task(void *)
{
    while (true) {
        const EventBits_t bits = xEventGroupGetBits(s_events);
        if ((bits & kWifiUp) == 0) {
            xEventGroupWaitBits(s_events, kWifiUp, pdFALSE, pdFALSE, portMAX_DELAY);
            continue;
        }
        check_clock();
        if (app_config::bridge_url().empty()) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        if (!ensure_paired()) {
            vTaskDelay(kPairPollInterval);
            continue;
        }
        xEventGroupClearBits(s_events, kSyncNow);
        if (!send_ops()) {
            set_link(net::Link::BridgeDown);
        }
        sync_once();
        if (s_status.link == net::Link::Online && !s_token.empty()) {
            fetch_pictures();
            upload_recordings();
        }
        xEventGroupWaitBits(s_events, kSyncNow, pdTRUE, pdFALSE, kSyncInterval);
    }
}

}  // namespace

namespace net {

void start()
{
    app_log_register_tag(kTag);
    s_events = xEventGroupCreate();
    s_status_mutex = xSemaphoreCreateMutex();

    uint8_t mac[6] = {};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    char id[18];
    std::snprintf(id, sizeof(id), "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3],
                  mac[4], mac[5]);
    s_status.device_id = id;

    s_token = storage::get_setting(kTokenKey);
    s_status.pairing = s_token.empty() ? Pairing::Unknown : Pairing::Paired;

    // Quiet the Wi-Fi driver's own chatter on the console.
    esp_log_level_set("wifi", ESP_LOG_WARN);
    STICKY_LOGI(kTag, "bridge=%s", app_config::bridge_url().c_str());
    wifi::start(on_link);
    start_clock();
    xTaskCreatePinnedToCore(network_task, "network", 8192, nullptr, 4, nullptr, 0);
}

Status status()
{
    xSemaphoreTake(s_status_mutex, portMAX_DELAY);
    Status copy = s_status;
    xSemaphoreGive(s_status_mutex);
    if (copy.link == Link::Connecting && !wifi::configured()) {
        copy.link = Link::NoConfig;  // no network remembered yet: see the Wi-Fi screen
    }
    return copy;
}

void suspend()
{
    if (s_events == nullptr) {
        return;
    }
    xEventGroupClearBits(s_events, kWifiUp);
    wifi::suspend();
    set_link(Link::Connecting);
}

void resume()
{
    wifi::resume();  // joining a network asks for a sync
}

bool idle()
{
    if (!ops::pending().empty()) {
        return false;
    }
    for (recorder::Kind kind : {recorder::Kind::Dictation, recorder::Kind::Meeting}) {
        for (const recorder::Recording &item : recorder::list(kind)) {
            if (recorder::to_send(item)) {
                return false;
            }
        }
    }
    return true;
}

bool uploading()
{
    return s_uploading.load();
}

void request_sync()
{
    if (s_events != nullptr) {
        xEventGroupSetBits(s_events, kSyncNow);
    }
}

}  // namespace net
