#pragma once
/*
 * Idle screen: a Christmas countdown ("N days until Christmas") with a small
 * tree and snow, shown while no clip plays. Drawn with the LCD_Text canvas,
 * which is freed again before idle_screen_show() returns: nothing stays
 * allocated, so the MJPEG player still gets its frame buffers.
 * Only call from the task that starts the players (main.c playback_task).
 */
#include <stdbool.h>
#include <time.h>
#include "esp_err.h"

/** Backlight level of the idle screen, percent */
#define IDLE_SCREEN_BACKLIGHT 30

/**
 * Draw the countdown for the date in @p local and switch the panel on, dimmed.
 * Needs 110 KB of DMA memory while drawing (ESP_ERR_NO_MEM otherwise).
 */
esp_err_t idle_screen_show(const struct tm *local);

/** Backlight off and panel asleep (before a clip, or at night). */
void idle_screen_hide(void);

/** Whole days from @p local's date until 25 December (0 on Christmas Day). */
int idle_screen_days_until_christmas(const struct tm *local);
