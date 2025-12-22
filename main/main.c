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
    
    // LVGL demo - DISABLED
    // printf("Initializing LVGL...\n");
    // LVGL_Init();
    // printf("Starting LVGL example...\n");
    // Lvgl_Example1();
    
    // Start MJPEG playback - try embedded video first, fallback to SD card
    // Embedded video symbols (from CMakeLists.txt target_add_binary_data)
    extern const char bruce_mjpeg_start[] asm("_binary_bruce_mjpeg_start");
    extern const char bruce_mjpeg_end[] asm("_binary_bruce_mjpeg_end");
    
    size_t embedded_video_size = bruce_mjpeg_end - bruce_mjpeg_start;
    
    if (embedded_video_size > 0) {
        printf("Found embedded video (size: %zu bytes), playing from flash...\n", embedded_video_size);
        esp_err_t ret = mjpeg_player_play_from_memory(
            (const uint8_t *)bruce_mjpeg_start, 
            embedded_video_size, 
            true  // Loop the video
        );
        
        if (ret == ESP_OK) {
            printf("MJPEG player started successfully from embedded video!\n");
        } else {
            printf("Failed to start MJPEG player from embedded video: %s\n", esp_err_to_name(ret));
            printf("Falling back to SD card...\n");
            
            // Fallback to SD card
            if (SDCard_Size > 0) {
                const char *video_file = "/sdcard/bruce.mjpeg";
                ret = mjpeg_player_play(video_file, true);
                if (ret == ESP_OK) {
                    printf("MJPEG player started from SD card!\n");
                } else {
                    printf("Failed to start MJPEG player from SD card: %s\n", esp_err_to_name(ret));
                }
            }
        }
    } else if (SDCard_Size > 0) {
        // No embedded video, try SD card
        printf("No embedded video found, trying SD card...\n");
        const char *video_file = "/sdcard/bruce.mjpeg";
        esp_err_t ret = mjpeg_player_play(video_file, true);
        if (ret == ESP_OK) {
            printf("MJPEG player started from SD card!\n");
        } else {
            printf("Failed to start MJPEG player: %s\n", esp_err_to_name(ret));
            printf("Please ensure bruce.mjpeg exists in the SD card root directory.\n");
        }
    } else {
        printf("No video source available (no embedded video, SD card not initialized)\n");
    }
    
    printf("All demos initialized. Running...\n");
    
    // Main loop
    while (1) {
        // MJPEG player runs in its own task, just delay here
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
