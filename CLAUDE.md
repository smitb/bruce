# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

ESP-IDF firmware (C, target **ESP32-C6**) for a Christmas ornament that plays one of several synced MJPEG video + WAV audio clips on a 172x320 ST7789T LCD and MAX98357A I2S amp when a Zigbee **ON** command arrives. The device is a Zigbee End Device exposing an HA On/Off Light ("Ode to Bruce", manufacturer mWerks); it switches itself back OFF when playback finishes. A separate **upload mode** (Wi-Fi + web page, no Zigbee) manages the clips.

## Build / flash

No tests or linter exist; verification is a build plus running on hardware. ESP-IDF is not installed on the host: `tools/idf` runs `idf.py` inside the `espressif/idf:v5.3.2` Docker image (same as `.devcontainer`), passing through the serial port (auto-detected `/dev/ttyACM*`, or `-p`/`ESPPORT`).

```bash
tools/idf build
tools/idf -p /dev/ttyACM0 flash monitor   # Ctrl+] exits monitor
tools/idf fullclean && tools/idf build    # required after editing partitions.csv or sdkconfig.defaults
tools/idf -p /dev/ttyACM0 erase-flash     # resets Zigbee pairing AND the clips in flash
tools/idf shell                           # bash in the container (esptool.py, parttool.py, ...)
```

Clips (host Python + ffmpeg, no container needed):

```bash
tools/encode_clip.py movie.mkv -s 75 -t 6 -o clips/name.clip   # 172x320 MJPEG + 16 kHz WAV, default 15 fps
tools/pack_media.py clips/*.clip -o build/media.bin             # media partition image, checks the budget
tools/upload_media --usb build/media.bin                        # writes only the media partition
```

`tools/clipfmt.py` documents the `.clip` and media-partition formats; `main/Media_Store/clip_format.h` must match it.

Upload mode from the laptop (device on the LAN as `bruce.local`): `tools/ornament list | upload FILES | delete NAME | activate NAMES... | done`. Enter it with console `U` (`tools/idf shell -c "python tools/devlog.py -t 3 U@0.5"`), leave with `done` or console `N`.

## Architecture

All sources live in the single `main` component; every module's `.c` must be listed in `SRCS` and its dir in `INCLUDE_DIRS` in `main/CMakeLists.txt`.

Runtime flow (`main/main.c`):
0. `app_main` inits NVS, starts the debug console, then checks the NVS flag `bruce/upload`: if set, it runs `upload_mode_run()` (LCD, `Media_Store`, SD `Clip_Library`, Wi-Fi STA or fallback AP "Bruce-Upload", mDNS, `esp_http_server` with `Upload_Mode/index.html` embedded) and never returns. Zigbee and the players are not started in upload mode.
1. Normal mode: `app_main` inits RGB → Zigbee (starts its own `zigbee_main` task) → LCD → MJPEG/Audio players → `Media_Store`.
2. `Media_Store` reads the index sector of the `media` partition, validates every `.clip` (header + CRCs; bad ones are skipped) and **memory-maps** them. The players only ever play from mapped flash; nothing reads files during playback. `pick_clip()` in `main.c` chooses random (no immediate repeat) or sequential, mode/position kept in NVS namespace `bruce`.
3. Zigbee ON/OFF (and the USB debug console) post events to one queue. `playback_task` is the only task that touches the players and the WS2812: on PLAY it starts both players (each spawns its own task) with one shared start time, cycles the LED while either `*_is_playing()`, handles STOP, then calls `zigbee_set_on_off(false)`.

Key design constraints that span modules:
- **Two budgets are tight** because Zigbee *and* Wi-Fi/lwIP/HTTP/mDNS are linked into one app: app size ~1.29 MB of the 1.56 MB `factory` partition (built with `-Os`), and free heap at play time ~289 KB with a 272 KB largest block, of which the MJPEG player needs ~220 KB (two 110 KB frame buffers). The Wi-Fi/lwIP IRAM optimisations are off in `sdkconfig.defaults` to keep that heap; check the `Playing ... free heap` log line after adding code or static buffers. Growing `factory` means moving the Zigbee partitions (re-pairing).
- **Upload mode state**: `bruce/upload` = boot into upload mode (cleared by Done, 10 idle minutes or console `N`); `bruce/after_up` = just left it, which suppresses the automatic "no clips → upload mode" once so it can't loop. Wi-Fi credentials are stored by the Wi-Fi driver itself (`esp_wifi_set_config`).
- **LCD and SD share SPI2** (MOSI/SCLK). LCD must init first (`ST7789.c` calls `spi_bus_initialize`; `SD_SPI.c` handles the bus already existing). The SD card is a clip library used only in upload mode; never read it during playback.
- **Writing the store** (`media_store_begin/add/write/commit`): the index sector is erased first and written last, so a power loss leaves an empty store, never a half-written one. Unmaps the partition while writing; only call when nothing plays.
- **A/V sync**: `main.c` passes the same `start_us` (now + 150 ms) to both players. Audio preloads its DMA and enables I2S at `start_us`; video shows frame *i* at `start_us + i/fps` and skips late frames. Both clocks come from the same crystal, so there is no drift. fps comes from the clip header.
- **Zigbee threading**: callbacks from the stack run in the Zigbee task and must only post events. Any `esp_zb_*` call from another task must hold `esp_zb_lock_acquire/release` (see `zigbee_set_on_off`).
- **Testing without a coordinator**: the USB-Serial-JTAG console in `main.c` takes `p` (play), `s` (stop), `m` (random/sequential), `0`-`9`/`f` (volume). `tools/idf shell -c "python tools/devlog.py --reset -t 20 p@6 s@9"` sends timed commands and captures the log; each clip logs one summary line per player (frames shown/dropped, decode time, audio start error).
- **Flash size**: the board has **8 MB** (esptool `flash_id`: 0x4017); `sdkconfig.defaults` sets 8 MB. `sdkconfig` is generated and gitignored: delete it after changing `sdkconfig.defaults`, otherwise the old values stay.
- **Partitions** (`partitions.csv`): `factory` app 0x190000, `zb_storage` + `zb_fct` (required by the Zigbee stack; keep their offsets or the device loses its pairing), `media` (custom subtype 0x40, 64KB-aligned for mmap, 6.25 MB to the end of flash). Writing only `media` (`tools/upload_media --usb`) leaves the app and pairing intact.
- **Display**: panel is 240 wide with 172 visible, so drawing uses a 34px X offset; panel is mirrored in `LCD_Init`.
- **Radio**: Bluetooth is disabled (`CONFIG_BT_ENABLED=n`) because Zigbee uses the shared 802.15.4/BLE radio.

v2 work is planned in phases (Docker toolchain → A/V quality → multi-scene: clips uploaded over Wi-Fi to an SD-card library, active set copied to flash → Zigbee2MQTT controls/metrics → enclosure); see git history on the `v2` branch for progress.

Per-module READMEs: `main/{MJPEG_Player,Audio_Player,Zigbee}/README.md`. Pinout table is in the top-level README.md.
