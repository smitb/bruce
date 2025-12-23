# ESP32-C6 MJPEG Video Player with Audio

Plays synced MJPEG video and WAV audio from flash on an ST7789T LCD with MAX98357A I2S amp.

## Features

- **Synced A/V Playback**: Video and audio play together
- **Media Cache**: Load media from SD card to flash at runtime (avoids SPI bus conflicts)
- **ST7789T LCD**: 172x320 pixel display with backlight control
- **MAX98357A Audio**: I2S audio output
- **SD Card Support**: SPI-mode SD card for media storage
- **RGB LED Effects**: Pulsating WS2812 LED between playback loops
- **Hardware JPEG Decoding**: Uses ESP_NEW_JPEG
- **Auto Looping**: Random 5-15 second delays between loops
- **Power-Aware**: Screen turns off between loops

## How It Works

1. **Startup**: Media files load from SD card to flash cache (if not already cached)
2. **Playback**: Video and audio play from flash
3. **Loop Complete**: Screen clears to black, backlight turns off
4. **Wait Period**: RGB LED pulsates for 5-15 seconds (random)
5. **Next Loop**: Backlight turns on, playback restarts

This solves the SPI bus conflict between SD card and LCD.

## Hardware

### Components
- ESP32-C6 dev board (4MB flash)
- ST7789T LCD panel (172x320 pixels, SPI)
- MAX98357A I2S amp
- MicroSD card (FAT32)
- WS2812 RGB LED
- Speaker

### Pin Configuration

| Component | Pin | Function |
|-----------|-----|----------|
| **LCD (SPI)** | | |
| LCD | 7 | SCLK |
| LCD | 6 | MOSI |
| LCD | 14 | CS |
| LCD | 15 | DC |
| LCD | 21 | RST |
| LCD | 22 | Backlight |
| **SD Card (SPI)** | | |
| SD Card | 5 | MISO |
| SD Card | 4 | CS |
| **Audio (I2S)** | | |
| MAX98357A | 19 | BCLK |
| MAX98357A | 20 | DIN |
| MAX98357A | 18 | LRC |
| **RGB LED** | | |
| WS2812 | 8 | Data |

LCD and SD card share SPI2 bus (MOSI, SCLK). The Media Cache loads files to flash to avoid SPI conflicts during playback.

## Project Structure

```
.
├── main/
│   ├── main.c                 # Main app - coordinates playback loops
│   ├── CMakeLists.txt         # Build config
│   ├── idf_component.yml      # Component deps
│   ├── LCD_Driver/            # ST7789T LCD driver
│   │   ├── ST7789.c/h         # LCD init and control
│   │   └── Vernon_ST7789T/    # ST7789T panel driver
│   ├── MJPEG_Player/          # Video player module
│   │   ├── MJPEG_Player.c/h   # Video playback from memory
│   │   └── README.md          # Docs
│   ├── Audio_Player/          # WAV audio player module
│   │   ├── Audio_Player.c/h   # Audio playback via I2S
│   │   └── README.md          # Docs
│   ├── Media_Cache/           # Flash caching system
│   │   ├── Media_Cache.c/h    # SD → Flash caching
│   │   └── README.md          # Docs
│   ├── SD_Card/               # SD card module
│   │   └── SD_SPI.c/h         # SPI SD card driver
│   └── RGB/                   # RGB LED module
│       └── RGB.c/h            # WS2812 control
├── partitions.csv             # Custom partition table with media partition
├── CMakeLists.txt             # Project build config
├── sdkconfig.defaults         # Default ESP-IDF config
├── EMBED_VIDEO_GUIDE.md       # Alternative: compile-time embedding guide
└── README.md                  # This file
```

## Quick Start

### 1. Prepare Media Files

Create your video and audio files:

```bash
# Convert video (172x320, 15fps, rotated for display orientation)
ffmpeg -y -i input.mp4 \
  -vf "transpose=1,scale=172:320:force_original_aspect_ratio=increase,crop=172:320" \
  -pix_fmt yuv420p -color_range jpeg -q:v 20 -r 15 \
  bruce.mjpeg

# Convert audio (mono WAV, any sample rate)
ffmpeg -i input.mp3 -ac 1 bruce.wav
```

### 2. Copy to SD Card

1. Format SD card as FAT32
2. Copy `bruce.mjpeg` and `bruce.wav` to the root directory

### 3. Build and Flash

```bash
# Set up ESP-IDF environment
. /opt/esp/idf/export.sh

# Set target and build
idf.py set-target esp32c6
idf.py build

# Flash to device
idf.py -p /dev/ttyUSB0 flash

# Monitor output
idf.py -p /dev/ttyUSB0 monitor
```

### 4. First Boot

On first boot:
1. SD card initializes
2. Media files load from SD to flash cache
3. Playback loop starts

On later boots, cached media is used (faster startup).

## Config

Key settings in `main/main.c`:

```c
// Media file paths on SD card
#define SD_VIDEO_PATH "/sdcard/bruce.mjpeg"
#define SD_AUDIO_PATH "/sdcard/bruce.wav"

// Random wait between playback loops (seconds)
#define LOOP_WAIT_MIN_SEC  5
#define LOOP_WAIT_MAX_SEC  15

// Use flash cache (1) or embedded media (0)
#define USE_FLASH_CACHE 1
```

## Module Docs

| Module | Description | Docs |
|--------|-------------|------|
| **MJPEG_Player** | Video playback with ESP_NEW_JPEG decoder | [README](main/MJPEG_Player/README.md) |
| **Audio_Player** | WAV audio via MAX98357A I2S amp | [README](main/Audio_Player/README.md) |
| **Media_Cache** | Runtime SD→Flash caching | [README](main/Media_Cache/README.md) |

## Dependencies

ESP-IDF components (auto-downloaded via `idf_component.yml`):
- `espressif/esp_new_jpeg`: Hardware JPEG decoder
- `espressif/led_strip`: WS2812 RGB LED driver
- `esp_lcd`: LCD panel interface
- `esp_vfs_fat`: FAT filesystem support
- `sdmmc_cmd`: SD card commands
- `driver`: I2S audio driver

## Troubleshooting

### Media Not Playing
- Check SD card is FAT32 with `bruce.mjpeg` and `bruce.wav` in root
- Check serial output for cache loading errors
- Run `idf.py fullclean && idf.py build` after partition table changes

### No Audio
- Verify MAX98357A wiring (BCLK=GPIO19, DIN=GPIO20, LRC=GPIO18)
- SD pin on MAX98357A should be HIGH (3.3V) or floating
- WAV file must be mono (stereo not supported)

### Display Issues
- Verify LCD SPI connections
- Check backlight pin (GPIO22)
- ST7789 uses 34-pixel X offset (configured in driver)

### SD Card Issues
- Add 10kΩ pull-up resistors on SPI lines
- Try a different SD card (some cards don't work)
- Check power supply

## Performance

- **Video FPS**: ~13-14 FPS (ESP32-C6 hardware limit)
- **Audio**: 44.1kHz mono (configurable via WAV file)
- **Cache Load Time**: ~10-20 seconds for typical media
- **Flash Wear**: Minimal (only writes when content changes)

## License

Provided as-is for educational and development purposes.

## Acknowledgments

- ESP-IDF framework by Espressif
- ESP_NEW_JPEG component
- MAX98357A I2S amplifier support
