#pragma once

// Local copy of the application data, kept in RAM and persisted to flash.
// The bridge sends either a full snapshot or upserts/deletes since a version
// (see docs/architecture.md).

#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

struct Task {
    std::string key;
    std::string title;
    std::string due;   // "" | "YYYY-MM-DD" | "YYYY-MM-DDTHH:MM:SS+01:00"
    bool late = false;
    int importance = 0;  // 0 none, 1 low .. 4 urgent
    bool selected = false;
    bool done = false;
};

struct Event {
    std::string id;
    std::string title;
    std::string start;  // ISO 8601, or YYYY-MM-DD when all_day
    std::string end;
    bool all_day = false;
    std::string location;
    std::string calendar;
};

// Inbox note: a provider note of kind "inbox", body as plain text.
struct Note {
    std::string key;
    std::string title;
    std::string text;
    std::string updated;  // ISO date or date-time
};

// Business card sent by the bridge (empty first_name: use the built-in one).
struct Card {
    std::string first_name;
    std::string last_name;
    std::string title;
    std::string company;
    std::string phone;
    std::string email;
    std::string website;
    std::string vcard;
};

struct Snapshot {
    int64_t version = -1;  // -1: never synced
    std::vector<Task> tasks;
    std::vector<Event> events;
    std::vector<Note> notes;
    Card card;
    time_t synced_at = 0;  // last successful sync (Unix seconds)
};

namespace model {

// Guards every access to the shared snapshot (network task vs UI task).
void lock();
void unlock();

// The shared snapshot. Call lock()/unlock() around any access.
Snapshot &snapshot();

// Applies a /v1/sync response. Returns false when it is not a valid one (the
// snapshot is then untouched); changed tells whether anything changed.
bool apply_sync_json(const char *json, bool &changed);

// Forgets everything received from the bridge (the account changed, or the
// bridge no longer knows this device).
void clear();

// Serialises / restores the snapshot for flash persistence.
std::string to_json();
bool from_json(const char *json);

// Incremented on every change so the UI knows when to rebuild.
uint32_t revision();

// Marks the snapshot as changed after a local edit (call with the lock held).
void touch();

// Incremented when the business card changes.
uint32_t card_revision();

// Parses an ISO date or date-time. has_time is false for a plain date.
bool parse_iso(const std::string &text, struct tm &out, bool &has_time);

}  // namespace model
