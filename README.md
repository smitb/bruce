# Ode to Bruce — Zigbee Christmas ornament

[![Build](https://github.com/smitb/bruce/actions/workflows/build.yml/badge.svg)](https://github.com/smitb/bruce/actions/workflows/build.yml)

An ESP32-C6 in a Christmas ornament that plays famous Bruce Willis scenes (MJPEG video on a 172x320 ST7789T LCD, audio through a MAX98357A amp) when it's switched ON over Zigbee. Clips are managed from a web page over Wi-Fi; the SD card inside the ornament never has to come out.

<img src="docs/images/finished-ornament.jpg" alt="The finished ornament hanging in a Christmas tree, its screen showing the idle countdown: 17 days until Christmas" height="500">

**No Zigbee network?** There is a [Wi-Fi only version](#wi-fi-only-version), controlled from a web page.

## Features

- **Several scenes**: random (no immediate repeat) or in order, each at its own frame rate
- **Synced A/V**: video and audio start on one shared timestamp; late video frames are skipped, so they never drift apart
- **Zigbee**: appears as an On/Off light "Ode to Bruce" (Nakatomi); ON plays a scene, OFF stops it, and it switches itself OFF when the scene ends. Three more switches: upload mode, LED during playback, and mute
- **Upload mode**: a web page at `http://bruce.local` to add clips to the SD-card library and choose which ones the ornament plays
- **Firmware updates over Wi-Fi** (OTA) from the same page, with automatic rollback if the new firmware doesn't start
- **Playback from flash**: the active set is copied into a 4.69 MB flash partition and checked (CRC) at boot; a power cut while writing leaves "no clips", never a broken clip
- **RGB LED** follows the colours of the video while playing ("ambilight", or a colour cycle for clips without a colour track; can be switched off over Zigbee); amp off when idle
- **Christmas countdown** on the screen while idle ("19 days until Christmas", a tree in the snow; a small animation on Christmas Day, and with a switch also on 26 December, second Christmas day), dimmed, 07:00-23:00 by default, with the time from the Zigbee coordinator; switch and hours settable over Zigbee
- **Upside down**: a Zigbee switch turns the picture 180° for an ornament that hangs the other way round

## Hardware

- Board: [Waveshare ESP32-C6-LCD-1.47](https://www.amazon.nl/dp/B0FC6JTRYT): ESP32-C6, **8 MB flash**, ST7789T 172x320 LCD, microSD slot, WS2812 LED
- Amplifier: [MAX98357A I2S 3 W class-D mono breakout](https://www.amazon.nl/dp/B0F21T7Q3P) (with screw terminal and header pins)
- Speaker: [QUARKZMAN 3 W 8 Ω mini speaker](https://www.amazon.nl/dp/B0DB1TR9XB), 44 x 31 x 15 mm, JST-PH2.0 lead (sold in packs of 4)
- microSD card (FAT32) — stays in the ornament as the clip library
- Enclosure: 3D printed, see [Enclosure](#enclosure)

<img src="docs/images/esp32-c6-lcd-1.47.jpg" alt="Waveshare ESP32-C6-LCD-1.47 board" height="200"> <img src="docs/images/amplifier.jpg" alt="MAX98357A I2S amplifier breakout" height="200"> <img src="docs/images/speaker.jpg" alt="QUARKZMAN 3 W 8 Ω mini speaker with JST-PH2.0 lead" height="200">

| Component | GPIO | Function |
|-----------|-----|----------|
| LCD | 7 / 6 / 14 / 15 / 21 / 22 | SCLK / MOSI / CS / DC / RST / backlight |
| SD card | 5 / 4 (+ LCD SCLK, MOSI) | MISO / CS |
| MAX98357A | 19 / 20 / 18 | BCLK / DIN / LRC |
| WS2812 | 8 | data |
| BOOT button | 9 | hold 3 s (LED blue) and release: upload mode; hold 10 s (LED red) and release: Zigbee reset. Wi-Fi only version: a short press plays or stops, 10 s forgets the Wi-Fi network |

LCD and SD card share SPI2. The SD card is only used in upload mode (and by the debug console keys `L`/`E`/`A`); playback reads flash only.

### Wiring

Also needed:

- 3x female-female Dupont wires, 10 cm (I2S signals)
- 4x female-male Dupont wires, 10 cm (power and ground into the Wagos)
- 4x small insulated wire end ferrules: 2 for the speaker, 2 for the power lead
- 2x Wago 3-way lever terminal blocks: Wago 1 = GND, Wago 2 = 5 V
- Some tape to insulate the amplifier board from the rest
- Soldering iron to solder the header pins and screw terminal onto the amplifier

| From | To |
|------|----|
| AMP LRC | ESP32 GPIO 18 |
| AMP BCLK | ESP32 GPIO 19 |
| AMP DIN | ESP32 GPIO 20 |
| AMP GND | Wago 1 (GND) |
| AMP Vin | Wago 2 (5 V) |
| ESP32 GND | Wago 1 (GND) |
| ESP32 5V | Wago 2 (5 V) |
| Power lead black | Wago 1 (GND) |
| Power lead red | Wago 2 (5 V) |
| AMP + | speaker red |
| AMP − | speaker black |

The power lead feeds the board and the amp in parallel through the Wagos, so the amp's current doesn't go through the board.

<img src="docs/images/wiring.jpg" alt="Wired up: ESP32-C6 board, MAX98357A amp with the speaker in its screw terminal, and the power lead joined to the board and amp in two Wago blocks" height="400">

### Enclosure

Printable STLs are in [`ornament/`](ornament/) (source: the [Onshape model](https://cad.onshape.com/documents/d975b05fcb914f2ddbb4c85d/w/9805346ad56bb09853e6f7c1/e/cb73d2023f97a90c55c3d3b9)):

| Part | Size (mm) | |
|------|-----------|---|
| `display-side.stl` | 70 x 80 x 34 | front shell with the LCD |
| `speaker-side.stl` | 70 x 80 x 35 | back shell with the speaker |
| `cap.stl` | 21 x 7 x 21 | |
| `clip.stl` | 15 x 10 x 10 | hanger loop; print separately and glue it to one of the shells |

## Making clips

A clip is one `.clip` file: 172x320 MJPEG video (rotated for the panel), 16 kHz mono audio, an LED colour per frame, frame rate and checksums. Make them on the laptop (Python 3 + ffmpeg):

```bash
# 6 seconds starting at 1:15 of a movie, 15 fps, quality 12 (2 = best ... 31 = smallest)
tools/encode_clip.py movie.mkv -s 01:15 -t 6 -o clips/yippee.clip
#   clips/yippee.clip: 90 frames @ 15 fps, 6.00 s, 520 KB (3.6 KB/frame, audio 16000 Hz, LED colour track) = 8.1 % of the flash budget
```

**Ambilight**: `encode_clip.py` stores the average colour of every frame (saturation raised by `--color-boost`, default 1.6), and while the clip plays the RGB LED shows the colour of the frame on screen. `--no-color` leaves the track out; such clips (and clips made before this feature) get the rainbow colour cycle. Older firmware plays clips with a colour track as well, it just ignores it.

`--fps` and `-q` trade smoothness and picture quality against flash space; up to ~24 fps plays without dropped frames. The flash holds about 6 MB of clips.

No clips are included in this repository: make your own from films you own.

## Changing the clips (upload mode)

1. **Enter upload mode**: hold the BOOT button until the LED turns blue (3 s) and release it (or press `U` on the debug console). The screen shows **UPLOAD MODE** and where to connect. It also enters upload mode by itself when it has no clips.
2. **Open the page**: `http://bruce.local` on your network. The first time, the ornament has no Wi-Fi settings and starts its own network **Bruce-Upload** (password on its screen): connect to it, open `http://192.168.4.1`, and save your home Wi-Fi under *Wi-Fi settings*.
3. **Add clips to the library** (stored on the SD card), **tick the ones to play**, press **Write to ornament**, then **Done**. The ornament restarts, rejoins Zigbee (no re-pairing) and plays the new set.

From a terminal, the same API: `tools/ornament info | list | upload FILES... | delete NAMES... | activate NAMES... | done` (Wi-Fi settings are only on the web page). The [Wi-Fi only version](#wi-fi-only-version) adds `state | clips | play [N] | stop | set NAME=VALUE... | upload-mode` for normal mode.

Without Wi-Fi, over USB: `tools/pack_media.py clips/*.clip` then `tools/upload_media --usb` (writes only the clips; app and Zigbee pairing stay).

## Build and flash

The build runs in Espressif's Docker image (ESP-IDF 5.3.2); the only host requirement is Docker.

```bash
# One-time (Linux): serial port access, and keep ModemManager off the port
sudo cp tools/udev/99-esp32.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules && sudo udevadm trigger

tools/idf build
tools/idf -p /dev/ttyACM0 flash monitor     # Ctrl+] leaves the monitor
```

The USB-C port is the C6's USB-Serial-JTAG (`/dev/ttyACM0`). If flashing can't connect: hold BOOT, tap RESET, release BOOT, retry. After changing `sdkconfig.defaults`, delete `sdkconfig` (it is generated).

**Debug console** over the same USB port (no Zigbee needed): `tools/idf shell -c "python tools/devlog.py -t 20 p@2"` sends `p` (play) after 2 s and shows the log. Keys: `p` play, `s` stop, `m` random/sequential, `0`-`9`/`f` volume, `r` LED during playback on/off, `q` mute on/off, `c` countdown on/off, `o` picture upside down on/off, `x` Christmas animation on 26 December too on/off, `U`/`N` enter/leave upload mode, `L`/`E`/`A` SD library list/export/activate.

### Releases

`.github/workflows/build.yml` builds both versions (Zigbee and Wi-Fi only) on every push and pull request (same Docker image) and keeps the binaries as a workflow artifact. Pushing a tag `v*` also publishes a [GitHub Release](https://github.com/smitb/bruce/releases); tags with a `-` (`v0.1.0-alpha`, `-beta`, `-rc1`) become pre-releases. The app version (`git describe`) is the tag. The files named `bruce-wifi*` are the [Wi-Fi only version](#wi-fi-only-version).

```bash
git tag v0.1.0-alpha && git push origin v0.1.0-alpha
```

**Updating over Wi-Fi (OTA)**: put the ornament in upload mode (Zigbee2MQTT `state_upload` ON, hold BOOT for 3 s and release, or console `U`), then install `bruce.bin` from a release or `build/` on the web page (*Firmware update*) or with `tools/ornament firmware build/bruce.bin`. The image goes into the other app slot (`ota_0`/`ota_1`); the ornament restarts into normal mode on it. The new firmware is on trial until it rejoins Zigbee (or Wi-Fi, in the Wi-Fi only version) or has run for a minute: if it crashes or restarts before that, the bootloader goes back to the previous one. NVS, pairing and clips stay.

Flashing a release over USB without building (`pip install esptool`):

```bash
# Fresh board: bootloader + partition table + app in one image. Also wipes NVS
# (Wi-Fi credentials, play mode); the Zigbee pairing stays.
esptool.py --chip esp32c6 -p /dev/ttyACM0 write_flash 0x0 bruce-v0.1.0-alpha-full.bin
# Update: app only (into the first slot, which then boots); keeps NVS, pairing and clips
esptool.py --chip esp32c6 -p /dev/ttyACM0 write_flash 0xd000 ota_data_initial.bin 0x10000 bruce.bin
```

**Coming from a firmware without OTA** (one `factory` app, 6.25 MB media): flash once over USB with the full image above or `tools/idf -p /dev/ttyACM0 flash`. The bootloader (rollback) and partition table must change, which only USB can do. The Zigbee pairing stays. NVS shrank to 16 KB, so Wi-Fi credentials and the play mode may be lost. The media partition moved, so the ornament finds no clips and starts upload mode: write a set again (or `tools/upload_media --usb` with a new `pack_media.py` image).

## Wi-Fi only version

The same firmware without Zigbee, for a home without a coordinator. Wi-Fi stays on, and `http://bruce.local` is a control page: play, stop, pick a scene, volume, mute and all the other settings that Zigbee offers. A short press on the BOOT button also plays and stops. An optional timer plays a random scene every 15 to 60 minutes, within the hours you set. Scripts and home automation can use the HTTP API, e.g. `curl -X POST http://bruce.local/api/play`; see [`main/Wifi_Control/`](main/Wifi_Control/README.md).

```bash
tools/idf-wifi build                              # into build-wifi/, next to the Zigbee build
tools/idf-wifi -p /dev/ttyACM0 flash monitor
```

**Switching an ornament that has the Zigbee version**: install `build-wifi/bruce.bin` (or `bruce-wifi.bin` from a release) like any other update, on the web page in upload mode. The partitions are the same, so clips, settings, Wi-Fi network and even the Zigbee pairing stay, and you can switch back the same way.

**First start**: without a saved network it opens its own network **Bruce**; the password is on the screen. Join it, open `http://192.168.4.1` and save your home Wi-Fi under *Wi-Fi settings*. It also works without a home network: it then stays on its own one, and takes the time for the countdown from the phone that opens the page. The time zone is Amsterdam by default (`tools/idf-wifi menuconfig`, *Ode to Bruce*).

Everything below about pairing applies to the Zigbee version only.

## Zigbee pairing

1. Put the coordinator in pairing mode (Zigbee2MQTT: *Permit join*).
2. The ornament joins by itself; the LED blinks green 3 times.
3. It appears as **Ode to Bruce** (manufacturer Nakatomi). Endpoint 10 is the scene: **ON** plays one, **OFF** stops it. Endpoint 11 is the upload mode switch: **ON** restarts the ornament into upload mode (Wi-Fi, web page) for clips or a firmware update; it reports it OFF first, and Zigbee is off until you leave upload mode. Endpoint 12 is the LED switch: **OFF** keeps the RGB LED dark during playback (status blinks still show); it is saved across reboots. Endpoint 13 is the mute switch: **ON** mutes the audio (also saved). Endpoint 14 is the volume (0-100 %, saved), endpoint 15 the clip number (write N to play clip N, numbered as on the upload page, "on ornament · #N"; 0 stops; it shows the clip that is playing, 0 when idle), endpoint 16 the shuffle switch (**ON** random, **OFF** in order, saved). Endpoint 17 is the countdown switch: **ON** shows the Christmas countdown on the screen while idle (saved). Endpoints 18 and 19 set its hours in local time: from (0-23, default 7) and until (0-24, default 23), saved; from later than until runs past midnight, equal shows it all day. Endpoint 20 is the rotate switch: **ON** turns the picture upside down (180°), for an ornament hung the other way round (saved; during a clip it turns after the clip). Endpoint 21 is the second Christmas day switch: **ON** shows the Christmas animation on 26 December too (saved, default off). The ornament takes its clock from the coordinator (Zigbee Time cluster); Zigbee2MQTT answers those requests by itself.

Zigbee2MQTT names the switches after the endpoint numbers and doesn't know what to do with the volume and clip numbers. The external converter [`tools/z2m/ode_to_bruce.mjs`](tools/z2m/ode_to_bruce.mjs) names them `state_play`, `state_upload`, `state_led`, `state_mute`, `volume`, `clip`, `state_shuffle`, `state_countdown`, `countdown_from`, `countdown_until`, `state_rotate` and `state_second_day`: copy it to Z2M's `external_converters/` folder, restart Z2M and re-interview the ornament. After updating from a firmware without endpoints 11-21, re-interview it as well.

Bluetooth is not used and is disabled to save flash and RAM. In the Zigbee version Wi-Fi only runs in upload mode, when Zigbee is off.

## Layout

```
main/
  main.c              events, clip selection, debug console, BOOT button
  MJPEG_Player/       video: decode from flash, double-buffered, timed     (README)
  Audio_Player/       audio: I2S with timed start, volume                  (README)
  Media_Store/        active clips in the 'media' flash partition (+ clip_format.h)  (README)
  Clip_Library/       .clip files on the SD card, copy into Media_Store     (README)
  Upload_Mode/        Wi-Fi, web page (index.html), JSON API, status screen (README)
  Control/            what main.c needs from Zigbee or Wi-Fi, chosen at build time
  Wifi_Control/       Wi-Fi only version: network, control page, JSON API   (README)
  Http_Util/          helpers shared by the two web servers
  Zigbee/             On/Off light + switch and number endpoints, time      (README)
  Idle_Screen/        Christmas countdown while idle                        (README)
  LCD_Driver/         ST7789T panel, backlight, text canvas + font          (README)
  SD_Card/            microSD on the shared SPI bus                         (README)
  RGB/                WS2812 status LED                                     (README)
tools/                idf (Docker wrapper), idf-wifi (same, Wi-Fi only version), encode_clip.py, pack_media.py, upload_media,
                      ornament (API client), devlog.py, clipfmt.py (formats),
                      gen_font.py (regenerates the LCD font; needs Pillow),
                      z2m/ode_to_bruce.mjs (Zigbee2MQTT external converter)
partitions.csv        app slot 1.56 MB | Zigbee | app slot 1.56 MB | media 4.69 MB (8 MB flash)
```

## Troubleshooting

- **Plays nothing, red LED blinks on ON**: no clips in flash; enter upload mode and write a set.
- **"No SD card" in upload mode**: card missing or not FAT32. The firmware never formats a card.
- **Can't find bruce.local**: use the IP shown on the screen; some networks block mDNS.
- **Zigbee won't pair**: permit join on the coordinator; `tools/idf -p /dev/ttyACM0 erase-flash` resets pairing (and the clips in flash).
- **No sound**: check MAX98357A wiring (BCLK 19, DIN 20, LRC 18) and that its SD pin is high or floating.

## Known limitations / TODO

- **Zigbee2MQTT**: no metrics (play count, heap, ...) are reported. The Z2M converter (`tools/z2m/ode_to_bruce.mjs`) has not been tested against a live Zigbee2MQTT yet; the volume and clip numbers use hand-written converters for the Analog Output cluster.
- **Wi-Fi only version**: not yet tested on hardware (built, and its network logic, API and page tested in a simulation). Its control page has no password: anyone on the network can use it, including switching to upload mode.
- **OTA has no authentication**: in upload mode anyone on the same network can install firmware (and clips). Upload mode only starts on request (BOOT button, console, Zigbee switch, or no clips), but anyone who controls the ornament in Zigbee2MQTT can make that request. Images are checked (chip, SHA-256, project name), not signed.
- **App size is capped** at 1.56 MB per OTA slot (17 % free at the switch to OTA). Larger slots would mean moving the Zigbee partitions (re-pairing).
- **Clip names**: the device library accepts up to 40 characters of letters, digits, space and `-_.`. `pack_media.py` accepts any name under 48 bytes and doesn't check for duplicates, so a clip written over USB can have a name that console `E` (export to SD) rejects.
- **Duration** shown by the laptop tools is the longer of video and audio; the device shows the video length.
- **Debug console in upload mode**: only `U`/`N` and logs are meaningful there; `p`/`s`/`L`/`E`/`A` aren't handled, and `p` may crash because Zigbee isn't running.
- **Countdown clock** (Zigbee version): only from the Zigbee coordinator (no RTC, no NTP; the Wi-Fi only version does use NTP). Not yet tested against a live Zigbee2MQTT; if the coordinator doesn't answer Time reads, the screen stays dark.
- **Long Wi-Fi names** are clipped on the upload-mode screen.
- **`tools/devlog.py`** defaults to `/dev/ttyACM0` and ignores `ESPPORT`; pass `-p` for another port.

## License

MIT, see [LICENSE](LICENSE). Clips are not included.

Third-party code and data in this repository:

- `main/LCD_Driver/Vernon_ST7789T/`: derived from Espressif's esp_lcd ST7789 driver, Apache-2.0 (see the SPDX headers), modified for the ST7789T panel.
- `main/LCD_Driver/ST7789.c/.h`, `main/RGB/`: based on the Waveshare ESP32-C6-LCD-1.47 demo code.
- `main/Zigbee/`: based on Espressif's [ESP-Zigbee-SDK HA_on_off_light example](https://github.com/espressif/esp-zigbee-sdk/tree/main/examples/esp_zigbee_HA_sample/HA_on_off_light).
- `main/LCD_Driver/font8x16.h`: bitmap generated from DejaVu Sans Mono. DejaVu fonts are based on Bitstream Vera; Bitstream Vera is a trademark of Bitstream, Inc. See the [DejaVu license](https://dejavu-fonts.github.io/License.html).
