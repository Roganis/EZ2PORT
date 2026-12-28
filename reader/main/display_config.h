/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
/*
 * Board: LCDWIKI ES3C28P — 2.8" IPS ESP32-S3 display board.
 *
 * Everything here is fixed by the board layout, not chosen by us. Values are
 * taken from the vendor BSP (github.com/ngttai/esp32_s3_es3c28p):
 *   ILI9341V 240x320 IPS, BGR, 16 bpp, 4-wire SPI at 40 MHz (here on SPI2, whose own pins these are)
 *   FT6336G capacitive touch on I2C (driven by the FT5x06 family driver)
 *
 * Pins already spoken for on this board, and therefore unusable:
 *   10,11,12,13,45,46  LCD        15,16,17,18  touch I2C
 *   38,39,40,41,47,48  SD card    1,4,5,6,7,8  audio
 *   42 RGB LED   43,44 UART   0 boot   9 battery ADC
 *   26-32 SPI flash   33-37 octal PSRAM
 *
 * That leaves exactly four expansion pins — 2, 3, 14, 21 — which the PN532
 * uses for SCK/MOSI/MISO/SS.
 */
#pragma once

/* Portrait, as the vendor BSP runs this panel, but turned half a turn from it:
 * the first readers are mounted the other way up. LCD_FLIP turns the picture and
 * the touch together; false gives the vendor's way up. */
#define LCD_FLIP        true
#define LCD_H_RES       240
#define LCD_V_RES       320

#define LCD_SWAP_XY     false
#define LCD_MIRROR_X    (!LCD_FLIP)
#define LCD_MIRROR_Y    LCD_FLIP
/* This IPS panel inverts. The vendor BSP sets BSP_LCD_INVERTED true; with
 * it false a black background renders white and every colour comes out as
 * its complement (cyan -> orange, green -> magenta). */
#define LCD_INVERT      true

/* LCD */
#define LCD_SPI_HOST    SPI2_HOST
#define LCD_PIN_SCLK    GPIO_NUM_12
#define LCD_PIN_MOSI    GPIO_NUM_11
#define LCD_PIN_MISO    GPIO_NUM_13
#define LCD_PIN_CS      GPIO_NUM_10
#define LCD_PIN_DC      GPIO_NUM_46
#define LCD_PIN_RST     GPIO_NUM_NC   /* tied to the board reset */
#define LCD_PIN_BL      GPIO_NUM_45
#define LCD_BL_ON_LEVEL 1

#define LCD_PIXEL_CLOCK_HZ  (40 * 1000 * 1000)

/* Touch — FT6336G on I2C, handled by the FT5x06 driver */
#define TOUCH_I2C_PORT  I2C_NUM_0
#define TOUCH_I2C_SCL   GPIO_NUM_15
#define TOUCH_I2C_SDA   GPIO_NUM_16
/* Standard mode, not fast mode. The panel's I2C lines are pulled up only by
 * the ESP32-S3's internal resistors (~45k), which at 400 kHz gives a rise
 * time several times over the 300 ns the fast-mode spec allows. It worked
 * until the PN532's RF field started injecting noise into a bus with no
 * margin left. 100 kHz allows 1 us, and reading a touch point 60 times a
 * second needs nothing like 400 kHz. */
#define TOUCH_I2C_HZ    100000
#define TOUCH_PIN_INT   GPIO_NUM_17
#define TOUCH_PIN_RST   GPIO_NUM_18
