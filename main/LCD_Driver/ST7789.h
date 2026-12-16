#pragma once
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_panel_ops.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "esp_log.h"
#include "driver/ledc.h"

#include "Vernon_ST7789T.h"

// LCD on SPI2 (shared with the SD card)
#define LCD_HOST  SPI2_HOST

// 40 MHz: one 172x320 RGB565 frame (110 KB) takes ~22 ms instead of ~73 ms at 12 MHz.
// SCLK/MOSI are routed through the GPIO matrix (not the SPI2 IOMUX pins), so stay at <= 40 MHz.
#define EXAMPLE_LCD_PIXEL_CLOCK_HZ     (40 * 1000 * 1000)
#define EXAMPLE_PIN_NUM_SCLK           7
#define EXAMPLE_PIN_NUM_MOSI           6
#define EXAMPLE_PIN_NUM_MISO           5   // used by the SD card only (SD_PIN_MISO)
#define EXAMPLE_PIN_NUM_LCD_CS         14
#define EXAMPLE_PIN_NUM_LCD_DC         15
#define EXAMPLE_PIN_NUM_LCD_RST        21
#define EXAMPLE_PIN_NUM_BK_LIGHT       22
// The pixel number in horizontal and vertical
#define EXAMPLE_LCD_H_RES              172
#define EXAMPLE_LCD_V_RES              320
// Bit number used to represent command and parameter
#define EXAMPLE_LCD_CMD_BITS           8
#define EXAMPLE_LCD_PARAM_BITS         8

#define Offset_X 34
#define Offset_Y 0


// Backlight PWM
#define LEDC_BK_TIMER          LEDC_TIMER_0
#define LEDC_LS_MODE           LEDC_LOW_SPEED_MODE
#define LEDC_BK_CHANNEL        LEDC_CHANNEL_0
#define LEDC_ResolutionRatio   LEDC_TIMER_13_BIT
#define LEDC_MAX_Duty          ((1 << LEDC_ResolutionRatio) - 1)


extern esp_lcd_panel_handle_t panel_handle;
extern esp_lcd_panel_io_handle_t lcd_io_handle;  // for on_color_trans_done callbacks

void BK_Init(void);                             // Set up the backlight PWM (called by LCD_Init)
void BK_Light(uint8_t Light);                   // Backlight brightness, 0..100

void LCD_Init(void);                            // Init SPI2, the panel and the backlight; call before SD_Init
void LCD_Set_Rotated(bool rotated);             // Picture upside down (180 degrees); not while something draws
