/**
 * @file Zigbee.c
 * @brief Zigbee HA On/Off Light implementation for ESP32-C6
 * 
 * Implements a Zigbee Home Automation On/Off Light device that triggers
 * video/audio playback. When the switch is turned ON via Zigbee, it
 * triggers playback with RGB LED cycling. Switch auto-turns OFF when
 * playback completes.
 * 
 * Based on ESP-Zigbee-SDK HA_on_off_light example.
 */

#include "Zigbee.h"
#include "RGB.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_check.h"
#include "nvs_flash.h"

#include "esp_zigbee_core.h"

static const char *TAG = "ZIGBEE";

// Light state
static bool s_light_on = false;
static bool s_zigbee_connected = false;

// Callback for on/off state changes (e.g., to trigger video playback)
static zigbee_on_off_callback_t s_on_off_callback = NULL;

/**
 * @brief Handle on/off state change
 * 
 * Updates internal state and invokes callback (for video playback).
 * LED control is handled by the callback (main.c), not here.
 */
static void light_driver_set_power(bool on)
{
    s_light_on = on;
    ESP_LOGI(TAG, "Switch state: %s", on ? "ON" : "OFF");
    
    // Invoke the registered callback (e.g., for video playback)
    if (s_on_off_callback != NULL) {
        s_on_off_callback(on);
    }
}

/**
 * @brief Blink the LED to indicate an event (e.g., network joined)
 */
static void light_driver_blink(int times, int delay_ms)
{
    for (int i = 0; i < times; i++) {
        Set_RGB(0, 255, 0);  // Green blink
        vTaskDelay(pdMS_TO_TICKS(delay_ms));
        RGB_Off();
        vTaskDelay(pdMS_TO_TICKS(delay_ms));
    }
}

/**
 * @brief Handle Zigbee attribute set callback
 * 
 * Called when a Zigbee command changes an attribute value.
 */
static esp_err_t zb_attribute_handler(const esp_zb_zcl_set_attr_value_message_t *message)
{
    esp_err_t ret = ESP_OK;

    ESP_RETURN_ON_FALSE(message, ESP_FAIL, TAG, "Empty message");
    ESP_RETURN_ON_FALSE(message->info.status == ESP_ZB_ZCL_STATUS_SUCCESS, ESP_ERR_INVALID_ARG, TAG,
                        "Received message: error status(%d)", message->info.status);

    ESP_LOGI(TAG, "Received message: endpoint(%d), cluster(0x%x), attribute(0x%x), data size(%d)",
             message->info.dst_endpoint, message->info.cluster,
             message->attribute.id, message->attribute.data.size);

    if (message->info.dst_endpoint == ZIGBEE_HA_LIGHT_ENDPOINT) {
        if (message->info.cluster == ESP_ZB_ZCL_CLUSTER_ID_ON_OFF) {
            if (message->attribute.id == ESP_ZB_ZCL_ATTR_ON_OFF_ON_OFF_ID &&
                message->attribute.data.type == ESP_ZB_ZCL_ATTR_TYPE_BOOL) {
                bool light_state = message->attribute.data.value ? *(bool *)message->attribute.data.value : false;
                ESP_LOGI(TAG, "Light set to %s", light_state ? "ON" : "OFF");
                light_driver_set_power(light_state);
            }
        }
    }
    return ret;
}

/**
 * @brief Zigbee action callback handler
 * 
 * Handles various Zigbee stack actions/events.
 */
static esp_err_t zb_action_handler(esp_zb_core_action_callback_id_t callback_id, const void *message)
{
    esp_err_t ret = ESP_OK;
    switch (callback_id) {
        case ESP_ZB_CORE_SET_ATTR_VALUE_CB_ID:
            ret = zb_attribute_handler((esp_zb_zcl_set_attr_value_message_t *)message);
            break;
        default:
            ESP_LOGW(TAG, "Receive Zigbee action(0x%x) callback", callback_id);
            break;
    }
    return ret;
}

/**
 * @brief Zigbee stack signal handler
 * 
 * Called by the Zigbee stack to notify application of stack events.
 */
void esp_zb_app_signal_handler(esp_zb_app_signal_t *signal_struct)
{
    uint32_t *p_sg_p = signal_struct->p_app_signal;
    esp_err_t err_status = signal_struct->esp_err_status;
    esp_zb_app_signal_type_t sig_type = *p_sg_p;

    switch (sig_type) {
        case ESP_ZB_ZDO_SIGNAL_SKIP_STARTUP:
            ESP_LOGI(TAG, "Zigbee stack initialized");
            esp_zb_bdb_start_top_level_commissioning(ESP_ZB_BDB_MODE_INITIALIZATION);
            break;

        case ESP_ZB_BDB_SIGNAL_DEVICE_FIRST_START:
        case ESP_ZB_BDB_SIGNAL_DEVICE_REBOOT:
            if (err_status == ESP_OK) {
                ESP_LOGI(TAG, "Device started up in %s factory-new mode",
                         esp_zb_bdb_is_factory_new() ? "" : "non ");
                if (esp_zb_bdb_is_factory_new()) {
                    ESP_LOGI(TAG, "Start network steering");
                    esp_zb_bdb_start_top_level_commissioning(ESP_ZB_BDB_MODE_NETWORK_STEERING);
                } else {
                    ESP_LOGI(TAG, "Device rebooted, already joined network");
                    s_zigbee_connected = true;
                    light_driver_blink(2, 100);  // Quick double blink to show reconnected
                }
            } else {
                ESP_LOGW(TAG, "Failed to initialize Zigbee stack (status: %s)", esp_err_to_name(err_status));
                // Retry after a delay
                vTaskDelay(pdMS_TO_TICKS(1000));
                esp_zb_bdb_start_top_level_commissioning(ESP_ZB_BDB_MODE_INITIALIZATION);
            }
            break;

        case ESP_ZB_BDB_SIGNAL_STEERING:
            if (err_status == ESP_OK) {
                esp_zb_ieee_addr_t extended_pan_id;
                esp_zb_get_extended_pan_id(extended_pan_id);
                ESP_LOGI(TAG, "Joined network successfully (Extended PAN ID: %02x:%02x:%02x:%02x:%02x:%02x:%02x:%02x, PAN ID: 0x%04hx, Channel:%d, Short Address: 0x%04hx)",
                         extended_pan_id[7], extended_pan_id[6], extended_pan_id[5], extended_pan_id[4],
                         extended_pan_id[3], extended_pan_id[2], extended_pan_id[1], extended_pan_id[0],
                         esp_zb_get_pan_id(), esp_zb_get_current_channel(), esp_zb_get_short_address());
                s_zigbee_connected = true;
                light_driver_blink(3, 200);  // Triple blink to show successfully joined
            } else {
                ESP_LOGI(TAG, "Network steering was not successful (status: %s)", esp_err_to_name(err_status));
                // Retry steering
                esp_zb_scheduler_alarm((esp_zb_callback_t)esp_zb_bdb_start_top_level_commissioning,
                                       ESP_ZB_BDB_MODE_NETWORK_STEERING, 1000);
            }
            break;

        case ESP_ZB_ZDO_SIGNAL_LEAVE:
            ESP_LOGI(TAG, "Left network");
            s_zigbee_connected = false;
            break;

        default:
            ESP_LOGI(TAG, "ZDO signal: %s (0x%x), status: %s",
                     esp_zb_zdo_signal_to_string(sig_type), sig_type,
                     esp_err_to_name(err_status));
            break;
    }
}

/**
 * @brief Create the Zigbee endpoint cluster list for HA On/Off Light
 */
static esp_zb_cluster_list_t *create_on_off_light_clusters(void)
{
    esp_zb_cluster_list_t *cluster_list = esp_zb_zcl_cluster_list_create();

    // Basic cluster (mandatory for all devices)
    esp_zb_basic_cluster_cfg_t basic_cfg = {
        .zcl_version = ESP_ZB_ZCL_BASIC_ZCL_VERSION_DEFAULT_VALUE,
        .power_source = ESP_ZB_ZCL_BASIC_POWER_SOURCE_DEFAULT_VALUE,
    };
    esp_zb_attribute_list_t *basic_cluster = esp_zb_basic_cluster_create(&basic_cfg);
    
    // Add manufacturer name and model identifier
    // ZCL strings need length prefix: first byte is string length, followed by characters
    static char manufacturer[] = {6, 'm', 'W', 'e', 'r', 'k', 's'};
    static char model[] = {12, 'O', 'd', 'e', ' ', 't', 'o', ' ', 'B', 'r', 'u', 'c', 'e'};
    esp_zb_basic_cluster_add_attr(basic_cluster, ESP_ZB_ZCL_ATTR_BASIC_MANUFACTURER_NAME_ID, manufacturer);
    esp_zb_basic_cluster_add_attr(basic_cluster, ESP_ZB_ZCL_ATTR_BASIC_MODEL_IDENTIFIER_ID, model);
    
    ESP_ERROR_CHECK(esp_zb_cluster_list_add_basic_cluster(cluster_list, basic_cluster, ESP_ZB_ZCL_CLUSTER_SERVER_ROLE));

    // Identify cluster (mandatory for HA devices)
    esp_zb_identify_cluster_cfg_t identify_cfg = {
        .identify_time = 0,
    };
    esp_zb_attribute_list_t *identify_cluster = esp_zb_identify_cluster_create(&identify_cfg);
    ESP_ERROR_CHECK(esp_zb_cluster_list_add_identify_cluster(cluster_list, identify_cluster, ESP_ZB_ZCL_CLUSTER_SERVER_ROLE));

    // On/Off cluster (the main cluster for controlling the light)
    esp_zb_on_off_cluster_cfg_t on_off_cfg = {
        .on_off = ESP_ZB_ZCL_ON_OFF_ON_OFF_DEFAULT_VALUE,
    };
    esp_zb_attribute_list_t *on_off_cluster = esp_zb_on_off_cluster_create(&on_off_cfg);
    ESP_ERROR_CHECK(esp_zb_cluster_list_add_on_off_cluster(cluster_list, on_off_cluster, ESP_ZB_ZCL_CLUSTER_SERVER_ROLE));

    return cluster_list;
}

/**
 * @brief Zigbee main task
 * 
 * Runs the Zigbee stack's main loop.
 */
static void zigbee_task(void *pvParameters)
{
    // Initialize Zigbee stack
    esp_zb_cfg_t zb_nwk_cfg = {
        .esp_zb_role = ESP_ZB_DEVICE_TYPE_ED,  // End Device
        .install_code_policy = false,
        .nwk_cfg = {
            .zed_cfg = {
                .ed_timeout = ESP_ZB_ED_AGING_TIMEOUT_64MIN,
                .keep_alive = 3000,  // 3 seconds
            },
        },
    };
    esp_zb_init(&zb_nwk_cfg);

    // Create endpoint list
    esp_zb_ep_list_t *ep_list = esp_zb_ep_list_create();

    // Create on/off light cluster list and add to endpoint
    esp_zb_cluster_list_t *cluster_list = create_on_off_light_clusters();
    esp_zb_endpoint_config_t endpoint_config = {
        .endpoint = ZIGBEE_HA_LIGHT_ENDPOINT,
        .app_profile_id = ESP_ZB_AF_HA_PROFILE_ID,
        .app_device_id = ESP_ZB_HA_ON_OFF_LIGHT_DEVICE_ID,
        .app_device_version = 0,
    };
    esp_zb_ep_list_add_ep(ep_list, cluster_list, endpoint_config);

    // Register the device
    esp_zb_device_register(ep_list);

    // Register the action handler callback
    esp_zb_core_action_handler_register(zb_action_handler);

    // Set the primary channel mask (common Zigbee channels)
    esp_zb_set_primary_network_channel_set(ESP_ZB_TRANSCEIVER_ALL_CHANNELS_MASK);

    ESP_LOGI(TAG, "Zigbee stack configured, starting...");

    // Start Zigbee stack main loop (this never returns)
    ESP_ERROR_CHECK(esp_zb_start(false));
    esp_zb_stack_main_loop();
}

esp_err_t zigbee_init(void)
{
    ESP_LOGI(TAG, "Initializing Zigbee...");

    // Initialize NVS (required for Zigbee)
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS flash init failed, erasing...");
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_RETURN_ON_ERROR(ret, TAG, "Failed to initialize NVS");

    // Initialize the Zigbee platform
    esp_zb_platform_config_t config = {
        .radio_config = {
            .radio_mode = ZB_RADIO_MODE_NATIVE,
        },
        .host_config = {
            .host_connection_mode = ZB_HOST_CONNECTION_MODE_NONE,
        },
    };
    ESP_RETURN_ON_ERROR(esp_zb_platform_config(&config), TAG, "Failed to configure Zigbee platform");

    ESP_LOGI(TAG, "Zigbee platform configured");
    return ESP_OK;
}

esp_err_t zigbee_start(void)
{
    ESP_LOGI(TAG, "Starting Zigbee task...");
    
    // Create Zigbee task with sufficient stack
    BaseType_t ret = xTaskCreate(zigbee_task, "zigbee_main", 4096, NULL, 5, NULL);
    if (ret != pdPASS) {
        ESP_LOGE(TAG, "Failed to create Zigbee task");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Zigbee task started. Device will join network when a coordinator opens for joining.");
    ESP_LOGI(TAG, "The LED will blink 3 times when successfully joined to a network.");
    return ESP_OK;
}

bool zigbee_is_connected(void)
{
    return s_zigbee_connected;
}

bool zigbee_light_get_state(void)
{
    return s_light_on;
}

void zigbee_factory_reset(void)
{
    ESP_LOGW(TAG, "Factory reset requested");
    esp_zb_factory_reset();
}

void zigbee_register_on_off_callback(zigbee_on_off_callback_t callback)
{
    s_on_off_callback = callback;
    ESP_LOGI(TAG, "On/Off callback %s", callback ? "registered" : "unregistered");
}

// Pending state change (set from other tasks, processed in Zigbee task)
static volatile bool s_pending_state_value = false;

/**
 * @brief Callback to update on/off state from Zigbee task context
 * 
 * Called via esp_zb_scheduler_alarm() to ensure Zigbee APIs are called
 * from the correct task context.
 */
static void zigbee_update_state_callback(uint8_t param)
{
    bool on = s_pending_state_value;
    
    ESP_LOGI(TAG, "Updating switch state to %s (from Zigbee task)", on ? "ON" : "OFF");
    
    // Update local state
    s_light_on = on;
    
    // Update the Zigbee attribute - this will trigger automatic reporting
    // if the coordinator has configured attribute reporting
    esp_zb_zcl_status_t status = esp_zb_zcl_set_attribute_val(
        ZIGBEE_HA_LIGHT_ENDPOINT,
        ESP_ZB_ZCL_CLUSTER_ID_ON_OFF,
        ESP_ZB_ZCL_CLUSTER_SERVER_ROLE,
        ESP_ZB_ZCL_ATTR_ON_OFF_ON_OFF_ID,
        &on,
        false  // Don't check access - we're setting it ourselves
    );
    
    if (status != ESP_ZB_ZCL_STATUS_SUCCESS) {
        ESP_LOGW(TAG, "Failed to update on/off attribute: %d", status);
    } else {
        ESP_LOGI(TAG, "Switch state updated to %s", on ? "ON" : "OFF");
    }
}

void zigbee_set_on_off(bool on)
{
    ESP_LOGI(TAG, "Scheduling switch state change to %s", on ? "ON" : "OFF");
    
    // Store the pending state
    s_pending_state_value = on;
    
    // Schedule the state change to run in Zigbee task context
    // This avoids FreeRTOS critical section issues
    esp_zb_scheduler_alarm(zigbee_update_state_callback, 0, 10);  // 10ms delay
}

