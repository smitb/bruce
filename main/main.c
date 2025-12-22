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
    
    // Start MJPEG playback (only if SD card was successfully initialized)
    if (SDCard_Size > 0) {
        printf("Starting MJPEG playback: bruce.mjpeg\n");
        
        const char *video_file = "/sdcard/bruce.mjpeg";
        esp_err_t ret = mjpeg_player_play(video_file, true);  // Loop the video
        
        if (ret == ESP_OK) {
            printf("MJPEG player started successfully!\n");
        } else {
            printf("Failed to start MJPEG player: %s\n", esp_err_to_name(ret));
            printf("Please ensure bruce.mjpeg exists in the SD card root directory.\n");
        }
    }
    
    printf("All demos initialized. Running...\n");
    
    // Main loop
    while (1) {
        // MJPEG player runs in its own task, just delay here
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
