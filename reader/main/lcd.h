/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
#pragma once
/* The ILI9341V panel, straight on the SPI: small windows sent for as little as
 * the wire allows, and in step with the line the panel is refreshing.
 * One task only. */
#include <cstdint>

#include "esp_err.h"

esp_err_t lcd_init(void);
void      lcd_light(bool on);

/* Sends a window's pixels (5-6-5, high byte first, internal DMA memory). Waits for
 * the one before it, not for this one: `px` is busy until the next lcd call. */
void lcd_send(int x, int y, int w, int h, const void *px);
void lcd_wait(void);

int  lcd_line(void);                         /* the line being refreshed, porch included */
void lcd_porch(int lines);                   /* idle lines a refresh: 4 .. 254 */

/* Registers and the picture memory read back, for tests. */
void lcd_read(uint8_t cmd, uint8_t *out, int n);
void lcd_read_row(int y, uint8_t *rgb);      /* 240 * 3 bytes */
