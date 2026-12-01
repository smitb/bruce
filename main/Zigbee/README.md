# Zigbee Module

A Zigbee Home Automation (HA) On/Off Light, running as an End Device on the ESP32-C6's native 802.15.4 radio. **ON** plays one clip from flash, picked at random or in order. **OFF** stops it. When the clip ends, the ornament switches itself back OFF.

This module only reports On/Off commands and network events to `main.c` through callbacks. It never touches the players or the LED.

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
| Device Type | On/Off Light (0x0100) |
| Endpoint | 10 |
| Manufacturer | mWerks |
| Model | Ode to Bruce |

| Cluster | Role | Description |
|---------|------|-------------|
| Basic (0x0000) | Server | Device information |
| Identify (0x0003) | Server | Present, but gives no visible response |
| On/Off (0x0006) | Server | Playback trigger |

## Behaviour

| Zigbee Command | Action |
|----------------|--------|
| ON | Play one clip (random or sequential) with the LED cycling colours |
| OFF | Stop playback |

| Event | LED |
|-------|-----|
| Network joined | 3x green blink |
| Rejoined after reboot | 2x quick green blink |
| ON but no clips in flash | 3x red blink, switch goes back OFF |
| Playback | colour cycling |
| Upload mode | dim blue |
| Idle | off |

## Home Assistant / Zigbee2MQTT

The device shows up as an on/off **light**. Toggle it to play a clip, or use it in automations. The entity name depends on your setup. For example:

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

Erase the flash and flash the firmware again:

```bash
tools/idf -p /dev/ttyACM0 erase-flash
tools/idf -p /dev/ttyACM0 flash
```

This also wipes the clips in flash, so write them again afterwards from upload mode or with `tools/upload_media --usb`. `zigbee_factory_reset()` exists in the API, but the firmware has no button or console key that calls it.

## API

| Function | Purpose |
|----------|---------|
| `zigbee_init()` | Set up the stack as an End Device. Call once, before `zigbee_start()`. |
| `zigbee_start()` | Start the Zigbee task, which joins or rejoins a network. |
| `zigbee_register_on_off_callback(cb)` | Called (in the Zigbee task) when an ON/OFF command arrives. `main.c` posts a PLAY/STOP event. |
| `zigbee_register_status_callback(cb)` | Network events (joined, rejoined, left) for LED feedback. |
| `zigbee_set_on_off(on)` | Set and report the On/Off state from any task (takes the Zigbee lock). Used for console play and when playback ends, is stopped or fails. |
| `zigbee_is_connected()`, `zigbee_light_get_state()` | State queries (not used by the app at the moment). |
| `zigbee_factory_reset()` | Erase the Zigbee network settings and restart. |

Callbacks run in the Zigbee task and must only post events. Any other task must hold `esp_zb_lock_acquire/release` around `esp_zb_*` calls.

## Troubleshooting

- **Won't join**: make sure the coordinator permits joining, and check the serial log (`tools/idf -p /dev/ttyACM0 monitor`). If it still won't join, do a factory reset (see above).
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
