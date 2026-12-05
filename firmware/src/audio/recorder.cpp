#include "recorder.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>

#include "app_log.h"
#include "cJSON.h"
#include "driver/gpio.h"
#include "driver/i2s_pdm.h"
#include "encoder/impl/esp_opus_enc.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_littlefs.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "net.h"
#include "sd_card.h"
#include "storage.h"

namespace {

constexpr char kTag[] = "recorder";
constexpr char kDir[] = "/data/rec";     // internal flash
constexpr char kSdDir[] = "/sd/rec";     // microSD card, when present
constexpr char kIndex[] = "rec/index.json";  // relative to storage's base

// Microphone (from muse-gadget-sdk's Sticky board): PDM on I2S0.
constexpr gpio_num_t kMicClk = GPIO_NUM_19;
constexpr gpio_num_t kMicData = GPIO_NUM_20;
constexpr gpio_num_t kMicPower = GPIO_NUM_38;

constexpr int kSampleRate = 16000;
constexpr int kFrameSamples = 320;  // 20 ms
constexpr int kBitrate = 24000;
// Dictation: the speaker is close; a fixed gain suits (user-validated).
constexpr float kDictationGain = 4.0f;
// Meetings: voices are farther away. An automatic gain aims at speech around
// -21 dBFS RMS, between x4 and x32: it rises slowly in quiet passages and
// drops quickly on loud ones, and a soft limiter prevents clipping.
constexpr float kMeetingTargetRms = 2900.0f;
constexpr float kMeetingMinGain = 4.0f;
constexpr float kMeetingMaxGain = 32.0f;
constexpr float kMeetingStartGain = 12.0f;
// Raw (before gain) frame level under which the room is considered silent:
// the gain then holds instead of chasing the background noise.
constexpr float kSilenceRawRms = 60.0f;
// Granule positions in Ogg Opus are counted at 48 kHz.
constexpr int kGranulePerFrame = kFrameSamples * 48000 / kSampleRate;
constexpr uint32_t kBytesPerSecond = kBitrate / 8 + 100;  // + Ogg overhead
constexpr size_t kReserveBytes = 512 * 1024;  // keep room for the app data
// Audio the bridge already has is removed, oldest first, to keep this much
// room for new recordings (about 40 minutes).
constexpr size_t kKeepFreeBytes = 8 * 1024 * 1024;
constexpr size_t kMaxListed = 100;
constexpr char kSequenceKey[] = "rec_seq";

SemaphoreHandle_t s_mutex = nullptr;
i2s_chan_handle_t s_mic = nullptr;
std::vector<recorder::Recording> s_list;
std::atomic<uint32_t> s_revision{0};

std::atomic<bool> s_recording{false};
std::atomic<bool> s_stop{false};
std::atomic<uint32_t> s_elapsed_ms{0};
std::atomic<int> s_level{0};
recorder::Kind s_kind = recorder::Kind::Dictation;
uint32_t s_planned_s = 0;

// ---- Ogg Opus writer ------------------------------------------------------

uint32_t s_crc_table[256];

void init_crc()
{
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t r = i << 24;
        for (int j = 0; j < 8; ++j) {
            r = (r & 0x80000000U) ? (r << 1) ^ 0x04C11DB7U : r << 1;
        }
        s_crc_table[i] = r;
    }
}

class OggWriter {
public:
    explicit OggWriter(FILE *file) : file_(file), serial_(static_cast<uint32_t>(esp_timer_get_time())) {}

    void write_headers()
    {
        uint8_t head[19] = {'O', 'p', 'u', 's', 'H', 'e', 'a', 'd', 1, 1};
        const uint16_t pre_skip = 312;
        head[10] = pre_skip & 0xFF;
        head[11] = pre_skip >> 8;
        const uint32_t rate = kSampleRate;
        std::memcpy(head + 12, &rate, 4);
        add_packet(head, sizeof(head));
        flush(0x02, 0);  // beginning of stream

        static const char vendor[] = "sticky-starter";
        uint8_t tags[8 + 4 + sizeof(vendor) - 1 + 4] = {'O', 'p', 'u', 's', 'T', 'a', 'g', 's'};
        const uint32_t vendor_length = sizeof(vendor) - 1;
        std::memcpy(tags + 8, &vendor_length, 4);
        std::memcpy(tags + 12, vendor, vendor_length);
        add_packet(tags, sizeof(tags));
        flush(0, 0);
    }

    void add_audio(const uint8_t *packet, size_t length)
    {
        granule_ += kGranulePerFrame;
        add_packet(packet, length);
        // About one page per second keeps overhead low and losses small.
        if (segment_count_ > 200 || packets_ >= 50) {
            flush(0, granule_);
        }
    }

    void finish()
    {
        flush(0x04, granule_);  // end of stream
    }

    uint32_t bytes() const { return bytes_; }

private:
    void add_packet(const uint8_t *packet, size_t length)
    {
        size_t remaining = length;
        while (true) {
            const uint8_t lace = remaining >= 255 ? 255 : static_cast<uint8_t>(remaining);
            segments_[segment_count_++] = lace;
            remaining -= lace;
            if (lace < 255) {
                break;
            }
        }
        std::memcpy(body_ + body_length_, packet, length);
        body_length_ += length;
        ++packets_;
    }

    void flush(uint8_t flags, uint64_t granule)
    {
        if (segment_count_ == 0 && flags != 0x04) {
            return;
        }
        uint8_t header[27 + 255];
        std::memcpy(header, "OggS", 4);
        header[4] = 0;
        header[5] = flags;
        std::memcpy(header + 6, &granule, 8);
        std::memcpy(header + 14, &serial_, 4);
        std::memcpy(header + 18, &sequence_, 4);
        std::memset(header + 22, 0, 4);
        header[26] = static_cast<uint8_t>(segment_count_);
        std::memcpy(header + 27, segments_, segment_count_);
        const size_t header_length = 27 + segment_count_;

        uint32_t crc = 0;
        for (size_t i = 0; i < header_length; ++i) {
            crc = (crc << 8) ^ s_crc_table[((crc >> 24) & 0xFF) ^ header[i]];
        }
        for (size_t i = 0; i < body_length_; ++i) {
            crc = (crc << 8) ^ s_crc_table[((crc >> 24) & 0xFF) ^ body_[i]];
        }
        std::memcpy(header + 22, &crc, 4);

        std::fwrite(header, 1, header_length, file_);
        std::fwrite(body_, 1, body_length_, file_);
        std::fflush(file_);
        bytes_ += header_length + body_length_;
        ++sequence_;
        segment_count_ = 0;
        body_length_ = 0;
        packets_ = 0;
    }

    FILE *file_;
    uint32_t serial_;
    uint32_t sequence_ = 0;
    uint64_t granule_ = 0;
    uint8_t segments_[255] = {};
    size_t segment_count_ = 0;
    uint8_t body_[255 * 255] = {};
    size_t body_length_ = 0;
    int packets_ = 0;
    uint32_t bytes_ = 0;
};

// ---- index ----------------------------------------------------------------

const char *kind_name(recorder::Kind kind)
{
    return kind == recorder::Kind::Meeting ? "meeting" : "dictation";
}

const char *status_name(recorder::Status status)
{
    switch (status) {
    case recorder::Status::Sent:
        return "sent";
    case recorder::Status::Transcribed:
        return "transcribed";
    case recorder::Status::Failed:
        return "failed";
    case recorder::Status::Local:
    default:
        return "local";
    }
}

void save_index()
{
    cJSON *root = cJSON_CreateArray();
    for (const recorder::Recording &item : s_list) {
        cJSON *entry = cJSON_CreateObject();
        cJSON_AddStringToObject(entry, "id", item.id.c_str());
        cJSON_AddStringToObject(entry, "kind", kind_name(item.kind));
        cJSON_AddNumberToObject(entry, "started_at", static_cast<double>(item.started_at));
        cJSON_AddNumberToObject(entry, "duration_ms", item.duration_ms);
        cJSON_AddNumberToObject(entry, "planned_s", item.planned_s);
        cJSON_AddNumberToObject(entry, "bytes", item.bytes);
        cJSON_AddStringToObject(entry, "status", status_name(item.status));
        cJSON_AddBoolToObject(entry, "sd", item.on_sd);
        cJSON_AddItemToArray(root, entry);
    }
    char *text = cJSON_PrintUnformatted(root);
    storage::write_file(kIndex, text != nullptr ? text : "[]");
    cJSON_free(text);
    cJSON_Delete(root);
}

void load_index()
{
    std::string text;
    if (!storage::read_file(kIndex, text)) {
        return;
    }
    cJSON *root = cJSON_Parse(text.c_str());
    const cJSON *entry = nullptr;
    cJSON_ArrayForEach(entry, root) {
        recorder::Recording item;
        const cJSON *value = cJSON_GetObjectItemCaseSensitive(entry, "id");
        item.id = cJSON_IsString(value) ? value->valuestring : "";
        value = cJSON_GetObjectItemCaseSensitive(entry, "kind");
        item.kind = cJSON_IsString(value) && std::strcmp(value->valuestring, "meeting") == 0
                        ? recorder::Kind::Meeting
                        : recorder::Kind::Dictation;
        value = cJSON_GetObjectItemCaseSensitive(entry, "started_at");
        item.started_at = cJSON_IsNumber(value) ? static_cast<time_t>(value->valuedouble) : 0;
        value = cJSON_GetObjectItemCaseSensitive(entry, "duration_ms");
        item.duration_ms = cJSON_IsNumber(value) ? static_cast<uint32_t>(value->valuedouble) : 0;
        value = cJSON_GetObjectItemCaseSensitive(entry, "planned_s");
        item.planned_s = cJSON_IsNumber(value) ? static_cast<uint32_t>(value->valuedouble) : 0;
        value = cJSON_GetObjectItemCaseSensitive(entry, "bytes");
        item.bytes = cJSON_IsNumber(value) ? static_cast<uint32_t>(value->valuedouble) : 0;
        value = cJSON_GetObjectItemCaseSensitive(entry, "status");
        const char *status = cJSON_IsString(value) ? value->valuestring : "local";
        item.status = std::strcmp(status, "transcribed") == 0 ? recorder::Status::Transcribed
                      : std::strcmp(status, "sent") == 0      ? recorder::Status::Sent
                      : std::strcmp(status, "failed") == 0    ? recorder::Status::Failed
                                                              : recorder::Status::Local;
        item.on_sd = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(entry, "sd"));
        if (!item.id.empty()) {
            s_list.push_back(item);
        }
    }
    cJSON_Delete(root);
}

// Deletes audio files missing from the index (left by a crash or a power cut
// during a recording).
void remove_orphans_in(const char *folder)
{
    DIR *dir = opendir(folder);
    if (dir == nullptr) {
        return;
    }
    int removed = 0;
    while (struct dirent *entry = readdir(dir)) {
        const std::string name = entry->d_name;
        if (name.size() < 6 || name.compare(name.size() - 5, 5, ".opus") != 0) {
            continue;
        }
        const std::string id = name.substr(0, name.size() - 5);
        const bool listed = std::any_of(s_list.begin(), s_list.end(),
                                        [&](const recorder::Recording &item) { return item.id == id; });
        if (!listed) {
            std::remove((std::string(folder) + "/" + name).c_str());
            ++removed;
        }
    }
    closedir(dir);
    if (removed > 0) {
        STICKY_LOGI(kTag, "recorder=cleanup folder=%s removed=%d", folder, removed);
    }
}

void remove_orphans()
{
    remove_orphans_in(kDir);
    if (sd_card::mounted()) {
        remove_orphans_in(kSdDir);
    }
}

size_t free_bytes()
{
    if (sd_card::mounted()) {
        const uint64_t free = sd_card::free_bytes();
        // Cap to what size_t holds; hours of audio either way.
        return free > kReserveBytes ? static_cast<size_t>(std::min<uint64_t>(free - kReserveBytes, SIZE_MAX)) : 0;
    }
    size_t total = 0, used = 0;
    if (esp_littlefs_info("storage", &total, &used) != ESP_OK || used + kReserveBytes >= total) {
        return 0;
    }
    return total - used - kReserveBytes;
}

// Makes room: removes the audio of recordings the bridge has, oldest first,
// and forgets the oldest entries whose audio is gone. Call with s_mutex held.
void reclaim()
{
    bool changed = false;
    for (auto item = s_list.rbegin(); item != s_list.rend() && free_bytes() < kKeepFreeBytes; ++item) {
        const bool sent = item->status == recorder::Status::Sent || item->status == recorder::Status::Transcribed;
        if (!sent || item->bytes == 0 || (item->on_sd && !sd_card::mounted())) {
            continue;
        }
        std::remove(recorder::file_path(*item).c_str());
        STICKY_LOGI(kTag, "recorder=reclaim id=%s bytes=%u", item->id.c_str(), static_cast<unsigned>(item->bytes));
        item->bytes = 0;
        changed = true;
    }
    while (s_list.size() > kMaxListed && s_list.back().bytes == 0 && s_list.back().status != recorder::Status::Local) {
        s_list.pop_back();
        changed = true;
    }
    if (changed) {
        save_index();
        ++s_revision;
    }
}

// ---- microphone -------------------------------------------------------------

esp_err_t init_mic()
{
    gpio_config_t power = {};
    power.pin_bit_mask = 1ULL << kMicPower;
    power.mode = GPIO_MODE_OUTPUT;
    ESP_RETURN_ON_ERROR(gpio_config(&power), kTag, "mic power pin");
    gpio_set_level(kMicPower, 0);

    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    channel.dma_desc_num = 6;
    channel.dma_frame_num = kFrameSamples;
    ESP_RETURN_ON_ERROR(i2s_new_channel(&channel, nullptr, &s_mic), kTag, "pdm channel");
    i2s_pdm_rx_config_t pdm = {};
    pdm.clk_cfg = I2S_PDM_RX_CLK_DEFAULT_CONFIG(kSampleRate);
    pdm.slot_cfg = I2S_PDM_RX_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO);
    pdm.gpio_cfg.clk = kMicClk;
    pdm.gpio_cfg.din = kMicData;
    return i2s_channel_init_pdm_rx_mode(s_mic, &pdm);
}

// ---- recording task ---------------------------------------------------------

// The id is the date and time. Before the clock is set, the time since boot
// would repeat after each restart: a counter kept in NVS takes its place.
std::string new_id(recorder::Kind kind)
{
    const char letter = kind == recorder::Kind::Meeting ? 'M' : 'D';
    char id[40];
    time_t now = time(nullptr);
    if (now < 1700000000) {
        const unsigned long next = std::strtoul(storage::get_setting(kSequenceKey).c_str(), nullptr, 10) + 1;
        storage::set_setting(kSequenceKey, std::to_string(next));
        std::snprintf(id, sizeof(id), "%c19700101-%06lu", letter, next % 1000000UL);
        return id;
    }
    while (true) {
        struct tm local = {};
        localtime_r(&now, &local);
        std::snprintf(id, sizeof(id), "%c%04d%02d%02d-%02d%02d%02d", letter, local.tm_year + 1900, local.tm_mon + 1,
                      local.tm_mday, local.tm_hour, local.tm_min, local.tm_sec);
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        const bool taken = std::any_of(s_list.begin(), s_list.end(),
                                       [&](const recorder::Recording &item) { return item.id == id; });
        xSemaphoreGive(s_mutex);
        if (!taken) {
            return id;
        }
        ++now;  // same second as an earlier recording (clock stepped back)
    }
}

struct Job {
    recorder::Kind kind;
    uint32_t planned_s;
    std::string id;
    time_t started_at;
    bool on_sd;
};

void record_task(void *arg)
{
    Job *job = static_cast<Job *>(arg);
    const std::string path = std::string(job->on_sd ? kSdDir : kDir) + "/" + job->id + ".opus";
    FILE *file = std::fopen(path.c_str(), "wb");

    esp_opus_enc_config_t config = ESP_OPUS_ENC_CONFIG_DEFAULT();
    config.sample_rate = kSampleRate;
    config.channel = 1;
    config.bitrate = kBitrate;
    config.frame_duration = ESP_OPUS_ENC_FRAME_DURATION_20_MS;
    config.application_mode = ESP_OPUS_ENC_APPLICATION_VOIP;
    config.complexity = 3;
    config.enable_vbr = true;
    void *encoder = nullptr;
    const bool encoder_ok = esp_opus_enc_open(&config, sizeof(config), &encoder) == ESP_AUDIO_ERR_OK;

    auto *writer = new OggWriter(file);  // ~65 KB, heap (PSRAM)
    int16_t *pcm = static_cast<int16_t *>(heap_caps_malloc(kFrameSamples * 2, MALLOC_CAP_DEFAULT));
    uint8_t *packet = static_cast<uint8_t *>(heap_caps_malloc(1500, MALLOC_CAP_DEFAULT));

    int in_size = 0;
    int out_size = 0;
    if (encoder_ok) {
        esp_opus_enc_get_frame_size(encoder, &in_size, &out_size);
        STICKY_LOGI(kTag, "opus=ready in_bytes=%d out_bytes=%d free_stack=%u", in_size, out_size,
                    static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
    }
    if (file == nullptr || !encoder_ok || pcm == nullptr || packet == nullptr || in_size != kFrameSamples * 2) {
        STICKY_LOGE(kTag, "record=start result=failed file=%d encoder=%d", file != nullptr, encoder_ok);
    } else {
        writer->write_headers();
        gpio_set_level(kMicPower, 1);
        vTaskDelay(pdMS_TO_TICKS(10));
        i2s_channel_enable(s_mic);
        STICKY_LOGI(kTag, "record=start id=%s kind=%s planned_s=%u", job->id.c_str(), kind_name(job->kind),
                    static_cast<unsigned>(job->planned_s));

        const int64_t started_us = esp_timer_get_time();
        float gain = job->kind == recorder::Kind::Meeting ? kMeetingStartGain : kDictationGain;
        uint32_t next_gain_log_ms = 10000;
        int skip_frames = 5;  // the mic needs ~100 ms to settle
        while (!s_stop.load()) {
            size_t read = 0;
            if (i2s_channel_read(s_mic, pcm, kFrameSamples * 2, &read, 1000) != ESP_OK || read == 0) {
                continue;
            }
            if (skip_frames > 0) {
                --skip_frames;
                continue;
            }
            int64_t raw_energy = 0;
            for (int i = 0; i < kFrameSamples; ++i) {
                raw_energy += static_cast<int64_t>(pcm[i]) * pcm[i];
            }
            const float raw_rms = std::sqrt(static_cast<float>(raw_energy) / kFrameSamples);
            if (job->kind == recorder::Kind::Meeting && raw_rms > kSilenceRawRms) {
                const float wanted = std::clamp(kMeetingTargetRms / std::max(raw_rms, 1.0f), kMeetingMinGain,
                                                kMeetingMaxGain);
                // Fast down (about 60 ms), slow up (about 3 s).
                gain += (wanted - gain) * (wanted < gain ? 0.3f : 0.007f);
            }
            int64_t energy = 0;
            for (int i = 0; i < kFrameSamples; ++i) {
                float v = pcm[i] * gain;
                // Soft limiter above -6 dBFS.
                if (v > 16384.0f) {
                    v = 16384.0f + (v - 16384.0f) / (1.0f + (v - 16384.0f) / 16384.0f);
                } else if (v < -16384.0f) {
                    v = -16384.0f + (v + 16384.0f) / (1.0f - (v + 16384.0f) / 16384.0f);
                }
                const int32_t clipped = std::clamp<int32_t>(static_cast<int32_t>(v), -32768, 32767);
                pcm[i] = static_cast<int16_t>(clipped);
                energy += static_cast<int64_t>(clipped) * clipped;
            }
            const float rms = std::sqrt(static_cast<float>(energy) / kFrameSamples);
            s_level.store(std::min(100, static_cast<int>(rms * 100 / 8000)));

            esp_audio_enc_in_frame_t in = {};
            in.buffer = reinterpret_cast<uint8_t *>(pcm);
            in.len = kFrameSamples * 2;
            esp_audio_enc_out_frame_t out = {};
            out.buffer = packet;
            out.len = 1500;
            if (esp_opus_enc_process(encoder, &in, &out) == ESP_AUDIO_ERR_OK && out.encoded_bytes > 0) {
                writer->add_audio(packet, out.encoded_bytes);
            }

            const uint32_t elapsed = static_cast<uint32_t>((esp_timer_get_time() - started_us) / 1000);
            s_elapsed_ms.store(elapsed);
            if (job->kind == recorder::Kind::Meeting && elapsed >= next_gain_log_ms) {
                next_gain_log_ms += 10000;
                STICKY_LOGI(kTag, "record=level gain=%.1f raw_rms=%.0f out_rms=%.0f", gain, raw_rms, rms);
            }
            if (job->planned_s > 0 && elapsed >= job->planned_s * 1000U) {
                STICKY_LOGI(kTag, "record=auto_stop reason=planned_duration");
                break;
            }
            if ((elapsed % 5000) < 20 && free_bytes() < 64 * 1024) {
                STICKY_LOGW(kTag, "record=auto_stop reason=storage_full");
                break;
            }
        }
        i2s_channel_disable(s_mic);
        gpio_set_level(kMicPower, 0);
        writer->finish();
    }

    const uint32_t bytes = writer->bytes();
    delete writer;
    heap_caps_free(pcm);
    heap_caps_free(packet);
    if (encoder != nullptr) {
        esp_opus_enc_close(encoder);
    }
    if (file != nullptr) {
        std::fclose(file);
    }

    const uint32_t duration = s_elapsed_ms.load();
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (file != nullptr && duration >= 700) {
        recorder::Recording item;
        item.id = job->id;
        item.kind = job->kind;
        item.started_at = job->started_at;
        item.duration_ms = duration;
        item.planned_s = job->planned_s;
        item.bytes = bytes;
        item.on_sd = job->on_sd;
        s_list.insert(s_list.begin(), item);
        save_index();
        ++s_revision;
        STICKY_LOGI(kTag, "record=saved id=%s duration_ms=%u bytes=%u", job->id.c_str(),
                    static_cast<unsigned>(duration), static_cast<unsigned>(bytes));
        net::request_sync();  // sends it at once if the network is there
    } else {
        // Too short to be meant (or failed): drop it.
        std::remove(path.c_str());
        STICKY_LOGI(kTag, "record=discarded id=%s duration_ms=%u", job->id.c_str(), static_cast<unsigned>(duration));
    }
    xSemaphoreGive(s_mutex);

    delete job;
    s_level.store(0);
    s_recording.store(false);
    vTaskDelete(nullptr);
}

}  // namespace

namespace recorder {

esp_err_t init()
{
    app_log_register_tag(kTag);
    s_mutex = xSemaphoreCreateMutex();
    init_crc();
    mkdir(kDir, 0775);
    if (sd_card::mounted()) {
        mkdir(kSdDir, 0775);
    }
    load_index();
    remove_orphans();
    reclaim();
    const esp_err_t result = init_mic();
    STICKY_LOGI(kTag, "recorder=ready recordings=%u free_s=%u mic=%s", static_cast<unsigned>(s_list.size()),
                static_cast<unsigned>(free_seconds()), esp_err_to_name(result));
    return result;
}

esp_err_t start(Kind kind, uint32_t planned_s)
{
    if (s_mic == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    bool expected = false;
    if (!s_recording.compare_exchange_strong(expected, true)) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    reclaim();
    xSemaphoreGive(s_mutex);
    if (free_bytes() < 64 * 1024) {
        s_recording.store(false);
        return ESP_ERR_NO_MEM;
    }
    s_stop.store(false);
    s_elapsed_ms.store(0);
    s_kind = kind;
    s_planned_s = planned_s;
    Job *job = new Job{kind, planned_s, new_id(kind), time(nullptr), sd_card::mounted()};
    if (xTaskCreatePinnedToCore(record_task, "recorder", 32768, job, 5, nullptr, 1) != pdPASS) {
        delete job;
        s_recording.store(false);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void stop()
{
    s_stop.store(true);
}

State state()
{
    State value;
    value.recording = s_recording.load();
    value.kind = s_kind;
    value.elapsed_ms = s_elapsed_ms.load();
    value.planned_s = s_planned_s;
    value.level = s_level.load();
    return value;
}

std::vector<Recording> list(Kind kind)
{
    std::vector<Recording> result;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    for (const Recording &item : s_list) {
        if (item.kind == kind) {
            result.push_back(item);
        }
    }
    xSemaphoreGive(s_mutex);
    return result;
}

std::string file_path(const Recording &recording)
{
    return std::string(recording.on_sd ? kSdDir : kDir) + "/" + recording.id + ".opus";
}

bool to_send(const Recording &recording)
{
    return recording.status == Status::Local && (!recording.on_sd || sd_card::mounted());
}

bool using_sd()
{
    return sd_card::mounted();
}

void set_status(const std::string &id, Status status)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    for (Recording &item : s_list) {
        if (item.id == id && item.status != status) {
            item.status = status;
            save_index();
            ++s_revision;
        }
    }
    if (status == Status::Sent) {
        reclaim();
    }
    xSemaphoreGive(s_mutex);
}

uint32_t free_seconds()
{
    return static_cast<uint32_t>(free_bytes() / kBytesPerSecond);
}

uint32_t revision()
{
    return s_revision.load();
}

}  // namespace recorder
