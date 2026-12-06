/**
 * @file Zigbee.h
 * @brief Zigbee HA On/Off Light module for ESP32-C6
 * 
 * This module implements a Zigbee Home Automation On/Off Light device
 * ("Ode to Bruce", mWerks). It reports On/Off commands and network events to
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
 * @brief Zigbee endpoint for the countdown switch (HA On/Off Output)
 *
 * ON shows the Christmas countdown on the screen while idle (saved by main.c).
 */
#define ZIGBEE_COUNTDOWN_ENDPOINT 17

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

/** Callback for the countdown switch (runs in the Zigbee task; only post an event). */
typedef void (*zigbee_countdown_callback_t)(bool on);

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

/** @brief Register a callback for the countdown switch (endpoint 17) */
void zigbee_register_countdown_callback(zigbee_countdown_callback_t callback);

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
 * @brief Set the countdown switch (endpoint 17); same rules as zigbee_set_led_switch().
 */
void zigbee_set_countdown_switch(bool on);

#ifdef __cplusplus
}
#endif

