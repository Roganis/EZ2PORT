/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
#include "lcd.h"

#include <cstring>

#include "display_config.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "hal/gpio_ll.h"
#include "hal/spi_ll.h"
#include "soc/gpio_struct.h"
#include "soc/spi_struct.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "lcd";

/* These pins are SPI2's own. 80 MHz was tried, at every pin strength and in both
 * clock modes: read back, rows had slipped by a pixel in every picture. There is
 * nothing between that and 40, where not one pixel in a million is wrong. The
 * PN532, slow and on any pins, has SPI3. */
#define HOST        SPI2_HOST
#define READ_HZ     (6 * 1000 * 1000)

static spi_device_handle_t s_write, s_read;
static spi_transaction_t   s_t;
static bool                s_sending;
static int                 s_x = -1, s_w;    /* the columns last set */

static void poll(spi_device_handle_t d, const void *tx, void *rx, int n)
{
    spi_transaction_t t = {};
    if (tx) {
        t.length    = n * 8;
        t.tx_buffer = tx;
    } else {
        t.rxlength  = n * 8;
        t.rx_buffer = rx;
    }
    ESP_ERROR_CHECK(spi_device_polling_transmit(d, &t));
}

static inline void dc(int v)
{
    gpio_ll_set_level(&GPIO, LCD_PIN_DC, v);
}

/* Up to 32 bits, high byte of `v` first, by the CPU: a microsecond, where the
 * driver takes fifteen. Only between transfers; the driver sets every register
 * it needs for its next one. */
static inline void IRAM_ATTR few(uint32_t v, int bytes)
{
    spi_dev_t *hw = &GPSPI2;
    const uint32_t le = __builtin_bswap32(v << (32 - bytes * 8));

    spi_ll_dma_tx_enable(hw, false);
    spi_ll_enable_mosi(hw, 1);
    spi_ll_enable_miso(hw, 0);
    spi_ll_set_mosi_bitlen(hw, bytes * 8);
    hw->data_buf[0] = le;
    spi_ll_clear_int_stat(hw);
    spi_ll_apply_config(hw);
    spi_ll_user_start(hw);
    while (!spi_ll_usr_is_done(hw)) {
    }
}

static inline void fast_cmd(uint8_t c)
{
    dc(0);
    few(c, 1);
    dc(1);
}

static void cmd(uint8_t c, const void *data = nullptr, int n = 0)
{
    uint8_t b[16] __attribute__((aligned(4)));
    lcd_wait();
    gpio_set_level(LCD_PIN_CS, 1);
    gpio_set_level(LCD_PIN_CS, 0);
    b[0] = c;
    dc(0);
    poll(s_write, b, nullptr, 1);
    dc(1);
    if (n) {
        memcpy(b, data, n);
        poll(s_write, b, nullptr, n);
    }
}

void lcd_wait(void)
{
    if (s_sending) {
        spi_device_polling_end(s_write, portMAX_DELAY);
        s_sending = false;
    }
}

void lcd_send(int x, int y, int w, int h, const void *px)
{
    lcd_wait();
    if (x != s_x || w != s_w) {
        fast_cmd(0x2A);
        few(x << 16 | (x + w - 1), 4);
        s_x = x;
        s_w = w;
    }
    fast_cmd(0x2B);
    few(y << 16 | (y + h - 1), 4);
    fast_cmd(0x2C);
    s_t           = {};
    s_t.length    = w * h * 16;
    s_t.tx_buffer = px;
    ESP_ERROR_CHECK(spi_device_polling_start(s_write, &s_t, portMAX_DELAY));
    s_sending = true;
}

void lcd_read(uint8_t c, uint8_t *out, int n)
{
    lcd_wait();
    spi_device_release_bus(s_write);
    uint8_t b[4] __attribute__((aligned(4))) = { c };
    gpio_set_level(LCD_PIN_CS, 1);
    gpio_set_level(LCD_PIN_CS, 0);
    dc(0);
    poll(s_read, b, nullptr, 1);
    dc(1);
    poll(s_read, nullptr, out, n);
    gpio_set_level(LCD_PIN_CS, 1);
    gpio_set_level(LCD_PIN_CS, 0);
    spi_device_acquire_bus(s_write, portMAX_DELAY);
}

int lcd_line(void)
{
    static DMA_ATTR uint8_t b[4];
    lcd_read(0x45, b, 4);
    return (b[0] << 8 | b[1]) * 2;           /* it counts in pairs */
}

void lcd_read_row(int y, uint8_t *rgb)
{
    static DMA_ATTR uint8_t b[240 * 3 + 4];
    const uint8_t row[4] = { (uint8_t)(y >> 8), (uint8_t)y, (uint8_t)(y >> 8), (uint8_t)y };
    const uint8_t col[4] = { 0, 0, 0, LCD_H_RES - 1 };
    cmd(0x2A, col, 4);
    s_x = -1;
    cmd(0x2B, row, 4);
    lcd_read(0x2E, b, 240 * 3 + 4);
    memcpy(rgb, b + 1, 240 * 3);
}

void lcd_light(bool on)
{
    gpio_set_level(LCD_PIN_BL, on ? LCD_BL_ON_LEVEL : !LCD_BL_ON_LEVEL);
}

void lcd_porch(int lines)
{
    const uint8_t b[4] = { (uint8_t)(lines - lines / 2), (uint8_t)(lines / 2), 10, 20 };
    cmd(0xB5, b, 4);
}

esp_err_t lcd_init(void)
{
    gpio_config_t io = {};
    io.pin_bit_mask = 1ULL << LCD_PIN_BL | 1ULL << LCD_PIN_CS | 1ULL << LCD_PIN_DC;
    io.mode         = GPIO_MODE_OUTPUT;
    ESP_RETURN_ON_ERROR(gpio_config(&io), TAG, "pins");
    gpio_set_level(LCD_PIN_CS, 1);
    lcd_light(false);

    spi_bus_config_t bus = {};
    bus.sclk_io_num     = LCD_PIN_SCLK;
    bus.mosi_io_num     = LCD_PIN_MOSI;
    bus.miso_io_num     = LCD_PIN_MISO;
    bus.quadwp_io_num   = -1;
    bus.quadhd_io_num   = -1;
    bus.max_transfer_sz = LCD_H_RES * 40 * 2;
    ESP_RETURN_ON_ERROR(spi_bus_initialize(HOST, &bus, SPI_DMA_CH_AUTO), TAG, "bus");

    spi_device_interface_config_t d = {};
    d.clock_speed_hz = LCD_PIXEL_CLOCK_HZ;
    d.spics_io_num   = -1;
    d.queue_size     = 1;
    d.flags          = SPI_DEVICE_HALFDUPLEX | SPI_DEVICE_NO_DUMMY;
    ESP_RETURN_ON_ERROR(spi_bus_add_device(HOST, &d, &s_write), TAG, "writer");
    d.clock_speed_hz = READ_HZ;
    ESP_RETURN_ON_ERROR(spi_bus_add_device(HOST, &d, &s_read), TAG, "reader");

    /* Espressif's sequence for this controller; B1h is the refresh rate. */
    static const struct { uint8_t c, n, d[15]; } init[] = {
        { 0xCF, 3, { 0x00, 0xAA, 0xE0 } }, { 0xED, 4, { 0x67, 0x03, 0x12, 0x81 } },
        { 0xE8, 3, { 0x8A, 0x01, 0x78 } }, { 0xCB, 5, { 0x39, 0x2C, 0x00, 0x34, 0x02 } },
        { 0xF7, 1, { 0x20 } }, { 0xEA, 2, { 0x00, 0x00 } }, { 0xC0, 1, { 0x23 } },
        { 0xC1, 1, { 0x11 } }, { 0xC5, 2, { 0x43, 0x4C } }, { 0xC7, 1, { 0xA0 } },
        { 0xB1, 2, { 0x00, 0x1F } }, { 0xF2, 1, { 0x00 } }, { 0x26, 1, { 0x01 } },
        { 0xE0, 15, { 0x1F, 0x36, 0x36, 0x3A, 0x0C, 0x05, 0x4F, 0x87, 0x3C, 0x08, 0x11, 0x35, 0x19, 0x13, 0x00 } },
        { 0xE1, 15, { 0x00, 0x09, 0x09, 0x05, 0x13, 0x0A, 0x30, 0x78, 0x43, 0x07, 0x0E, 0x0A, 0x26, 0x2C, 0x1F } },
        { 0xB7, 1, { 0x07 } }, { 0xB6, 3, { 0x08, 0x82, 0x27 } },
        { 0x3A, 1, { 0x55 } },
    };
    ESP_RETURN_ON_ERROR(spi_device_acquire_bus(s_write, portMAX_DELAY), TAG, "bus");
    cmd(0x01);
    vTaskDelay(pdMS_TO_TICKS(130));
    cmd(0x11);
    vTaskDelay(pdMS_TO_TICKS(120));
    for (auto &i : init) {
        cmd(i.c, i.d, i.n);
    }
    if (LCD_INVERT) {
        cmd(0x21);
    }
    /* The refresh runs down the picture as it is seen (ML with MY). */
    const uint8_t mad = 0x08 | (LCD_MIRROR_X ? 0x40 : 0) | (LCD_MIRROR_Y ? 0x90 : 0);
    cmd(0x36, &mad, 1);
    cmd(0x29);
    return ESP_OK;
}
