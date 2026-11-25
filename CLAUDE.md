# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

ESP-IDF firmware (C, target **ESP32-C6**) that plays a synced MJPEG video + WAV audio clip on a 172x320 ST7789T LCD and MAX98357A I2S amp when a Zigbee **ON** command arrives. The device is a Zigbee End Device exposing an HA On/Off Light ("Ode to Bruce", manufacturer mWerks); it switches itself back OFF when playback finishes.

## Build / flash

No tests or linter exist; verification is a build plus running on hardware. ESP-IDF is not installed on the host: `tools/idf` runs `idf.py` inside the `espressif/idf:v5.3.2` Docker image (same as `.devcontainer`), passing through the serial port (auto-detected `/dev/ttyACM*`, or `-p`/`ESPPORT`).

```bash
tools/idf build
tools/idf -p /dev/ttyACM0 flash monitor   # Ctrl+] exits monitor
tools/idf fullclean && tools/idf build    # required after editing partitions.csv or sdkconfig.defaults
tools/idf -p /dev/ttyACM0 erase-flash     # resets Zigbee network state AND the media cache
tools/idf shell                           # bash in the container (esptool.py, parttool.py, ...)
```

Media prep (ffmpeg commands are in README.md): video must be 172x320 MJPEG, pre-rotated with `transpose=1`; audio must be **mono** WAV (8- or 16-bit; stereo is rejected).

## Architecture

All sources live in the single `main` component; every module's `.c` must be listed in `SRCS` and its dir in `INCLUDE_DIRS` in `main/CMakeLists.txt`.

Runtime flow (`main/main.c`):
1. `app_main` inits RGB → Zigbee (starts its own `zigbee_main` task) → LCD → SD card → MJPEG/Audio players → Media Cache.
2. Media Cache copies `/sdcard/bruce.mjpeg` and `/sdcard/bruce.wav` into the `media` flash partition once, then returns **memory-mapped pointers** into flash. The players only ever play from memory (`mjpeg_player_play(ptr, size)`, `audio_player_play(ptr, size)`); they never read files during playback.
3. Zigbee ON/OFF (and the USB debug console) post events to one queue. `playback_task` is the only task that touches the players and the WS2812: on PLAY it starts both players (each spawns its own task) with one shared start time, cycles the LED while either `*_is_playing()`, handles STOP, then calls `zigbee_set_on_off(false)`.

Key design constraints that span modules:
- **LCD and SD share SPI2** (MOSI/SCLK). LCD must init first (`ST7789.c` calls `spi_bus_initialize`; `SD_SPI.c` handles the bus already existing). Reading the SD card while drawing frames caused conflicts — that's the reason Media Cache exists. Don't reintroduce SD reads during playback.
- **A/V sync**: `main.c` passes the same `start_us` (now + 150 ms) to both players. Audio preloads its DMA and enables I2S at `start_us`; video shows frame *i* at `start_us + i/fps` and skips late frames. Both clocks come from the same crystal, so there is no drift. The clip's fps is `CLIP_FPS` in `main.c` until the media header stores it.
- **Zigbee threading**: callbacks from the stack run in the Zigbee task and must only post events. Any `esp_zb_*` call from another task must hold `esp_zb_lock_acquire/release` (see `zigbee_set_on_off`).
- **Testing without a coordinator**: the USB-Serial-JTAG console in `main.c` takes `p` (play), `s` (stop), `0`-`9`/`f` (volume). `tools/idf shell -c "python tools/devlog.py --reset -t 20 p@6 s@9"` sends timed commands and captures the log; each clip logs one summary line per player (frames shown/dropped, decode time, audio start error).
- **Media Cache format** (`Media_Cache.c`): a header (magic `"MEDI"`, `CACHE_VERSION`) in the first 4KB sector, video and audio each 4KB-aligned after it. CRCs are stored but never verified, and the cache is only reloaded when the header is invalid or a size is 0 — a changed SD file is not picked up without `erase-flash`. Bump `CACHE_VERSION` if the header layout changes.
- **Flash size**: the board has **8 MB** (esptool `flash_id`: 0x4017); `sdkconfig.defaults` sets 8 MB. `sdkconfig` is generated and gitignored: delete it after changing `sdkconfig.defaults`, otherwise the old values stay.
- **Partitions** (`partitions.csv`): `factory` app 0x190000, `zb_storage` + `zb_fct` (required by the Zigbee stack; keep their offsets or the device loses its pairing), `media` (custom subtype 0x40, 64KB-aligned for mmap, 6.25 MB to the end of flash). Writing only `media` (`tools/upload_media --usb`) leaves the app and pairing intact.
- **Display**: panel is 240 wide with 172 visible, so drawing uses a 34px X offset; panel is mirrored in `LCD_Init`.
- **Radio**: Bluetooth is disabled (`CONFIG_BT_ENABLED=n`) because Zigbee uses the shared 802.15.4/BLE radio.
- Zigbee-stack calls from other tasks go through `zigbee_set_on_off`, which schedules the change on the Zigbee task rather than touching the stack directly.

v2 work is planned in phases (Docker toolchain → A/V quality → multi-scene: clips uploaded over Wi-Fi to an SD-card library, active set copied to flash → Zigbee2MQTT controls/metrics → enclosure); see git history on the `v2` branch for progress.

Per-module READMEs: `main/{MJPEG_Player,Audio_Player,Media_Cache,Zigbee}/README.md`. Pinout table is in the top-level README.md.
