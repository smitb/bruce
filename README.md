# ESP32-C6 MJPEG Video Player

A complete ESP32-C6 project that plays MJPEG video files from an SD card on an ST7789T LCD display. The project includes RGB LED control, SD card support, and optimized video playback using hardware-accelerated JPEG decoding.

## Features

- **MJPEG Video Playback**: Play MJPEG videos from SD card on LCD display
- **ST7789T LCD Display**: 172x320 pixel display with optimized driver
- **SD Card Support**: SPI-mode SD card with FAT filesystem and long filename support
- **RGB LED Control**: WS2812 RGB LED demo
- **Hardware JPEG Decoding**: Uses ESP_NEW_JPEG for efficient video decoding
- **Optimized Performance**: Pre-transposed video eliminates runtime transpose overhead

## Hardware Requirements

### ESP32-C6 Development Board
- ESP32-C6 microcontroller

### Display
- ST7789T LCD panel (172x320 pixels)
- SPI interface

### SD Card
- MicroSD card (FAT32 formatted)
- SPI interface with proper pull-up resistors

### RGB LED
- WS2812 addressable RGB LED

### Pin Configuration

| Component | Pin | Function |
|-----------|-----|----------|
| LCD | 7 | SCLK (SPI Clock) |
| LCD | 6 | MOSI (SPI Data) |
| LCD | 14 | CS (Chip Select) |
| LCD | 15 | DC (Data/Command) |
| LCD | 21 | RST (Reset) |
| LCD | 22 | Backlight |
| SD Card | 5 | MISO (SPI Data In) |
| SD Card | 4 | CS (Chip Select) |
| RGB LED | 8 | Data |

**Note**: LCD and SD card share SPI2 bus (MOSI, SCLK). SD card uses MISO on pin 5.

## Software Requirements

- ESP-IDF v4.4 or later
- Python 3.x (for ESP-IDF tools)

## Project Structure

```
.
├── main/
│   ├── main.c                 # Main application entry point
│   ├── CMakeLists.txt        # Component build configuration
│   ├── idf_component.yml     # Component dependencies
│   ├── LCD_Driver/           # ST7789T LCD driver
│   │   ├── ST7789.c/h        # LCD initialization and control
│   │   └── Vernon_ST7789T/   # ST7789T panel driver
│   ├── MJPEG_Player/         # MJPEG video player module
│   │   ├── MJPEG_Player.c/h  # Video playback implementation
│   │   └── README.md         # Player documentation
│   ├── SD_Card/              # SD card module
│   │   └── SD_SPI.c/h        # SPI SD card driver
│   └── RGB/                  # RGB LED module
│       └── RGB.c/h           # WS2812 RGB LED control
├── CMakeLists.txt            # Project build configuration
├── sdkconfig.defaults        # Default ESP-IDF configuration
└── README.md                 # This file
```

## Building and Flashing

### 1. Set up ESP-IDF

Follow the [ESP-IDF Getting Started Guide](https://docs.espressif.com/projects/esp-idf/en/latest/esp32c6/get-started/) for your platform.

### 2. Configure the Project

```bash
idf.py set-target esp32c6
idf.py menuconfig
```

Key configurations (already set in `sdkconfig.defaults`):
- FATFS long filename support enabled
- Maximum LFN length: 255

### 3. Build the Project

```bash
idf.py build
```

### 4. Flash to Device

```bash
idf.py -p <PORT> flash
```

Replace `<PORT>` with your serial port (e.g., `/dev/ttyUSB0` on Linux, `COM3` on Windows).

### 5. Monitor Output

```bash
idf.py -p <PORT> monitor
```

Press `Ctrl+]` to exit the monitor.

## Video File Preparation

The MJPEG player expects videos to be pre-transposed to 172x320 pixels (matching the LCD orientation). Use this ffmpeg command to convert your video:

```bash
ffmpeg -y -i input.mp4 \
  -vf "transpose=1,scale=172:320:force_original_aspect_ratio=increase,crop=172:320,format=yuv420p" \
  -pix_fmt yuv420p \
  -color_range jpeg \
  -q:v 20 \
  -r 15 \
  output.mjpeg
```

**Parameters:**
- `transpose=1`: Rotates 90° clockwise (320x172 → 172x320)
- `scale=172:320`: Scales to at least 172x320
- `crop=172:320`: Crops to exactly 172x320
- `-r 15`: Frame rate (15 fps recommended for smooth playback)
- `-q:v 20`: Quality setting (lower = better quality, larger file)

### Copy Video to SD Card

1. Format SD card as FAT32
2. Copy the `.mjpeg` file to the root directory
3. Name it `bruce.mjpeg` (or update the filename in `main.c`)

## Usage

1. **Power on the device**: The RGB LED demo will start automatically
2. **SD Card initialization**: The device will attempt to initialize the SD card
3. **File listing**: On startup, the device lists all files on the SD card
4. **Video playback**: If `bruce.mjpeg` is found, it will start playing automatically in a loop

### Customizing Video File

To play a different video file, edit `main/main.c`:

```c
const char *video_file = "/sdcard/your_video.mjpeg";
esp_err_t ret = mjpeg_player_play(video_file, true);  // true = loop
```

## Dependencies

This project uses the following ESP-IDF components:

- `espressif/esp_new_jpeg`: Hardware-accelerated JPEG decoder
- `espressif/led_strip`: WS2812 RGB LED driver
- `esp_lcd`: LCD panel interface
- `esp_vfs_fat`: FAT filesystem support
- `sdmmc_cmd`: SD card commands

All dependencies are managed via `idf_component.yml` and will be automatically downloaded during build.

## Troubleshooting

### SD Card Not Detected

- **Check wiring**: Ensure all SPI connections are correct
- **Pull-up resistors**: SD cards often require external 10kΩ pull-ups on MOSI, MISO, SCLK, and CS lines
- **Power supply**: Ensure adequate power for SD card (may need external supply)
- **Card format**: SD card must be formatted as FAT32
- **Card compatibility**: Some SD cards may not work; try a different brand/model

### Display Shows Garbage

- **SPI bus**: Verify SPI connections and clock speed
- **Panel offset**: The ST7789 panel uses a 34-pixel X offset (configured in `ST7789.h`)
- **Backlight**: Check backlight pin connection

### Video Playback Issues

- **Video format**: Ensure video is exactly 172x320 pixels
- **File size**: Large files may cause memory issues
- **Frame rate**: Lower frame rates (10-15 fps) work better
- **SD card speed**: Use a fast SD card (Class 10 recommended)

### Build Errors

- **ESP-IDF version**: Ensure you're using ESP-IDF v4.4 or later
- **Python version**: Requires Python 3.6 or later
- **Dependencies**: Run `idf.py reconfigure` if component dependencies fail

## Performance Optimization

The project is optimized for performance:

1. **No runtime transpose**: Videos are pre-transposed during encoding
2. **Hardware JPEG decoding**: Uses ESP32-C6's JPEG decoder
3. **DMA-capable buffers**: All video buffers use DMA-capable memory
4. **Direct display**: Frames are sent directly to LCD without intermediate buffers

## License

This project is provided as-is for educational and development purposes.

## Contributing

Feel free to submit issues or pull requests for improvements!

## Acknowledgments

- ESP-IDF framework by Espressif
- ESP_NEW_JPEG component for hardware-accelerated decoding
- ST7789T driver based on ESP-IDF LCD panel examples

