/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
/*
 * Single WS2812 ("NeoPixel") RGB LED, as fitted to most ESP32-S3 dev boards.
 * Driven straight off the RMT peripheral — no external component needed.
 */
#pragma once

#include <stdint.h>
#include "driver/gpio.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t led_init(gpio_num_t gpio);

/* Values are raw 0-255 per channel. WS2812s are painfully bright; anything
 * above ~64 is uncomfortable to look at directly. */
void      led_set(uint8_t r, uint8_t g, uint8_t b);
void      led_off(void);

/* Release the RMT channel so led_init() can be called again on another pin. */
esp_err_t led_deinit(void);

#ifdef __cplusplus
}
#endif
