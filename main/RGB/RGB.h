#pragma once

/* WS2812 RGB LED on the board (based on the Waveshare demo). */
#include <stdint.h>
#include "led_strip.h"

#define RGB_LED_GPIO 8
#define RGB_DATA_SIZE 192  // Number of color entries in RGB_Data

void RGB_Init(void);
void Set_RGB(uint8_t red_val, uint8_t green_val, uint8_t blue_val);
void Set_RGB_From_Data(uint8_t index, uint8_t brightness);  // Use RGB_Data colors with brightness multiplier
void RGB_Off(void);  // Turn off the LED
