# Ode to Bruce — Zigbee Christmas ornament

An ESP32-C6 in a Christmas ornament that plays famous Bruce Willis scenes (MJPEG video on a 172x320 ST7789T LCD, audio through a MAX98357A amp) when it's switched ON over Zigbee. Clips are managed from a web page over Wi-Fi; the SD card inside the ornament never has to come out.

## Features

- **Several scenes**: random (no immediate repeat) or in order, each at its own frame rate
- **Synced A/V**: video and audio start on one shared timestamp; late video frames are skipped, so they never drift apart
- **Zigbee**: appears as an On/Off light "Ode to Bruce" (mWerks); ON plays a scene, OFF stops it, and it switches itself OFF when the scene ends
- **Upload mode**: a web page at `http://bruce.local` to add clips to the SD-card library and choose which ones the ornament plays
- **Playback from flash**: the active set is copied into a 6.25 MB flash partition and checked (CRC) at boot; a power cut while writing leaves "no clips", never a broken clip
- **RGB LED** colour cycle while playing; screen, backlight and amp are off when idle

## Hardware

- Waveshare ESP32-C6-LCD-1.47 style board: ESP32-C6, **8 MB flash**, ST7789T 172x320 LCD, microSD slot, WS2812 LED
- MAX98357A I2S amplifier + speaker
- microSD card (FAT32) — stays in the ornament as the clip library

| Component | GPIO | Function |
|-----------|-----|----------|
| LCD | 7 / 6 / 14 / 15 / 21 / 22 | SCLK / MOSI / CS / DC / RST / backlight |
| SD card | 5 / 4 (+ LCD SCLK, MOSI) | MISO / CS |
| MAX98357A | 19 / 20 / 18 | BCLK / DIN / LRC |
| WS2812 | 8 | data |
| BOOT button | 9 | hold 3 s: upload mode |

LCD and SD card share SPI2. The SD card is only used in upload mode; playback reads flash only.

## Making clips

A clip is one `.clip` file: 172x320 MJPEG video (rotated for the panel), 16 kHz mono audio, frame rate and checksums. Make them on the laptop (Python 3 + ffmpeg):

```bash
# 6 seconds starting at 1:15 of a movie, 15 fps, quality 12 (2 = best ... 31 = smallest)
tools/encode_clip.py movie.mkv -s 01:15 -t 6 -o clips/yippee.clip
#   clips/yippee.clip: 90 frames @ 15 fps, 6.00 s, 520 KB (...) = 8.2 % of the flash budget
```

`--fps` and `-q` trade smoothness and picture quality against flash space; up to ~24 fps plays without dropped frames. The flash holds about 6 MB of clips.

## Changing the clips (upload mode)

1. **Enter upload mode**: hold the BOOT button for 3 s (or switch on "upload mode" from Zigbee2MQTT, phase 3). The screen shows **UPLOAD MODE** and where to connect. It also enters upload mode by itself when it has no clips.
2. **Open the page**: `http://bruce.local` on your network. The first time, the ornament has no Wi-Fi settings and starts its own network **Bruce-Upload** (password on its screen): connect to it, open `http://192.168.4.1`, and save your home Wi-Fi under *Wi-Fi settings*.
3. **Add clips to the library** (stored on the SD card), **tick the ones to play**, press **Write to ornament**, then **Done**. The ornament restarts, rejoins Zigbee (no re-pairing) and plays the new set.

From a terminal, the same API: `tools/ornament list | upload FILES | delete NAME | activate NAMES... | done`.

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

**Debug console** over the same USB port (no Zigbee needed): `tools/idf shell -c "python tools/devlog.py -t 20 p@2"` sends `p` (play) after 2 s and shows the log. Keys: `p` play, `s` stop, `m` random/sequential, `0`-`9`/`f` volume, `U`/`N` enter/leave upload mode, `L`/`E`/`A` SD library list/export/activate.

## Zigbee pairing

1. Put the coordinator in pairing mode (Zigbee2MQTT: *Permit join*).
2. The ornament joins by itself; the LED blinks green 3 times.
3. It appears as **Ode to Bruce** (manufacturer mWerks). **ON** plays a scene, **OFF** stops it.

Bluetooth is disabled: Zigbee needs the C6's shared 2.4 GHz radio. Wi-Fi only runs in upload mode, when Zigbee is off.

## Layout

```
main/
  main.c              events, clip selection, debug console, BOOT button
  MJPEG_Player/       video: decode from flash, double-buffered, timed     (README)
  Audio_Player/       audio: I2S with timed start, volume                  (README)
  Media_Store/        active clips in the 'media' flash partition (+ clip_format.h)
  Clip_Library/       .clip files on the SD card, copy into Media_Store
  Upload_Mode/        Wi-Fi, web page (index.html), JSON API, status screen
  Zigbee/             On/Off light endpoint                                 (README)
  LCD_Driver/ SD_Card/ RGB/
tools/                idf (Docker wrapper), encode_clip.py, pack_media.py, upload_media,
                      ornament (API client), devlog.py, clipfmt.py (formats), gen_font.py
partitions.csv        app 1.56 MB | Zigbee | media 6.25 MB (8 MB flash)
```

## Troubleshooting

- **Plays nothing, red LED blinks on ON**: no clips in flash; enter upload mode and write a set.
- **"No SD card" in upload mode**: card missing or not FAT32. The firmware never formats a card.
- **Can't find bruce.local**: use the IP shown on the screen; some networks block mDNS.
- **Zigbee won't pair**: permit join on the coordinator; `tools/idf -p /dev/ttyACM0 erase-flash` resets pairing (and the clips in flash).
- **No sound**: check MAX98357A wiring (BCLK 19, DIN 20, LRC 18) and that its SD pin is high or floating.

## License

Provided as-is for personal and educational use. The bitmap font is generated from DejaVu Sans Mono (Bitstream Vera license).
