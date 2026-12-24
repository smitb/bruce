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
- **Decoding**: `esp_new_jpeg` (software; the C6 has no JPEG hardware) to RGB565 little-endian, which matches the panel's RAMCTRL setting. Clips must already be rotated to 172x320; `tools/encode_clip.py` does that.
- **Double buffering**: two frame buffers (2 × 110 KB, allocated per clip). A buffer is decoded into only after its previous SPI transfer finished (`on_color_trans_done`), so decoding overlaps the transfer without tearing. If there is memory for only one, it plays with that one: decoding then waits for each transfer, so more frames are dropped.
- **Timing**: frames more than one period late are skipped rather than shown late, so the video can't drift behind the audio.
- **Panel power**: the panel is woken (`SLPOUT`) when a clip starts, the backlight turns on after the first frame is on the panel, and both are switched off (`SLPIN`) when the clip ends.

Each clip logs one summary line. The format is:

```
Done: <n> frames @ <fps> fps, shown <n>, dropped <n>, bad <n>; decode avg <ms> ms, max <ms> ms; took <s> s (clip <s> s)
```

## Performance (ESP32-C6 @ 160 MHz, SPI 40 MHz)

- A 172x320 frame decodes in roughly 30 ms and takes about 22 ms to send over SPI. The two overlap.
- Clips up to about 24 fps play without dropped frames. Larger, higher-quality frames (lower `-q` in `encode_clip.py`) decode more slowly. Check `dropped` in the log line.
