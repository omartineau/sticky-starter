#include "model.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "cJSON.h"
#include "pictures.h"
#include "recorder.h"

namespace {

SemaphoreHandle_t s_mutex = nullptr;
Snapshot s_snapshot;
uint32_t s_revision = 0;
uint32_t s_card_revision = 0;


SemaphoreHandle_t mutex()
{
    if (s_mutex == nullptr) {
        s_mutex = xSemaphoreCreateRecursiveMutex();
    }
    return s_mutex;
}

std::string str(const cJSON *object, const char *name)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    return cJSON_IsString(item) && item->valuestring != nullptr ? item->valuestring : "";
}

bool flag(const cJSON *object, const char *name)
{
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(object, name));
}

int integer(const cJSON *object, const char *name)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    return cJSON_IsNumber(item) ? item->valueint : 0;
}

const char *const kCardFields[] = {"first_name", "last_name", "title", "company",
                                   "phone", "email", "website", "vcard"};

std::string *card_field(Card &card, size_t index)
{
    std::string *fields[] = {&card.first_name, &card.last_name, &card.title, &card.company,
                             &card.phone, &card.email, &card.website, &card.vcard};
    return fields[index];
}

// "card": object -> that card; null -> no card (use the built-in one).
Card card_from(const cJSON *item)
{
    Card card;
    if (cJSON_IsObject(item)) {
        for (size_t i = 0; i < 8; ++i) {
            *card_field(card, i) = str(item, kCardFields[i]);
        }
    }
    return card;
}

Note note_from(const cJSON *item)
{
    Note note;
    note.key = str(item, "key");
    note.title = str(item, "title");
    note.text = str(item, "text");
    note.updated = str(item, "updated");
    return note;
}

cJSON *note_to(const Note &note)
{
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "key", note.key.c_str());
    cJSON_AddStringToObject(item, "title", note.title.c_str());
    cJSON_AddStringToObject(item, "text", note.text.c_str());
    cJSON_AddStringToObject(item, "updated", note.updated.c_str());
    return item;
}

Task task_from(const cJSON *item)
{
    Task task;
    task.key = str(item, "key");
    task.title = str(item, "title");
    task.due = str(item, "due");
    task.late = flag(item, "late");
    task.importance = std::clamp(integer(item, "importance"), 0, 4);
    task.selected = flag(item, "selected");
    task.done = flag(item, "done");
    return task;
}

Event event_from(const cJSON *item)
{
    Event event;
    event.id = str(item, "id");
    event.title = str(item, "title");
    event.start = str(item, "start");
    event.end = str(item, "end");
    event.all_day = flag(item, "all_day");
    event.location = str(item, "location");
    event.calendar = str(item, "calendar");
    return event;
}

template <typename T, typename KeyOf, typename Parse>
bool apply_collection(std::vector<T> &items, const cJSON *collection, bool full,
                      KeyOf key_of, Parse parse)
{
    if (!cJSON_IsObject(collection)) {
        return false;
    }
    bool changed = false;
    if (full) {
        changed = !items.empty();
        items.clear();
    }
    const cJSON *deletes = cJSON_GetObjectItemCaseSensitive(collection, "deletes");
    const cJSON *entry = nullptr;
    cJSON_ArrayForEach(entry, deletes) {
        if (!cJSON_IsString(entry)) {
            continue;
        }
        const std::string key = entry->valuestring;
        const auto before = items.size();
        items.erase(std::remove_if(items.begin(), items.end(),
                                   [&](const T &item) { return key_of(item) == key; }),
                    items.end());
        changed |= items.size() != before;
    }
    const cJSON *upserts = cJSON_GetObjectItemCaseSensitive(collection, "upserts");
    cJSON_ArrayForEach(entry, upserts) {
        T item = parse(entry);
        auto existing = std::find_if(items.begin(), items.end(),
                                     [&](const T &other) { return key_of(other) == key_of(item); });
        if (existing != items.end()) {
            *existing = item;
        } else {
            items.push_back(item);
        }
        changed = true;
    }
    return changed;
}

cJSON *task_to(const Task &task)
{
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "key", task.key.c_str());
    cJSON_AddStringToObject(item, "title", task.title.c_str());
    cJSON_AddStringToObject(item, "due", task.due.c_str());
    cJSON_AddBoolToObject(item, "late", task.late);
    cJSON_AddNumberToObject(item, "importance", task.importance);
    cJSON_AddBoolToObject(item, "selected", task.selected);
    cJSON_AddBoolToObject(item, "done", task.done);
    return item;
}

cJSON *event_to(const Event &event)
{
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "id", event.id.c_str());
    cJSON_AddStringToObject(item, "title", event.title.c_str());
    cJSON_AddStringToObject(item, "start", event.start.c_str());
    cJSON_AddStringToObject(item, "end", event.end.c_str());
    cJSON_AddBoolToObject(item, "all_day", event.all_day);
    cJSON_AddStringToObject(item, "location", event.location.c_str());
    cJSON_AddStringToObject(item, "calendar", event.calendar.c_str());
    return item;
}

bool same_card(Card &a, Card &b)
{
    for (size_t i = 0; i < 8; ++i) {
        if (*card_field(a, i) != *card_field(b, i)) {
            return false;
        }
    }
    return true;
}

const auto task_key = [](const Task &task) { return task.key; };
const auto event_key = [](const Event &event) { return event.id; };
const auto note_key = [](const Note &note) { return note.key; };

}  // namespace

namespace model {

void lock() { xSemaphoreTakeRecursive(mutex(), portMAX_DELAY); }
void unlock() { xSemaphoreGiveRecursive(mutex()); }
Snapshot &snapshot() { return s_snapshot; }
uint32_t revision() { return s_revision; }
void touch() { ++s_revision; }
uint32_t card_revision() { return s_card_revision; }

void clear()
{
    lock();
    s_snapshot = Snapshot();
    ++s_revision;
    ++s_card_revision;
    unlock();
}

bool apply_sync_json(const char *json, bool &changed)
{
    changed = false;
    cJSON *root = cJSON_Parse(json);
    if (root == nullptr) {
        return false;
    }
    const cJSON *version = cJSON_GetObjectItemCaseSensitive(root, "version");
    if (!cJSON_IsNumber(version) || !cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(root, "tasks"))) {
        cJSON_Delete(root);
        return false;
    }
    const bool full = flag(root, "full");

    lock();
    changed = apply_collection(s_snapshot.tasks, cJSON_GetObjectItemCaseSensitive(root, "tasks"),
                                    full, task_key, task_from);
    changed |= apply_collection(s_snapshot.events, cJSON_GetObjectItemCaseSensitive(root, "events"),
                                full, event_key, event_from);
    changed |= apply_collection(s_snapshot.notes, cJSON_GetObjectItemCaseSensitive(root, "notes"),
                                full, note_key, note_from);
    changed |= s_snapshot.version != static_cast<int64_t>(version->valuedouble) && full;
    const cJSON *card = cJSON_GetObjectItemCaseSensitive(root, "card");
    if (card != nullptr) {  // absent: unchanged
        // A full sync always carries the card: only a different one counts,
        // so the badge is not redrawn for nothing.
        Card received = card_from(card);
        if (!same_card(received, s_snapshot.card)) {
            s_snapshot.card = std::move(received);
            ++s_card_revision;
            changed = true;
        }
    }
    const cJSON *listed = cJSON_GetObjectItemCaseSensitive(root, "pictures");
    if (cJSON_IsArray(listed)) {  // absent: unchanged
        std::vector<pictures::Picture> wanted;
        const cJSON *item = nullptr;
        cJSON_ArrayForEach(item, listed) {
            wanted.push_back({str(item, "id"), str(item, "name")});
        }
        pictures::set_wanted(wanted);
    }
    // Recordings the bridge turned into notes: they leave the waiting list.
    const cJSON *noted = nullptr;
    cJSON_ArrayForEach(noted, cJSON_GetObjectItemCaseSensitive(root, "transcribed")) {
        if (cJSON_IsString(noted)) {
            recorder::set_status(noted->valuestring, recorder::Status::Transcribed);
        }
    }
    s_snapshot.version = static_cast<int64_t>(version->valuedouble);
    s_snapshot.synced_at = time(nullptr);
    if (changed) {
        ++s_revision;
    }
    unlock();

    cJSON_Delete(root);
    return true;
}

std::string to_json()
{
    lock();
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "version", static_cast<double>(s_snapshot.version));
    cJSON_AddNumberToObject(root, "synced_at", static_cast<double>(s_snapshot.synced_at));
    cJSON *tasks = cJSON_AddArrayToObject(root, "tasks");
    for (const Task &task : s_snapshot.tasks) {
        cJSON_AddItemToArray(tasks, task_to(task));
    }
    if (!s_snapshot.card.first_name.empty() || !s_snapshot.card.last_name.empty()) {
        cJSON *card = cJSON_AddObjectToObject(root, "card");
        for (size_t i = 0; i < 8; ++i) {
            cJSON_AddStringToObject(card, kCardFields[i], card_field(s_snapshot.card, i)->c_str());
        }
    }
    cJSON *notes = cJSON_AddArrayToObject(root, "notes");
    for (const Note &note : s_snapshot.notes) {
        cJSON_AddItemToArray(notes, note_to(note));
    }
    cJSON *events = cJSON_AddArrayToObject(root, "events");
    for (const Event &event : s_snapshot.events) {
        cJSON_AddItemToArray(events, event_to(event));
    }
    unlock();

    char *text = cJSON_PrintUnformatted(root);
    std::string result = text != nullptr ? text : "";
    cJSON_free(text);
    cJSON_Delete(root);
    return result;
}

bool from_json(const char *json)
{
    cJSON *root = cJSON_Parse(json);
    if (root == nullptr) {
        return false;
    }
    Snapshot loaded;
    const cJSON *version = cJSON_GetObjectItemCaseSensitive(root, "version");
    const cJSON *synced = cJSON_GetObjectItemCaseSensitive(root, "synced_at");
    loaded.version = cJSON_IsNumber(version) ? static_cast<int64_t>(version->valuedouble) : -1;
    loaded.synced_at = cJSON_IsNumber(synced) ? static_cast<time_t>(synced->valuedouble) : 0;
    const cJSON *entry = nullptr;
    cJSON_ArrayForEach(entry, cJSON_GetObjectItemCaseSensitive(root, "tasks")) {
        loaded.tasks.push_back(task_from(entry));
    }
    cJSON_ArrayForEach(entry, cJSON_GetObjectItemCaseSensitive(root, "events")) {
        loaded.events.push_back(event_from(entry));
    }
    loaded.card = card_from(cJSON_GetObjectItemCaseSensitive(root, "card"));
    cJSON_ArrayForEach(entry, cJSON_GetObjectItemCaseSensitive(root, "notes")) {
        loaded.notes.push_back(note_from(entry));
    }
    cJSON_Delete(root);

    lock();
    s_snapshot = std::move(loaded);
    ++s_revision;
    ++s_card_revision;
    unlock();
    return true;
}

bool parse_iso(const std::string &text, struct tm &out, bool &has_time)
{
    std::memset(&out, 0, sizeof(out));
    int year = 0, month = 0, day = 0, hour = 0, minute = 0;
    if (std::sscanf(text.c_str(), "%4d-%2d-%2d", &year, &month, &day) != 3) {
        return false;
    }
    has_time = text.size() >= 16 && text[10] == 'T' &&
               std::sscanf(text.c_str() + 11, "%2d:%2d", &hour, &minute) == 2;
    // A date-time at exactly midnight comes from the provider's date-only due dates.
    if (has_time && hour == 0 && minute == 0) {
        has_time = false;
    }
    out.tm_year = year - 1900;
    out.tm_mon = month - 1;
    out.tm_mday = day;
    out.tm_hour = has_time ? hour : 0;
    out.tm_min = has_time ? minute : 0;
    out.tm_isdst = -1;
    return true;
}

}  // namespace model
