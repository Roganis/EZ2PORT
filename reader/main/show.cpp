/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
#include "show.h"

#include <cstring>
#include <deque>
#include <mutex>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "gfx.h"
#include "lcd.h"
#include "touch.h"
#include "ui.h"

static const char *TAG = "show";

extern const uint8_t assets_bin[] asm("_binary_assets_bin_start");

/* The panel's own refresh, set as near to 60 a second as it goes and then
 * followed: 54 idle lines and 320 seen ones, 16684 us. */
#define PORCH    54
#define LINES    (320 + PORCH)
#define ENDS     16500                       /* us into it, a picture has to be through */

static float   s_line_us = 16684.f / LINES;
static int64_t s_t0;                         /* when this picture's refresh began, at its first line */
static uint16_t *s_buf[2];
static int       s_at;

static std::mutex                        s_m;
static std::deque<std::function<void()>> s_posts;   /* under s_m */
struct ShowStats { int pictures, missed, max_us; };
static ShowStats                         s_st;

void show_post(std::function<void()> f)
{
    const std::lock_guard l(s_m);
    s_posts.push_back(std::move(f));
}

static ShowStats show_stats(bool clear)
{
    ShowStats r = s_st;
    if (clear) s_st = {};
    return r;
}

static int64_t s_wire_end;                   /* when what is on the wire will be through */

static uint16_t *buf(int n)
{
    int64_t at = esp_timer_get_time() + n / 8;
    if (at < s_wire_end) at = s_wire_end;
    if (at + n * 2 / 5 + 40 > s_t0 + ENDS) return nullptr;
    /* The one that is not on the wire; the wire's is let go when the next starts. */
    s_at ^= 1;
    return s_buf[s_at];
}

/* A piece goes out when the refresh has passed it, so that no picture is seen half
 * changed: what is drawn now is shown whole by the next refresh. Not when that would
 * cost the rate. */
static void IRAM_ATTR send(int x, int y, int w, int h, const uint16_t *px)
{
    const float   takes = w * h * .4f + 26;
    const int64_t clear = s_t0 + (int64_t)((y + h) * s_line_us - takes);
    const int64_t last  = s_t0 + (int64_t)(LINES * s_line_us - gfx_left() * .5f) - 2600;
    const int64_t until = clear < last ? clear : last;

    lcd_wait();
    const int64_t now = esp_timer_get_time();
    if (until > now) esp_rom_delay_us((uint32_t)(until - now));
    lcd_send(x, y, w, h, px);
    s_wire_end = esp_timer_get_time() + w * h * 2 / 5;
}

esp_err_t show_init(void)
{
    for (auto &b : s_buf) b = (uint16_t *)heap_caps_malloc(GFX_BLOCK * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    if (!s_buf[0] || !s_buf[1]) return ESP_ERR_NO_MEM;

    gfx_init(assets_bin);

    esp_err_t e = lcd_init();
    if (e == ESP_OK) lcd_porch(PORCH);
    return e;
}

/* Where the refresh is, from the panel itself; between looks, by the clock. */
static void follow(void)
{
    const int64_t a    = esp_timer_get_time();
    const int     line = lcd_line();
    const int64_t at   = (a + esp_timer_get_time()) / 2;
    const float   per  = LINES * s_line_us;

    float off = (float)(at - s_t0) - line * s_line_us;       /* > 0: it began later than thought */
    while (off > per / 2) off -= per;
    while (off < -per / 2) off += per;
    if (line >= LINES || line < 0) return;
    if (off > 400 || off < -400) s_t0 += (int64_t)off;       /* lost: there at once */
    else s_t0 += (int64_t)(off * .15f);
}

void show_run(void)
{
    int     n = 0, shown = 0, picture = 0, secs = 0;
    int64_t second = esp_timer_get_time();

    while (true) {
        const float per = LINES * s_line_us;

        /* The next refresh that can still be met. */
        s_t0 += (int64_t)per;
        int64_t now = esp_timer_get_time();
        if (now - s_t0 > 3000) {
            const int skip = (int)((now - s_t0) / per) + 1;
            if (s_st.pictures && now - s_t0 < 1000000) s_st.missed += skip;
            s_t0 += (int64_t)(skip * per);
        }
        while ((now = esp_timer_get_time()) < s_t0) {
            const int us = (int)(s_t0 - now);
            if (us > 2200) vTaskDelay(1); else esp_rom_delay_us(us);
        }
        follow();

        const int64_t begun = esp_timer_get_time();
        while (true) {
            std::function<void()> f;
            {
                const std::lock_guard l(s_m);
                if (s_posts.empty()) break;
                f = std::move(s_posts.front());
                s_posts.pop_front();
            }
            f();
        }
        int        x, y;
        const bool down = touch_get(&x, &y);
        ui_touch(down, x, y);
        ui_frame();
        gfx_end(buf, send);
        lcd_wait();
        if (picture++ == 1) lcd_light(true);     /* not before there is something to see */

        const int took = (int)(esp_timer_get_time() - begun);
        s_st.pictures++;
        if (took > s_st.max_us) s_st.max_us = took;
        n++;
        if (now - second >= 1000000) {
            shown  = (int)(n * 10000000LL / (now - second));
            second = now;
            n = 0;
            /* Once after the start, and whenever the rate was not kept. */
            if (++secs == 10 || (secs % 10 == 0 && s_st.missed)) {
                const ShowStats r = show_stats(true);
                ESP_LOGI(TAG, "%d.%d a second; in the last 10: %d pictures, %d missed, %d us at most", shown / 10, shown % 10, r.pictures, r.missed, r.max_us);
            }
        }
    }
}
