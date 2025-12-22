#include "MJPEG_Player.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_ops.h"
#include "esp_jpeg_dec.h"
#include "esp_jpeg_common.h"

static const char *TAG = "MJPEG_PLAYER";

// MJPEG frame markers
#define JPEG_SOI_MARKER  0xFFD8  // Start of Image
#define JPEG_EOI_MARKER  0xFFD9  // End of Image

// Frame buffer for decoded JPEG
static uint8_t *frame_buffer = NULL;
static bool is_playing = false;
static TaskHandle_t player_task_handle = NULL;
static jpeg_dec_handle_t jpeg_dec_handle = NULL;

/**
 * @brief Find the next JPEG frame in the MJPEG stream
 */
static size_t find_next_frame(FILE *file, uint8_t *buffer, size_t buffer_size) {
    size_t pos = 0;
    int c;
    
    // Look for JPEG start marker (0xFF 0xD8)
    while (pos < buffer_size - 1) {
        c = fgetc(file);
        if (c == EOF) return 0;
        
        buffer[pos++] = (uint8_t)c;
        
        if (pos >= 2 && buffer[pos-2] == 0xFF && buffer[pos-1] == 0xD8) {
            // Found start of JPEG frame, now find end
            while (pos < buffer_size - 1) {
                c = fgetc(file);
                if (c == EOF) {
                    // End of file, return what we have
                    return pos;
                }
                buffer[pos++] = (uint8_t)c;
                
                // Check for end marker (0xFF 0xD9)
                if (pos >= 2 && buffer[pos-2] == 0xFF && buffer[pos-1] == 0xD9) {
                    return pos;  // Complete frame found
                }
            }
            return pos;  // Buffer full, return partial frame
        }
    }
    return 0;
}

/**
 * @brief Player task that reads and displays MJPEG frames
 */
static void mjpeg_player_task(void *pvParameters) {
    const char *filename = (const char *)pvParameters;
    FILE *file = NULL;
    uint8_t *jpeg_buffer = NULL;
    size_t jpeg_buffer_size = 64 * 1024;  // 64KB buffer for JPEG data
    bool loop = true;  // Default to looping
    
    ESP_LOGI(TAG, "Starting MJPEG player task for: %s", filename);
    
    // Allocate JPEG input buffer
    jpeg_buffer = (uint8_t *)heap_caps_malloc(jpeg_buffer_size, MALLOC_CAP_DMA);
    if (jpeg_buffer == NULL) {
        ESP_LOGE(TAG, "Failed to allocate JPEG buffer");
        is_playing = false;
        vTaskDelete(NULL);
        return;
    }
    
    // Frame buffer will be allocated dynamically based on image size
    size_t frame_buf_size = 0;
    frame_buffer = NULL;
    
    // Initialize JPEG decoder with RGB565 output format
    jpeg_dec_config_t dec_cfg = DEFAULT_JPEG_DEC_CONFIG();
    dec_cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;  // Little endian RGB565 (colors correct)
    dec_cfg.rotate = JPEG_ROTATE_0D;
    dec_cfg.block_enable = false;
    
    jpeg_error_t ret = jpeg_dec_open(&dec_cfg, &jpeg_dec_handle);
    if (ret != JPEG_ERR_OK) {
        ESP_LOGE(TAG, "Failed to open JPEG decoder: error code %d", ret);
        free(jpeg_buffer);
        is_playing = false;
        vTaskDelete(NULL);
        return;
    }
    
    while (is_playing) {
        // Open file
        file = fopen(filename, "rb");
        if (file == NULL) {
            ESP_LOGE(TAG, "Failed to open file: %s", filename);
            break;
        }
        
        ESP_LOGI(TAG, "Playing MJPEG file: %s", filename);
        
        // Read and display frames
        while (is_playing) {
            // Find next JPEG frame
            size_t frame_size = find_next_frame(file, jpeg_buffer, jpeg_buffer_size);
            if (frame_size == 0) {
                // End of file or error
                break;
            }
            
            // Decode JPEG frame using ESP_NEW_JPEG
            jpeg_error_t decode_ret = JPEG_ERR_OK;
            
            // Setup I/O structure for decoder
            jpeg_dec_io_t jpeg_io = {
                .inbuf = jpeg_buffer,
                .inbuf_len = frame_size,
                .inbuf_remain = 0,
                .outbuf = frame_buffer,
                .out_size = frame_buf_size,
            };
            
            // Parse JPEG header to get image dimensions
            jpeg_dec_header_info_t jpeg_header;
            decode_ret = jpeg_dec_parse_header(jpeg_dec_handle, &jpeg_io, &jpeg_header);
            
            if (decode_ret != JPEG_ERR_OK) {
                ESP_LOGW(TAG, "Failed to parse JPEG header: error code %d", decode_ret);
                continue;
            }
            
            // Get required output buffer size (may change after header parse)
            int outbuf_len = 0;
            jpeg_dec_get_outbuf_len(jpeg_dec_handle, &outbuf_len);
            
            // Allocate or reallocate frame buffer if needed (size may vary between frames)
            if (frame_buffer == NULL || outbuf_len > frame_buf_size) {
                if (frame_buffer != NULL) {
                    jpeg_free_align(frame_buffer);
                }
                frame_buf_size = outbuf_len;
                frame_buffer = (uint8_t *)jpeg_calloc_align(frame_buf_size, 16);
                if (frame_buffer == NULL) {
                    ESP_LOGE(TAG, "Failed to allocate frame buffer: %d bytes", outbuf_len);
                    continue;
                }
            }
            
            // Update I/O structure with correct output buffer
            jpeg_io.outbuf = frame_buffer;
            jpeg_io.out_size = outbuf_len;
            
            // Decode JPEG frame
            decode_ret = jpeg_dec_process(jpeg_dec_handle, &jpeg_io);
            
            if (decode_ret == JPEG_ERR_OK && jpeg_header.width > 0 && jpeg_header.height > 0) {
                int img_width = jpeg_header.width;
                int img_height = jpeg_header.height;
                
                // Log dimensions occasionally for debugging
                static int log_counter = 0;
                if (log_counter++ % 60 == 0) {  // Log every 60 frames
                    ESP_LOGI(TAG, "Frame: %dx%d, LCD: %dx%d, Offset: (%d,%d)", 
                             img_width, img_height, EXAMPLE_LCD_H_RES, EXAMPLE_LCD_V_RES, Offset_X, Offset_Y);
                }
                
                // Video should be pre-transposed to 172x320, so no transpose needed
                // LCD driver expects: x_end and y_end are EXCLUSIVE (one past the last pixel)
                // The panel needs an offset because it's 240 pixels wide, but only 172 are visible
                int x_start = Offset_X;  // Offset centers 172-pixel area on 240-pixel controller
                int y_start = Offset_Y;
                int x_end = x_start + img_width;   // Exclusive end: x_start + 172
                int y_end = y_start + img_height;   // Exclusive end: y_start + 320
                
                esp_lcd_panel_draw_bitmap(panel_handle, x_start, y_start, x_end, y_end, frame_buffer);
            } else {
                ESP_LOGW(TAG, "JPEG decode failed: error code %d", decode_ret);
            }
            
            // Small delay to control frame rate (adjust for desired FPS)
            vTaskDelay(pdMS_TO_TICKS(33));  // ~30 FPS
        }
        
        fclose(file);
        file = NULL;
        
        if (!loop) {
            break;
        }
        
        ESP_LOGI(TAG, "Looping video...");
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    
    // Cleanup
    if (file) {
        fclose(file);
    }
    if (jpeg_buffer) {
        free(jpeg_buffer);
    }
    if (frame_buffer) {
        jpeg_free_align(frame_buffer);
        frame_buffer = NULL;
    }
    if (jpeg_dec_handle) {
        jpeg_dec_close(jpeg_dec_handle);
        jpeg_dec_handle = NULL;
    }
    
    is_playing = false;
    player_task_handle = NULL;
    ESP_LOGI(TAG, "MJPEG player task ended");
    vTaskDelete(NULL);
}

esp_err_t mjpeg_player_init(void) {
    ESP_LOGI(TAG, "Initializing MJPEG player");
    // JPEG decoder is initialized automatically when first used
    return ESP_OK;
}

esp_err_t mjpeg_player_play(const char *filename, bool loop) {
    if (is_playing) {
        ESP_LOGW(TAG, "Player already playing, stopping first");
        mjpeg_player_stop();
        vTaskDelay(pdMS_TO_TICKS(100));  // Wait for task to stop
    }
    
    // Check if file exists
    struct stat file_stat;
    if (stat(filename, &file_stat) != 0) {
        ESP_LOGE(TAG, "File not found: %s", filename);
        return ESP_ERR_NOT_FOUND;
    }
    
    ESP_LOGI(TAG, "Starting playback: %s (size: %ld bytes)", filename, file_stat.st_size);
    
    is_playing = true;
    
    // Create player task
    // Use xTaskCreate for single-core compatibility (ESP32-C6 only has core 0)
    BaseType_t ret = xTaskCreate(
        mjpeg_player_task,
        "mjpeg_player",
        8192,  // Stack size
        (void *)filename,
        5,     // Priority
        &player_task_handle
    );
    
    if (ret != pdPASS) {
        ESP_LOGE(TAG, "Failed to create player task");
        is_playing = false;
        return ESP_ERR_NO_MEM;
    }
    
    return ESP_OK;
}

esp_err_t mjpeg_player_stop(void) {
    if (!is_playing) {
        return ESP_OK;
    }
    
    ESP_LOGI(TAG, "Stopping MJPEG player");
    is_playing = false;
    
    // Wait for task to finish (with timeout)
    if (player_task_handle != NULL) {
        int timeout = 100;  // 10 seconds timeout
        while (player_task_handle != NULL && timeout-- > 0) {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
    
    return ESP_OK;
}

bool mjpeg_player_is_playing(void) {
    return is_playing;
}

