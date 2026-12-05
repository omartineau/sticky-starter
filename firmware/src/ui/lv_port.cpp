#include "lv_port.h"

#include <cstring>

#include "app_log.h"
#include "canvas.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sticky_display.h"
#include "sticky_touch.h"

namespace {

constexpr char kTag[] = "lv_port";
using lv_port::kHeight;
using lv_port::kWidth;

// Portrait orientation of the glass. Flip to Deg90CounterClockwise if the
// picture comes out upside down for the way the device is held.
// Two orientations, 180 degrees apart: the interface, read with the device
// held one way up, and the badge (business card), read when it hangs from its
// ring, which sits at the other end.
constexpr CanvasRotation kInterfaceRotation = CanvasRotation::Deg90CounterClockwise;
constexpr CanvasRotation kBadgeRotation = CanvasRotation::Deg90Clockwise;
CanvasRotation s_rotation = kInterfaceRotation;

// A cleaning refresh waits until the user has stopped interacting this long.
constexpr int64_t kSettleUs = 5 * 1000 * 1000;
// Never chain fast refreshes faster than this.
constexpr int64_t kMinFastGapUs = 250 * 1000;
// Fast refreshes leave ghosts. The frame that follows this many of them, or
// this much time, is pushed with the flashing refresh that cleans the glass.
constexpr int kFastBeforeCleanup = 60;
constexpr int64_t kCleanupEveryUs = 60LL * 60 * 1000 * 1000;

lv_display_t *s_display = nullptr;
uint8_t *s_frame = nullptr;  // L8, kWidth x kHeight
Canvas *s_canvas = nullptr;

bool s_frame_pending = false;  // a rendered frame not yet on the glass
bool s_force_clean = true;     // next push must be a cleaning refresh
int s_fast_since_clean = 0;
int64_t s_last_clean_us = 0;
int64_t s_last_interaction_us = 0;
int64_t s_last_fast_us = 0;

// Pending tap for the LVGL pointer: pressed on one read, released on the next.
bool s_tap_pressed = false;
int32_t s_tap_x = 0;
int32_t s_tap_y = 0;

// The dotted tone: single black dots in staggered rows, one pixel in eight.
inline bool dot_at(int x, int y)
{
    return (y & 1) == 0 && ((x + y) & 3) == 0;
}

// The glass only shows black and white. A pixel of exactly lv_port::kDotted
// takes the dot pattern; anything else, smoothed text edges included, goes to
// the nearer of black and white.
inline bool is_black(uint8_t luminance, int x, int y)
{
    if (luminance == lv_port::kDotted) {
        return dot_at(x, y);
    }
    return luminance < 128;
}

// Converts the portrait L8 frame into the physical 2-bit framebuffer, using
// only its black (0) and white (3) values.
void convert_frame()
{
    uint8_t *physical = s_canvas->data();
    const size_t stride = s_canvas->stride();
    const int physical_width = kHeight;  // 800
    std::memset(physical, 0xFF, stride * kWidth);
    for (int32_t y = 0; y < kHeight; ++y) {
        const uint8_t *row = s_frame + y * kWidth;
        for (int32_t x = 0; x < kWidth; ++x) {
            if (!is_black(row[x], x, y)) {
                continue;  // already white
            }
            int px;
            int py;
            if (s_rotation == CanvasRotation::Deg90Clockwise) {
                px = physical_width - 1 - y;
                py = x;
            } else {
                px = y;
                py = kWidth - 1 - x;
            }
            physical[py * stride + px / 4] &= static_cast<uint8_t>(~(0x03 << ((3 - (px & 3)) * 2)));
        }
    }
}

void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *)
{
    if (lv_display_flush_is_last(display)) {
        s_frame_pending = true;
    }
    lv_display_flush_ready(display);
}

void touch_read_cb(lv_indev_t *, lv_indev_data_t *data)
{
    if (s_tap_pressed) {
        // Second read after a tap: release at the same point -> LVGL click.
        data->point.x = s_tap_x;
        data->point.y = s_tap_y;
        data->state = LV_INDEV_STATE_RELEASED;
        s_tap_pressed = false;
        return;
    }
    StickyTouchPress press;
    if (sticky_touch_take_press(press)) {
        int logical_x = 0;
        int logical_y = 0;
        s_canvas->physical_to_logical(press.x, press.y, logical_x, logical_y);
        s_tap_x = logical_x;
        s_tap_y = logical_y;
        s_tap_pressed = true;
        data->point.x = s_tap_x;
        data->point.y = s_tap_y;
        data->state = LV_INDEV_STATE_PRESSED;
        lv_port::note_interaction();
        STICKY_LOGI(kTag, "touch=tap x=%d y=%d", logical_x, logical_y);
        return;
    }
    data->point.x = s_tap_x;
    data->point.y = s_tap_y;
    data->state = LV_INDEV_STATE_RELEASED;
}

uint32_t tick_ms()
{
    return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}

int s_failed_pushes = 0;

// Returns false when the panel did not take the frame.
bool push_frame(bool clean)
{
    convert_frame();
    const int64_t started = esp_timer_get_time();
    const esp_err_t result = clean ? sticky_display_refresh_monochrome() : sticky_display_refresh_partial();
    STICKY_LOGI(kTag, "refresh=%s elapsed_ms=%lld result=%s", clean ? "clean" : "fast",
                static_cast<long long>((esp_timer_get_time() - started) / 1000), esp_err_to_name(result));
    return result == ESP_OK;
}

// The glass still shows the old picture: keep the frame pending, a few
// times, rather than wait for the next change on screen.
void retry_frame(bool clean)
{
    if (++s_failed_pushes > 3) {
        s_failed_pushes = 0;
        return;
    }
    s_frame_pending = true;
    s_force_clean = s_force_clean || clean;
}

}  // namespace

namespace lv_port {

esp_err_t init()
{
    app_log_register_tag(kTag);
    s_canvas = sticky_display_canvas();
    if (s_canvas == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    s_canvas->set_rotation(s_rotation);
    sticky_touch_set_swipe_down_x_decreasing(s_rotation == CanvasRotation::Deg90Clockwise);

    const size_t frame_size = static_cast<size_t>(kWidth) * kHeight;
    s_frame = static_cast<uint8_t *>(heap_caps_malloc(frame_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (s_frame == nullptr) {
        return ESP_ERR_NO_MEM;
    }

    lv_init();
    lv_tick_set_cb(tick_ms);

    s_display = lv_display_create(kWidth, kHeight);
    lv_display_set_color_format(s_display, LV_COLOR_FORMAT_L8);
    lv_display_set_buffers(s_display, s_frame, nullptr, frame_size, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(s_display, flush_cb);

    lv_indev_t *touch = lv_indev_create();
    lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(touch, touch_read_cb);

    STICKY_LOGI(kTag, "lvgl=ready size=%dx%d format=L8", static_cast<int>(kWidth), static_cast<int>(kHeight));
    return ESP_OK;
}

void tick()
{
    lv_timer_handler();

    if (!s_frame_pending) {
        return;
    }
    const int64_t now = esp_timer_get_time();
    const bool interacting = now - s_last_interaction_us < kSettleUs;
    const bool ghosted =
        s_fast_since_clean >= kFastBeforeCleanup || (s_fast_since_clean > 0 && now - s_last_clean_us >= kCleanupEveryUs);
    if (s_force_clean || (ghosted && !interacting)) {
        s_frame_pending = false;
        s_force_clean = false;
        s_fast_since_clean = 0;
        s_last_clean_us = now;
        if (push_frame(true)) {
            s_failed_pushes = 0;
        } else {
            retry_frame(true);
        }
    } else if (now - s_last_fast_us >= kMinFastGapUs) {
        s_frame_pending = false;
        s_last_fast_us = now;
        ++s_fast_since_clean;
        if (push_frame(false)) {
            s_failed_pushes = 0;
        } else {
            retry_frame(false);
        }
    }
}

void request_clean_refresh()
{
    s_force_clean = true;
}

bool take_swipe(int32_t &start_x, int32_t &start_y, int32_t &end_x, int32_t &end_y)
{
    StickyTouchInteraction path;
    if (s_canvas == nullptr || !sticky_touch_take_interaction(path)) {
        return false;
    }
    int x = 0;
    int y = 0;
    s_canvas->physical_to_logical(path.start_x, path.start_y, x, y);
    start_x = x;
    start_y = y;
    s_canvas->physical_to_logical(path.end_x, path.end_y, x, y);
    end_x = x;
    end_y = y;
    STICKY_LOGI(kTag, "touch=path from=%d,%d to=%d,%d", static_cast<int>(start_x), static_cast<int>(start_y),
                static_cast<int>(end_x), static_cast<int>(end_y));
    return true;
}

void set_badge_orientation(bool badge)
{
    const CanvasRotation wanted = badge ? kBadgeRotation : kInterfaceRotation;
    if (wanted == s_rotation || s_canvas == nullptr) {
        return;
    }
    s_rotation = wanted;
    s_canvas->set_rotation(wanted);
    sticky_touch_set_swipe_down_x_decreasing(wanted == CanvasRotation::Deg90Clockwise);
    lv_obj_invalidate(lv_screen_active());
    lv_obj_invalidate(lv_layer_top());
    request_clean_refresh();  // the whole glass changes
}

void note_interaction()
{
    s_last_interaction_us = esp_timer_get_time();
}

int64_t last_interaction_us()
{
    return s_last_interaction_us;
}

void flush_now()
{
    // Render what changed, then push it, waiting out the fast-refresh gap.
    lv_refr_now(s_display);
    for (int i = 0; i < 40 && s_frame_pending; ++i) {
        tick();
        if (s_frame_pending) {
            vTaskDelay(pdMS_TO_TICKS(25));
        }
    }
}

}  // namespace lv_port
