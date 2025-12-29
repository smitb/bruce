/**
 * @file Zigbee.h
 * @brief Zigbee HA On/Off Light module for ESP32-C6
 * 
 * This module implements a Zigbee Home Automation On/Off Light device
 * that controls the onboard RGB LED and triggers video playback.
 * 
 * Based on ESP-Zigbee-SDK HA_on_off_light example:
 * https://github.com/espressif/esp-zigbee-sdk/tree/main/examples/esp_zigbee_HA_sample/HA_on_off_light
 */

#pragma once

#include "esp_err.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Zigbee endpoint for the on/off light
 */
#define ZIGBEE_HA_LIGHT_ENDPOINT 10

/**
 * @brief Callback type for on/off state changes
 * 
 * @param on true when light turned ON, false when turned OFF
 */
typedef void (*zigbee_on_off_callback_t)(bool on);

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
 * - On/Off attribute callbacks (LED control)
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
 * @brief Set the light state and report to Zigbee coordinator
 * 
 * Use this to turn the switch OFF after video playback completes.
 * Updates both local state and reports to the Zigbee network.
 * 
 * @param on true for ON, false for OFF
 */
void zigbee_set_on_off(bool on);

#ifdef __cplusplus
}
#endif

