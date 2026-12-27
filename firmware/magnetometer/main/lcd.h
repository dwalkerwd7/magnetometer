/* A 16x2 character LCD (HD44780) with an I2C backpack (PCF8574). */
#pragma once

#include <stdbool.h>
#include "driver/gpio.h"
#include "esp_err.h"

#define LCD_COLUMNS 16

/* Set up the I2C bus. Call once; the LCD doesn't have to be connected yet. */
esp_err_t lcd_init(gpio_num_t sda, gpio_num_t scl);

/* Show two lines of text, cut or padded to LCD_COLUMNS. Finds and starts the LCD first if needed,
 * so it also recovers after a loose connection. Returns false if there is no working LCD.
 * Call from one task only. */
bool lcd_show(const char *top, const char *bottom);
