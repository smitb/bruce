/**
 * @file Zigbee.h
 * @brief Zigbee HA On/Off Light module for ESP32-C6
 * 
 * This module implements a Zigbee Home Automation On/Off Light device
 * ("Ode to Bruce", Nakatomi). It reports On/Off commands and network events to
 * the application through callbacks; it does not touch the players or the LED.
 * 
 * Based on ESP-Zigbee-SDK HA_on_off_light example:
 * https://github.com/espressif/esp-zigbee-sdk/tree/main/examples/esp_zigbee_HA_sample/HA_on_off_light
 */

#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Zigbee endpoint for the on/off light
 */
#define ZIGBEE_HA_LIGHT_ENDPOINT 10

/**
 * @brief Zigbee endpoint for the "upload mode" switch (HA On/Off Output)
 *
 * ON restarts the ornament into upload mode (Wi-Fi), e.g. for a firmware
 * update from Zigbee2MQTT without touching it.
 */
#define ZIGBEE_UPLOAD_ENDPOINT 11

/**
 * @brief Zigbee endpoint for the LED switch (HA On/Off Output)
 *
 * ON/OFF enables/disables the RGB colour cycle during playback (saved by main.c).
 */
#define ZIGBEE_LED_ENDPOINT 12

/**
 * @brief Zigbee endpoint for the mute switch (HA On/Off Output)
 *
 * ON mutes the audio, OFF unmutes it (saved by main.c).
 */
#define ZIGBEE_MUTE_ENDPOINT 13

/**
 * @brief Zigbee endpoint for the volume (Analog Output, present value 0-100 %)
 *
 * Saved by main.c.
 */
#define ZIGBEE_VOLUME_ENDPOINT 14

/**
 * @brief Zigbee endpoint for clip selection (Analog Output)
 *
 * Writing N (1..clip count) plays clip N; writing 0 stops playback. The
 * device reports the number of the clip that is playing, and 0 when idle.
 * Its max present value follows the clip count (zigbee_set_clip_count).
 */
#define ZIGBEE_CLIP_ENDPOINT 15

/**
 * @brief Zigbee endpoint for the shuffle switch (HA On/Off Output)
 *
 * ON = random order, OFF = sequential (saved by main.c).
 */
#define ZIGBEE_SHUFFLE_ENDPOINT 16

/** Highest clip number endpoint 15 accepts (STORE_MAX_CLIPS). */
#define ZIGBEE_CLIP_MAX 63

/**
 * @brief Zigbee endpoint for the countdown switch (HA On/Off Output)
 *
 * ON shows the Christmas countdown on the screen while idle (saved by main.c).
 */
#define ZIGBEE_COUNTDOWN_ENDPOINT 17

/**
 * @brief Zigbee endpoints for the countdown hours (Analog Output, present value = hour)
 *
 * The countdown shows from hour FROM (0-23) until hour UNTIL (0-24) local
 * time; FROM > UNTIL runs past midnight, FROM == UNTIL means all day (saved
 * by main.c).
 */
#define ZIGBEE_COUNTDOWN_FROM_ENDPOINT 18
#define ZIGBEE_COUNTDOWN_UNTIL_ENDPOINT 19

/**
 * @brief Zigbee endpoint for the rotate switch (HA On/Off Output)
 *
 * ON turns the picture upside down (180 degrees), for an ornament hung the
 * other way round (saved by main.c).
 */
#define ZIGBEE_ROTATE_ENDPOINT 20

/**
 * @brief Zigbee endpoint for the second Christmas day switch (HA On/Off Output)
 *
 * ON shows the Christmas animation on 26 December too, not only on the 25th
 * (saved by main.c).
 */
#define ZIGBEE_SECOND_DAY_ENDPOINT 21

/**
 * @brief Callback type for on/off state changes
 * 
 * @param on true when light turned ON, false when turned OFF
 */
typedef void (*zigbee_on_off_callback_t)(bool on);

/** Callback for ON on the upload mode endpoint (runs in the Zigbee task; only post an event). */
typedef void (*zigbee_upload_callback_t)(void);

/** Callback for the LED switch (runs in the Zigbee task; only post an event). */
typedef void (*zigbee_led_callback_t)(bool on);

/** Callback for the mute switch, @p on = muted (runs in the Zigbee task; only post an event). */
typedef void (*zigbee_mute_callback_t)(bool on);

/** Callback for a written volume, 0-100 (runs in the Zigbee task; only post an event). */
typedef void (*zigbee_volume_callback_t)(int percent);

/** Callback for a written clip number, 1-based, 0 = stop (runs in the Zigbee task; only post an event). */
typedef void (*zigbee_clip_callback_t)(int number);

/** Callback for the shuffle switch, @p on = random (runs in the Zigbee task; only post an event). */
typedef void (*zigbee_shuffle_callback_t)(bool on);

/** Callback for Identify start/stop on any endpoint (runs in the Zigbee task; only post an event). */
typedef void (*zigbee_identify_callback_t)(bool on);

/** Callback for the countdown switch (runs in the Zigbee task; only post an event). */
typedef void (*zigbee_countdown_callback_t)(bool on);

/** Callback for a written countdown hour: @p until false = from (0-23), true = until (0-24) (Zigbee task; only post an event). */
typedef void (*zigbee_countdown_hour_callback_t)(bool until, int hour);

/** Callback for the rotate switch (runs in the Zigbee task; only post an event). */
typedef void (*zigbee_rotate_callback_t)(bool on);

/** Callback for the second Christmas day switch (runs in the Zigbee task; only post an event). */
typedef void (*zigbee_second_day_callback_t)(bool on);

/** Callback after the clock was set from the coordinator (runs in the Zigbee task; only post an event). */
typedef void (*zigbee_time_callback_t)(void);

/** Network events for user feedback (e.g. LED blinks). */
typedef enum {
    ZIGBEE_STATUS_JOINED,     // joined a network after steering
    ZIGBEE_STATUS_REJOINED,   // rebooted and resumed an existing network
    ZIGBEE_STATUS_LEFT,       // left the network
} zigbee_status_t;

typedef void (*zigbee_status_callback_t)(zigbee_status_t status);

/**
 * @brief Initialize the Zigbee stack
 * 
 * Sets up the Zigbee stack for an End Device (ZED) role.
 * Must be called before zigbee_start().
 * 
 * @return ESP_OK on success, error code otherwise
 */
esp_err_t zigbee_init(void);

/**
 * @brief Start the Zigbee stack
 * 
 * Starts the Zigbee main task which handles:
 * - Network steering (joining a network)
 * - On/Off attribute changes (forwarded to the on/off callback)
 * - Zigbee stack events
 * 
 * @return ESP_OK on success, error code otherwise
 */
esp_err_t zigbee_start(void);

/**
 * @brief Check if Zigbee is connected to a network
 * 
 * @return true if connected, false otherwise
 */
bool zigbee_is_connected(void);

/**
 * @brief Get the current on/off state of the light
 * 
 * @return true if light is on, false if off
 */
bool zigbee_light_get_state(void);

/**
 * @brief Factory reset the Zigbee device
 * 
 * Clears all Zigbee network settings and restarts.
 * The device will need to be paired again after reset.
 * Any task (takes the Zigbee stack lock). Does not return.
 */
void zigbee_factory_reset(void);

/**
 * @brief Register a callback for on/off state changes
 * 
 * The callback will be invoked when a Zigbee On/Off command is received.
 * Use this to trigger video playback when the switch turns ON.
 * 
 * @param callback Function to call on state change, or NULL to unregister
 */
void zigbee_register_on_off_callback(zigbee_on_off_callback_t callback);

/**
 * @brief Register a callback for ON on the upload mode endpoint
 */
void zigbee_register_upload_callback(zigbee_upload_callback_t callback);

/**
 * @brief Register a callback for the LED switch
 */
void zigbee_register_led_callback(zigbee_led_callback_t callback);

/**
 * @brief Register a callback for the mute switch
 */
void zigbee_register_mute_callback(zigbee_mute_callback_t callback);

/** @brief Register a callback for a volume written to endpoint 14 */
void zigbee_register_volume_callback(zigbee_volume_callback_t callback);

/** @brief Register a callback for a clip number written to endpoint 15 */
void zigbee_register_clip_callback(zigbee_clip_callback_t callback);

/** @brief Register a callback for the shuffle switch (endpoint 16) */
void zigbee_register_shuffle_callback(zigbee_shuffle_callback_t callback);

/**
 * @brief Register a callback for Identify (the coordinator asks the device to show itself)
 */
void zigbee_register_identify_callback(zigbee_identify_callback_t callback);

/** @brief Register a callback for the countdown switch (endpoint 17) */
void zigbee_register_countdown_callback(zigbee_countdown_callback_t callback);

/** @brief Register a callback for the countdown hours (endpoints 18 and 19) */
void zigbee_register_countdown_hour_callback(zigbee_countdown_hour_callback_t callback);

/** @brief Register a callback for the rotate switch (endpoint 20) */
void zigbee_register_rotate_callback(zigbee_rotate_callback_t callback);

/** @brief Register a callback for the second Christmas day switch (endpoint 21) */
void zigbee_register_second_day_callback(zigbee_second_day_callback_t callback);

/** @brief Register a callback for time sync from the coordinator */
void zigbee_register_time_callback(zigbee_time_callback_t callback);

/**
 * @brief Local time from the coordinator's Time cluster.
 *
 * The device reads Time and LocalTime from the coordinator after (re)joining
 * and every 6 hours, and sets the system clock (UTC) from it.
 *
 * @param[out] out Local time as seconds since 1970 (use gmtime_r() to split it)
 * @return false until the first successful time sync
 */
bool zigbee_get_local_time(time_t *out);

/**
 * @brief Register a callback for network status changes (runs in the Zigbee task; keep it short).
 */
void zigbee_register_status_callback(zigbee_status_callback_t callback);

/**
 * @brief Set the switch state and report it to the coordinator.
 *
 * Safe to call from any application task (takes the Zigbee stack lock).
 * Used to report ON when playback starts from the console, and OFF when
 * playback ends, is stopped or fails.
 *
 * @param on true for ON, false for OFF
 */
void zigbee_set_on_off(bool on);

/**
 * @brief Set the upload mode switch and report it (any task; takes the stack lock).
 *
 * main.c reports OFF just before restarting into upload mode, so the
 * coordinator doesn't keep showing it ON.
 */
void zigbee_set_upload_switch(bool on);

/**
 * @brief Set the LED switch state.
 *
 * Before zigbee_start(): sets the state the endpoint starts with (the saved
 * setting). After: sets and reports it like zigbee_set_on_off() (any task).
 */
void zigbee_set_led_switch(bool on);

/**
 * @brief Set the mute switch state (ON = muted); same rules as zigbee_set_led_switch().
 */
void zigbee_set_mute_switch(bool on);

/**
 * @brief Set the volume, 0-100 (endpoint 14); same rules as zigbee_set_led_switch().
 */
void zigbee_set_volume(int percent);

/**
 * @brief Report the clip that is playing, 1-based, or 0 when idle (endpoint 15, any task).
 */
void zigbee_set_clip(int number);

/**
 * @brief Set the highest clip number endpoint 15 advertises (its max present value) to the clip count (any task).
 */
void zigbee_set_clip_count(int count);

/**
 * @brief Set the shuffle switch (ON = random, endpoint 16); same rules as zigbee_set_led_switch().
 */
void zigbee_set_shuffle_switch(bool on);

/**
 * @brief Set the countdown switch (endpoint 17); same rules as zigbee_set_led_switch().
 */
void zigbee_set_countdown_switch(bool on);

/**
 * @brief Set the countdown hours (endpoints 18 and 19); before zigbee_start() they become the initial values.
 */
void zigbee_set_countdown_hours(int from, int until);

/**
 * @brief Set the rotate switch (endpoint 20); same rules as zigbee_set_led_switch().
 */
void zigbee_set_rotate_switch(bool on);

/**
 * @brief Set the second Christmas day switch (endpoint 21); same rules as zigbee_set_led_switch().
 */
void zigbee_set_second_day_switch(bool on);

#ifdef __cplusplus
}
#endif

