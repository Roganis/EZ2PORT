/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
#include "led.h"

#include "driver/rmt_encoder.h"
#include "driver/rmt_tx.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "led";

/* 10 MHz -> one tick is 0.1 us, which the WS2812 bit periods divide neatly. */
#define LED_RESOLUTION_HZ  (10 * 1000 * 1000)

static rmt_channel_handle_t s_chan;
static rmt_encoder_handle_t s_encoder;

esp_err_t led_init(gpio_num_t gpio)
{
    rmt_tx_channel_config_t chan_cfg = {
        .clk_src           = RMT_CLK_SRC_DEFAULT,
        .gpio_num          = gpio,
        .mem_block_symbols = 64,
        .resolution_hz     = LED_RESOLUTION_HZ,
        .trans_queue_depth = 4,
    };
    ESP_RETURN_ON_ERROR(rmt_new_tx_channel(&chan_cfg, &s_chan), TAG, "rmt channel");

    /* WS2812 bit encoding: a 1.2 us slot whose duty cycle carries the bit.
     * 0 -> 0.3 us high + 0.9 us low;  1 -> 0.9 us high + 0.3 us low. */
    rmt_bytes_encoder_config_t enc_cfg = {
        .bit0 = { .level0 = 1, .duration0 = 3, .level1 = 0, .duration1 = 9 },
        .bit1 = { .level0 = 1, .duration0 = 9, .level1 = 0, .duration1 = 3 },
        .flags = { .msb_first = 1 },
    };
    ESP_RETURN_ON_ERROR(rmt_new_bytes_encoder(&enc_cfg, &s_encoder), TAG, "rmt encoder");

    ESP_RETURN_ON_ERROR(rmt_enable(s_chan), TAG, "rmt enable");

    led_off();
    return ESP_OK;
}

void led_set(uint8_t r, uint8_t g, uint8_t b)
{
    if (!s_chan) {
        return;
    }
    const uint8_t grb[3] = { g, r, b };   /* WS2812 wants green first */

    rmt_transmit_config_t tx = { .loop_count = 0 };
    if (rmt_transmit(s_chan, s_encoder, grb, sizeof(grb), &tx) == ESP_OK) {
        /* Blocking is fine: this is 24 bits, ~30 us, and the LED is only
         * updated a few times per card. Waiting also guarantees the >50 us
         * idle gap that latches the colour before the next update. */
        rmt_tx_wait_all_done(s_chan, portMAX_DELAY);
    }
}

void led_off(void)
{
    led_set(0, 0, 0);
}

esp_err_t led_deinit(void)
{
    if (s_chan) {
        rmt_disable(s_chan);
        rmt_del_channel(s_chan);
        s_chan = NULL;
    }
    if (s_encoder) {
        rmt_del_encoder(s_encoder);
        s_encoder = NULL;
    }
    return ESP_OK;
}
