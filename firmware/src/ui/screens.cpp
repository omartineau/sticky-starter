#include "esp_timer.h"
#include "driver/gpio.h"
#include "pin_config.h"
#include "wifi.h"
#include "power_mode.h"
#include "pictures.h"
#include "storage.h"
#include "esp_heap_caps.h"
#include "screens.h"
#include "app_config.h"

#include <algorithm>
#include <climits>
#include <functional>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include "app_log.h"
#include "esp_random.h"
#include "recorder.h"
#include "card_content.h"
#include "board_charger.h"
#include "lv_port.h"
#include "lvgl.h"
#include "model.h"
#include "ops.h"
#include "net.h"
#include "sound.h"
#include "sticky_battery.h"
#include "sticky_touch.h"

LV_FONT_DECLARE(inter_20);
LV_FONT_DECLARE(inter_24);
LV_FONT_DECLARE(inter_bold_18);
LV_FONT_DECLARE(inter_bold_22);
LV_FONT_DECLARE(inter_semibold_26);
LV_FONT_DECLARE(inter_bold_28);
LV_FONT_DECLARE(inter_bold_32);
LV_FONT_DECLARE(inter_bold_44);
LV_FONT_DECLARE(inter_bold_56);
LV_IMAGE_DECLARE(icon_tasks);
LV_IMAGE_DECLARE(icon_agenda);
LV_IMAGE_DECLARE(icon_card);
LV_IMAGE_DECLARE(icon_inbox);
LV_IMAGE_DECLARE(icon_voice);
LV_IMAGE_DECLARE(icon_meeting);
LV_IMAGE_DECLARE(icon_sounds);
LV_IMAGE_DECLARE(icon_settings);
LV_IMAGE_DECLARE(icon_moon);
LV_IMAGE_DECLARE(icon_refresh);



namespace {

constexpr char kTag[] = "screens";

// Three tones, nothing else: black, white and dotted. Text and lines are
// black or white; the dotted tone is for surfaces only (bands, secondary
// cards), since dots would break up letters and thin strokes. What matters
// less is told by size and weight, not by a lighter ink.
const lv_color_t kBlack = lv_color_black();
const lv_color_t kWhite = lv_color_white();
const lv_color_t kDotted = lv_color_make(lv_port::kDotted, lv_port::kDotted, lv_port::kDotted);

constexpr int32_t kHeaderHeight = 68;
constexpr int32_t kHandleHeight = 26;  // pull handle under the header
constexpr int32_t kBodyHeight = lv_port::kHeight - kHeaderHeight - kHandleHeight;
constexpr int32_t kPad = 16;

enum class View { Tasks, Agenda };

const char *kDays[] = {"Dimanche", "Lundi", "Mardi", "Mercredi", "Jeudi", "Vendredi", "Samedi"};

lv_obj_t *s_screen = nullptr;
lv_obj_t *s_date = nullptr;
lv_obj_t *s_clock = nullptr;
lv_obj_t *s_wifi = nullptr;
lv_obj_t *s_rec_badge = nullptr;  // "REC 12 min" in the header while a meeting records
uint32_t s_built_rec_minutes = UINT32_MAX;
lv_obj_t *s_battery = nullptr;
lv_obj_t *s_body = nullptr;
lv_obj_t *s_card = nullptr;  // full-screen business card
lv_obj_t *s_menu = nullptr;  // full-screen menu (swipe down to open)
lv_obj_t *s_menu_status = nullptr;
lv_obj_t *s_sounds = nullptr;  // sound test screen
lv_obj_t *s_app = nullptr;        // Meeting or Dictation screen
lv_obj_t *s_listening = nullptr;  // dictation in progress (AI button held)
lv_obj_t *s_rec_elapsed = nullptr;
lv_obj_t *s_rec_bar = nullptr;
lv_obj_t *s_listen_elapsed = nullptr;
uint32_t s_built_rec_revision = UINT32_MAX;
bool s_built_rec_running = false;
uint32_t s_built_rec_seconds = UINT32_MAX;
lv_obj_t *s_overlay = nullptr;

View s_view = View::Tasks;
// The screen in front: one at a time. Tasks and Agenda live in the main
// frame; Card and Sounds are full-screen layers. The menu sits above all.
enum class Screen { Tasks, Agenda, Card, Sounds, Meeting, Inbox, Settings };
Screen s_current = Screen::Tasks;
int s_agenda_offset = 0;  // days from today, -1..7
uint32_t s_built_revision = UINT32_MAX;
int s_built_minute = -1;
int s_built_agenda_slot = -1;
long s_built_day = -1;
std::string s_built_icons;
std::string s_built_overlay;

// ---- helpers ----------------------------------------------------------

lv_obj_t *box(lv_obj_t *parent)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const std::string &text)
{
    lv_obj_t *obj = lv_label_create(parent);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_set_style_text_color(obj, color, 0);
    lv_label_set_text(obj, text.c_str());
    return obj;
}

lv_obj_t *wrapped(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const std::string &text)
{
    lv_obj_t *obj = label(parent, font, color, text);
    lv_obj_set_width(obj, LV_PCT(100));
    lv_label_set_long_mode(obj, LV_LABEL_LONG_WRAP);
    return obj;
}

lv_obj_t *column(lv_obj_t *parent, int32_t gap)
{
    lv_obj_t *obj = box(parent);
    lv_obj_set_size(obj, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(obj, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(obj, gap, 0);
    return obj;
}

lv_obj_t *row(lv_obj_t *parent, int32_t gap)
{
    lv_obj_t *obj = box(parent);
    lv_obj_set_size(obj, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(obj, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(obj, gap, 0);
    return obj;
}

lv_obj_t *card(lv_obj_t *parent, int32_t border, bool inverted)
{
    lv_obj_t *obj = column(parent, 4);
    lv_obj_set_style_border_width(obj, border, 0);
    lv_obj_set_style_border_color(obj, kBlack, 0);
    lv_obj_set_style_radius(obj, 10, 0);
    lv_obj_set_style_pad_hor(obj, 12, 0);
    lv_obj_set_style_pad_ver(obj, 8, 0);
    lv_obj_set_style_bg_color(obj, inverted ? kBlack : kWhite, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    return obj;
}

// Uppercase section title with letter spacing ("EN RETARD", "ENSUITE").
lv_obj_t *kicker(lv_obj_t *parent, const std::string &text, lv_color_t color = lv_color_black())
{
    lv_obj_t *obj = label(parent, &inter_bold_18, color, text);
    lv_obj_set_style_text_letter_space(obj, 2, 0);
    return obj;
}

// Section title with a dotted band underneath.
void section_title(lv_obj_t *parent, const std::string &text)
{
    kicker(parent, text);
    lv_obj_t *band = box(parent);
    lv_obj_set_size(band, LV_PCT(100), 6);
    lv_obj_set_style_bg_color(band, kDotted, 0);
    lv_obj_set_style_bg_opa(band, LV_OPA_COVER, 0);
}

// A padded vertical stack inside the scrolling body.
lv_obj_t *section(lv_obj_t *parent, int32_t gap)
{
    lv_obj_t *obj = column(parent, gap);
    lv_obj_set_style_pad_hor(obj, kPad, 0);
    lv_obj_set_style_pad_top(obj, 14, 0);
    return obj;
}

lv_obj_t *checkbox(lv_obj_t *parent, lv_color_t color)
{
    lv_obj_t *obj = box(parent);
    lv_obj_set_size(obj, 22, 22);
    lv_obj_set_style_radius(obj, 3, 0);
    lv_obj_set_style_border_width(obj, 3, 0);
    lv_obj_set_style_border_color(obj, color, 0);
    return obj;
}

// Importance pictogram: 1 to 4 rising bars; urgent is boxed in black.
void importance_icon(lv_obj_t *parent, int importance)
{
    if (importance <= 0) {
        return;
    }
    lv_obj_t *icon = box(parent);
    lv_obj_set_size(icon, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(icon, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(icon, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(icon, 3, 0);
    const bool urgent = importance >= 4;
    if (urgent) {
        lv_obj_set_style_bg_color(icon, kBlack, 0);
        lv_obj_set_style_bg_opa(icon, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(icon, 4, 0);
        lv_obj_set_style_pad_all(icon, 4, 0);
    }
    for (int i = 0; i < importance; ++i) {
        lv_obj_t *bar = box(icon);
        lv_obj_set_size(bar, 4, 10 + 3 * i);
        lv_obj_set_style_bg_color(bar, urgent ? kWhite : kBlack, 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    }
}

struct tm now_local()
{
    time_t now = time(nullptr);
    struct tm local = {};
    localtime_r(&now, &local);
    return local;
}

bool clock_valid()
{
    return time(nullptr) > 1700000000;
}

long day_number(int year, int month0, int mday)
{
    struct tm t = {};
    t.tm_year = year;
    t.tm_mon = month0;
    t.tm_mday = mday;
    t.tm_hour = 12;
    t.tm_isdst = -1;
    return static_cast<long>(mktime(&t) / 86400);
}

long today_number()
{
    const struct tm local = now_local();
    return day_number(local.tm_year, local.tm_mon, local.tm_mday);
}

struct tm date_of_day(long day)
{
    time_t t = static_cast<time_t>(day) * 86400 + 12 * 3600;
    struct tm local = {};
    localtime_r(&t, &local);
    return local;
}

std::string two(int value)
{
    char text[8];
    std::snprintf(text, sizeof(text), "%02d", value);
    return text;
}

std::string hhmm(int minutes)
{
    return two(minutes / 60) + ":" + two(minutes % 60);
}

// "Mercredi 25", "Demain", "Aujourd'hui"
std::string day_title(long day)
{
    const long delta = day - today_number();
    if (delta == 0) {
        return "Aujourd’hui";
    }
    if (delta == 1) {
        return "Demain";
    }
    if (delta == -1) {
        return "Hier";
    }
    const struct tm t = date_of_day(day);
    return std::string(kDays[t.tm_wday]) + " " + std::to_string(t.tm_mday);
}

std::string upper(const std::string &text)
{
    // ASCII and Latin-1 accented letters (UTF-8 0xC3 xx); enough for titles.
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c == 0xC3 && i + 1 < text.size()) {
            const unsigned char next = static_cast<unsigned char>(text[i + 1]);
            out += static_cast<char>(c);
            out += static_cast<char>(next >= 0xA0 && next <= 0xBE ? next - 0x20 : next);
            ++i;
        } else {
            out += static_cast<char>(c >= 'a' && c <= 'z' ? c - 32 : c);
        }
    }
    return out;
}

// ---- header and footer ------------------------------------------------

void select_view(View view)
{
    if (s_view != view) {
        s_view = view;
        s_agenda_offset = 0;
        s_built_revision = UINT32_MAX;
        lv_port::note_interaction();
    }
}

// ---- business card (badge mode) ---------------------------------------

void show_card(bool visible);
void show_menu(bool visible);
void show_sounds(bool visible);
bool sounds_open();
void open_screen(Screen screen);
bool menu_open();
void select_view(View view);
void refresh_body();

uint32_t s_built_card_revision = 0;
// Asleep, the card leaves a strip at its foot for the sleep band (last
// update, battery) and takes a smaller QR code to fit.
constexpr int32_t kCardStripHeight = 44;
bool s_card_compact = false;

// The card sent by the bridge, or the built-in one when the bridge has none.
Card current_card()
{
    model::lock();
    Card value = model::snapshot().card;
    model::unlock();
    if (value.first_name.empty() && value.last_name.empty()) {
        value.first_name = card::kFirstName;
        value.last_name = card::kLastName;
        value.phone = card::kPhone;
        value.email = card::kEmail;
        value.vcard = card::kVCard;
    }
    return value;
}

void build_card()
{
    const Card data = current_card();
    s_built_card_revision = model::card_revision();
    s_card = box(lv_layer_top());
    lv_obj_set_size(s_card, lv_port::kWidth, lv_port::kHeight - (s_card_compact ? kCardStripHeight : 0));
    lv_obj_set_style_bg_color(s_card, kWhite, 0);
    lv_obj_set_style_bg_opa(s_card, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(s_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_hor(s_card, 28, 0);
    lv_obj_set_style_pad_top(s_card, 26, 0);
    lv_obj_set_style_pad_row(s_card, 0, 0);

    label(s_card, &inter_bold_32, kBlack, app_config::kAppName);

    lv_obj_t *name = column(s_card, 0);
    lv_obj_set_style_pad_top(name, 18, 0);
    lv_obj_t *first = label(name, &inter_bold_56, kBlack, data.first_name);
    lv_obj_set_style_text_line_space(first, 0, 0);
    label(name, &inter_bold_56, kBlack, data.last_name);

    lv_obj_t *band = box(s_card);
    lv_obj_set_size(band, 72, 8);
    lv_obj_set_style_margin_top(band, 14, 0);
    lv_obj_set_style_bg_color(band, kBlack, 0);
    lv_obj_set_style_bg_opa(band, LV_OPA_COVER, 0);

    lv_obj_t *contact = column(s_card, 4);
    lv_obj_set_style_pad_top(contact, 16, 0);
    std::string role = data.title;
    if (!data.company.empty()) {
        role += (role.empty() ? "" : " · ") + data.company;
    }
    if (!role.empty()) {
        lv_obj_t *role_label = wrapped(contact, &inter_24, kBlack, role);
        lv_obj_set_style_pad_bottom(role_label, 6, 0);
    }
    if (!data.phone.empty()) {
        label(contact, &inter_bold_32, kBlack, data.phone);
    }
    if (!data.email.empty()) {
        label(contact, &inter_bold_32, kBlack, data.email);
    }

    // QR code of the vCard, centred in the remaining space.
    lv_obj_t *holder = box(s_card);
    lv_obj_set_width(holder, LV_PCT(100));
    lv_obj_set_flex_grow(holder, 1);
    lv_obj_t *qr = lv_qrcode_create(holder);
    lv_qrcode_set_size(qr, s_card_compact ? 250 : 290);
    lv_qrcode_set_dark_color(qr, kBlack);
    lv_qrcode_set_light_color(qr, kWhite);
    const std::string vcard = data.vcard.empty() ? std::string(card::kVCard) : data.vcard;
    if (lv_qrcode_update(qr, vcard.c_str(), vcard.size()) != LV_RESULT_OK && !data.vcard.empty()) {
        // Too long for a QR code: the built-in card rather than a white square.
        const std::string fallback = card::kVCard;
        lv_qrcode_update(qr, fallback.c_str(), fallback.size());
    }
    lv_obj_center(qr);
    lv_obj_add_flag(s_card, LV_OBJ_FLAG_HIDDEN);
}

void show_card(bool visible)
{
    if (s_card == nullptr) {
        build_card();
    }
    if (visible) {
        lv_obj_remove_flag(s_card, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_card, LV_OBJ_FLAG_HIDDEN);
    }
    // The badge hangs from its ring: it is read the other way up.
    lv_port::set_badge_orientation(visible);
    if (visible) {
        // The card stays on show for a long time: start from a clean glass.
        lv_port::request_clean_refresh();
    }
    lv_port::note_interaction();
}

// ---- menu (full screen) ------------------------------------------------

std::string sync_text(const net::Status &status)
{
    model::lock();
    const time_t synced = model::snapshot().synced_at;
    model::unlock();
    std::string when;
    if (synced > 1700000000) {
        struct tm t = {};
        localtime_r(&synced, &t);
        when = " · Sync à " + hhmm(t.tm_hour * 60 + t.tm_min);
    }
    switch (status.link) {
    case net::Link::Online:
        return "En ligne" + when;
    case net::Link::BridgeDown:
        return "Pont injoignable" + when;
    case net::Link::Connecting:
        return "Hors ligne" + when;
    case net::Link::NoConfig:
        return "Wi-Fi non configuré";
    }
    return "";
}

enum class Tile { Tasks, Agenda, Card, Sounds, Meeting, Inbox, Settings, Soon };

// Selectable tiles of the open menu, in reading order, and the one
// highlighted for the side buttons.
std::vector<std::pair<lv_obj_t *, Tile>> s_menu_tiles;
size_t s_menu_focus = 0;

void pick_tile(Tile picked)
{
    STICKY_LOGI(kTag, "menu=pick tile=%d", static_cast<int>(picked));
    show_menu(false);
    open_screen(picked == Tile::Card        ? Screen::Card
                : picked == Tile::Sounds    ? Screen::Sounds
                : picked == Tile::Agenda    ? Screen::Agenda
                : picked == Tile::Meeting   ? Screen::Meeting
                : picked == Tile::Inbox     ? Screen::Inbox
                : picked == Tile::Settings      ? Screen::Settings
                                            : Screen::Tasks);
}

lv_obj_t *menu_tile(lv_obj_t *parent, const char *name, const lv_image_dsc_t *icon, Tile kind, bool active)
{
    lv_obj_t *tile = box(parent);
    lv_obj_set_size(tile, (lv_port::kWidth - 2 * kPad - 12) / 2, 96);
    lv_obj_set_style_radius(tile, 14, 0);
    lv_obj_set_style_pad_all(tile, 12, 0);
    lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
    // Black for the screen in front, dotted and unframed for what is not
    // there yet, white for the rest.
    const bool soon = kind == Tile::Soon;
    lv_obj_set_style_bg_color(tile, active ? kBlack : (soon ? kDotted : kWhite), 0);
    lv_obj_set_style_border_color(tile, kBlack, 0);
    lv_obj_set_style_border_width(tile, soon ? 0 : 3, 0);
    const lv_color_t ink = active ? kWhite : kBlack;

    // Icon in the top-right corner, tinted like the text (A8 mask).
    lv_obj_t *glyph = lv_image_create(tile);
    lv_image_set_src(glyph, icon);
    lv_obj_set_style_image_recolor(glyph, ink, 0);
    lv_obj_set_style_image_recolor_opa(glyph, LV_OPA_COVER, 0);
    lv_obj_align(glyph, LV_ALIGN_TOP_RIGHT, 0, 0);

    // Name at the bottom left; "BIENTÔT" above it for coming features.
    lv_obj_t *text = column(tile, 2);
    lv_obj_set_width(text, LV_SIZE_CONTENT);
    lv_obj_align(text, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    if (soon) {
        kicker(text, "BIENTÔT");
    }
    // A long name ("Configuration") takes the smaller face rather than being cut.
    lv_point_t size = {};
    lv_text_get_size(&size, name, &inter_bold_28, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    const int32_t room = (lv_port::kWidth - 2 * kPad - 12) / 2 - 2 * 12 - 2 * 8;  // tile, padding, thickest border
    label(text, size.x > room ? &inter_bold_22 : &inter_bold_28, ink, name);

    lv_obj_add_flag(tile, LV_OBJ_FLAG_CLICKABLE);
    if (soon) {
        lv_obj_add_event_cb(tile, [](lv_event_t *) { sound::play(sound::Cue::Denied); }, LV_EVENT_CLICKED, nullptr);
    } else {
        lv_obj_add_event_cb(tile, [](lv_event_t *event) {
            pick_tile(static_cast<Tile>(reinterpret_cast<intptr_t>(lv_event_get_user_data(event))));
        }, LV_EVENT_CLICKED, reinterpret_cast<void *>(static_cast<intptr_t>(kind)));
        s_menu_tiles.push_back({tile, kind});
    }
    return tile;
}

// Highlights the tile chosen with the side buttons: a thick frame around it.
void focus_tile(size_t index)
{
    if (s_menu_tiles.empty()) {
        return;
    }
    s_menu_focus = index % s_menu_tiles.size();
    for (size_t i = 0; i < s_menu_tiles.size(); ++i) {
        lv_obj_t *tile = s_menu_tiles[i].first;
        const bool focused = i == s_menu_focus;
        // Drawn inside the tile (a thick border), so nothing gets cut off.
        lv_obj_set_style_border_width(tile, focused ? 8 : 3, 0);
        lv_obj_set_style_border_color(tile, kBlack, 0);
    }
}

void build_menu()
{
    if (s_menu != nullptr) {
        lv_obj_delete(s_menu);
    }
    s_menu = box(lv_layer_top());
    // Under the header: the status bar (day, Wi-Fi, battery, clock) stays.
    lv_obj_set_size(s_menu, lv_port::kWidth, lv_port::kHeight - kHeaderHeight);
    lv_obj_set_pos(s_menu, 0, kHeaderHeight);
    lv_obj_set_style_bg_color(s_menu, kWhite, 0);
    lv_obj_set_style_bg_opa(s_menu, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_menu, LV_OBJ_FLAG_CLICKABLE);  // swallow taps between tiles
    lv_obj_set_flex_flow(s_menu, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_hor(s_menu, kPad, 0);
    lv_obj_set_style_pad_top(s_menu, 18, 0);
    lv_obj_set_style_pad_row(s_menu, 14, 0);

    lv_obj_t *top = row(s_menu, 12);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    s_menu_status = label(top, &inter_20, kBlack, "");
    lv_obj_set_flex_grow(s_menu_status, 1);
    lv_label_set_long_mode(s_menu_status, LV_LABEL_LONG_WRAP);
    lv_obj_t *sync = box(top);
    lv_obj_add_flag(sync, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(sync, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_border_width(sync, 2, 0);
    lv_obj_set_style_border_color(sync, kBlack, 0);
    lv_obj_set_style_radius(sync, 8, 0);
    lv_obj_set_style_pad_hor(sync, 12, 0);
    lv_obj_set_style_pad_ver(sync, 8, 0);
    lv_obj_t *sync_label = kicker(sync, "SYNCHRONISER");
    (void)sync_label;
    lv_obj_add_event_cb(sync, [](lv_event_t *) {
        sound::play(sound::Cue::Confirm);
        net::request_sync();
        lv_port::note_interaction();
    }, LV_EVENT_CLICKED, nullptr);

    lv_obj_t *grid = box(s_menu);
    lv_obj_set_size(grid, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(grid, 12, 0);
    lv_obj_set_style_pad_row(grid, 12, 0);
    s_menu_tiles.clear();
    menu_tile(grid, "Tâches", &icon_tasks, Tile::Tasks, s_current == Screen::Tasks);
    menu_tile(grid, "Agenda", &icon_agenda, Tile::Agenda, s_current == Screen::Agenda);
    menu_tile(grid, "Carte", &icon_card, Tile::Card, s_current == Screen::Card);
    menu_tile(grid, "Inbox", &icon_inbox, Tile::Inbox, s_current == Screen::Inbox);
    menu_tile(grid, "Réunion", &icon_meeting, Tile::Meeting, s_current == Screen::Meeting);
    menu_tile(grid, "Configuration", &icon_settings, Tile::Settings, s_current == Screen::Settings);
    // Start the button selection on the current screen.
    const Tile current_tile = s_current == Screen::Agenda      ? Tile::Agenda
                              : s_current == Screen::Card      ? Tile::Card
                              : s_current == Screen::Sounds    ? Tile::Sounds
                              : s_current == Screen::Meeting   ? Tile::Meeting
                              : s_current == Screen::Inbox     ? Tile::Inbox
                              : s_current == Screen::Settings      ? Tile::Settings
                                                               : Tile::Tasks;
    for (size_t i = 0; i < s_menu_tiles.size(); ++i) {
        if (s_menu_tiles[i].second == current_tile) {
            focus_tile(i);
        }
    }

    lv_obj_add_flag(s_menu, LV_OBJ_FLAG_HIDDEN);
}

void refresh_menu_texts()
{
    if (s_menu == nullptr || lv_obj_has_flag(s_menu, LV_OBJ_FLAG_HIDDEN)) {
        return;
    }
    const std::string status = sync_text(net::status());
    // Only touch the label when it changed: any change costs a refresh.
    if (status != lv_label_get_text(s_menu_status)) {
        lv_label_set_text(s_menu_status, status.c_str());
    }
}

// Swipe down from the top of the screen opens the menu; swipe up closes it.
void handle_gestures()
{
    int32_t start_x = 0, start_y = 0, end_x = 0, end_y = 0;
    while (lv_port::take_swipe(start_x, start_y, end_x, end_y)) {
        const int32_t dx = end_x - start_x;
        const int32_t dy = end_y - start_y;
        STICKY_LOGI(kTag, "gesture dx=%d dy=%d start_y=%d menu=%d sounds=%d card=%d", static_cast<int>(dx),
                    static_cast<int>(dy), static_cast<int>(start_y), menu_open() ? 1 : 0, sounds_open() ? 1 : 0,
                    s_card != nullptr && !lv_obj_has_flag(s_card, LV_OBJ_FLAG_HIDDEN) ? 1 : 0);
        // A clear vertical move, at least 120 px and twice as tall as wide.
        if (std::abs(dy) < 120 || std::abs(dx) * 2 > std::abs(dy)) {
            continue;  // a tap or a sideways move
        }
        (void)start_y;
        // Same on every screen, anywhere, either way: a vertical swipe toggles the menu.
        show_menu(!menu_open());
    }
}

bool menu_open()
{
    return s_menu != nullptr && !lv_obj_has_flag(s_menu, LV_OBJ_FLAG_HIDDEN);
}

bool s_card_under_menu = false;  // the card, hidden while the menu is open

void show_menu(bool visible)
{
    if (visible && s_overlay != nullptr && s_built_overlay.rfind("pair:", 0) == 0) {
        return;  // the pairing code stays in front; elsewhere the menu leads to the Wi-Fi screen
    }
    sticky_touch_set_menu_open(visible);
    if (visible && s_card != nullptr && !lv_obj_has_flag(s_card, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_add_flag(s_card, LV_OBJ_FLAG_HIDDEN);  // the status bar shows above the menu
        s_card_under_menu = true;
    } else if (!visible && s_card_under_menu) {
        s_card_under_menu = false;
        if (s_current == Screen::Card && s_card != nullptr) {
            lv_obj_remove_flag(s_card, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (visible) {
        build_menu();  // rebuilt each time: the active tile follows the screen
        lv_obj_move_foreground(s_menu);
        lv_obj_remove_flag(s_menu, LV_OBJ_FLAG_HIDDEN);
        refresh_menu_texts();
        // The menu is read like the interface, even when opened over the
        // badge, which is shown the other way up.
        lv_port::set_badge_orientation(false);
    } else if (s_menu != nullptr) {
        lv_obj_add_flag(s_menu, LV_OBJ_FLAG_HIDDEN);
        const bool card_in_front = s_current == Screen::Card && s_card != nullptr &&
                                   !lv_obj_has_flag(s_card, LV_OBJ_FLAG_HIDDEN);
        lv_port::set_badge_orientation(card_in_front);
    }
    lv_port::note_interaction();
}

// ---- sound test screen ---------------------------------------------------

bool sounds_open()
{
    return s_sounds != nullptr;
}

void sound_grid(lv_obj_t *parent, const char *title, size_t count, const char *(*name_of)(size_t),
                lv_event_cb_t on_click)
{
    section_title(parent, title);
    lv_obj_t *grid = box(parent);
    lv_obj_set_size(grid, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(grid, 8, 0);
    lv_obj_set_style_pad_row(grid, 8, 0);
    for (size_t i = 0; i < count; ++i) {
        lv_obj_t *button = box(grid);
        lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(button, (lv_port::kWidth - 2 * kPad - 8) / 2, 76);
        lv_obj_set_style_border_width(button, 2, 0);
        lv_obj_set_style_border_color(button, kBlack, 0);
        lv_obj_set_style_radius(button, 10, 0);
        lv_obj_set_style_pad_hor(button, 6, 0);
        lv_obj_t *text = label(button, &inter_20, kBlack, name_of(i));
        lv_obj_set_width(text, LV_PCT(100));
        lv_obj_set_style_text_align(text, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(text, LV_LABEL_LONG_WRAP);
        lv_obj_center(text);
        lv_obj_add_event_cb(button, on_click, LV_EVENT_CLICKED, reinterpret_cast<void *>(i));
    }
}

void show_sounds(bool visible)
{
    if (s_sounds != nullptr) {
        lv_obj_delete(s_sounds);
        s_sounds = nullptr;
    }
    // Interface cues would cover the sound being tested.
    sound::set_cues_enabled(!visible);
    lv_port::note_interaction();
    if (!visible) {
        return;
    }
    s_sounds = box(lv_layer_top());
    // Under the header (day, Wi-Fi, battery, clock) and the pull handle.
    lv_obj_set_size(s_sounds, lv_port::kWidth, lv_port::kHeight - kHeaderHeight - kHandleHeight);
    lv_obj_set_pos(s_sounds, 0, kHeaderHeight + kHandleHeight);
    lv_obj_set_style_bg_color(s_sounds, kWhite, 0);
    lv_obj_set_style_bg_opa(s_sounds, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_sounds, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(s_sounds, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_hor(s_sounds, kPad, 0);
    lv_obj_set_style_pad_top(s_sounds, 6, 0);
    lv_obj_set_style_pad_row(s_sounds, 8, 0);

    label(s_sounds, &inter_bold_32, kBlack, "Essais de sons");
    wrapped(s_sounds, &inter_20, kBlack, "Touchez pour écouter.");
    sound_grid(s_sounds, "SONS", sound::tone_count(), sound::tone_name, [](lv_event_t *event) {
        sound::play_tone(reinterpret_cast<size_t>(lv_event_get_user_data(event)));
    });
}

// ---- recordings: Meeting and Dictation screens -------------------------

std::string clock_of(uint32_t seconds)
{
    char text[16];
    if (seconds >= 3600) {
        std::snprintf(text, sizeof(text), "%u:%02u:%02u", static_cast<unsigned>(seconds / 3600),
                      static_cast<unsigned>(seconds / 60 % 60), static_cast<unsigned>(seconds % 60));
    } else {
        std::snprintf(text, sizeof(text), "%u:%02u", static_cast<unsigned>(seconds / 60),
                      static_cast<unsigned>(seconds % 60));
    }
    return text;
}

std::string length_of(uint32_t seconds)
{
    if (seconds < 60) {
        return std::to_string(seconds) + " s";
    }
    const uint32_t minutes = (seconds + 30) / 60;
    if (minutes < 60) {
        return std::to_string(minutes) + " min";
    }
    return std::to_string(minutes / 60) + " h " + two(static_cast<int>(minutes % 60));
}

const char *status_label(recorder::Status status)
{
    switch (status) {
    case recorder::Status::Sent:
        return "Envoyée";
    case recorder::Status::Transcribed:
        return "Traité";
    case recorder::Status::Failed:
        return "Envoi impossible";
    case recorder::Status::Local:
    default:
        return "À envoyer";
    }
}

std::string when_of(time_t started)
{
    if (started < 1700000000) {
        return "Date inconnue";
    }
    struct tm t = {};
    localtime_r(&started, &t);
    const long day = day_number(t.tm_year, t.tm_mon, t.tm_mday);
    const std::string time_text = hhmm(t.tm_hour * 60 + t.tm_min);
    return day == today_number() ? "Aujourd’hui · " + time_text : day_title(day) + " · " + time_text;
}

lv_obj_t *app_layer(const char *title, bool show_storage = true)
{
    if (s_app != nullptr) {
        lv_obj_delete(s_app);
    }
    s_rec_elapsed = nullptr;
    s_rec_bar = nullptr;
    s_app = box(lv_layer_top());
    // Under the header (day, Wi-Fi, battery, clock) and the pull handle.
    lv_obj_set_size(s_app, lv_port::kWidth, lv_port::kHeight - kHeaderHeight - kHandleHeight);
    lv_obj_set_pos(s_app, 0, kHeaderHeight + kHandleHeight);
    lv_obj_set_style_bg_color(s_app, kWhite, 0);
    lv_obj_set_style_bg_opa(s_app, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_app, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(s_app, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_hor(s_app, kPad, 0);
    lv_obj_set_style_pad_top(s_app, 6, 0);
    lv_obj_set_style_pad_row(s_app, 12, 0);

    lv_obj_t *top = row(s_app, 10);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    label(top, &inter_bold_32, kBlack, title);
    if (show_storage) {
        const uint32_t free_s = recorder::free_seconds();
        label(top, &inter_20, kBlack,
              std::string(recorder::using_sd() ? "Carte SD · " : "Mémoire · ") + length_of(free_s) + " libres");
    }
    return s_app;
}

// ---- Inbox: notes of kind "inbox" ---------------------------------------

std::string s_open_note;  // key of the note shown in detail, "" for the list
uint32_t s_built_inbox_revision = UINT32_MAX;

std::string note_date(const std::string &updated)
{
    struct tm when = {};
    bool has_time = false;
    if (!model::parse_iso(updated, when, has_time)) {
        return "";
    }
    const long day = day_number(when.tm_year, when.tm_mon, when.tm_mday);
    std::string text = day_title(day);
    if (has_time) {
        text += " · " + hhmm(when.tm_hour * 60 + when.tm_min);
    }
    return text;
}

void build_inbox();
void recording_rows(lv_obj_t *parent, recorder::Kind kind, size_t limit, const char *empty, bool waiting_only = false);

// A dictation still waits for its note while it is on the device, or was sent
// in the last 24 hours (the bridge transcribes it within minutes). Older ones
// will not become notes any more (sent to another bridge, refused, silent):
// they leave the Inbox.
bool still_waiting(const recorder::Recording &item)
{
    if (item.status == recorder::Status::Transcribed) {
        return false;
    }
    if (item.status == recorder::Status::Local) {
        return true;
    }
    const time_t now = time(nullptr);
    return now > 1700000000 && item.started_at > 1700000000 && now - item.started_at < 24 * 3600;
}

void open_note(const char *key)
{
    s_open_note = key != nullptr ? key : "";
    build_inbox();
    lv_port::note_interaction();
}

size_t s_built_inbox_signature = 0;

// What the Inbox shows, summed up: it changes only when a note does.
size_t inbox_signature(const std::vector<Note> &notes, bool synced)
{
    size_t value = synced ? 1 : 0;
    const std::hash<std::string> hash;
    for (const Note &note : notes) {
        for (const std::string *text : {&note.key, &note.title, &note.text, &note.updated}) {
            value = value * 1000003U ^ hash(*text);
        }
    }
    return value;
}

void build_inbox()
{
    s_built_inbox_revision = model::revision();
    model::lock();
    std::vector<Note> notes = model::snapshot().notes;
    const bool synced = model::snapshot().version >= 0;
    model::unlock();
    s_built_inbox_signature = inbox_signature(notes, synced);
    std::sort(notes.begin(), notes.end(), [](const Note &a, const Note &b) { return a.updated > b.updated; });

    const Note *open = nullptr;
    for (const Note &note : notes) {
        if (note.key == s_open_note) {
            open = &note;
        }
    }

    if (open == nullptr) {
        s_open_note.clear();
        lv_obj_t *layer = app_layer("Inbox", false);
        lv_obj_add_flag(layer, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scrollbar_mode(layer, LV_SCROLLBAR_MODE_OFF);
        lv_obj_set_style_pad_bottom(layer, 16, 0);
        // What was dictated lands here: first as a recording on its way to
        // the server, then as a note if processed by the provider.
        const std::vector<recorder::Recording> dictations = recorder::list(recorder::Kind::Dictation);
        const bool waiting = std::any_of(dictations.begin(), dictations.end(), still_waiting);
        if (waiting) {
            section_title(layer, "DICTÉES EN ATTENTE");
            recording_rows(layer, recorder::Kind::Dictation, 5, "", true);
            section_title(layer, "NOTES");
        }
        if (notes.empty()) {
            wrapped(layer, &inter_24, kBlack, synced ? "Aucune note dans l’inbox." : "Pas encore de données.");
        }
        if (!waiting) {
            lv_obj_t *hint = card(layer, 0, false);
            lv_obj_set_style_bg_color(hint, kDotted, 0);
            wrapped(hint, &inter_20, kBlack, "Pour dicter une note : maintenez le bouton du haut et parlez.");
        }
        for (const Note &note : notes) {
            lv_obj_t *frame = card(layer, 2, false);
            lv_obj_add_flag(frame, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_t *title = wrapped(frame, &inter_semibold_26, kBlack, note.title.empty() ? "Sans titre" : note.title);
            (void)title;
            const std::string date = note_date(note.updated);
            if (!date.empty()) {
                label(frame, &inter_20, kBlack, date);
            }
            char *key = static_cast<char *>(lv_malloc(note.key.size() + 1));
            std::memcpy(key, note.key.c_str(), note.key.size() + 1);
            lv_obj_add_event_cb(frame, [](lv_event_t *event) {
                open_note(static_cast<const char *>(lv_event_get_user_data(event)));
            }, LV_EVENT_CLICKED, key);
            lv_obj_add_event_cb(frame, [](lv_event_t *event) { lv_free(lv_event_get_user_data(event)); },
                                LV_EVENT_DELETE, key);
        }
        return;
    }

    // Detail: back button, title, date, text. Side buttons scroll long notes.
    lv_obj_t *layer = app_layer("", false);
    lv_obj_add_flag(layer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(layer, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_bottom(layer, 24, 0);
    lv_obj_t *top = lv_obj_get_child(layer, 0);
    lv_obj_t *back = box(top);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(back, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_border_width(back, 2, 0);
    lv_obj_set_style_border_color(back, kBlack, 0);
    lv_obj_set_style_radius(back, 8, 0);
    lv_obj_set_style_pad_hor(back, 12, 0);
    lv_obj_set_style_pad_ver(back, 6, 0);
    label(back, &inter_bold_22, kBlack, "‹ Inbox");
    lv_obj_add_event_cb(back, [](lv_event_t *) { open_note(nullptr); }, LV_EVENT_CLICKED, nullptr);
    lv_obj_move_to_index(back, 0);  // on the left, before the (empty) title

    wrapped(layer, &inter_bold_28, kBlack, open->title.empty() ? "Sans titre" : open->title);
    const std::string date = note_date(open->updated);
    if (!date.empty()) {
        label(layer, &inter_20, kBlack, date);
    }
    lv_obj_t *rule = box(layer);
    lv_obj_set_size(rule, LV_PCT(100), 3);
    lv_obj_set_style_bg_color(rule, kBlack, 0);
    lv_obj_set_style_bg_opa(rule, LV_OPA_COVER, 0);
    wrapped(layer, &inter_24, kBlack, open->text.empty() ? "Cette note est vide." : open->text);
}

void recording_rows(lv_obj_t *parent, recorder::Kind kind, size_t limit, const char *empty, bool waiting_only)
{
    std::vector<recorder::Recording> items = recorder::list(kind);
    if (waiting_only) {  // those that may still become a note
        items.erase(std::remove_if(items.begin(), items.end(),
                                   [](const recorder::Recording &item) { return !still_waiting(item); }),
                    items.end());
    }
    if (items.empty()) {
        wrapped(parent, &inter_24, kBlack, empty);
        return;
    }
    for (size_t i = 0; i < items.size() && i < limit; ++i) {
        const recorder::Recording &item = items[i];
        lv_obj_t *frame = card(parent, 2, false);
        lv_obj_t *line = row(frame, 8);
        lv_obj_set_flex_align(line, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        label(line, &inter_semibold_26, kBlack, when_of(item.started_at));
        label(line, &inter_bold_22, kBlack, length_of(item.duration_ms / 1000));
        lv_obj_t *status = label(frame, &inter_20, kBlack, status_label(item.status));
        if (item.status == recorder::Status::Local) {
            // "To send" stands out: it is the state that needs attention.
            lv_obj_set_style_bg_color(status, kDotted, 0);
            lv_obj_set_style_bg_opa(status, LV_OPA_COVER, 0);
            lv_obj_set_style_pad_hor(status, 6, 0);
        }
    }
}

void start_meeting(uint32_t minutes)
{
    const esp_err_t result = recorder::start(recorder::Kind::Meeting, minutes * 60);
    STICKY_LOGI(kTag, "meeting=start minutes=%u result=%s", static_cast<unsigned>(minutes), esp_err_to_name(result));
    if (result != ESP_OK) {
        sound::play(sound::Cue::Denied);
    } else {
        sound::play(sound::Cue::RecordStart);
    }
    s_built_rec_revision = UINT32_MAX;  // rebuild with the recording panel
}

void build_meeting()
{
    lv_obj_t *layer = app_layer("Réunions");
    const recorder::State state = recorder::state();

    if (state.recording && state.kind == recorder::Kind::Meeting) {
        lv_obj_t *panel = card(layer, 0, true);
        lv_obj_set_style_pad_all(panel, 16, 0);
        kicker(panel, "ENREGISTREMENT EN COURS", kWhite);
        s_rec_elapsed = label(panel, &inter_bold_56, kWhite, clock_of(state.elapsed_ms / 1000));
        label(panel, &inter_20, kWhite, "Arrêt automatique après " + length_of(state.planned_s));
        lv_obj_t *track = box(panel);
        lv_obj_set_size(track, LV_PCT(100), 16);
        lv_obj_set_style_border_width(track, 2, 0);
        lv_obj_set_style_border_color(track, kWhite, 0);
        lv_obj_set_style_radius(track, 8, 0);
        lv_obj_set_style_clip_corner(track, true, 0);
        s_rec_bar = box(track);
        lv_obj_set_height(s_rec_bar, LV_PCT(100));
        lv_obj_set_style_bg_color(s_rec_bar, kWhite, 0);
        lv_obj_set_style_bg_opa(s_rec_bar, LV_OPA_COVER, 0);
        const uint32_t planned_ms = std::max<uint32_t>(1, state.planned_s * 1000);
        lv_obj_set_width(s_rec_bar, LV_PCT(std::min<uint32_t>(100, state.elapsed_ms * 100 / planned_ms)));

        lv_obj_t *stop = box(layer);
        lv_obj_add_flag(stop, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(stop, LV_PCT(100), 72);
        lv_obj_set_style_border_width(stop, 3, 0);
        lv_obj_set_style_border_color(stop, kBlack, 0);
        lv_obj_set_style_radius(stop, 14, 0);
        lv_obj_center(label(stop, &inter_bold_28, kBlack, "Arrêter"));
        lv_obj_add_event_cb(stop, [](lv_event_t *) {
            recorder::stop();
            sound::play(sound::Cue::RecordStop);
        }, LV_EVENT_CLICKED, nullptr);
    } else {
        section_title(layer, "NOUVELLE RÉUNION · DURÉE");
        lv_obj_t *grid = box(layer);
        lv_obj_set_size(grid, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_column(grid, 8, 0);
        lv_obj_set_style_pad_row(grid, 8, 0);
        static const std::pair<const char *, uint32_t> kDurations[] = {
            {"15 min", 15}, {"30 min", 30}, {"45 min", 45}, {"1 h", 60}, {"1 h 30", 90}, {"2 h", 120}};
        for (const auto &[text, minutes] : kDurations) {
            lv_obj_t *button = box(grid);
            lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_size(button, (lv_port::kWidth - 2 * kPad - 16) / 3, 64);
            lv_obj_set_style_border_width(button, 3, 0);
            lv_obj_set_style_border_color(button, kBlack, 0);
            lv_obj_set_style_radius(button, 12, 0);
            lv_obj_center(label(button, &inter_bold_28, kBlack, text));
            lv_obj_add_event_cb(button, [](lv_event_t *event) {
                start_meeting(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event))));
            }, LV_EVENT_CLICKED, reinterpret_cast<void *>(static_cast<uintptr_t>(minutes)));
        }
    }

    section_title(layer, "ENREGISTRÉES");
    recording_rows(layer, recorder::Kind::Meeting, 3, "Aucune réunion enregistrée.");
}

void close_app()
{
    if (s_app != nullptr) {
        lv_obj_delete(s_app);
        s_app = nullptr;
        s_rec_elapsed = nullptr;
        s_rec_bar = nullptr;
    }
}

// Full-screen "listening" panel while the AI button is held.
void show_listening(bool visible)
{
    if (s_listening != nullptr) {
        lv_obj_delete(s_listening);
        s_listening = nullptr;
        s_listen_elapsed = nullptr;
    }
    lv_port::note_interaction();
    if (!visible) {
        return;
    }
    s_listening = box(lv_layer_top());
    lv_obj_add_flag(s_listening, LV_OBJ_FLAG_CLICKABLE);  // swallow taps: nothing under it may be ticked
    lv_obj_move_foreground(s_listening);
    lv_obj_set_size(s_listening, lv_port::kWidth, lv_port::kHeight);
    lv_obj_set_style_bg_color(s_listening, kBlack, 0);
    lv_obj_set_style_bg_opa(s_listening, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(s_listening, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_listening, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(s_listening, 24, 0);
    lv_obj_t *mic = lv_image_create(s_listening);
    lv_image_set_src(mic, &icon_voice);
    lv_image_set_scale(mic, 768);  // x3
    lv_obj_set_style_image_recolor(mic, kWhite, 0);
    lv_obj_set_style_image_recolor_opa(mic, LV_OPA_COVER, 0);
    lv_obj_set_size(mic, 132, 132);
    label(s_listening, &inter_bold_32, kWhite, "Je vous écoute");
    s_listen_elapsed = label(s_listening, &inter_bold_56, kWhite, "0:00");
    label(s_listening, &inter_20, kWhite, "Relâchez le bouton pour terminer");
}

void on_hold(bool start)
{
    if (start) {
        const recorder::State state = recorder::state();
        if (state.recording) {
            sound::play(sound::Cue::Denied);  // a meeting is being recorded
            return;
        }
        if (recorder::start(recorder::Kind::Dictation) == ESP_OK) {
            show_listening(true);
        } else {
            sound::play(sound::Cue::Denied);
        }
        return;
    }
    if (s_listening == nullptr) {
        return;
    }
    recorder::stop();
    // Back to the screen the user was on; the dictation shows up in the
    // Inbox and is sent in the background.
    show_listening(false);
}

// Keeps the recording screens in step with the recorder.
void refresh_recordings()
{
    const recorder::State state = recorder::state();
    // Safety net: the listening panel closes when the top button is no longer
    // held, even if its release event was lost, and when the dictation
    // stopped by itself. It must never stay on screen with nothing recorded.
    static int64_t s_released_since_us = 0;
    if (s_listening != nullptr) {
        const bool held = gpio_get_level(static_cast<gpio_num_t>(PIN_TOP_BUTTON)) == 0;
        const int64_t now = esp_timer_get_time();
        s_released_since_us = held ? 0 : (s_released_since_us == 0 ? now : s_released_since_us);
        const bool released = s_released_since_us != 0 && now - s_released_since_us > 400000;
        const bool dictating = state.recording && state.kind == recorder::Kind::Dictation;
        if (released || !dictating) {
            STICKY_LOGW(kTag, "listening=closed reason=%s", released ? "button_released" : "recording_stopped");
            on_hold(false);
            return;
        }
    } else {
        s_released_since_us = 0;
    }
    if (s_listening != nullptr && s_listen_elapsed != nullptr) {
        const uint32_t seconds = state.elapsed_ms / 1000;
        if (seconds != s_built_rec_seconds) {
            s_built_rec_seconds = seconds;
            lv_label_set_text(s_listen_elapsed, clock_of(seconds).c_str());
        }
    }
    if (s_app == nullptr) {
        return;
    }
    const bool running = state.recording && state.kind == recorder::Kind::Meeting;
    if (recorder::revision() != s_built_rec_revision || running != s_built_rec_running) {
        s_built_rec_revision = recorder::revision();
        s_built_rec_running = running;
        if (s_current == Screen::Meeting) {
            build_meeting();
        } else if (s_current == Screen::Inbox && s_open_note.empty()) {
            build_inbox();  // a dictation was added, sent or refused
        }
        lv_port::note_interaction();
        return;
    }
    // The meeting timer moves every 10 s: each change costs a refresh.
    if (running && s_rec_elapsed != nullptr) {
        const uint32_t seconds = state.elapsed_ms / 1000 / 10 * 10;
        if (seconds != s_built_rec_seconds) {
            s_built_rec_seconds = seconds;
            lv_label_set_text(s_rec_elapsed, clock_of(seconds).c_str());
            const uint32_t planned_ms = std::max<uint32_t>(1, state.planned_s * 1000);
            lv_obj_set_width(s_rec_bar, LV_PCT(std::min<uint32_t>(100, state.elapsed_ms * 100 / planned_ms)));
        }
    }
}

// ---- Configuration: Wi-Fi networks, set up from a phone ----------------------

uint32_t s_built_wifi_revision = UINT32_MAX;
uint32_t s_built_pictures_revision = UINT32_MAX;

// What the glass keeps while the device sleeps: the screen it was on (with
// the black band), the business card, or one of the pictures sent to the
// bridge. Kept in NVS.
constexpr char kSleepModeKey[] = "sleep_mode";  // "screen" (default) | "card" | "picture"
constexpr char kSleepPictureKey[] = "sleep_pic";

std::string sleep_mode()
{
    const std::string mode = storage::get_setting(kSleepModeKey);
    return mode == "card" || mode == "picture" ? mode : "screen";
}

void build_settings();

// One line of a single-choice list: black when chosen.
void choice_row(lv_obj_t *parent, const std::string &text, bool chosen, const char *mode, const std::string &picture)
{
    lv_obj_t *frame = card(parent, 2, chosen);
    lv_obj_add_flag(frame, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *name = label(frame, &inter_semibold_26, chosen ? kWhite : kBlack, text);
    lv_obj_set_width(name, LV_PCT(100));
    lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
    // "mode" or "mode:picture id", freed with the row.
    const std::string value = std::string(mode) + (picture.empty() ? "" : ":" + picture);
    char *data = static_cast<char *>(lv_malloc(value.size() + 1));
    std::memcpy(data, value.c_str(), value.size() + 1);
    lv_obj_add_event_cb(frame, [](lv_event_t *event) {
        const std::string picked = static_cast<const char *>(lv_event_get_user_data(event));
        const size_t colon = picked.find(':');
        storage::set_setting(kSleepModeKey, picked.substr(0, colon));
        if (colon != std::string::npos) {
            storage::set_setting(kSleepPictureKey, picked.substr(colon + 1));
        }
        sound::play(sound::Cue::Confirm);
        const int32_t scroll = s_app != nullptr ? lv_obj_get_scroll_y(s_app) : 0;
        build_settings();
        lv_obj_update_layout(s_app);
        lv_obj_scroll_to_y(s_app, scroll, LV_ANIM_OFF);  // stay on the list just touched
        lv_port::note_interaction();
    }, LV_EVENT_CLICKED, data);
    lv_obj_add_event_cb(frame, [](lv_event_t *event) { lv_free(lv_event_get_user_data(event)); }, LV_EVENT_DELETE, data);
}

void sleep_choices(lv_obj_t *layer)
{
    section_title(layer, "ÉCRAN DE VEILLE");
    const std::string mode = sleep_mode();
    const std::string chosen_picture = storage::get_setting(kSleepPictureKey);
    const std::vector<pictures::Picture> images = pictures::list();
    const bool picture_there = std::any_of(images.begin(), images.end(), [&](const pictures::Picture &picture) {
        return picture.id == chosen_picture;
    });
    // A chosen picture that left the bridge falls back to the screen.
    const bool on_picture = mode == "picture" && picture_there;
    choice_row(layer, "L’écran en cours", mode == "screen" || (mode == "picture" && !picture_there), "screen", "");
    choice_row(layer, "La carte de visite", mode == "card", "card", "");
    for (const pictures::Picture &picture : images) {
        choice_row(layer, "Image · " + picture.name, on_picture && picture.id == chosen_picture, "picture", picture.id);
    }
    wrapped(layer, &inter_20, kBlack,
            std::string(images.empty() ? "Pour afficher une image, envoyez-la" : "Les images s’ajoutent") +
                " sur la page du pont : " + app_config::bridge_url().c_str() + "/settings");
}

lv_obj_t *wide_button(lv_obj_t *parent, const char *text, lv_event_cb_t on_click)
{
    lv_obj_t *button = box(parent);
    lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(button, LV_PCT(100), 64);
    lv_obj_set_style_border_width(button, 3, 0);
    lv_obj_set_style_border_color(button, kBlack, 0);
    lv_obj_set_style_radius(button, 14, 0);
    lv_obj_center(label(button, &inter_bold_28, kBlack, text));
    lv_obj_add_event_cb(button, on_click, LV_EVENT_CLICKED, nullptr);
    return button;
}

void build_settings()
{
    s_built_wifi_revision = wifi::revision();
    s_built_pictures_revision = pictures::revision();
    const wifi::State state = wifi::state();
    lv_obj_t *layer = app_layer("Configuration", false);

    if (state.setup) {
        // The phone joins the Sticky's own network through this code; the
        // setup page then opens by itself.
        wrapped(layer, &inter_24, kBlack, "1. Avec l’appareil photo du téléphone, scannez ce code pour rejoindre le réseau du Sticky.");
        lv_obj_t *holder = box(layer);
        lv_obj_set_size(holder, LV_PCT(100), 250);
        lv_obj_t *qr = lv_qrcode_create(holder);
        lv_qrcode_set_size(qr, 240);
        lv_qrcode_set_dark_color(qr, kBlack);
        lv_qrcode_set_light_color(qr, kWhite);
        const std::string code = "WIFI:T:WPA;S:" + state.ap_ssid + ";P:" + state.ap_password + ";;";
        lv_qrcode_update(qr, code.c_str(), code.size());
        lv_obj_center(qr);
        wrapped(layer, &inter_20, kBlack, "Réseau " + state.ap_ssid + " · mot de passe " + state.ap_password);
        wrapped(layer, &inter_24, kBlack, "2. La page de réglage s’ouvre seule. Sinon, ouvrez http://192.168.4.1");
        wide_button(layer, "Terminer", [](lv_event_t *) {
            sound::play(sound::Cue::Confirm);
            wifi::stop_setup();
            lv_port::note_interaction();
        });
        return;
    }

    lv_obj_add_flag(layer, LV_OBJ_FLAG_SCROLLABLE);  // eight networks do not fit
    lv_obj_set_scrollbar_mode(layer, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_bottom(layer, 16, 0);
    section_title(layer, "WI-FI");
    // Connected: the list says so on the network's own line. Otherwise, one
    // line tells what is going on.
    if (state.connected.empty()) {
        wrapped(layer, &inter_24, kBlack,
                !state.trying.empty()  ? "Connexion à " + state.trying + "…"
                : state.saved.empty() ? std::string("Aucun réseau enregistré.")
                                      : std::string("Recherche d’un réseau connu…"));
    }
    if (!state.failed.empty()) {
        lv_obj_t *frame = card(layer, 3, false);
        wrapped(frame, &inter_24, kBlack,
                "Connexion à " + state.failed + " impossible. Vérifiez le mot de passe en ajoutant de nouveau ce réseau.");
    }
    if (!state.saved.empty()) {
        for (const std::string &ssid : state.saved) {
            lv_obj_t *frame = card(layer, 2, false);
            lv_obj_t *line = row(frame, 8);
            lv_obj_set_flex_align(line, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_t *name = label(line, &inter_semibold_26, kBlack, ssid);
            lv_obj_set_flex_grow(name, 1);
            lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
            if (ssid == state.connected) {
                label(line, &inter_20, kBlack, "connecté");
            }
        }
    }
    wide_button(layer, "Ajouter un réseau", [](lv_event_t *) {
        sound::play(sound::Cue::Confirm);
        wifi::start_setup();
        lv_port::note_interaction();
    });
    sleep_choices(layer);
}

void open_screen(Screen screen)
{
    STICKY_LOGI(kTag, "screen=open which=%d", static_cast<int>(screen));
    if (screen != Screen::Card && s_card != nullptr && !lv_obj_has_flag(s_card, LV_OBJ_FLAG_HIDDEN)) {
        show_card(false);
    }
    if (screen != Screen::Sounds && sounds_open()) {
        show_sounds(false);
    }
    if (screen != Screen::Meeting && screen != Screen::Inbox && screen != Screen::Settings) {
        close_app();
    }
    if (screen != Screen::Settings) {
        wifi::stop_setup();  // the access point lives with its screen
    }
    s_current = screen;
    switch (screen) {
    case Screen::Tasks:
        select_view(View::Tasks);
        refresh_body();  // now, or the old list shows for one frame
        break;
    case Screen::Agenda:
        select_view(View::Agenda);
        refresh_body();
        break;
    case Screen::Card:
        show_card(true);
        break;
    case Screen::Sounds:
        show_sounds(true);
        break;
    case Screen::Meeting:
        build_meeting();
        s_built_rec_revision = recorder::revision();
        s_built_rec_running = recorder::state().recording;
        lv_port::note_interaction();
        break;
    case Screen::Inbox:
        s_open_note.clear();
        build_inbox();
        s_built_rec_revision = recorder::revision();
        lv_port::note_interaction();
        break;
    case Screen::Settings:
        build_settings();
        lv_port::note_interaction();
        break;
    }
}

void build_frame()
{
    s_screen = lv_obj_create(nullptr);
    lv_obj_remove_style_all(s_screen);
    lv_obj_set_style_bg_color(s_screen, kWhite, 0);
    lv_obj_set_style_bg_opa(s_screen, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);

    // Header: "Mercredi 25" on the left; Wi-Fi, battery and clock on the right.
    lv_obj_t *header = box(s_screen);
    lv_obj_set_size(header, lv_port::kWidth, kHeaderHeight);
    lv_obj_set_pos(header, 0, 0);
    lv_obj_set_style_border_side(header, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(header, 3, 0);
    lv_obj_set_style_border_color(header, kBlack, 0);
    lv_obj_set_style_pad_hor(header, kPad, 0);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(header, 14, 0);

    s_date = label(header, &inter_bold_32, kBlack, "");
    lv_obj_set_flex_grow(s_date, 1);
    s_rec_badge = label(header, &inter_bold_22, kWhite, "");
    lv_obj_set_style_bg_color(s_rec_badge, kBlack, 0);
    lv_obj_set_style_bg_opa(s_rec_badge, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_rec_badge, 6, 0);
    lv_obj_set_style_pad_hor(s_rec_badge, 8, 0);
    lv_obj_set_style_pad_ver(s_rec_badge, 2, 0);
    lv_obj_add_flag(s_rec_badge, LV_OBJ_FLAG_HIDDEN);
    s_wifi = label(header, &lv_font_montserrat_24, kBlack, "");
    s_battery = label(header, &lv_font_montserrat_24, kBlack, "");
    s_clock = label(header, &inter_bold_32, kBlack, "--:--");

    s_body = box(s_screen);
    lv_obj_set_size(s_body, lv_port::kWidth, kBodyHeight);
    lv_obj_set_pos(s_body, 0, kHeaderHeight + kHandleHeight);
    lv_obj_add_flag(s_body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(s_body, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(s_body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_bottom(s_body, 16, 0);

    // Pull handle: the only hint that a menu hides above. Tapping it opens
    // the menu too, for whoever does not know the gesture.
    lv_obj_t *handle = box(s_screen);
    lv_obj_add_flag(handle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(handle, 160, kHandleHeight);
    lv_obj_set_pos(handle, (lv_port::kWidth - 160) / 2, kHeaderHeight);
    lv_obj_t *grip = box(handle);
    lv_obj_set_size(grip, 64, 5);
    lv_obj_set_style_radius(grip, 3, 0);
    lv_obj_set_style_bg_color(grip, kBlack, 0);
    lv_obj_set_style_bg_opa(grip, LV_OPA_COVER, 0);
    lv_obj_center(grip);
    lv_obj_add_event_cb(handle, [](lv_event_t *) { show_menu(true); }, LV_EVENT_CLICKED, nullptr);

    lv_screen_load(s_screen);
}

void empty_message(lv_obj_t *parent, const std::string &text)
{
    lv_obj_t *holder = section(parent, 0);
    lv_obj_set_style_pad_top(holder, 24, 0);
    wrapped(holder, &inter_24, kBlack, text);
}

// ---- tasks view -------------------------------------------------------

void task_card(lv_obj_t *parent, const Task &task, bool late)
{
    lv_obj_t *frame = card(parent, 2, false);
    if (late) {
        // A late task carries a thicker border, widest on the left.
        lv_obj_set_style_border_width(frame, 3, 0);
        lv_obj_t *mark = box(frame);
        lv_obj_add_flag(mark, LV_OBJ_FLAG_IGNORE_LAYOUT);
        lv_obj_set_size(mark, 10, LV_PCT(100));
        lv_obj_set_style_bg_color(mark, kBlack, 0);
        lv_obj_set_style_bg_opa(mark, LV_OPA_COVER, 0);
        lv_obj_align(mark, LV_ALIGN_LEFT_MID, -20, 0);
        lv_obj_set_style_pad_left(frame, 20, 0);
    }
    lv_obj_t *heading = row(frame, 10);
    lv_obj_set_flex_align(heading, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);

    // Tick zone: larger than the box so a finger finds it. Its user data is
    // the task key, copied into the object (the snapshot may change).
    lv_obj_t *hit = box(heading);
    lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(hit, 44, 44);
    lv_obj_set_style_margin_left(hit, -11, 0);
    lv_obj_set_style_margin_top(hit, -9, 0);
    lv_obj_set_style_margin_bottom(hit, -9, 0);
    lv_obj_t *tick = checkbox(hit, kBlack);
    lv_obj_center(tick);
    if (task.done) {
        lv_obj_set_style_bg_color(tick, kBlack, 0);
        lv_obj_set_style_bg_opa(tick, LV_OPA_COVER, 0);
        lv_obj_t *mark = label(tick, &lv_font_montserrat_16, kWhite, LV_SYMBOL_OK);
        lv_obj_center(mark);
    }
    char *key = static_cast<char *>(lv_malloc(task.key.size() + 1));
    std::memcpy(key, task.key.c_str(), task.key.size() + 1);
    lv_obj_add_event_cb(hit, [](lv_event_t *event) {
        const char *task_key = static_cast<const char *>(lv_event_get_user_data(event));
        model::lock();
        bool done = false;
        for (const Task &item : model::snapshot().tasks) {
            if (item.key == task_key) {
                done = item.done;
            }
        }
        model::unlock();
        ops::set_task_done(task_key, !done);
        lv_port::note_interaction();
        net::request_sync();
    }, LV_EVENT_CLICKED, key);
    lv_obj_add_event_cb(hit, [](lv_event_t *event) { lv_free(lv_event_get_user_data(event)); }, LV_EVENT_DELETE, key);

    importance_icon(heading, task.importance);
    lv_obj_t *title = label(heading, &inter_semibold_26, kBlack, task.title);
    lv_obj_set_flex_grow(title, 1);
    lv_label_set_long_mode(title, LV_LABEL_LONG_WRAP);
    if (task.done) {
        lv_obj_set_style_text_decor(title, LV_TEXT_DECOR_STRIKETHROUGH, 0);
    }
}

void build_tasks()
{
    struct Item {
        const Task *task;
        long day;
    };
    std::vector<Item> late, today, week, later, undated;
    const long now_day = today_number();

    const Snapshot &data = model::snapshot();
    for (const Task &task : data.tasks) {
        // Done tasks (ticked today) stay in place, ticked and struck through.
        struct tm when = {};
        bool has_time = false;
        long day = LONG_MIN;
        if (!task.due.empty() && model::parse_iso(task.due, when, has_time)) {
            day = day_number(when.tm_year, when.tm_mon, when.tm_mday);
        }
        const Item item{&task, day};
        if (day == LONG_MIN) {
            undated.push_back(item);
        } else if (task.late || day < now_day) {
            late.push_back(item);
        } else if (day == now_day) {
            today.push_back(item);
        } else if (day <= now_day + 7) {
            week.push_back(item);
        } else {
            later.push_back(item);
        }
    }
    auto order = [](const Item &a, const Item &b) {
        if (a.task->importance != b.task->importance) {
            return a.task->importance > b.task->importance;
        }
        return a.day < b.day;
    };
    for (auto *group : {&late, &today, &week, &later, &undated}) {
        std::stable_sort(group->begin(), group->end(), order);
    }

    if (data.version < 0) {
        empty_message(s_body, "Pas encore de données. Elles arrivent à la première synchronisation.");
        return;
    }
    if (late.empty() && today.empty() && week.empty() && later.empty() && undated.empty()) {
        empty_message(s_body, "Aucune tâche à faire. Belle journée !");
        return;
    }
    const std::pair<const char *, std::vector<Item> *> groups[] = {
        {"EN RETARD", &late}, {"AUJOURD’HUI", &today}, {"CETTE SEMAINE", &week},
        {"PLUS TARD", &later}, {"SANS ÉCHÉANCE", &undated}};
    for (const auto &[title, items] : groups) {
        if (items->empty()) {
            continue;
        }
        lv_obj_t *group = section(s_body, 8);
        section_title(group, title);
        for (const Item &item : *items) {
            task_card(group, *item.task, items == &late);
        }
    }
}

// ---- agenda view ------------------------------------------------------

struct AgendaItem {
    int start = -1;  // minutes since midnight; -1 for all day / no time
    int end = -1;
    std::string title;
    std::string location;
};

std::vector<AgendaItem> items_of_day(long day)
{
    std::vector<AgendaItem> items;
    const Snapshot &data = model::snapshot();
    for (const Event &event : data.events) {
        struct tm start = {};
        struct tm end = {};
        bool has_time = false;
        bool end_time = false;
        if (!model::parse_iso(event.start, start, has_time)) {
            continue;
        }
        // An event shows on every day it covers. An end at midnight (always
        // so for all-day events, whose end date is excluded) belongs to the
        // day before.
        const long first = day_number(start.tm_year, start.tm_mon, start.tm_mday);
        const bool has_end = model::parse_iso(event.end, end, end_time);
        long last = first;
        if (has_end) {
            last = day_number(end.tm_year, end.tm_mon, end.tm_mday);
            if (last > first && end.tm_hour == 0 && end.tm_min == 0) {
                --last;
            }
        }
        if (day < first || day > last) {
            continue;
        }
        AgendaItem item;
        item.title = event.title;
        item.location = event.location;
        if (!event.all_day && day == first) {
            item.start = start.tm_hour * 60 + start.tm_min;
            if (has_end) {
                const bool same_day = day_number(end.tm_year, end.tm_mon, end.tm_mday) == day;
                item.end = same_day ? end.tm_hour * 60 + end.tm_min : 24 * 60;
            }
        } else if (!event.all_day && day == last) {
            item.start = 0;  // started on an earlier day
            item.end = end.tm_hour * 60 + end.tm_min;
        }  // a whole day in between reads as an all-day event
        items.push_back(item);
    }
    std::stable_sort(items.begin(), items.end(),
                     [](const AgendaItem &a, const AgendaItem &b) { return a.start < b.start; });
    return items;
}

std::string hours_of(const AgendaItem &item)
{
    if (item.start < 0) {
        return "";
    }
    if (item.end >= 24 * 60) {
        return hhmm(item.start) + " →";  // ends on a later day
    }
    return item.end > item.start ? hhmm(item.start) + " – " + hhmm(item.end) : hhmm(item.start);
}

void event_footer(lv_obj_t *parent, const AgendaItem &item, lv_color_t color)
{
    if (!item.location.empty()) {
        lv_obj_t *place = label(parent, &inter_20, color, item.location);
        lv_obj_set_width(place, LV_PCT(100));
        lv_label_set_long_mode(place, LV_LABEL_LONG_DOT);
    }
    const std::string hours = hours_of(item);
    if (!hours.empty()) {
        label(parent, &inter_bold_22, color, hours);
    }
}

void item_title(lv_obj_t *parent, const AgendaItem &item, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *line = row(parent, 10);
    lv_obj_set_flex_align(line, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    lv_obj_t *title = label(line, font, color, item.title);
    lv_obj_set_flex_grow(title, 1);
    lv_label_set_long_mode(title, LV_LABEL_LONG_WRAP);
}

// Ongoing event: bordered card with a bar filled by the elapsed share.
void ongoing_card(lv_obj_t *parent, const AgendaItem &item, int now)
{
    lv_obj_t *frame = card(parent, 3, false);
    kicker(frame, "ACTUELLEMENT");
    item_title(frame, item, &inter_bold_28, kBlack);
    event_footer(frame, item, kBlack);
    const int span = std::max(1, item.end - item.start);
    const int progress = std::clamp((now - item.start) * 100 / span, 0, 100);
    lv_obj_t *track = box(frame);
    lv_obj_set_size(track, LV_PCT(100), 16);
    lv_obj_set_style_border_width(track, 2, 0);
    lv_obj_set_style_border_color(track, kBlack, 0);
    lv_obj_set_style_radius(track, 6, 0);
    lv_obj_set_style_clip_corner(track, true, 0);
    lv_obj_t *fill = box(track);
    lv_obj_set_size(fill, LV_PCT(progress), LV_PCT(100));
    lv_obj_set_style_bg_color(fill, kBlack, 0);
    lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, 0);
}

// Next event: inverted card, the most visible element of the screen.
void next_card(lv_obj_t *parent, const AgendaItem &item)
{
    lv_obj_t *frame = card(parent, 0, true);
    kicker(frame, "PROCHAINEMENT", kWhite);
    item_title(frame, item, &inter_bold_28, kWhite);
    event_footer(frame, item, kWhite);
}

void plain_card(lv_obj_t *parent, const AgendaItem &item)
{
    lv_obj_t *frame = card(parent, 0, false);
    lv_obj_set_style_bg_color(frame, kDotted, 0);
    item_title(frame, item, &inter_semibold_26, kBlack);
    const std::string hours = hours_of(item);
    if (!hours.empty()) {
        label(frame, &inter_bold_22, kBlack, hours);
    }
}

void day_selector()
{
    lv_obj_t *selector = row(s_body, 0);
    lv_obj_set_style_pad_hor(selector, 4, 0);
    lv_obj_set_style_pad_top(selector, 6, 0);
    lv_obj_set_flex_align(selector, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    auto arrow = [&](const char *text, int delta) {
        lv_obj_t *button = box(selector);
        lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(button, 76, 56);
        lv_obj_t *glyph = label(button, &inter_bold_44, kBlack, text);
        lv_obj_center(glyph);
        const bool at_limit = (delta < 0 && s_agenda_offset <= -1) || (delta > 0 && s_agenda_offset >= 7);
        if (at_limit) {
            lv_obj_add_flag(glyph, LV_OBJ_FLAG_HIDDEN);
            return;
        }
        lv_obj_add_event_cb(button, [](lv_event_t *event) {
            const int step = static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(event)));
            s_agenda_offset = std::clamp(s_agenda_offset + step, -1, 7);
            s_built_revision = UINT32_MAX;
        }, LV_EVENT_CLICKED, reinterpret_cast<void *>(static_cast<intptr_t>(delta)));
    };
    arrow("‹", -1);
    label(selector, &inter_bold_28, kBlack, day_title(today_number() + s_agenda_offset));
    arrow("›", 1);
}

void build_agenda()
{
    const long day = today_number() + s_agenda_offset;
    const struct tm now_tm = now_local();
    const int now = now_tm.tm_hour * 60 + now_tm.tm_min;
    const bool is_today = s_agenda_offset == 0;

    day_selector();
    const std::vector<AgendaItem> items = items_of_day(day);

    std::vector<const AgendaItem *> all_day, ongoing, upcoming;
    bool had_past = false;
    for (const AgendaItem &item : items) {
        if (item.start < 0) {
            all_day.push_back(&item);
        } else if (!is_today) {
            upcoming.push_back(&item);
        } else if (std::max(item.end, item.start) <= now) {
            had_past = true;
        } else if (item.start <= now) {
            ongoing.push_back(&item);
        } else {
            upcoming.push_back(&item);
        }
    }

    if (!all_day.empty()) {
        lv_obj_t *group = section(s_body, 6);
        section_title(group, "TOUTE LA JOURNÉE");
        for (const AgendaItem *item : all_day) {
            lv_obj_t *chip = card(group, 0, false);
            lv_obj_set_style_bg_color(chip, kDotted, 0);
            lv_obj_set_style_pad_ver(chip, 6, 0);
            item_title(chip, *item, &inter_24, kBlack);
        }
    }

    lv_obj_t *main = section(s_body, 10);
    for (const AgendaItem *item : ongoing) {
        ongoing_card(main, *item, now);
    }
    size_t first_plain = 0;
    if (is_today && !upcoming.empty()) {
        next_card(main, *upcoming.front());
        first_plain = 1;
    }
    if (upcoming.size() > first_plain) {
        if (is_today) {
            section_title(main, "ENSUITE");
        }
        for (size_t i = first_plain; i < upcoming.size(); ++i) {
            plain_card(main, *upcoming[i]);
        }
    }
    if (ongoing.empty() && upcoming.empty() && all_day.empty()) {
        wrapped(main, &inter_24, kBlack,
                model::snapshot().version < 0 ? "Pas encore de données."
                : is_today && had_past        ? "Plus d’événement aujourd’hui."
                                              : "Rien de prévu ce jour-là.");
    }

    // Today: tomorrow at the bottom, as on the daily view.
    if (is_today) {
        lv_obj_t *tomorrow = section(s_body, 6);
        lv_obj_set_style_pad_top(tomorrow, 22, 0);
        const long next_day = day + 1;
        const struct tm t = date_of_day(next_day);
        section_title(tomorrow, upper("Demain · " + std::string(kDays[t.tm_wday])));
        const std::vector<AgendaItem> next_items = items_of_day(next_day);
        if (next_items.empty()) {
            label(tomorrow, &inter_24, kBlack, "Rien de prévu.");
        }
        for (const AgendaItem &item : next_items) {
            lv_obj_t *line = row(tomorrow, 12);
            label(line, &inter_bold_22, kBlack, item.start >= 0 ? hhmm(item.start) : "Jour");
            lv_obj_t *title = label(line, &inter_24, kBlack, item.title);
            lv_obj_set_flex_grow(title, 1);
            lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
        }
    }
}

// ---- overlay: pairing / Wi-Fi not configured --------------------------

std::string overlay_key(const net::Status &status)
{
    if (status.link == net::Link::NoConfig) {
        return "noconfig";
    }
    if (app_config::bridge_url().empty()) {
        return "nobridge";
    }
    if (status.pairing == net::Pairing::WaitingCode) {
        return "pair:" + status.code;
    }
    if (status.pairing != net::Pairing::Paired && model::snapshot().version < 0) {
        return "connecting";
    }
    return "";
}

void build_overlay(const std::string &key, const net::Status &status)
{
    if (s_overlay != nullptr) {
        lv_obj_delete(s_overlay);
        s_overlay = nullptr;
    }
    if (key.empty()) {
        return;
    }
    s_overlay = box(lv_layer_top());
    lv_obj_set_size(s_overlay, lv_port::kWidth, lv_port::kHeight);
    lv_obj_set_style_bg_color(s_overlay, kWhite, 0);
    lv_obj_set_style_bg_opa(s_overlay, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *content = column(s_overlay, 26);
    lv_obj_set_style_pad_all(content, 32, 0);
    lv_obj_set_y(content, 150);

    label(content, &inter_bold_32, kBlack, app_config::kAppName);
    if (key == "noconfig") {
        wrapped(content, &inter_24, kBlack,
                "Aucun réseau Wi-Fi enregistré. Glissez le doigt de haut en bas pour ouvrir le menu, puis choisissez Configuration.");
    } else if (key == "nobridge") {
        wrapped(content, &inter_24, kBlack, "Configurez votre serveur : ouvrez Configuration, puis Ajouter un réseau. Dans la page Wi-Fi, saisissez son adresse (http://IP:8090).");
    } else if (key == "connecting") {
        wrapped(content, &inter_24, kBlack, "Connexion au Wi-Fi et au pont…");
        wrapped(content, &inter_20, kBlack, "Pour changer de réseau : glissez de haut en bas, puis Configuration.");
        wrapped(content, &inter_20, kBlack, app_config::bridge_url().c_str());
    } else {
        wrapped(content, &inter_24, kBlack,
                "Pour associer ce Sticky au serveur, ouvrez la page du pont et saisissez ce code :");
        std::string code = status.code;
        if (code.size() == 6) {
            code = code.substr(0, 3) + " " + code.substr(3);
        }
        label(content, &inter_bold_44, kBlack, code);
        wrapped(content, &inter_20, kBlack, std::string(app_config::bridge_url().c_str()) + "/settings");
    }
}

// ---- header icons -----------------------------------------------------

void update_icons(const net::Status &status)
{
    const char *wifi = "";
    switch (status.link) {
    case net::Link::Online:
        wifi = LV_SYMBOL_WIFI;
        break;
    case net::Link::BridgeDown:
        wifi = LV_SYMBOL_WIFI " " LV_SYMBOL_WARNING;
        break;
    case net::Link::Connecting:
    case net::Link::NoConfig:
        wifi = LV_SYMBOL_WARNING;
        break;
    }
    std::string battery;
    if (board_charger_external_power_present()) {
        battery = LV_SYMBOL_CHARGE " ";
    }
    // The gauge is on I2C: one read every 30 s is plenty, and a gauge that
    // stops answering does not slow every pass down.
    static int64_t s_battery_read_us = INT64_MIN;
    static bool s_battery_known = false;
    static int s_battery_percent = 0;
    if (esp_timer_get_time() - s_battery_read_us >= 30LL * 1000 * 1000 || s_battery_read_us == INT64_MIN) {
        StickyBatteryReading reading;
        s_battery_known = sticky_battery_read(reading) == ESP_OK;
        s_battery_percent = s_battery_known ? reading.percent : 0;
        s_battery_read_us = esp_timer_get_time();
    }
    if (s_battery_known) {
        const int p = s_battery_percent;
        battery += p >= 90 ? LV_SYMBOL_BATTERY_FULL
                 : p >= 65 ? LV_SYMBOL_BATTERY_3
                 : p >= 40 ? LV_SYMBOL_BATTERY_2
                 : p >= 15 ? LV_SYMBOL_BATTERY_1
                           : LV_SYMBOL_BATTERY_EMPTY;
    }
    const std::string key = std::string(wifi) + "|" + battery;
    if (key == s_built_icons) {
        return;
    }
    s_built_icons = key;
    lv_label_set_text(s_wifi, wifi);
    lv_label_set_text(s_battery, battery.c_str());
}

void rebuild_body()
{
    // Same list as before (a sync, a ticked task, the agenda's clock): stay
    // where the reader was. Another view or another day starts at the top.
    static int s_shown_view = -1;
    static int s_shown_offset = 0;
    const bool same_list = s_shown_view == static_cast<int>(s_view) && s_shown_offset == s_agenda_offset;
    const int32_t scroll = same_list ? lv_obj_get_scroll_y(s_body) : 0;
    s_shown_view = static_cast<int>(s_view);
    s_shown_offset = s_agenda_offset;

    lv_obj_clean(s_body);
    model::lock();
    if (s_view == View::Tasks) {
        build_tasks();
    } else {
        build_agenda();
    }
    model::unlock();
    lv_obj_scroll_to_y(s_body, 0, LV_ANIM_OFF);
    if (scroll > 0) {
        lv_obj_update_layout(s_body);
        const int32_t room = lv_obj_get_scroll_bottom(s_body);  // how far the new list scrolls
        lv_obj_scroll_to_y(s_body, std::clamp<int32_t>(scroll, 0, std::max<int32_t>(room, 0)), LV_ANIM_OFF);
    }
}

// Rebuilds the list when the data, the day or the view changed since the
// last build.
void refresh_body()
{
    const uint32_t revision = model::revision();
    const struct tm now = now_local();
    const long today = today_number();
    // The agenda's "now" (ongoing card, progress bar) moves every 5 minutes.
    const int agenda_slot = s_view == View::Agenda && s_agenda_offset == 0 ? now.tm_min / 5 : -1;
    if (revision != s_built_revision || (clock_valid() && today != s_built_day) ||
        (clock_valid() && agenda_slot != s_built_agenda_slot)) {
        s_built_revision = revision;
        s_built_day = today;
        s_built_agenda_slot = agenda_slot;
        rebuild_body();
    }
}

}  // namespace

namespace screens {

void init()
{
    app_log_register_tag(kTag);
    build_frame();
}

// A meeting keeps recording whatever the screen: the header says so.
void refresh_rec_badge()
{
    const recorder::State state = recorder::state();
    const bool meeting = state.recording && state.kind == recorder::Kind::Meeting;
    const uint32_t minutes = meeting ? state.elapsed_ms / 60000 : UINT32_MAX;
    if (minutes == s_built_rec_minutes) {
        return;
    }
    s_built_rec_minutes = minutes;
    if (meeting) {
        lv_label_set_text(s_rec_badge, ("REC " + std::to_string(minutes) + " min").c_str());
        lv_obj_remove_flag(s_rec_badge, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_rec_badge, LV_OBJ_FLAG_HIDDEN);
    }
    lv_port::note_interaction();
}

void keep_sleep_cover_in_front();

void update()
{
    refresh_rec_badge();
    if (s_current == Screen::Inbox && s_app != nullptr && model::revision() != s_built_inbox_revision) {
        // A ticked task or a new event also moves the revision: rebuild, and
        // lose the reading position, only when a note changed.
        s_built_inbox_revision = model::revision();
        model::lock();
        const size_t signature = inbox_signature(model::snapshot().notes, model::snapshot().version >= 0);
        model::unlock();
        if (signature != s_built_inbox_signature) {
            build_inbox();  // keeps the open note if it still exists
        }
    }
    if (s_card != nullptr && model::card_revision() != s_built_card_revision) {
        const bool visible = !lv_obj_has_flag(s_card, LV_OBJ_FLAG_HIDDEN);
        lv_obj_delete(s_card);
        s_card = nullptr;
        if (visible) {
            show_card(true);
        } else if (s_card_under_menu) {
            build_card();  // hidden under the menu: it comes back when the menu closes
        }
    }
    handle_gestures();
    refresh_recordings();
    refresh_menu_texts();
    const net::Status status = net::status();

    model::lock();
    const std::string overlay = overlay_key(status);
    model::unlock();
    if (overlay != s_built_overlay) {
        s_built_overlay = overlay;
        build_overlay(overlay, status);
        // The Wi-Fi screen is the way out of "no network": it stays in front
        // of everything but the pairing code.
        if (s_current == Screen::Settings && s_app != nullptr && overlay.rfind("pair:", 0) != 0) {
            lv_obj_move_foreground(s_app);
        }
    }
    if (s_current == Screen::Settings && s_app != nullptr &&
        (wifi::revision() != s_built_wifi_revision || pictures::revision() != s_built_pictures_revision)) {
        build_settings();
        if (!s_built_overlay.empty() && s_built_overlay.rfind("pair:", 0) == 0 && s_overlay != nullptr) {
            lv_obj_move_foreground(s_overlay);
        }
        lv_port::note_interaction();
    }

    refresh_body();

    const struct tm now = now_local();
    if (clock_valid() && now.tm_min != s_built_minute) {
        s_built_minute = now.tm_min;
        lv_label_set_text(s_date, (std::string(kDays[now.tm_wday]) + " " + std::to_string(now.tm_mday)).c_str());
        lv_label_set_text(s_clock, (two(now.tm_hour) + ":" + two(now.tm_min)).c_str());
    }
    update_icons(status);
    // Whatever was rebuilt above (a list, the card, the menu), the listening
    // panel stays in front while a dictation runs.
    if (s_listening != nullptr) {
        lv_obj_move_foreground(s_listening);
    }
    keep_sleep_cover_in_front();
}

lv_obj_t *s_sleep_band = nullptr;
lv_obj_t *s_sleep_picture = nullptr;   // full-screen picture kept during sleep
uint8_t *s_sleep_pixels = nullptr;     // its points, in external RAM
lv_image_dsc_t s_sleep_image = {};
bool s_sleep_card = false;             // the card was brought up for sleep

// Battery level under which the sleep band turns into a warning, and under
// which it takes the whole glass: the ePaper keeps that last picture once
// the battery is flat, so it must say why the device no longer answers.
constexpr int kBatteryLow = 15;
constexpr int kBatteryEmpty = 5;

bool sleep_covered()
{
    return s_sleep_picture != nullptr || s_sleep_card;
}

namespace {

// The card with a strip left free at its foot, in front of everything.
void show_compact_card()
{
    s_card_compact = true;
    if (s_card != nullptr) {
        lv_obj_delete(s_card);
        s_card = nullptr;
    }
    show_card(true);  // badge orientation, clean refresh
    lv_obj_move_foreground(s_card);
}

// What the glass keeps during sleep, set up once when sleep starts.
void cover_for_sleep()
{
    if (card_in_front()) {
        show_compact_card();  // the card stays, with room for the band
        return;
    }
    const std::string mode = sleep_mode();
    if (mode == "picture") {
        s_sleep_pixels = pictures::load_l8(storage::get_setting(kSleepPictureKey));
        if (s_sleep_pixels == nullptr) {
            return;  // the picture is gone: the screen as it is
        }
        s_sleep_image = {};
        s_sleep_image.header.magic = LV_IMAGE_HEADER_MAGIC;
        s_sleep_image.header.cf = LV_COLOR_FORMAT_L8;
        s_sleep_image.header.w = pictures::kWidth;
        s_sleep_image.header.h = pictures::kHeight;
        s_sleep_image.header.stride = pictures::kWidth;
        s_sleep_image.data_size = pictures::kWidth * pictures::kHeight;
        s_sleep_image.data = s_sleep_pixels;
        s_sleep_picture = lv_image_create(lv_layer_top());
        lv_image_set_src(s_sleep_picture, &s_sleep_image);
        lv_obj_set_pos(s_sleep_picture, 0, 0);
        lv_obj_move_foreground(s_sleep_picture);
        lv_port::request_clean_refresh();  // it stays on the glass for hours
    } else if (mode == "card") {
        s_sleep_card = true;
        show_compact_card();
    }
}

void uncover_after_sleep()
{
    if (s_sleep_picture != nullptr) {
        lv_obj_delete(s_sleep_picture);
        s_sleep_picture = nullptr;
        lv_image_cache_drop(&s_sleep_image);
        heap_caps_free(s_sleep_pixels);
        s_sleep_pixels = nullptr;
        lv_port::request_clean_refresh();  // no ghost of the picture under the interface
    }
    if (s_card_compact) {
        // Back to the full card, shown only if its screen is the one in front.
        s_card_compact = false;
        const bool brought = s_sleep_card;
        s_sleep_card = false;
        if (s_card != nullptr) {
            lv_obj_delete(s_card);
            s_card = nullptr;
        }
        show_card(!brought && s_current == Screen::Card && !menu_open());
    }
}

}  // namespace

// A timer wake syncs, and what it rebuilds (a list, Configuration when the
// Wi-Fi state moves, the pairing overlay) is created in front of everything.
// Asleep, the picture or the card stays on top, and the band above it.
void keep_sleep_cover_in_front()
{
    if (s_sleep_band == nullptr) {
        return;  // awake
    }
    lv_obj_t *cover = s_sleep_picture != nullptr ? s_sleep_picture : (s_card_compact ? s_card : nullptr);
    const int32_t last = static_cast<int32_t>(lv_obj_get_child_count(lv_layer_top())) - 1;
    // Only when something got in front: moving them at each pass would
    // redraw the glass for nothing.
    if (lv_obj_get_index(s_sleep_band) == last && (cover == nullptr || lv_obj_get_index(cover) == last - 1)) {
        return;
    }
    if (cover != nullptr) {
        lv_obj_move_foreground(cover);
    }
    lv_obj_move_foreground(s_sleep_band);
}

// The black band of a sleeping device: when it last synced, and the battery.
// Always there, over the screen, a picture or the card: it is how one knows
// the device still works. `updating`: a timer wake is syncing.
void show_sleep_band(bool visible, bool updating)
{
    if (s_sleep_band != nullptr) {
        lv_obj_delete(s_sleep_band);
        s_sleep_band = nullptr;
    }
    if (!visible) {
        uncover_after_sleep();
        return;
    }
    if (!sleep_covered() && !s_card_compact) {
        cover_for_sleep();
    }

    model::lock();
    const time_t synced = model::snapshot().synced_at;
    model::unlock();
    std::string when;
    if (synced > 1700000000) {
        struct tm t = {};
        localtime_r(&synced, &t);
        when = hhmm(t.tm_hour * 60 + t.tm_min);
    }
    std::string text = when.empty() ? "En veille" : "Dernière mise à jour " + when;
    if (updating) {
        text = "Mise à jour en cours…";
    }
    StickyBatteryReading reading;
    const bool gauge = sticky_battery_read(reading) == ESP_OK;
    const bool plugged = board_charger_external_power_present();
    const bool low = gauge && !plugged && reading.percent <= kBatteryLow;
    const bool empty = low && reading.percent <= kBatteryEmpty;

    s_sleep_band = box(lv_layer_top());
    lv_obj_move_foreground(s_sleep_band);
    lv_obj_set_style_bg_color(s_sleep_band, kBlack, 0);
    lv_obj_set_style_bg_opa(s_sleep_band, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(s_sleep_band, kPad, 0);

    if (low) {
        // A warning nobody can miss, at the top; the whole glass when the
        // battery is about to give up, since that picture will stay.
        lv_obj_set_size(s_sleep_band, lv_port::kWidth, empty ? lv_port::kHeight : 190);
        lv_obj_set_pos(s_sleep_band, 0, 0);
        lv_obj_set_flex_flow(s_sleep_band, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(s_sleep_band, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_set_style_pad_row(s_sleep_band, 8, 0);
        label(s_sleep_band, &lv_font_montserrat_24, kWhite, LV_SYMBOL_BATTERY_EMPTY " " LV_SYMBOL_WARNING);
        label(s_sleep_band, empty ? &inter_bold_56 : &inter_bold_44, kWhite, empty ? "BATTERIE" : "BATTERIE FAIBLE");
        if (empty) {
            label(s_sleep_band, &inter_bold_56, kWhite, "VIDE");
        }
        wrapped(s_sleep_band, &inter_24, kWhite,
                std::to_string(reading.percent) + " % · branchez le Sticky pour le recharger.");
        if (empty) {
            wrapped(s_sleep_band, &inter_24, kWhite,
                    "S’il ne répond plus, c’est que la batterie est à plat : cet écran reste affiché sans courant.");
        }
        wrapped(s_sleep_band, &inter_20, kWhite, text);
        return;
    }

    // Over the card, a thin strip at its foot, left free by the compact card;
    // elsewhere, in place of the header.
    const bool strip = s_card_compact;
    lv_obj_set_size(s_sleep_band, lv_port::kWidth, strip ? kCardStripHeight : kHeaderHeight);
    lv_obj_set_pos(s_sleep_band, 0, strip ? lv_port::kHeight - kCardStripHeight : 0);
    lv_obj_set_flex_flow(s_sleep_band, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_sleep_band, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_sleep_band, strip ? 10 : 14, 0);
    lv_obj_t *moon = lv_image_create(s_sleep_band);
    lv_image_set_src(moon, updating ? &icon_refresh : &icon_moon);
    lv_obj_set_style_image_recolor(moon, kWhite, 0);
    lv_obj_set_style_image_recolor_opa(moon, LV_OPA_COVER, 0);
    lv_obj_t *line = label(s_sleep_band, strip ? &inter_bold_18 : &inter_bold_22, kWhite, text);
    lv_obj_set_flex_grow(line, 1);
    if (gauge) {
        label(s_sleep_band, strip ? &inter_bold_18 : &inter_bold_22, kWhite,
              std::string(plugged ? "En charge · " : "") + std::to_string(reading.percent) + " %");
    }
}

bool card_in_front()
{
    return s_current == Screen::Card && s_card != nullptr && !lv_obj_has_flag(s_card, LV_OBJ_FLAG_HIDDEN) &&
           !menu_open();
}

#ifdef STICKY_SELFTEST_RECORD
void selftest_open_card()
{
    open_screen(Screen::Card);
}
#endif

#ifdef STICKY_SELFTEST_WIFI
void selftest_open_wifi_setup()
{
    open_screen(Screen::Settings);
    wifi::start_setup();
}
#endif

void on_button(StickyButtonEvent event)
{
    // In the menu, the side buttons move the selection and the chord opens it:
    // the whole device can be driven without touching the screen.
    if (menu_open() && !s_menu_tiles.empty()) {
        if (event == StickyButtonEvent::UpClick || event == StickyButtonEvent::DownClick) {
            const size_t count = s_menu_tiles.size();
            focus_tile(event == StickyButtonEvent::DownClick ? s_menu_focus + 1 : s_menu_focus + count - 1);
            lv_port::note_interaction();
            return;
        }
        if (event == StickyButtonEvent::SideChord) {
            pick_tile(s_menu_tiles[s_menu_focus].second);
            return;
        }
    }
    if (!menu_open() && s_current == Screen::Inbox && s_app != nullptr &&
        (event == StickyButtonEvent::UpClick || event == StickyButtonEvent::DownClick)) {
        const int32_t step = lv_obj_get_height(s_app) - 80;
        lv_obj_scroll_by_bounded(s_app, 0, event == StickyButtonEvent::DownClick ? -step : step, LV_ANIM_OFF);
        lv_port::note_interaction();
        return;
    }
    const bool list_in_front = !menu_open() && (s_current == Screen::Tasks || s_current == Screen::Agenda);
    if ((event == StickyButtonEvent::UpClick || event == StickyButtonEvent::DownClick) && !list_in_front) {
        return;  // nothing to scroll on the card, the sounds or the recordings
    }
    if (event == StickyButtonEvent::UpClick || event == StickyButtonEvent::DownClick) {
        const int32_t step = kBodyHeight - 60;
        lv_obj_scroll_by_bounded(s_body, 0, event == StickyButtonEvent::DownClick ? -step : step, LV_ANIM_OFF);
        lv_port::note_interaction();
    } else if (event == StickyButtonEvent::HoldStart || event == StickyButtonEvent::HoldEnd) {
        on_hold(event == StickyButtonEvent::HoldStart);
    } else if (event == StickyButtonEvent::SideChord) {
        show_menu(!menu_open());
    } else if (event == StickyButtonEvent::SingleClick && menu_open()) {
        show_menu(false);
    } else if (event == StickyButtonEvent::SingleClick) {
        // The top button puts the device to sleep; any button wakes it.
        if (recorder::state().recording) {
            sound::play(sound::Cue::Denied);  // a meeting is being recorded
        } else {
            sound::play(sound::Cue::MenuClose);
            power::request_sleep();
        }
    } else if (event == StickyButtonEvent::DoubleClick) {
        net::request_sync();
    }
}

}  // namespace screens
