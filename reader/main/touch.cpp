/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
#include "touch.h"

#include "display_config.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_touch_ft5x06.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include <cstdlib>

#define TOUCH_MS  8                          /* while a finger is down */
#define BAD_READS 25                         /* so many in a row: it is gone */
#define HELD_US   30000000                   /* a finger that has not moved for so long is none */

static const char *TAG = "touch";

struct Point { int16_t x, y; bool down; };

static esp_lcd_touch_handle_t s_touch;
static QueueHandle_t          s_q;
static TaskHandle_t           s_task;
static i2c_master_bus_handle_t   s_bus;
static esp_lcd_panel_io_handle_t s_io;
static void                    (*s_said)(TouchState);

static void IRAM_ATTR isr(esp_lcd_touch_handle_t)
{
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(s_task, &woken);
    portYIELD_FROM_ISR(woken);
}

/* One try. The chip wants a third of a second after its reset before it answers;
 * the driver's own reset gives it 10 ms, and it was tried once: whoever was too
 * soon had no touch until the next start. */
static bool begin(void)
{
    gpio_set_level(TOUCH_PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    i2c_master_bus_reset(s_bus);             /* a transfer cut short leaves it held */
    gpio_set_level(TOUCH_PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(350));

    esp_lcd_touch_config_t cfg = {};
    cfg.x_max          = LCD_H_RES - 1;      /* the last pixel: a mirrored point is max - x */
    cfg.y_max          = LCD_V_RES - 1;
    cfg.rst_gpio_num   = GPIO_NUM_NC;        /* done above */
    cfg.int_gpio_num   = TOUCH_PIN_INT;
    cfg.flags.mirror_x = LCD_FLIP;
    cfg.flags.mirror_y = LCD_FLIP;
    if (esp_lcd_touch_new_i2c_ft5x06(s_io, &cfg, &s_touch) != ESP_OK) {
        s_touch = nullptr;
        return false;
    }
    if (esp_lcd_touch_register_interrupt_callback(s_touch, isr) != ESP_OK) {
        ESP_LOGW(TAG, "no interrupt: it is asked instead");
    }
    return true;
}

static void say(TouchState s)
{
    static TouchState last = TOUCH_OK;
    if (s != last && s_said) s_said(s);
    last = s;
}

static void task(void *)
{
    bool    down = false, held = false;
    int     bad = 0, tries = 0;
    int16_t hx = 0, hy = 0;
    int64_t since = 0;

    while (true) {
        if (!s_touch) {
            if (down) {                      /* nobody is left to let go */
                Point up = { 0, 0, false };
                xQueueSend(s_q, &up, portMAX_DELAY);
                down = false;
            }
            if (!begin()) {
                if (++tries >= 3) say(TOUCH_NONE);
                vTaskDelay(pdMS_TO_TICKS(tries < 10 ? 200 : 2000));
                continue;
            }
            ESP_LOGI(TAG, "ready, after %d failed tries", tries);
            tries = bad = 0;
            if (!held) say(TOUCH_OK);
        }
        /* The panel's interrupt starts it; the finger is then followed until it
         * is gone. Without a finger, a look now and then in case one was missed. */
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(down ? TOUCH_MS : 40));
        uint16_t x[1] = {}, y[1] = {};
        uint8_t  n = 0;
        if (esp_lcd_touch_read_data(s_touch) != ESP_OK) {
            if (++bad >= BAD_READS) {        /* a bad read is not a release; many are the end of it */
                ESP_LOGW(TAG, "it does not answer any more");
                esp_lcd_touch_del(s_touch);
                s_touch = nullptr;
            }
            continue;
        }
        bad = 0;
        const bool    now = esp_lcd_touch_get_coordinates(s_touch, x, y, nullptr, &n, 1) && n > 0;
        const int64_t at  = esp_timer_get_time();
        if (!now && held) {
            held = false;
            say(TOUCH_OK);
        }
        if (!now && !down) {
            continue;
        }
        if (now && (!down || abs(x[0] - hx) > 6 || abs(y[0] - hy) > 6)) {
            hx    = (int16_t)x[0];
            hy    = (int16_t)y[0];
            since = at;
        } else if (now && at - since > HELD_US) {
            /* no finger does that: started again, it measures itself anew */
            ESP_LOGW(TAG, "held at %d,%d", hx, hy);
            held = true;
            say(TOUCH_HELD);
            since = at;
            esp_lcd_touch_del(s_touch);
            s_touch = nullptr;
            continue;
        }
        Point p = { (int16_t)x[0], (int16_t)y[0], now };
        /* A press and a release must arrive; a move that finds no room may be lost. */
        if (xQueueSend(s_q, &p, now && down ? 0 : portMAX_DELAY) == pdTRUE) {
            down = now;
        }
    }
}

bool touch_get(int *x, int *y)
{
    static Point is;
    Point        p;

    while (s_q && xQueuePeek(s_q, &p, 0) == pdTRUE) {
        const bool turn = p.down != is.down;
        xQueueReceive(s_q, &p, 0);
        if (p.down) is = p; else is.down = false;
        if (turn) break;
    }
    *x = is.x;
    *y = is.y;
    return is.down;
}

esp_err_t touch_init(void (*said)(TouchState))
{
    s_said = said;
    gpio_config_t rst = {};
    rst.mode         = GPIO_MODE_OUTPUT;
    rst.pin_bit_mask = BIT64(TOUCH_PIN_RST);
    ESP_RETURN_ON_ERROR(gpio_config(&rst), TAG, "reset pin");

    i2c_master_bus_config_t bus_cfg = {};
    bus_cfg.i2c_port                     = TOUCH_I2C_PORT;
    bus_cfg.sda_io_num                   = TOUCH_I2C_SDA;
    bus_cfg.scl_io_num                   = TOUCH_I2C_SCL;
    bus_cfg.clk_source                   = I2C_CLK_SRC_DEFAULT;
    bus_cfg.glitch_ignore_cnt            = 7;
    bus_cfg.flags.enable_internal_pullup = true;
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_cfg, &s_bus), TAG, "i2c bus");

    esp_lcd_panel_io_i2c_config_t io_cfg = {};
    io_cfg.dev_addr                    = ESP_LCD_TOUCH_IO_I2C_FT5x06_ADDRESS;
    io_cfg.control_phase_bytes         = 1;
    io_cfg.lcd_cmd_bits                = 8;
    io_cfg.flags.disable_control_phase = 1;
    io_cfg.scl_speed_hz                = TOUCH_I2C_HZ;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(s_bus, &io_cfg, &s_io), TAG, "io");

    s_q = xQueueCreate(16, sizeof(Point));
    if (!s_q || xTaskCreatePinnedToCore(task, "touch", 4096, nullptr, 6, &s_task, 1) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
