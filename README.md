# ESP32-C6 MJPEG Video Player with Audio and Zigbee Control

Plays synced MJPEG video and WAV audio from flash on an ST7789T LCD with MAX98357A I2S amp, triggered via Zigbee.

## Features

- **Synced A/V Playback**: Video and audio play together
- **Zigbee Control**: Trigger playback remotely via Zigbee On/Off commands
- **RGB LED Effects**: Pulsating WS2812 LED during playback
- **Media Cache**: Load media from SD card to flash at runtime (avoids SPI bus conflicts)
- **ST7789T LCD**: 172x320 pixel display with backlight control
- **MAX98357A Audio**: I2S audio output
- **SD Card Support**: SPI-mode SD card for media storage
- **JPEG Decoding**: Software decoder (ESP_NEW_JPEG), double-buffered
- **Auto-Off**: Switch turns OFF when playback completes

## How It Works

1. **Startup**: Media files load from SD card to flash cache (if not already cached)
2. **Zigbee**: Device joins Zigbee network and waits for commands
3. **ON Command**: Video and audio play with RGB LED cycling
4. **Playback Complete**: Switch auto-turns OFF, LED turns off
5. **Ready**: Device waits for next ON command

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
│   ├── main.c                 # Main app - Zigbee-triggered playback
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
│   ├── RGB/                   # RGB LED module
│   │   └── RGB.c/h            # WS2812 control
│   └── Zigbee/                # Zigbee HA On/Off Light
│       ├── Zigbee.c/h         # Zigbee stack integration
│       └── README.md          # Docs
├── partitions.csv             # Custom partition table with media partition
├── CMakeLists.txt             # Project build config
├── sdkconfig.defaults         # Default ESP-IDF config
└── README.md                  # This file
```

## Quick Start

### 1. Prepare Media Files

Create your video and audio files:

```bash
# Convert video (172x320, 12 fps, rotated for display orientation).
# The frame rate must match CLIP_FPS in main/main.c.
ffmpeg -y -i input.mp4 \
  -vf "transpose=1,scale=172:320:force_original_aspect_ratio=increase,crop=172:320" \
  -pix_fmt yuv420p -color_range jpeg -q:v 20 -r 12 \
  bruce.mjpeg

# Convert audio (16-bit mono WAV; 16 kHz keeps it small)
ffmpeg -i input.mp3 -ac 1 -ar 16000 -c:a pcm_s16le bruce.wav
```

### 2. Copy to SD Card

1. Format SD card as FAT32
2. Copy `bruce.mjpeg` and `bruce.wav` to the root directory

### 3. Build and Flash

The build runs in Espressif's Docker image, so the only host requirement is Docker. `tools/idf` wraps `idf.py`:

```bash
# One-time (Linux): serial port access for your user, and keep ModemManager off the port
sudo cp tools/udev/99-esp32.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules && sudo udevadm trigger

# Build
tools/idf build

# Flash and watch the log (Ctrl+] to exit the monitor)
tools/idf -p /dev/ttyACM0 flash monitor
```

The ESP32-C6's USB-C port is its native USB-Serial-JTAG and appears as `/dev/ttyACM0`. If flashing can't connect, hold BOOT, tap RESET, release BOOT, and retry.

### 4. First Boot

On first boot:
1. SD card initializes
2. Media files load from SD to flash cache
3. Zigbee starts and searches for a network
4. Device waits for Zigbee commands

On later boots, cached media is used (faster startup).

### 5. Zigbee Pairing

To control playback via Zigbee:

1. Put your Zigbee coordinator in pairing mode (e.g., Home Assistant → Zigbee → Add Device)
2. The ESP32-C6 will automatically join the network
3. LED blinks 3 times (green) when successfully joined
4. The device appears as "Ode to Bruce" (manufacturer: mWerks)
5. Send **ON** command to play video+audio with RGB cycling
6. When playback completes, the switch auto-turns **OFF**

> **Note**: Zigbee and Bluetooth cannot run simultaneously on ESP32-C6 (shared radio). Bluetooth is disabled when Zigbee is enabled.

## Config

Key settings in `main/main.c`:

```c
// Media file paths on SD card
#define SD_VIDEO_PATH "/sdcard/bruce.mjpeg"
#define SD_AUDIO_PATH "/sdcard/bruce.wav"
```

## Module Docs

| Module | Description | Docs |
|--------|-------------|------|
| **MJPEG_Player** | Video playback with ESP_NEW_JPEG decoder | [README](main/MJPEG_Player/README.md) |
| **Audio_Player** | WAV audio via MAX98357A I2S amp | [README](main/Audio_Player/README.md) |
| **Media_Cache** | Runtime SD→Flash caching | [README](main/Media_Cache/README.md) |
| **Zigbee** | Zigbee HA On/Off Light for playback control | [README](main/Zigbee/README.md) |

## Dependencies

ESP-IDF components (auto-downloaded via `idf_component.yml`):
- `espressif/esp_new_jpeg`: JPEG decoder (software; the C6 has no JPEG hardware)
- `espressif/led_strip`: WS2812 RGB LED driver
- `espressif/esp-zigbee-lib`: Zigbee stack for ESP32-C6
- `espressif/esp-zboss-lib`: ZBOSS Zigbee stack
- `esp_lcd`: LCD panel interface
- `esp_vfs_fat`: FAT filesystem support
- `sdmmc_cmd`: SD card commands
- `driver`: I2S audio driver

## Troubleshooting

### Media Not Playing
- Check SD card is FAT32 with `bruce.mjpeg` and `bruce.wav` in root
- Check serial output for cache loading errors
- Run `tools/idf fullclean && tools/idf build` after partition table changes

### Zigbee Issues
- Ensure coordinator is in pairing mode
- Try `tools/idf -p /dev/ttyACM0 erase-flash` to reset Zigbee settings
- Check that LED blinks 3x green when joined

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

- **Video**: plays at the clip's encoded frame rate; decode ≈ 29 ms per 172x320 frame, overlapped with the 40 MHz SPI transfer, so up to ~24 fps works without dropped frames
- **A/V sync**: audio and video start on one shared timestamp (measured start error: a few µs)
- **Audio**: 16-bit mono WAV, 8–48 kHz (16 kHz recommended)

## License

Provided as-is for educational and development purposes.

## Acknowledgments

- ESP-IDF framework by Espressif
- ESP_NEW_JPEG component
- ESP-Zigbee-SDK
- MAX98357A I2S amplifier support
