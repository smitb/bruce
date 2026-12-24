#include "Http_Util.h"
#include <string.h>

esp_err_t http_send_json(httpd_req_t *req, cJSON *j)
{
    char *s = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t ret = httpd_resp_sendstr(req, s ? s : "{}");
    cJSON_free(s);
    return ret;
}

esp_err_t http_send_error(httpd_req_t *req, const char *status, const char *msg)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, msg);
}

int http_read_body(httpd_req_t *req, char *buf, size_t len)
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

esp_err_t http_read_wifi_config(httpd_req_t *req, wifi_config_t *out)
{
    char body[200];
    cJSON *j = http_read_body(req, body, sizeof(body)) >= 0 ? cJSON_Parse(body) : NULL;
    const char *ssid = cJSON_GetStringValue(cJSON_GetObjectItem(j, "ssid"));
    const char *pass = cJSON_GetStringValue(cJSON_GetObjectItem(j, "password"));
    esp_err_t ret = ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    if (ssid && *ssid && strlen(ssid) <= sizeof(out->sta.ssid) &&
        (!pass || strlen(pass) < sizeof(out->sta.password))) {
        // The driver's ssid field has no terminator when the name is 32 bytes long
        memcpy(out->sta.ssid, ssid, strlen(ssid));
        if (pass) {
            memcpy(out->sta.password, pass, strlen(pass));
        }
        ret = ESP_OK;
    }
    cJSON_Delete(j);
    return ret;
}
