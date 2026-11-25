#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "driver/usb_serial_jtag.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "Audio_Player.h"
#include "MJPEG_Player.h"
#include "Media_Cache.h"
#include "RGB.h"
#include "SD_SPI.h"
#include "ST7789.h"
#include "Zigbee.h"

static const char *TAG = "MAIN";

// SD card paths for media files (copied once into the flash cache)
#define SD_VIDEO_PATH "/sdcard/bruce.mjpeg"
#define SD_AUDIO_PATH "/sdcard/bruce.wav"

// Frame rate the cached clip was encoded at (moves into the media header in v2 phase 2)
#define CLIP_FPS 12

// Delay between a play request and the shared A/V start time
#define PLAYBACK_START_LEAD_US (150 * 1000)

// RGB colour cycle step during playback
#define RGB_COLOR_STEP_MS 30
#define RGB_BRIGHTNESS    192

typedef enum {
    EVT_PLAY,       // Zigbee ON or console 'p'
    EVT_STOP,       // Zigbee OFF or console 's'
    EVT_BLINK_JOINED,
    EVT_BLINK_REJOINED,
} app_event_t;

// All requests go through this queue to the playback task, which is the only
// task that touches the players and the RGB LED. Created before Zigbee starts,
// so an ON that arrives while media is still loading waits instead of being lost.
static QueueHandle_t s_events;

static const uint8_t *g_video_data = NULL;
static size_t g_video_size = 0;
static const uint8_t *g_audio_data = NULL;
static size_t g_audio_size = 0;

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

/**
 * Play the clip with the LED cycling. Returns true if it ran to the end,
 * false if it was stopped or could not start.
 */
static bool play_clip(void)
{
    // Video and audio share one start time, far enough ahead for both
    // players to set up (decoder, first frame, I2S preload).
    const int64_t start_us = esp_timer_get_time() + PLAYBACK_START_LEAD_US;
    bool started = false;

    if (g_video_data) {
        esp_err_t ret = mjpeg_player_play(g_video_data, g_video_size, CLIP_FPS, start_us);
        if (ret == ESP_OK) {
            started = true;
        } else {
            ESP_LOGE(TAG, "Video failed to start: %s", esp_err_to_name(ret));
        }
    }
    if (g_audio_data) {
        esp_err_t ret = audio_player_play(g_audio_data, g_audio_size, start_us);
        if (ret == ESP_OK) {
            started = true;
        } else {
            ESP_LOGE(TAG, "Audio failed to start: %s", esp_err_to_name(ret));
        }
    }
    if (!started) {
        ESP_LOGW(TAG, "Nothing to play - check the media cache");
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
            if (evt == EVT_PLAY) {
                ESP_LOGI(TAG, "Already playing, ON ignored");
            }
            // Blink requests are dropped while the LED is busy cycling.
        }
        Set_RGB_From_Data(color, RGB_BRIGHTNESS);
        color = (color + 1) % RGB_DATA_SIZE;
    }
    RGB_Off();
    return true;
}

static void playback_task(void *arg)
{
    app_event_t evt;
    while (1) {
        xQueueReceive(s_events, &evt, portMAX_DELAY);
        switch (evt) {
        case EVT_PLAY:
            ESP_LOGI(TAG, "Playing clip");
            play_clip();
            // Report OFF whether it finished, was stopped or failed, so the
            // coordinator's switch always matches what the device is doing.
            zigbee_set_on_off(false);
            break;
        case EVT_STOP:
            break;   // nothing playing
        case EVT_BLINK_JOINED:
            blink(0, 255, 0, 3, 200);
            break;
        case EVT_BLINK_REJOINED:
            blink(0, 255, 0, 2, 100);
            break;
        }
    }
}

static void on_zigbee_on_off(bool on)
{
    ESP_LOGI(TAG, "Zigbee %s", on ? "ON" : "OFF");
    post_event(on ? EVT_PLAY : EVT_STOP);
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
 *   p = play, s = stop, 0-9 = volume 0-90 %, f = volume 100 %
 */
static void console_task(void *arg)
{
    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    if (usb_serial_jtag_driver_install(&cfg) != ESP_OK) {
        ESP_LOGW(TAG, "Debug console unavailable");
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "Debug console ready: p = play, s = stop, 0-9/f = volume");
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
        } else if (c == 'f' || (c >= '0' && c <= '9')) {
            uint8_t vol = (c == 'f') ? 100 : (c - '0') * 10;
            audio_player_set_volume(vol);
            ESP_LOGI(TAG, "Console: volume %u%%", vol);
        }
    }
}

/** Make sure the clip is in the flash cache (copying it from SD if needed) and map it. */
static void load_media(void)
{
    esp_err_t ret = media_cache_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Media cache unavailable (%s) - is there a 'media' partition?",
                 esp_err_to_name(ret));
        return;
    }

    bool video_cached = false, audio_cached = false;
    media_cache_check_status(&video_cached, &audio_cached);
    if (!(video_cached && audio_cached)) {
        ESP_LOGI(TAG, "Copying media from SD card to flash");
        SD_Init();   // after LCD_Init: they share SPI2
        media_cache_config_t cache_config = {
            .video_sd_path = SD_VIDEO_PATH,
            .audio_sd_path = SD_AUDIO_PATH,
            .force_reload = false,
        };
        ret = media_cache_load_from_sd(&cache_config);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Copy failed (%s) - are %s and %s on the SD card?",
                     esp_err_to_name(ret), SD_VIDEO_PATH, SD_AUDIO_PATH);
        }
    }

    if (media_cache_get_video_ptr(&g_video_data, &g_video_size) != ESP_OK) {
        g_video_data = NULL;
    }
    if (media_cache_get_audio_ptr(&g_audio_data, &g_audio_size) != ESP_OK) {
        g_audio_data = NULL;
    }
    ESP_LOGI(TAG, "Media: video %zu bytes, audio %zu bytes", g_video_size, g_audio_size);
}

void app_main(void)
{
    RGB_Init();
    RGB_Off();

    s_events = xQueueCreate(8, sizeof(app_event_t));

    // Callbacks first, so no Zigbee event is missed during the rest of startup.
    zigbee_register_on_off_callback(on_zigbee_on_off);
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
    load_media();

    xTaskCreate(playback_task, "playback", 4096, NULL, 5, NULL);
    xTaskCreate(console_task, "console", 3072, NULL, 2, NULL);
    ESP_LOGI(TAG, "Ready - waiting for Zigbee ON");
}
