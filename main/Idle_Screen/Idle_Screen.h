#pragma once
/*
 * Idle screen: a Christmas countdown ("N days until Christmas") with a small
 * tree and snow, shown while no clip plays; at Christmas a 3-frame
 * animation (falling snow, twinkling star and lights) instead. Drawn with the LCD_Text canvas,
 * which is freed again before idle_screen_show() returns: nothing stays
 * allocated, so the MJPEG player still gets its frame buffers.
 * Only call from the task that starts the players (main.c playback_task).
 */
#include <stdbool.h>
#include <time.h>
#include "esp_err.h"

/** Backlight level of the idle screen, percent */
#define IDLE_SCREEN_BACKLIGHT 30

/** Christmas animation: number of frames and how long each one shows */
#define IDLE_SCREEN_FRAMES   3
#define IDLE_SCREEN_FRAME_MS 800

/**
 * Draw the countdown for the date in @p local and switch the panel on, dimmed.
 * With @p frame >= 0 (see idle_screen_is_christmas()) it draws that frame
 * (0 .. IDLE_SCREEN_FRAMES-1) of a small "Merry Christmas!" animation instead;
 * the caller calls it again every IDLE_SCREEN_FRAME_MS with the next frame.
 * Needs 110 KB of DMA memory while drawing (ESP_ERR_NO_MEM otherwise).
 */
esp_err_t idle_screen_show(const struct tm *local, int frame);

/** Show a title and three lines of text instead (how to reach the ornament, Wi-Fi only variant). */
esp_err_t idle_screen_show_text(const char *title, const char lines[3][41]);

/** Backlight off and panel asleep (before a clip, or at night). */
void idle_screen_hide(void);

/** Whole days from @p local's date until 25 December (0 on Christmas Day). */
int idle_screen_days_until_christmas(const struct tm *local);

/** True on 25 December, and with @p second_day also on the 26th: show the animation. */
bool idle_screen_is_christmas(const struct tm *local, bool second_day);
