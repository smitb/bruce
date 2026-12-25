/**
 * @file Zigbee.c
 * @brief Zigbee HA On/Off Light implementation for ESP32-C6
 * 
 * Implements a Zigbee Home Automation On/Off Light device. On/Off changes are
 * passed to the application's callback (main.c starts or stops a clip); the
 * application switches it back OFF via zigbee_set_on_off() when playback ends.
 * 
 * Based on ESP-Zigbee-SDK HA_on_off_light example.
 */

#include "Zigbee.h"

#include <stdatomic.h>
#include <string.h>
#include <sys/time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_check.h"

#include "esp_zigbee_core.h"

static const char *TAG = "ZIGBEE";

// Light state (read from other tasks)
static atomic_bool s_light_on;
static atomic_bool s_zigbee_connected;

// Application callbacks; both run in the Zigbee task and must return quickly.
static zigbee_on_off_callback_t s_on_off_callback = NULL;
static zigbee_status_callback_t s_status_callback = NULL;
static zigbee_upload_callback_t s_upload_callback = NULL;
static zigbee_led_callback_t s_led_callback = NULL;
static zigbee_mute_callback_t s_mute_callback = NULL;
static zigbee_identify_callback_t s_identify_callback = NULL;
static bool s_led_initial = true;     // LED switch state at startup (set before zigbee_start)
static bool s_mute_initial = false;   // mute switch state at startup (set before zigbee_start)
static zigbee_volume_callback_t s_volume_callback = NULL;
static zigbee_clip_callback_t s_clip_callback = NULL;
static zigbee_shuffle_callback_t s_shuffle_callback = NULL;
static float s_volume_initial = 100;  // volume at startup (set before zigbee_start)
static float s_clip_max_initial = ZIGBEE_CLIP_MAX;  // clip count at startup (set before zigbee_start)
static bool s_shuffle_initial = true; // shuffle switch state at startup (set before zigbee_start)
static zigbee_countdown_callback_t s_countdown_callback = NULL;
static zigbee_time_callback_t s_time_callback = NULL;
static bool s_countdown_initial = true;   // countdown switch state at startup (set before zigbee_start)
static zigbee_countdown_hour_callback_t s_countdown_hour_callback = NULL;
static float s_countdown_from_initial = 7;    // countdown hours at startup (set before zigbee_start)
static float s_countdown_until_initial = 23;
static zigbee_rotate_callback_t s_rotate_callback = NULL;
static bool s_rotate_initial = false;     // rotate switch state at startup (set before zigbee_start)
static zigbee_second_day_callback_t s_second_day_callback = NULL;
static bool s_second_day_initial = false; // second Christmas day switch state at startup (set before zigbee_start)

// Time sync with the coordinator (Time cluster client on the light endpoint)
#define TIME_COORDINATOR_ENDPOINT 1
#define TIME_SYNC_INTERVAL_MS (6UL * 60 * 60 * 1000)
#define TIME_RETRY_MS         (60UL * 1000)
#define ZIGBEE_EPOCH_OFFSET   946684800   // 2000-01-01 in Unix time
static atomic_bool s_time_valid;
static atomic_int s_local_offset;         // LocalTime - UTC, seconds
static atomic_bool s_registered;      // endpoints exist: attributes can be set

static void notify_status(zigbee_status_t status)
{
    if (s_status_callback != NULL) {
        s_status_callback(status);
    }
}

/** esp_zb_scheduler_alarm() wrapper with the callback signature it expects. */
static void start_commissioning(uint8_t mode)
{
    esp_zb_bdb_start_top_level_commissioning(mode);
}

/** Identify started (identify_on != 0) or ended on an endpoint. */
static void identify_notify(uint8_t identify_on)
{
    ESP_LOGI(TAG, "Identify %s", identify_on ? "start" : "stop");
    if (s_identify_callback != NULL) {
        s_identify_callback(identify_on != 0);
    }
}

/**
 * @brief Handle on/off state change
 * 
 * Updates internal state and invokes callback (for video playback).
 * LED control is handled by the callback (main.c), not here.
 */
static void light_driver_set_power(bool on)
{
    atomic_store(&s_light_on, on);
    ESP_LOGI(TAG, "Switch state: %s", on ? "ON" : "OFF");
    
    // Invoke the registered callback (e.g., for video playback)
    if (s_on_off_callback != NULL) {
        s_on_off_callback(on);
    }
}

/**
 * Ask the coordinator for Time and LocalTime (Zigbee task only), and schedule
 * the next request: soon while there was no answer yet, else in 6 hours.
 */
static void request_time(uint8_t unused)
{
    uint16_t attrs[] = { ESP_ZB_ZCL_ATTR_TIME_TIME_ID, ESP_ZB_ZCL_ATTR_TIME_LOCAL_TIME_ID };
    esp_zb_zcl_read_attr_cmd_t req = {
        .zcl_basic_cmd = {
            .dst_addr_u.addr_short = 0x0000,   // coordinator
            .dst_endpoint = TIME_COORDINATOR_ENDPOINT,
            .src_endpoint = ZIGBEE_HA_LIGHT_ENDPOINT,
        },
        .address_mode = ESP_ZB_APS_ADDR_MODE_16_ENDP_PRESENT,
        .clusterID = ESP_ZB_ZCL_CLUSTER_ID_TIME,
        .direction = ESP_ZB_ZCL_CMD_DIRECTION_TO_SRV,
        .attr_number = sizeof(attrs) / sizeof(attrs[0]),
        .attr_field = attrs,
    };
    esp_zb_zcl_read_attr_cmd_req(&req);
    esp_zb_scheduler_alarm_cancel(request_time, 0);
    esp_zb_scheduler_alarm(request_time, 0,
                           atomic_load(&s_time_valid) ? TIME_SYNC_INTERVAL_MS : TIME_RETRY_MS);
}

/** Read Attributes response from the coordinator's Time cluster: set the clock. */
static void handle_time_response(const esp_zb_zcl_cmd_read_attr_resp_message_t *msg)
{
    if (msg->info.cluster != ESP_ZB_ZCL_CLUSTER_ID_TIME) {
        return;
    }
    bool have_utc = false, have_local = false;
    uint32_t utc = 0, local = 0;
    for (esp_zb_zcl_read_attr_resp_variable_t *v = msg->variables; v; v = v->next) {
        if (v->status != ESP_ZB_ZCL_STATUS_SUCCESS || !v->attribute.data.value ||
            v->attribute.data.size < sizeof(uint32_t)) {
            continue;
        }
        uint32_t value;
        memcpy(&value, v->attribute.data.value, sizeof(value));
        if (value == 0 || value == 0xFFFFFFFF) {
            continue;   // not set / invalid
        }
        if (v->attribute.id == ESP_ZB_ZCL_ATTR_TIME_TIME_ID) {
            utc = value;
            have_utc = true;
        } else if (v->attribute.id == ESP_ZB_ZCL_ATTR_TIME_LOCAL_TIME_ID) {
            local = value;
            have_local = true;
        }
    }
    if (!have_utc) {
        ESP_LOGW(TAG, "Coordinator sent no valid time");
        return;
    }
    struct timeval tv = { .tv_sec = (time_t)utc + ZIGBEE_EPOCH_OFFSET };
    settimeofday(&tv, NULL);
    atomic_store(&s_local_offset, have_local ? (int32_t)(local - utc) : 0);
    bool first = !atomic_exchange(&s_time_valid, true);
    if (first) {
        // Was retrying every minute: switch to the long interval
        esp_zb_scheduler_alarm_cancel(request_time, 0);
        esp_zb_scheduler_alarm(request_time, 0, TIME_SYNC_INTERVAL_MS);
    }
    ESP_LOGI(TAG, "Time set from coordinator (local offset %+d min)", atomic_load(&s_local_offset) / 60);
    if (s_time_callback != NULL) {
        s_time_callback();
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
    } else if (message->info.dst_endpoint == ZIGBEE_UPLOAD_ENDPOINT &&
               message->info.cluster == ESP_ZB_ZCL_CLUSTER_ID_ON_OFF &&
               message->attribute.id == ESP_ZB_ZCL_ATTR_ON_OFF_ON_OFF_ID &&
               message->attribute.data.type == ESP_ZB_ZCL_ATTR_TYPE_BOOL &&
               message->attribute.data.value && *(bool *)message->attribute.data.value) {
        ESP_LOGI(TAG, "Upload mode switch ON");
        if (s_upload_callback != NULL) {
            s_upload_callback();
        }
    } else if (message->info.dst_endpoint == ZIGBEE_LED_ENDPOINT &&
               message->info.cluster == ESP_ZB_ZCL_CLUSTER_ID_ON_OFF &&
               message->attribute.id == ESP_ZB_ZCL_ATTR_ON_OFF_ON_OFF_ID &&
               message->attribute.data.type == ESP_ZB_ZCL_ATTR_TYPE_BOOL &&
               message->attribute.data.value) {
        bool on = *(bool *)message->attribute.data.value;
        ESP_LOGI(TAG, "LED switch %s", on ? "ON" : "OFF");
        if (s_led_callback != NULL) {
            s_led_callback(on);
        }
    } else if (message->info.dst_endpoint == ZIGBEE_MUTE_ENDPOINT &&
               message->info.cluster == ESP_ZB_ZCL_CLUSTER_ID_ON_OFF &&
               message->attribute.id == ESP_ZB_ZCL_ATTR_ON_OFF_ON_OFF_ID &&
               message->attribute.data.type == ESP_ZB_ZCL_ATTR_TYPE_BOOL &&
               message->attribute.data.value) {
        bool on = *(bool *)message->attribute.data.value;
        ESP_LOGI(TAG, "Mute switch %s", on ? "ON" : "OFF");
        if (s_mute_callback != NULL) {
            s_mute_callback(on);
        }
    } else if (message->info.dst_endpoint == ZIGBEE_SHUFFLE_ENDPOINT &&
               message->info.cluster == ESP_ZB_ZCL_CLUSTER_ID_ON_OFF &&
               message->attribute.id == ESP_ZB_ZCL_ATTR_ON_OFF_ON_OFF_ID &&
               message->attribute.data.type == ESP_ZB_ZCL_ATTR_TYPE_BOOL &&
               message->attribute.data.value) {
        bool on = *(bool *)message->attribute.data.value;
        ESP_LOGI(TAG, "Shuffle switch %s", on ? "ON" : "OFF");
        if (s_shuffle_callback != NULL) {
            s_shuffle_callback(on);
        }
    } else if ((message->info.dst_endpoint == ZIGBEE_VOLUME_ENDPOINT ||
                message->info.dst_endpoint == ZIGBEE_CLIP_ENDPOINT ||
                message->info.dst_endpoint == ZIGBEE_COUNTDOWN_FROM_ENDPOINT ||
                message->info.dst_endpoint == ZIGBEE_COUNTDOWN_UNTIL_ENDPOINT) &&
               message->info.cluster == ESP_ZB_ZCL_CLUSTER_ID_ANALOG_OUTPUT &&
               message->attribute.id == ESP_ZB_ZCL_ATTR_ANALOG_OUTPUT_PRESENT_VALUE_ID &&
               message->attribute.data.type == ESP_ZB_ZCL_ATTR_TYPE_SINGLE &&
               message->attribute.data.value) {
        float v = *(float *)message->attribute.data.value;
        int n = (int)(v + 0.5f);
        if (message->info.dst_endpoint == ZIGBEE_VOLUME_ENDPOINT) {
            n = n < 0 ? 0 : n > 100 ? 100 : n;
            ESP_LOGI(TAG, "Volume set to %d %%", n);
            if (s_volume_callback != NULL) {
                s_volume_callback(n);
            }
        } else if (message->info.dst_endpoint == ZIGBEE_CLIP_ENDPOINT) {
            n = n < 0 ? 0 : n;
            ESP_LOGI(TAG, "Clip %d requested%s", n, n ? "" : " (stop)");
            if (s_clip_callback != NULL) {
                s_clip_callback(n);
            }
        } else {
            bool until = message->info.dst_endpoint == ZIGBEE_COUNTDOWN_UNTIL_ENDPOINT;
            int max = until ? 24 : 23;
            n = n < 0 ? 0 : n > max ? max : n;
            ESP_LOGI(TAG, "Countdown %s hour set to %d", until ? "until" : "from", n);
            if (s_countdown_hour_callback != NULL) {
                s_countdown_hour_callback(until, n);
            }
        }
    } else if (message->info.dst_endpoint == ZIGBEE_COUNTDOWN_ENDPOINT &&
               message->info.cluster == ESP_ZB_ZCL_CLUSTER_ID_ON_OFF &&
               message->attribute.id == ESP_ZB_ZCL_ATTR_ON_OFF_ON_OFF_ID &&
               message->attribute.data.type == ESP_ZB_ZCL_ATTR_TYPE_BOOL &&
               message->attribute.data.value) {
        bool on = *(bool *)message->attribute.data.value;
        ESP_LOGI(TAG, "Countdown switch %s", on ? "ON" : "OFF");
        if (s_countdown_callback != NULL) {
            s_countdown_callback(on);
        }
    } else if (message->info.dst_endpoint == ZIGBEE_ROTATE_ENDPOINT &&
               message->info.cluster == ESP_ZB_ZCL_CLUSTER_ID_ON_OFF &&
               message->attribute.id == ESP_ZB_ZCL_ATTR_ON_OFF_ON_OFF_ID &&
               message->attribute.data.type == ESP_ZB_ZCL_ATTR_TYPE_BOOL &&
               message->attribute.data.value) {
        bool on = *(bool *)message->attribute.data.value;
        ESP_LOGI(TAG, "Rotate switch %s", on ? "ON" : "OFF");
        if (s_rotate_callback != NULL) {
            s_rotate_callback(on);
        }
    } else if (message->info.dst_endpoint == ZIGBEE_SECOND_DAY_ENDPOINT &&
               message->info.cluster == ESP_ZB_ZCL_CLUSTER_ID_ON_OFF &&
               message->attribute.id == ESP_ZB_ZCL_ATTR_ON_OFF_ON_OFF_ID &&
               message->attribute.data.type == ESP_ZB_ZCL_ATTR_TYPE_BOOL &&
               message->attribute.data.value) {
        bool on = *(bool *)message->attribute.data.value;
        ESP_LOGI(TAG, "Second Christmas day switch %s", on ? "ON" : "OFF");
        if (s_second_day_callback != NULL) {
            s_second_day_callback(on);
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
        case ESP_ZB_CORE_CMD_READ_ATTR_RESP_CB_ID:
            handle_time_response((const esp_zb_zcl_cmd_read_attr_resp_message_t *)message);
            break;
        case ESP_ZB_CORE_CMD_DEFAULT_RESP_CB_ID:
            break;   // e.g. the coordinator's answer to a report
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
                    atomic_store(&s_zigbee_connected, true);
                    request_time(0);
                    notify_status(ZIGBEE_STATUS_REJOINED);
                }
            } else {
                ESP_LOGW(TAG, "Failed to initialize Zigbee stack (status: %s)", esp_err_to_name(err_status));
                // Retry later without blocking the Zigbee task
                esp_zb_scheduler_alarm(start_commissioning, ESP_ZB_BDB_MODE_INITIALIZATION, 1000);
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
                atomic_store(&s_zigbee_connected, true);
                request_time(0);
                notify_status(ZIGBEE_STATUS_JOINED);
            } else {
                ESP_LOGI(TAG, "Network steering was not successful (status: %s)", esp_err_to_name(err_status));
                // Retry steering
                esp_zb_scheduler_alarm(start_commissioning, ESP_ZB_BDB_MODE_NETWORK_STEERING, 1000);
            }
            break;

        case ESP_ZB_ZDO_SIGNAL_LEAVE:
            ESP_LOGI(TAG, "Left network");
            atomic_store(&s_zigbee_connected, false);
            notify_status(ZIGBEE_STATUS_LEFT);
            break;

        default:
            ESP_LOGI(TAG, "ZDO signal: %s (0x%x), status: %s",
                     esp_zb_zdo_signal_to_string(sig_type), sig_type,
                     esp_err_to_name(err_status));
            break;
    }
}

/** Add the Basic and Identify clusters every endpoint has. */
static void add_basic_clusters(esp_zb_cluster_list_t *cluster_list)
{

    // Basic cluster (mandatory for all devices)
    esp_zb_basic_cluster_cfg_t basic_cfg = {
        .zcl_version = ESP_ZB_ZCL_BASIC_ZCL_VERSION_DEFAULT_VALUE,
        .power_source = ESP_ZB_ZCL_BASIC_POWER_SOURCE_DEFAULT_VALUE,
    };
    esp_zb_attribute_list_t *basic_cluster = esp_zb_basic_cluster_create(&basic_cfg);
    
    // Add manufacturer name and model identifier
    // ZCL strings need length prefix: first byte is string length, followed by characters
    static char manufacturer[] = {8, 'N', 'a', 'k', 'a', 't', 'o', 'm', 'i'};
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
}

/**
 * @brief Create the Zigbee cluster list for an on/off endpoint (Basic, Identify, On/Off)
 *
 * Used for the light (play) and the upload mode, LED, mute and shuffle switches.
 */
static esp_zb_cluster_list_t *create_on_off_clusters(bool on)
{
    esp_zb_cluster_list_t *cluster_list = esp_zb_zcl_cluster_list_create();
    add_basic_clusters(cluster_list);

    // On/Off cluster (the main cluster for controlling the light)
    esp_zb_on_off_cluster_cfg_t on_off_cfg = {
        .on_off = on,
    };
    esp_zb_attribute_list_t *on_off_cluster = esp_zb_on_off_cluster_create(&on_off_cfg);
    ESP_ERROR_CHECK(esp_zb_cluster_list_add_on_off_cluster(cluster_list, on_off_cluster, ESP_ZB_ZCL_CLUSTER_SERVER_ROLE));

    return cluster_list;
}

/**
 * @brief Create the cluster list for a number endpoint (Basic, Identify, Analog Output)
 *
 * @param desc ZCL string (length byte first); must stay valid (static).
 */
static esp_zb_cluster_list_t *create_analog_output_clusters(float value, float min, float max, char *desc)
{
    esp_zb_cluster_list_t *cluster_list = esp_zb_zcl_cluster_list_create();
    add_basic_clusters(cluster_list);

    esp_zb_analog_output_cluster_cfg_t cfg = {
        .out_of_service = false,
        .present_value = value,
        .status_flags = ESP_ZB_ZCL_ANALOG_OUTPUT_STATUS_FLAG_NORMAL,
    };
    esp_zb_attribute_list_t *analog = esp_zb_analog_output_cluster_create(&cfg);
    esp_zb_analog_output_cluster_add_attr(analog, ESP_ZB_ZCL_ATTR_ANALOG_OUTPUT_MIN_PRESENT_VALUE_ID, &min);
    esp_zb_analog_output_cluster_add_attr(analog, ESP_ZB_ZCL_ATTR_ANALOG_OUTPUT_MAX_PRESENT_VALUE_ID, &max);
    esp_zb_analog_output_cluster_add_attr(analog, ESP_ZB_ZCL_ATTR_ANALOG_OUTPUT_DESCRIPTION_ID, desc);
    ESP_ERROR_CHECK(esp_zb_cluster_list_add_analog_output_cluster(cluster_list, analog, ESP_ZB_ZCL_CLUSTER_SERVER_ROLE));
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

    // Endpoint 10: the light (ON plays a clip)
    esp_zb_endpoint_config_t light_config = {
        .endpoint = ZIGBEE_HA_LIGHT_ENDPOINT,
        .app_profile_id = ESP_ZB_AF_HA_PROFILE_ID,
        .app_device_id = ESP_ZB_HA_ON_OFF_LIGHT_DEVICE_ID,
        .app_device_version = 0,
    };
    esp_zb_cluster_list_t *light_clusters = create_on_off_clusters(false);
    // Time client: the clock (for the idle-screen countdown) comes from the coordinator
    esp_zb_time_cluster_cfg_t time_cfg = { 0 };
    ESP_ERROR_CHECK(esp_zb_cluster_list_add_time_cluster(light_clusters, esp_zb_time_cluster_create(&time_cfg),
                                                         ESP_ZB_ZCL_CLUSTER_CLIENT_ROLE));
    esp_zb_ep_list_add_ep(ep_list, light_clusters, light_config);

    // Endpoint 11: upload mode switch (ON restarts into Wi-Fi upload mode)
    esp_zb_endpoint_config_t upload_config = {
        .endpoint = ZIGBEE_UPLOAD_ENDPOINT,
        .app_profile_id = ESP_ZB_AF_HA_PROFILE_ID,
        .app_device_id = ESP_ZB_HA_ON_OFF_OUTPUT_DEVICE_ID,
        .app_device_version = 0,
    };
    esp_zb_ep_list_add_ep(ep_list, create_on_off_clusters(false), upload_config);

    // Endpoint 12: LED switch (colour cycle during playback), starts in the saved state
    esp_zb_endpoint_config_t led_config = {
        .endpoint = ZIGBEE_LED_ENDPOINT,
        .app_profile_id = ESP_ZB_AF_HA_PROFILE_ID,
        .app_device_id = ESP_ZB_HA_ON_OFF_OUTPUT_DEVICE_ID,
        .app_device_version = 0,
    };
    esp_zb_ep_list_add_ep(ep_list, create_on_off_clusters(s_led_initial), led_config);

    // Endpoint 13: mute switch (ON = muted), starts in the saved state
    esp_zb_endpoint_config_t mute_config = {
        .endpoint = ZIGBEE_MUTE_ENDPOINT,
        .app_profile_id = ESP_ZB_AF_HA_PROFILE_ID,
        .app_device_id = ESP_ZB_HA_ON_OFF_OUTPUT_DEVICE_ID,
        .app_device_version = 0,
    };
    esp_zb_ep_list_add_ep(ep_list, create_on_off_clusters(s_mute_initial), mute_config);

    // Endpoint 14: volume 0-100 %, starts at the saved value
    static char volume_desc[] = {6, 'V', 'o', 'l', 'u', 'm', 'e'};
    esp_zb_endpoint_config_t volume_config = {
        .endpoint = ZIGBEE_VOLUME_ENDPOINT,
        .app_profile_id = ESP_ZB_AF_HA_PROFILE_ID,
        .app_device_id = ESP_ZB_HA_CUSTOM_ATTR_DEVICE_ID,
        .app_device_version = 0,
    };
    esp_zb_ep_list_add_ep(ep_list, create_analog_output_clusters(s_volume_initial, 0, 100, volume_desc),
                          volume_config);

    // Endpoint 15: clip number (write N to play clip N, 0 stops; 0 = idle)
    static char clip_desc[] = {4, 'C', 'l', 'i', 'p'};
    esp_zb_endpoint_config_t clip_config = {
        .endpoint = ZIGBEE_CLIP_ENDPOINT,
        .app_profile_id = ESP_ZB_AF_HA_PROFILE_ID,
        .app_device_id = ESP_ZB_HA_CUSTOM_ATTR_DEVICE_ID,
        .app_device_version = 0,
    };
    esp_zb_ep_list_add_ep(ep_list, create_analog_output_clusters(0, 0, s_clip_max_initial, clip_desc), clip_config);

    // Endpoint 16: shuffle switch (ON = random), starts in the saved state
    esp_zb_endpoint_config_t shuffle_config = {
        .endpoint = ZIGBEE_SHUFFLE_ENDPOINT,
        .app_profile_id = ESP_ZB_AF_HA_PROFILE_ID,
        .app_device_id = ESP_ZB_HA_ON_OFF_OUTPUT_DEVICE_ID,
        .app_device_version = 0,
    };
    esp_zb_ep_list_add_ep(ep_list, create_on_off_clusters(s_shuffle_initial), shuffle_config);

    // Endpoint 17: countdown switch (idle screen), starts in the saved state
    esp_zb_endpoint_config_t countdown_config = {
        .endpoint = ZIGBEE_COUNTDOWN_ENDPOINT,
        .app_profile_id = ESP_ZB_AF_HA_PROFILE_ID,
        .app_device_id = ESP_ZB_HA_ON_OFF_OUTPUT_DEVICE_ID,
        .app_device_version = 0,
    };
    esp_zb_ep_list_add_ep(ep_list, create_on_off_clusters(s_countdown_initial), countdown_config);

    // Endpoints 18 and 19: countdown hours (from 0-23, until 0-24), start at the saved values
    static char from_desc[] = {14, 'C', 'o', 'u', 'n', 't', 'd', 'o', 'w', 'n', ' ', 'f', 'r', 'o', 'm'};
    static char until_desc[] = {15, 'C', 'o', 'u', 'n', 't', 'd', 'o', 'w', 'n', ' ', 'u', 'n', 't', 'i', 'l'};
    esp_zb_endpoint_config_t from_config = {
        .endpoint = ZIGBEE_COUNTDOWN_FROM_ENDPOINT,
        .app_profile_id = ESP_ZB_AF_HA_PROFILE_ID,
        .app_device_id = ESP_ZB_HA_CUSTOM_ATTR_DEVICE_ID,
        .app_device_version = 0,
    };
    esp_zb_ep_list_add_ep(ep_list, create_analog_output_clusters(s_countdown_from_initial, 0, 23, from_desc),
                          from_config);
    esp_zb_endpoint_config_t until_config = from_config;
    until_config.endpoint = ZIGBEE_COUNTDOWN_UNTIL_ENDPOINT;
    esp_zb_ep_list_add_ep(ep_list, create_analog_output_clusters(s_countdown_until_initial, 0, 24, until_desc),
                          until_config);

    // Endpoint 20: rotate switch (picture upside down), starts in the saved state
    esp_zb_endpoint_config_t rotate_config = countdown_config;
    rotate_config.endpoint = ZIGBEE_ROTATE_ENDPOINT;
    esp_zb_ep_list_add_ep(ep_list, create_on_off_clusters(s_rotate_initial), rotate_config);

    // Endpoint 21: second Christmas day switch (animation on 26 December too), starts in the saved state
    esp_zb_endpoint_config_t second_day_config = countdown_config;
    second_day_config.endpoint = ZIGBEE_SECOND_DAY_ENDPOINT;
    esp_zb_ep_list_add_ep(ep_list, create_on_off_clusters(s_second_day_initial), second_day_config);

    // Register the device
    esp_zb_device_register(ep_list);
    atomic_store(&s_registered, true);
    // The clip count may have arrived while the endpoints were being created
    zigbee_set_clip_count((int)s_clip_max_initial);

    // Register the action handler callback
    esp_zb_core_action_handler_register(zb_action_handler);

    // Identify on any endpoint makes the LED blink
    const uint8_t endpoints[] = { ZIGBEE_HA_LIGHT_ENDPOINT, ZIGBEE_UPLOAD_ENDPOINT,
                                  ZIGBEE_LED_ENDPOINT, ZIGBEE_MUTE_ENDPOINT, ZIGBEE_VOLUME_ENDPOINT,
                                  ZIGBEE_CLIP_ENDPOINT, ZIGBEE_SHUFFLE_ENDPOINT, ZIGBEE_COUNTDOWN_ENDPOINT,
                                  ZIGBEE_COUNTDOWN_FROM_ENDPOINT, ZIGBEE_COUNTDOWN_UNTIL_ENDPOINT,
                                  ZIGBEE_ROTATE_ENDPOINT, ZIGBEE_SECOND_DAY_ENDPOINT };
    for (int i = 0; i < sizeof(endpoints); i++) {
        esp_zb_identify_notify_handler_register(endpoints[i], identify_notify);
    }

    // Scan all Zigbee channels (11-26)
    esp_zb_set_primary_network_channel_set(ESP_ZB_TRANSCEIVER_ALL_CHANNELS_MASK);

    ESP_LOGI(TAG, "Zigbee stack configured, starting...");

    // Start Zigbee stack main loop (this never returns)
    ESP_ERROR_CHECK(esp_zb_start(false));
    esp_zb_stack_main_loop();
}

esp_err_t zigbee_init(void)
{
    ESP_LOGI(TAG, "Initializing Zigbee...");

    // NVS is initialised by app_main (also needed in upload mode).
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
    return atomic_load(&s_zigbee_connected);
}

bool zigbee_light_get_state(void)
{
    return atomic_load(&s_light_on);
}

void zigbee_factory_reset(void)
{
    ESP_LOGW(TAG, "Factory reset requested");
    esp_zb_lock_acquire(portMAX_DELAY);
    esp_zb_factory_reset();   // erases zb_storage and restarts
    esp_zb_lock_release();
}

void zigbee_register_on_off_callback(zigbee_on_off_callback_t callback)
{
    s_on_off_callback = callback;
    ESP_LOGI(TAG, "On/Off callback %s", callback ? "registered" : "unregistered");
}

void zigbee_register_upload_callback(zigbee_upload_callback_t callback)
{
    s_upload_callback = callback;
}

void zigbee_register_led_callback(zigbee_led_callback_t callback)
{
    s_led_callback = callback;
}

void zigbee_register_mute_callback(zigbee_mute_callback_t callback)
{
    s_mute_callback = callback;
}

void zigbee_register_volume_callback(zigbee_volume_callback_t callback)
{
    s_volume_callback = callback;
}

void zigbee_register_clip_callback(zigbee_clip_callback_t callback)
{
    s_clip_callback = callback;
}

void zigbee_register_shuffle_callback(zigbee_shuffle_callback_t callback)
{
    s_shuffle_callback = callback;
}

void zigbee_register_identify_callback(zigbee_identify_callback_t callback)
{
    s_identify_callback = callback;
}

void zigbee_register_countdown_callback(zigbee_countdown_callback_t callback)
{
    s_countdown_callback = callback;
}

void zigbee_register_countdown_hour_callback(zigbee_countdown_hour_callback_t callback)
{
    s_countdown_hour_callback = callback;
}

void zigbee_register_rotate_callback(zigbee_rotate_callback_t callback)
{
    s_rotate_callback = callback;
}

void zigbee_register_second_day_callback(zigbee_second_day_callback_t callback)
{
    s_second_day_callback = callback;
}

void zigbee_register_time_callback(zigbee_time_callback_t callback)
{
    s_time_callback = callback;
}

bool zigbee_get_local_time(time_t *out)
{
    if (!atomic_load(&s_time_valid)) {
        return false;
    }
    *out = time(NULL) + atomic_load(&s_local_offset);
    return true;
}

void zigbee_register_status_callback(zigbee_status_callback_t callback)
{
    s_status_callback = callback;
}

/** Set a server attribute from an application task (reported if the coordinator configured reporting). */
static bool set_attr(uint8_t endpoint, uint16_t cluster, uint16_t attr, void *value)
{
    // Called from application tasks: the stack must be locked for any esp_zb_* call.
    if (!esp_zb_lock_acquire(pdMS_TO_TICKS(1000))) {
        ESP_LOGW(TAG, "Zigbee stack busy, attribute of endpoint %u not updated", endpoint);
        return false;
    }
    esp_zb_zcl_status_t status = esp_zb_zcl_set_attribute_val(endpoint, cluster, ESP_ZB_ZCL_CLUSTER_SERVER_ROLE,
                                                              attr, value, false);
    esp_zb_lock_release();
    if (status != ESP_ZB_ZCL_STATUS_SUCCESS) {
        ESP_LOGW(TAG, "Failed to update attribute 0x%x of endpoint %u: %d", attr, endpoint, status);
        return false;
    }
    return true;
}

static void set_on_off_attr(uint8_t endpoint, bool on)
{
    if (set_attr(endpoint, ESP_ZB_ZCL_CLUSTER_ID_ON_OFF, ESP_ZB_ZCL_ATTR_ON_OFF_ON_OFF_ID, &on)) {
        ESP_LOGI(TAG, "Endpoint %u set to %s", endpoint, on ? "ON" : "OFF");
    }
}

static void set_present_value(uint8_t endpoint, float value)
{
    if (set_attr(endpoint, ESP_ZB_ZCL_CLUSTER_ID_ANALOG_OUTPUT, ESP_ZB_ZCL_ATTR_ANALOG_OUTPUT_PRESENT_VALUE_ID,
                 &value)) {
        ESP_LOGI(TAG, "Endpoint %u set to %.0f", endpoint, value);
    }
}

void zigbee_set_on_off(bool on)
{
    atomic_store(&s_light_on, on);
    set_on_off_attr(ZIGBEE_HA_LIGHT_ENDPOINT, on);
}

void zigbee_set_upload_switch(bool on)
{
    set_on_off_attr(ZIGBEE_UPLOAD_ENDPOINT, on);
}

void zigbee_set_led_switch(bool on)
{
    if (!atomic_load(&s_registered)) {
        s_led_initial = on;   // endpoint not created yet: start with this state
        return;
    }
    set_on_off_attr(ZIGBEE_LED_ENDPOINT, on);
}

void zigbee_set_mute_switch(bool on)
{
    if (!atomic_load(&s_registered)) {
        s_mute_initial = on;   // endpoint not created yet: start with this state
        return;
    }
    set_on_off_attr(ZIGBEE_MUTE_ENDPOINT, on);
}

void zigbee_set_volume(int percent)
{
    if (!atomic_load(&s_registered)) {
        s_volume_initial = percent;   // endpoint not created yet: start with this value
        return;
    }
    set_present_value(ZIGBEE_VOLUME_ENDPOINT, percent);
}

void zigbee_set_clip(int number)
{
    if (atomic_load(&s_registered)) {
        set_present_value(ZIGBEE_CLIP_ENDPOINT, number);
    }
}

void zigbee_set_clip_count(int count)
{
    float max = count < 0 ? 0 : count > ZIGBEE_CLIP_MAX ? ZIGBEE_CLIP_MAX : count;
    s_clip_max_initial = max;   // used when the endpoint is created
    if (atomic_load(&s_registered) && set_attr(ZIGBEE_CLIP_ENDPOINT, ESP_ZB_ZCL_CLUSTER_ID_ANALOG_OUTPUT,
                 ESP_ZB_ZCL_ATTR_ANALOG_OUTPUT_MAX_PRESENT_VALUE_ID, &max)) {
        ESP_LOGI(TAG, "Clip number max set to %.0f", max);
    }
}

void zigbee_set_shuffle_switch(bool on)
{
    if (!atomic_load(&s_registered)) {
        s_shuffle_initial = on;   // endpoint not created yet: start with this state
        return;
    }
    set_on_off_attr(ZIGBEE_SHUFFLE_ENDPOINT, on);
}

void zigbee_set_countdown_switch(bool on)
{
    if (!atomic_load(&s_registered)) {
        s_countdown_initial = on;   // endpoint not created yet: start with this state
        return;
    }
    set_on_off_attr(ZIGBEE_COUNTDOWN_ENDPOINT, on);
}

void zigbee_set_countdown_hours(int from, int until)
{
    if (!atomic_load(&s_registered)) {
        s_countdown_from_initial = from;   // endpoints not created yet: start with these values
        s_countdown_until_initial = until;
        return;
    }
    set_present_value(ZIGBEE_COUNTDOWN_FROM_ENDPOINT, from);
    set_present_value(ZIGBEE_COUNTDOWN_UNTIL_ENDPOINT, until);
}

void zigbee_set_rotate_switch(bool on)
{
    if (!atomic_load(&s_registered)) {
        s_rotate_initial = on;   // endpoint not created yet: start with this state
        return;
    }
    set_on_off_attr(ZIGBEE_ROTATE_ENDPOINT, on);
}

void zigbee_set_second_day_switch(bool on)
{
    if (!atomic_load(&s_registered)) {
        s_second_day_initial = on;   // endpoint not created yet: start with this state
        return;
    }
    set_on_off_attr(ZIGBEE_SECOND_DAY_ENDPOINT, on);
}
