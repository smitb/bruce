# Zigbee Module

This module implements a Zigbee Home Automation (HA) On/Off Light device for the ESP32-C6 video player. When the switch is turned ON via Zigbee, it triggers video/audio playback with RGB LED cycling. When playback completes, the switch automatically turns OFF.

## Features

- **HA On/Off Light Device**: Standard Zigbee Home Automation light profile
- **Video Playback Trigger**: Turning ON plays `bruce.mjpeg` + `bruce.wav`
- **RGB LED Cycling**: LED cycles through colors during playback
- **Auto-Off**: Switch turns OFF when playback completes
- **Network Persistence**: Remembers network settings across reboots
- **Visual Feedback**: LED blinks to indicate network events

## How It Works

1. **Startup**: Zigbee stack initializes and starts network steering (searching for a network)
2. **Pairing**: Put your Zigbee coordinator in pairing mode - the device will join
3. **Joined**: LED blinks 3 times (green) when successfully joined
4. **Control**: Send ON command → plays video+audio with RGB cycling
5. **Complete**: When playback finishes, switch auto-turns OFF

## Hardware Requirements

- **ESP32-C6**: Uses the native IEEE 802.15.4 radio (no external module needed)
- **RGB LED**: WS2812 LED on GPIO 8 (already configured in the project)

> **Note**: Zigbee and Bluetooth cannot be used simultaneously on ESP32-C6 as they share the same radio hardware. Bluetooth is disabled when Zigbee is enabled.

## Zigbee Device Information

| Property | Value |
|----------|-------|
| Profile | Home Automation (0x0104) |
| Device Type | On/Off Light (0x0100) |
| Endpoint | 10 |
| Manufacturer | mWerks |
| Model | Ode to Bruce |

## Clusters Supported

| Cluster | Role | Description |
|---------|------|-------------|
| Basic (0x0000) | Server | Device information |
| Identify (0x0003) | Server | Device identification |
| On/Off (0x0006) | Server | Playback trigger |

## Behavior

| Zigbee Command | Action |
|----------------|--------|
| ON | Start video+audio playback with RGB cycling |
| OFF | (No action - switch auto-turns OFF after playback) |

| Event | LED Behavior |
|-------|--------------|
| Network Joined | 3x green blink |
| Reconnected | 2x quick green blink |
| Playback Active | RGB color cycling |
| Idle | LED off |

## Integration with Home Assistant / Zigbee2MQTT

After pairing, the device appears as a standard Zigbee switch. You can:

1. Toggle it from the device page to trigger playback
2. Add it to dashboards
3. Use it in automations

### Example Automation (Home Assistant)

```yaml
automation:
  - alias: "Play Video on Motion"
    trigger:
      - platform: state
        entity_id: binary_sensor.motion_sensor
        to: 'on'
    action:
      - service: switch.turn_on
        entity_id: switch.ode_to_bruce
```

## Factory Reset

To reset Zigbee settings (forget network, rejoin):

```c
// Call from your code:
zigbee_factory_reset();
```

Or erase the flash partitions:
```bash
idf.py erase-flash
```

## API Reference

### `zigbee_init()`
Initialize the Zigbee stack. Call once at startup before `zigbee_start()`.

### `zigbee_start()`
Start the Zigbee task. Begins network steering to join a coordinator.

### `zigbee_is_connected()`
Returns `true` if currently joined to a Zigbee network.

### `zigbee_light_get_state()`
Returns `true` if the switch is currently ON (playback active).

### `zigbee_set_on_off(bool on)`
Programmatically set the switch state. Called automatically when playback completes.

### `zigbee_register_on_off_callback(callback)`
Register a callback for ON/OFF commands. Used by main.c to trigger playback.

### `zigbee_factory_reset()`
Erase all Zigbee network settings and restart.

## Troubleshooting

### Device won't join network
- Ensure coordinator is in pairing/permit join mode
- Check serial output for error messages
- Try `idf.py erase-flash` and reflash to reset all settings

### Video not playing when ON is sent
- Check serial output for playback errors
- Verify media files are cached (check startup logs)
- Ensure SD card has `bruce.mjpeg` and `bruce.wav`

### Build errors about missing Zigbee headers
- Run `idf.py fullclean` then rebuild
- Ensure `esp-zigbee-lib` and `esp-zboss-lib` are in `idf_component.yml`
- Check ESP-IDF version is 5.0 or later

## Based On

[ESP-Zigbee-SDK HA On/Off Light Example](https://github.com/espressif/esp-zigbee-sdk/tree/main/examples/esp_zigbee_HA_sample/HA_on_off_light)

## Partition Requirements

The following partitions are needed for Zigbee:

| Partition | Size | Purpose |
|-----------|------|---------|
| nvs | 24KB | General NVS storage |
| zb_storage | 64KB | Zigbee network data |
| zb_fct | 4KB | Factory configuration |
