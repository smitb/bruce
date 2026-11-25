#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "ST7789.h"

/**
 * @brief Initialize the MJPEG player (call once, after LCD_Init()).
 */
esp_err_t mjpeg_player_init(void);

/**
 * @brief Play an MJPEG stream from memory (e.g. memory-mapped flash) once.
 *
 * Frames are decoded straight from @p data and shown on a fixed timeline:
 * frame i is displayed at start_us + i * 1e6 / fps. Frames that are more
 * than one frame period late are skipped, so the video never drifts from
 * audio started at the same start_us.
 *
 * @param data     MJPEG data (concatenated JPEG frames); must stay valid during playback
 * @param size     Size of @p data in bytes
 * @param fps      Frame rate the clip was encoded at
 * @param start_us esp_timer_get_time() value at which frame 0 is shown; 0 = now
 */
esp_err_t mjpeg_player_play(const uint8_t *data, size_t size, uint32_t fps, int64_t start_us);

/**
 * @brief Stop playback and wait (up to 2 s) for the player task to finish.
 */
esp_err_t mjpeg_player_stop(void);

/**
 * @brief True while a clip is playing.
 */
bool mjpeg_player_is_playing(void);
