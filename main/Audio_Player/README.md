# Audio Player Module

Plays WAV audio on ESP32-C6 using the MAX98357A I2S amp from memory buffers.

## Features

- **I2S Audio Output**: Uses ESP-IDF I2S driver
- **WAV File Support**: Plays PCM WAV files from memory
- **Auto Format Detection**: Reads sample rate and bit depth from WAV header
- **Dynamic I2S Config**: Configures I2S based on WAV file parameters
- **Non-blocking**: Playback runs in a separate FreeRTOS task
- **Single-play Design**: Plays once and exits (looping handled externally)

## Architecture

The audio player is a **single-play module**—it plays audio once and exits. Looping and video coordination are handled by `main.c`, which:
- Starts both video and audio players together
- Waits for both to finish
- Adds random delays between loops
- Controls RGB LED effects during waits

## Hardware

### MAX98357A I2S Amplifier
- **VIN**: 3.3V
- **GND**: GND
- **BCLK**: GPIO19 (Bit Clock)
- **DIN**: GPIO20 (Data In)
- **LRC**: GPIO18 (Left-Right Clock / Word Select)
- **SD**: 3.3V or floating (Shutdown pin, active high)

### Pin Config

Pins are set in `Audio_Player.h`:

```c
#define I2S_BCLK_PIN    19   // Bit Clock (BCLK)
#define I2S_DIN_PIN     20   // Data In (DIN)
#define I2S_LRC_PIN     18   // Left-Right Clock (LRC/WS)
```

Make sure these don't conflict with other peripherals (LCD, SD card, etc.)

## Audio Format

The player supports **WAV files**:
- **Format**: PCM (uncompressed)
- **Sample Rate**: Any (auto-detected from WAV header)
- **Bit Depth**: 8-bit or 16-bit (auto-detected)
- **Channels**: Mono only (1 channel)

The player reads the WAV header to get audio parameters and configures I2S automatically. Stereo files are rejected.

## Converting Audio Files

Convert any audio to compatible WAV:

```bash
# Convert to mono WAV (any sample rate works)
ffmpeg -i input.mp3 -ar 44100 -ac 1 output.wav
```

Parameters:
- `-ar 44100`: Sample rate (optional, any rate works)
- `-ac 1`: Mono (1 channel) - **required**

## Usage

### Initialize and Play

```c
#include "Audio_Player.h"

// Initialize the audio player
esp_err_t ret = audio_player_init();
if (ret != ESP_OK) {
    ESP_LOGE("MAIN", "Failed to initialize audio player");
}

// Play from memory buffer (plays once, returns when started)
audio_player_play(audio_data, audio_size);

// Wait for playback to finish
while (audio_player_is_playing()) {
    vTaskDelay(pdMS_TO_TICKS(100));
}

// Stop playback manually (optional)
audio_player_stop();
```

### With Media Cache (Recommended)

```c
#include "Audio_Player.h"
#include "Media_Cache.h"

// Initialize cache and player
media_cache_init();
audio_player_init();

// Load from SD card to flash (only if not already cached)
media_cache_config_t config = {
    .video_sd_path = "/sdcard/bruce.mjpeg",
    .audio_sd_path = "/sdcard/bruce.wav",
    .force_reload = false
};
media_cache_load_from_sd(&config);

// Get pointer to cached audio
const uint8_t *audio_data;
size_t audio_size;
media_cache_get_audio_ptr(&audio_data, &audio_size);

// Play audio
audio_player_play(audio_data, audio_size);
```

### With Embedded Binary

```c
// Symbols from CMakeLists.txt target_add_binary_data
extern const char bruce_wav_start[] asm("_binary_bruce_wav_start");
extern const char bruce_wav_end[] asm("_binary_bruce_wav_end");

size_t audio_size = bruce_wav_end - bruce_wav_start;
audio_player_play((const uint8_t *)bruce_wav_start, audio_size);
```

## API Reference

| Function | Description |
|----------|-------------|
| `audio_player_init()` | Initialize I2S driver and audio player |
| `audio_player_play(data, size)` | Play WAV from memory buffer (single play) |
| `audio_player_stop()` | Stop current playback |
| `audio_player_is_playing()` | Check if audio is playing |
| `audio_player_set_volume(volume)` | Set volume 0-100 (placeholder, see note) |

**Note**: `audio_player_set_volume()` is a placeholder—MAX98357A doesn't support hardware volume control.

## Config

Audio parameters in `Audio_Player.h`:

```c
#define I2S_SAMPLE_RATE     44100   // Default (overridden by WAV header)
#define I2S_BITS_PER_SAMPLE 8       // Default (overridden by WAV header)
#define I2S_CHANNELS        1       // Mono audio
#define I2S_DMA_BUF_COUNT   4       // Number of DMA buffers
#define I2S_DMA_BUF_LEN     2048    // Length of each DMA buffer
```

## Troubleshooting

### No Audio Output
1. Check GPIO connections (BCLK, DIN, LRC)
2. Verify MAX98357A SD pin is pulled high (3.3V)
3. Make sure the file is a valid WAV (PCM format)
4. Check that I2S pins don't conflict with other peripherals
5. Check serial output for WAV header parsing errors

### Distorted Audio
1. Make sure audio file is PCM format (not compressed WAV)
2. Check that WAV file has valid header info
3. Verify power supply is stable (3.3V)
4. For 16-bit audio, check endianness (little-endian)

### Audio Cuts Out
1. Increase `I2S_DMA_BUF_COUNT` or `I2S_DMA_BUF_LEN` for larger buffers
2. Check you have enough free heap memory

## ESP-IDF Compatibility

Uses the ESP-IDF I2S API. Tested with ESP-IDF v5.x.

## References

- [ESP-IDF I2S Driver Docs](https://docs.espressif.com/projects/esp-idf/en/latest/esp32c6/api-reference/peripherals/i2s.html)
- [MAX98357A Datasheet](https://datasheets.maximintegrated.com/en/ds/MAX98357A-MAX98357B.pdf)
