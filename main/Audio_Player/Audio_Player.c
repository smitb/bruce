#include "Audio_Player.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"

static const char *TAG = "AUDIO_PLAYER";

// DMA: 4 x 1000 frames of 16-bit mono = 250 ms at 16 kHz (each descriptor
// 2000 bytes, under the 4092-byte limit).
#define DMA_DESC_NUM      4
#define DMA_FRAME_NUM     1000
#define CHUNK_SAMPLES     DMA_FRAME_NUM

typedef struct {
    const int16_t *samples;   // PCM data in flash
    size_t num_samples;
    uint32_t sample_rate;
    int64_t start_us;
} play_args_t;

static atomic_bool s_playing;
static atomic_bool s_stop;
static atomic_uint s_volume = 100;
static atomic_bool s_muted;

static uint32_t rd_le32(const uint8_t *p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t rd_le16(const uint8_t *p)
{
    return p[0] | (p[1] << 8);
}

/**
 * Validate a RIFF/WAVE file and locate its PCM data. Only 16-bit mono PCM is
 * accepted: 8-bit WAV is unsigned and would need a BCLK the MAX98357A can't use.
 */
static esp_err_t parse_wav(const uint8_t *d, size_t n, play_args_t *out)
{
    if (n < 12 || memcmp(d, "RIFF", 4) != 0 || memcmp(d + 8, "WAVE", 4) != 0) {
        ESP_LOGE(TAG, "Not a WAV file");
        return ESP_ERR_INVALID_ARG;
    }
    bool have_fmt = false;
    size_t pos = 12;
    while (pos + 8 <= n) {
        const uint8_t *id = d + pos;
        uint32_t len = rd_le32(d + pos + 4);
        size_t body = pos + 8;
        if (len > n - body) {
            len = n - body;   // truncated file: use what is there
        }
        if (memcmp(id, "fmt ", 4) == 0) {
            if (len < 16) {
                return ESP_ERR_INVALID_SIZE;
            }
            uint16_t format = rd_le16(d + body);
            uint16_t channels = rd_le16(d + body + 2);
            uint32_t rate = rd_le32(d + body + 4);
            uint16_t bits = rd_le16(d + body + 14);
            // 0xFFFE = WAVE_FORMAT_EXTENSIBLE (still plain PCM for our purposes)
            if ((format != 1 && format != 0xFFFE) || channels != 1 || bits != 16 ||
                rate < 8000 || rate > 48000) {
                ESP_LOGE(TAG, "Unsupported WAV: format %u, %u ch, %u bit, %lu Hz "
                         "(need 16-bit mono PCM, 8-48 kHz)", format, channels, bits, rate);
                return ESP_ERR_NOT_SUPPORTED;
            }
            out->sample_rate = rate;
            have_fmt = true;
        } else if (memcmp(id, "data", 4) == 0) {
            if (!have_fmt) {
                return ESP_ERR_INVALID_STATE;
            }
            if (((uintptr_t)(d + body)) & 1) {
                return ESP_ERR_INVALID_ARG;   // samples must be 16-bit aligned
            }
            out->samples = (const int16_t *)(d + body);
            out->num_samples = len / 2;
            return out->num_samples ? ESP_OK : ESP_ERR_INVALID_SIZE;
        }
        pos = body + len + (len & 1);   // chunks are padded to even sizes
    }
    ESP_LOGE(TAG, "WAV has no data chunk");
    return ESP_ERR_INVALID_SIZE;
}

/** Copy samples from flash into @p dst, applying the current volume (0 when muted). */
static void scale_chunk(int16_t *dst, const int16_t *src, size_t count)
{
    uint32_t vol = atomic_load(&s_muted) ? 0 : atomic_load(&s_volume);
    if (vol >= 100) {
        memcpy(dst, src, count * sizeof(int16_t));
        return;
    }
    // Squared curve so the 0-100 range sounds roughly linear to the ear.
    int32_t gain = (int32_t)(vol * vol * 65536 / 10000);
    for (size_t i = 0; i < count; i++) {
        dst[i] = (int16_t)((src[i] * gain) >> 16);
    }
}

static esp_err_t open_channel(uint32_t sample_rate, i2s_chan_handle_t *tx)
{
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num = DMA_DESC_NUM;
    chan_cfg.dma_frame_num = DMA_FRAME_NUM;
    chan_cfg.auto_clear = true;   // send silence when we run out of data
    esp_err_t ret = i2s_new_channel(&chan_cfg, tx, NULL);
    if (ret != ESP_OK) {
        return ret;
    }
    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(sample_rate),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,   // MAX98357A doesn't need MCLK
            .bclk = I2S_BCLK_PIN,
            .ws = I2S_LRC_PIN,
            .dout = I2S_DIN_PIN,
            .din = I2S_GPIO_UNUSED,
        },
    };
    std_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
    ret = i2s_channel_init_std_mode(*tx, &std_cfg);
    if (ret != ESP_OK) {
        i2s_del_channel(*tx);
        *tx = NULL;
    }
    return ret;
}

static void wait_until(int64_t t_us)
{
    int64_t wait = t_us - esp_timer_get_time();
    if (wait > 2000) {
        vTaskDelay(pdMS_TO_TICKS((wait - 1000) / 1000));
    }
    wait = t_us - esp_timer_get_time();
    if (wait > 0) {
        esp_rom_delay_us(wait);
    }
}

static void player_task(void *arg)
{
    play_args_t a = *(play_args_t *)arg;
    free(arg);

    i2s_chan_handle_t tx = NULL;
    int16_t *buf = malloc(CHUNK_SAMPLES * sizeof(int16_t));
    size_t done = 0;   // samples handed to the driver
    bool stopped = false;

    if (buf == NULL || open_channel(a.sample_rate, &tx) != ESP_OK) {
        ESP_LOGE(TAG, "Failed to set up I2S");
        goto out;
    }

    // Fill the DMA buffers before enabling, so output starts exactly on time.
    while (done < a.num_samples) {
        size_t n = a.num_samples - done;
        if (n > CHUNK_SAMPLES) {
            n = CHUNK_SAMPLES;
        }
        scale_chunk(buf, a.samples + done, n);
        size_t loaded = 0;
        i2s_channel_preload_data(tx, buf, n * sizeof(int16_t), &loaded);
        done += loaded / sizeof(int16_t);
        if (loaded < n * sizeof(int16_t)) {
            break;   // DMA buffers full
        }
    }

    if (a.start_us) {
        wait_until(a.start_us);
    }
    const int64_t t_start = esp_timer_get_time();
    i2s_channel_enable(tx);

    while (done < a.num_samples) {
        if (atomic_load(&s_stop)) {
            stopped = true;
            break;
        }
        size_t n = a.num_samples - done;
        if (n > CHUNK_SAMPLES) {
            n = CHUNK_SAMPLES;
        }
        scale_chunk(buf, a.samples + done, n);
        size_t written = 0;
        if (i2s_channel_write(tx, buf, n * sizeof(int16_t), &written, pdMS_TO_TICKS(1000)) != ESP_OK) {
            ESP_LOGE(TAG, "I2S write timed out");
            break;
        }
        done += written / sizeof(int16_t);
    }

    if (!stopped) {
        // Let the queued DMA buffers play out before cutting the clock.
        wait_until(t_start + (int64_t)a.num_samples * 1000000 / a.sample_rate + 20000);
    }
    ESP_LOGI(TAG, "%s: %zu samples @ %lu Hz (%.2f s), started %+lld us from target",
             stopped ? "Stopped" : "Done", done, a.sample_rate,
             (double)a.num_samples / a.sample_rate,
             a.start_us ? t_start - a.start_us : 0LL);

out:
    if (tx) {
        i2s_channel_disable(tx);
        i2s_del_channel(tx);
    }
    free(buf);
    atomic_store(&s_playing, false);
    vTaskDelete(NULL);
}

esp_err_t audio_player_init(void)
{
    ESP_LOGI(TAG, "MAX98357A on BCLK=%d LRC=%d DIN=%d", I2S_BCLK_PIN, I2S_LRC_PIN, I2S_DIN_PIN);
    return ESP_OK;
}

esp_err_t audio_player_play(const uint8_t *data, size_t size, int64_t start_us)
{
    if (data == NULL || size == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    play_args_t parsed = {0};
    esp_err_t ret = parse_wav(data, size, &parsed);
    if (ret != ESP_OK) {
        return ret;
    }
    parsed.start_us = start_us;

    audio_player_stop();
    play_args_t *a = malloc(sizeof(*a));
    if (a == NULL) {
        return ESP_ERR_NO_MEM;
    }
    *a = parsed;
    atomic_store(&s_stop, false);
    atomic_store(&s_playing, true);
    // Higher priority than the video task so audio never underruns.
    if (xTaskCreate(player_task, "audio_player", 4096, a, 6, NULL) != pdPASS) {
        free(a);
        atomic_store(&s_playing, false);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t audio_player_stop(void)
{
    if (!atomic_load(&s_playing)) {
        return ESP_OK;
    }
    atomic_store(&s_stop, true);
    for (int i = 0; i < 200 && atomic_load(&s_playing); i++) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return atomic_load(&s_playing) ? ESP_ERR_TIMEOUT : ESP_OK;
}

bool audio_player_is_playing(void)
{
    return atomic_load(&s_playing);
}

void audio_player_set_volume(uint8_t percent)
{
    atomic_store(&s_volume, percent > 100 ? 100 : percent);
}

void audio_player_set_mute(bool mute)
{
    atomic_store(&s_muted, mute);
}
