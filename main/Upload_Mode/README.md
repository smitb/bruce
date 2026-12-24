# Upload Mode

A separate boot mode for managing clips and installing firmware. Nothing plays and Zigbee is not started; instead the ornament joins Wi-Fi and serves a web page (`http://bruce.local`) to upload clips to the SD card library, write a selection into flash, and install a firmware update (OTA).

## API

```c
upload_mode_requested();        // NVS flag bruce/upload set? (checked first thing in app_main)
upload_mode_just_left();        // true once after leaving; clears bruce/after_up
upload_mode_request_restart();  // set the flag and restart into upload mode
upload_mode_exit_restart();     // clear the flag and restart into normal mode
upload_mode_run();              // run upload mode; needs LCD_Init() and media_store_init(); never returns
firmware_confirm();             // keep a new OTA firmware that is still on trial (no-op otherwise)
```

## Entering and leaving

| How | Effect |
|-----|--------|
| BOOT button held 3-10 s and released (normal mode), console `U`, Zigbee upload mode switch (endpoint 11) ON, or the button on the control page (Wi-Fi only version) | sets `bruce/upload`, restarts into upload mode |
| No valid clips in flash at boot | same, unless `bruce/after_up` is set (just left upload mode), so an empty store can't cause a loop |
| Page *Done* button (`POST /api/done`), console `N`, or 10 minutes without an HTTP request | clears `bruce/upload`, sets `bruce/after_up`, restarts into normal mode |
| Firmware installed (`POST /api/firmware`) | same, on the new firmware |

While in upload mode the LED is dim blue and the LCD shows how to reach the page, the current status and a progress bar.

## Wi-Fi

1. If Wi-Fi credentials were saved, it joins that network as a station (up to 15 s, 5 retries). The screen shows `http://bruce.local` and the IP address. Wi-Fi power save is off in this mode: in modem sleep the station misses multicast and `bruce.local` (mDNS) is not answered.
2. Otherwise it opens its own network **Bruce-Upload** (**Bruce** in the Wi-Fi only version; WPA2, channel 6, at most 3 clients) and shows the password on screen. The password is derived from the MAC, so it stays the same for a device. The page is at `http://192.168.4.1`.

The access point runs in APSTA mode so the page can still save home-network credentials (`POST /api/wifi`). They are stored by the Wi-Fi driver itself (`esp_wifi_set_config`), and the device restarts, still in upload mode, to join that network. mDNS announces `bruce.local` with an `_http._tcp` service.

## HTTP API

The page (`index.html`, embedded in the firmware with `EMBED_TXTFILES`) and `tools/ornament` both use this JSON API. Errors are returned as an HTTP status with a plain-text message.

| Method + path | Body / result |
|---------------|---------------|
| `GET /` | the web page |
| `GET /api/info` | Wi-Fi description, firmware version, `control` (`zigbee`/`wifi`, the variant), running app slot (`ota_0`/`ota_1`), flash capacity/used/clips (in store order, so position + 1 is the Zigbee clip number; the page shows it as "on ornament · #N"), SD mounted/capacity/free |
| `GET /api/library` | `{"clips": [{name, size, duration, fps, valid}, ...]}` |
| `PUT /api/library/<name>[.clip]` | raw `.clip` bytes; `400` bad name, `409` busy activating, `413` larger than flash, `422` not a valid clip, `503` no SD card, `507` SD full |
| `DELETE /api/library/<name>` | `404` if it doesn't exist |
| `POST /api/activate` | JSON list of names, in play order; `202 Accepted`, then writes in a background task |
| `GET /api/progress` | `{state: idle/uploading/activating/done/error, done, total, message}` |
| `POST /api/wifi` | `{"ssid": ..., "password": ...}`; saves and restarts |
| `POST /api/done` | leave upload mode (`409` while writing) |
| `POST /api/firmware` | raw app image (`build/bruce.bin`); `{"version": ...}`, then restarts into normal mode on it. `409` busy writing, `413` too big for a slot, `422` not an image of this project |

## How it works

- One mutex serialises all SD library access (list, upload, delete, activate); an atomic flag rejects uploads, deletes and *Done* while activation runs.
- Uploads are streamed in 4 KB chunks from the socket into `clip_library_upload_write()`; nothing is buffered in full.
- Activation runs `clip_library_activate()` in its own task; the page polls `/api/progress`.
- The status screen is drawn with `LCD_Text` (landscape canvas, 8x16 font) and is redrawn at most 4 times a second during progress.
- Restarts after `/api/wifi`, `/api/done` and `/api/firmware` happen 1 s later from a timer, so the HTTP response goes out first.

## Firmware updates (OTA)

The flash has two app slots, `ota_0` and `ota_1`; `otadata` says which one boots. `POST /api/firmware` streams the body into the slot that is not running (`esp_ota_begin` with sequential writes, so it erases as it goes), and then `esp_ota_end` checks the image (chip, segments, SHA-256). The firmware also checks that the image's project name matches the running one. Only after all of that does it switch `otadata` to the new slot and restart. If the upload fails halfway, the running firmware stays.

The bootloader has rollback enabled (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`). A new firmware boots "on trial", and `firmware_confirm()` keeps it. The app calls that when the ornament rejoins Zigbee, after 60 s in normal mode, when the upload mode HTTP server is up, or before a requested restart into upload mode. If the new firmware crashes or restarts before then, the bootloader goes back to the previous slot.

Only the app is updated. The bootloader and partition table can only be changed over USB.
