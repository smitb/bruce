#include "Upload_Mode.h"
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/param.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_rom_crc.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "mdns.h"
#include "nvs.h"
#include "Clip_Library.h"
#include "LCD_Text.h"
#include "Media_Store.h"
#include "RGB.h"
#include "SD_SPI.h"

static const char *TAG = "UPLOAD_MODE";

#define NVS_NAMESPACE     "bruce"
#define NVS_KEY_UPLOAD    "upload"     // 1 = boot into upload mode
#define NVS_KEY_LEFT      "after_up"   // 1 = previous boot left upload mode
#define AP_SSID           "Bruce-Upload"
#define HOSTNAME          "bruce"
#define STA_TIMEOUT_MS    15000
#define IDLE_TIMEOUT_US   (10LL * 60 * 1000000)
#define CHUNK             4096

/* ---------- boot flag ---------- */

static uint8_t nvs_get_flag(const char *key)
{
    nvs_handle_t h;
    uint8_t v = 0;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, key, &v);
        nvs_close(h);
    }
    return v;
}

static void nvs_set_flag(const char *key, uint8_t v)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, key, v);
        nvs_commit(h);
        nvs_close(h);
    }
}

bool upload_mode_requested(void)
{
    return nvs_get_flag(NVS_KEY_UPLOAD) == 1;
}

bool upload_mode_just_left(void)
{
    bool left = nvs_get_flag(NVS_KEY_LEFT) == 1;
    if (left) {
        nvs_set_flag(NVS_KEY_LEFT, 0);
    }
    return left;
}

void firmware_confirm(void)
{
    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
        state == ESP_OTA_IMG_PENDING_VERIFY) {
        ESP_LOGI(TAG, "New firmware %s works; keeping it", esp_app_get_description()->version);
        esp_ota_mark_app_valid_cancel_rollback();
    }
}

void upload_mode_request_restart(void)
{
    ESP_LOGI(TAG, "Restarting into upload mode");
    firmware_confirm();   // asked for on purpose, so this firmware works; don't roll back
    nvs_set_flag(NVS_KEY_UPLOAD, 1);
    esp_restart();
}

void upload_mode_exit_restart(void)
{
    ESP_LOGI(TAG, "Leaving upload mode");
    nvs_set_flag(NVS_KEY_UPLOAD, 0);
    nvs_set_flag(NVS_KEY_LEFT, 1);
    esp_restart();
}

static void restart_cb(void *arg)
{
    esp_restart();
}

/** Restart in ~1 s (after the HTTP response went out); @p stay keeps upload mode. */
static void restart_soon(bool stay)
{
    if (!stay) {
        nvs_set_flag(NVS_KEY_UPLOAD, 0);
        nvs_set_flag(NVS_KEY_LEFT, 1);
    }
    const esp_timer_create_args_t args = { .callback = restart_cb, .name = "restart" };
    esp_timer_handle_t t;
    if (esp_timer_create(&args, &t) == ESP_OK) {
        esp_timer_start_once(t, 1000 * 1000);
    }
}

/* ---------- state + screen ---------- */

typedef enum { ST_IDLE, ST_UPLOADING, ST_ACTIVATING, ST_DONE, ST_ERROR } state_t;
static const char *const STATE_NAMES[] = { "idle", "uploading", "activating", "done", "error" };

static SemaphoreHandle_t s_ui_lock;
static SemaphoreHandle_t s_lib_lock;   // SD library: uploads, deletes, activation
static char s_line[3][41];             // how to reach the page
static char s_status[41];
static char s_message[96];             // last error/result, for the page
static state_t s_state = ST_IDLE;
static size_t s_done, s_total;
static int64_t s_last_draw, s_last_activity;
static atomic_bool s_activating;
static char s_net_desc[64];

#define C_BG     RGB565(16, 16, 20)
#define C_TITLE  RGB565(229, 83, 75)
#define C_TEXT   RGB565(236, 236, 239)
#define C_MUTE   RGB565(150, 150, 160)
#define C_OK     RGB565(63, 176, 106)
#define C_BAR    RGB565(52, 52, 58)

static void ui_draw(void)
{
    xSemaphoreTake(s_ui_lock, portMAX_DELAY);
    lcd_canvas_fill(C_BG);
    lcd_text(12, 8, "UPLOAD MODE", C_TITLE, 2);
    for (int i = 0; i < 3; i++) {
        lcd_text(12, 50 + i * 20, s_line[i], i == 0 ? C_TEXT : C_MUTE, 1);
    }
    lcd_text(12, 118, s_status, s_state == ST_ERROR ? C_TITLE : C_TEXT, 1);
    if (s_total && (s_state == ST_UPLOADING || s_state == ST_ACTIVATING)) {
        int w = CANVAS_W - 24;
        lcd_fill_rect(12, 144, w, 10, C_BAR);
        lcd_fill_rect(12, 144, (int)((uint64_t)w * s_done / s_total), 10, C_OK);
    }
    lcd_canvas_show();
    s_last_draw = esp_timer_get_time();
    xSemaphoreGive(s_ui_lock);
}

static void ui_status(state_t st, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s_status, sizeof(s_status), fmt, ap);
    va_end(ap);
    s_state = st;
    ui_draw();
}

/** Progress update; redraws at most 4 times a second. */
static void ui_progress(size_t done, size_t total)
{
    s_done = done;
    s_total = total;
    if (esp_timer_get_time() - s_last_draw > 250000 || done == total) {
        ui_draw();
    }
}

/* ---------- Wi-Fi ---------- */

#define BIT_GOT_IP BIT0
#define BIT_FAIL   BIT1
static EventGroupHandle_t s_wifi_events;
static bool s_ap_mode;
static int s_retries;
static char s_ip[16];

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (s_ap_mode) {
        return;
    }
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        if (s_retries++ < 5) {
            esp_wifi_connect();
        } else {
            xEventGroupSetBits(s_wifi_events, BIT_FAIL);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = data;
        snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&e->ip_info.ip));
        s_retries = 0;
        xEventGroupSetBits(s_wifi_events, BIT_GOT_IP);
    }
}

/** AP password: stable per device (derived from its MAC), shown on screen. */
static void ap_password(char *out, size_t len)
{
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    snprintf(out, len, "%08lx", (unsigned long)esp_rom_crc32_le(0x42, mac, sizeof(mac)));
}

static void start_wifi(void)
{
    s_wifi_events = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event, NULL);

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    wifi_config_t sta = {0};
    esp_wifi_get_config(WIFI_IF_STA, &sta);   // saved by the page (POST /api/wifi)
    if (sta.sta.ssid[0]) {
        ui_status(ST_IDLE, "Joining %.26s...", (char *)sta.sta.ssid);
        esp_wifi_start();
        // No modem sleep: a sleeping station misses multicast, so bruce.local
        // (mDNS) went unanswered on the home network. Upload mode is short.
        esp_wifi_set_ps(WIFI_PS_NONE);
        EventBits_t bits = xEventGroupWaitBits(s_wifi_events, BIT_GOT_IP | BIT_FAIL, pdFALSE, pdFALSE,
                                               pdMS_TO_TICKS(STA_TIMEOUT_MS));
        if (bits & BIT_GOT_IP) {
            snprintf(s_line[0], sizeof(s_line[0]), "http://" HOSTNAME ".local");
            snprintf(s_line[1], sizeof(s_line[1]), "or http://%s", s_ip);
            snprintf(s_line[2], sizeof(s_line[2]), "Wi-Fi: %.32s", (char *)sta.sta.ssid);
            snprintf(s_net_desc, sizeof(s_net_desc), "on Wi-Fi %.32s", (char *)sta.sta.ssid);
            ESP_LOGI(TAG, "Connected to %s, http://%s", (char *)sta.sta.ssid, s_ip);
            return;
        }
        ESP_LOGW(TAG, "Could not join %s; starting own network", (char *)sta.sta.ssid);
        esp_wifi_stop();
    }

    // Own network. APSTA so the page can still save home Wi-Fi credentials.
    s_ap_mode = true;
    char pass[12];
    ap_password(pass, sizeof(pass));
    wifi_config_t ap = {
        .ap = {
            .ssid = AP_SSID,
            .ssid_len = strlen(AP_SSID),
            .channel = 6,
            .max_connection = 3,
            .authmode = WIFI_AUTH_WPA2_PSK,
        },
    };
    strlcpy((char *)ap.ap.password, pass, sizeof(ap.ap.password));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    ESP_ERROR_CHECK(esp_wifi_start());
    snprintf(s_line[0], sizeof(s_line[0]), "Join Wi-Fi: " AP_SSID);
    snprintf(s_line[1], sizeof(s_line[1]), "Password:   %s", pass);
    snprintf(s_line[2], sizeof(s_line[2]), "Then open http://192.168.4.1");
    snprintf(s_net_desc, sizeof(s_net_desc), "own network " AP_SSID);
    ESP_LOGI(TAG, "Access point %s up, password %s", AP_SSID, pass);
}

static void start_mdns(void)
{
    if (mdns_init() == ESP_OK) {
        mdns_hostname_set(HOSTNAME);
        mdns_instance_name_set("Ode to Bruce");
        mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
    }
}

/* ---------- HTTP helpers ---------- */

static esp_err_t send_json(httpd_req_t *req, cJSON *j)
{
    char *s = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t ret = httpd_resp_sendstr(req, s ? s : "{}");
    cJSON_free(s);
    return ret;
}

static esp_err_t send_error(httpd_req_t *req, const char *status, const char *msg)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, msg);
}

static void touch(void)
{
    s_last_activity = esp_timer_get_time();
}

/** Clip name from /api/library/<url-encoded name>[.clip]. */
static bool name_from_uri(const char *uri, char *out, size_t len)
{
    const char *p = uri + strlen("/api/library/");
    size_t o = 0;
    for (; *p && *p != '?' && o + 1 < len; p++) {
        if (*p == '%' && p[1] && p[2]) {
            char hex[3] = { p[1], p[2], 0 };
            out[o++] = (char)strtol(hex, NULL, 16);
            p += 2;
        } else {
            out[o++] = *p == '+' ? ' ' : *p;
        }
    }
    out[o] = 0;
    size_t n = strlen(out);
    if (n > 5 && strcasecmp(out + n - 5, ".clip") == 0) {
        out[n - 5] = 0;
    }
    return clip_library_valid_name(out);
}

static int read_body(httpd_req_t *req, char *buf, size_t len)
{
    if (req->content_len >= len) {
        return -1;
    }
    size_t got = 0;
    while (got < req->content_len) {
        int r = httpd_req_recv(req, buf + got, req->content_len - got);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        }
        if (r <= 0) {
            return -1;
        }
        got += r;
    }
    buf[got] = 0;
    return got;
}

/* ---------- HTTP handlers ---------- */

static esp_err_t h_index(httpd_req_t *req)
{
    extern const char index_start[] asm("_binary_index_html_start");
    extern const char index_end[] asm("_binary_index_html_end");
    touch();
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, index_start, index_end - index_start - 1);
}

static esp_err_t h_info(httpd_req_t *req)
{
    touch();
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "wifi", s_net_desc);
    cJSON_AddStringToObject(j, "firmware", esp_app_get_description()->version);
    cJSON_AddStringToObject(j, "slot", esp_ota_get_running_partition()->label);
    cJSON *flash = cJSON_AddObjectToObject(j, "flash");
    cJSON_AddNumberToObject(flash, "capacity", media_store_capacity());
    cJSON_AddNumberToObject(flash, "used", media_store_used());
    cJSON *clips = cJSON_AddArrayToObject(flash, "clips");
    for (int i = 0; i < media_store_count(); i++) {
        const media_clip_t *c = media_store_get(i);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", c->name);
        cJSON_AddNumberToObject(o, "duration", c->duration_s);
        cJSON_AddNumberToObject(o, "fps", c->fps);
        cJSON_AddBoolToObject(o, "color", c->colors != NULL);
        cJSON_AddItemToArray(clips, o);
    }
    cJSON *sd = cJSON_AddObjectToObject(j, "sd");
    cJSON_AddBoolToObject(sd, "mounted", sd_is_mounted());
    cJSON_AddNumberToObject(sd, "capacity", (double)sd_capacity());
    cJSON_AddNumberToObject(sd, "free", (double)sd_free());
    return send_json(req, j);
}

static esp_err_t h_library(httpd_req_t *req)
{
    static library_clip_t lib[STORE_MAX_CLIPS];
    touch();
    xSemaphoreTake(s_lib_lock, portMAX_DELAY);
    int n = sd_is_mounted() ? clip_library_list(lib, STORE_MAX_CLIPS) : 0;
    xSemaphoreGive(s_lib_lock);
    cJSON *j = cJSON_CreateObject();
    cJSON *arr = cJSON_AddArrayToObject(j, "clips");
    for (int i = 0; i < n; i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", lib[i].name);
        cJSON_AddNumberToObject(o, "size", lib[i].size);
        cJSON_AddNumberToObject(o, "duration", lib[i].duration_s);
        cJSON_AddNumberToObject(o, "fps", lib[i].fps);
        cJSON_AddBoolToObject(o, "valid", lib[i].valid);
        cJSON_AddBoolToObject(o, "color", lib[i].color);
        cJSON_AddItemToArray(arr, o);
    }
    return send_json(req, j);
}

static esp_err_t h_upload(httpd_req_t *req)
{
    static uint8_t buf[CHUNK];
    char name[CLIP_NAME_MAX + 8];
    touch();
    if (!name_from_uri(req->uri, name, sizeof(name))) {
        return send_error(req, "400 Bad Request", "Invalid clip name (letters, digits, space, - _ . only)");
    }
    if (!sd_is_mounted()) {
        return send_error(req, "503 Service Unavailable", "No SD card in the ornament");
    }
    if (atomic_load(&s_activating)) {
        return send_error(req, "409 Conflict", "Busy writing to the ornament, try again shortly");
    }
    if (req->content_len > media_store_capacity()) {
        return send_error(req, "413 Payload Too Large", "Clip is larger than the ornament's flash");
    }

    xSemaphoreTake(s_lib_lock, portMAX_DELAY);
    clip_upload_t *up = NULL;
    esp_err_t ret = clip_library_upload_begin(name, req->content_len, &up);
    size_t got = 0;
    if (ret == ESP_OK) {
        ui_status(ST_UPLOADING, "Receiving %.28s", name);
    }
    while (ret == ESP_OK && got < req->content_len) {
        int r = httpd_req_recv(req, (char *)buf, MIN(sizeof(buf), req->content_len - got));
        if (r == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        }
        if (r <= 0) {
            ret = ESP_ERR_INVALID_SIZE;   // connection lost
            break;
        }
        ret = clip_library_upload_write(up, buf, r);
        got += r;
        ui_progress(got, req->content_len);
        touch();
    }
    if (up) {
        esp_err_t end = clip_library_upload_end(up, ret == ESP_OK);
        ret = ret == ESP_OK ? end : ret;
    }
    xSemaphoreGive(s_lib_lock);

    if (ret == ESP_OK) {
        ui_status(ST_IDLE, "Added %.30s", name);
        cJSON *j = cJSON_CreateObject();
        cJSON_AddStringToObject(j, "name", name);
        return send_json(req, j);
    }
    ESP_LOGW(TAG, "Upload of %s failed: %s", name, esp_err_to_name(ret));
    ui_status(ST_ERROR, "Upload failed: %.24s", name);
    if (ret == ESP_ERR_INVALID_CRC) {
        return send_error(req, "422 Unprocessable Entity", "Not a valid .clip file (header or checksum mismatch)");
    }
    if (ret == ESP_ERR_NO_MEM) {
        return send_error(req, "507 Insufficient Storage", "SD card is full");
    }
    return send_error(req, "500 Internal Server Error", "Upload failed; try again");
}

static esp_err_t h_delete(httpd_req_t *req)
{
    char name[CLIP_NAME_MAX + 8];
    touch();
    if (!name_from_uri(req->uri, name, sizeof(name))) {
        return send_error(req, "400 Bad Request", "Invalid clip name");
    }
    if (atomic_load(&s_activating)) {
        return send_error(req, "409 Conflict", "Busy writing to the ornament");
    }
    xSemaphoreTake(s_lib_lock, portMAX_DELAY);
    esp_err_t ret = clip_library_delete(name);
    xSemaphoreGive(s_lib_lock);
    if (ret != ESP_OK) {
        return send_error(req, "404 Not Found", "No such clip");
    }
    return send_json(req, cJSON_CreateObject());
}

static char s_act_names[STORE_MAX_CLIPS][CLIP_NAME_MAX + 1];
static int s_act_count;

static void act_progress(size_t done, size_t total, void *ctx)
{
    ui_progress(done, total);
}

static void activate_task(void *arg)
{
    const char *names[STORE_MAX_CLIPS];
    for (int i = 0; i < s_act_count; i++) {
        names[i] = s_act_names[i];
    }
    xSemaphoreTake(s_lib_lock, portMAX_DELAY);
    ui_status(ST_ACTIVATING, "Writing %d clip(s) to flash", s_act_count);
    esp_err_t ret = clip_library_activate(names, s_act_count, act_progress, NULL);
    xSemaphoreGive(s_lib_lock);
    if (ret == ESP_OK) {
        snprintf(s_message, sizeof(s_message), "%d clip(s) on the ornament", media_store_count());
        ui_status(ST_DONE, "Done: %d clip(s) ready", media_store_count());
    } else {
        snprintf(s_message, sizeof(s_message), "%s",
                 ret == ESP_ERR_NO_MEM ? "the selection does not fit in flash" :
                 ret == ESP_ERR_NOT_FOUND ? "a clip is missing from the library" : esp_err_to_name(ret));
        ui_status(ST_ERROR, "Write failed");
    }
    touch();
    atomic_store(&s_activating, false);
    vTaskDelete(NULL);
}

static esp_err_t h_activate(httpd_req_t *req)
{
    static char body[STORE_MAX_CLIPS * (CLIP_NAME_MAX + 4) + 8];
    touch();
    if (atomic_exchange(&s_activating, true)) {
        return send_error(req, "409 Conflict", "Already writing");
    }
    cJSON *arr = read_body(req, body, sizeof(body)) >= 0 ? cJSON_Parse(body) : NULL;
    int n = cJSON_IsArray(arr) ? cJSON_GetArraySize(arr) : -1;
    bool ok = n > 0 && n <= (int)STORE_MAX_CLIPS;
    for (int i = 0; ok && i < n; i++) {
        const char *s = cJSON_GetStringValue(cJSON_GetArrayItem(arr, i));
        ok = s && clip_library_valid_name(s);
        if (ok) {
            strlcpy(s_act_names[i], s, sizeof(s_act_names[i]));
        }
    }
    cJSON_Delete(arr);
    if (!ok) {
        atomic_store(&s_activating, false);
        return send_error(req, "400 Bad Request", "Expected a JSON list of clip names");
    }
    s_act_count = n;
    s_message[0] = 0;
    s_state = ST_ACTIVATING;
    s_done = 0;
    s_total = 0;
    if (xTaskCreate(activate_task, "activate", 6144, NULL, 5, NULL) != pdPASS) {
        atomic_store(&s_activating, false);
        return send_error(req, "500 Internal Server Error", "Out of memory");
    }
    httpd_resp_set_status(req, "202 Accepted");
    return send_json(req, cJSON_CreateObject());
}

/** Firmware update: the body is an app image (build/bruce.bin), written to the other OTA slot. */
static esp_err_t h_firmware(httpd_req_t *req)
{
    static uint8_t buf[CHUNK];
    touch();
    const esp_partition_t *slot = esp_ota_get_next_update_partition(NULL);
    if (slot == NULL) {
        return send_error(req, "500 Internal Server Error", "No OTA slot in the partition table (flash over USB once)");
    }
    if (req->content_len == 0 || req->content_len > slot->size) {
        return send_error(req, "413 Payload Too Large", "Not a firmware image of this ornament (wrong size)");
    }
    if (atomic_exchange(&s_activating, true)) {
        return send_error(req, "409 Conflict", "Busy writing to the ornament, try again shortly");
    }

    // Sequential writes erase as they go, so no long erase stalls the connection.
    esp_ota_handle_t ota = 0;
    esp_err_t ret = esp_ota_begin(slot, OTA_WITH_SEQUENTIAL_WRITES, &ota);
    ui_status(ST_UPLOADING, "Receiving firmware");
    size_t got = 0;
    while (ret == ESP_OK && got < req->content_len) {
        int r = httpd_req_recv(req, (char *)buf, MIN(sizeof(buf), req->content_len - got));
        if (r == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        }
        if (r <= 0) {
            ret = ESP_ERR_INVALID_SIZE;   // connection lost
            break;
        }
        ret = esp_ota_write(ota, buf, r);
        got += r;
        ui_progress(got, req->content_len);
        touch();
    }
    if (ota) {
        if (ret == ESP_OK) {
            ret = esp_ota_end(ota);   // checks the image (chip, segments, SHA-256)
        } else {
            esp_ota_abort(ota);
        }
    }
    // A valid ESP32-C6 image is not enough: it has to be this project's.
    esp_app_desc_t desc;
    if (ret == ESP_OK && (esp_ota_get_partition_description(slot, &desc) != ESP_OK ||
                          strcmp(desc.project_name, esp_app_get_description()->project_name) != 0)) {
        ret = ESP_ERR_INVALID_VERSION;
    }
    if (ret == ESP_OK) {
        ret = esp_ota_set_boot_partition(slot);
    }

    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "Firmware update failed: %s", esp_err_to_name(ret));
        ui_status(ST_ERROR, "Firmware update failed");
        atomic_store(&s_activating, false);
        if (ret == ESP_ERR_OTA_VALIDATE_FAILED || ret == ESP_ERR_INVALID_VERSION) {
            return send_error(req, "422 Unprocessable Entity", "Not a firmware image of this ornament (bruce.bin)");
        }
        return send_error(req, "500 Internal Server Error", "Firmware update failed; try again");
    }
    ESP_LOGI(TAG, "Firmware %s written to %s; restarting", desc.version, slot->label);
    ui_status(ST_DONE, "Firmware %.20s, restarting", desc.version);
    restart_soon(false);   // into normal mode on the new firmware; s_activating stays set
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "version", desc.version);
    return send_json(req, j);
}

static esp_err_t h_progress(httpd_req_t *req)
{
    touch();
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "state", STATE_NAMES[s_state]);
    cJSON_AddNumberToObject(j, "done", s_done);
    cJSON_AddNumberToObject(j, "total", s_total);
    cJSON_AddStringToObject(j, "message", s_message);
    return send_json(req, j);
}

static esp_err_t h_wifi(httpd_req_t *req)
{
    char body[200];
    touch();
    cJSON *j = read_body(req, body, sizeof(body)) >= 0 ? cJSON_Parse(body) : NULL;
    const char *ssid = cJSON_GetStringValue(cJSON_GetObjectItem(j, "ssid"));
    const char *pass = cJSON_GetStringValue(cJSON_GetObjectItem(j, "password"));
    if (ssid == NULL || !*ssid || strlen(ssid) > 32 || (pass && strlen(pass) > 63)) {
        cJSON_Delete(j);
        return send_error(req, "400 Bad Request", "Expected {\"ssid\": ..., \"password\": ...}");
    }
    wifi_config_t sta = {0};
    strlcpy((char *)sta.sta.ssid, ssid, sizeof(sta.sta.ssid));
    strlcpy((char *)sta.sta.password, pass ? pass : "", sizeof(sta.sta.password));
    cJSON_Delete(j);
    esp_err_t ret = esp_wifi_set_config(WIFI_IF_STA, &sta);   // stored in NVS by the Wi-Fi driver
    if (ret != ESP_OK) {
        return send_error(req, "500 Internal Server Error", esp_err_to_name(ret));
    }
    ESP_LOGI(TAG, "Saved Wi-Fi network %s; restarting", (char *)sta.sta.ssid);
    ui_status(ST_IDLE, "Saved Wi-Fi, restarting...");
    restart_soon(true);
    return send_json(req, cJSON_CreateObject());
}

static esp_err_t h_done(httpd_req_t *req)
{
    if (atomic_load(&s_activating)) {
        return send_error(req, "409 Conflict", "Still writing to the ornament");
    }
    ui_status(ST_IDLE, "Restarting...");
    restart_soon(false);
    return send_json(req, cJSON_CreateObject());
}

static void start_http(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    cfg.max_uri_handlers = 12;
    cfg.stack_size = 8192;
    cfg.recv_wait_timeout = 15;
    cfg.send_wait_timeout = 15;
    cfg.lru_purge_enable = true;
    httpd_handle_t server;
    ESP_ERROR_CHECK(httpd_start(&server, &cfg));
    const httpd_uri_t uris[] = {
        { .uri = "/",              .method = HTTP_GET,    .handler = h_index },
        { .uri = "/api/info",      .method = HTTP_GET,    .handler = h_info },
        { .uri = "/api/library",   .method = HTTP_GET,    .handler = h_library },
        { .uri = "/api/library/*", .method = HTTP_PUT,    .handler = h_upload },
        { .uri = "/api/library/*", .method = HTTP_DELETE, .handler = h_delete },
        { .uri = "/api/activate",  .method = HTTP_POST,   .handler = h_activate },
        { .uri = "/api/progress",  .method = HTTP_GET,    .handler = h_progress },
        { .uri = "/api/wifi",      .method = HTTP_POST,   .handler = h_wifi },
        { .uri = "/api/done",      .method = HTTP_POST,   .handler = h_done },
        { .uri = "/api/firmware",  .method = HTTP_POST,   .handler = h_firmware },
    };
    for (int i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) {
        httpd_register_uri_handler(server, &uris[i]);
    }
}

/* ---------- main ---------- */

void upload_mode_run(void)
{
    ESP_LOGI(TAG, "Upload mode");
    s_ui_lock = xSemaphoreCreateMutex();
    s_lib_lock = xSemaphoreCreateMutex();
    Set_RGB(0, 0, 40);   // dim blue while in upload mode

    if (lcd_canvas_init() != ESP_OK) {
        ESP_LOGE(TAG, "No memory for the status screen");
    }
    ui_status(ST_IDLE, "Starting...");
    bool sd_ok = clip_library_open() == ESP_OK;

    start_wifi();
    start_mdns();
    start_http();
    firmware_confirm();   // a new firmware that got this far works
    touch();
    if (sd_ok) {
        ui_status(ST_IDLE, "%d clip(s) in flash. Waiting...", media_store_count());
    } else {
        ui_status(ST_ERROR, "No SD card: uploads disabled");
    }

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(5000));
        if (!atomic_load(&s_activating) && esp_timer_get_time() - s_last_activity > IDLE_TIMEOUT_US) {
            ESP_LOGI(TAG, "Idle for 10 minutes; back to normal mode");
            ui_status(ST_IDLE, "Idle, restarting...");
            restart_soon(false);
            vTaskDelay(portMAX_DELAY);
        }
    }
}
