#pragma once
/*
 * Wifi_Control: controls the ornament over Wi-Fi in the build without Zigbee
 * (CONFIG_BRUCE_CONTROL_WIFI). Serves a web page and a JSON API in normal mode.
 *
 * Wi-Fi: joins the saved network and keeps trying when it is away. Without a
 * saved network, or after a minute without it, it also opens its own network
 * (name in WIFI_AP_SSID, password on the screen), so it works anywhere.
 */
#include <stdbool.h>
#include <time.h>
#include "esp_err.h"

/** Settings the page can change; main.c applies and saves them. */
typedef enum {
    WIFI_SET_LED,               // 0/1
    WIFI_SET_MUTE,              // 0/1
    WIFI_SET_SHUFFLE,           // 0/1
    WIFI_SET_COUNTDOWN,         // 0/1
    WIFI_SET_ROTATE,            // 0/1
    WIFI_SET_SECOND_DAY,        // 0/1: Christmas animation on 26 December too
    WIFI_SET_TIMER,             // 0/1: a random clip every 15-60 minutes
    WIFI_SET_VOLUME,            // 0-100
    WIFI_SET_COUNTDOWN_FROM,    // 0-23
    WIFI_SET_COUNTDOWN_UNTIL,   // 0-24
    WIFI_SET_COUNT,
} wifi_setting_t;

/**
 * Requests and events. They run in the HTTP server, Wi-Fi or SNTP task: only
 * post an event. The bool ones return false if the request could not be queued.
 */
typedef struct {
    bool (*play)(int clip);     // 0-based, or -1 to pick one
    bool (*stop)(void);
    bool (*set)(wifi_setting_t setting, int value);
    bool (*upload_mode)(void);
    void (*connected)(void);        // joined the home network (first time since the start)
    void (*time_set)(void);         // the clock is set
    void (*screen_changed)(void);   // wifi_control_get_screen() has a new answer
} wifi_control_callbacks_t;

/** Start Wi-Fi, the clock and the web server. Call once, after media_store_init(). */
esp_err_t wifi_control_start(const wifi_control_callbacks_t *callbacks);

/** What the screen should say about the network. */
typedef struct {
    int id;             // changes when the text does; 0 = nothing to show
    char title[16];
    char line[3][41];
} wifi_screen_t;

/**
 * How to reach the ornament: on its own network until the clock is set (a phone
 * that opens the page sets it), and for a short time after joining the home
 * network. @return false if there is nothing to show.
 */
bool wifi_control_get_screen(wifi_screen_t *out);

/* What the ornament is doing, for the page (see Control.h). Any task. */
void control_set_on_off(bool on);           // nothing to do: the clip number says it
void control_set_upload_switch(bool on);    // nothing to do: not a switch here
void control_set_led_switch(bool on);
void control_set_mute_switch(bool on);
void control_set_volume(int percent);
void control_set_shuffle_switch(bool on);
void control_set_countdown_switch(bool on);
void control_set_countdown_hours(int from, int until);
void control_set_rotate_switch(bool on);
void control_set_second_day_switch(bool on);
void control_set_timer_switch(bool on);     // Wi-Fi only variant
void control_set_clip(int number);          // 1-based, 0 = idle
void control_set_clip_count(int count);     // nothing to do: read from Media_Store

/** Local date and time (CONFIG_BRUCE_TIMEZONE); false while the clock is not set. */
bool control_get_local_time(struct tm *out);

/** Forget the home network and restart. Does not return. */
void control_factory_reset(void);
