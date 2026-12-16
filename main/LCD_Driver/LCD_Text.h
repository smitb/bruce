#pragma once
/*
 * Minimal text/rectangle drawing for status screens (upload mode).
 * Coordinates are in the orientation the viewer sees: landscape, 320 x 172,
 * the same orientation the videos are made in (tools/encode_clip.py rotates
 * them onto the portrait panel with ffmpeg transpose=1; this module does the same rotation).
 * Not for use while the MJPEG player runs.
 */
#include <stdint.h>
#include "esp_err.h"

#define CANVAS_W 320
#define CANVAS_H 172

#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

/** Allocate the canvas (110 KB) and switch the panel and backlight on. */
esp_err_t lcd_canvas_init(void);

/** Only allocate the canvas (110 KB, contents undefined); the panel and backlight are left alone. */
esp_err_t lcd_canvas_alloc(void);

/** Free the frame buffer (110 KB). The picture stays on the panel; lcd_canvas_init() allocates it again. */
void lcd_canvas_deinit(void);

void lcd_canvas_fill(uint16_t color);
void lcd_fill_rect(int x, int y, int w, int h, uint16_t color);

/** Draw text with the 8x16 font, scaled 1-4x. Returns the x after the text. */
int lcd_text(int x, int y, const char *s, uint16_t color, int scale);

/** Send the canvas to the panel and wait until the transfer is done. */
void lcd_canvas_show(void);
