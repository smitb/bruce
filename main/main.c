#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "RGB.h"
#include "SD_SPI.h"
#include "ST7789.h"
#include "MJPEG_Player.h"
#include "Audio_Player.h"
#include "Media_Cache.h"
#include "Zigbee.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "driver/usb_serial_jtag.h"

static const char *TAG = "MAIN";

// SD card paths for media files (when using flash cache)
#define SD_VIDEO_PATH "/sdcard/bruce.mjpeg"
#define SD_AUDIO_PATH "/sdcard/bruce.wav"

// Frame rate the cached clip was encoded at (moves into the media header in v2 phase 2)
#define CLIP_FPS 12

// Delay between a play request and the shared A/V start time
#define PLAYBACK_START_LEAD_US (150 * 1000)

// Global media pointers for Zigbee-triggered playback
static const uint8_t *g_video_data = NULL;
static size_t g_video_size = 0;
static const uint8_t *g_audio_data = NULL;
static size_t g_audio_size = 0;
static bool g_video_ready = false;
static bool g_audio_ready = false;

// Playback state
static volatile bool g_playback_requested = false;

// RGB cycling configuration during playback
#define RGB_COLOR_STEP_MS    30    // Time between color changes

/**
 * @brief Playback task - handles video/audio playback with RGB cycling
 * 
 * This task runs when playback is requested via Zigbee.
 * It plays video+audio while cycling the RGB LED, then turns off the switch.
 */
static void playback_task(void *arg)
{
    ESP_LOGI(TAG, "Playback task started");
    
    while (1) {
        // Wait for playback request
        while (!g_playback_requested) {
            vTaskDelay(pdMS_TO_TICKS(50));
        }
        
        ESP_LOGI(TAG, "Starting playback with RGB cycle...");
        ESP_LOGI(TAG, "Media status: video_ready=%d (%zu bytes), audio_ready=%d (%zu bytes)",
                 g_video_ready, g_video_size, g_audio_ready, g_audio_size);
        g_playback_requested = false;
        
        // Video and audio share one start time, far enough ahead for both
        // players to set up (decoder, first frame, I2S preload).
        const int64_t start_us = esp_timer_get_time() + PLAYBACK_START_LEAD_US;
        bool video_started = false;
        bool audio_started = false;
        
        if (g_video_ready) {
            esp_err_t ret = mjpeg_player_play(g_video_data, g_video_size, CLIP_FPS, start_us);
            if (ret != ESP_OK) {
                ESP_LOGE(TAG, "Failed to start video: %s", esp_err_to_name(ret));
            } else {
                ESP_LOGI(TAG, "Video playback started");
                video_started = true;
            }
        }
        
        // Start audio playback
        if (g_audio_ready) {
            esp_err_t ret = audio_player_play(g_audio_data, g_audio_size, start_us);
            if (ret != ESP_OK) {
                ESP_LOGE(TAG, "Failed to start audio: %s", esp_err_to_name(ret));
            } else {
                ESP_LOGI(TAG, "Audio playback started");
                audio_started = true;
            }
        }
        
        // Wait a bit for player tasks to start
        vTaskDelay(pdMS_TO_TICKS(100));
        
        // Only proceed if at least one player started
        if (!video_started && !audio_started) {
            ESP_LOGW(TAG, "No playback started - check media files");
            RGB_Off();
            zigbee_set_on_off(false);
            continue;
        }
        
        // Cycle RGB LED while video/audio is playing
        uint8_t color_index = 0;
        while (mjpeg_player_is_playing() || audio_player_is_playing()) {
            Set_RGB_From_Data(color_index, 192);  // brightness = 192 (3x the base 64)
            color_index++;
            if (color_index >= RGB_DATA_SIZE) {
                color_index = 0;
            }
            vTaskDelay(pdMS_TO_TICKS(RGB_COLOR_STEP_MS));
        }
        
        // Playback complete - turn off LED and switch
        ESP_LOGI(TAG, "Playback complete, turning off switch");
        RGB_Off();
        zigbee_set_on_off(false);  // Turn off the Zigbee switch
    }
}

/**
 * @brief Zigbee on/off callback - triggers video playback
 * 
 * Called when the Zigbee switch state changes.
 * When ON: signals playback task to start
 */
static void zigbee_playback_callback(bool on)
{
    if (on) {
        ESP_LOGI(TAG, "Zigbee ON received - requesting playback");
        g_playback_requested = true;
    } else {
        ESP_LOGI(TAG, "Zigbee OFF received");
    }
}

/**
 * @brief Debug console on the USB-Serial-JTAG port (the board's USB-C).
 *
 * Single-character commands, so playback can be tested from a laptop
 * without a Zigbee coordinator (see tools/devlog.py):
 *   p = play (same as Zigbee ON), s = stop,
 *   0-9 = volume 0-90 %, f = volume 100 %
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
        switch (c) {
        case 'p':
            ESP_LOGI(TAG, "Console: play");
            g_playback_requested = true;
            break;
        case 's':
            ESP_LOGI(TAG, "Console: stop");
            mjpeg_player_stop();
            audio_player_stop();
            break;
        case 'f':
            audio_player_set_volume(100);
            ESP_LOGI(TAG, "Console: volume 100%%");
            break;
        default:
            if (c >= '0' && c <= '9') {
                audio_player_set_volume((c - '0') * 10);
                ESP_LOGI(TAG, "Console: volume %d%%", (c - '0') * 10);
            }
            break;
        }
    }
}

void app_main(void)
{
    printf("Hello World\n");
    
    // Initialize RGB LED
    printf("Initializing RGB LED...\n");
    RGB_Init();
    RGB_Off();  // Start with LED off
    
    // Initialize and start Zigbee
    printf("Initializing Zigbee...\n");
    esp_err_t zb_ret = zigbee_init();
    if (zb_ret == ESP_OK) {
        zb_ret = zigbee_start();
        if (zb_ret == ESP_OK) {
            printf("Zigbee started! Put your coordinator in pairing mode.\n");
            printf("LED will blink 3 times when joined to a network.\n");
            printf("Control the LED via Zigbee On/Off commands.\n");
        } else {
            printf("Failed to start Zigbee: %s\n", esp_err_to_name(zb_ret));
        }
    } else {
        printf("Failed to initialize Zigbee: %s\n", esp_err_to_name(zb_ret));
    }
    
    // Initialize LCD
    printf("Initializing LCD...\n");
    LCD_Init();
    
    // Initialize SD Card (after LCD since they share SPI2 bus)
    printf("Initializing SD Card...\n");
    SD_Init();
    
    // Flash size demo
    Flash_Searching();
    
    // List SD card contents
    if (SDCard_Size > 0) {
        printf("SD Card initialized successfully. Size: %lu MB\n", SDCard_Size);
        printf("Listing SD card contents...\n");
        SD_ListFiles("/sdcard");
    } else {
        printf("SD Card Demo: SD card initialization failed. Cannot list files.\n");
        printf("Note: Make sure SD card is inserted and has proper pull-up resistors.\n");
    }
    
    // Initialize MJPEG Player
    printf("Initializing MJPEG Player...\n");
    mjpeg_player_init();
    
    // Initialize Audio Player
    printf("Initializing Audio Player...\n");
    esp_err_t audio_ret = audio_player_init();
    if (audio_ret == ESP_OK) {
        printf("Audio player initialized successfully!\n");
    } else {
        printf("Failed to initialize audio player: %s\n", esp_err_to_name(audio_ret));
    }
    
    // === Flash Cache Mode ===
    // Load media from SD card to flash (if not already cached), then play from flash
    // This avoids SD card conflicts during screen writes
    
    printf("\n=== Flash Cache Mode ===\n");
    printf("Media will be loaded from SD card to flash cache, then played from flash.\n");
    printf("This solves SD card conflicts during screen writes.\n\n");
    
    // Initialize the media cache system
    esp_err_t cache_ret = media_cache_init();
    if (cache_ret == ESP_OK) {
        // Check if media is already cached
        bool video_cached = false, audio_cached = false;
        media_cache_check_status(&video_cached, &audio_cached);
        
        if (video_cached && audio_cached) {
            printf("Media already cached in flash! Skipping SD card load.\n");
        } else {
            // Load media from SD card to flash cache
            printf("Loading media from SD card to flash cache...\n");
            printf("  Video: %s\n", SD_VIDEO_PATH);
            printf("  Audio: %s\n", SD_AUDIO_PATH);
            
            media_cache_config_t cache_config = {
                .video_sd_path = SD_VIDEO_PATH,
                .audio_sd_path = SD_AUDIO_PATH,
                .force_reload = false  // Set to true to always reload from SD
            };
            
            cache_ret = media_cache_load_from_sd(&cache_config);
            if (cache_ret != ESP_OK) {
                printf("Failed to load media to flash cache: %s\n", esp_err_to_name(cache_ret));
                printf("Make sure %s and %s exist on the SD card!\n", SD_VIDEO_PATH, SD_AUDIO_PATH);
            }
        }
        
        // Get pointers to cached media
        if (media_cache_get_video_ptr(&g_video_data, &g_video_size) == ESP_OK) {
            printf("Video cached: %zu bytes at %p\n", g_video_size, g_video_data);
        }
        if (media_cache_get_audio_ptr(&g_audio_data, &g_audio_size) == ESP_OK) {
            printf("Audio cached: %zu bytes at %p\n", g_audio_size, g_audio_data);
        }
        
        // Print cache status
        media_cache_status_t status;
        if (media_cache_get_status(&status) == ESP_OK) {
            printf("\nCache Status:\n");
            printf("  Partition size: %zu KB\n", status.partition_size / 1024);
            printf("  Video: %zu KB (%s)\n", status.video_size / 1024, status.video_cached ? "cached" : "not cached");
            printf("  Audio: %zu KB (%s)\n", status.audio_size / 1024, status.audio_cached ? "cached" : "not cached");
            printf("  Free space: %zu KB\n", status.free_space / 1024);
        }
    } else {
        printf("Failed to initialize media cache: %s\n", esp_err_to_name(cache_ret));
        printf("Make sure the partition table includes a 'media' partition!\n");
    }
    
    
    // Check media status
    g_video_ready = (g_video_data != NULL && g_video_size > 0);
    g_audio_ready = (audio_ret == ESP_OK && g_audio_data != NULL && g_audio_size > 0);
    
    // Register Zigbee callback for video playback
    zigbee_register_on_off_callback(zigbee_playback_callback);
    
    // Create playback task (handles video/audio with RGB cycling)
    xTaskCreate(playback_task, "playback", 4096, NULL, 5, NULL);
    xTaskCreate(console_task, "console", 3072, NULL, 2, NULL);
    
    printf("\n=== System Ready ===\n");
    printf("Video: %s (%zu bytes)\n", g_video_ready ? "ready" : "not available", g_video_size);
    printf("Audio: %s (%zu bytes)\n", g_audio_ready ? "ready" : "not available", g_audio_size);
    printf("\n");
    printf("Waiting for Zigbee commands...\n");
    printf("  - Put your Zigbee coordinator in pairing mode\n");
    printf("  - LED blinks 3x green when joined to network\n");
    printf("  - Send ON to play bruce.mjpeg + bruce.wav (with RGB cycle)\n");
    printf("  - Switch auto-turns OFF when playback finishes\n");
    printf("\n");
    
    // Idle loop - Zigbee task runs in background and handles commands
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        
        // Optional: Show status periodically
        static uint32_t idle_count = 0;
        idle_count++;
        if (idle_count % 60 == 0) {  // Every 60 seconds
            ESP_LOGI(TAG, "System idle. Zigbee %s. Switch %s. Video %s. Audio %s.",
                     zigbee_is_connected() ? "connected" : "not connected",
                     zigbee_light_get_state() ? "ON" : "OFF",
                     mjpeg_player_is_playing() ? "playing" : "stopped",
                     audio_player_is_playing() ? "playing" : "stopped");
        }
    }
}
