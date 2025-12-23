#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "RGB.h"
#include "SD_SPI.h"
#include "ST7789.h"
// #include "LVGL_Driver.h"  // LVGL demo disabled
// #include "LVGL_Example.h"  // LVGL demo disabled
// #include "lvgl.h"  // LVGL demo disabled
#include "MJPEG_Player.h"
#include "Audio_Player.h"
#include "Media_Cache.h"
#include "esp_random.h"
#include "esp_log.h"

static const char *TAG = "MAIN";

// RGB pulsating configuration
#define RGB_COLOR_STEP_MS    30    // Time between color changes (controls speed)

// Set to 1 to use flash cache (load from SD card once, play from flash)
// Set to 0 to use embedded media (compile-time embedded in flash)
#define USE_FLASH_CACHE 1

// SD card paths for media files (when using flash cache)
#define SD_VIDEO_PATH "/sdcard/bruce.mjpeg"
#define SD_AUDIO_PATH "/sdcard/bruce.wav"

// Random wait configuration between playback loops (in seconds)
#define LOOP_WAIT_MIN_SEC  5
#define LOOP_WAIT_MAX_SEC  15

void app_main(void)
{
    printf("Hello World\n");
    
    // Initialize RGB LED
    printf("Initializing RGB LED...\n");
    RGB_Init();
    RGB_Off();  // Start with LED off
    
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
    
    // LVGL demo - DISABLED
    // printf("Initializing LVGL...\n");
    // LVGL_Init();
    // printf("Starting LVGL example...\n");
    // Lvgl_Example1();
    
    // Start both players - they will stay in sync naturally:
    // - Audio: I2S hardware plays at exact sample rate (16000 Hz)
    // - Video: Per-frame timing targets 12 FPS (83.33ms/frame)
    // Both are ~7.2 seconds from the same source, so they stay synchronized
    bool video_ready = false;
    bool audio_ready = false;
    
    const uint8_t *video_data = NULL;
    size_t video_size = 0;
    const uint8_t *audio_data = NULL;
    size_t audio_size = 0;

#if USE_FLASH_CACHE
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
        if (media_cache_get_video_ptr(&video_data, &video_size) == ESP_OK) {
            printf("Video cached: %zu bytes at %p\n", video_size, video_data);
        }
        if (media_cache_get_audio_ptr(&audio_data, &audio_size) == ESP_OK) {
            printf("Audio cached: %zu bytes at %p\n", audio_size, audio_data);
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
    
#else
    // === Embedded Mode ===
    // Use compile-time embedded media (original behavior)
    
    printf("\n=== Embedded Mode ===\n");
    printf("Using compile-time embedded media from flash.\n\n");
    
    // Embedded video symbols (from CMakeLists.txt target_add_binary_data)
    extern const char bruce_mjpeg_start[] asm("_binary_bruce_mjpeg_start");
    extern const char bruce_mjpeg_end[] asm("_binary_bruce_mjpeg_end");
    
    // Embedded audio symbols (from CMakeLists.txt target_add_binary_data)
    extern const char bruce_wav_start[] asm("_binary_bruce_wav_start");
    extern const char bruce_wav_end[] asm("_binary_bruce_wav_end");
    
    video_data = (const uint8_t *)bruce_mjpeg_start;
    video_size = bruce_mjpeg_end - bruce_mjpeg_start;
    audio_data = (const uint8_t *)bruce_wav_start;
    audio_size = bruce_wav_end - bruce_wav_start;
    
    printf("Embedded video: %zu bytes\n", video_size);
    printf("Embedded audio: %zu bytes\n", audio_size);
#endif
    
    // Check if we have media to play
    video_ready = (video_data != NULL && video_size > 0);
    audio_ready = (audio_ret == ESP_OK && audio_data != NULL && audio_size > 0);
    
    if (!video_ready && !audio_ready) {
        printf("No media available to play!\n");
        while (1) {
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
    }
    
    printf("\n=== Coordinated Playback Mode ===\n");
    printf("Video: %s (%zu bytes)\n", video_ready ? "ready" : "not available", video_size);
    printf("Audio: %s (%zu bytes)\n", audio_ready ? "ready" : "not available", audio_size);
    printf("Random wait between loops: %d-%d seconds\n", LOOP_WAIT_MIN_SEC, LOOP_WAIT_MAX_SEC);
    printf("\nStarting playback loop...\n");
    
    // Main playback loop - coordinated from here
    uint32_t loop_count = 0;
    while (1) {
        loop_count++;
        ESP_LOGI(TAG, "=== Playback loop #%lu ===", (unsigned long)loop_count);
        
        // Start both players simultaneously (players run once, looping handled here)
        if (video_ready) {
            esp_err_t ret = mjpeg_player_play(video_data, video_size);
            if (ret != ESP_OK) {
                ESP_LOGE(TAG, "Failed to start video: %s", esp_err_to_name(ret));
            }
        }
        
        if (audio_ready) {
            esp_err_t ret = audio_player_play(audio_data, audio_size);
            if (ret != ESP_OK) {
                ESP_LOGE(TAG, "Failed to start audio: %s", esp_err_to_name(ret));
            }
        }
        
        // Wait for both players to finish
        ESP_LOGI(TAG, "Waiting for playback to complete...");
        while (mjpeg_player_is_playing() || audio_player_is_playing()) {
            vTaskDelay(pdMS_TO_TICKS(100));  // Check every 100ms
        }
        ESP_LOGI(TAG, "Playback complete");
        
        // Random wait before next loop (5-15 seconds) with pulsating RGB
        uint32_t wait_sec = LOOP_WAIT_MIN_SEC + (esp_random() % (LOOP_WAIT_MAX_SEC - LOOP_WAIT_MIN_SEC + 1));
        uint32_t wait_ms = wait_sec * 1000;
        ESP_LOGI(TAG, "Waiting %lu seconds with RGB color cycle...", (unsigned long)wait_sec);
        
        // Cycle through RGB_Data colors during wait
        uint32_t elapsed_ms = 0;
        uint8_t color_index = 0;
        while (elapsed_ms < wait_ms) {
            // Use RGB_Data colors with full brightness (3x multiplier like RGB_Example)
            Set_RGB_From_Data(color_index, 192);  // brightness = 192 (3x the base 64)
            
            color_index++;
            if (color_index >= RGB_DATA_SIZE) {
                color_index = 0;
            }
            
            vTaskDelay(pdMS_TO_TICKS(RGB_COLOR_STEP_MS));
            elapsed_ms += RGB_COLOR_STEP_MS;
        }
        
        // Turn off RGB before next playback
        RGB_Off();
        ESP_LOGI(TAG, "Starting next loop...");
    }
}
