#include "app_config.h"
#include "esp_system.h"
#include "wifi.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>

#include "app_log.h"
#include "cJSON.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "storage.h"

#ifndef STICKY_WIFI_SSID
#define STICKY_WIFI_SSID ""
#endif
#ifndef STICKY_WIFI_PASSWORD
#define STICKY_WIFI_PASSWORD ""
#endif

namespace {

constexpr char kTag[] = "sticky_wifi";  // "wifi" is the driver's own tag
constexpr char kNetworksKey[] = "wifi_nets";
constexpr char kLastKey[] = "wifi_last";
constexpr size_t kMaxSaved = 8;
constexpr size_t kMaxFound = 20;
constexpr int kTriesPerNetwork = 2;
constexpr uint64_t kRescanUs = 15ULL * 1000 * 1000;
constexpr uint64_t kRetryUs = 3ULL * 1000 * 1000;
constexpr uint64_t kSetupTimeoutUs = 10ULL * 60 * 1000 * 1000;
constexpr uint64_t kLeaveSetupUs = 2ULL * 1000 * 1000;  // time for the phone to get the answer
constexpr size_t kMaxFormBytes = 512;

struct Network {
    std::string ssid;
    std::string password;
};

struct Found {
    std::string ssid;
    int rssi = 0;
    bool secure = false;
};

enum class Event : uint8_t {
    StaStart,
    ScanDone,
    Disconnected,
    GotIp,
    Retry,
    SetupStart,
    SetupStop,
    JoinAdded,
};

SemaphoreHandle_t s_mutex = nullptr;  // guards everything below up to s_revision
std::vector<Network> s_saved;
std::vector<Found> s_found;
wifi::State s_state;
std::string s_last;    // last network that gave an address
std::string s_added;   // network just added from the page, to join first
std::atomic<uint32_t> s_revision{0};

QueueHandle_t s_queue = nullptr;
wifi::LinkCallback s_on_link = nullptr;
esp_timer_handle_t s_retry_timer = nullptr;
esp_timer_handle_t s_setup_timer = nullptr;
esp_timer_handle_t s_leave_timer = nullptr;
httpd_handle_t s_server = nullptr;
TaskHandle_t s_dns_task = nullptr;
std::atomic<bool> s_dns_run{false};
std::atomic<bool> s_suspended{false};
std::atomic<bool> s_setup{false};

// Worker-task state (only touched there).
bool s_connecting = false;
bool s_link_up = false;
bool s_switching = false;  // a disconnect asked on purpose, to join s_added
int s_fails = 0;

void lock() { xSemaphoreTake(s_mutex, portMAX_DELAY); }
void unlock() { xSemaphoreGive(s_mutex); }
void changed() { ++s_revision; }

void post(Event event)
{
    if (s_queue != nullptr) {
        xQueueSend(s_queue, &event, 0);
    }
}

// ---- remembered networks ---------------------------------------------------

void save_networks()  // call locked
{
    cJSON *root = cJSON_CreateArray();
    for (const Network &network : s_saved) {
        cJSON *item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "s", network.ssid.c_str());
        cJSON_AddStringToObject(item, "p", network.password.c_str());
        cJSON_AddItemToArray(root, item);
    }
    char *text = cJSON_PrintUnformatted(root);
    storage::set_setting(kNetworksKey, text != nullptr ? text : "[]");
    cJSON_free(text);
    cJSON_Delete(root);

    s_state.saved.clear();
    for (const Network &network : s_saved) {
        s_state.saved.push_back(network.ssid);
    }
    changed();
}

void load_networks()
{
    cJSON *root = cJSON_Parse(storage::get_setting(kNetworksKey).c_str());
    const cJSON *item = nullptr;
    cJSON_ArrayForEach(item, root) {
        const cJSON *ssid = cJSON_GetObjectItemCaseSensitive(item, "s");
        const cJSON *password = cJSON_GetObjectItemCaseSensitive(item, "p");
        if (cJSON_IsString(ssid) && ssid->valuestring[0] != '\0' && s_saved.size() < kMaxSaved) {
            s_saved.push_back({ssid->valuestring, cJSON_IsString(password) ? password->valuestring : ""});
        }
    }
    cJSON_Delete(root);
    s_last = storage::get_setting(kLastKey);
    if (s_saved.empty() && std::strlen(STICKY_WIFI_SSID) > 0) {
        s_saved.push_back({STICKY_WIFI_SSID, STICKY_WIFI_PASSWORD});  // development network, first boot
        save_networks();
    }
    for (const Network &network : s_saved) {
        s_state.saved.push_back(network.ssid);
    }
}

bool find_saved(const std::string &ssid, Network &out)  // call locked
{
    for (const Network &network : s_saved) {
        if (network.ssid == ssid) {
            out = network;
            return true;
        }
    }
    return false;
}

// Adds or replaces a network, most recent first.
void remember(const std::string &ssid, const std::string &password)
{
    lock();
    s_saved.erase(std::remove_if(s_saved.begin(), s_saved.end(),
                                 [&](const Network &network) { return network.ssid == ssid; }),
                  s_saved.end());
    s_saved.insert(s_saved.begin(), {ssid, password});
    if (s_saved.size() > kMaxSaved) {
        s_saved.resize(kMaxSaved);
    }
    s_added = ssid;
    s_state.failed.clear();
    save_networks();
    unlock();
}

void forget(const std::string &ssid)
{
    lock();
    const size_t before = s_saved.size();
    s_saved.erase(std::remove_if(s_saved.begin(), s_saved.end(),
                                 [&](const Network &network) { return network.ssid == ssid; }),
                  s_saved.end());
    if (s_saved.size() != before) {
        save_networks();
    }
    unlock();
}

// ---- joining a network (worker task) ---------------------------------------

void arm(esp_timer_handle_t timer, uint64_t delay_us)
{
    esp_timer_stop(timer);
    esp_timer_start_once(timer, delay_us);
}

void set_trying(const std::string &ssid)
{
    lock();
    if (s_state.trying != ssid) {
        s_state.trying = ssid;
        changed();
    }
    unlock();
}

void join(const Network &network)
{
    wifi_config_t config = {};
    std::strncpy(reinterpret_cast<char *>(config.sta.ssid), network.ssid.c_str(), sizeof(config.sta.ssid) - 1);
    std::strncpy(reinterpret_cast<char *>(config.sta.password), network.password.c_str(),
                 sizeof(config.sta.password) - 1);
    // Never fall back to an open network that only bears a known name.
    config.sta.threshold.authmode = network.password.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
    esp_wifi_set_config(WIFI_IF_STA, &config);
    set_trying(network.ssid);
    s_connecting = true;
    const esp_err_t result = esp_wifi_connect();
    STICKY_LOGI(kTag, "wifi=join ssid_len=%u result=%s", static_cast<unsigned>(network.ssid.size()),
                esp_err_to_name(result));
    if (result != ESP_OK) {
        s_connecting = false;
        arm(s_retry_timer, kRetryUs);
    }
}

void scan()
{
    if (s_suspended.load() || s_connecting) {
        return;
    }
    wifi_scan_config_t config = {};
    if (esp_wifi_scan_start(&config, false) != ESP_OK) {
        arm(s_retry_timer, kRetryUs);
    }
}

// Nothing joined yet: the network just added, else the last one that worked
// (no scan needed, which matters at each wake from sleep), else a scan.
void look_for_a_network()
{
    if (s_suspended.load() || s_connecting || s_link_up) {
        return;
    }
    Network network;
    lock();
    const bool direct = (!s_added.empty() && find_saved(s_added, network)) ||
                        (s_fails == 0 && !s_last.empty() && find_saved(s_last, network));
    const bool any = !s_saved.empty();
    unlock();
    if (direct) {
        join(network);
    } else if (any || s_setup.load()) {
        scan();
    }
}

void on_scan_done()
{
    uint16_t count = kMaxFound;
    wifi_ap_record_t records[kMaxFound];
    if (esp_wifi_scan_get_ap_records(&count, records) != ESP_OK) {
        count = 0;
    }
    std::vector<Found> found;
    for (uint16_t i = 0; i < count; ++i) {  // strongest first
        const std::string ssid = reinterpret_cast<const char *>(records[i].ssid);
        const bool seen = std::any_of(found.begin(), found.end(), [&](const Found &item) { return item.ssid == ssid; });
        if (!ssid.empty() && !seen) {
            found.push_back({ssid, records[i].rssi, records[i].authmode != WIFI_AUTH_OPEN});
        }
    }
    Network best;
    bool have_best = false;
    lock();
    s_found = found;
    for (const Found &item : found) {
        if (find_saved(item.ssid, best)) {
            have_best = true;
            break;
        }
    }
    changed();
    unlock();
    STICKY_LOGI(kTag, "wifi=scan found=%u known=%d", static_cast<unsigned>(found.size()), have_best ? 1 : 0);
    if (s_link_up || s_connecting || s_suspended.load()) {
        return;
    }
    if (have_best) {
        join(best);
    } else {
        arm(s_retry_timer, kRescanUs);
    }
}

void on_disconnected()
{
    const bool was_up = s_link_up;
    s_link_up = false;
    s_connecting = false;
    lock();
    const std::string tried = s_state.trying.empty() ? s_state.connected : s_state.trying;
    if (!s_state.connected.empty()) {
        s_state.connected.clear();
        changed();
    }
    unlock();
    if (was_up && s_on_link != nullptr) {
        s_on_link(false);
    }
    if (s_suspended.load()) {
        set_trying("");
        return;
    }
    if (s_switching) {
        s_switching = false;
        s_fails = 0;
        look_for_a_network();
        return;
    }
    ++s_fails;
    STICKY_LOGW(kTag, "wifi=disconnected fails=%d", s_fails);
    if (s_fails < kTriesPerNetwork) {
        s_connecting = esp_wifi_connect() == ESP_OK;
        if (s_connecting) {
            return;
        }
    }
    // This network does not answer: say so if it was just added (a wrong
    // password, most likely), then look at what else is around.
    lock();
    if (!s_added.empty() && tried == s_added) {
        s_state.failed = s_added;
        s_added.clear();
    }
    s_state.trying.clear();
    changed();
    unlock();
    // A network that keeps refusing (password changed) is not hammered.
    arm(s_retry_timer, s_fails > 4 ? kRescanUs : kRetryUs);
}

void on_got_ip()
{
    s_link_up = true;
    s_connecting = false;
    s_fails = 0;
    wifi_ap_record_t info = {};
    std::string ssid;
    if (esp_wifi_sta_get_ap_info(&info) == ESP_OK) {
        ssid = reinterpret_cast<const char *>(info.ssid);
    }
    lock();
    if (ssid.empty()) {
        ssid = s_state.trying;
    }
    s_state.connected = ssid;
    s_state.trying.clear();
    s_state.failed.clear();
    s_added.clear();
    const bool new_last = ssid != s_last;
    s_last = ssid;
    changed();
    unlock();
    if (new_last) {
        storage::set_setting(kLastKey, ssid);
    }
    STICKY_LOGI(kTag, "wifi=connected rssi=%d", info.rssi);
    if (s_on_link != nullptr) {
        s_on_link(true);
    }
}

// ---- setup page -------------------------------------------------------------

std::string html(const std::string &text)
{
    std::string out;
    for (const char c : text) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&#39;"; break;
        default: out += c;
        }
    }
    return out;
}

int hex_value(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// One field of an application/x-www-form-urlencoded body.
std::string form_field(const std::string &body, const char *name)
{
    const std::string wanted = std::string(name) + "=";
    size_t start = 0;
    while (start <= body.size()) {
        size_t end = body.find('&', start);
        if (end == std::string::npos) {
            end = body.size();
        }
        if (body.compare(start, wanted.size(), wanted) == 0) {
            std::string value;
            for (size_t i = start + wanted.size(); i < end; ++i) {
                if (body[i] == '+') {
                    value += ' ';
                } else if (body[i] == '%' && i + 2 < end && hex_value(body[i + 1]) >= 0 && hex_value(body[i + 2]) >= 0) {
                    value += static_cast<char>(hex_value(body[i + 1]) * 16 + hex_value(body[i + 2]));
                    i += 2;
                } else {
                    value += body[i];
                }
            }
            return value;
        }
        start = end + 1;
    }
    return "";
}

constexpr char kPageHead[] =
    "<!doctype html><html lang=\"fr\"><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>Wi-Fi du Sticky</title><style>"
    "*{box-sizing:border-box}body{margin:0;padding:20px;background:#eee;color:#222;font:17px/1.45 system-ui,sans-serif}"
    "main{max-width:480px;margin:0 auto}h1{font-size:28px;margin:8px 0 16px}h2{font-size:20px;margin:28px 0 8px}"
    ".box{background:#fff;border:1px solid #ccc;border-radius:14px;padding:6px 14px}"
    ".net{display:flex;align-items:center;gap:10px;padding:11px 0;border-bottom:1px solid #eee}.net:last-child{border:0}"
    ".net span{flex:1;overflow-wrap:anywhere}.net small{color:#666}"
    "label.f{display:block;margin:16px 0 0;color:#555;font-size:15px}"
    "input[type=text]{width:100%;font:inherit;padding:10px;border:1px solid #555;border-radius:8px}"
    "button{font:inherit;padding:11px 16px;border:1px solid #222;border-radius:8px;background:#222;color:#fff}"
    "button.s{background:#fff;color:#222;padding:6px 10px;font-size:15px}"
    ".note{border:2px solid #222;border-radius:10px;padding:12px;background:#fff}a{color:#222}"
    "</style></head><body><main><h1>Wi-Fi du Sticky</h1>";
constexpr char kPageFoot[] = "</main></body></html>";

const char *signal_text(int rssi)
{
    return rssi >= -60 ? "signal fort" : rssi >= -72 ? "signal moyen" : "signal faible";
}

esp_err_t send_page(httpd_req_t *request, const std::string &body)
{
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    const std::string page = std::string(kPageHead) + body + kPageFoot;
    return httpd_resp_send(request, page.c_str(), static_cast<ssize_t>(page.size()));
}

esp_err_t handle_home(httpd_req_t *request)
{
    lock();
    const std::vector<Found> found = s_found;
    const wifi::State state = s_state;
    unlock();
    post(Event::Retry);  // refresh the list for the next visit

    std::string body;
    if (!state.failed.empty()) {
        body += "<p class=\"note\">Connexion à « " + html(state.failed) +
                " » impossible. Vérifiez le mot de passe, puis enregistrez de nouveau.</p>";
    }
    body += "<form method=\"post\" action=\"/bridge\"><h2>Serveur de l’application</h2>"
            "<p>Lancez le serveur de démonstration sur votre ordinateur, puis saisissez son adresse IP locale.</p>"
            "<label class=\"f\">Adresse du serveur<input name=\"bridge\" type=\"url\" maxlength=\"200\" required "
            "placeholder=\"http://192.168.1.10:8090\" value=\"" + html(app_config::bridge_url()) + "\"></label>"
            "<p><button>Enregistrer et redémarrer</button></p></form>";
    body += "<form method=\"post\" action=\"/save\"><h2>Choisir un réseau</h2>";
    if (found.empty()) {
        body += "<p>Recherche des réseaux en cours… <a href=\"/\">Actualiser</a></p>";
    } else {
        body += "<div class=\"box\">";
        for (const Found &item : found) {
            body += "<label class=\"net\"><input type=\"radio\" name=\"ssid\" value=\"" + html(item.ssid) + "\"><span>" +
                    html(item.ssid) + "</span><small>" + signal_text(item.rssi) + (item.secure ? "" : " · ouvert") +
                    "</small></label>";
        }
        body += "</div><p><a href=\"/\">Actualiser la liste</a></p>";
    }
    body += "<label class=\"f\">Ou un réseau masqué, par son nom"
            "<input type=\"text\" name=\"other\" maxlength=\"32\" autocapitalize=\"off\" autocorrect=\"off\"></label>"
            "<label class=\"f\">Mot de passe (vide pour un réseau ouvert)"
            "<input type=\"text\" name=\"password\" maxlength=\"63\" autocapitalize=\"off\" autocorrect=\"off\" "
            "autocomplete=\"off\" spellcheck=\"false\"></label>"
            "<p><button>Enregistrer et connecter</button></p></form>";
    if (!state.saved.empty()) {
        body += "<h2>Réseaux enregistrés</h2><div class=\"box\">";
        for (const std::string &ssid : state.saved) {
            body += "<form class=\"net\" method=\"post\" action=\"/forget\"><span>" + html(ssid) +
                    (ssid == state.connected ? " <small>· connecté</small>" : "") +
                    "</span><input type=\"hidden\" name=\"ssid\" value=\"" + html(ssid) +
                    "\"><button class=\"s\">Oublier</button></form>";
        }
        body += "</div>";
    }
    return send_page(request, body);
}

bool read_form(httpd_req_t *request, std::string &body)
{
    if (request->content_len == 0 || request->content_len > kMaxFormBytes) {
        return false;
    }
    body.resize(request->content_len);
    size_t received = 0;
    while (received < body.size()) {
        const int count = httpd_req_recv(request, body.data() + received, body.size() - received);
        if (count <= 0) {
            return false;
        }
        received += static_cast<size_t>(count);
    }
    return true;
}

esp_err_t handle_bridge(httpd_req_t *request)
{
    std::string body;
    if (!read_form(request, body)) return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid form");
    const esp_err_t result = app_config::save_bridge_url(form_field(body, "bridge"));
    if (result != ESP_OK) {
        return send_page(request, result == ESP_ERR_INVALID_STATE
            ? "<p>Pour changer de serveur, sauvegardez le Sticky puis faites une installation complète.</p><a href=\"/\">Retour</a>"
            : "<p>Adresse invalide. Utilisez http://IP:8090 ou https://votre-serveur, sans chemin ni identifiants.</p><a href=\"/\">Retour</a>");
    }
    const esp_err_t sent = send_page(request, "<p>Adresse enregistrée. Le Sticky redémarre.</p>");
    static esp_timer_handle_t reboot = nullptr;
    if (reboot == nullptr) {
        esp_timer_create_args_t args = {};
        args.callback = [](void *) { esp_restart(); };
        args.name = "portal_reboot";
        if (esp_timer_create(&args, &reboot) != ESP_OK) return sent;
    }
    esp_timer_stop(reboot);
    esp_timer_start_once(reboot, 1500000);
    return sent;
}

esp_err_t handle_save(httpd_req_t *request)
{
    std::string body;
    if (!read_form(request, body)) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Formulaire invalide");
    }
    std::string ssid = form_field(body, "other");
    if (ssid.empty()) {
        ssid = form_field(body, "ssid");
    }
    const std::string password = form_field(body, "password");
    if (ssid.empty() || ssid.size() > 32) {
        return send_page(request, "<p class=\"note\">Choisissez un réseau dans la liste, ou saisissez son nom.</p>"
                                  "<p><a href=\"/\">Revenir</a></p>");
    }
    if (!password.empty() && (password.size() < 8 || password.size() > 63)) {
        return send_page(request, "<p class=\"note\">Un mot de passe Wi-Fi compte de 8 à 63 caractères.</p>"
                                  "<p><a href=\"/\">Revenir</a></p>");
    }
    remember(ssid, password);
    STICKY_LOGI(kTag, "wifi=added ssid_len=%u", static_cast<unsigned>(ssid.size()));
    arm(s_leave_timer, kLeaveSetupUs);
    return send_page(request, "<p class=\"note\">Enregistré. Le Sticky se connecte à « " + html(ssid) +
                              " ».</p><p>Ce réseau de réglage s’arrête : votre téléphone va retrouver son "
                              "réseau habituel. Le résultat s’affiche sur l’écran du Sticky.</p>");
}

esp_err_t handle_forget(httpd_req_t *request)
{
    std::string body;
    if (!read_form(request, body)) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Formulaire invalide");
    }
    forget(form_field(body, "ssid"));
    httpd_resp_set_status(request, "303 See Other");
    httpd_resp_set_hdr(request, "Location", "/");
    return httpd_resp_send(request, nullptr, 0);
}

// Any other address (the phone's connectivity check) leads to the page:
// that is what makes it open by itself.
esp_err_t handle_other(httpd_req_t *request, httpd_err_code_t)
{
    httpd_resp_set_status(request, "302 Found");
    httpd_resp_set_hdr(request, "Location", "http://192.168.4.1/");
    return httpd_resp_send(request, nullptr, 0);
}

// Answers every DNS question with the access point's address.
void dns_task(void *)
{
    const int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_port = htons(53);
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    timeval timeout = {1, 0};
    if (sock >= 0) {
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    }
    if (sock < 0 || bind(sock, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0) {
        STICKY_LOGW(kTag, "dns=start result=failed");
    } else {
        uint8_t packet[512];
        while (s_dns_run.load()) {
            sockaddr_in from = {};
            socklen_t from_length = sizeof(from);
            const int length = recvfrom(sock, packet, sizeof(packet) - 16, 0, reinterpret_cast<sockaddr *>(&from),
                                        &from_length);
            if (length < 12 || (packet[2] & 0x80) != 0) {
                continue;  // timeout, too short, or not a question
            }
            packet[2] = 0x81;  // answer, recursion desired
            packet[3] = 0x80;  // recursion available, no error
            packet[6] = 0;
            packet[7] = 1;     // one answer
            packet[8] = packet[9] = packet[10] = packet[11] = 0;
            const uint8_t answer[16] = {0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 30, 0, 4, 192, 168, 4, 1};
            std::memcpy(packet + length, answer, sizeof(answer));
            sendto(sock, packet, length + sizeof(answer), 0, reinterpret_cast<sockaddr *>(&from), from_length);
        }
    }
    if (sock >= 0) {
        close(sock);
    }
    s_dns_task = nullptr;
    vTaskDelete(nullptr);
}

void open_setup()
{
    if (s_setup.load() || s_suspended.load()) {
        return;
    }
    uint8_t mac[6] = {};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    char name[16];
    std::snprintf(name, sizeof(name), "Sticky-%02X%02X", mac[4], mac[5]);
    // Easy to read and to type: no 0/o, 1/l/i.
    static const char alphabet[] = "abcdefghjkmnpqrstuvwxyz23456789";
    std::string password;
    for (int i = 0; i < 8; ++i) {
        password += alphabet[esp_random() % (sizeof(alphabet) - 1)];
    }

    wifi_config_t config = {};
    std::strncpy(reinterpret_cast<char *>(config.ap.ssid), name, sizeof(config.ap.ssid) - 1);
    config.ap.ssid_len = static_cast<uint8_t>(std::strlen(name));
    std::strncpy(reinterpret_cast<char *>(config.ap.password), password.c_str(), sizeof(config.ap.password) - 1);
    config.ap.channel = 1;
    config.ap.authmode = WIFI_AUTH_WPA2_PSK;
    config.ap.max_connection = 2;
    esp_wifi_set_mode(WIFI_MODE_APSTA);
    esp_wifi_set_config(WIFI_IF_AP, &config);

    httpd_config_t server = HTTPD_DEFAULT_CONFIG();
    server.stack_size = 8192;
    server.lru_purge_enable = true;
    server.max_open_sockets = 4;
    if (httpd_start(&s_server, &server) == ESP_OK) {
        const httpd_uri_t bridge = {"/bridge", HTTP_POST, handle_bridge, nullptr};
        httpd_register_uri_handler(s_server, &bridge);
        const httpd_uri_t home = {"/", HTTP_GET, handle_home, nullptr};
        const httpd_uri_t save = {"/save", HTTP_POST, handle_save, nullptr};
        const httpd_uri_t drop = {"/forget", HTTP_POST, handle_forget, nullptr};
        httpd_register_uri_handler(s_server, &home);
        httpd_register_uri_handler(s_server, &save);
        httpd_register_uri_handler(s_server, &drop);
        httpd_register_err_handler(s_server, HTTPD_404_NOT_FOUND, handle_other);
    } else {
        s_server = nullptr;
        STICKY_LOGW(kTag, "setup=http result=failed");
    }
    s_dns_run.store(true);
    if (s_dns_task == nullptr) {
        xTaskCreate(dns_task, "wifi_dns", 4096, nullptr, 3, &s_dns_task);
    }

    s_setup.store(true);
    lock();
    s_state.setup = true;
    s_state.ap_ssid = name;
    s_state.ap_password = password;
    s_state.failed.clear();
    changed();
    unlock();
    arm(s_setup_timer, kSetupTimeoutUs);
    STICKY_LOGI(kTag, "setup=open ap=%s", name);
    scan();  // the list for the page
}

void close_setup()
{
    if (!s_setup.load()) {
        return;
    }
    esp_timer_stop(s_setup_timer);
    s_dns_run.store(false);
    if (s_server != nullptr) {
        httpd_stop(s_server);
        s_server = nullptr;
    }
    esp_wifi_set_mode(WIFI_MODE_STA);
    s_setup.store(false);
    lock();
    s_state.setup = false;
    s_state.ap_password.clear();
    changed();
    unlock();
    STICKY_LOGI(kTag, "setup=closed");
}

// The page added a network: leave setup and join it, dropping the current
// one if need be.
void join_added()
{
    close_setup();
    s_fails = 0;
    if (s_link_up || s_connecting) {
        s_switching = true;
        esp_wifi_disconnect();
    } else {
        look_for_a_network();
    }
}

// ---- worker task -------------------------------------------------------------

void on_wifi_event(void *, esp_event_base_t base, int32_t id, void *)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        post(Event::StaStart);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        post(Event::ScanDone);
    } else if (base == WIFI_EVENT && (id == WIFI_EVENT_STA_DISCONNECTED || id == WIFI_EVENT_STA_STOP)) {
        post(Event::Disconnected);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        post(Event::GotIp);
    }
}

void worker(void *)
{
    Event event;
    while (true) {
        if (xQueueReceive(s_queue, &event, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        switch (event) {
        case Event::StaStart:
            s_fails = 0;
            s_connecting = false;
            look_for_a_network();
            break;
        case Event::ScanDone:
            on_scan_done();
            break;
        case Event::Disconnected:
            on_disconnected();
            break;
        case Event::GotIp:
            on_got_ip();
            break;
        case Event::Retry:
            if (s_link_up) {
                if (s_setup.load()) {
                    scan();  // only to refresh the page's list
                }
            } else {
                look_for_a_network();
            }
            break;
        case Event::SetupStart:
            open_setup();
            break;
        case Event::SetupStop:
            close_setup();
            break;
        case Event::JoinAdded:
            join_added();
            break;
        }
    }
}

esp_timer_handle_t timer_for(Event event, const char *name)
{
    esp_timer_create_args_t args = {};
    args.callback = [](void *arg) { post(static_cast<Event>(reinterpret_cast<intptr_t>(arg))); };
    args.arg = reinterpret_cast<void *>(static_cast<intptr_t>(event));
    args.name = name;
    esp_timer_handle_t timer = nullptr;
    esp_timer_create(&args, &timer);
    return timer;
}

}  // namespace

namespace wifi {

void start(LinkCallback on_link)
{
    app_log_register_tag(kTag);
    s_on_link = on_link;
    s_mutex = xSemaphoreCreateMutex();
    s_queue = xQueueCreate(16, sizeof(Event));
    load_networks();
    s_retry_timer = timer_for(Event::Retry, "wifi_retry");
    s_setup_timer = timer_for(Event::SetupStop, "wifi_setup");
    s_leave_timer = timer_for(Event::JoinAdded, "wifi_leave");
    xTaskCreatePinnedToCore(worker, "wifi", 8192, nullptr, 4, nullptr, 0);

    esp_netif_init();
    esp_event_loop_create_default();
    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();  // used by setup only
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&init);
    esp_wifi_set_storage(WIFI_STORAGE_RAM);  // the networks are kept by this module
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi_event, nullptr);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_wifi_event, nullptr);
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_start();
    STICKY_LOGI(kTag, "wifi=start saved=%u", static_cast<unsigned>(s_saved.size()));
}

bool configured()
{
    lock();
    const bool any = !s_saved.empty();
    unlock();
    return any;
}

State state()
{
    lock();
    State copy = s_state;
    unlock();
    return copy;
}

uint32_t revision()
{
    return s_revision.load();
}

void suspend()
{
    if (s_queue == nullptr || s_suspended.load()) {
        return;
    }
    stop_setup();
    s_suspended.store(true);
    esp_timer_stop(s_retry_timer);
    esp_wifi_stop();
    STICKY_LOGI(kTag, "wifi=suspended");
}

void resume()
{
    if (!s_suspended.load()) {
        return;
    }
    s_suspended.store(false);
    esp_wifi_start();  // STA_START looks for a network
    STICKY_LOGI(kTag, "wifi=resumed");
}

void start_setup()
{
    post(Event::SetupStart);
}

void stop_setup()
{
    if (s_setup.load()) {
        post(Event::SetupStop);
    }
}

bool setup_active()
{
    return s_setup.load();
}

}  // namespace wifi
