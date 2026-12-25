#pragma once
/*
 * What main.c needs from whatever controls the ornament. The control_set_*()
 * calls tell the other side (Zigbee coordinator or web page) what the ornament
 * is doing; requests come in through the module's callbacks.
 *
 * Chosen at build time (menuconfig "Ode to Bruce"): Zigbee, or Wi-Fi only.
 */
#include <stdbool.h>
#include <time.h>
#include "sdkconfig.h"

#if CONFIG_BRUCE_CONTROL_WIFI

#include "Wifi_Control.h"

#define CONTROL_NAME "Wi-Fi"

#else

#include "Zigbee.h"

#define CONTROL_NAME "Zigbee"

static inline void control_set_on_off(bool on)              { zigbee_set_on_off(on); }
static inline void control_set_upload_switch(bool on)       { zigbee_set_upload_switch(on); }
static inline void control_set_led_switch(bool on)          { zigbee_set_led_switch(on); }
static inline void control_set_mute_switch(bool on)         { zigbee_set_mute_switch(on); }
static inline void control_set_volume(int percent)          { zigbee_set_volume(percent); }
static inline void control_set_shuffle_switch(bool on)      { zigbee_set_shuffle_switch(on); }
static inline void control_set_countdown_switch(bool on)    { zigbee_set_countdown_switch(on); }
static inline void control_set_countdown_hours(int from, int until) { zigbee_set_countdown_hours(from, until); }
static inline void control_set_rotate_switch(bool on)       { zigbee_set_rotate_switch(on); }
static inline void control_set_second_day_switch(bool on)   { zigbee_set_second_day_switch(on); }
static inline void control_set_clip(int number)             { zigbee_set_clip(number); }
static inline void control_set_clip_count(int count)        { zigbee_set_clip_count(count); }
static inline void control_factory_reset(void)              { zigbee_factory_reset(); }

/** Local date and time; false while the clock is not set. */
static inline bool control_get_local_time(struct tm *out)
{
    time_t now;
    if (!zigbee_get_local_time(&now)) {
        return false;
    }
    gmtime_r(&now, out);   // already local time
    return true;
}

#endif
