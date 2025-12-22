# MJPEG Player Module

This module provides functionality to play MJPEG video files from an SD card on the LCD display.

## Current Status

The module is **fully functional** and includes:
- ✅ MJPEG file reading from SD card
- ✅ JPEG frame detection (SOI/EOI markers)
- ✅ Frame buffer management
- ✅ LCD display integration
- ✅ **ESP_NEW_JPEG decoder integrated** - Full JPEG decoding support

## Usage

```c
#include "MJPEG_Player.h"

// Initialize the player
mjpeg_player_init();

// Play a video file (looping)
mjpeg_player_play("/sdcard/bruce.mjpeg", true);

// Or play once
mjpeg_player_play("/sdcard/bruce.mjpeg", false);

// Stop playback
mjpeg_player_stop();

// Check if playing
if (mjpeg_player_is_playing()) {
    // Video is playing
}
```

## JPEG Decoder

The module uses **ESP_NEW_JPEG** from Espressif, which provides:
- ✅ High-performance software JPEG decoder
- ✅ Optimized for ESP32 series chips
- ✅ RGB565 output format (perfect for LCD displays)
- ✅ Support for any image dimensions
- ✅ Efficient memory usage

ESP_NEW_JPEG is automatically included as a dependency in `idf_component.yml`. The decoder is initialized when playback starts and handles all JPEG decoding operations automatically.

For more information about ESP_NEW_JPEG, see: [ESP_NEW_JPEG Introduction](https://developer.espressif.com/blog/2025/09/esp-new-jpeg-introduction/)

## File Format

The player expects MJPEG files (Motion JPEG) which are sequences of JPEG images. You can create them with ffmpeg:

```bash
ffmpeg -i input.mp4 -r 8 -an -f mjpeg -q:v 1 -pix_fmt yuvj420p -vcodec mjpeg bruce.mjpeg
```

## Performance Notes

- Frame rate is controlled by the delay in the player task (currently ~30 FPS)
- Adjust `vTaskDelay(pdMS_TO_TICKS(33))` to change frame rate
- Buffer sizes can be adjusted based on your JPEG frame sizes
- For best performance, use DMA-capable memory (already configured)

