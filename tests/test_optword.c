/* The in-game option table - the publish, the rung, the fader colours.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Every expected value is worked by hand from the decomp's C (the publish at
 * src/songselectupdate2.cpp:1226, Panel::m4270a0 @0x4270a0, fadeAlpha
 * @0x427050, m42ee40 @0x42ee40) or read from the image (the ladder at
 * 0x490228), so these pin the transcription, not the port against itself.
 */
#include "../ez2/optword.h"
#include "../ez2/rng.h"
#include "../ez2/speed.h"

#include <stdio.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static int publish(ez2_optwords *w, int mode, int fader, int order,
                   int panel, int cv2_speed)
{
    ez2_optword_select sel;

    memset(&sel, 0, sizeof sel);
    sel.mode_index = mode;
    sel.fader = fader;
    sel.order = order;
    sel.panel = panel;
    sel.cv2_speed = cv2_speed;
    return ez2_optwords_publish(w, &sel);
}

static int count_on(const ez2_optwords *w)
{
    int i, n = 0;

    for (i = 0; i < EZ2_OPTWORDS; i++)
        n += w->a[i] != 0;
    return n;
}

static void test_publish(void)
{
    ez2_optwords w;
    static const struct { int value, word; } kOrder[] = {
        { 1, EZ2_OW_RANDOM },  { 2, EZ2_OW_SRANDOM },  { 3, EZ2_OW_PS },
        { 4, EZ2_OW_RANDOM },  { 5, EZ2_OW_MRANDOM },  { 6, EZ2_OW_HRANDOM },
        { 7, EZ2_OW_MIRROR },  { 8, EZ2_OW_MIRROR_A }, { 9, EZ2_OW_KEY },
        { 10, EZ2_OW_SP },
    };
    int i, ok;

    memset(&w, 0, sizeof w);
    check(publish(&w, 1, 0, 0, 0, 0) == 0 && count_on(&w) == 0,
          "nothing chosen publishes nothing");
    check(ez2_optwords_rung(&w) == 7,
          "outside CV2Mix the rung is g_1b2e914's seed, 7");

    publish(&w, 12, 0, 0, 0, 1);
    check(ez2_optwords_rung(&w) == 1,
          "in CV2Mix the rung is the select's dial (update2 :1297)");

    publish(&w, 1, 1, 0, 0, 0);
    check(w.a[EZ2_OW_FADE_OUT] && count_on(&w) == 1, "fader 1 is FADE OUT, word 0");
    publish(&w, 1, 2, 0, 0, 0);
    check(w.a[EZ2_OW_FADE_IN] && count_on(&w) == 1,
          "fader 2 is FADE IN, word 1 - and republishing cleared word 0");
    publish(&w, 1, 3, 0, 0, 0);
    check(w.a[EZ2_OW_BLINK] && count_on(&w) == 1, "fader 3 is BLINK, word 2");

    ok = 1;
    for (i = 0; i < (int)(sizeof kOrder / sizeof kOrder[0]); i++) {
        publish(&w, 1, 0, kOrder[i].value, 0, 0);
        if (!w.a[kOrder[i].word] || count_on(&w) != 1)
            ok = 0;
    }
    check(ok, "each arrangement value sets exactly its effect word "
              "(the same ids ez2/noteorder.h dispatches)");

    check(publish(&w, 1, 0, 0, 1, 0) == 1 && count_on(&w) == 0,
          "panel 1 is REVERSE: a director flag, not a word");
    check(publish(&w, 1, 0, 0, 2, 0) == 0 && w.a[EZ2_OW_4D] &&
          count_on(&w) == 1, "panel 2 is 4D, word 6");
    check(publish(&w, 1, 0, 0, 3, 0) == 0 && w.a[EZ2_OW_5D] &&
          count_on(&w) == 1, "panel 3 is 5D, word 7 - and 4D is cleared");

    w.a[EZ2_OW_PUZZLE] = w.a[EZ2_OW_ROTATE] = 1;
    publish(&w, 1, 0, 0, 0, 0);
    check(!w.a[EZ2_OW_PUZZLE] && !w.a[EZ2_OW_ROTATE],
          "the puzzle and rotate words are published off - nothing on a "
          "select screen writes g_37dcec0");
}

static void test_rung(void)
{
    check(ez2_speed_rate(0) == 1.0f && ez2_speed_rate(1) == 1.5f &&
          ez2_speed_rate(2) == 2.0f && ez2_speed_rate(3) == 2.25f,
          "the scroll ladder opens 1, 1.5, 2, then quarters (0x490228)");
    check(ez2_speed_rate(18) == 6.0f && ez2_speed_rate(19) == 10.0f &&
          ez2_speed_rate(20) == 99.0f,
          "and ends 6, 10, 99");
    check(ez2_speed_rate(-1) == 0.0f && ez2_speed_rate(21) == 0.0f,
          "a rung off the table is nothing");

    check(ez2_rung_step(20, 1, 1) == 20 && ez2_rung_step(0, -1, 1) == 0,
          "the rung clamps to 0..20 (m42ee40)");
    check(ez2_rung_step(3, 1, 1) == 4,
          "and has no StreetMix1st stop - that clamp is the effector's");
    check(ez2_rung_step(5, 1, 0) == 5 && ez2_rung_step(5, -1, 0) == 5,
          "outside CV2Mix the speed keys leave the rung alone");
}

static void test_fade(void)
{
    ez2_optwords w;
    const unsigned P = 192;   /* a 48-tick beat, x4 */

    memset(&w, 0, sizeof w);
    check(ez2_optwords_note_color(&w, 0, 500, P) == 0xffffffffu,
          "no fader: opaque white");

    w.a[EZ2_OW_FADE_OUT] = 1;
    check(ez2_optwords_note_color(&w, 1000, 1000, P) == 0x00ffffffu,
          "FADE OUT: gone on the line");
    check(ez2_optwords_note_color(&w, 1000, 1192, P) == 0x3fffffffu,
          "FADE OUT: a beat out, t = 48 - 24 = 24 -> 24*255/96 = 63");
    check(ez2_optwords_note_color(&w, 1000, 1768, P) == 0xffffffffu,
          "FADE OUT: four beats out, fully there");

    memset(&w, 0, sizeof w);
    w.a[EZ2_OW_FADE_IN] = 1;
    check(ez2_optwords_note_color(&w, 1000, 1000, P) == 0xffffffffu,
          "FADE IN: fully there on the line");
    check(ez2_optwords_note_color(&w, 1000, 1192, P) == 0x80ffffffu,
          "FADE IN: a beat out, 255 - 48*255/96 = 128");
    check(ez2_optwords_note_color(&w, 1000, 1384, P) == 0x00ffffffu,
          "FADE IN: two beats out, not there yet");

    memset(&w, 0, sizeof w);
    w.a[EZ2_OW_BLINK] = 1;
    check(ez2_optwords_note_color(&w, 192 * 3, 0, P) == 0xffffffffu,
          "BLINK: on the beat, lit");
    check(ez2_optwords_note_color(&w, 192 * 3 + 48, 0, P) == 0x81ffffffu,
          "BLINK: a quarter in, 255 - (48*510/192 - 1) = 129");
    check(ez2_optwords_note_color(&w, 192 * 3 + 100, 0, P) == 0x00ffffffu,
          "BLINK: past half the beat, dark");

    w.a[EZ2_OW_FADE_OUT] = 1;
    check(ez2_optwords_note_color(&w, 1000, 1000, P) == 0x00ffffffu,
          "the ladder tests FADE OUT first");
}

static void test_hold_and_random(void)
{
    ez2_optwords w;
    float f, r;

    memset(&w, 0, sizeof w);
    check(ez2_optwords_hold_debit(&w) == 12, "a hold bar is drawn 12 short");
    w.a[EZ2_OW_SRANDOM] = 1;
    check(ez2_optwords_hold_debit(&w) == 24, "and 24 short under SRANDOM (+0x494)");

    /* MSVC's rand() from seed 1: 41, 18467, ... */
    ez2_srand(1);
    f = ez2_optwords_lane_factor();
    r = ez2_optwords_note_rate();
    check(f > 0.5819f && f < 0.5821f, "4D: 41 % 1000 * 0.002 + 0.5 = 0.582");
    check(r > 1.6699f && r < 1.6701f, "5D: 18467 % 100 * 0.01 + 1 = 1.67");
}

int main(void)
{
    test_publish();
    test_rung();
    test_fade();
    test_hold_and_random();
    if (failures) {
        printf("FAILED: %d\n", failures);
        return 1;
    }
    printf("PASSED\n");
    return 0;
}
