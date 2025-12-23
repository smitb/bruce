# Audio Player Module

This module provides WAV audio playback functionality for the ESP32-C6 using the MAX98357A I2S amplifier.

## Features

- **I2S Audio Output**: Uses ESP-IDF I2S driver for high-quality audio playback
- **WAV File Support**: Plays WAV audio files (PCM format)
- **SD Card Support**: Play WAV files from SD card
- **Automatic Format Detection**: Reads sample rate and bit depth from WAV header
- **Dynamic I2S Configuration**: Automatically configures I2S based on WAV file parameters
- **Looping**: Optional audio looping functionality
- **Non-blocking**: Audio playback runs in a separate FreeRTOS task

## Hardware Requirements

### MAX98357A I2S Amplifier
- **VIN**: Connect to 3.3V on ESP32-C6
- **GND**: Connect to GND on ESP32-C6
- **BCLK**: Connect to GPIO1 (Bit Clock)
- **DIN**: Connect to GPIO2 (Data In)
- **LRC**: Connect to GPIO3 (Left-Right Clock / Word Select)
- **SD**: Connect to 3.3V or leave floating (Shutdown pin, active high)

### Pin Configuration

The default GPIO pins can be changed in `Audio_Player.h`:

```c
#define I2S_BCLK_PIN    1   // Bit Clock (BCLK)
#define I2S_DIN_PIN     2   // Data In (DIN)
#define I2S_LRC_PIN     3   // Left-Right Clock (LRC/WS)
```

**Note**: Make sure these pins don't conflict with other peripherals (LCD, SD card, etc.)

## Audio Format

The audio player supports **WAV files** with the following specifications:
- **Format**: PCM (uncompressed)
- **Sample Rate**: Any (automatically detected from WAV header)
- **Bit Depth**: 8-bit or 16-bit (automatically detected)
- **Channels**: Mono only (1 channel required)

The player reads the WAV file header to determine the audio parameters and automatically configures the I2S driver accordingly. Stereo files will be rejected.

## Converting Audio Files

You can use any audio file and convert it to WAV format. The player will handle the rest:

```bash
# Convert MP3 to WAV (mono required)
ffmpeg -i input.mp3 -ar 44100 -ac 1 output.wav
```

Parameters:
- `-ar 44100`: Sample rate of 44100 Hz (optional, any rate works)
- `-ac 1`: Mono (1 channel) - required

## Usage

### 1. Initialize the Audio Player

```c
#include "Audio_Player.h"

esp_err_t ret = audio_player_init();
if (ret != ESP_OK) {
    ESP_LOGE("MAIN", "Failed to initialize audio player");
}
```

### 2. Play WAV File from SD Card

```c
// Play WAV file from SD card
esp_err_t ret = audio_player_play("/sdcard/bruce.wav", false);  // false = don't loop
if (ret == ESP_OK) {
    ESP_LOGI("MAIN", "Audio playback started");
}
```

### 3. Control Playback

```c
// Check if audio is playing
if (audio_player_is_playing()) {
    printf("Audio is currently playing\n");
}

// Stop audio playback
audio_player_stop();

// Set volume (placeholder - MAX98357A doesn't support hardware volume control)
audio_player_set_volume(80);  // 0-100
```

## API Reference

### `audio_player_init()`
Initialize the I2S driver and audio player.

**Returns**: `ESP_OK` on success, error code otherwise.

### `audio_player_play(const char *filename, bool loop)`
Play a WAV audio file from SD card.

**Parameters**:
- `filename`: Path to WAV file (e.g., "/sdcard/bruce.wav")
- `loop`: If true, loop the audio continuously

**Returns**: `ESP_OK` on success, error code otherwise.

**Note**: The player automatically reads the WAV header to determine sample rate and bit depth. Only mono (1 channel) WAV files are supported.

### `audio_player_stop()`
Stop the current audio playback.

**Returns**: `ESP_OK` on success.

### `audio_player_is_playing()`
Check if audio is currently playing.

**Returns**: `true` if playing, `false` otherwise.

### `audio_player_set_volume(uint8_t volume)`
Set the volume level (0-100). Note: MAX98357A doesn't support hardware volume control, so this is a placeholder for future software gain implementation.

**Parameters**:
- `volume`: Volume level (0-100)

**Returns**: `ESP_OK` on success.

## Configuration

Audio parameters can be adjusted in `Audio_Player.h`:

```c
#define I2S_SAMPLE_RATE     44100   // Sample rate in Hz
#define I2S_BITS_PER_SAMPLE 8       // Bits per sample
#define I2S_CHANNELS        1       // Mono audio
#define I2S_DMA_BUF_COUNT   8       // Number of DMA buffers
#define I2S_DMA_BUF_LEN     1024    // Length of each DMA buffer
```

## Troubleshooting

### No Audio Output
1. Check GPIO connections (BCLK, DIN, LRC)
2. Verify MAX98357A SD pin is pulled high (3.3V)
3. Check that the file is a valid WAV file (PCM format)
4. Verify I2S pins don't conflict with other peripherals
5. Check serial output for WAV header parsing errors

### Distorted Audio
1. Ensure audio file is in PCM format (not compressed WAV)
2. Check that the WAV file has valid header information
3. Verify power supply is stable (3.3V)
4. For 16-bit audio, ensure proper endianness (little-endian)

### Audio Cuts Out
1. Increase `I2S_DMA_BUF_COUNT` or `I2S_DMA_BUF_LEN` for larger buffers
2. Check SD card read speed if playing from SD card
3. Ensure sufficient free heap memory

## Example Integration

See `main/main.c` for a complete example of integrating the audio player with video playback.

## ESP-IDF Compatibility

This module uses the ESP-IDF v4.4 I2S API (`driver/i2s.h`). For ESP-IDF v5.0+, the API has changed to use `driver/i2s_std.h` and channel-based functions. If you're using ESP-IDF v5.0+, you may need to update the code to use the newer API.

## References

- [ESP-IDF I2S Driver Documentation (v4.4)](https://docs.espressif.com/projects/esp-idf/en/v4.4.6/esp32c6/api-reference/peripherals/i2s.html)
- [ESP-IDF I2S Driver Documentation (v5.0+)](https://docs.espressif.com/projects/esp-idf/en/latest/esp32c6/api-reference/peripherals/i2s.html)
- [MAX98357A Datasheet](https://datasheets.maximintegrated.com/en/ds/MAX98357A-MAX98357B.pdf)
- Original example: [ESP32-S3 I2S MAX98357](https://github.com/liux-pro/EPS32-S3-I2S-MAX98357)

