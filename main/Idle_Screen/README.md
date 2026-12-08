# Idle Screen

While no clip plays, the screen shows a Christmas countdown: a pixel tree in the snow, "**N** days until Christmas" ("Merry Christmas!" on 25 December) and the date. After 25 December it counts down to next year's Christmas.

## When it shows

`main.c` (`update_idle_screen()`, playback task) shows it when all of these hold:

- The countdown switch is ON: Zigbee endpoint 17 or console `c`, saved as NVS `bruce/idle` (default ON).
- The clock is set. The time comes from the Zigbee coordinator. The Zigbee module reads the coordinator's Time cluster (`Time` and `LocalTime`) after joining or rejoining, and then every 6 hours; until the first answer it retries every minute. Without a coordinator, or one that doesn't answer Time reads, the screen stays dark, as before.
- It is within the countdown hours, local time: from hour *from* (0-23) until hour *until* (0-24), default 07:00-23:00. Set them with Zigbee endpoints 18 and 19 (saved as NVS `bruce/idle_from` and `bruce/idle_until`). If *from* is later than *until* the window runs past midnight (e.g. 7-2); if they are equal it shows all day. Outside those hours the panel sleeps with the backlight off.

The playback task wakes every minute while the countdown is on, so it redraws at midnight and switches on and off at the set hours; a changed hour takes effect immediately (after the clip, if one plays). A clip switches it off first (`idle_screen_hide()`); it comes back when the clip is over. The backlight is dimmed to `IDLE_SCREEN_BACKLIGHT` (30 %).

## Memory

Drawing uses the `LCD_Text` canvas, a 110 KB DMA frame buffer. `idle_screen_show()` allocates it, draws, sends it to the panel and frees it again (`lcd_canvas_deinit()`) before it returns. The panel keeps the picture. So nothing stays allocated, and the MJPEG player gets its two frame buffers as before. If the 110 KB is not available, the screen stays dark and is tried again a minute later.

## API

```c
idle_screen_show(&local_tm);   // draw the countdown for this date; panel on, dimmed
idle_screen_hide();            // backlight off, panel asleep
idle_screen_days_until_christmas(&local_tm);   // 0 on 25 December
```

Only the playback task calls these, since it is also the task that starts the players. `local_tm` is local time; `main.c` gets it from `zigbee_get_local_time()` and `gmtime_r()`.
