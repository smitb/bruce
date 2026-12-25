#include "Wifi_Control.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "mdns.h"
#include "Http_Util.h"
#include "Media_Store.h"
#include "Upload_Mode.h"

static const char *TAG = "WIFI_CONTROL";

#define HOSTNAME            "bruce"
#define RETRY_US            (5LL * 1000 * 1000)     // home network away: try again
#define RETRY_AP_US         (60LL * 1000 * 1000)    // same while the own network is up (a try interrupts it)
#define RETRY_AP_BUSY_US    (300LL * 1000 * 1000)   // same while someone uses the own network
#define AP_AFTER_US         (60LL * 1000 * 1000)    // home network away this long: open the own network
#define SHOW_ADDRESS_US     (20LL * 1000 * 1000)    // address on the screen after joining
#define EPOCH_MIN           1750000000              // a clock before mid 2025 is wrong

static wifi_control_callbacks_t s_cb;
static TaskHandle_t s_net_task;

// Network state, written by the Wi-Fi event handler and the network task
static atomic_bool s_connected;     // has an IP address on the home network
static atomic_bool s_connecting;
static atomic_bool s_ap;            // own network is up
static atomic_bool s_restarting;    // new credentials saved: leave Wi-Fi alone until the restart
static atomic_bool s_show_address;
static bool s_have_network;         // credentials saved
static char s_ssid[33];
static char s_ip[16];
static char s_ap_pass[12];

static atomic_bool s_time_set;
static atomic_bool s_time_ntp;      // set by NTP: better than a phone's clock

static atomic_int s_values[WIFI_SET_COUNT];
static atomic_int s_clip;           // playing, 1-based; 0 = idle

/* ---------- state from main.c ---------- */

void control_set_on_off(bool on) {}
void control_set_upload_switch(bool on) {}
void control_set_clip_count(int count) {}
void control_set_led_switch(bool on)        { atomic_store(&s_values[WIFI_SET_LED], on); }
void control_set_mute_switch(bool on)       { atomic_store(&s_values[WIFI_SET_MUTE], on); }
void control_set_volume(int percent)        { atomic_store(&s_values[WIFI_SET_VOLUME], percent); }
void control_set_shuffle_switch(bool on)    { atomic_store(&s_values[WIFI_SET_SHUFFLE], on); }
void control_set_countdown_switch(bool on)  { atomic_store(&s_values[WIFI_SET_COUNTDOWN], on); }
void control_set_rotate_switch(bool on)     { atomic_store(&s_values[WIFI_SET_ROTATE], on); }
void control_set_second_day_switch(bool on) { atomic_store(&s_values[WIFI_SET_SECOND_DAY], on); }
void control_set_timer_switch(bool on)      { atomic_store(&s_values[WIFI_SET_TIMER], on); }
void control_set_clip(int number)           { atomic_store(&s_clip, number); }

void control_set_countdown_hours(int from, int until)
{
    atomic_store(&s_values[WIFI_SET_COUNTDOWN_FROM], from);
    atomic_store(&s_values[WIFI_SET_COUNTDOWN_UNTIL], until);
}

/* ---------- clock ---------- */

bool control_get_local_time(struct tm *out)
{
    if (!atomic_load(&s_time_set)) {
        return false;
    }
    time_t now = time(NULL);
    localtime_r(&now, out);
    return true;
}

static void clock_is_set(void)
{
    atomic_store(&s_time_set, true);
    s_cb.time_set();
    xTaskNotifyGive(s_net_task);   // the screen may change
}

static void ntp_synced(struct timeval *tv)
{
    ESP_LOGI(TAG, "Time set from NTP");
    atomic_store(&s_time_ntp, true);
    clock_is_set();
}

/* ---------- Wi-Fi ---------- */

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *e = data;
        if (atomic_exchange(&s_connected, false)) {
            ESP_LOGW(TAG, "Lost %s (reason %d)", s_ssid, e->reason);
        }
        atomic_store(&s_connecting, false);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = data;
        snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&e->ip_info.ip));
        atomic_store(&s_connecting, false);
        atomic_store(&s_connected, true);
    } else {
        return;
    }
    xTaskNotifyGive(s_net_task);
}

static void own_network_start(void)
{
    wifi_config_t ap = {
        .ap = {
            .ssid = WIFI_AP_SSID,
            .ssid_len = strlen(WIFI_AP_SSID),
            .channel = 6,
            .max_connection = 3,
            .authmode = WIFI_AUTH_WPA2_PSK,
        },
    };
    strlcpy((char *)ap.ap.password, s_ap_pass, sizeof(ap.ap.password));
    // Station too: to keep looking for the home network and to save a new one
    esp_err_t ret = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (ret == ESP_OK) {
        ret = esp_wifi_set_config(WIFI_IF_AP, &ap);
    }
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Own network failed to start: %s", esp_err_to_name(ret));
        return;
    }
    atomic_store(&s_ap, true);
    ESP_LOGI(TAG, "Own network " WIFI_AP_SSID " up, http://192.168.4.1");
}

static void own_network_stop(void)
{
    if (esp_wifi_set_mode(WIFI_MODE_STA) == ESP_OK) {
        atomic_store(&s_ap, false);
        ESP_LOGI(TAG, "Own network off");
    }
}

bool wifi_control_get_screen(wifi_screen_t *out)
{
    memset(out, 0, sizeof(*out));
    if (atomic_load(&s_connected) && atomic_load(&s_show_address)) {
        out->id = 1;
        strcpy(out->title, "CONNECTED");
        snprintf(out->line[0], sizeof(out->line[0]), "http://" HOSTNAME ".local");
        snprintf(out->line[1], sizeof(out->line[1]), "or http://%s", s_ip);
        snprintf(out->line[2], sizeof(out->line[2]), "Wi-Fi: %.32s", s_ssid);
    } else if (atomic_load(&s_ap) && !atomic_load(&s_time_set)) {
        out->id = 2;
        strcpy(out->title, "WI-FI");
        snprintf(out->line[0], sizeof(out->line[0]), "Join Wi-Fi: " WIFI_AP_SSID);
        snprintf(out->line[1], sizeof(out->line[1]), "Password:   %s", s_ap_pass);
        snprintf(out->line[2], sizeof(out->line[2]), "Then open http://192.168.4.1");
    }
    return out->id != 0;
}

/** Keeps the ornament reachable: home network if it can, else its own network. */
static void net_task(void *arg)
{
    int64_t away_since = esp_timer_get_time();
    int64_t last_try = -RETRY_AP_BUSY_US;
    int64_t joined_at = 0;
    bool was_connected = false;
    int screen = 0;
    bool joined_before = false;

    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);   // until start_wifi() is done
    while (1) {
        int64_t now = esp_timer_get_time();
        bool connected = atomic_load(&s_connected);
        if (connected) {
            if (!was_connected) {
                ESP_LOGI(TAG, "Connected to %s, http://" HOSTNAME ".local or http://%s", s_ssid, s_ip);
            }
            if (!joined_before) {   // only once: no light show at night when the router restarts
                joined_before = true;
                joined_at = now;
                atomic_store(&s_show_address, true);
                s_cb.connected();
            }
            if (atomic_load(&s_ap)) {
                own_network_stop();
            }
            if (now - joined_at > SHOW_ADDRESS_US) {
                atomic_store(&s_show_address, false);
            }
            away_since = now;
        } else if (!atomic_load(&s_restarting)) {
            bool ap = atomic_load(&s_ap);
            if (s_have_network && !atomic_load(&s_connecting)) {
                // A try scans all channels, which interrupts the own network
                int64_t interval = RETRY_US;
                if (ap) {
                    wifi_sta_list_t users = {0};
                    esp_wifi_ap_get_sta_list(&users);
                    interval = users.num ? RETRY_AP_BUSY_US : RETRY_AP_US;
                }
                if (now - last_try >= interval) {
                    last_try = now;
                    atomic_store(&s_connecting, true);
                    if (esp_wifi_connect() != ESP_OK) {
                        atomic_store(&s_connecting, false);
                    }
                }
            }
            if (!ap && (!s_have_network || now - away_since > AP_AFTER_US)) {
                own_network_start();
            }
        }
        was_connected = connected;

        wifi_screen_t s;
        wifi_control_get_screen(&s);
        if (s.id != screen) {
            screen = s.id;
            s_cb.screen_changed();
        }
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
    }
}

static esp_err_t start_wifi(void)
{
    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif");
    ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "event loop");
    esp_netif_t *sta_if = esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();
    esp_netif_set_hostname(sta_if, HOSTNAME);
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&cfg), TAG, "Wi-Fi init");
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "Wi-Fi mode");

    wifi_config_t sta = {0};
    esp_wifi_get_config(WIFI_IF_STA, &sta);   // saved by either web page (POST /api/wifi)
    snprintf(s_ssid, sizeof(s_ssid), "%.32s", (char *)sta.sta.ssid);
    s_have_network = s_ssid[0] != 0;
    upload_mode_ap_password(s_ap_pass, sizeof(s_ap_pass));

    // The event handler notifies the task, so the task comes first
    if (xTaskCreate(net_task, "net", 3584, NULL, 4, &s_net_task) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event, NULL);
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "Wi-Fi start");
    // No modem sleep: a sleeping station misses multicast, and then bruce.local is not answered
    esp_wifi_set_ps(WIFI_PS_NONE);
    xTaskNotifyGive(s_net_task);
    return ESP_OK;
}

/* ---------- HTTP API ---------- */

static const struct {
    const char *key;
    bool is_switch;
    int max;
} SETTINGS[WIFI_SET_COUNT] = {
    [WIFI_SET_LED]             = { "led", true, 1 },
    [WIFI_SET_MUTE]            = { "mute", true, 1 },
    [WIFI_SET_SHUFFLE]         = { "shuffle", true, 1 },
    [WIFI_SET_COUNTDOWN]       = { "countdown", true, 1 },
    [WIFI_SET_ROTATE]          = { "rotate", true, 1 },
    [WIFI_SET_SECOND_DAY]      = { "second_day", true, 1 },
    [WIFI_SET_TIMER]           = { "timer", true, 1 },
    [WIFI_SET_VOLUME]          = { "volume", false, 100 },
    [WIFI_SET_COUNTDOWN_FROM]  = { "countdown_from", false, 23 },
    [WIFI_SET_COUNTDOWN_UNTIL] = { "countdown_until", false, 24 },
};

static esp_err_t send_busy(httpd_req_t *req)
{
    return http_send_error(req, "503 Service Unavailable", "Busy, try again");
}

static esp_err_t h_index(httpd_req_t *req)
{
    extern const char start[] asm("_binary_control_html_start");
    extern const char end[] asm("_binary_control_html_end");
    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");   // upload mode has another page here
    return httpd_resp_send(req, start, end - start - 1);
}

static esp_err_t h_state(httpd_req_t *req)
{
    int clip = atomic_load(&s_clip);
    cJSON *j = cJSON_CreateObject();
    cJSON_AddBoolToObject(j, "playing", clip != 0);
    cJSON_AddNumberToObject(j, "clip", clip);
    for (int i = 0; i < WIFI_SET_COUNT; i++) {
        int v = atomic_load(&s_values[i]);
        if (SETTINGS[i].is_switch) {
            cJSON_AddBoolToObject(j, SETTINGS[i].key, v);
        } else {
            cJSON_AddNumberToObject(j, SETTINGS[i].key, v);
        }
    }
    struct tm t;
    char s[20] = "";
    if (control_get_local_time(&t)) {
        strftime(s, sizeof(s), "%Y-%m-%dT%H:%M:%S", &t);
    }
    cJSON_AddStringToObject(j, "time", s);   // local time, "" = clock not set
    bool connected = atomic_load(&s_connected);
    cJSON_AddStringToObject(j, "wifi", connected ? s_ssid : WIFI_AP_SSID);
    cJSON_AddBoolToObject(j, "own_network", !connected);
    cJSON_AddStringToObject(j, "ip", connected ? s_ip : "192.168.4.1");
    cJSON_AddStringToObject(j, "firmware", esp_app_get_description()->version);
    cJSON_AddNumberToObject(j, "heap_free", heap_caps_get_free_size(MALLOC_CAP_DMA));
    return http_send_json(req, j);
}

static esp_err_t h_clips(httpd_req_t *req)
{
    cJSON *j = cJSON_CreateObject();
    cJSON *arr = cJSON_AddArrayToObject(j, "clips");   // position + 1 = clip number
    for (int i = 0; i < media_store_count(); i++) {
        const media_clip_t *c = media_store_get(i);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", c->name);
        cJSON_AddNumberToObject(o, "duration", c->duration_s);
        cJSON_AddItemToArray(arr, o);
    }
    return http_send_json(req, j);
}

/** Body: empty (the ornament picks a clip) or {"clip": N}, 1-based. */
static esp_err_t h_play(httpd_req_t *req)
{
    int n = 0;
    if (req->content_len) {
        char body[64];
        cJSON *j = http_read_body(req, body, sizeof(body)) >= 0 ? cJSON_Parse(body) : NULL;
        const cJSON *c = cJSON_GetObjectItem(j, "clip");
        bool ok = cJSON_IsObject(j) && (!c || (cJSON_IsNumber(c) && c->valueint >= 1));
        n = ok && c ? c->valueint : 0;
        cJSON_Delete(j);
        if (!ok) {
            return http_send_error(req, "400 Bad Request", "Expected {\"clip\": 1...} or no body");
        }
    }
    if (media_store_count() == 0) {
        return http_send_error(req, "409 Conflict", "No clips on the ornament yet");
    }
    if (n > media_store_count()) {
        return http_send_error(req, "404 Not Found", "No such clip");
    }
    return s_cb.play(n - 1) ? http_send_json(req, cJSON_CreateObject()) : send_busy(req);
}

static esp_err_t h_stop(httpd_req_t *req)
{
    return s_cb.stop() ? http_send_json(req, cJSON_CreateObject()) : send_busy(req);
}

/** Body: any of the settings in GET /api/state, e.g. {"volume": 40, "mute": false}. */
static esp_err_t h_settings(httpd_req_t *req)
{
    char body[256];
    int value[WIFI_SET_COUNT];
    int found = 0;
    cJSON *j = http_read_body(req, body, sizeof(body)) >= 0 ? cJSON_Parse(body) : NULL;
    bool ok = cJSON_IsObject(j);
    for (int i = 0; ok && i < WIFI_SET_COUNT; i++) {
        value[i] = -1;
        const cJSON *v = cJSON_GetObjectItem(j, SETTINGS[i].key);
        if (!v) {
            continue;
        }
        found++;
        if (SETTINGS[i].is_switch) {
            ok = cJSON_IsBool(v);
            value[i] = cJSON_IsTrue(v);
        } else {
            ok = cJSON_IsNumber(v) && v->valuedouble >= 0 && v->valuedouble <= SETTINGS[i].max;
            value[i] = v->valueint;
        }
    }
    ok = ok && found == cJSON_GetArraySize(j);   // nothing unknown
    cJSON_Delete(j);
    if (!ok || !found) {
        return http_send_error(req, "400 Bad Request", "Unknown setting or value out of range");
    }
    for (int i = 0; i < WIFI_SET_COUNT; i++) {
        if (value[i] >= 0) {
            if (!s_cb.set(i, value[i])) {
                return send_busy(req);
            }
            atomic_store(&s_values[i], value[i]);
        }
    }
    return h_state(req);
}

/** Body: {"epoch": seconds}. Clock from the phone or laptop, for when there is no internet. */
static esp_err_t h_time(httpd_req_t *req)
{
    char body[64];
    cJSON *j = http_read_body(req, body, sizeof(body)) >= 0 ? cJSON_Parse(body) : NULL;
    const cJSON *e = cJSON_GetObjectItem(j, "epoch");
    double epoch = cJSON_IsNumber(e) ? e->valuedouble : 0;
    cJSON_Delete(j);
    if (!(epoch >= EPOCH_MIN && epoch < 4102444800.0)) {   // until 2100
        return http_send_error(req, "400 Bad Request", "Expected {\"epoch\": seconds since 1970}");
    }
    if (!atomic_load(&s_time_ntp)) {
        struct timeval tv = { .tv_sec = (time_t)epoch };
        settimeofday(&tv, NULL);
        ESP_LOGI(TAG, "Time set from the web page");
        clock_is_set();
    }
    return http_send_json(req, cJSON_CreateObject());
}

static void restart_cb(void *arg)
{
    esp_restart();
}

static esp_err_t h_wifi(httpd_req_t *req)
{
    wifi_config_t sta;
    if (http_read_wifi_config(req, &sta) != ESP_OK) {
        return http_send_error(req, "400 Bad Request", "Expected {\"ssid\": ..., \"password\": ...}");
    }
    atomic_store(&s_restarting, true);
    if (!atomic_load(&s_connected)) {
        esp_wifi_disconnect();   // the config can't change in the middle of a connection attempt
    }
    esp_err_t ret = esp_wifi_set_config(WIFI_IF_STA, &sta);   // stored in NVS by the Wi-Fi driver
    if (ret != ESP_OK) {
        atomic_store(&s_restarting, false);
        return http_send_error(req, "500 Internal Server Error", esp_err_to_name(ret));
    }
    ESP_LOGI(TAG, "Saved Wi-Fi network %.32s; restarting", (char *)sta.sta.ssid);
    firmware_confirm();   // it works, and an unconfirmed one would be rolled back by the restart
    const esp_timer_create_args_t args = { .callback = restart_cb, .name = "restart" };
    esp_timer_handle_t t;
    if (esp_timer_create(&args, &t) == ESP_OK) {
        esp_timer_start_once(t, 1000 * 1000);   // after the response went out
    }
    return http_send_json(req, cJSON_CreateObject());
}

static esp_err_t h_upload(httpd_req_t *req)
{
    return s_cb.upload_mode() ? http_send_json(req, cJSON_CreateObject()) : send_busy(req);
}

/**
 * All POST requests. A browser names the page a request comes from; refuse
 * other sites, so that no web page someone visits can control the ornament.
 * Scripts and home automation send no Origin.
 */
static esp_err_t h_post(httpd_req_t *req)
{
    char origin[80], host[72];
    esp_err_t ret = httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof(origin));
    if (ret != ESP_ERR_NOT_FOUND &&
        (ret != ESP_OK || strncmp(origin, "http://", 7) != 0 ||
         httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host)) != ESP_OK ||
         strcmp(origin + 7, host) != 0)) {
        return http_send_error(req, "403 Forbidden", "Request from another site");
    }
    esp_err_t (*handler)(httpd_req_t *) = req->user_ctx;
    return handler(req);
}

static esp_err_t start_http(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_uri_handlers = 12;
    cfg.stack_size = 6144;
    cfg.max_open_sockets = 5;
    cfg.lru_purge_enable = true;
    httpd_handle_t server;
    ESP_RETURN_ON_ERROR(httpd_start(&server, &cfg), TAG, "web server");
    const httpd_uri_t uris[] = {
        { .uri = "/",             .method = HTTP_GET,  .handler = h_index },
        { .uri = "/api/state",    .method = HTTP_GET,  .handler = h_state },
        { .uri = "/api/clips",    .method = HTTP_GET,  .handler = h_clips },
        { .uri = "/api/play",     .method = HTTP_POST, .handler = h_post, .user_ctx = h_play },
        { .uri = "/api/stop",     .method = HTTP_POST, .handler = h_post, .user_ctx = h_stop },
        { .uri = "/api/settings", .method = HTTP_POST, .handler = h_post, .user_ctx = h_settings },
        { .uri = "/api/time",     .method = HTTP_POST, .handler = h_post, .user_ctx = h_time },
        { .uri = "/api/wifi",     .method = HTTP_POST, .handler = h_post, .user_ctx = h_wifi },
        { .uri = "/api/upload",   .method = HTTP_POST, .handler = h_post, .user_ctx = h_upload },
    };
    for (int i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) {
        ESP_RETURN_ON_ERROR(httpd_register_uri_handler(server, &uris[i]), TAG, "%s", uris[i].uri);
    }
    return ESP_OK;
}

/* ---------- start / reset ---------- */

esp_err_t wifi_control_start(const wifi_control_callbacks_t *callbacks)
{
    s_cb = *callbacks;
    setenv("TZ", CONFIG_BRUCE_TIMEZONE, 1);
    tzset();
    ESP_RETURN_ON_ERROR(start_wifi(), TAG, "Wi-Fi failed to start");

    esp_sntp_config_t ntp = ESP_NETIF_SNTP_DEFAULT_CONFIG(CONFIG_BRUCE_NTP_SERVER);
    ntp.sync_cb = ntp_synced;
    esp_netif_sntp_init(&ntp);   // keeps trying until there is a network

    if (mdns_init() == ESP_OK) {
        mdns_hostname_set(HOSTNAME);
        mdns_instance_name_set("Ode to Bruce");
        mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
    }
    return start_http();
}

void control_factory_reset(void)
{
    atomic_store(&s_restarting, true);
    esp_wifi_restore();   // erases the saved network
    esp_restart();
}
