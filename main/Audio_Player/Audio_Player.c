#include "Audio_Player.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "driver/i2s_std.h"
#include "driver/gpio.h"

static const char *TAG = "AUDIO_PLAYER";

// I2S configuration
static i2s_chan_handle_t tx_handle = NULL;
static bool i2s_initialized = false;
static bool is_playing = false;
static TaskHandle_t player_task_handle = NULL;

// Current audio configuration (from WAV file)
static uint32_t current_sample_rate = I2S_SAMPLE_RATE;
static i2s_data_bit_width_t current_bits_per_sample = I2S_DATA_BIT_WIDTH_8BIT;

// Playback context
typedef struct {
    const uint8_t *memory_data; // Pointer to WAV data in flash
    size_t memory_size;         // Size of memory data
    bool loop;
    wav_header_t wav_header;
    const uint8_t *audio_buffer;  // Pointer to audio data in flash (points to memory_data + offset)
    size_t audio_buffer_size;
} playback_context_t;

/**
 * @brief Parse WAV header from memory buffer (flash)
 */
static esp_err_t parse_wav_header(const uint8_t *data, size_t size, wav_header_t *header) {
    if (size < 44) {  // Minimum WAV header size
        ESP_LOGE(TAG, "WAV data too small");
        return ESP_ERR_INVALID_SIZE;
    }
    
    // Check RIFF header
    if (memcmp(data, "RIFF", 4) != 0) {
        ESP_LOGE(TAG, "Not a valid WAV file (missing RIFF header)");
        return ESP_ERR_INVALID_RESPONSE;
    }
    
    if (memcmp(data + 8, "WAVE", 4) != 0) {
        ESP_LOGE(TAG, "Not a valid WAV file (missing WAVE header)");
        return ESP_ERR_INVALID_RESPONSE;
    }
    
    // Find fmt chunk
    size_t pos = 12;
    bool fmt_found = false;
    while (pos < size - 8) {
        if (memcmp(data + pos, "fmt ", 4) == 0) {
            fmt_found = true;
            break;
        }
        // Use memcpy to safely read from flash memory
        uint32_t chunk_size;
        memcpy(&chunk_size, data + pos + 4, 4);
        pos += 8 + chunk_size;
    }
    
    if (!fmt_found || pos + 16 > size) {
        ESP_LOGE(TAG, "WAV file missing fmt chunk");
        return ESP_ERR_INVALID_RESPONSE;
    }
    
    // Read fmt chunk using memcpy to safely access flash memory
    uint16_t audio_format;
    memcpy(&audio_format, data + pos + 8, 2);
    memcpy(&header->num_channels, data + pos + 10, 2);
    memcpy(&header->sample_rate, data + pos + 12, 4);
    memcpy(&header->bits_per_sample, data + pos + 22, 2);
    
    ESP_LOGI(TAG, "WAV Format: %s, Channels: %d, Sample Rate: %lu Hz, Bits: %d",
             audio_format == 1 ? "PCM" : "Compressed",
             header->num_channels, header->sample_rate, header->bits_per_sample);
    
    if (audio_format != 1) {
        ESP_LOGE(TAG, "Unsupported audio format (only PCM supported)");
        return ESP_ERR_NOT_SUPPORTED;
    }
    
    // Validate mono only
    if (header->num_channels != 1) {
        ESP_LOGE(TAG, "Unsupported channel count: %d (only mono/1 channel supported)", header->num_channels);
        return ESP_ERR_NOT_SUPPORTED;
    }
    
    if (header->bits_per_sample != 8 && header->bits_per_sample != 16) {
        ESP_LOGW(TAG, "WAV file has %d bits per sample (8 or 16 recommended)", header->bits_per_sample);
    }
    
    // Find data chunk
    pos = 12;
    bool data_found = false;
    while (pos < size - 8) {
        if (memcmp(data + pos, "data", 4) == 0) {
            // Use memcpy to safely read from flash memory
            memcpy(&header->data_size, data + pos + 4, 4);
            header->data_offset = pos + 8;
            data_found = true;
            break;
        }
        // Use memcpy to safely read from flash memory
        uint32_t chunk_size;
        memcpy(&chunk_size, data + pos + 4, 4);
        pos += 8 + chunk_size;
    }
    
    if (!data_found) {
        ESP_LOGE(TAG, "WAV file missing data chunk");
        return ESP_ERR_INVALID_RESPONSE;
    }
    
    ESP_LOGI(TAG, "WAV data chunk: offset=%lu, size=%lu bytes", header->data_offset, header->data_size);
    
    return ESP_OK;
}

/**
 * @brief Reconfigure I2S for new sample rate and bit depth
 */
static esp_err_t reconfigure_i2s(uint32_t sample_rate, uint16_t bits_per_sample) {
    // Check if already configured correctly
    bool rate_match = (current_sample_rate == sample_rate);
    i2s_data_bit_width_t target_bits = (bits_per_sample == 16) ? I2S_DATA_BIT_WIDTH_16BIT : I2S_DATA_BIT_WIDTH_8BIT;
    bool bits_match = (current_bits_per_sample == target_bits);
    if (rate_match && bits_match) {
        return ESP_OK;  // Already configured correctly
    }
    
    ESP_LOGI(TAG, "Reconfiguring I2S: sample_rate=%lu, bits=%d", sample_rate, bits_per_sample);
    
    // Delete existing channel if it exists
    if (tx_handle != NULL) {
        i2s_channel_disable(tx_handle);
        i2s_del_channel(tx_handle);
        tx_handle = NULL;
    }
    
    // Create new I2S channel
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num = I2S_DMA_BUF_COUNT;
    chan_cfg.dma_frame_num = I2S_DMA_BUF_LEN;
    chan_cfg.auto_clear = true;
    
    esp_err_t ret = i2s_new_channel(&chan_cfg, &tx_handle, NULL);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create I2S channel: %s", esp_err_to_name(ret));
        return ret;
    }
    
    // Configure standard mode
    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(sample_rate),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(target_bits, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,  // MAX98357A doesn't need MCLK
            .bclk = I2S_BCLK_PIN,
            .ws = I2S_LRC_PIN,
            .dout = I2S_DIN_PIN,
            .din = I2S_GPIO_UNUSED,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };
    
    // Configure for mono output
    std_cfg.slot_cfg.slot_mode = I2S_SLOT_MODE_MONO;
    std_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
    
    ret = i2s_channel_init_std_mode(tx_handle, &std_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize I2S standard mode: %s", esp_err_to_name(ret));
        i2s_del_channel(tx_handle);
        tx_handle = NULL;
        return ret;
    }
    
    // Enable channel
    ret = i2s_channel_enable(tx_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to enable I2S channel: %s", esp_err_to_name(ret));
        i2s_channel_disable(tx_handle);
        i2s_del_channel(tx_handle);
        tx_handle = NULL;
        return ret;
    }
    
    current_sample_rate = sample_rate;
    current_bits_per_sample = target_bits;
    
    return ESP_OK;
}

/**
 * @brief Audio playback task
 */
static void audio_player_task(void *pvParameters) {
    playback_context_t *ctx = (playback_context_t *)pvParameters;
    esp_err_t ret;

    ESP_LOGI(TAG, "Starting audio playback from memory (size: %zu bytes)", ctx->memory_size);
    
    // Parse WAV header from memory (flash)
    ret = parse_wav_header(ctx->memory_data, ctx->memory_size, &ctx->wav_header);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to parse WAV header from memory: %s", esp_err_to_name(ret));
        goto cleanup;
    }
    
    ESP_LOGI(TAG, "Playing WAV file from flash memory");
    ESP_LOGI(TAG, "  Sample rate: %lu Hz", ctx->wav_header.sample_rate);
    ESP_LOGI(TAG, "  Bits per sample: %d", ctx->wav_header.bits_per_sample);
    ESP_LOGI(TAG, "  Data size: %lu bytes", ctx->wav_header.data_size);
    
    // Point directly to audio data in flash (no copy needed)
    ctx->audio_buffer = (const uint8_t *)(ctx->memory_data + ctx->wav_header.data_offset);
    ctx->audio_buffer_size = ctx->wav_header.data_size;
    ESP_LOGI(TAG, "Using audio data directly from flash memory");
    
    // Reconfigure I2S for this WAV file's parameters
    ret = reconfigure_i2s(ctx->wav_header.sample_rate, ctx->wav_header.bits_per_sample);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to reconfigure I2S");
        goto cleanup;
    }

    // No intermediate buffer needed - write directly from flash to I2S DMA
    // I2S DMA will handle the transfer efficiently, eliminating memcpy overhead

    do {
        size_t total_bytes_written = 0;
        
        ESP_LOGI(TAG, "Starting playback...");
        ESP_LOGI(TAG, "Audio buffer size: %zu bytes", ctx->audio_buffer_size);
        
        // Calculate bytes per sample (mono only) - do once
        uint8_t bytes_per_sample = ctx->wav_header.bits_per_sample / 8;

        // Play audio data from memory buffer
        // I2S hardware handles timing at the configured sample rate (16000 Hz)
        // No sync needed - audio plays at its natural rate from the I2S clock
        while (is_playing && total_bytes_written < ctx->audio_buffer_size) {
            // Calculate how many bytes to read from memory buffer
            // Convert DMA buffer length (samples) to bytes for our calculation
            size_t remaining = ctx->audio_buffer_size - total_bytes_written;
            size_t dma_buf_bytes = I2S_DMA_BUF_LEN * bytes_per_sample;  // Convert samples to bytes
            size_t bytes_to_read = (dma_buf_bytes < remaining) ? dma_buf_bytes : remaining;
            
            // Write directly to I2S from flash buffer - I2S DMA will handle the transfer
            // This eliminates the memcpy overhead
            size_t bytes_written_local = 0;
            esp_err_t write_ret = i2s_channel_write(tx_handle, 
                                                    ctx->audio_buffer + total_bytes_written, 
                                                    bytes_to_read, 
                                                    &bytes_written_local, 
                                                    portMAX_DELAY);
            if (write_ret != ESP_OK) {
                ESP_LOGE(TAG, "I2S write failed: %s", esp_err_to_name(write_ret));
                break;
            }
            total_bytes_written += bytes_written_local;
            
            // No explicit delay needed - i2s_channel_write with portMAX_DELAY blocks
            // until DMA buffer has space, which naturally paces playback at sample rate
        }

        ESP_LOGI(TAG, "Playback completed. Total bytes: %zu", total_bytes_written);

        // If looping and still playing, continue (minimal delay for efficiency)
        if (ctx->loop && is_playing) {
            ESP_LOGI(TAG, "Looping audio...");
            vTaskDelay(1);  // Minimal delay to prevent tight loop
        }

    } while (ctx->loop && is_playing);

cleanup:
    // audio_buffer points to flash memory (const), so no need to free
    if (ctx != NULL) {
        free(ctx);
    }
    
    is_playing = false;
    player_task_handle = NULL;
    ESP_LOGI(TAG, "Audio player task ended");
    vTaskDelete(NULL);
}

esp_err_t audio_player_init(void) {
    if (i2s_initialized) {
        ESP_LOGW(TAG, "Audio player already initialized");
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Initializing audio player with MAX98357A");

    // Create I2S channel
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num = I2S_DMA_BUF_COUNT;
    chan_cfg.dma_frame_num = I2S_DMA_BUF_LEN;
    chan_cfg.auto_clear = true;  // Auto clear DMA buffer on underflow

    esp_err_t ret = i2s_new_channel(&chan_cfg, &tx_handle, NULL);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create I2S channel: %s", esp_err_to_name(ret));
        return ret;
    }

    // Configure standard mode
    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(I2S_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_8BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,  // MAX98357A doesn't need MCLK
            .bclk = I2S_BCLK_PIN,
            .ws = I2S_LRC_PIN,
            .dout = I2S_DIN_PIN,
            .din = I2S_GPIO_UNUSED,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };

    // Configure for mono output
    std_cfg.slot_cfg.slot_mode = I2S_SLOT_MODE_MONO;
    std_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;

    ret = i2s_channel_init_std_mode(tx_handle, &std_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize I2S standard mode: %s", esp_err_to_name(ret));
        i2s_del_channel(tx_handle);
        tx_handle = NULL;
        return ret;
    }

    // Enable channel
    ret = i2s_channel_enable(tx_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to enable I2S channel: %s", esp_err_to_name(ret));
        i2s_channel_disable(tx_handle);
        i2s_del_channel(tx_handle);
        tx_handle = NULL;
        return ret;
    }

    i2s_initialized = true;

    ESP_LOGI(TAG, "Audio player initialized successfully");
    ESP_LOGI(TAG, "  Sample rate: %d Hz", I2S_SAMPLE_RATE);
    ESP_LOGI(TAG, "  Bits per sample: %d", 8);
    ESP_LOGI(TAG, "  Channels: %d (Mono)", I2S_CHANNELS);
    ESP_LOGI(TAG, "  BCLK pin: GPIO%d", I2S_BCLK_PIN);
    ESP_LOGI(TAG, "  DIN pin: GPIO%d", I2S_DIN_PIN);
    ESP_LOGI(TAG, "  LRC pin: GPIO%d", I2S_LRC_PIN);

    return ESP_OK;
}

esp_err_t audio_player_play(const uint8_t *data, size_t size, bool loop) {
    if (!i2s_initialized) {
        ESP_LOGE(TAG, "Audio player not initialized. Call audio_player_init() first.");
        return ESP_ERR_INVALID_STATE;
    }

    if (is_playing) {
        ESP_LOGW(TAG, "Player already playing, stopping first");
        audio_player_stop();
        vTaskDelay(pdMS_TO_TICKS(100));  // Wait for task to stop
    }

    if (data == NULL || size == 0) {
        ESP_LOGE(TAG, "Invalid memory data");
        return ESP_ERR_INVALID_ARG;
    }

    ESP_LOGI(TAG, "Starting playback from memory (size: %zu bytes, loop: %s)", 
             size, loop ? "yes" : "no");

    // Allocate playback context
    playback_context_t *ctx = (playback_context_t *)malloc(sizeof(playback_context_t));
    if (ctx == NULL) {
        ESP_LOGE(TAG, "Failed to allocate playback context");
        return ESP_ERR_NO_MEM;
    }

    ctx->memory_data = data;
    ctx->memory_size = size;
    ctx->loop = loop;
    ctx->audio_buffer = NULL;  // Will be set in playback task
    ctx->audio_buffer_size = 0;

    is_playing = true;

    // Create player task
    BaseType_t ret = xTaskCreate(
        audio_player_task,
        "audio_player",
        4096,  // Stack size
        (void *)ctx,
        5,     // Priority
        &player_task_handle
    );

    if (ret != pdPASS) {
        ESP_LOGE(TAG, "Failed to create player task");
        free(ctx);
        is_playing = false;
        return ESP_ERR_NO_MEM;
    }

    return ESP_OK;
}

esp_err_t audio_player_stop(void) {
    if (!is_playing) {
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Stopping audio playback");
    is_playing = false;

    // Wait for task to finish
    if (player_task_handle != NULL) {
        if (xTaskGetHandle("audio_player") != NULL) {
            // Task still exists, wait a bit
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }

    return ESP_OK;
}

bool audio_player_is_playing(void) {
    return is_playing;
}

esp_err_t audio_player_set_volume(uint8_t volume) {
    // MAX98357A doesn't have hardware volume control
    // This is a placeholder for future implementation
    // Volume could be controlled by software gain adjustment
    if (volume > 100) {
        return ESP_ERR_INVALID_ARG;
    }
    ESP_LOGI(TAG, "Volume set to %d%% (not implemented for MAX98357A)", volume);
    return ESP_OK;
}

#pragma GCC diagnostic pop
