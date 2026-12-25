#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/usb_serial_jtag.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "Idle_Screen.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "Audio_Player.h"
#include "Clip_Library.h"
#include "Control.h"
#include "MJPEG_Player.h"
#include "Media_Store.h"
#include "RGB.h"
#include "ST7789.h"
#include "Upload_Mode.h"

static const char *TAG = "MAIN";

// Delay between a play request and the shared A/V start time
#define PLAYBACK_START_LEAD_US (150 * 1000)

// RGB colour cycle step during playback
#define RGB_COLOR_STEP_MS 30
#define RGB_BRIGHTNESS    192

// A new (OTA) firmware that runs this long without a network is kept anyway
#define FW_CONFIRM_US (60LL * 1000 * 1000)

typedef enum {
    EVT_PLAY,       // Zigbee ON, web page or console 'p'
    EVT_STOP,       // Zigbee OFF, clip number 0, web page or console 's'
    EVT_PLAY_TOGGLE,    // BOOT pressed briefly (Wi-Fi only variant): play, or stop what plays
    EVT_NET_SCREEN,     // Wi-Fi only variant: the text about the network changed
    EVT_BLINK_JOINED,
    EVT_BLINK_REJOINED,
    EVT_UPLOAD_MODE,    // Zigbee upload mode switch ON
    EVT_FW_CONFIRM,     // new firmware ran long enough: keep it
    EVT_LED_ON,         // Zigbee LED switch: colour cycle during playback on/off
    EVT_LED_OFF,
    EVT_LED_TOGGLE,     // console 'r'
    EVT_MUTE_ON,        // Zigbee mute switch
    EVT_MUTE_OFF,
    EVT_MUTE_TOGGLE,    // console 'q'
    EVT_VOLUME,         // arg = 0-100 (Zigbee endpoint 14 or console 0-9/f)
    EVT_PLAY_CLIP,      // arg = clip index, 0-based (Zigbee endpoint 15)
    EVT_SHUFFLE,        // arg = 1 random, 0 sequential, -1 toggle (Zigbee endpoint 16 or console 'm')
    EVT_IDENTIFY_ON,    // Zigbee Identify: blink white until it ends
    EVT_IDENTIFY_OFF,
    EVT_BTN_UPLOAD_ARMED,   // BOOT held 3 s: release now for upload mode (LED blue)
    EVT_BTN_RESET_ARMED,    // BOOT held 10 s: release now for a Zigbee reset (LED red)
    EVT_FACTORY_RESET,      // BOOT released after 10 s
    EVT_COUNTDOWN_ON,   // Zigbee countdown switch: idle screen on/off
    EVT_COUNTDOWN_OFF,
    EVT_COUNTDOWN_TOGGLE,   // console 'c'
    EVT_TIME_SYNCED,    // clock set from the coordinator: idle screen can show
    EVT_COUNTDOWN_FROM,     // arg = hour 0-23 (Zigbee endpoint 18)
    EVT_COUNTDOWN_UNTIL,    // arg = hour 0-24 (Zigbee endpoint 19)
    EVT_ROTATE_ON,      // Zigbee rotate switch: picture upside down or not
    EVT_ROTATE_OFF,
    EVT_ROTATE_TOGGLE,  // console 'o'
    EVT_SECOND_DAY_ON,  // Zigbee second Christmas day switch: animation on 26 December too
    EVT_SECOND_DAY_OFF,
    EVT_SECOND_DAY_TOGGLE,  // console 'x'
    EVT_TIMER,          // Wi-Fi only variant: arg = 1 play a random clip now and then, 0 don't
    // Debug console: SD clip library round trip without Wi-Fi
    EVT_LIB_LIST,
    EVT_LIB_EXPORT,
    EVT_LIB_ACTIVATE,
} app_event_t;

typedef struct {
    app_event_t type;
    int arg;
} app_msg_t;

// All requests go through this queue to the playback task, which is the only
// task that touches the players and the RGB LED. Created before Zigbee starts,
// so an ON that arrives while media is still loading waits instead of being lost.
static QueueHandle_t s_events;

// Clip selection, persisted in NVS so it survives reboots
#define NVS_NAMESPACE "bruce"
typedef enum { PLAY_RANDOM = 0, PLAY_SEQUENTIAL = 1 } play_mode_t;
static play_mode_t s_play_mode = PLAY_RANDOM;
static int s_next_clip;      // sequential mode
static int s_last_clip = -1; // random mode: avoid repeating
static bool s_led_enabled = true;   // colour cycle during playback (status blinks always show)
static bool s_muted = false;        // audio muted (clips still play silently)
static uint8_t s_volume = 100;      // percent
static int s_requested_clip = -1;   // EVT_PLAY_CLIP that arrived during playback

static bool post_event_arg(app_event_t evt, int arg)
{
    app_msg_t msg = { .type = evt, .arg = arg };
    if (xQueueSend(s_events, &msg, 0) != pdTRUE) {
        ESP_LOGW(TAG, "Event queue full, dropped event %d", evt);
        return false;
    }
    return true;
}
static bool s_identify = false;     // Zigbee Identify running: blink white when idle
static bool s_countdown = true;     // Christmas countdown on the idle screen
static bool s_second_day = false;   // Christmas animation on 26 December (second Christmas day) too
static bool s_rotated = false;      // picture turned 180 degrees (ornament hung the other way round)

// Idle screen: shown from hour s_idle_from until hour s_idle_until local time
// (Zigbee endpoints 18/19, saved), re-checked every minute (new day, night).
#define IDLE_SCREEN_FROM_H  7    // defaults
#define IDLE_SCREEN_UNTIL_H 23
#define IDLE_CHECK_MS       (60 * 1000)
static uint8_t s_idle_from = IDLE_SCREEN_FROM_H;    // 0-23
static uint8_t s_idle_until = IDLE_SCREEN_UNTIL_H;  // 0-24
static int s_screen_day = -1;       // day the idle screen shows, -1 = screen off
static int s_screen_frame = -1;     // Christmas animation frame it shows, -1 = still picture
// Timer (Wi-Fi only variant): a random clip, a random time after the last one.
// Only inside the countdown hours, so it is quiet at night.
#define TIMER_MIN_S (15 * 60)
#define TIMER_MAX_S (60 * 60)
#define PLAY_PICK   (-1)    // run_playback(): pick a clip in the chosen order
#define PLAY_RANDOM_CLIP (-2)   // ... or always a random one
static bool s_timer = false;
static int64_t s_timer_due;         // esp_timer time of the next clip
static int s_net_screen = 0;        // network text on the screen instead (wifi_screen_t id), 0 = none

static bool post_event(app_event_t evt)
{
    return post_event_arg(evt, 0);
}

static void blink(uint8_t r, uint8_t g, uint8_t b, int times, int ms)
{
    for (int i = 0; i < times; i++) {
        Set_RGB(r, g, b);
        vTaskDelay(pdMS_TO_TICKS(ms));
        RGB_Off();
        vTaskDelay(pdMS_TO_TICKS(ms));
    }
}

static void stop_players(void)
{
    mjpeg_player_stop();
    audio_player_stop();
}

/** Upload mode requested over Zigbee or Wi-Fi: report both switches OFF, then restart into it. */
static void enter_upload_mode(void)
{
    ESP_LOGI(TAG, CONTROL_NAME ": upload mode");
    control_set_on_off(false);
    control_set_upload_switch(false);
    vTaskDelay(pdMS_TO_TICKS(1000));   // let the reports (or the HTTP response) go out
    upload_mode_request_restart();
}

static void load_selection(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) == ESP_OK) {
        uint8_t mode = PLAY_RANDOM, led = 1, mute = 0, vol = 100, idle = 1, rot = 0, day2 = 0;
        uint8_t idle_from = IDLE_SCREEN_FROM_H, idle_until = IDLE_SCREEN_UNTIL_H;
        uint16_t next = 0;
        nvs_get_u8(h, "mode", &mode);
        nvs_get_u16(h, "next", &next);
        nvs_get_u8(h, "led", &led);
        nvs_get_u8(h, "mute", &mute);
        nvs_get_u8(h, "vol", &vol);
        nvs_get_u8(h, "idle", &idle);
        nvs_get_u8(h, "idle_from", &idle_from);
        nvs_get_u8(h, "idle_until", &idle_until);
        nvs_get_u8(h, "rot", &rot);
        nvs_get_u8(h, "xmas2", &day2);
#if CONFIG_BRUCE_CONTROL_WIFI
        uint8_t timer = 0;
        nvs_get_u8(h, "timer", &timer);
        s_timer = timer != 0;
#endif
        nvs_close(h);
        s_rotated = rot != 0;
        s_second_day = day2 != 0;
        s_idle_from = idle_from > 23 ? IDLE_SCREEN_FROM_H : idle_from;
        s_idle_until = idle_until > 24 ? IDLE_SCREEN_UNTIL_H : idle_until;
        s_volume = vol > 100 ? 100 : vol;
        s_countdown = idle != 0;
        s_play_mode = mode == PLAY_SEQUENTIAL ? PLAY_SEQUENTIAL : PLAY_RANDOM;
        s_next_clip = next;
        s_led_enabled = led != 0;
        s_muted = mute != 0;
    }
}

static void save_selection(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "mode", s_play_mode);
        nvs_set_u16(h, "next", s_next_clip);
        nvs_set_u8(h, "led", s_led_enabled);
        nvs_set_u8(h, "mute", s_muted);
        nvs_set_u8(h, "vol", s_volume);
        nvs_set_u8(h, "idle", s_countdown);
        nvs_set_u8(h, "idle_from", s_idle_from);
        nvs_set_u8(h, "idle_until", s_idle_until);
        nvs_set_u8(h, "rot", s_rotated);
        nvs_set_u8(h, "xmas2", s_second_day);
#if CONFIG_BRUCE_CONTROL_WIFI
        nvs_set_u8(h, "timer", s_timer);
#endif
        nvs_commit(h);
        nvs_close(h);
    }
}

/** LED switch events (playback task only). Saves the setting; the console toggle also reports it to Zigbee. */
static void led_event(app_event_t evt)
{
    bool on = evt == EVT_LED_TOGGLE ? !s_led_enabled : evt == EVT_LED_ON;
    if (evt == EVT_LED_TOGGLE) {
        control_set_led_switch(on);
    }
    if (on != s_led_enabled) {
        s_led_enabled = on;
        save_selection();
    }
    if (!on) {
        RGB_Off();
    }
    ESP_LOGI(TAG, "LED during playback %s", on ? "on" : "off");
}

/** Mute switch events (playback task only), like led_event(). */
static void mute_event(app_event_t evt)
{
    bool on = evt == EVT_MUTE_TOGGLE ? !s_muted : evt == EVT_MUTE_ON;
    if (evt == EVT_MUTE_TOGGLE) {
        control_set_mute_switch(on);
    }
    if (on != s_muted) {
        s_muted = on;
        save_selection();
    }
    audio_player_set_mute(on);
    ESP_LOGI(TAG, "Audio %s", on ? "muted" : "unmuted");
}

/** Volume events (playback task only): apply, save and report (console changes reach Zigbee too). */
static void volume_event(int percent)
{
    s_volume = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    audio_player_set_volume(s_volume);
    save_selection();
    control_set_volume(s_volume);
    ESP_LOGI(TAG, "Volume %u %%", s_volume);
}

/** Shuffle events (playback task only): 1 random, 0 sequential, -1 toggle. */
static void shuffle_event(int arg)
{
    bool random = arg < 0 ? s_play_mode != PLAY_RANDOM : arg != 0;
    s_play_mode = random ? PLAY_RANDOM : PLAY_SEQUENTIAL;
    save_selection();
    control_set_shuffle_switch(random);
    ESP_LOGI(TAG, "Play mode %s", random ? "random" : "sequential");
}

/** Forget the Zigbee pairing (or the Wi-Fi network) and restart; clips and settings stay. Does not return. */
static void factory_reset(void)
{
    ESP_LOGW(TAG, CONTROL_NAME " reset: the ornament must be set up again");
    control_set_on_off(false);
    // A firmware still on trial would be rolled back by the restart below
    firmware_confirm();
    Set_RGB(255, 0, 0);
    vTaskDelay(pdMS_TO_TICKS(500));
    control_factory_reset();
}

/** Switch the idle screen off (before a clip, the SD card, or when it is disabled). */
static void idle_screen_off(void)
{
    if (s_screen_day >= 0 || s_net_screen) {
        idle_screen_hide();
        s_screen_day = -1;
        s_net_screen = 0;
    }
}

/**
 * True if @p hour is inside the countdown hours: from <= hour < until, past
 * midnight when from > until, all day when they are equal.
 */
static bool idle_screen_hour(int hour)
{
    if (s_idle_from == s_idle_until) {
        return true;
    }
    if (s_idle_from < s_idle_until) {
        return hour >= s_idle_from && hour < s_idle_until;
    }
    return hour >= s_idle_from || hour < s_idle_until;
}

/** Show, redraw (new day) or hide the idle countdown as needed (playback task only). */
static void update_idle_screen(void)
{
#if CONFIG_BRUCE_CONTROL_WIFI
    wifi_screen_t net;
    if (wifi_control_get_screen(&net)) {   // first how to reach the ornament, then the countdown
        if (net.id != s_net_screen && idle_screen_show_text(net.title, net.line) == ESP_OK) {
            s_net_screen = net.id;
            s_screen_day = -1;
        }
        return;
    }
    if (s_net_screen) {
        idle_screen_off();
    }
#endif
    struct tm t;
    bool want = s_countdown && control_get_local_time(&t) && idle_screen_hour(t.tm_hour);
    if (!want) {
        idle_screen_off();
        return;
    }
    int day = t.tm_year * 400 + t.tm_yday;
    // On Christmas Day (and the 26th, if switched on) the screen animates: a new
    // frame every IDLE_SCREEN_FRAME_MS
    int frame = idle_screen_is_christmas(&t, s_second_day)
              ? (int)(esp_timer_get_time() / 1000 / IDLE_SCREEN_FRAME_MS % IDLE_SCREEN_FRAMES) : -1;
    if ((day != s_screen_day || frame != s_screen_frame) && idle_screen_show(&t, frame) == ESP_OK) {
        s_screen_day = day;   // on failure (no memory) it tries again at the next check
        s_screen_frame = frame;
    }
}

/** True while the idle screen shows the Christmas animation. */
static bool idle_screen_animating(void)
{
    return s_screen_day >= 0 && s_screen_frame >= 0;
}

/** Countdown switch events (playback task only), like led_event(). */
static void countdown_event(app_event_t evt)
{
    bool on = evt == EVT_COUNTDOWN_TOGGLE ? !s_countdown : evt == EVT_COUNTDOWN_ON;
    if (evt == EVT_COUNTDOWN_TOGGLE) {
        control_set_countdown_switch(on);
    }
    if (on != s_countdown) {
        s_countdown = on;
        save_selection();
    }
    ESP_LOGI(TAG, "Countdown on the idle screen %s", on ? "on" : "off");
}

/** Second Christmas day switch events (playback task only), like led_event(). */
static void second_day_event(app_event_t evt)
{
    bool on = evt == EVT_SECOND_DAY_TOGGLE ? !s_second_day : evt == EVT_SECOND_DAY_ON;
    if (evt == EVT_SECOND_DAY_TOGGLE) {
        control_set_second_day_switch(on);
    }
    if (on != s_second_day) {
        s_second_day = on;
        save_selection();
    }
    ESP_LOGI(TAG, "Christmas animation on 26 December %s", on ? "on" : "off");
}

/**
 * Rotate switch events (playback task only), like led_event(). @p apply is
 * false while a clip plays: the panel is turned after the clip, so MADCTL never
 * goes out while the MJPEG task draws.
 */
static void rotate_event(app_event_t evt, bool apply)
{
    bool on = evt == EVT_ROTATE_TOGGLE ? !s_rotated : evt == EVT_ROTATE_ON;
    if (evt == EVT_ROTATE_TOGGLE) {
        control_set_rotate_switch(on);
    }
    if (on != s_rotated) {
        s_rotated = on;
        save_selection();
    }
    if (apply) {
        idle_screen_off();   // the update after the event draws it again, turned
        LCD_Set_Rotated(s_rotated);
    }
    ESP_LOGI(TAG, "Picture %s%s", on ? "upside down" : "upright", apply ? "" : " (after the clip)");
}

/** Countdown hour events (playback task only): save; the next update shows or hides the screen. */
static void countdown_hour_event(app_event_t evt, int hour)
{
    if (evt == EVT_COUNTDOWN_UNTIL) {
        s_idle_until = hour < 0 ? 0 : hour > 24 ? 24 : hour;
    } else {
        s_idle_from = hour < 0 ? 0 : hour > 23 ? 23 : hour;
    }
    save_selection();
    control_set_countdown_hours(s_idle_from, s_idle_until);   // report the clamped values
    ESP_LOGI(TAG, "Countdown hours %02u:00-%02u:00%s", s_idle_from, s_idle_until,
             s_idle_from == s_idle_until ? " (all day)" : "");
}

/** Choose when the timer plays the next clip. */
static void timer_arm(void)
{
    if (s_timer) {
        uint32_t s = TIMER_MIN_S + esp_random() % (TIMER_MAX_S - TIMER_MIN_S + 1);
        s_timer_due = esp_timer_get_time() + s * 1000000LL;
        ESP_LOGI(TAG, "Timer: next clip in %u min", (unsigned)(s / 60));
    }
}

/** Timer setting (playback task only): save it and start counting. */
static void timer_event(bool on)
{
    if (on != s_timer) {
        s_timer = on;
        save_selection();
        timer_arm();
    }
    ESP_LOGI(TAG, "Timer %s", on ? "on" : "off");
}

/** True when the timer should play a clip now. Outside the hours it skips this turn. */
static bool timer_due(void)
{
    if (!s_timer || esp_timer_get_time() < s_timer_due) {
        return false;
    }
    struct tm t;
    if (media_store_count() == 0 || (control_get_local_time(&t) && !idle_screen_hour(t.tm_hour))) {
        timer_arm();
        return false;
    }
    return true;
}

/** Shorten @p wait so the playback task wakes up when the timer is due. */
static TickType_t timer_wait(TickType_t wait)
{
    if (!s_timer) {
        return wait;
    }
    int64_t ms = (s_timer_due - esp_timer_get_time()) / 1000 + 1;
    TickType_t ticks = ms > 0 ? pdMS_TO_TICKS(ms) + 1 : 0;
    return ticks < wait ? ticks : wait;
}

/** Pick a clip: random without immediate repeat, or in order unless @p random. */
static const media_clip_t *pick_clip(bool random)
{
    int n = media_store_count();
    if (n == 0) {
        return NULL;
    }
    int i;
    if (s_play_mode == PLAY_SEQUENTIAL && !random) {
        i = s_next_clip % n;
        s_next_clip = (i + 1) % n;
        save_selection();
    } else {
        i = esp_random() % n;
        if (n > 1 && i == s_last_clip) {
            i = (i + 1 + esp_random() % (n - 1)) % n;
        }
    }
    s_last_clip = i;
    return media_store_get(i);
}

/**
 * Play one clip with the LED cycling. Returns true if it ran to the end,
 * false if it was stopped or could not start.
 */
static bool play_clip(const media_clip_t *clip)
{
    ESP_LOGI(TAG, "Playing '%s' (%.2f s @ %u fps%s), free heap %u KB, largest block %u KB",
             clip->name, clip->duration_s, clip->fps, clip->colors ? ", LED colour track" : "",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_DMA) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_DMA) / 1024));
    // Video and audio share one start time, far enough ahead for both
    // players to set up (decoder, first frame, I2S preload).
    const int64_t start_us = esp_timer_get_time() + PLAYBACK_START_LEAD_US;
    bool started = false;

    esp_err_t ret = mjpeg_player_play(clip->video, clip->video_len, clip->fps, start_us);
    if (ret == ESP_OK) {
        started = true;
    } else {
        ESP_LOGE(TAG, "Video failed to start: %s", esp_err_to_name(ret));
    }
    ret = audio_player_play(clip->audio, clip->audio_len, start_us);
    if (ret == ESP_OK) {
        started = true;
    } else {
        ESP_LOGE(TAG, "Audio failed to start: %s", esp_err_to_name(ret));
    }
    if (!started) {
        return false;
    }

    uint8_t color = 0;
    uint32_t led[3] = {0};   // smoothed colour track value, 8.8 fixed point
    while (mjpeg_player_is_playing() || audio_player_is_playing()) {
        app_msg_t msg;
        if (xQueueReceive(s_events, &msg, pdMS_TO_TICKS(RGB_COLOR_STEP_MS)) == pdTRUE) {
            app_event_t evt = msg.type;
            if (evt == EVT_STOP || evt == EVT_PLAY_TOGGLE) {
                ESP_LOGI(TAG, "Stop requested");
                stop_players();
                RGB_Off();
                return false;
            }
            if (evt == EVT_UPLOAD_MODE) {
                stop_players();
                RGB_Off();
                enter_upload_mode();   // does not return
            }
            if (evt == EVT_FACTORY_RESET) {
                stop_players();
                factory_reset();   // does not return
            }
            if (evt == EVT_IDENTIFY_ON || evt == EVT_IDENTIFY_OFF) {
                s_identify = evt == EVT_IDENTIFY_ON;   // blinks once the clip is over
            }
            if (evt == EVT_PLAY) {
                ESP_LOGI(TAG, "Already playing, ON ignored");
            }
            if (evt == EVT_LED_ON || evt == EVT_LED_OFF || evt == EVT_LED_TOGGLE) {
                led_event(evt);
            }
            if (evt == EVT_MUTE_ON || evt == EVT_MUTE_OFF || evt == EVT_MUTE_TOGGLE) {
                mute_event(evt);
            }
            if (evt == EVT_VOLUME) {
                volume_event(msg.arg);
            }
            if (evt == EVT_SHUFFLE) {
                shuffle_event(msg.arg);
            }
            if (evt == EVT_PLAY_CLIP) {
                ESP_LOGI(TAG, "Switching to clip %d", msg.arg + 1);
                stop_players();
                RGB_Off();
                s_requested_clip = msg.arg;
                return false;
            }
            if (evt == EVT_COUNTDOWN_ON || evt == EVT_COUNTDOWN_OFF || evt == EVT_COUNTDOWN_TOGGLE) {
                countdown_event(evt);   // takes effect after the clip
            }
            if (evt == EVT_COUNTDOWN_FROM || evt == EVT_COUNTDOWN_UNTIL) {
                countdown_hour_event(evt, msg.arg);
            }
            if (evt == EVT_ROTATE_ON || evt == EVT_ROTATE_OFF || evt == EVT_ROTATE_TOGGLE) {
                rotate_event(evt, false);
            }
            if (evt == EVT_SECOND_DAY_ON || evt == EVT_SECOND_DAY_OFF || evt == EVT_SECOND_DAY_TOGGLE) {
                second_day_event(evt);   // takes effect after the clip
            }
            if (evt == EVT_TIMER) {
                timer_event(msg.arg);
            }
            // Other requests (LED blinks, console L/E/A) are dropped while playing.
        }
        if (s_led_enabled && clip->colors) {
            // Ambilight: the colour of the frame on screen now (same clock as the video)
            int64_t t = esp_timer_get_time() - start_us;
            uint32_t i = t < 0 ? 0 : (uint32_t)(t * clip->fps / 1000000);
            if (i >= clip->color_frames) {
                i = clip->color_frames - 1;
            }
            uint8_t rgb[3];
            for (int k = 0; k < 3; k++) {
                // Halfway to the target each step: smooths flicker, follows cuts in ~60 ms
                uint32_t target = (uint32_t)clip->colors[i * 3 + k] * RGB_BRIGHTNESS / 255 << 8;
                led[k] = (led[k] + target) / 2;
                rgb[k] = led[k] >> 8;
            }
            Set_RGB(rgb[0], rgb[1], rgb[2]);
        } else if (s_led_enabled) {
            Set_RGB_From_Data(color, RGB_BRIGHTNESS);
            color = (color + 1) % RGB_DATA_SIZE;
        }
    }
    RGB_Off();
    return true;
}

static void log_progress(size_t done, size_t total, void *ctx)
{
    static int last = -1;
    int pct = total ? (int)(done * 100 / total) : 100;
    if (pct / 25 != last / 25 || pct == 100) {
        ESP_LOGI(TAG, "  %d %%", pct);
    }
    last = pct == 100 ? -1 : pct;
}

/** Debug-console library commands (the web page uses the same calls). */
static void library_command(app_event_t evt)
{
    if (clip_library_open() != ESP_OK) {
        return;
    }
    static library_clip_t lib[STORE_MAX_CLIPS];
    int n = clip_library_list(lib, STORE_MAX_CLIPS);
    if (evt == EVT_LIB_LIST) {
        for (int i = 0; i < n; i++) {
            ESP_LOGI(TAG, "  %-30s %7u KB  %.2f s @ %u fps%s", lib[i].name, (unsigned)(lib[i].size / 1024),
                     lib[i].duration_s, lib[i].fps, lib[i].valid ? "" : "  INVALID");
        }
        ESP_LOGI(TAG, "%d clip(s) in library", n);
    } else if (evt == EVT_LIB_EXPORT) {
        for (int i = 0; i < media_store_count(); i++) {
            const media_clip_t *c = media_store_get(i);
            clip_upload_t *up = NULL;
            esp_err_t ret = clip_library_upload_begin(c->name, c->raw_len, &up);
            for (size_t off = 0; ret == ESP_OK && off < c->raw_len; off += 4096) {
                size_t len = c->raw_len - off < 4096 ? c->raw_len - off : 4096;
                ret = clip_library_upload_write(up, c->raw + off, len);
            }
            if (up) {
                esp_err_t end = clip_library_upload_end(up, ret == ESP_OK);
                ret = ret == ESP_OK ? end : ret;
            }
            ESP_LOGI(TAG, "Export %s: %s", c->name, esp_err_to_name(ret));
        }
    } else if (evt == EVT_LIB_ACTIVATE) {
        const char *names[STORE_MAX_CLIPS];
        for (int i = 0; i < n; i++) {
            names[i] = lib[i].name;
        }
        int64_t t = esp_timer_get_time();
        esp_err_t ret = clip_library_activate(names, n, log_progress, NULL);
        ESP_LOGI(TAG, "Activate %d clip(s): %s in %.1f s, %d in flash", n, esp_err_to_name(ret),
                 (esp_timer_get_time() - t) / 1e6, media_store_count());
    }
    clip_library_close();
}

/**
 * Play clip @p index (0-based), PLAY_PICK or PLAY_RANDOM_CLIP, plus any clip
 * requested while it plays. Reports ON/OFF and the clip number.
 */
static void run_playback(int index)
{
    // The video takes the panel (and the heap the idle screen briefly used)
    idle_screen_off();
    while (1) {
        const media_clip_t *clip = NULL;
        if (index < 0) {
            clip = pick_clip(index == PLAY_RANDOM_CLIP);
        } else if (index < media_store_count()) {
            clip = media_store_get(index);
            s_last_clip = index;
            if (s_play_mode == PLAY_SEQUENTIAL) {
                s_next_clip = (index + 1) % media_store_count();   // continue after it
                save_selection();
            }
        } else {
            ESP_LOGW(TAG, "No clip %d (%d in flash)", index + 1, media_store_count());
        }
        if (!clip) {
            if (media_store_count() == 0) {
                ESP_LOGW(TAG, "No clips in flash - add some in upload mode");
            }
            blink(255, 0, 0, 3, 150);
            break;
        }
        if (index >= 0) {
            control_set_on_off(true);   // a clip number request also turns the light ON
        }
        control_set_clip(s_last_clip + 1);
        s_requested_clip = -1;
        play_clip(clip);
        LCD_Set_Rotated(s_rotated);   // a rotate switch during the clip takes effect now
        if (s_requested_clip < 0) {
            break;
        }
        index = s_requested_clip;
    }
    // Report OFF whether it finished, was stopped or failed, so the
    // coordinator's switch always matches what the device is doing.
    control_set_clip(0);
    control_set_on_off(false);
    timer_arm();   // the timer counts from the last clip, whoever started it
}

#define IDENTIFY_BLINK_MS 250

static void playback_task(void *arg)
{
    app_msg_t msg;
    bool identify_lit = false;
    timer_arm();
    while (1) {
        if (timer_due()) {
            ESP_LOGI(TAG, "Timer: playing a random clip");
            run_playback(PLAY_RANDOM_CLIP);
            update_idle_screen();
        }
        // Wake while idle to blink for Identify, every frame of the Christmas
        // animation, and every minute while the countdown is on (new day, night)
        TickType_t wait = s_identify ? pdMS_TO_TICKS(IDENTIFY_BLINK_MS)
                        : idle_screen_animating() ? pdMS_TO_TICKS(IDLE_SCREEN_FRAME_MS)
                        : s_countdown ? pdMS_TO_TICKS(IDLE_CHECK_MS) : portMAX_DELAY;
        if (!xQueueReceive(s_events, &msg, timer_wait(wait))) {
            if (s_identify) {
                identify_lit = !identify_lit;
                if (identify_lit) {
                    Set_RGB(255, 255, 255);
                } else {
                    RGB_Off();
                }
            }
            update_idle_screen();
            continue;
        }
        app_event_t evt = msg.type;
        switch (evt) {
        case EVT_PLAY:
        case EVT_PLAY_TOGGLE:
            run_playback(PLAY_PICK);
            break;
        case EVT_PLAY_CLIP:
            run_playback(msg.arg);
            break;
        case EVT_VOLUME:
            volume_event(msg.arg);
            break;
        case EVT_SHUFFLE:
            shuffle_event(msg.arg);
            break;
        case EVT_STOP:
            break;   // nothing playing
        case EVT_BLINK_JOINED:
            firmware_confirm();   // it reached the network
            blink(0, 255, 0, 3, 200);
            break;
        case EVT_BLINK_REJOINED:
            firmware_confirm();
            blink(0, 255, 0, 2, 100);
            break;
        case EVT_FW_CONFIRM:
            firmware_confirm();
            break;
        case EVT_UPLOAD_MODE:
            enter_upload_mode();   // does not return
            break;
        case EVT_LED_ON:
        case EVT_LED_OFF:
        case EVT_LED_TOGGLE:
            led_event(evt);
            break;
        case EVT_MUTE_ON:
        case EVT_MUTE_OFF:
        case EVT_MUTE_TOGGLE:
            mute_event(evt);
            break;
        case EVT_LIB_LIST:
        case EVT_LIB_EXPORT:
        case EVT_LIB_ACTIVATE:
            library_command(evt);
            break;
        case EVT_IDENTIFY_ON:
        case EVT_IDENTIFY_OFF:
            s_identify = evt == EVT_IDENTIFY_ON;
            identify_lit = false;
            RGB_Off();
            break;
        case EVT_BTN_UPLOAD_ARMED:
            Set_RGB(0, 0, 255);
            break;
        case EVT_BTN_RESET_ARMED:
            Set_RGB(255, 0, 0);
            break;
        case EVT_FACTORY_RESET:
            factory_reset();   // does not return
            break;
        case EVT_COUNTDOWN_ON:
        case EVT_COUNTDOWN_OFF:
        case EVT_COUNTDOWN_TOGGLE:
            countdown_event(evt);
            break;
        case EVT_COUNTDOWN_FROM:
        case EVT_COUNTDOWN_UNTIL:
            countdown_hour_event(evt, msg.arg);
            break;
        case EVT_ROTATE_ON:
        case EVT_ROTATE_OFF:
        case EVT_ROTATE_TOGGLE:
            rotate_event(evt, true);
            break;
        case EVT_SECOND_DAY_ON:
        case EVT_SECOND_DAY_OFF:
        case EVT_SECOND_DAY_TOGGLE:
            second_day_event(evt);
            break;
        case EVT_TIMER:
            timer_event(msg.arg);
            break;
        case EVT_TIME_SYNCED:
        case EVT_NET_SCREEN:
            break;   // the update below shows it
        }
        update_idle_screen();
    }
}

static void fw_confirm_timer(void *arg)
{
    post_event(EVT_FW_CONFIRM);
}

#if CONFIG_BRUCE_CONTROL_WIFI

static bool on_wifi_play(int clip)
{
    return clip < 0 ? post_event(EVT_PLAY) : post_event_arg(EVT_PLAY_CLIP, clip);
}

static bool on_wifi_stop(void)
{
    return post_event(EVT_STOP);
}

static bool on_wifi_set(wifi_setting_t setting, int value)
{
    switch (setting) {
    case WIFI_SET_LED:              return post_event(value ? EVT_LED_ON : EVT_LED_OFF);
    case WIFI_SET_MUTE:             return post_event(value ? EVT_MUTE_ON : EVT_MUTE_OFF);
    case WIFI_SET_SHUFFLE:          return post_event_arg(EVT_SHUFFLE, value);
    case WIFI_SET_COUNTDOWN:        return post_event(value ? EVT_COUNTDOWN_ON : EVT_COUNTDOWN_OFF);
    case WIFI_SET_ROTATE:           return post_event(value ? EVT_ROTATE_ON : EVT_ROTATE_OFF);
    case WIFI_SET_SECOND_DAY:       return post_event(value ? EVT_SECOND_DAY_ON : EVT_SECOND_DAY_OFF);
    case WIFI_SET_TIMER:            return post_event_arg(EVT_TIMER, value);
    case WIFI_SET_VOLUME:           return post_event_arg(EVT_VOLUME, value);
    case WIFI_SET_COUNTDOWN_FROM:   return post_event_arg(EVT_COUNTDOWN_FROM, value);
    case WIFI_SET_COUNTDOWN_UNTIL:  return post_event_arg(EVT_COUNTDOWN_UNTIL, value);
    default:                        return false;
    }
}

static bool on_wifi_upload(void)
{
    return post_event(EVT_UPLOAD_MODE);
}

static void on_wifi_connected(void)
{
    post_event(EVT_BLINK_REJOINED);
}

static void on_wifi_time(void)
{
    post_event(EVT_TIME_SYNCED);
}

static void on_wifi_screen(void)
{
    post_event(EVT_NET_SCREEN);
}

#else   // Zigbee

static void on_zigbee_on_off(bool on)
{
    ESP_LOGI(TAG, "Zigbee %s", on ? "ON" : "OFF");
    post_event(on ? EVT_PLAY : EVT_STOP);
}

static void on_zigbee_upload(void)
{
    post_event(EVT_UPLOAD_MODE);
}

static void on_zigbee_led(bool on)
{
    post_event(on ? EVT_LED_ON : EVT_LED_OFF);
}

static void on_zigbee_mute(bool on)
{
    post_event(on ? EVT_MUTE_ON : EVT_MUTE_OFF);
}

static void on_zigbee_volume(int percent)
{
    post_event_arg(EVT_VOLUME, percent);
}

static void on_zigbee_clip(int number)
{
    if (number <= 0) {
        post_event(EVT_STOP);   // writing 0 stops the clip that plays
        return;
    }
    post_event_arg(EVT_PLAY_CLIP, number - 1);
}

static void on_zigbee_shuffle(bool on)
{
    post_event_arg(EVT_SHUFFLE, on);
}

static void on_zigbee_countdown(bool on)
{
    post_event(on ? EVT_COUNTDOWN_ON : EVT_COUNTDOWN_OFF);
}

static void on_zigbee_countdown_hour(bool until, int hour)
{
    post_event_arg(until ? EVT_COUNTDOWN_UNTIL : EVT_COUNTDOWN_FROM, hour);
}

static void on_zigbee_rotate(bool on)
{
    post_event(on ? EVT_ROTATE_ON : EVT_ROTATE_OFF);
}

static void on_zigbee_second_day(bool on)
{
    post_event(on ? EVT_SECOND_DAY_ON : EVT_SECOND_DAY_OFF);
}

static void on_zigbee_time(void)
{
    post_event(EVT_TIME_SYNCED);
}

static void on_zigbee_identify(bool on)
{
    post_event(on ? EVT_IDENTIFY_ON : EVT_IDENTIFY_OFF);
}

static void on_zigbee_status(zigbee_status_t status)
{
    if (status == ZIGBEE_STATUS_JOINED) {
        post_event(EVT_BLINK_JOINED);
    } else if (status == ZIGBEE_STATUS_REJOINED) {
        post_event(EVT_BLINK_REJOINED);
    }
}

static void start_zigbee(void)
{
    zigbee_register_on_off_callback(on_zigbee_on_off);
    zigbee_register_upload_callback(on_zigbee_upload);
    zigbee_register_led_callback(on_zigbee_led);
    zigbee_register_mute_callback(on_zigbee_mute);
    zigbee_register_volume_callback(on_zigbee_volume);
    zigbee_register_clip_callback(on_zigbee_clip);
    zigbee_register_shuffle_callback(on_zigbee_shuffle);
    zigbee_register_identify_callback(on_zigbee_identify);
    zigbee_register_countdown_callback(on_zigbee_countdown);
    zigbee_register_countdown_hour_callback(on_zigbee_countdown_hour);
    zigbee_register_rotate_callback(on_zigbee_rotate);
    zigbee_register_second_day_callback(on_zigbee_second_day);
    zigbee_register_time_callback(on_zigbee_time);
    zigbee_register_status_callback(on_zigbee_status);
    esp_err_t ret = zigbee_init();
    if (ret == ESP_OK) {
        ret = zigbee_start();
    }
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Zigbee failed to start: %s", esp_err_to_name(ret));
    }
}

#endif

/**
 * Debug console on the USB-Serial-JTAG port (the board's USB-C), so playback
 * can be tested from a laptop without a coordinator (see tools/devlog.py):
 *   p = play, s = stop, m = toggle random/sequential,
 *   0-9 = volume 0-90 %, f = volume 100 %, r = LED during playback on/off,
 *   q = mute on/off, c = Christmas countdown on the idle screen on/off,
 *   o = picture upside down on/off, x = Christmas animation on 26 December too on/off,
 *   L = list SD library, E = export flash clips to SD, A = activate whole SD library,
 *   U = restart into upload mode, N = leave upload mode
 */
static void console_task(void *arg)
{
    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    if (usb_serial_jtag_driver_install(&cfg) != ESP_OK) {
        ESP_LOGW(TAG, "Debug console unavailable");
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "Debug console ready: p = play, s = stop, m = mode, 0-9/f = volume, r = LED, q = mute, c = countdown, "
                  "o = rotate, x = 26 December, U/N = upload mode on/off, L/E/A = SD library list/export/activate");
    uint8_t c;
    while (1) {
        if (usb_serial_jtag_read_bytes(&c, 1, portMAX_DELAY) != 1) {
            continue;
        }
        if (c == 'p') {
            ESP_LOGI(TAG, "Console: play");
            control_set_on_off(true);   // keep the coordinator in sync
            post_event(EVT_PLAY);
        } else if (c == 's') {
            ESP_LOGI(TAG, "Console: stop");
            post_event(EVT_STOP);
        } else if (c == 'U') {
            upload_mode_request_restart();
        } else if (c == 'N') {
            upload_mode_exit_restart();
        } else if (c == 'L' || c == 'E' || c == 'A') {
            post_event(c == 'L' ? EVT_LIB_LIST : c == 'E' ? EVT_LIB_EXPORT : EVT_LIB_ACTIVATE);
        } else if (c == 'r') {
            post_event(EVT_LED_TOGGLE);
        } else if (c == 'q') {
            post_event(EVT_MUTE_TOGGLE);
        } else if (c == 'c') {
            post_event(EVT_COUNTDOWN_TOGGLE);
        } else if (c == 'o') {
            post_event(EVT_ROTATE_TOGGLE);
        } else if (c == 'x') {
            post_event(EVT_SECOND_DAY_TOGGLE);
        } else if (c == 'm') {
            post_event_arg(EVT_SHUFFLE, -1);
        } else if (c == 'f' || (c >= '0' && c <= '9')) {
            post_event_arg(EVT_VOLUME, c == 'f' ? 100 : (c - '0') * 10);
        }
    }
}

/**
 * BOOT button (GPIO9), acted on when released:
 *   held 3-10 s: restart into upload mode (LED turns blue at 3 s)
 *   held 10 s or more: forget the Zigbee pairing, or the Wi-Fi network (LED turns red at 10 s)
 *   shorter, Wi-Fi only variant: play a clip, or stop the one that plays
 */
#define BOOT_BUTTON_GPIO  GPIO_NUM_9
#define BOOT_HOLD_MS      3000
#define BOOT_RESET_MS     10000
#define BOOT_POLL_MS      50

static void button_task(void *arg)
{
    // GPIO9 is a strapping pin, but only sampled at reset; reading it later is fine.
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << BOOT_BUTTON_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&io);
    int held_ms = 0;
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(BOOT_POLL_MS));
        if (gpio_get_level(BOOT_BUTTON_GPIO) == 0) {
            held_ms += BOOT_POLL_MS;
            if (held_ms == BOOT_HOLD_MS) {
                ESP_LOGI(TAG, "BOOT held 3 s: release for upload mode, keep holding for a " CONTROL_NAME " reset");
                post_event(EVT_BTN_UPLOAD_ARMED);
            } else if (held_ms == BOOT_RESET_MS) {
                ESP_LOGW(TAG, "BOOT held 10 s: release for a " CONTROL_NAME " reset");
                post_event(EVT_BTN_RESET_ARMED);
            }
            continue;
        }
        if (held_ms >= BOOT_RESET_MS) {
            post_event(EVT_FACTORY_RESET);
        } else if (held_ms >= BOOT_HOLD_MS) {
            ESP_LOGI(TAG, "BOOT released: upload mode");
            upload_mode_request_restart();
#if CONFIG_BRUCE_CONTROL_WIFI
        } else if (held_ms > 0) {
            post_event(EVT_PLAY_TOGGLE);
#endif
        }
        held_ms = 0;
    }
}

static void init_nvs(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS unreadable, erasing");
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);
}

void app_main(void)
{
    init_nvs();
    RGB_Init();
    RGB_Off();

    s_events = xQueueCreate(16, sizeof(app_msg_t));
    xTaskCreate(console_task, "console", 3072, NULL, 2, NULL);

    load_selection();   // saved settings (the rotation also applies to the upload-mode screen)

    if (upload_mode_requested()) {
        LCD_Init();
        LCD_Set_Rotated(s_rotated);
        media_store_init();
        upload_mode_run();   // does not return
    }

    // Before Zigbee or Wi-Fi starts: the switches start in the saved state.
    control_set_led_switch(s_led_enabled);
    control_set_mute_switch(s_muted);
    control_set_volume(s_volume);
    control_set_shuffle_switch(s_play_mode == PLAY_RANDOM);
    control_set_countdown_switch(s_countdown);
    control_set_countdown_hours(s_idle_from, s_idle_until);
    control_set_rotate_switch(s_rotated);
    control_set_second_day_switch(s_second_day);
#if CONFIG_BRUCE_CONTROL_WIFI
    control_set_timer_switch(s_timer);
#endif

#if !CONFIG_BRUCE_CONTROL_WIFI
    start_zigbee();   // before the rest, so it rejoins while the clips are checked
#endif

    LCD_Init();
    LCD_Set_Rotated(s_rotated);
    mjpeg_player_init();
    audio_player_init();
    audio_player_set_mute(s_muted);
    audio_player_set_volume(s_volume);
    media_store_init();
    control_set_clip_count(media_store_count());
    // Nothing to play: go and get clips, unless we just came from upload mode
    // (then stay here, so Zigbee keeps working and we don't loop).
    if (!upload_mode_just_left() && media_store_count() == 0) {
        upload_mode_request_restart();
    }
#if CONFIG_BRUCE_CONTROL_WIFI
    static const wifi_control_callbacks_t callbacks = {
        .play = on_wifi_play,
        .stop = on_wifi_stop,
        .set = on_wifi_set,
        .upload_mode = on_wifi_upload,
        .connected = on_wifi_connected,
        .time_set = on_wifi_time,
        .screen_changed = on_wifi_screen,
    };
    esp_err_t ret = wifi_control_start(&callbacks);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Wi-Fi failed to start: %s", esp_err_to_name(ret));
    }
#endif

    xTaskCreate(playback_task, "playback", 4096, NULL, 5, NULL);
    xTaskCreate(button_task, "button", 2048, NULL, 2, NULL);
    // A new firmware after an OTA update is on trial until it rejoins the network or
    // has run for FW_CONFIRM_US; a crash or restart before that rolls it back.
    const esp_timer_create_args_t confirm_args = { .callback = fw_confirm_timer, .name = "fw_confirm" };
    esp_timer_handle_t confirm;
    if (esp_timer_create(&confirm_args, &confirm) == ESP_OK) {
        esp_timer_start_once(confirm, FW_CONFIRM_US);
    }
    ESP_LOGI(TAG, "Ready - waiting for " CONTROL_NAME);
}
