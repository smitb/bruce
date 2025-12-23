/**
 * @file Media_Cache.h
 * @brief Media Cache - Runtime Flash Storage for Video and Audio Files
 * 
 * This module allows loading video/audio files from SD card at runtime,
 * writing them to a dedicated flash partition, and then playing from flash.
 * This solves the problem of SD card being locked during screen writes.
 * 
 * Usage:
 *   1. Call media_cache_init() to initialize the cache
 *   2. Call media_cache_load_from_sd() to load files from SD card to flash
 *   3. Use media_cache_get_video/audio_ptr() to get flash pointers for playback
 *   4. Files persist in flash across reboots (optional reload with force flag)
 */

#ifndef MEDIA_CACHE_H
#define MEDIA_CACHE_H

#include "esp_err.h"
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Media cache configuration
 */
typedef struct {
    const char *video_sd_path;   // Path to video file on SD card (e.g., "/sdcard/bruce.mjpeg")
    const char *audio_sd_path;   // Path to audio file on SD card (e.g., "/sdcard/bruce.wav")
    bool force_reload;           // If true, always reload from SD even if cache exists
} media_cache_config_t;

/**
 * @brief Media cache status information
 */
typedef struct {
    bool video_cached;           // True if video is in flash cache
    bool audio_cached;           // True if audio is in flash cache
    size_t video_size;           // Size of cached video in bytes
    size_t audio_size;           // Size of cached audio in bytes
    size_t partition_size;       // Total size of media partition
    size_t free_space;           // Remaining free space in partition
} media_cache_status_t;

/**
 * @brief Initialize the media cache system
 * 
 * Finds the media partition and prepares for caching operations.
 * Must be called before any other media_cache functions.
 * 
 * @return ESP_OK on success, ESP_ERR_NOT_FOUND if partition missing
 */
esp_err_t media_cache_init(void);

/**
 * @brief Load media files from SD card to flash cache
 * 
 * Reads video and audio files from SD card and writes them to the
 * dedicated flash partition. If files are already cached and force_reload
 * is false, this function returns immediately.
 * 
 * @param config Pointer to configuration with SD paths and options
 * @return ESP_OK on success, error code on failure
 */
esp_err_t media_cache_load_from_sd(const media_cache_config_t *config);

/**
 * @brief Check if media is already cached in flash
 * 
 * @param video_cached Output: true if video is cached
 * @param audio_cached Output: true if audio is cached
 * @return ESP_OK on success
 */
esp_err_t media_cache_check_status(bool *video_cached, bool *audio_cached);

/**
 * @brief Get pointer to cached video data in flash
 * 
 * Returns a memory-mapped pointer to the video data in flash.
 * This pointer can be used directly for playback without copying.
 * 
 * @param data_ptr Output: pointer to video data
 * @param size_ptr Output: size of video data in bytes
 * @return ESP_OK on success, ESP_ERR_NOT_FOUND if not cached
 */
esp_err_t media_cache_get_video_ptr(const uint8_t **data_ptr, size_t *size_ptr);

/**
 * @brief Get pointer to cached audio data in flash
 * 
 * Returns a memory-mapped pointer to the audio data in flash.
 * This pointer can be used directly for playback without copying.
 * 
 * @param data_ptr Output: pointer to audio data
 * @param size_ptr Output: size of audio data in bytes
 * @return ESP_OK on success, ESP_ERR_NOT_FOUND if not cached
 */
esp_err_t media_cache_get_audio_ptr(const uint8_t **data_ptr, size_t *size_ptr);

/**
 * @brief Get detailed cache status information
 * 
 * @param status Output: status structure with cache information
 * @return ESP_OK on success
 */
esp_err_t media_cache_get_status(media_cache_status_t *status);

/**
 * @brief Clear the media cache (erase partition)
 * 
 * Erases all cached media data. Use with caution as flash has
 * limited erase cycles.
 * 
 * @return ESP_OK on success
 */
esp_err_t media_cache_clear(void);

/**
 * @brief Deinitialize the media cache system
 * 
 * Releases resources. Cached data remains in flash.
 */
void media_cache_deinit(void);

#ifdef __cplusplus
}
#endif

#endif // MEDIA_CACHE_H

