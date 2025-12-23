# MJPEG Player Module

Plays MJPEG video on the LCD from memory buffers (cached in flash or embedded at compile time).

## Status

The module is fully working:
- MJPEG playback from memory buffer (flash)
- JPEG frame detection and decoding
- Frame buffer management with sliding window
- LCD display integration (ST7789T)
- ESP_NEW_JPEG decoder
- Performance stats and monitoring
- Screen backlight control (auto on/off)
- Screen clear to black after playback

## Architecture

The MJPEG player is a **single-play module**—it plays video once and exits. Looping and audio coordination are handled by `main.c`, which:
- Starts both video and audio players together
- Waits for both to finish
- Adds random delays between loops
- Controls RGB LED effects during waits

## Usage

```c
#include "MJPEG_Player.h"

// Initialize the player
mjpeg_player_init();

// Play from memory buffer (plays once, returns when done)
// Video data can come from:
// - Media Cache (loaded from SD card to flash at runtime)
// - Embedded binary (compiled into firmware)
esp_err_t ret = mjpeg_player_play(video_data, video_size);

// Check if still playing (useful when coordinating with audio)
while (mjpeg_player_is_playing()) {
    vTaskDelay(pdMS_TO_TICKS(100));
}

// Stop playback manually (optional)
mjpeg_player_stop();
```

### With Media Cache (Recommended)

```c
#include "MJPEG_Player.h"
#include "Media_Cache.h"

// Initialize cache and player
media_cache_init();
mjpeg_player_init();

// Load from SD card to flash (only if not already cached)
media_cache_config_t config = {
    .video_sd_path = "/sdcard/bruce.mjpeg",
    .audio_sd_path = "/sdcard/bruce.wav",
    .force_reload = false
};
media_cache_load_from_sd(&config);

// Get pointer to cached video
const uint8_t *video_data;
size_t video_size;
media_cache_get_video_ptr(&video_data, &video_size);

// Play video
mjpeg_player_play(video_data, video_size);
```

### With Embedded Binary

```c
// Symbols from CMakeLists.txt target_add_binary_data
extern const char bruce_mjpeg_start[] asm("_binary_bruce_mjpeg_start");
extern const char bruce_mjpeg_end[] asm("_binary_bruce_mjpeg_end");

size_t video_size = bruce_mjpeg_end - bruce_mjpeg_start;
mjpeg_player_play((const uint8_t *)bruce_mjpeg_start, video_size);
```

## API Reference

| Function | Description |
|----------|-------------|
| `mjpeg_player_init()` | Initialize the MJPEG player |
| `mjpeg_player_play(data, size)` | Play MJPEG from memory buffer (single play) |
| `mjpeg_player_stop()` | Stop current playback |
| `mjpeg_player_is_playing()` | Check if video is playing |

## Screen Control

The player manages the LCD backlight automatically:
- **Before playback**: Backlight turns ON (100%)
- **After playback**: Screen clears to black, backlight turns OFF

This gives visual feedback and saves power between loops.

## JPEG Decoder

Uses **ESP_NEW_JPEG** from Espressif:
- Software JPEG decoder optimized for ESP32 series (ESP32-C6)
- RGB565 output format (works well with LCD displays)
- Supports any image dimensions
- Efficient memory usage with DMA-capable buffers

ESP_NEW_JPEG is included as a dependency automatically.

## File Format

The player expects MJPEG files (sequences of JPEG images). Create them with ffmpeg:

```bash
ffmpeg -y -i input.mp4 \
  -vf "transpose=1,scale=172:320:force_original_aspect_ratio=increase,crop=172:320,format=yuv420p" \
  -pix_fmt yuv420p \
  -color_range jpeg \
  -q:v 20 \
  -r 15 \
  bruce.mjpeg
```

**What the flags do:**
- `-vf "transpose=1,..."`: Rotate 90° clockwise, scale to 172x320, crop to exact size
- `-pix_fmt yuv420p`: Set pixel format
- `-color_range jpeg`: Use JPEG color range
- `-q:v 20`: Video quality (lower = better, 20 is a good balance)
- `-r 15`: Frame rate (15 FPS matches hardware capabilities)

## Performance

- **Actual frame rate**: ~13-14 FPS on ESP32-C6 (hardware limitation)
- **Target frame rate**: 15 FPS recommended
- Buffer sizes are set for 128KB JPEG input buffer
- Uses DMA-capable memory
- Performance stats are logged after each playback

## Performance Stats

The player tracks metrics after each playback:
- File read time per frame
- Header parsing time
- JPEG decode time
- Display update time
- Total frame processing time
- Average FPS achieved
