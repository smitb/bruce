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
#include "MJPEG_Player.h"
#include "Media_Store.h"
#include "RGB.h"
#include "ST7789.h"
#include "Upload_Mode.h"
#include "Zigbee.h"

static const char *TAG = "MAIN";

// Delay between a play request and the shared A/V start time
#define PLAYBACK_START_LEAD_US (150 * 1000)

// RGB colour cycle step during playback
#define RGB_COLOR_STEP_MS 30
#define RGB_BRIGHTNESS    192

// A new (OTA) firmware that runs this long without Zigbee is kept anyway
#define FW_CONFIRM_US (60LL * 1000 * 1000)

typedef enum {
    EVT_PLAY,       // Zigbee ON or console 'p'
    EVT_STOP,       // Zigbee OFF or console 's'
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
    EVT_COUNTDOWN_ON,   // Zigbee countdown switch: idle screen on/off
    EVT_COUNTDOWN_OFF,
    EVT_COUNTDOWN_TOGGLE,   // console 'c'
    EVT_TIME_SYNCED,    // clock set from the coordinator: idle screen can show
    // Debug console: SD clip library round trip without Wi-Fi
    EVT_LIB_LIST,
    EVT_LIB_EXPORT,
    EVT_LIB_ACTIVATE,
} app_event_t;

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
static bool s_countdown = true;     // Christmas countdown on the idle screen

// Idle screen: shown from IDLE_SCREEN_FROM_H to IDLE_SCREEN_UNTIL_H local time,
// re-checked every minute (new day, night).
#define IDLE_SCREEN_FROM_H  7
#define IDLE_SCREEN_UNTIL_H 23
#define IDLE_CHECK_MS       (60 * 1000)
static int s_screen_day = -1;       // day the idle screen shows, -1 = screen off

static void post_event(app_event_t evt)
{
    if (xQueueSend(s_events, &evt, 0) != pdTRUE) {
        ESP_LOGW(TAG, "Event queue full, dropped event %d", evt);
    }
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

/** Zigbee upload mode switch: report both switches OFF, then restart into upload mode. */
static void enter_upload_mode(void)
{
    ESP_LOGI(TAG, "Zigbee: upload mode");
    zigbee_set_on_off(false);
    zigbee_set_upload_switch(false);
    vTaskDelay(pdMS_TO_TICKS(1000));   // let the reports go out
    upload_mode_request_restart();
}

static void load_selection(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) == ESP_OK) {
        uint8_t mode = PLAY_RANDOM, led = 1, mute = 0, idle = 1;
        uint16_t next = 0;
        nvs_get_u8(h, "mode", &mode);
        nvs_get_u16(h, "next", &next);
        nvs_get_u8(h, "led", &led);
        nvs_get_u8(h, "mute", &mute);
        nvs_get_u8(h, "idle", &idle);
        nvs_close(h);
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
        nvs_set_u8(h, "idle", s_countdown);
        nvs_commit(h);
        nvs_close(h);
    }
}

/** LED switch events (playback task only). Saves the setting; the console toggle also reports it to Zigbee. */
static void led_event(app_event_t evt)
{
    bool on = evt == EVT_LED_TOGGLE ? !s_led_enabled : evt == EVT_LED_ON;
    if (evt == EVT_LED_TOGGLE) {
        zigbee_set_led_switch(on);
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
        zigbee_set_mute_switch(on);
    }
    if (on != s_muted) {
        s_muted = on;
        save_selection();
    }
    audio_player_set_mute(on);
    ESP_LOGI(TAG, "Audio %s", on ? "muted" : "unmuted");
}

/** Switch the idle screen off (before a clip, the SD card, or when it is disabled). */
static void idle_screen_off(void)
{
    if (s_screen_day >= 0) {
        idle_screen_hide();
        s_screen_day = -1;
    }
}

/** Show, redraw (new day) or hide the idle countdown as needed (playback task only). */
static void update_idle_screen(void)
{
    time_t now;
    struct tm t;
    bool want = s_countdown && zigbee_get_local_time(&now);
    if (want) {
        gmtime_r(&now, &t);   // already local time
        want = t.tm_hour >= IDLE_SCREEN_FROM_H && t.tm_hour < IDLE_SCREEN_UNTIL_H;
    }
    if (!want) {
        idle_screen_off();
        return;
    }
    int day = t.tm_year * 400 + t.tm_yday;
    if (day != s_screen_day && idle_screen_show(&t) == ESP_OK) {
        s_screen_day = day;   // on failure (no memory) it tries again next minute
    }
}

/** Countdown switch events (playback task only), like led_event(). */
static void countdown_event(app_event_t evt)
{
    bool on = evt == EVT_COUNTDOWN_TOGGLE ? !s_countdown : evt == EVT_COUNTDOWN_ON;
    if (evt == EVT_COUNTDOWN_TOGGLE) {
        zigbee_set_countdown_switch(on);
    }
    if (on != s_countdown) {
        s_countdown = on;
        save_selection();
    }
    ESP_LOGI(TAG, "Countdown on the idle screen %s", on ? "on" : "off");
}

/** Pick the clip for the next ON (random without immediate repeat, or in order). */
static const media_clip_t *pick_clip(void)
{
    int n = media_store_count();
    if (n == 0) {
        return NULL;
    }
    int i;
    if (s_play_mode == PLAY_SEQUENTIAL) {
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
    ESP_LOGI(TAG, "Playing '%s' (%.2f s @ %u fps), free heap %u KB, largest block %u KB",
             clip->name, clip->duration_s, clip->fps,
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
    while (mjpeg_player_is_playing() || audio_player_is_playing()) {
        app_event_t evt;
        if (xQueueReceive(s_events, &evt, pdMS_TO_TICKS(RGB_COLOR_STEP_MS)) == pdTRUE) {
            if (evt == EVT_STOP) {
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
            if (evt == EVT_PLAY) {
                ESP_LOGI(TAG, "Already playing, ON ignored");
            }
            if (evt == EVT_LED_ON || evt == EVT_LED_OFF || evt == EVT_LED_TOGGLE) {
                led_event(evt);
            }
            if (evt == EVT_MUTE_ON || evt == EVT_MUTE_OFF || evt == EVT_MUTE_TOGGLE) {
                mute_event(evt);
            }
            if (evt == EVT_COUNTDOWN_ON || evt == EVT_COUNTDOWN_OFF || evt == EVT_COUNTDOWN_TOGGLE) {
                countdown_event(evt);   // takes effect after the clip
            }
            // Other requests (LED blinks, console L/E/A) are dropped while playing.
        }
        if (s_led_enabled) {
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

static void playback_task(void *arg)
{
    app_event_t evt;
    while (1) {
        // Wake every minute while the countdown is on: new day, night
        if (!xQueueReceive(s_events, &evt, s_countdown ? pdMS_TO_TICKS(IDLE_CHECK_MS) : portMAX_DELAY)) {
            update_idle_screen();
            continue;
        }
        switch (evt) {
        case EVT_PLAY: {
            // The video takes the panel (and the heap the idle screen briefly used)
            idle_screen_off();
            const media_clip_t *clip = pick_clip();
            if (clip) {
                play_clip(clip);
            } else {
                ESP_LOGW(TAG, "No clips in flash - add some in upload mode");
                blink(255, 0, 0, 3, 150);
            }
            // Report OFF whether it finished, was stopped or failed, so the
            // coordinator's switch always matches what the device is doing.
            zigbee_set_on_off(false);
            break;
        }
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
        case EVT_COUNTDOWN_ON:
        case EVT_COUNTDOWN_OFF:
        case EVT_COUNTDOWN_TOGGLE:
            countdown_event(evt);
            break;
        case EVT_TIME_SYNCED:
            break;   // the update below shows the countdown
        }
        update_idle_screen();
    }
}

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

static void on_zigbee_countdown(bool on)
{
    post_event(on ? EVT_COUNTDOWN_ON : EVT_COUNTDOWN_OFF);
}

static void on_zigbee_time(void)
{
    post_event(EVT_TIME_SYNCED);
}

static void fw_confirm_timer(void *arg)
{
    post_event(EVT_FW_CONFIRM);
}

static void on_zigbee_status(zigbee_status_t status)
{
    if (status == ZIGBEE_STATUS_JOINED) {
        post_event(EVT_BLINK_JOINED);
    } else if (status == ZIGBEE_STATUS_REJOINED) {
        post_event(EVT_BLINK_REJOINED);
    }
}

/**
 * Debug console on the USB-Serial-JTAG port (the board's USB-C), so playback
 * can be tested from a laptop without a coordinator (see tools/devlog.py):
 *   p = play, s = stop, m = toggle random/sequential,
 *   0-9 = volume 0-90 %, f = volume 100 %, r = LED during playback on/off,
 *   q = mute on/off, c = Christmas countdown on the idle screen on/off,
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
                  "U/N = upload mode on/off, L/E/A = SD library list/export/activate");
    uint8_t c;
    while (1) {
        if (usb_serial_jtag_read_bytes(&c, 1, portMAX_DELAY) != 1) {
            continue;
        }
        if (c == 'p') {
            ESP_LOGI(TAG, "Console: play");
            zigbee_set_on_off(true);   // keep the coordinator in sync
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
        } else if (c == 'm') {
            s_play_mode = s_play_mode == PLAY_RANDOM ? PLAY_SEQUENTIAL : PLAY_RANDOM;
            save_selection();
            ESP_LOGI(TAG, "Console: mode %s", s_play_mode == PLAY_RANDOM ? "random" : "sequential");
        } else if (c == 'f' || (c >= '0' && c <= '9')) {
            uint8_t vol = (c == 'f') ? 100 : (c - '0') * 10;
            audio_player_set_volume(vol);
            ESP_LOGI(TAG, "Console: volume %u%%", vol);
        }
    }
}

/** Hold the BOOT button (GPIO9) for 3 s to restart into upload mode. */
#define BOOT_BUTTON_GPIO  GPIO_NUM_9
#define BOOT_HOLD_MS      3000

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
        vTaskDelay(pdMS_TO_TICKS(50));
        held_ms = gpio_get_level(BOOT_BUTTON_GPIO) == 0 ? held_ms + 50 : 0;
        if (held_ms >= BOOT_HOLD_MS) {
            ESP_LOGI(TAG, "BOOT held: upload mode");
            upload_mode_request_restart();
        }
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

    s_events = xQueueCreate(8, sizeof(app_event_t));
    xTaskCreate(console_task, "console", 3072, NULL, 2, NULL);

    if (upload_mode_requested()) {
        LCD_Init();
        media_store_init();
        upload_mode_run();   // does not return
    }

    // Before Zigbee starts: the LED and mute switches start in the saved state.
    load_selection();
    zigbee_set_led_switch(s_led_enabled);
    zigbee_set_mute_switch(s_muted);
    zigbee_set_countdown_switch(s_countdown);

    // Callbacks first, so no Zigbee event is missed during the rest of startup.
    zigbee_register_on_off_callback(on_zigbee_on_off);
    zigbee_register_upload_callback(on_zigbee_upload);
    zigbee_register_led_callback(on_zigbee_led);
    zigbee_register_mute_callback(on_zigbee_mute);
    zigbee_register_countdown_callback(on_zigbee_countdown);
    zigbee_register_time_callback(on_zigbee_time);
    zigbee_register_status_callback(on_zigbee_status);
    esp_err_t ret = zigbee_init();
    if (ret == ESP_OK) {
        ret = zigbee_start();
    }
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Zigbee failed to start: %s", esp_err_to_name(ret));
    }

    LCD_Init();
    mjpeg_player_init();
    audio_player_init();
    audio_player_set_mute(s_muted);
    media_store_init();
    // Nothing to play: go and get clips, unless we just came from upload mode
    // (then stay here, so Zigbee keeps working and we don't loop).
    if (!upload_mode_just_left() && media_store_count() == 0) {
        upload_mode_request_restart();
    }

    xTaskCreate(playback_task, "playback", 4096, NULL, 5, NULL);
    xTaskCreate(button_task, "button", 2048, NULL, 2, NULL);
    // A new firmware after an OTA update is on trial until it rejoins Zigbee or
    // has run for FW_CONFIRM_US; a crash or restart before that rolls it back.
    const esp_timer_create_args_t confirm_args = { .callback = fw_confirm_timer, .name = "fw_confirm" };
    esp_timer_handle_t confirm;
    if (esp_timer_create(&confirm_args, &confirm) == ESP_OK) {
        esp_timer_start_once(confirm, FW_CONFIRM_US);
    }
    ESP_LOGI(TAG, "Ready - waiting for Zigbee ON");
}
