# Embedding Video in Firmware

> **Note**: This describes an older approach. The project now uses the **Media Cache** module, which loads media from SD card to flash at runtime. See `main/Media_Cache/README.md` for the current approach.

---

## Overview

Two ways to include video/audio in your ESP32 firmware:

1. **Media Cache (Recommended)**: Load from SD card to flash at runtime
2. **Compile-time Embedding**: Embed files directly into firmware binary

This guide covers compile-time embedding—simpler but less flexible.

## Step 1: Check Video File Size

Check your `bruce.mjpeg` file size:

```bash
ls -lh bruce.mjpeg
```

The ESP32-C6 has 4MB flash total, with ~1.6MB available for the app. If your video + audio exceed that, use Media Cache instead.

## Step 2: Partition Table

Make sure your partition table has enough space for the app. The project uses `partitions.csv`:

```csv
# Name,   Type, SubType, Offset,  Size, Flags
nvs,      data, nvs,     0x9000,  0x6000,
phy_init, data, phy,     0xf000,  0x1000,
factory,  app,  factory, 0x10000, 0x1A0000,
media,    data, 0x40,    0x1B0000, 0xC0000,
```

## Step 3: Embed Video as Binary

Add to `main/CMakeLists.txt`:

```cmake
idf_component_register(
    SRCS "main.c" 
         # ... other sources ...
    INCLUDE_DIRS 
         # ... other includes ...
)

# Embed video file as binary (only when NOT using flash cache)
target_add_binary_data(${COMPONENT_LIB} 
    "${CMAKE_CURRENT_SOURCE_DIR}/bruce.mjpeg" 
    TEXT
)

# Embed audio file as binary
target_add_binary_data(${COMPONENT_LIB} 
    "${CMAKE_CURRENT_SOURCE_DIR}/bruce.wav" 
    TEXT
)
```

## Step 4: Access Embedded Video

Access the embedded binary in your code:

```c
// External symbols for embedded binary
extern const char bruce_mjpeg_start[] asm("_binary_bruce_mjpeg_start");
extern const char bruce_mjpeg_end[] asm("_binary_bruce_mjpeg_end");
extern const char bruce_wav_start[] asm("_binary_bruce_wav_start");
extern const char bruce_wav_end[] asm("_binary_bruce_wav_end");

// Get sizes
size_t video_size = bruce_mjpeg_end - bruce_mjpeg_start;
size_t audio_size = bruce_wav_end - bruce_wav_start;

// Play from embedded data
mjpeg_player_play((const uint8_t *)bruce_mjpeg_start, video_size);
audio_player_play((const uint8_t *)bruce_wav_start, audio_size);
```

## Comparison: Embedding vs Media Cache

| Feature | Compile-time Embedding | Media Cache |
|---------|----------------------|-------------|
| Content updates | Requires reflashing | Just update SD card |
| Build time | Longer (includes media) | Faster |
| Flexibility | Fixed at compile time | Runtime flexibility |
| SD card needed | No (after flashing) | Yes (for initial load) |
| Flash wear | None | Minimal (on content change) |
| Size limit | ~1.6MB total | ~768KB per cache |

## When to Use Which

- **Development/Testing**: Use Media Cache—easier to update content
- **Production (fixed content)**: Embedding can be simpler if content never changes
- **Large media files**: Use Media Cache (larger dedicated partition)

## See Also

- `main/Media_Cache/README.md` - Recommended approach for runtime loading
- `main/MJPEG_Player/README.md` - Video player docs
- `main/Audio_Player/README.md` - Audio player docs
