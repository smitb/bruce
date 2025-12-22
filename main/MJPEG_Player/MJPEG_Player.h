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
 * @brief Play an MJPEG file from SD card
 * 
 * @param filename Path to MJPEG file (e.g., "/sdcard/bruce.mjpeg")
 * @param loop If true, loop the video continuously
 * @return esp_err_t ESP_OK on success
 */
esp_err_t mjpeg_player_play(const char *filename, bool loop);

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

