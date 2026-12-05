// Headless documentation capture: actual firmware screens, fonts, model and
// task handlers. Hardware/network/audio state is fictional and deterministic.
// This is not a hardware emulator or an audio / connectivity acceptance test.
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <ctime>

// Including the implementation lets this documentation tool select screens
// without adding capture-only entry points to the production firmware.
#include "../../firmware/src/ui/screens.cpp"

namespace fixture {
time_t now = 1796116320;  // 2026-12-01 10:12, Europe/Paris
net::Status link{net::Link::Online, net::Pairing::Paired, "", "demo-sticky", true, 1};
wifi::State network{false, "Sticky-Demo", "demo-only", "Demo Wi-Fi", "", "", {"Demo Wi-Fi"}};
recorder::State audio;
std::vector<recorder::Recording> recordings;
uint32_t audio_revision = 0;
uint32_t network_revision = 0;
std::map<std::string, std::string> settings, files;
std::array<uint8_t, 480 * 800> frame;
lv_display_t *display = nullptr;
std::filesystem::path destination;
}

extern "C" time_t time(time_t *out) {
    if (out) *out = fixture::now;
    return fixture::now;
}
int64_t esp_timer_get_time() { return 60000000LL + lv_tick_get() * 1000LL; }
void app_log_register_tag(const char *) {}
bool board_charger_external_power_present() { return false; }
esp_err_t sticky_battery_read(StickyBatteryReading &value) { value.percent = 86; return ESP_OK; }
void sticky_touch_set_menu_open(bool) {}
namespace sound {
void play(Cue) {}
void set_cues_enabled(bool) {}
size_t tone_count() { return 0; }
const char *tone_name(size_t) { return ""; }
void play_tone(size_t) {}
}
namespace lv_port {
void note_interaction() {}
void request_clean_refresh() {}
void set_badge_orientation(bool) {} // capture in the reader's orientation
bool take_swipe(int32_t &, int32_t &, int32_t &, int32_t &) { return false; }
}
namespace power { void request_sleep() { screens::show_sleep_band(true); } }
namespace app_config {
const std::string &bridge_url() { static std::string url = "http://sticky.local:8090"; return url; }
}
namespace storage {
std::string get_setting(const char *key) { return fixture::settings[key]; }
bool set_setting(const char *key, const std::string &value) { fixture::settings[key] = value; return true; }
bool read_file(const char *key, std::string &out) {
    auto it = fixture::files.find(key);
    if (it == fixture::files.end()) return false;
    out = it->second; return true;
}
bool write_file(const char *key, const std::string &value) { fixture::files[key] = value; return true; }
bool save_snapshot() { return write_file("snapshot.json", model::to_json()); }
}
namespace pictures {
std::vector<Picture> list() { return {}; }
void set_wanted(const std::vector<Picture> &) {}
uint8_t *load_l8(const std::string &) { return nullptr; }
uint32_t revision() { return 0; }
}
namespace net {
Status status() { return fixture::link; }
void request_sync() {} // no network access; never fabricate a server response
}
namespace wifi {
State state() { return fixture::network; }
uint32_t revision() { return fixture::network_revision; }
void start_setup() { fixture::network.setup = true; ++fixture::network_revision; }
void stop_setup() { fixture::network.setup = false; ++fixture::network_revision; }
}
namespace recorder {
State state() { return fixture::audio; }
esp_err_t start(Kind kind, uint32_t planned_s) {
    fixture::audio = {true, kind, 0, planned_s, 50}; return ESP_OK;
}
void stop() {
    if (!fixture::audio.recording) return;
    const auto &s = fixture::audio;
    fixture::recordings.insert(fixture::recordings.begin(), {
        "demo-" + std::to_string(fixture::audio_revision), s.kind,
        fixture::now - s.elapsed_ms / 1000, s.elapsed_ms, s.planned_s,
        s.elapsed_ms * 3, Status::Local, true});
    fixture::audio.recording = false; ++fixture::audio_revision;
}
std::vector<Recording> list(Kind kind) {
    std::vector<Recording> result;
    for (const auto &item : fixture::recordings) if (item.kind == kind) result.push_back(item);
    return result;
}
void set_status(const std::string &id, Status status) {
    for (auto &item : fixture::recordings) if (item.id == id) item.status = status;
    ++fixture::audio_revision;
}
bool using_sd() { return true; }
uint32_t free_seconds() { return 8 * 3600; }
uint32_t revision() { return fixture::audio_revision; }
}

void capture(const char *name) {
    screens::update();
    lv_tick_inc(40);
    lv_timer_handler();
    lv_refr_now(fixture::display);
    auto path = fixture::destination / (std::string(name) + ".pgm");
    std::ofstream out(path, std::ios::binary);
    if (!out) throw std::runtime_error("Cannot write capture");
    out << "P5\n480 800\n255\n";
    // Same monochrome/dotted conversion as ui/lv_port.cpp, before panel rotation.
    for (int y = 0; y < 800; ++y) for (int x = 0; x < 480; ++x) {
        const auto gray = fixture::frame[y * 480 + x];
        const bool black = gray == lv_port::kDotted
            ? (y & 1) == 0 && ((x + y) & 3) == 0 : gray < 128;
        out.put(static_cast<char>(black ? 0 : 255));
    }
    std::cout << path.filename().string() << '\n';
}

// Trigger the real LVGL click handler on the first task, instead of drawing a
// separate "checked" mockup. The actual ops.cpp updates the model and queue.
void click_first_task() {
    lv_obj_t *group = lv_obj_get_child(s_body, 0);
    lv_obj_t *frame = lv_obj_get_child(group, 2);
    lv_obj_t *heading = frame ? lv_obj_get_child(frame, 0) : nullptr;
    lv_obj_t *task = heading ? lv_obj_get_child(heading, 0) : nullptr;
    if (!task || !lv_obj_has_flag(task, LV_OBJ_FLAG_CLICKABLE))
        throw std::runtime_error("Task layout changed; update the capture selector");
    lv_obj_send_event(task, LV_EVENT_CLICKED, nullptr);
    if (ops::pending().size() != 1 || !model::snapshot().tasks.front().done)
        throw std::runtime_error("Task action did not update the model and queue");
}

int main(int argc, char **argv) {
    if (argc != 2) { std::cerr << "Usage: capture OUTPUT_DIRECTORY\n"; return 2; }
    fixture::destination = argv[1];
    std::filesystem::create_directories(fixture::destination);
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1); tzset();
    lv_init();
    fixture::display = lv_display_create(480, 800);
    lv_display_set_color_format(fixture::display, LV_COLOR_FORMAT_L8);
    lv_display_set_buffers(fixture::display, fixture::frame.data(), nullptr,
                           fixture::frame.size(), LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(fixture::display, [](lv_display_t *display, const lv_area_t *, uint8_t *) {
        lv_display_flush_ready(display);
    });
    auto &data = model::snapshot();
    data.version = 1; data.synced_at = fixture::now - 120;
    data.tasks = {
        {"prototype", "Try the new prototype", "2026-12-01", false, 3},
        {"plants", "Water the plants", "2026-12-01", false, 1},
        {"ideas", "Sketch your next idea", "2026-12-01"},
        {"share", "Share something useful", "2026-12-03", false, 2},
        {"read", "Read a chapter", ""}};
    data.events = {
        {"design", "Design session", "2026-12-01T10:00:00+01:00", "2026-12-01T11:00:00+01:00", false, "Studio", "Demo"},
        {"lunch", "Lunch with the team", "2026-12-01T12:30:00+01:00", "2026-12-01T13:30:00+01:00", false, "The kitchen", "Demo"},
        {"walk", "Afternoon walk", "2026-12-01T16:00:00+01:00", "2026-12-01T16:30:00+01:00", false, "Outside", "Demo"}};
    data.notes = {
        {"idea", "A small idea", "Build a quiet desk companion.\n\nKeep today's tasks in view. Capture an idea with a button. Leave room to think.", "2026-12-01T09:30:00+01:00"},
        {"weekend", "Weekend plans", "A long walk. A good book. A new project.", "2026-11-30T17:00:00+01:00"}};
    data.card = {"Alex", "Maker", "Independent maker", "Small things studio", "", "alex@example.com", "example.com", card::kVCard};
    model::touch(); ops::init(); screens::init();
    capture("01-tasks");
    click_first_task(); capture("02-task-done");
    // The following scene shows local UI behavior without a network.
    ops::clear(); ops::set_task_done("prototype", false); ops::clear();
    fixture::link.link = net::Link::Connecting; fixture::network.connected.clear();
    capture("03-offline"); click_first_task(); capture("04-offline-done");
    show_menu(true); capture("05-offline-menu"); show_menu(false);
    fixture::link.link = net::Link::Online; fixture::network.connected = "Demo Wi-Fi";
    open_screen(Screen::Agenda); capture("06-agenda");
    open_screen(Screen::Inbox); capture("07-inbox"); open_note("idea"); capture("08-note");
    screens::on_button(StickyButtonEvent::HoldStart);
    fixture::audio.elapsed_ms = 3000; capture("09-dictation");
    fixture::audio.elapsed_ms = 4000; capture("10-dictation");
    fixture::audio.elapsed_ms = 5000; capture("11-dictation");
    screens::on_button(StickyButtonEvent::HoldEnd); open_note(nullptr); capture("12-voice-queued");
    open_screen(Screen::Meeting); capture("13-meeting");
    start_meeting(30); fixture::audio.elapsed_ms = 80000; capture("14-meeting-recording");
    open_screen(Screen::Tasks); capture("15-meeting-background"); recorder::stop();
    screens::on_button(StickyButtonEvent::SingleClick); capture("16-sleep");
    screens::show_sleep_band(false); open_screen(Screen::Card); capture("17-card");
    screens::show_sleep_band(true); capture("18-sleep-card"); screens::show_sleep_band(false);
    open_screen(Screen::Settings); capture("19-settings");
    wifi::start_setup(); capture("20-wifi"); wifi::stop_setup();
    fixture::link.pairing = net::Pairing::WaitingCode; fixture::link.code = "123456";
    capture("21-pairing");
    fixture::link.pairing = net::Pairing::Paired;
    open_screen(Screen::Tasks); screens::update(); show_menu(true); capture("22-menu");
}
