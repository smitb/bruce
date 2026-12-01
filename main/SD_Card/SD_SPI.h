#pragma once
/*
 * SD card on SPI2, shared with the LCD (LCD_Init() must run first; it
 * initialises the bus including the SD card's MISO line).
 * Used in upload mode (and by the debug console keys L/E/A when idle) as the
 * clip library; never during playback.
 */
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "ST7789.h"

#define SD_MOUNT_POINT  "/sdcard"
#define SD_PIN_MISO     5
#define SD_PIN_CS       4

/** Mount the FAT filesystem at SD_MOUNT_POINT. Never formats the card. */
esp_err_t sd_mount(void);

/** Unmount and release the card (no-op if not mounted). */
void sd_unmount(void);

bool sd_is_mounted(void);

/** Card capacity and free space in bytes (0 if not mounted). */
uint64_t sd_capacity(void);
uint64_t sd_free(void);
