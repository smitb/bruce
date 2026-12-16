#include "LCD_Text.h"
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "ST7789.h"
#include "font8x16.h"

#define PANEL_W EXAMPLE_LCD_H_RES   // 172
#define PANEL_H EXAMPLE_LCD_V_RES   // 320

static uint16_t *s_fb;   // panel layout (portrait), RGB565 little endian

static inline void put(int x, int y, uint16_t c)
{
    // Viewer (landscape) -> panel (portrait), same as ffmpeg transpose=1.
    if ((unsigned)x < CANVAS_W && (unsigned)y < CANVAS_H) {
        s_fb[x * PANEL_W + (PANEL_W - 1 - y)] = c;
    }
}

esp_err_t lcd_canvas_alloc(void)
{
    if (s_fb == NULL) {
        s_fb = heap_caps_malloc(PANEL_W * PANEL_H * 2, MALLOC_CAP_DMA);
        if (s_fb == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }
    return ESP_OK;
}

esp_err_t lcd_canvas_init(void)
{
    esp_err_t ret = lcd_canvas_alloc();
    if (ret != ESP_OK) {
        return ret;
    }
    lcd_canvas_fill(0);
    lcd_canvas_show();
    esp_lcd_panel_disp_sleep(panel_handle, false);
    BK_Light(100);
    return ESP_OK;
}

void lcd_canvas_deinit(void)
{
    free(s_fb);
    s_fb = NULL;
}

void lcd_canvas_fill(uint16_t color)
{
    for (int i = 0; i < PANEL_W * PANEL_H; i++) {
        s_fb[i] = color;
    }
}

void lcd_fill_rect(int x, int y, int w, int h, uint16_t color)
{
    for (int yy = y; yy < y + h; yy++) {
        for (int xx = x; xx < x + w; xx++) {
            put(xx, yy, color);
        }
    }
}

int lcd_text(int x, int y, const char *s, uint16_t color, int scale)
{
    for (; *s; s++) {
        unsigned char ch = *s;
        if (ch < FONT_FIRST || ch > FONT_LAST) {
            ch = '?';
        }
        const uint8_t *g = font8x16[ch - FONT_FIRST];
        for (int row = 0; row < FONT_H; row++) {
            for (int col = 0; col < FONT_W; col++) {
                if (g[row] & (0x80 >> col)) {
                    lcd_fill_rect(x + col * scale, y + row * scale, scale, scale, color);
                }
            }
        }
        x += FONT_W * scale;
    }
    return x;
}

void lcd_canvas_show(void)
{
    esp_lcd_panel_draw_bitmap(panel_handle, Offset_X, Offset_Y,
                              Offset_X + PANEL_W, Offset_Y + PANEL_H, s_fb);
    // A parameter command is only sent after all queued pixel transfers have
    // finished (esp_lcd SPI behaviour), so after this NOP the canvas is free.
    esp_lcd_panel_io_tx_param(lcd_io_handle, 0x00, NULL, 0);
}
