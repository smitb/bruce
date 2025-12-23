#pragma once

#include "esp_err.h"
#include "ST7789.h"

/**
 * @brief Initialize the MJPEG player
 * 
 * @return esp_err_t ESP_OK on success
 */
esp_err_t mjpeg_player_init(void);

/**
 * @brief Play an MJPEG from memory buffer (embedded in flash)
 * 
 * Plays the video once and exits. For looping, call this function
 * repeatedly from the main application loop.
 * 
 * @param data Pointer to MJPEG data in memory (must be in flash)
 * @param size Size of MJPEG data in bytes
 * @return esp_err_t ESP_OK on success
 */
esp_err_t mjpeg_player_play(const uint8_t *data, size_t size);

/**
 * @brief Stop the current video playback
 * 
 * @return esp_err_t ESP_OK on success
 */
esp_err_t mjpeg_player_stop(void);

/**
 * @brief Check if video is currently playing
 * 
 * @return true if playing, false otherwise
 */
bool mjpeg_player_is_playing(void);

