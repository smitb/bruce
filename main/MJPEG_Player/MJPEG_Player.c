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
#include "esp_timer.h"

static const char *TAG = "MJPEG_PLAYER";

// Performance statistics structure
typedef struct {
    uint32_t frame_count;
    int64_t total_file_read_us;
    int64_t total_header_parse_us;
    int64_t total_decode_us;
    int64_t total_display_us;
    int64_t total_frame_us;
    int64_t total_buffer_copy_us;  // Time spent in nested loops copying data
    int64_t min_file_read_us;
    int64_t max_file_read_us;
    int64_t min_header_parse_us;
    int64_t max_header_parse_us;
    int64_t min_decode_us;
    int64_t max_decode_us;
    int64_t min_display_us;
    int64_t max_display_us;
    int64_t min_frame_us;
    int64_t max_frame_us;
    int64_t min_buffer_copy_us;
    int64_t max_buffer_copy_us;
    uint32_t total_bytes_copied;  // Total bytes copied in buffer operations
} perf_stats_t;

static perf_stats_t perf_stats = {0};

/**
 * @brief Print performance statistics and reset for next playback
 */
static void print_and_reset_stats(void) {
    if (perf_stats.frame_count > 0) {
        ESP_LOGI(TAG, "========================================");
        ESP_LOGI(TAG, "MJPEG Player Performance Statistics");
        ESP_LOGI(TAG, "========================================");
        ESP_LOGI(TAG, "Total frames processed: %lu", perf_stats.frame_count);
        ESP_LOGI(TAG, "");
        ESP_LOGI(TAG, "File Read (per frame):");
        ESP_LOGI(TAG, "  Average: %.2f ms (%.2f us)", 
                 (float)perf_stats.total_file_read_us / perf_stats.frame_count / 1000.0f,
                 (float)perf_stats.total_file_read_us / perf_stats.frame_count);
        ESP_LOGI(TAG, "  Min:     %.2f ms (%.2f us)", 
                 (float)perf_stats.min_file_read_us / 1000.0f, (float)perf_stats.min_file_read_us);
        ESP_LOGI(TAG, "  Max:     %.2f ms (%.2f us)", 
                 (float)perf_stats.max_file_read_us / 1000.0f, (float)perf_stats.max_file_read_us);
        ESP_LOGI(TAG, "");
        ESP_LOGI(TAG, "Header Parse (per frame):");
        ESP_LOGI(TAG, "  Average: %.2f ms (%.2f us)", 
                 (float)perf_stats.total_header_parse_us / perf_stats.frame_count / 1000.0f,
                 (float)perf_stats.total_header_parse_us / perf_stats.frame_count);
        ESP_LOGI(TAG, "  Min:     %.2f ms (%.2f us)", 
                 (float)perf_stats.min_header_parse_us / 1000.0f, (float)perf_stats.min_header_parse_us);
        ESP_LOGI(TAG, "  Max:     %.2f ms (%.2f us)", 
                 (float)perf_stats.max_header_parse_us / 1000.0f, (float)perf_stats.max_header_parse_us);
        ESP_LOGI(TAG, "");
        ESP_LOGI(TAG, "JPEG Decode (per frame):");
        ESP_LOGI(TAG, "  Average: %.2f ms (%.2f us)", 
                 (float)perf_stats.total_decode_us / perf_stats.frame_count / 1000.0f,
                 (float)perf_stats.total_decode_us / perf_stats.frame_count);
        ESP_LOGI(TAG, "  Min:     %.2f ms (%.2f us)", 
                 (float)perf_stats.min_decode_us / 1000.0f, (float)perf_stats.min_decode_us);
        ESP_LOGI(TAG, "  Max:     %.2f ms (%.2f us)", 
                 (float)perf_stats.max_decode_us / 1000.0f, (float)perf_stats.max_decode_us);
        ESP_LOGI(TAG, "");
        ESP_LOGI(TAG, "Display Update (per frame):");
        ESP_LOGI(TAG, "  Average: %.2f ms (%.2f us)", 
                 (float)perf_stats.total_display_us / perf_stats.frame_count / 1000.0f,
                 (float)perf_stats.total_display_us / perf_stats.frame_count);
        ESP_LOGI(TAG, "  Min:     %.2f ms (%.2f us)", 
                 (float)perf_stats.min_display_us / 1000.0f, (float)perf_stats.min_display_us);
        ESP_LOGI(TAG, "  Max:     %.2f ms (%.2f us)", 
                 (float)perf_stats.max_display_us / 1000.0f, (float)perf_stats.max_display_us);
        ESP_LOGI(TAG, "");
        ESP_LOGI(TAG, "Buffer Copy (nested loops, per frame):");
        ESP_LOGI(TAG, "  Average: %.2f ms (%.2f us)", 
                 (float)perf_stats.total_buffer_copy_us / perf_stats.frame_count / 1000.0f,
                 (float)perf_stats.total_buffer_copy_us / perf_stats.frame_count);
        ESP_LOGI(TAG, "  Min:     %.2f ms (%.2f us)", 
                 (float)perf_stats.min_buffer_copy_us / 1000.0f, (float)perf_stats.min_buffer_copy_us);
        ESP_LOGI(TAG, "  Max:     %.2f ms (%.2f us)", 
                 (float)perf_stats.max_buffer_copy_us / 1000.0f, (float)perf_stats.max_buffer_copy_us);
        ESP_LOGI(TAG, "  Total bytes copied: %lu (%.2f KB)", 
                 perf_stats.total_bytes_copied, (float)perf_stats.total_bytes_copied / 1024.0f);
        ESP_LOGI(TAG, "  Average bytes/frame: %.2f (%.2f KB)", 
                 (float)perf_stats.total_bytes_copied / perf_stats.frame_count,
                 (float)perf_stats.total_bytes_copied / perf_stats.frame_count / 1024.0f);
        ESP_LOGI(TAG, "");
        ESP_LOGI(TAG, "Total Frame Processing (per frame):");
        ESP_LOGI(TAG, "  Average: %.2f ms (%.2f us)", 
                 (float)perf_stats.total_frame_us / perf_stats.frame_count / 1000.0f,
                 (float)perf_stats.total_frame_us / perf_stats.frame_count);
        ESP_LOGI(TAG, "  Min:     %.2f ms (%.2f us)", 
                 (float)perf_stats.min_frame_us / 1000.0f, (float)perf_stats.min_frame_us);
        ESP_LOGI(TAG, "  Max:     %.2f ms (%.2f us)", 
                 (float)perf_stats.max_frame_us / 1000.0f, (float)perf_stats.max_frame_us);
        ESP_LOGI(TAG, "");
        float avg_fps = 1000000.0f / ((float)perf_stats.total_frame_us / perf_stats.frame_count);
        ESP_LOGI(TAG, "Average FPS: %.2f", avg_fps);
        ESP_LOGI(TAG, "========================================");
    }
    
    // Reset statistics for next playback
    memset(&perf_stats, 0, sizeof(perf_stats_t));
}

// MJPEG frame markers
#define JPEG_SOI_MARKER  0xFFD8  // Start of Image
#define JPEG_EOI_MARKER  0xFFD9  // End of Image

// Frame buffer for decoded JPEG
static uint8_t *frame_buffer = NULL;
static bool is_playing = false;
static TaskHandle_t player_task_handle = NULL;
static jpeg_dec_handle_t jpeg_dec_handle = NULL;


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
        
        // Reset performance statistics for this playback session
        memset(&perf_stats, 0, sizeof(perf_stats_t));
        
        // Buffer management: we maintain a sliding window
        size_t buffer_pos = 0;  // Current amount of valid data in buffer
        
        // Read and display frames - use decoder's consumed bytes for frame detection!
        // MJPEG files start with a JPEG frame immediately, no need to search for markers
        while (is_playing) {
            int64_t frame_start_us = esp_timer_get_time();
            int64_t buffer_copy_time_us = 0;
            
            // Fill buffer with data from file
            int64_t file_read_start_us = esp_timer_get_time();
            size_t to_read = jpeg_buffer_size - buffer_pos;
            size_t bytes_read = fread(jpeg_buffer + buffer_pos, 1, to_read, file);
            int64_t file_read_time_us = esp_timer_get_time() - file_read_start_us;
            
            if (bytes_read == 0 && buffer_pos == 0) {
                // End of file
                break;
            }
            
            size_t available_bytes = buffer_pos + bytes_read;
            
            // Update file read statistics
            perf_stats.total_file_read_us += file_read_time_us;
            if (perf_stats.frame_count == 0 || file_read_time_us < perf_stats.min_file_read_us) {
                perf_stats.min_file_read_us = file_read_time_us;
            }
            if (file_read_time_us > perf_stats.max_file_read_us) {
                perf_stats.max_file_read_us = file_read_time_us;
            }
            
            if (available_bytes < 4) {
                // Not enough data for a JPEG header
                buffer_pos = available_bytes;
                continue;
            }
            
            // Decode JPEG frame using ESP_NEW_JPEG
            // Pass ENTIRE buffer to decoder - it will consume exactly one frame!
            jpeg_error_t decode_ret = JPEG_ERR_OK;
            
            // Setup I/O structure for decoder - pass entire available buffer
            jpeg_dec_io_t jpeg_io = {
                .inbuf = jpeg_buffer,
                .inbuf_len = available_bytes,  // Pass entire buffer, not just one frame!
                .inbuf_remain = 0,
                .outbuf = frame_buffer,
                .out_size = frame_buf_size,
            };
            
            // Parse JPEG header to get image dimensions
            int64_t header_parse_start_us = esp_timer_get_time();
            jpeg_dec_header_info_t jpeg_header;
            decode_ret = jpeg_dec_parse_header(jpeg_dec_handle, &jpeg_io, &jpeg_header);
            int64_t header_parse_time_us = esp_timer_get_time() - header_parse_start_us;
            
            if (decode_ret != JPEG_ERR_OK) {
                ESP_LOGW(TAG, "Failed to parse JPEG header: error code %d", decode_ret);
                // Skip a byte and try again (might be garbage data)
                if (available_bytes > 1) {
                    int64_t copy_start_us = esp_timer_get_time();
                    memmove(jpeg_buffer, jpeg_buffer + 1, available_bytes - 1);
                    buffer_copy_time_us += (esp_timer_get_time() - copy_start_us);
                    buffer_pos = available_bytes - 1;
                } else {
                    buffer_pos = 0;
                }
                continue;
            }
            
            // Update header parse statistics
            perf_stats.total_header_parse_us += header_parse_time_us;
            if (perf_stats.frame_count == 0 || header_parse_time_us < perf_stats.min_header_parse_us) {
                perf_stats.min_header_parse_us = header_parse_time_us;
            }
            if (header_parse_time_us > perf_stats.max_header_parse_us) {
                perf_stats.max_header_parse_us = header_parse_time_us;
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
            jpeg_io.inbuf_len = available_bytes;  // Still pass entire buffer
            
            // Decode JPEG frame
            int64_t decode_start_us = esp_timer_get_time();
            decode_ret = jpeg_dec_process(jpeg_dec_handle, &jpeg_io);
            int64_t decode_time_us = esp_timer_get_time() - decode_start_us;
            
            // Update decode statistics
            perf_stats.total_decode_us += decode_time_us;
            if (perf_stats.frame_count == 0 || decode_time_us < perf_stats.min_decode_us) {
                perf_stats.min_decode_us = decode_time_us;
            }
            if (decode_time_us > perf_stats.max_decode_us) {
                perf_stats.max_decode_us = decode_time_us;
            }
            
            // KEY INSIGHT: Decoder tells us exactly how many bytes it consumed!
            // inbuf_remain = bytes NOT consumed (remaining after this frame)
            // bytes_consumed = total bytes - remaining bytes
            size_t bytes_consumed = available_bytes - jpeg_io.inbuf_remain;
            
            // Update buffer copy statistics (for memmove operations)
            perf_stats.total_buffer_copy_us += buffer_copy_time_us;
            perf_stats.total_bytes_copied += bytes_consumed;
            if (perf_stats.frame_count == 0 || buffer_copy_time_us < perf_stats.min_buffer_copy_us) {
                perf_stats.min_buffer_copy_us = buffer_copy_time_us;
            }
            if (buffer_copy_time_us > perf_stats.max_buffer_copy_us) {
                perf_stats.max_buffer_copy_us = buffer_copy_time_us;
            }
            
            // Move remaining data (after consumed bytes) to start of buffer for next frame
            if (jpeg_io.inbuf_remain > 0) {
                int64_t copy_start_us = esp_timer_get_time();
                memmove(jpeg_buffer, jpeg_buffer + bytes_consumed, jpeg_io.inbuf_remain);
                buffer_copy_time_us += (esp_timer_get_time() - copy_start_us);
                buffer_pos = jpeg_io.inbuf_remain;
            } else {
                buffer_pos = 0;
            }
            
            if (decode_ret == JPEG_ERR_OK && jpeg_header.width > 0 && jpeg_header.height > 0) {
                int img_width = jpeg_header.width;
                int img_height = jpeg_header.height;
                
                // Video should be pre-transposed to 172x320, so no transpose needed
                // LCD driver expects: x_end and y_end are EXCLUSIVE (one past the last pixel)
                // The panel needs an offset because it's 240 pixels wide, but only 172 are visible
                int x_start = Offset_X;  // Offset centers 172-pixel area on 240-pixel controller
                int y_start = Offset_Y;
                int x_end = x_start + img_width;   // Exclusive end: x_start + 172
                int y_end = y_start + img_height;   // Exclusive end: y_start + 320
                
                // Display frame
                int64_t display_start_us = esp_timer_get_time();
                esp_lcd_panel_draw_bitmap(panel_handle, x_start, y_start, x_end, y_end, frame_buffer);
                int64_t display_time_us = esp_timer_get_time() - display_start_us;
                
                // Update display statistics
                perf_stats.total_display_us += display_time_us;
                if (perf_stats.frame_count == 0 || display_time_us < perf_stats.min_display_us) {
                    perf_stats.min_display_us = display_time_us;
                }
                if (display_time_us > perf_stats.max_display_us) {
                    perf_stats.max_display_us = display_time_us;
                }
            } else {
                ESP_LOGW(TAG, "JPEG decode failed: error code %d", decode_ret);
                // On decode failure, still use bytes_consumed to advance buffer
                // This prevents getting stuck on a bad frame
                if (bytes_consumed > 0 && bytes_consumed < available_bytes) {
                    int64_t copy_start_us = esp_timer_get_time();
                    memmove(jpeg_buffer, jpeg_buffer + bytes_consumed, available_bytes - bytes_consumed);
                    buffer_copy_time_us += (esp_timer_get_time() - copy_start_us);
                    buffer_pos = available_bytes - bytes_consumed;
                } else {
                    // If bytes_consumed is invalid, skip a byte and try again
                    if (available_bytes > 1) {
                        int64_t copy_start_us = esp_timer_get_time();
                        memmove(jpeg_buffer, jpeg_buffer + 1, available_bytes - 1);
                        buffer_copy_time_us += (esp_timer_get_time() - copy_start_us);
                        buffer_pos = available_bytes - 1;
                    } else {
                        buffer_pos = 0;
                    }
                }
                continue;
            }
            
            // Calculate total frame time
            int64_t frame_time_us = esp_timer_get_time() - frame_start_us;
            perf_stats.total_frame_us += frame_time_us;
            if (perf_stats.frame_count == 0 || frame_time_us < perf_stats.min_frame_us) {
                perf_stats.min_frame_us = frame_time_us;
            }
            if (frame_time_us > perf_stats.max_frame_us) {
                perf_stats.max_frame_us = frame_time_us;
            }
            
            perf_stats.frame_count++;
            
            // Small delay to control frame rate (adjust for desired FPS)
            vTaskDelay(pdMS_TO_TICKS(33));  // ~30 FPS
        }
        
        fclose(file);
        file = NULL;
        
        // Print performance statistics after this playback
        print_and_reset_stats();
        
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
    
    // Print any remaining statistics (in case playback was stopped mid-loop)
    print_and_reset_stats();
    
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

