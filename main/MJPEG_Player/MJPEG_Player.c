#include "MJPEG_Player.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_attr.h"
#include "esp_jpeg_common.h"
#include "esp_jpeg_dec.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "MJPEG_PLAYER";

#define NUM_FRAME_BUFFERS   2
#define TRANSFER_TIMEOUT_MS 500

typedef struct {
    const uint8_t *data;
    size_t size;
    uint32_t fps;
    int64_t start_us;
} play_args_t;

static atomic_bool s_playing;
static atomic_bool s_stop;
// Given once per finished LCD color transfer (from the SPI ISR).
static SemaphoreHandle_t s_transfer_done;

static bool IRAM_ATTR on_color_trans_done(esp_lcd_panel_io_handle_t io,
                                          esp_lcd_panel_io_event_data_t *edata, void *user_ctx)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_transfer_done, &woken);
    return woken == pdTRUE;
}

static inline bool is_rst_marker(uint8_t m)
{
    return m >= 0xD0 && m <= 0xD7;
}

/**
 * Walk one JPEG starting at SOI offset @p soi. On success, sets @p len to the
 * number of bytes up to and including EOI. Segments are skipped by their
 * length fields and the entropy-coded data by scanning for the next real
 * marker, so 0xFFD8/0xFFD9 byte pairs inside table data can't confuse it.
 */
static bool parse_jpeg(const uint8_t *d, size_t n, size_t soi, size_t *len)
{
    size_t p = soi + 2;
    while (p + 1 < n) {
        if (d[p] != 0xFF) {
            return false;
        }
        uint8_t m = d[p + 1];
        if (m == 0xFF) {            // fill byte
            p++;
            continue;
        }
        if (m == 0xD9) {            // EOI
            *len = p + 2 - soi;
            return true;
        }
        if (m == 0x01 || is_rst_marker(m)) {   // markers without a length
            p += 2;
            continue;
        }
        if (p + 3 >= n) {
            return false;
        }
        p += 2 + (((size_t)d[p + 2] << 8) | d[p + 3]);
        if (m == 0xDA) {            // SOS: skip entropy-coded data
            while (p + 1 < n) {
                const uint8_t *ff = memchr(d + p, 0xFF, n - p - 1);
                if (ff == NULL) {
                    return false;
                }
                p = ff - d;
                uint8_t next = d[p + 1];
                if (next != 0x00 && !is_rst_marker(next)) {
                    break;          // a real marker (normally EOI)
                }
                p += 2;
            }
        }
    }
    return false;
}

/**
 * Find the next complete JPEG frame at or after @p pos. Skips garbage and
 * corrupt frames. Returns false at the end of the stream.
 */
static bool next_frame(const uint8_t *d, size_t n, size_t pos, size_t *start, size_t *len)
{
    while (pos + 1 < n) {
        const uint8_t *ff = memchr(d + pos, 0xFF, n - pos - 1);
        if (ff == NULL) {
            return false;
        }
        pos = ff - d;
        if (d[pos + 1] == 0xD8 && parse_jpeg(d, n, pos, len)) {
            *start = pos;
            return true;
        }
        pos++;
    }
    return false;
}

static void player_task(void *arg)
{
    play_args_t a = *(play_args_t *)arg;
    free(arg);

    uint8_t *fb[NUM_FRAME_BUFFERS] = {0};
    bool in_flight[NUM_FRAME_BUFFERS] = {0};
    size_t fb_size = 0;
    int n_fb = NUM_FRAME_BUFFERS;
    jpeg_dec_handle_t dec = NULL;
    bool backlight_on = false;

    uint32_t frame_idx = 0, shown = 0, dropped = 0, bad = 0;
    int64_t decode_total_us = 0, decode_max_us = 0;

    esp_lcd_panel_disp_sleep(panel_handle, false);

    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;  // panel RAMCTRL is set to little endian
    cfg.rotate = JPEG_ROTATE_0D;                    // clips are pre-rotated by ffmpeg
    if (jpeg_dec_open(&cfg, &dec) != JPEG_ERR_OK) {
        ESP_LOGE(TAG, "Failed to open JPEG decoder");
        goto done;
    }

    // Discard completions from any drawing done before this clip.
    while (xSemaphoreTake(s_transfer_done, 0) == pdTRUE) {
    }

    const int64_t frame_us = 1000000LL / a.fps;
    const int64_t t0 = a.start_us ? a.start_us : esp_timer_get_time();
    size_t pos = 0, start, len;
    int k = 0;

    while (!atomic_load(&s_stop) && next_frame(a.data, a.size, pos, &start, &len)) {
        pos = start + len;
        const int64_t due = t0 + (int64_t)frame_idx * frame_us;
        frame_idx++;

        // More than a frame behind: skip decoding this one to catch up.
        if (shown > 0 && esp_timer_get_time() > due + frame_us) {
            dropped++;
            continue;
        }

        // fb[k] may still be going out over SPI; transfers finish in order,
        // and fb[k] was queued before the other buffer.
        if (in_flight[k]) {
            xSemaphoreTake(s_transfer_done, pdMS_TO_TICKS(TRANSFER_TIMEOUT_MS));
            in_flight[k] = false;
        }

        jpeg_dec_io_t io = {
            .inbuf = (uint8_t *)a.data + start,
            .inbuf_len = len,
        };
        jpeg_dec_header_info_t hdr;
        int out_len = 0;
        if (jpeg_dec_parse_header(dec, &io, &hdr) != JPEG_ERR_OK ||
            jpeg_dec_get_outbuf_len(dec, &out_len) != JPEG_ERR_OK) {
            bad++;
            continue;
        }
        if (fb_size == 0) {
            for (int i = 0; i < n_fb; i++) {
                fb[i] = jpeg_calloc_align(out_len, 16);
                if (fb[i] == NULL) {
                    n_fb = i;
                }
            }
            if (n_fb == 0) {
                ESP_LOGE(TAG, "Out of memory for a %d byte frame buffer", out_len);
                goto done;
            }
            if (n_fb < NUM_FRAME_BUFFERS) {
                // Decoding now waits for each transfer: more dropped frames, but it plays
                ESP_LOGW(TAG, "Memory for only %d frame buffer(s)", n_fb);
            }
            fb_size = out_len;
        } else if ((size_t)out_len > fb_size) {
            bad++;   // frame larger than the first one; not supported
            continue;
        }

        io.outbuf = fb[k];
        io.out_size = out_len;
        int64_t t = esp_timer_get_time();
        if (jpeg_dec_process(dec, &io) != JPEG_ERR_OK) {
            bad++;
            continue;
        }
        int64_t dt = esp_timer_get_time() - t;
        decode_total_us += dt;
        if (dt > decode_max_us) {
            decode_max_us = dt;
        }

        int64_t wait_us = due - esp_timer_get_time();
        if (wait_us >= 1000) {
            vTaskDelay(pdMS_TO_TICKS(wait_us / 1000));
        }

        esp_lcd_panel_draw_bitmap(panel_handle, Offset_X, Offset_Y,
                                  Offset_X + hdr.width, Offset_Y + hdr.height, fb[k]);
        in_flight[k] = true;
        shown++;

        if (!backlight_on) {
            // Light up only once the first frame is on the panel, so the
            // previous clip's last frame never flashes.
            xSemaphoreTake(s_transfer_done, pdMS_TO_TICKS(TRANSFER_TIMEOUT_MS));
            in_flight[k] = false;
            BK_Light(100);
            backlight_on = true;
        }
        k = (k + 1) % n_fb;
    }

    for (int i = 0; i < NUM_FRAME_BUFFERS; i++) {
        if (in_flight[i]) {
            xSemaphoreTake(s_transfer_done, pdMS_TO_TICKS(TRANSFER_TIMEOUT_MS));
        }
    }

    int64_t elapsed_us = esp_timer_get_time() - t0;
    ESP_LOGI(TAG, "%s: %lu frames @ %lu fps, shown %lu, dropped %lu, bad %lu; "
             "decode avg %.1f ms, max %.1f ms; took %.2f s (clip %.2f s)",
             atomic_load(&s_stop) ? "Stopped" : "Done",
             frame_idx, a.fps, shown, dropped, bad,
             shown ? decode_total_us / 1000.0 / shown : 0.0, decode_max_us / 1000.0,
             elapsed_us / 1e6, frame_idx * frame_us / 1e6);

done:
    BK_Light(0);
    esp_lcd_panel_disp_sleep(panel_handle, true);
    for (int i = 0; i < NUM_FRAME_BUFFERS; i++) {
        if (fb[i]) {
            jpeg_free_align(fb[i]);
        }
    }
    if (dec) {
        jpeg_dec_close(dec);
    }
    atomic_store(&s_playing, false);
    vTaskDelete(NULL);
}

esp_err_t mjpeg_player_init(void)
{
    s_transfer_done = xSemaphoreCreateCounting(NUM_FRAME_BUFFERS + 2, 0);
    if (s_transfer_done == NULL) {
        return ESP_ERR_NO_MEM;
    }
    const esp_lcd_panel_io_callbacks_t cbs = {
        .on_color_trans_done = on_color_trans_done,
    };
    return esp_lcd_panel_io_register_event_callbacks(lcd_io_handle, &cbs, NULL);
}

esp_err_t mjpeg_player_play(const uint8_t *data, size_t size, uint32_t fps, int64_t start_us)
{
    if (data == NULL || size == 0 || fps == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_transfer_done == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    mjpeg_player_stop();

    play_args_t *a = malloc(sizeof(*a));
    if (a == NULL) {
        return ESP_ERR_NO_MEM;
    }
    *a = (play_args_t){ .data = data, .size = size, .fps = fps, .start_us = start_us };

    atomic_store(&s_stop, false);
    atomic_store(&s_playing, true);
    if (xTaskCreate(player_task, "mjpeg_player", 8192, a, 5, NULL) != pdPASS) {
        free(a);
        atomic_store(&s_playing, false);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t mjpeg_player_stop(void)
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

bool mjpeg_player_is_playing(void)
{
    return atomic_load(&s_playing);
}
