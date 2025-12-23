# Media Cache - Runtime Flash Storage for ESP32

## Overview

The Media Cache module solves the problem of SD card being locked during screen writes on ESP32-based video players. It provides a way to:

1. **Load** video/audio files from SD card at runtime
2. **Cache** them in a dedicated flash partition
3. **Play** from flash without SD card conflicts

## Why Use Flash Cache?

On ESP32-C6 with ST7789 display, the SD card and LCD share the same SPI bus. When writing to the screen, the SD card cannot be accessed simultaneously. By caching media to flash:

- Media plays smoothly from flash without SD conflicts
- Once cached, SD card is only needed for updating content
- Flash access is faster than SD card access
- Supports memory-mapped read access for efficient playback

## Setup

### 1. Partition Table

Create or modify `partitions.csv` in your project root:

```csv
# Name,   Type, SubType, Offset,  Size, Flags
nvs,      data, nvs,     0x9000,  0x6000,
phy_init, data, phy,     0xf000,  0x1000,
factory,  app,  factory, 0x10000, 0x1A0000,
media,    data, 0x40,    0x1B0000, 0xC0000,
```

The `media` partition provides ~768KB for video + audio files.

### 2. sdkconfig

Enable custom partition table:

```
CONFIG_PARTITION_TABLE_CUSTOM=y
CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions.csv"
CONFIG_PARTITION_TABLE_FILENAME="partitions.csv"
```

### 3. SD Card Files

Place your media files on the SD card:
- `/sdcard/bruce.mjpeg` - MJPEG video file
- `/sdcard/bruce.wav` - WAV audio file

## Usage

### Basic Usage

```c
#include "Media_Cache.h"

// Initialize the cache
media_cache_init();

// Configure and load from SD card
media_cache_config_t config = {
    .video_sd_path = "/sdcard/bruce.mjpeg",
    .audio_sd_path = "/sdcard/bruce.wav",
    .force_reload = false  // Only reload if not already cached
};
media_cache_load_from_sd(&config);

// Get pointers to cached data
const uint8_t *video_ptr;
size_t video_size;
media_cache_get_video_ptr(&video_ptr, &video_size);

const uint8_t *audio_ptr;
size_t audio_size;
media_cache_get_audio_ptr(&audio_ptr, &audio_size);

// Use pointers with your player
mjpeg_player_play(video_ptr, video_size, true);
audio_player_play(audio_ptr, audio_size, true);
```

### Check Cache Status

```c
media_cache_status_t status;
media_cache_get_status(&status);

printf("Video: %zu KB (%s)\n", 
       status.video_size / 1024, 
       status.video_cached ? "cached" : "not cached");
printf("Audio: %zu KB (%s)\n", 
       status.audio_size / 1024, 
       status.audio_cached ? "cached" : "not cached");
printf("Free space: %zu KB\n", status.free_space / 1024);
```

### Force Reload from SD Card

```c
media_cache_config_t config = {
    .video_sd_path = "/sdcard/bruce.mjpeg",
    .audio_sd_path = "/sdcard/bruce.wav",
    .force_reload = true  // Always reload, even if cached
};
media_cache_load_from_sd(&config);
```

### Clear Cache

```c
media_cache_clear();  // Erases cache header, invalidates cached data
```

## API Reference

| Function | Description |
|----------|-------------|
| `media_cache_init()` | Initialize the cache system, find partition |
| `media_cache_load_from_sd()` | Load files from SD card to flash |
| `media_cache_check_status()` | Quick check if video/audio are cached |
| `media_cache_get_video_ptr()` | Get memory-mapped pointer to video |
| `media_cache_get_audio_ptr()` | Get memory-mapped pointer to audio |
| `media_cache_get_status()` | Get detailed cache status info |
| `media_cache_clear()` | Invalidate the cache |
| `media_cache_deinit()` | Release resources |

## Flash Wear Considerations

Flash memory has limited erase cycles (~10,000-100,000). The Media Cache:

- Only writes when `force_reload` is true or cache is empty
- Uses sector-aligned writes for efficiency
- Caches files persistently across reboots

For typical use (occasional content updates), this should last many years.

## Memory Layout

```
┌─────────────────────────────┐  0x000000 (Partition Start)
│      Cache Header (4KB)     │  - Magic, version, offsets, CRCs
├─────────────────────────────┤  0x001000
│                             │
│      Video Data             │
│      (sector-aligned)       │
│                             │
├─────────────────────────────┤
│                             │
│      Audio Data             │
│      (sector-aligned)       │
│                             │
├─────────────────────────────┤
│                             │
│      Free Space             │
│                             │
└─────────────────────────────┘  (Partition End)
```

## Troubleshooting

### "Media partition not found"
- Ensure `partitions.csv` has the `media` partition
- Rebuild with `idf.py fullclean && idf.py build`
- Flash partition table: `idf.py partition-table-flash`

### "Failed to open video/audio file"
- Check SD card is mounted at `/sdcard`
- Verify file names match configuration
- Ensure SD card is FAT32 formatted

### "File too large for partition"
- Increase partition size in `partitions.csv`
- Reduce video/audio file size
- Check total of both files fits in partition

## License

Part of the ESP32-C6 Video Player project.

