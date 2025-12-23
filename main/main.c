#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
// #include "RGB.h"
#include "SD_SPI.h"
#include "ST7789.h"
// #include "LVGL_Driver.h"  // LVGL demo disabled
// #include "LVGL_Example.h"  // LVGL demo disabled
// #include "lvgl.h"  // LVGL demo disabled
#include "MJPEG_Player.h"
#include "Audio_Player.h"

void app_main(void)
{
    printf("Hello World\n");
    
    // Initialize RGB LED
    // RGB_Init();
    
    // Start RGB demo
    // RGB_Example();
    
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
    
    // Start MJPEG playback from embedded video (flash)
    // Embedded video symbols (from CMakeLists.txt target_add_binary_data)
    extern const char bruce_mjpeg_start[] asm("_binary_bruce_mjpeg_start");
    extern const char bruce_mjpeg_end[] asm("_binary_bruce_mjpeg_end");
    
    size_t embedded_video_size = bruce_mjpeg_end - bruce_mjpeg_start;
    
    if (embedded_video_size > 0) {
        printf("Found embedded video (size: %zu bytes), preparing to play from flash...\n", embedded_video_size);
        esp_err_t ret = mjpeg_player_play(
            (const uint8_t *)bruce_mjpeg_start, 
            embedded_video_size, 
            true  // Loop the video
        );
        
        if (ret == ESP_OK) {
            printf("MJPEG player started successfully from embedded video!\n");
            video_ready = true;
        } else {
            printf("Failed to start MJPEG player from embedded video: %s\n", esp_err_to_name(ret));
        }
    } else {
        printf("No embedded video found\n");
    }
    
    // Play bruce.wav from embedded audio (flash)
    // Embedded audio symbols (from CMakeLists.txt target_add_binary_data)
    extern const char bruce_wav_start[] asm("_binary_bruce_wav_start");
    extern const char bruce_wav_end[] asm("_binary_bruce_wav_end");
    
    size_t embedded_audio_size = bruce_wav_end - bruce_wav_start;
    
    if (audio_ret == ESP_OK && embedded_audio_size > 0) {
        printf("Found embedded audio (size: %zu bytes), preparing to play from flash...\n", embedded_audio_size);
        esp_err_t ret = audio_player_play(
            (const uint8_t *)bruce_wav_start,
            embedded_audio_size,
            true  // Loop to match video
        );
        
        if (ret == ESP_OK) {
            printf("Audio playback started successfully from embedded flash!\n");
            audio_ready = true;
        } else {
            printf("Failed to start audio playback from flash: %s\n", esp_err_to_name(ret));
        }
    } else {
        printf("No embedded audio found\n");
    }
    
    // Log playback status
    if (video_ready && audio_ready) {
        printf("Starting synchronized playback...\n");
    } else {
        printf("Warning: Playback status - video: %s, audio: %s\n", 
               video_ready ? "ready" : "not ready",
               audio_ready ? "ready" : "not ready");
    }
    
    printf("All demos initialized. Running...\n");
    
    // Main loop
    while (1) {
        // MJPEG player runs in its own task, just delay here
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
