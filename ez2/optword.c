/* The in-game option table. See optword.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "optword.h"

#include "rng.h"

#include <stddef.h>

static void set(ez2_optwords *w, int i, int v)
{
    /* set_4184e0 @0x4184e0: the a half only */
    w->a[i] = v;
}

int ez2_optwords_publish(ez2_optwords *w, const ez2_optword_select *sel)
{
    int m = sel->mode_index;
    int reverse = 0;

    /* src/songselectupdate2.cpp:1226 on, statement for statement. */
    w->b[EZ2_OW_RUNG] = 7;                              /* g_1b2e914 = 7 */
    set(w, EZ2_OW_0F, 0);                               /* g_37dcebc: no writer */
    set(w, EZ2_OW_PUZZLE, 0);                           /* g_37dcec0: no writer */
    set(w, EZ2_OW_BGA_8, sel->bga == 1);
    set(w, EZ2_OW_FADE_OUT, 0);
    set(w, EZ2_OW_FADE_IN, 0);
    set(w, EZ2_OW_BLINK, 0);
    set(w, EZ2_OW_COVER, 0);
    switch (sel->fader) {
    case 1: set(w, EZ2_OW_FADE_OUT, 1); break;
    case 2: set(w, EZ2_OW_FADE_IN, 1);  break;
    case 3: set(w, EZ2_OW_BLINK, 1);    break;
    case 4: set(w, EZ2_OW_COVER, 1);    break;
    }
    set(w, EZ2_OW_RANDOM, 0);
    set(w, EZ2_OW_SRANDOM, 0);
    set(w, EZ2_OW_PS, 0);
    set(w, EZ2_OW_MRANDOM, 0);
    set(w, EZ2_OW_MIRROR, 0);
    set(w, EZ2_OW_MIRROR_A, 0);
    set(w, EZ2_OW_ROTATE, 0);
    set(w, EZ2_OW_HRANDOM, 0);
    set(w, EZ2_OW_1E, 0);
    set(w, EZ2_OW_KEY, 0);
    set(w, EZ2_OW_SP, 0);
    switch (sel->order) {
    case 2:  set(w, EZ2_OW_SRANDOM, 1);  break;
    case 3:  set(w, EZ2_OW_PS, 1);       break;
    case 4:
        /* FR: the same word as RANDOM, with a side flag (g_1b2ef38 /
         * g_1b2ebbc) that ez2/noteorder.c already models by mode. */
        (void)m;
        set(w, EZ2_OW_RANDOM, 1);
        break;
    case 1:  set(w, EZ2_OW_RANDOM, 1);   break;
    case 5:  set(w, EZ2_OW_MRANDOM, 1);  break;
    case 6:  set(w, EZ2_OW_HRANDOM, 1);  break;
    case 7:  set(w, EZ2_OW_MIRROR, 1);   break;
    case 8:  set(w, EZ2_OW_MIRROR_A, 1); break;
    case 9:  set(w, EZ2_OW_KEY, 1);      break;
    case 10: set(w, EZ2_OW_SP, 1);       break;
    }
    set(w, EZ2_OW_4D, 0);
    set(w, EZ2_OW_5D, 0);
    if (m == 12)                                        /* g_1b2eb6c != 0 */
        w->b[EZ2_OW_RUNG] = sel->cv2_speed;
    switch (sel->panel) {
    case 1:
        reverse = 1;
        break;
    case 2:
        set(w, EZ2_OW_4D, 1);
        break;
    case 3:
        set(w, EZ2_OW_5D, 1);
        break;
    case 0:
        set(w, EZ2_OW_20, 0);
        set(w, EZ2_OW_21, 0);
        set(w, EZ2_OW_4D, 0);
        set(w, EZ2_OW_5D, 0);
        break;
    }
    set(w, EZ2_OW_BOMB, 0);
    return reverse;
}

int ez2_optwords_rung(const ez2_optwords *w)
{
    return w->b[EZ2_OW_RUNG];
}

int ez2_rung_step(int rung, int dir, int cv2)
{
    if (!cv2)
        return rung;
    if (dir > 0) {
        rung++;
        if (rung >= 0x15)
            rung = 0x14;
    } else if (dir < 0) {
        rung--;
        if (rung < 0)
            rung = 0;
    }
    return rung;
}

/* fadeAlpha @0x427050 */
static int fade_alpha(int elapsed, int period)
{
    int t = (int)((48.0f / (float)period) * (float)elapsed);
    int half = period / 2;
    int v = (t >= half) ? 255 : t * 255 / half;

    return 255 - v;
}

static unsigned int white(int alpha)
{
    return ((unsigned int)alpha << 24) | 0xffffffu;
}

unsigned int ez2_optwords_note_color(const ez2_optwords *w, unsigned int now,
                                     unsigned int to, unsigned int period)
{
    if (period == 0)
        return 0xffffffffu;
    if (w->a[EZ2_OW_FADE_OUT]) {
        int p = (int)period;
        int t = (int)((48.0f / (float)p) * (float)(int)(to - now)) - p / 8;
        int half = p / 2;
        int alpha;

        if (t >= half)
            alpha = 0xff;
        else if (t < 0)
            alpha = 0;
        else
            alpha = t * 255 / half;
        return white(alpha);
    }
    if (w->a[EZ2_OW_FADE_IN])
        return white(fade_alpha((int)(to - now), (int)period));
    if (w->a[EZ2_OW_BLINK]) {
        /* unsigned throughout, as the original's arm is */
        unsigned int pos = now % period;
        int v = (int)(pos * 255u * 2u / period) - 1;
        int alpha;

        v = (v < 0) ? 0 : v;
        alpha = 255 - v;
        if (alpha < 0)
            alpha = 0;
        return white(alpha);
    }
    return 0xffffffffu;
}

int ez2_optwords_hold_debit(const ez2_optwords *w)
{
    return w->a[EZ2_OW_SRANDOM] ? 0x18 : 0xc;
}

float ez2_optwords_lane_factor(void)
{
    return (float)(ez2_rand() % 1000) * 0.002f + 0.5f;
}

float ez2_optwords_note_rate(void)
{
    return (float)(ez2_rand() % 100) * 0.01f + 1.0f;
}
