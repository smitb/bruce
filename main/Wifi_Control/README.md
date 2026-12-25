# Wi-Fi Control

Controls the ornament in the build **without Zigbee** (`CONFIG_BRUCE_CONTROL_WIFI`, built with `tools/idf-wifi`). Wi-Fi is on all the time and serves a control page at `http://bruce.local`: play a scene, pick one, volume and the other settings. It takes the place of `main/Zigbee/`; `main/Control/Control.h` gives `main.c` one interface to both.

Managing clips and installing firmware still happen in [upload mode](../Upload_Mode/README.md), a separate boot mode, because they need the SD card and must not run during playback. The control page has a button for it, and *Done* there leads back to the control page.

## Wi-Fi

1. It joins the saved network and keeps trying (every 5 s) when it is away. After joining, the LED blinks green twice and the screen shows the address for 20 s (only the first time after a start).
2. Without a saved network, or after 60 s without it, it also opens its own network **Bruce** (WPA2, password derived from the MAC, page at `http://192.168.4.1`). It keeps looking for the home network once a minute, or every 5 minutes while someone is connected, since a try interrupts the own network. When the home network is back, the own one closes.

While the own network is up and the clock is not set, the screen shows how to join. The network and password are the same ones upload mode uses, and so are the saved credentials (stored by the Wi-Fi driver).

## Clock

The countdown needs the time. It comes from NTP (`CONFIG_BRUCE_NTP_SERVER`), or, without internet, from the phone or laptop that opens the page. The time zone is `CONFIG_BRUCE_TIMEZONE` (default Amsterdam, with daylight saving); change it with `tools/idf-wifi menuconfig`, *Ode to Bruce*.

## Timer

With *Play a random scene every 15–60 minutes* on (`timer`, saved, off by default), `main.c` plays a random clip after a random time in that range, also when the order is not random. It counts from the end of the last clip, whoever started it. It only plays inside the countdown hours (`countdown_from`/`countdown_until`, equal = all day), even if the countdown itself is off; without a clock it plays at any hour. The range is `TIMER_MIN_S`/`TIMER_MAX_S` in `main.c`; the log shows each choice.

## HTTP API

Errors are an HTTP status with a plain-text message. `tools/ornament` has commands for all but `/api/time` and `/api/wifi`.

| Method + path | Body / result |
|---------------|---------------|
| `GET /` | the control page (`control.html`) |
| `GET /api/state` | `playing`, `clip` (1-based, 0 = idle), the settings below, local `time` (empty = not set), `wifi`, `own_network`, `ip`, `firmware`, `heap_free` |
| `GET /api/clips` | `{"clips": [{name, duration}, ...]}`; position + 1 is the clip number |
| `POST /api/play` | no body: the ornament picks a clip (ignored while one plays); `{"clip": N}`: clip N, also mid-clip. `404` no such clip, `409` no clips |
| `POST /api/stop` | stops the clip |
| `POST /api/settings` | any of `volume` (0-100), `mute`, `shuffle`, `led`, `countdown`, `second_day` (Christmas animation on 26 December too), `rotate`, `timer` (true/false), `countdown_from` (0-23), `countdown_until` (0-24); saved. `400` for anything else, and then nothing changes |
| `POST /api/time` | `{"epoch": seconds}`; ignored once NTP has set the clock |
| `POST /api/wifi` | `{"ssid": ..., "password": ...}`; saves and restarts |
| `POST /api/upload` | restarts into upload mode |

```bash
curl -X POST http://bruce.local/api/play                       # from a script or home automation
curl -d '{"clip": 2}' http://bruce.local/api/play
curl -d '{"volume": 40, "mute": false}' http://bruce.local/api/settings
```

There is no password: everyone on the network can use it. POST requests that a browser sends from another site are refused (`Origin` header), so a web page someone visits can't control the ornament.

## BOOT button

Pressed briefly: play a clip, or stop the one that plays. Held 3 s: upload mode. Held 10 s: forget the saved Wi-Fi network and restart (settings and clips stay).

## How it works

- `wifi_control_start()` is called at the end of `app_main`. One task (`net_task`) decides about joining and the own network; the Wi-Fi event handler only records what happened and wakes it.
- Requests become events on `main.c`'s queue, as with Zigbee; the module never touches the players, the LED or the screen. `main.c` reports back through the `control_set_*()` calls, which only update what `GET /api/state` returns.
- **Memory**: Wi-Fi, HTTP and the video player (two 110 KB frame buffers) share the heap, so `sdkconfig.wifi` uses fewer Wi-Fi packet buffers. Check the `Playing ... free heap` log line after adding code. If the second frame buffer doesn't fit, the player continues with one (more dropped frames).
- Power save is off: a sleeping station misses multicast, and then `bruce.local` is not answered.
