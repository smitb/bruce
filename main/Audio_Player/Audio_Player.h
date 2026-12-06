#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

// MAX98357A I2S amplifier pins
#define I2S_BCLK_PIN    19   // Bit clock (BCLK)
#define I2S_DIN_PIN     20   // Data in (DIN)
#define I2S_LRC_PIN     18   // Left/right clock (LRC/WS)

/**
 * @brief Initialize the audio player. The I2S channel itself is only
 *        created while a clip plays, so the amp gets no clock when idle.
 */
esp_err_t audio_player_init(void);

/**
 * @brief Play a WAV clip (16-bit PCM, mono, 8-48 kHz) from memory once.
 *
 * The WAV header is validated before this returns. The DMA buffers are
 * preloaded and output starts at @p start_us, so audio and video passed the
 * same start time begin together.
 *
 * @param data     WAV file data; must stay valid during playback
 * @param size     Size of @p data in bytes
 * @param start_us esp_timer_get_time() value at which the first sample plays; 0 = now
 */
esp_err_t audio_player_play(const uint8_t *data, size_t size, int64_t start_us);

/**
 * @brief Stop playback and wait (up to 2 s) for the player task to finish.
 */
esp_err_t audio_player_stop(void);

/**
 * @brief True while a clip is playing (including draining the last DMA buffers).
 */
bool audio_player_is_playing(void);

/**
 * @brief Set the output volume in percent (0-100, default 100). Applies within ~1/4 s (already queued DMA audio keeps the old volume).
 */
void audio_player_set_volume(uint8_t percent);

/**
 * @brief Mute or unmute (keeps the volume setting). Muted clips still play
 * silently, so the clip length and A/V timing stay the same. Applies within ~1/4 s.
 */
void audio_player_set_mute(bool mute);

