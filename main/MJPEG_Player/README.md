# MJPEG Player Module

This module provides functionality to play MJPEG video files from an SD card or embedded flash memory on the LCD display, with synchronized audio-video playback support.

## Current Status

The module is **fully functional** and includes:
- ✅ MJPEG file reading from SD card
- ✅ Embedded flash memory playback support
- ✅ JPEG frame detection and decoding
- ✅ Frame buffer management with sliding window
- ✅ LCD display integration (ST7789T)
- ✅ **ESP_NEW_JPEG decoder integrated** - Full JPEG decoding support
- ✅ **Audio-Video synchronization** - Synchronized playback with audio player
- ✅ Performance statistics and monitoring
- ✅ Looping support with synchronized reset

## Usage

```c
#include "MJPEG_Player.h"

// Initialize the player
mjpeg_player_init();

// Play a video file from SD card (looping)
mjpeg_player_play("/sdcard/bruce.mjpeg", true);

// Or play once
mjpeg_player_play("/sdcard/bruce.mjpeg", false);

// Play from embedded flash memory (for videos embedded in firmware)
extern const char bruce_mjpeg_start[] asm("_binary_bruce_mjpeg_start");
extern const char bruce_mjpeg_end[] asm("_binary_bruce_mjpeg_end");
size_t video_size = bruce_mjpeg_end - bruce_mjpeg_start;
mjpeg_player_play_from_memory((const uint8_t *)bruce_mjpeg_start, video_size, true);

// Stop playback
mjpeg_player_stop();

// Check if playing
if (mjpeg_player_is_playing()) {
    // Video is playing
}
```

## Audio-Video Synchronization

The player integrates with the `AV_Sync` module to maintain synchronized playback with audio:
- Video frame timing is synchronized with audio playback
- Both players reset sync on loop to maintain synchronization
- Video plays at its natural rate when behind (prevents freezing)
- Sync is coordinated using mutex to prevent race conditions

**Important**: Initialize AV sync before starting playback:
```c
av_sync_init(15.0f);  // Match your video FPS (15 FPS recommended)
// ... start both audio and video players ...
av_sync_start();  // Start synchronized playback
```

## JPEG Decoder

The module uses **ESP_NEW_JPEG** from Espressif, which provides:
- ✅ High-performance software JPEG decoder
- ✅ Optimized for ESP32 series chips (ESP32-C6)
- ✅ RGB565 output format (perfect for LCD displays)
- ✅ Support for any image dimensions
- ✅ Efficient memory usage with DMA-capable buffers

ESP_NEW_JPEG is automatically included as a dependency. The decoder is initialized when playback starts and handles all JPEG decoding operations automatically.

For more information about ESP_NEW_JPEG, see: [ESP_NEW_JPEG Introduction](https://developer.espressif.com/blog/2025/09/esp-new-jpeg-introduction/)

## File Format

The player expects MJPEG files (Motion JPEG) which are sequences of JPEG images. Create them with ffmpeg using this command:

```bash
ffmpeg -y -i bruce.mp4 -vf "transpose=1,scale=172:320:force_original_aspect_ratio=increase,crop=172:320,format=yuv420p" -pix_fmt yuv420p -color_range jpeg -q:v 20 -r 15 bruce.mjpeg
```

**Command breakdown:**
- `-y`: Overwrite output file if it exists
- `-vf "transpose=1,scale=172:320:force_original_aspect_ratio=increase,crop=172:320,format=yuv420p"`: Rotate 90° clockwise, scale to 172x320, crop to exact size, convert to yuv420p
- `-pix_fmt yuv420p`: Set pixel format
- `-color_range jpeg`: Use JPEG color range
- `-q:v 20`: Video quality (lower = better quality, 20 is a good balance)
- `-r 15`: Frame rate (15 FPS - matches hardware capabilities)

## Performance Notes

- **Actual frame rate**: ~13-14 FPS on ESP32-C6 (hardware limitation)
- **Target frame rate**: 15 FPS (set in `av_sync_init(15.0f)`)
- Frame rate is controlled by AV sync timing and hardware decoding speed
- Video plays at natural rate when behind (no aggressive frame skipping to prevent freezing)
- Buffer sizes are optimized for 128KB JPEG input buffer
- DMA-capable memory is used for optimal performance
- Performance statistics are logged after each playback loop

## Performance Statistics

The player tracks and reports detailed performance metrics:
- File read time per frame
- Header parsing time
- JPEG decode time
- Display update time
- Buffer copy operations
- Total frame processing time
- Average FPS achieved

Statistics are automatically printed after each playback loop completes.

