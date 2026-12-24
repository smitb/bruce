#pragma once
/* Small HTTP server helpers shared by Upload_Mode and Wifi_Control. */
#include <stddef.h>
#include "cJSON.h"
#include "esp_err.h"
#include "esp_http_server.h"
#include "esp_wifi_types.h"

/** Send @p j as the response and delete it. */
esp_err_t http_send_json(httpd_req_t *req, cJSON *j);

/** Send a plain-text error, e.g. "400 Bad Request". */
esp_err_t http_send_error(httpd_req_t *req, const char *status, const char *msg);

/** Read the whole body as a string. Returns its length, or -1 (too long, or connection lost). */
int http_read_body(httpd_req_t *req, char *buf, size_t len);

/** Read {"ssid": ..., "password": ...} into a station config. ESP_ERR_INVALID_ARG if it is not that. */
esp_err_t http_read_wifi_config(httpd_req_t *req, wifi_config_t *out);
