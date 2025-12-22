# Embedding Video in Firmware - Guide

## Step 1: Check Video File Size

First, check the size of your `bruce.mjpeg` file:

```bash
ls -lh bruce.mjpeg
```

**Important**: Your ESP32-C6 has 4MB flash total, with ~2.9MB available after partitions. If your video is >2MB, it won't fit.

## Step 2: Add Video to Partition Table

Edit `partitions.csv` (or create one) to add a storage partition for the video:

```csv
# Name,   Type, SubType, Offset,  Size, Flags
nvs,      data, nvs,     0x9000,  0x6000,
phy_init, data, phy,     0xf000,  0x1000,
factory,  app,  factory, 0x10000, 0x100000,
storage,  data, spiffs,  ,        0x200000,  # 2MB for video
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

# Embed video file as binary
target_add_binary_data(${COMPONENT_LIB} 
    "${CMAKE_CURRENT_SOURCE_DIR}/bruce.mjpeg" 
    TEXT
)
```

## Step 4: Access Embedded Video

In your code, access the embedded binary:

```c
#include "esp_rom_sys.h"

// External symbol for embedded binary
extern const char bruce_mjpeg_start[] asm("_binary_bruce_mjpeg_start");
extern const char bruce_mjpeg_end[] asm("_binary_bruce_mjpeg_end");

// Get size
size_t video_size = bruce_mjpeg_end - bruce_mjpeg_start;

// Use as memory buffer instead of file
// Modify MJPEG_Player to accept memory buffer instead of FILE*
```

## Alternative: Use SPIFFS/LittleFS Partition

Instead of embedding, mount a filesystem partition and copy video there:

1. Create partition for filesystem (see Step 2)
2. Format partition with SPIFFS/LittleFS
3. Copy video file to partition using `idf.py spiffsgen` or `mkspiffs`
4. Mount filesystem and read from it (faster than SD card, but still requires filesystem overhead)

## Recommendation

**For your use case (11 FPS, ~400ms read spikes):**

1. **If video < 1MB**: Embedding makes sense - eliminates SD card I/O completely
2. **If video 1-2MB**: Consider SPIFFS partition - good balance
3. **If video > 2MB**: Stick with SD card - no other option

**Current performance suggests SD card is the bottleneck.** Embedding would:
- Eliminate 405ms read spikes
- Improve FPS from 11 to potentially 15-20 FPS
- Make playback much smoother

## Quick Test

To test if embedding helps, first check your video file size:

```bash
# On your host machine
ls -lh /path/to/bruce.mjpeg
```

If it's < 1MB, embedding is highly recommended!

