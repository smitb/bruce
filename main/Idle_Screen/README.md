# Idle Screen

While no clip plays, the screen shows a Christmas countdown: a pixel tree in the snow, "**N** days until Christmas" and the date. On 25 December it shows "Merry Christmas!" with a small animation instead; after that it counts down to next year's Christmas. A switch keeps the animation on 26 December too (second Christmas day, as in the Netherlands).

## When it shows

`main.c` (`update_idle_screen()`, playback task) shows it when all of these hold:

- The countdown switch is ON: Zigbee endpoint 17 or console `c`, saved as NVS `bruce/idle` (default ON).
- The clock is set. In the Wi-Fi only version the time comes from NTP or a phone (see `main/Wifi_Control/`). Otherwise it comes from the Zigbee coordinator. The Zigbee module reads the coordinator's Time cluster (`Time` and `LocalTime`) after joining or rejoining, and then every 6 hours; until the first answer it retries every minute. Without a coordinator, or one that doesn't answer Time reads, the screen stays dark, as before.
- It is within the countdown hours, local time: from hour *from* (0-23) until hour *until* (0-24), default 07:00-23:00. Set them with Zigbee endpoints 18 and 19 (saved as NVS `bruce/idle_from` and `bruce/idle_until`). If *from* is later than *until* the window runs past midnight (e.g. 7-2); if they are equal it shows all day. Outside those hours the panel sleeps with the backlight off.

The playback task wakes every minute while the countdown is on, so it redraws at midnight and switches on and off at the set hours; a changed hour takes effect immediately (after the clip, if one plays). A clip switches it off first (`idle_screen_hide()`); it comes back when the clip is over. The backlight is dimmed to `IDLE_SCREEN_BACKLIGHT` (30 %).

## Christmas

On 25 December, and on the 26th if the second Christmas day switch is ON (Zigbee endpoint 21, console `x`, or the Wi-Fi control page; saved as NVS `bruce/xmas2`, default OFF), the countdown is replaced by an animation of `IDLE_SCREEN_FRAMES` (3) frames, each shown for `IDLE_SCREEN_FRAME_MS` (800 ms): the snow falls a little each frame, the star twinkles, the baubles' colours move on one place, "Merry" changes colour, and there are presents under the tree. `main.c` picks the frame from `esp_timer_get_time()` and wakes the playback task every frame while the animation shows (`idle_screen_animating()`); a frame is a whole redraw (the canvas is allocated and freed again for every frame, so between frames nothing stays allocated, as on other days). The panel is woken only after a frame has been sent, and `lcd_canvas_alloc()` doesn't blank it first, so frames change without flicker. When it is over (midnight, or the switch turned OFF on the 26th) the next check draws the countdown to next Christmas (on the 26th 364 days, or 365 when a 29 February comes in between).

## Memory

Drawing uses the `LCD_Text` canvas, a 110 KB DMA frame buffer. `idle_screen_show()` allocates it, draws, sends it to the panel and frees it again (`lcd_canvas_deinit()`) before it returns. The panel keeps the picture. So nothing stays allocated, and the MJPEG player gets its two frame buffers as before. If the 110 KB is not available, the screen stays dark and is tried again a minute later.

## API

```c
idle_screen_show(&local_tm, frame);   // frame -1: countdown for this date, 0-2: Christmas animation; panel on, dimmed
idle_screen_show_text(title, lines);   // how to reach the ornament (Wi-Fi only version)
idle_screen_hide();            // backlight off, panel asleep
idle_screen_days_until_christmas(&local_tm);   // 0 on 25 December
idle_screen_is_christmas(&local_tm, second_day);   // 25 December, or also the 26th: animate
```

Only the playback task calls these, since it is also the task that starts the players. `local_tm` is local time; `main.c` gets it from `control_get_local_time()`.
