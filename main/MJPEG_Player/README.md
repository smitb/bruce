# MJPEG Player

Plays an MJPEG clip (concatenated JPEG frames) from memory-mapped flash on the 172x320 ST7789T, once per call.

## API

```c
mjpeg_player_init();                                      // once, after LCD_Init()
mjpeg_player_play(data, size, fps, start_us);             // returns immediately
mjpeg_player_is_playing();
mjpeg_player_stop();                                      // waits up to 2 s
```

`start_us` is an `esp_timer_get_time()` value: frame *i* is shown at `start_us + i * 1e6 / fps`. `main.c` passes the same `start_us` to `audio_player_play()`, which is how audio and video stay in sync. Pass `0` to start now.

## How it works

- **Frame parsing**: frames are located by walking JPEG segments (SOI → segment lengths → entropy data → EOI) directly in the mapped flash; nothing is copied into RAM.
- **Decoding**: `esp_new_jpeg` (software; the C6 has no JPEG hardware) to RGB565 little-endian, which matches the panel's RAMCTRL setting. Clips must already be rotated to 172x320 (see the ffmpeg command in the top-level README).
- **Double buffering**: two frame buffers (2 × 110 KB, allocated per clip). A buffer is decoded into only after its previous SPI transfer finished (`on_color_trans_done`), so decoding overlaps the transfer without tearing.
- **Timing**: frames more than one period late are skipped rather than shown late, so the video can't drift behind the audio.
- **Panel power**: the panel is woken (`SLPOUT`) when a clip starts, the backlight turns on after the first frame is on the panel, and both are switched off (`SLPIN`) when the clip ends.

Each clip logs one line, e.g.

```
Done: 87 frames @ 12 fps, shown 87, dropped 0, bad 0; decode avg 28.5 ms, max 34.9 ms; took 7.19 s (clip 7.25 s)
```

## Performance (ESP32-C6 @ 160 MHz, SPI 40 MHz)

- Decode ≈ 29 ms for a 172x320 frame of ~1.7 KB; SPI transfer ≈ 22 ms, overlapped.
- The v1 clip plays with 0 dropped frames at 12 fps and also at 24 fps, so ~24 fps clips are feasible. Larger (higher quality) frames decode somewhat slower.
