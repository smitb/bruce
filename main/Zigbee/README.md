# Zigbee Module

A Zigbee Home Automation (HA) On/Off Light, running as an End Device on the ESP32-C6's native 802.15.4 radio. **ON** plays one clip from flash, picked at random or in order. **OFF** stops it. When the clip ends, the ornament switches itself back OFF.

A second endpoint is an On/Off Output, the **upload mode switch**. **ON** restarts the ornament into upload mode (Wi-Fi), for example to install a firmware update without touching it.

A third endpoint, also an On/Off Output, is the **LED switch**. It turns the RGB colour cycle during playback on or off. `main.c` saves the setting in NVS (`bruce/led`), and the endpoint starts in that state after a reboot.

A fourth endpoint, also an On/Off Output, is the **mute switch**: **ON** mutes the audio, **OFF** unmutes it. Saved in the same way (`bruce/mute`). Muted clips still play, silently, with the same length.

Endpoints 14 and 15 are Analog Outputs (number entities). **14 is the volume**, 0-100 %, saved as `bruce/vol`. **15 is the clip number**: writing N (1 up to the number of clips; the upload page shows each clip's number as "on ornament · #N") plays clip N, also mid-clip (the current one stops) and also when the play switch is OFF (it turns ON). Writing 0 stops playback. While a clip plays it holds that clip's number, and 0 when idle. Its max present value is the number of clips in flash (`zigbee_set_clip_count()`). Endpoint 16 is an On/Off Output, the **shuffle switch**: ON plays clips in random order, OFF in order (`bruce/mode`).

Endpoint 17, also an On/Off Output, is the **countdown switch**: **ON** shows the Christmas countdown on the screen while idle (`bruce/idle`, see `main/Idle_Screen/`). Endpoints 18 and 19 are Analog Outputs with the **countdown hours** in local time: **18 = from** (0-23, default 7), **19 = until** (0-24, default 23), saved as `bruce/idle_from` and `bruce/idle_until`. From later than until runs past midnight; equal means all day.

Endpoint 20, an On/Off Output, is the **rotate switch**: **ON** turns the picture 180° (videos, idle screen and the upload-mode screen), for an ornament hung upside down (`bruce/rot`).

Endpoint 21, an On/Off Output, is the **second Christmas day switch**: **ON** shows the Christmas animation on 26 December too, not only on the 25th (`bruce/xmas2`, default OFF). It needs the countdown switch ON as well.

**Time**: endpoint 10 also has a Time cluster *client*. After joining or rejoining, the module reads `Time` and `LocalTime` from the coordinator (address 0x0000, endpoint 1), sets the system clock (UTC) and keeps the local offset; it repeats that every 6 hours (every minute until the first answer). Zigbee2MQTT answers these reads itself. `zigbee_get_local_time()` returns the local time, or false until the first answer.

This module only reports On/Off commands, upload mode requests and network events to `main.c` through callbacks. It never touches the players or the LED.

## How it works

1. **Startup**: the Zigbee stack initializes and starts network steering (it searches for a network).
2. **Pairing**: put your coordinator in pairing mode (Zigbee2MQTT: *Permit join*) and the device joins.
3. **Joined**: the LED blinks green 3 times. After a reboot on a known network it blinks green twice, quickly.
4. **Control**: ON plays a clip, and the LED cycles colours while it plays.
5. **Complete**: when playback ends, is stopped or fails, the switch reports OFF.

Zigbee runs only in normal mode. In upload mode (Wi-Fi) the stack is not started. The ornament rejoins without re-pairing when it leaves upload mode.

## Device information

| Property | Value |
|----------|-------|
| Profile | Home Automation (0x0104) |
| Endpoint 10 | On/Off Light (0x0100): playback |
| Endpoint 11 | On/Off Output (0x0002): upload mode switch |
| Endpoint 12 | On/Off Output (0x0002): LED switch |
| Endpoint 13 | On/Off Output (0x0002): mute switch |
| Endpoint 14 | Custom (0xFFF2) with Analog Output: volume |
| Endpoint 15 | Custom (0xFFF2) with Analog Output: clip number |
| Endpoint 16 | On/Off Output (0x0002): shuffle switch |
| Endpoint 17 | On/Off Output (0x0002): countdown switch |
| Endpoint 18 | Custom (0xFFF2) with Analog Output: countdown from (hour) |
| Endpoint 19 | Custom (0xFFF2) with Analog Output: countdown until (hour) |
| Endpoint 20 | On/Off Output (0x0002): rotate switch |
| Endpoint 21 | On/Off Output (0x0002): second Christmas day switch |
| Manufacturer | Nakatomi |
| Model | Ode to Bruce |

Every endpoint has these clusters, plus On/Off or Analog Output:

| Cluster | Role | Description |
|---------|------|-------------|
| Basic (0x0000) | Server | Device information |
| Identify (0x0003) | Server | The LED blinks white while identifying (any endpoint) |
| On/Off (0x0006) | Server | Playback trigger (10) / upload mode (11) / LED during playback (12) / mute (13) / shuffle (16) / countdown (17) / rotate (20) / second Christmas day (21) |
| Analog Output (0x000D) | Server | Present value (0x0055, single float): volume (14) / clip number (15) / countdown from (18) and until (19) hours; min/max and description attributes set |
| Time (0x000A) | Client | Endpoint 10 only: reads the clock from the coordinator |

## Behaviour

| Zigbee Command | Action |
|----------------|--------|
| ON (endpoint 10) | Play one clip (random or sequential) with the LED cycling colours |
| OFF (endpoint 10) | Stop playback |
| ON (endpoint 11) | Stop playback, report both switches OFF, restart into upload mode after 1 s. Zigbee is off until upload mode ends (*Done*, 10 idle minutes, or a firmware install) |
| OFF (endpoint 11) | Nothing |
| ON / OFF (endpoint 12) | Colour cycle during playback on / off, saved; takes effect immediately, also mid-clip. Status blinks and the upload mode blue are not affected |
| ON / OFF (endpoint 13) | Mute / unmute, saved; takes effect within ¼ s, also mid-clip. The volume setting is kept |
| Write present value (endpoint 14) | Volume 0-100 %, saved; takes effect within ¼ s, also mid-clip. Console `0`-`9`/`f` changes are reported back |
| Write present value N (endpoint 15) | Play clip N (stops the current clip first) and report ON; a number without a clip gives 3 red blinks. In sequential mode the next ON continues after N |
| Write present value 0 (endpoint 15) | Stop playback (like OFF on endpoint 10) |
| ON / OFF (endpoint 16) | Random / sequential order, saved. Console `m` changes are reported back |
| ON / OFF (endpoint 17) | Christmas countdown on the idle screen on / off, saved (after the clip, if one plays) |
| Write present value (endpoint 18 / 19) | Hour the countdown comes on (0-23) / goes off (0-24), saved; out-of-range values are clamped and the clamped value is reported back. Takes effect immediately (after the clip, if one plays) |
| ON / OFF (endpoint 20) | Picture upside down (180°) / upright, saved (after the clip, if one plays). Console `o` changes are reported back |
| ON / OFF (endpoint 21) | Christmas animation on 26 December too / only on the 25th, saved (after the clip, if one plays). Console `x` changes are reported back |

| Event | LED |
|-------|-----|
| Network joined | 3x green blink |
| Rejoined after reboot | 2x quick green blink |
| ON but no clips in flash | 3x red blink, switch goes back OFF |
| Playback | colour cycling (off with the LED switch) |
| Upload mode | dim blue |
| Identify | white blink until the identify time is over (after the clip, if one is playing) |
| BOOT held 3 s / 10 s | blue / red |
| Idle | off |

## Home Assistant / Zigbee2MQTT

The device shows up as an on/off **light**, seven **switches** (upload mode, LED, mute, shuffle, countdown, rotate, second Christmas day) and four **numbers** (volume, clip, countdown from/until). Zigbee2MQTT names the switches after the endpoints and has no converter for the Analog Output numbers; the external converter `tools/z2m/ode_to_bruce.mjs` names them `state_play`, `state_upload`, `state_led`, `state_mute`, `state_shuffle`, `state_countdown`, `state_rotate`, `state_second_day`, `volume`, `clip`, `countdown_from` and `countdown_until` (copy it to Z2M's `external_converters/`, restart Z2M, re-interview the device). Toggle the light to play a clip, or use it in automations. The entity name depends on your setup. For example:

```yaml
automation:
  - alias: "Play a scene on motion"
    trigger:
      - platform: state
        entity_id: binary_sensor.motion_sensor
        to: 'on'
    action:
      - service: light.turn_on
        target:
          entity_id: light.ode_to_bruce
```

## Factory reset

Hold the BOOT button for 10 s: the LED turns blue at 3 s and red at 10 s. Release it while it is red. The ornament forgets its network and restarts, then searches for a network to join. Remove it from Zigbee2MQTT first (or afterwards), and permit joining to pair it again. Clips, settings (NVS) and the firmware stay. Releasing between 3 and 10 s enters upload mode instead.

Erasing the flash also resets the pairing, but wipes the clips too:

```bash
tools/idf -p /dev/ttyACM0 erase-flash
tools/idf -p /dev/ttyACM0 flash
```

## API

| Function | Purpose |
|----------|---------|
| `zigbee_init()` | Set up the stack as an End Device. Call once, before `zigbee_start()`. |
| `zigbee_start()` | Start the Zigbee task, which joins or rejoins a network. |
| `zigbee_register_on_off_callback(cb)` | Called (in the Zigbee task) when an ON/OFF command arrives. `main.c` posts a PLAY/STOP event. |
| `zigbee_register_upload_callback(cb)` | Called (in the Zigbee task) on ON on endpoint 11. `main.c` posts an upload mode event. |
| `zigbee_register_led_callback(cb)` | Called (in the Zigbee task) on ON/OFF on endpoint 12. `main.c` posts an LED event. |
| `zigbee_register_mute_callback(cb)` | Called (in the Zigbee task) on ON/OFF on endpoint 13. `main.c` posts a mute event. |
| `zigbee_register_identify_callback(cb)` | Called (in the Zigbee task) when Identify starts or ends on any endpoint. `main.c` blinks the LED white. |
| `zigbee_register_status_callback(cb)` | Network events (joined, rejoined, left) for LED feedback. |
| `zigbee_set_on_off(on)` | Set and report the On/Off state from any task (takes the Zigbee lock). Used for console play and when playback ends, is stopped or fails. |
| `zigbee_set_upload_switch(on)` | The same for endpoint 11; `main.c` reports OFF before restarting into upload mode. |
| `zigbee_set_led_switch(on)` | Endpoint 12. Before `zigbee_start()` it sets the starting state (the saved setting); after that it sets and reports it (console `r`). |
| `zigbee_set_mute_switch(on)` | The same for endpoint 13 (console `q`). |
| `zigbee_register_volume_callback(cb)`, `zigbee_register_clip_callback(cb)`, `zigbee_register_shuffle_callback(cb)` | Called (in the Zigbee task) when endpoint 14/15 is written or 16 switched. `main.c` posts an event with the value. |
| `zigbee_set_volume(percent)`, `zigbee_set_shuffle_switch(on)` | Like `zigbee_set_led_switch()`, for endpoints 14 and 16. |
| `zigbee_set_clip(number)` | Report the playing clip (1-based), or 0 when idle (endpoint 15). |
| `zigbee_register_countdown_callback(cb)`, `zigbee_set_countdown_switch(on)` | The same for endpoint 17 (console `c`). |
| `zigbee_register_countdown_hour_callback(cb)`, `zigbee_set_countdown_hours(from, until)` | Endpoints 18/19: the callback gets `until` (false = 18, true = 19) and the clamped hour; the setter works like `zigbee_set_volume()` for both. |
| `zigbee_register_rotate_callback(cb)`, `zigbee_set_rotate_switch(on)` | The same as the countdown switch, for endpoint 20 (console `o`). |
| `zigbee_register_second_day_callback(cb)`, `zigbee_set_second_day_switch(on)` | The same for endpoint 21 (console `x`). |
| `zigbee_register_time_callback(cb)` | Called (in the Zigbee task) after the clock was set from the coordinator. `main.c` updates the idle screen. |
| `zigbee_get_local_time(&t)` | Local time (seconds since 1970, split it with `gmtime_r()`), false until the first time sync. |
| `zigbee_is_connected()`, `zigbee_light_get_state()` | State queries (not used by the app at the moment). |
| `zigbee_factory_reset()` | Erase the Zigbee network settings and restart (any task; takes the lock). `main.c` calls it after BOOT is held 10 s, after `firmware_confirm()`. |

Callbacks run in the Zigbee task and must only post events. Any other task must hold `esp_zb_lock_acquire/release` around `esp_zb_*` calls.

## Troubleshooting

- **Won't join**: make sure the coordinator permits joining, and check the serial log (`tools/idf -p /dev/ttyACM0 monitor`). If it still won't join, do a factory reset (BOOT 10 s, see above).
- **Nothing plays on ON (3 red blinks)**: there are no clips in flash. Check the `MEDIA_STORE` lines in the boot log, then write a set from upload mode.
- **Build errors about Zigbee headers**: `tools/idf fullclean && tools/idf build`. This needs ESP-IDF 5.3 or later; `tools/idf` uses 5.3.2.

## Partitions

The Zigbee stack needs these partitions (see `partitions.csv`). Keep their offsets, or the device loses its pairing:

| Partition | Size | Purpose |
|-----------|------|---------|
| zb_storage | 64 KB | Zigbee network data |
| zb_fct | 4 KB | Factory configuration |

## Based on

[ESP-Zigbee-SDK HA On/Off Light example](https://github.com/espressif/esp-zigbee-sdk/tree/main/examples/esp_zigbee_HA_sample/HA_on_off_light)
