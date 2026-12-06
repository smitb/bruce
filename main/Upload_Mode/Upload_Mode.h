#pragma once
/*
 * Upload mode: a separate boot mode in which nothing plays and Zigbee stays
 * off; instead Wi-Fi and a web page (http://bruce.local) manage the clip
 * library on the SD card and write the active set into flash.
 *
 * Wi-Fi: joins the network saved from the web page; without one (or if it
 * can't connect) it opens its own network "Bruce-Upload", password on screen.
 * Leaves upload mode via the page's Done button or after 10 idle minutes.
 *
 * Also takes firmware updates (POST /api/firmware, OTA into the other app
 * slot); see firmware_confirm() for the rollback.
 */
#include <stdbool.h>

/** True if this boot should run upload mode (flag in NVS). */
bool upload_mode_requested(void);

/** True (once) if the previous boot left upload mode; used to avoid re-entering it automatically. */
bool upload_mode_just_left(void);

/** Set the flag and restart into upload mode. Does not return. */
void upload_mode_request_restart(void);

/** Clear the flag and restart into normal mode. Does not return. */
void upload_mode_exit_restart(void);

/** Run upload mode (LCD_Init() and media_store_init() done). Does not return. */
void upload_mode_run(void);

/**
 * Confirm the running firmware if it is a fresh OTA update still on trial
 * (rollback enabled); otherwise does nothing. Until it is confirmed, any
 * restart makes the bootloader go back to the previous firmware.
 */
void firmware_confirm(void);
