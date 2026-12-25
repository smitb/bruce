# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

ESP-IDF firmware (C, target **ESP32-C6**) for a Christmas ornament that plays one of several synced MJPEG video + WAV audio clips on a 172x320 ST7789T LCD and MAX98357A I2S amp when a Zigbee **ON** command arrives. The device is a Zigbee End Device exposing an HA On/Off Light ("Ode to Bruce", manufacturer Nakatomi, endpoint 10); it switches itself back OFF when playback finishes. Endpoint 11 is an On/Off "upload mode" switch, endpoint 12 an On/Off "LED during playback" switch (saved in NVS `bruce/led`), endpoint 13 an On/Off mute switch (`bruce/mute`), endpoint 14 an Analog Output volume 0-100 (`bruce/vol`), endpoint 15 an Analog Output clip number (write N plays clip N, 0 stops; reports the playing clip, 0 when idle; max = clip count), endpoint 16 an On/Off shuffle switch (random/sequential, `bruce/mode`), endpoint 17 an On/Off switch for the Christmas countdown on the idle screen (`bruce/idle`; the clock comes from the coordinator's Time cluster), endpoints 18/19 Analog Outputs with the countdown hours from 0-23 / until 0-24 (`bruce/idle_from`/`idle_until`, default 7-23; from > until wraps past midnight, equal = all day), endpoint 20 an On/Off switch that turns the picture 180° (`bruce/rot`, for an ornament hung upside down; `LCD_Set_Rotated()`, applied after the clip if one plays, also on the upload-mode screen), endpoint 21 an On/Off switch that shows the Christmas animation on 26 December too (`bruce/xmas2`, default off). A separate **upload mode** (Wi-Fi + web page, no Zigbee) manages the clips and installs firmware updates (OTA).

**Two variants from one source tree** (`main/Kconfig.projbuild`, choice `BRUCE_CONTROL`): Zigbee (default, described above) and **Wi-Fi only** (`CONFIG_BRUCE_CONTROL_WIFI`; `sdkconfig.wifi` on top of `sdkconfig.defaults`), without any Zigbee, controlled from a web page and JSON API in normal mode (`main/Wifi_Control/`). `main.c` talks to either through the `control_*()` functions in `main/Control/Control.h`; a new setting needs a control in both modules (the timer, `bruce/timer`, is Wi-Fi only). Same partitions and project name on purpose: an ornament can switch variants by OTA.

## Build / flash

No tests or linter exist; verification is a build plus running on hardware. ESP-IDF is not installed on the host: `tools/idf` runs `idf.py` inside the `espressif/idf:v5.3.2` Docker image (same as `.devcontainer`), passing through the serial port (`-p`, else `ESPPORT`, else the first `/dev/ttyACM*`/`/dev/ttyUSB*`). `shell` is only recognised as the first argument.

```bash
tools/idf build
tools/idf -p /dev/ttyACM0 flash monitor   # Ctrl+] exits monitor
tools/idf fullclean && tools/idf build    # after editing partitions.csv
rm sdkconfig && tools/idf fullclean && tools/idf build   # after editing sdkconfig.defaults
tools/idf -p /dev/ttyACM0 erase-flash     # resets Zigbee pairing AND the clips in flash
tools/idf-wifi build                      # Wi-Fi only variant, in build-wifi/ (rm -r build-wifi after editing sdkconfig.*)
tools/idf shell                           # bash in the container (esptool.py, parttool.py, ...)
```

CI: `.github/workflows/build.yml` builds both variants on every push/PR in the same image and uploads the binaries; pushing a tag `v*` creates a GitHub Release (pre-release when the tag contains `-`, e.g. `v0.1.0-alpha`). The app version comes from `git describe`.

Clips (host Python + ffmpeg, no container needed):

```bash
tools/encode_clip.py movie.mkv -s 75 -t 6 -o clips/name.clip   # 172x320 MJPEG + 16 kHz WAV + LED colour track, default 15 fps
tools/pack_media.py clips/*.clip -o build/media.bin             # media partition image, checks the budget
tools/upload_media --usb build/media.bin                        # writes only the media partition
```

`tools/clipfmt.py` documents the `.clip` and media-partition formats; `main/Media_Store/clip_format.h` must match it.

Upload mode from the laptop (device on the LAN as `bruce.local`): `tools/ornament info | list | upload FILES... | delete NAMES... | activate NAMES... | done | firmware build/bruce.bin`. Enter it with console `U` (`tools/idf shell -c "python tools/devlog.py -t 3 U@0.5"`), the BOOT button (hold 3 s, release; holding 10 s instead does a Zigbee factory reset that keeps the clips) or the Zigbee endpoint 11 switch; leave with `done` or console `N` (`firmware` also leaves it, restarting on the new app).

## Architecture

All sources live in the single `main` component; every module's `.c` must be listed in `SRCS` and its dir in `INCLUDE_DIRS` in `main/CMakeLists.txt`.

Runtime flow (`main/main.c`):
0. `app_main` inits NVS, starts the debug console, inits RGB, then checks the NVS flag `bruce/upload`: if set, it inits the LCD and `Media_Store` and runs `upload_mode_run()` (SD `Clip_Library`, Wi-Fi STA or fallback AP "Bruce-Upload", mDNS, `esp_http_server` with `Upload_Mode/index.html` embedded, OTA via `POST /api/firmware`), which never returns. Zigbee and the players are not started in upload mode.
1. Normal mode: `app_main` inits Zigbee (starts its own `zigbee_main` task) → LCD → MJPEG/Audio players → `Media_Store`.
2. `Media_Store` reads the index sector of the `media` partition, validates every `.clip` (header + CRCs; bad ones are skipped) and **memory-maps** them. The players only ever play from mapped flash; nothing reads files during playback. `pick_clip()` in `main.c` chooses random (no immediate repeat) or sequential, mode/position kept in NVS namespace `bruce`.
3. Zigbee ON/OFF (and the USB debug console) post events (`app_msg_t`: type + int arg) to one queue. `playback_task` is the only task that touches the players and the WS2812: on PLAY it starts both players (each spawns its own task) with one shared start time, drives the LED while either `*_is_playing()` (the clip's colour track, frame index from the same clock as the video; colour cycle for clips without one), handles STOP, then calls `zigbee_set_on_off(false)`. An ON on endpoint 11 posts `EVT_UPLOAD_MODE`: stop playback, report both switches OFF, `upload_mode_request_restart()`.

Key design constraints that span modules:
- **Two budgets are tight** because Zigbee *and* Wi-Fi/lwIP/HTTP/mDNS are linked into one app: app size ~1.30 MB of each 1.56 MB OTA slot (built with `-Os`), and free heap at play time ~289 KB with a 272 KB largest block, of which the MJPEG player needs ~220 KB (two 110 KB frame buffers). The Wi-Fi/lwIP IRAM optimisations are off in `sdkconfig.defaults` to keep that heap; check the `Playing ... free heap` log line after adding code or static buffers. Growing the app slots means moving the Zigbee partitions (re-pairing).
- **OTA + rollback**: two app slots (`ota_0` 0x10000, `ota_1` 0x1C0000, both 0x190000) and `otadata`; `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE` (bootloader, so it needs one USB flash to take effect). A new app is on trial until `firmware_confirm()` (`Upload_Mode.c`): called on Zigbee (re)join, by a 60 s timer in `main.c`, when the upload-mode HTTP server is up, and in `upload_mode_request_restart()`. A restart before that rolls back, so don't add restarts early in boot. Over USB, `idf.py flash` also writes a blank `otadata`, so it boots `ota_0`.
- **Upload mode state**: `bruce/upload` = boot into upload mode (cleared by Done, a firmware install, 10 idle minutes or console `N`); `bruce/after_up` = just left it, which suppresses the automatic "no clips → upload mode" once so it can't loop. Wi-Fi credentials are stored by the Wi-Fi driver itself (`esp_wifi_set_config`).
- **LCD and SD share SPI2** (MOSI/SCLK). LCD must init first (`ST7789.c` calls `spi_bus_initialize` including the SD MISO pin; `SD_SPI.c` reuses that bus). The SD card is the clip library, used in upload mode and by the console keys `L`/`E`/`A` when idle; never read it during playback.
- **Writing the store** (`media_store_begin/add/write/commit`): the index sector is erased first and written last, so a power loss leaves an empty store, never a half-written one. Unmaps the partition while writing; only call when nothing plays.
- **A/V sync**: `main.c` passes the same `start_us` (now + 150 ms) to both players. Audio preloads its DMA and enables I2S at `start_us`; video shows frame *i* at `start_us + i/fps` and skips late frames. Both clocks come from the same crystal, so there is no drift. fps comes from the clip header.
- **Zigbee threading**: callbacks from the stack run in the Zigbee task and must only post events. Any `esp_zb_*` call from another task must hold `esp_zb_lock_acquire/release` (see `zigbee_set_on_off`).
- **Testing without a coordinator**: the USB-Serial-JTAG console in `main.c` takes `p` (play), `s` (stop), `m` (random/sequential, also reported to Zigbee), `0`-`9`/`f` (volume, saved and reported), `r` (LED during playback), `q` (mute), `c` (idle countdown), `o` (rotate 180°), `x` (animation on 26 December too), `U`/`N` (upload mode on/off), `L`/`E`/`A` (SD library list/export/activate). `tools/idf shell -c "python tools/devlog.py --reset -t 20 p@6 s@9"` sends timed commands and captures the log; each clip logs one summary line per player (frames shown/dropped, decode time, audio start error).
- **Flash size**: the board has **8 MB** (esptool `flash_id`: 0x4017); `sdkconfig.defaults` sets 8 MB. `sdkconfig` is generated and gitignored: delete it after changing `sdkconfig.defaults`, otherwise the old values stay.
- **Partitions** (`partitions.csv`): `nvs` 16 KB + `otadata` + `phy_init` below 0x10000 (the standard IDF OTA layout; keeps CI's merged `-full.bin`, which covers 0x0 up to the end of `ota_0`, off the Zigbee partitions), `ota_0`, `zb_storage` + `zb_fct` (required by the Zigbee stack; keep their offsets or the device loses its pairing), `ota_1`, `media` (custom subtype 0x40 at 0x350000, 64KB-aligned for mmap, 4.69 MB to the end of flash). Writing only `media` (`tools/upload_media --usb`) leaves the app and pairing intact. The clip tools read the media size from `partitions.csv`.
- **Idle screen** (`Idle_Screen/`): drawn by the playback task with the `LCD_Text` canvas (110 KB), which is freed again right after drawing (`lcd_canvas_deinit()`), so it never competes with the MJPEG player's buffers; `idle_screen_off()` runs before every clip. On 25 December (and the 26th with the endpoint 21 switch) it animates (3 frames, `IDLE_SCREEN_FRAME_MS`): the playback task wakes every frame and redraws the whole canvas (alloc, draw, free) each time. Time comes from `zigbee_get_local_time()` (Time cluster read from the coordinator on (re)join and every 6 h).
- **Display**: panel is 240 wide with 172 visible, so drawing uses a 34px X offset; panel is mirrored in X in `LCD_Init`. The rotate switch flips that to mirrored in Y only (180°); the 34px margin is symmetric, so the offset stays. Only the playback task changes it, never while the MJPEG task draws.
- **Radio**: Bluetooth is not used and is disabled (`CONFIG_BT_ENABLED=n`) to save flash and RAM.

Open work and known limitations (Zigbee2MQTT controls/metrics etc.) are listed under "Known limitations / TODO" in README.md; keep that list current.

Every module under `main/` has a README.md (API, formats, how it works); keep it current when changing the module. Pinout table, enclosure (`ornament/*.stl`) and third-party notices are in the top-level README.md.
