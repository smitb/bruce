/**
 * @file Media_Cache.c
 * @brief Media Cache Implementation - Runtime Flash Storage
 */

#include "Media_Cache.h"
#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "esp_partition.h"
#include "spi_flash_mmap.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "MEDIA_CACHE";

// Cache header structure stored at the beginning of the partition
// Used to track what's cached and validate data integrity
typedef struct __attribute__((packed)) {
    uint32_t magic;              // Magic number to identify valid cache
    uint32_t version;            // Cache format version
    uint32_t video_offset;       // Offset of video data from partition start
    uint32_t video_size;         // Size of video data
    uint32_t video_crc;          // CRC32 of video data
    uint32_t audio_offset;       // Offset of audio data from partition start
    uint32_t audio_size;         // Size of audio data
    uint32_t audio_crc;          // CRC32 of audio data
    uint8_t reserved[32];        // Reserved for future use
} cache_header_t;

#define CACHE_MAGIC      0x4D454449  // "MEDI" in ASCII
#define CACHE_VERSION    1
#define HEADER_SIZE      sizeof(cache_header_t)
#define DATA_ALIGNMENT   4096        // Align data to flash sector boundary

// Static variables
static const esp_partition_t *media_partition = NULL;
static spi_flash_mmap_handle_t mmap_handle = 0;
static const void *mmap_ptr = NULL;
static cache_header_t cached_header = {0};
static bool is_initialized = false;

/**
 * @brief Calculate CRC32 of data (simple implementation)
 */
static uint32_t calculate_crc32(const uint8_t *data, size_t length) {
    uint32_t crc = 0xFFFFFFFF;
    for (size_t i = 0; i < length; i++) {
        crc ^= data[i];
        for (int j = 0; j < 8; j++) {
            crc = (crc >> 1) ^ (0xEDB88320 & -(crc & 1));
        }
    }
    return ~crc;
}

/**
 * @brief Read cache header from flash
 */
static esp_err_t read_cache_header(cache_header_t *header) {
    esp_err_t ret = esp_partition_read(media_partition, 0, header, HEADER_SIZE);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to read cache header: %s", esp_err_to_name(ret));
        return ret;
    }
    return ESP_OK;
}

/**
 * @brief Write cache header to flash
 */
static esp_err_t write_cache_header(const cache_header_t *header) {
    // Erase the first sector for header
    esp_err_t ret = esp_partition_erase_range(media_partition, 0, DATA_ALIGNMENT);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to erase header sector: %s", esp_err_to_name(ret));
        return ret;
    }
    
    ret = esp_partition_write(media_partition, 0, header, HEADER_SIZE);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to write cache header: %s", esp_err_to_name(ret));
        return ret;
    }
    return ESP_OK;
}

/**
 * @brief Validate cache header
 */
static bool is_header_valid(const cache_header_t *header) {
    return (header->magic == CACHE_MAGIC && header->version == CACHE_VERSION);
}

esp_err_t media_cache_init(void) {
    if (is_initialized) {
        ESP_LOGW(TAG, "Media cache already initialized");
        return ESP_OK;
    }
    
    ESP_LOGI(TAG, "Initializing media cache...");
    
    // Find the media partition (type 0x40 = custom data partition)
    media_partition = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA,
        0x40,  // Custom subtype for media
        "media"
    );
    
    if (media_partition == NULL) {
        ESP_LOGE(TAG, "Media partition not found! Check partition table.");
        return ESP_ERR_NOT_FOUND;
    }
    
    ESP_LOGI(TAG, "Found media partition:");
    ESP_LOGI(TAG, "  Address: 0x%08lx", (unsigned long)media_partition->address);
    ESP_LOGI(TAG, "  Size: %lu bytes (%lu KB)", 
             (unsigned long)media_partition->size, 
             (unsigned long)media_partition->size / 1024);
    
    // Memory map the partition for read access
    esp_err_t ret = spi_flash_mmap(
        media_partition->address,
        media_partition->size,
        SPI_FLASH_MMAP_DATA,
        &mmap_ptr,
        &mmap_handle
    );
    
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to memory map partition: %s", esp_err_to_name(ret));
        return ret;
    }
    
    ESP_LOGI(TAG, "Partition mapped at: %p", mmap_ptr);
    
    // Read existing cache header
    ret = read_cache_header(&cached_header);
    if (ret != ESP_OK) {
        memset(&cached_header, 0, sizeof(cached_header));
    }
    
    if (is_header_valid(&cached_header)) {
        ESP_LOGI(TAG, "Found valid cache header:");
        ESP_LOGI(TAG, "  Video: %lu bytes at offset 0x%lx", 
                 (unsigned long)cached_header.video_size, 
                 (unsigned long)cached_header.video_offset);
        ESP_LOGI(TAG, "  Audio: %lu bytes at offset 0x%lx", 
                 (unsigned long)cached_header.audio_size, 
                 (unsigned long)cached_header.audio_offset);
    } else {
        ESP_LOGI(TAG, "No valid cache found - partition is empty or corrupted");
        memset(&cached_header, 0, sizeof(cached_header));
    }
    
    is_initialized = true;
    return ESP_OK;
}

esp_err_t media_cache_load_from_sd(const media_cache_config_t *config) {
    if (!is_initialized) {
        ESP_LOGE(TAG, "Media cache not initialized");
        return ESP_ERR_INVALID_STATE;
    }
    
    if (config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    
    // Check if already cached and not forcing reload
    if (!config->force_reload && is_header_valid(&cached_header)) {
        if (cached_header.video_size > 0 && cached_header.audio_size > 0) {
            ESP_LOGI(TAG, "Media already cached, skipping reload (use force_reload to update)");
            return ESP_OK;
        }
    }
    
    ESP_LOGI(TAG, "Loading media from SD card to flash cache...");
    
    // Prepare new header
    cache_header_t new_header = {
        .magic = CACHE_MAGIC,
        .version = CACHE_VERSION,
        .video_offset = DATA_ALIGNMENT,  // Start video after header sector
        .video_size = 0,
        .video_crc = 0,
        .audio_offset = 0,
        .audio_size = 0,
        .audio_crc = 0
    };
    
    // Temporary buffer for reading/writing
    const size_t buf_size = 4096;
    uint8_t *buffer = heap_caps_malloc(buf_size, MALLOC_CAP_DMA);
    if (buffer == NULL) {
        ESP_LOGE(TAG, "Failed to allocate buffer");
        return ESP_ERR_NO_MEM;
    }
    
    esp_err_t ret = ESP_OK;
    
    // === Load Video File ===
    if (config->video_sd_path != NULL) {
        ESP_LOGI(TAG, "Loading video from: %s", config->video_sd_path);
        
        FILE *video_file = fopen(config->video_sd_path, "rb");
        if (video_file == NULL) {
            ESP_LOGE(TAG, "Failed to open video file: %s", config->video_sd_path);
            ret = ESP_ERR_NOT_FOUND;
            goto cleanup;
        }
        
        // Get file size
        fseek(video_file, 0, SEEK_END);
        size_t video_size = ftell(video_file);
        fseek(video_file, 0, SEEK_SET);
        
        ESP_LOGI(TAG, "Video file size: %zu bytes", video_size);
        
        // Check if it fits in partition
        if (new_header.video_offset + video_size > media_partition->size) {
            ESP_LOGE(TAG, "Video file too large for partition!");
            fclose(video_file);
            ret = ESP_ERR_NO_MEM;
            goto cleanup;
        }
        
        // Erase flash sectors for video (round up to sector boundary)
        size_t erase_size = ((video_size + DATA_ALIGNMENT - 1) / DATA_ALIGNMENT) * DATA_ALIGNMENT;
        ESP_LOGI(TAG, "Erasing %zu bytes for video...", erase_size);
        ret = esp_partition_erase_range(media_partition, new_header.video_offset, erase_size);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to erase video region: %s", esp_err_to_name(ret));
            fclose(video_file);
            goto cleanup;
        }
        
        // Write video data to flash
        size_t written = 0;
        uint32_t crc = 0xFFFFFFFF;
        while (written < video_size) {
            size_t to_read = (video_size - written < buf_size) ? (video_size - written) : buf_size;
            size_t read_count = fread(buffer, 1, to_read, video_file);
            
            if (read_count != to_read) {
                ESP_LOGE(TAG, "Failed to read video data from SD");
                fclose(video_file);
                ret = ESP_FAIL;
                goto cleanup;
            }
            
            // Update CRC
            for (size_t i = 0; i < read_count; i++) {
                crc ^= buffer[i];
                for (int j = 0; j < 8; j++) {
                    crc = (crc >> 1) ^ (0xEDB88320 & -(crc & 1));
                }
            }
            
            // Write to flash
            ret = esp_partition_write(media_partition, new_header.video_offset + written, buffer, read_count);
            if (ret != ESP_OK) {
                ESP_LOGE(TAG, "Failed to write video to flash: %s", esp_err_to_name(ret));
                fclose(video_file);
                goto cleanup;
            }
            
            written += read_count;
            
            // Progress logging
            if (written % (64 * 1024) == 0 || written == video_size) {
                ESP_LOGI(TAG, "Video: %zu / %zu bytes (%d%%)", 
                         written, video_size, (int)(written * 100 / video_size));
            }
            
            // Yield to prevent watchdog timeout
            vTaskDelay(1);
        }
        
        fclose(video_file);
        
        new_header.video_size = video_size;
        new_header.video_crc = ~crc;
        
        // Calculate audio offset (align to sector boundary)
        new_header.audio_offset = new_header.video_offset + 
            ((video_size + DATA_ALIGNMENT - 1) / DATA_ALIGNMENT) * DATA_ALIGNMENT;
        
        ESP_LOGI(TAG, "Video cached successfully: %zu bytes, CRC: 0x%08lx", 
                 video_size, (unsigned long)new_header.video_crc);
    }
    
    // === Load Audio File ===
    if (config->audio_sd_path != NULL) {
        ESP_LOGI(TAG, "Loading audio from: %s", config->audio_sd_path);
        
        FILE *audio_file = fopen(config->audio_sd_path, "rb");
        if (audio_file == NULL) {
            ESP_LOGE(TAG, "Failed to open audio file: %s", config->audio_sd_path);
            ret = ESP_ERR_NOT_FOUND;
            goto cleanup;
        }
        
        // Get file size
        fseek(audio_file, 0, SEEK_END);
        size_t audio_size = ftell(audio_file);
        fseek(audio_file, 0, SEEK_SET);
        
        ESP_LOGI(TAG, "Audio file size: %zu bytes", audio_size);
        
        // Check if it fits in partition
        if (new_header.audio_offset + audio_size > media_partition->size) {
            ESP_LOGE(TAG, "Audio file too large for remaining partition space!");
            fclose(audio_file);
            ret = ESP_ERR_NO_MEM;
            goto cleanup;
        }
        
        // Erase flash sectors for audio
        size_t erase_size = ((audio_size + DATA_ALIGNMENT - 1) / DATA_ALIGNMENT) * DATA_ALIGNMENT;
        ESP_LOGI(TAG, "Erasing %zu bytes for audio...", erase_size);
        ret = esp_partition_erase_range(media_partition, new_header.audio_offset, erase_size);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to erase audio region: %s", esp_err_to_name(ret));
            fclose(audio_file);
            goto cleanup;
        }
        
        // Write audio data to flash
        size_t written = 0;
        uint32_t crc = 0xFFFFFFFF;
        while (written < audio_size) {
            size_t to_read = (audio_size - written < buf_size) ? (audio_size - written) : buf_size;
            size_t read_count = fread(buffer, 1, to_read, audio_file);
            
            if (read_count != to_read) {
                ESP_LOGE(TAG, "Failed to read audio data from SD");
                fclose(audio_file);
                ret = ESP_FAIL;
                goto cleanup;
            }
            
            // Update CRC
            for (size_t i = 0; i < read_count; i++) {
                crc ^= buffer[i];
                for (int j = 0; j < 8; j++) {
                    crc = (crc >> 1) ^ (0xEDB88320 & -(crc & 1));
                }
            }
            
            // Write to flash
            ret = esp_partition_write(media_partition, new_header.audio_offset + written, buffer, read_count);
            if (ret != ESP_OK) {
                ESP_LOGE(TAG, "Failed to write audio to flash: %s", esp_err_to_name(ret));
                fclose(audio_file);
                goto cleanup;
            }
            
            written += read_count;
            
            // Progress logging
            if (written % (64 * 1024) == 0 || written == audio_size) {
                ESP_LOGI(TAG, "Audio: %zu / %zu bytes (%d%%)", 
                         written, audio_size, (int)(written * 100 / audio_size));
            }
            
            // Yield to prevent watchdog timeout
            vTaskDelay(1);
        }
        
        fclose(audio_file);
        
        new_header.audio_size = audio_size;
        new_header.audio_crc = ~crc;
        
        ESP_LOGI(TAG, "Audio cached successfully: %zu bytes, CRC: 0x%08lx", 
                 audio_size, (unsigned long)new_header.audio_crc);
    }
    
    // Write the header to flash
    ESP_LOGI(TAG, "Writing cache header...");
    ret = write_cache_header(&new_header);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to write cache header");
        goto cleanup;
    }
    
    // Update local copy
    memcpy(&cached_header, &new_header, sizeof(cached_header));
    
    ESP_LOGI(TAG, "Media cache update complete!");
    ESP_LOGI(TAG, "  Total video: %lu bytes", (unsigned long)cached_header.video_size);
    ESP_LOGI(TAG, "  Total audio: %lu bytes", (unsigned long)cached_header.audio_size);
    
cleanup:
    if (buffer) {
        free(buffer);
    }
    return ret;
}

esp_err_t media_cache_check_status(bool *video_cached, bool *audio_cached) {
    if (!is_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    
    if (video_cached) {
        *video_cached = (is_header_valid(&cached_header) && cached_header.video_size > 0);
    }
    if (audio_cached) {
        *audio_cached = (is_header_valid(&cached_header) && cached_header.audio_size > 0);
    }
    
    return ESP_OK;
}

esp_err_t media_cache_get_video_ptr(const uint8_t **data_ptr, size_t *size_ptr) {
    if (!is_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    
    if (!is_header_valid(&cached_header) || cached_header.video_size == 0) {
        ESP_LOGW(TAG, "No video data cached");
        return ESP_ERR_NOT_FOUND;
    }
    
    if (data_ptr) {
        *data_ptr = (const uint8_t *)mmap_ptr + cached_header.video_offset;
    }
    if (size_ptr) {
        *size_ptr = cached_header.video_size;
    }
    
    ESP_LOGD(TAG, "Video ptr: %p, size: %lu", 
             (const uint8_t *)mmap_ptr + cached_header.video_offset,
             (unsigned long)cached_header.video_size);
    
    return ESP_OK;
}

esp_err_t media_cache_get_audio_ptr(const uint8_t **data_ptr, size_t *size_ptr) {
    if (!is_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    
    if (!is_header_valid(&cached_header) || cached_header.audio_size == 0) {
        ESP_LOGW(TAG, "No audio data cached");
        return ESP_ERR_NOT_FOUND;
    }
    
    if (data_ptr) {
        *data_ptr = (const uint8_t *)mmap_ptr + cached_header.audio_offset;
    }
    if (size_ptr) {
        *size_ptr = cached_header.audio_size;
    }
    
    ESP_LOGD(TAG, "Audio ptr: %p, size: %lu", 
             (const uint8_t *)mmap_ptr + cached_header.audio_offset,
             (unsigned long)cached_header.audio_size);
    
    return ESP_OK;
}

esp_err_t media_cache_get_status(media_cache_status_t *status) {
    if (!is_initialized || status == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    
    status->video_cached = (is_header_valid(&cached_header) && cached_header.video_size > 0);
    status->audio_cached = (is_header_valid(&cached_header) && cached_header.audio_size > 0);
    status->video_size = cached_header.video_size;
    status->audio_size = cached_header.audio_size;
    status->partition_size = media_partition->size;
    
    // Calculate free space
    size_t used = 0;
    if (status->video_cached || status->audio_cached) {
        // Header + video + audio (with alignment)
        used = DATA_ALIGNMENT; // Header
        if (status->video_size > 0) {
            used += ((cached_header.video_size + DATA_ALIGNMENT - 1) / DATA_ALIGNMENT) * DATA_ALIGNMENT;
        }
        if (status->audio_size > 0) {
            used += ((cached_header.audio_size + DATA_ALIGNMENT - 1) / DATA_ALIGNMENT) * DATA_ALIGNMENT;
        }
    }
    status->free_space = media_partition->size - used;
    
    return ESP_OK;
}

esp_err_t media_cache_clear(void) {
    if (!is_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    
    ESP_LOGW(TAG, "Clearing media cache (erasing partition)...");
    
    // Erase just the header sector to invalidate cache
    esp_err_t ret = esp_partition_erase_range(media_partition, 0, DATA_ALIGNMENT);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to erase header: %s", esp_err_to_name(ret));
        return ret;
    }
    
    // Clear local header copy
    memset(&cached_header, 0, sizeof(cached_header));
    
    ESP_LOGI(TAG, "Media cache cleared");
    return ESP_OK;
}

void media_cache_deinit(void) {
    if (!is_initialized) {
        return;
    }
    
    if (mmap_handle != 0) {
        spi_flash_munmap(mmap_handle);
        mmap_handle = 0;
        mmap_ptr = NULL;
    }
    
    media_partition = NULL;
    is_initialized = false;
    
    ESP_LOGI(TAG, "Media cache deinitialized");
}

