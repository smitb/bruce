#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

/**
 * @brief I2S GPIO pin configuration for MAX98357A
 * These can be customized based on your hardware connections
 */
#define I2S_BCLK_PIN    19   // Bit Clock (BCLK)
#define I2S_DIN_PIN     20   // Data In (DIN)
#define I2S_LRC_PIN     18   // Left-Right Clock (LRC/WS)

/**
 * @brief Audio configuration
 */
#define I2S_SAMPLE_RATE     44100   // Sample rate in Hz (will be read from WAV file)
#define I2S_BITS_PER_SAMPLE 8       // Bits per sample (8-bit PCM)
#define I2S_CHANNELS        1       // Mono audio
#define I2S_DMA_BUF_COUNT   4       // Number of DMA buffers (reduced for less memory)
#define I2S_DMA_BUF_LEN     2048    // Length of each DMA buffer in samples (larger = fewer writes, less overhead)

/**
 * @brief WAV file header structure
 */
typedef struct {
    uint32_t sample_rate;
    uint16_t bits_per_sample;
    uint16_t num_channels;
    uint32_t data_offset;  // Offset to start of PCM data
    uint32_t data_size;    // Size of PCM data in bytes
} wav_header_t;

/**
 * @brief Initialize the audio player and I2S driver
 * 
 * @return esp_err_t ESP_OK on success
 */
esp_err_t audio_player_init(void);

/**
 * @brief Play WAV audio from memory buffer (embedded in flash)
 * 
 * Plays the audio once and exits. For looping, call this function
 * repeatedly from the main application loop.
 * 
 * @param data Pointer to WAV file data in memory (must be in flash)
 * @param size Size of WAV file data in bytes
 * @return esp_err_t ESP_OK on success
 */
esp_err_t audio_player_play(const uint8_t *data, size_t size);

/**
 * @brief Stop the current audio playback
 * 
 * @return esp_err_t ESP_OK on success
 */
esp_err_t audio_player_stop(void);

/**
 * @brief Check if audio is currently playing
 * 
 * @return true if playing, false otherwise
 */
bool audio_player_is_playing(void);

/**
 * @brief Set the volume (0-100)
 * Note: MAX98357A doesn't have hardware volume control, this is a placeholder
 * 
 * @param volume Volume level (0-100)
 * @return esp_err_t ESP_OK on success
 */
esp_err_t audio_player_set_volume(uint8_t volume);

