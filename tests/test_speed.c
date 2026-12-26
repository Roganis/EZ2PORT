/* The speed modifier - two models, one per mode family.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Entirely self-contained: this is a table and two clamps read off the
 * original, so there is nothing to check it against but itself.
 */
#include "../ez2/speed.h"

#include <stdio.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static void test_table(void)
{
    int i;
    int even = 1;

    check(EZ2_SPEED_STEPS == 21,
          "twenty-one steps, matching the twenty-one Effector_Speed textures");
    check(ez2_speed_multiplier(0) == 0.25f, "the slowest is a quarter speed");
    check(ez2_speed_multiplier(20) == 5.25f, "the fastest is 5.25x");
    check(ez2_speed_multiplier(EZ2_SPEED_DEFAULT) == 1.5f,
          "and the default index is 1.5x");

    for (i = 1; i < EZ2_SPEED_STEPS; i++) {
        float d = ez2_speed_multiplier(i) - ez2_speed_multiplier(i - 1);
        if (d < 0.2499f || d > 0.2501f)
            even = 0;
    }
    check(even, "every step is a quarter - no gaps and no doubling");

    check(ez2_speed_multiplier(-1) == 0.0f &&
          ez2_speed_multiplier(EZ2_SPEED_STEPS) == 0.0f,
          "an index off the end is nothing, not a read past the table");

    check(ez2_speed_percent(0) == 25 && ez2_speed_percent(20) == 525,
          "the percent form is exact - every step is a multiple of 25, so "
          "there is nothing to round");
}

static void test_stepping(void)
{
    int max = EZ2_SPEED_STEPS - 1;

    check(ez2_speed_step(0, -1, max) == 0, "stepping below the slowest holds");
    check(ez2_speed_step(20, 1, max) == 20, "and above the fastest holds");
    check(ez2_speed_step(5, 1, max) == 6 && ez2_speed_step(5, -1, max) == 4,
          "otherwise it moves one step");

    /* StreetMix1st offers four speeds, not twenty-one (@0x422f96). */
    check(ez2_speed_step(3, 1, EZ2_SPEED_MAX_1ST) == 3,
          "StreetMix1st stops at index 3 - it has only four speeds");
    check(ez2_speed_step(20, 0, EZ2_SPEED_MAX_1ST) == EZ2_SPEED_MAX_1ST,
          "and an index already past its ceiling is brought back to it");
}

/* WHICH MODEL A MODE USES - the correction of 2026-08-30. m422f20 @0x422f20
   gates on the CV2 flag: not CV2 takes the percent, CV2 takes the index. This
   file used to encode the opposite through its naming alone. */
static void test_which_model(void)
{
    int m, idx = 0, pct = 0;

    for (m = 0; m < 14; m++) {
        if (ez2_speed_uses_index(m)) idx++; else pct++;
    }
    check(idx == 1 && ez2_speed_uses_index(12),
          "CV2Mix ALONE runs the 0..20 index");
    check(pct == 13 && !ez2_speed_uses_index(0) && !ez2_speed_uses_index(2) &&
          !ez2_speed_uses_index(10) && !ez2_speed_uses_index(11),
          "and every other mode runs the 50..999 percent");

    /* The readout's two spellings agree at the forced scale, which is why
       the split is invisible outside the course modes. */
    check(ez2_scroll_bpm(150, 250) == 375,
          "150 BPM at 250%% scrolls as 375 - the plain spelling");
    check(ez2_scroll_bpm_scaled(150, 250, 1.6f) == ez2_scroll_bpm(150, 250),
          "and the MeasureScale spelling equals it at 1.6 (1.6 * 0.625 == 1)");
    check(ez2_scroll_bpm_scaled(150, 250, 2.0f) == 468,
          "a course mode's own scale moves it - 2.0 gives 468");

    /* C3 - WHICH spelling a mode takes (@0x41e620's `g_modeIndex != 0..5,
       10, 11` test), against the scale @0x420640 publishes. */
    check(ez2_readout_bpm(7, 150, 250, 1.8f) == 421,
          "RadioMix at MeasureScale 1.8: 150 BPM at 250%% reads 421 - the "
          "port showed 375 in every mode");
    check(ez2_readout_bpm(0, 150, 250, 1.8f) == 375 &&
          ez2_readout_bpm(11, 150, 250, 1.8f) == 375,
          "5KeyMix and ScratchMix take the plain form whatever the scale");
    check(ez2_readout_bpm(12, 150, 250, 1.8f) == 375,
          "and CV2 reads g_1b2eae0 as the forced 1.6 - modes 6..9 alone "
          "publish the file's own");
}

/* THE ONE PER-SONG RULE - m422f20's step-down arm, CV2 branch. */
static void test_song_floor(void)
{
    check(ez2_speed_min_index("11ambit") == 2,
          "11ambit's speed index cannot go below 2");
    check(ez2_speed_min_index("11AMBIT") == 2,
          "and the comparison is _stricmp, so case does not matter");
    check(ez2_speed_min_index("11ambit2") == 0 &&
          ez2_speed_min_index("11ambi") == 0 &&
          ez2_speed_min_index("6dancewith") == 0 &&
          ez2_speed_min_index(0) == 0,
          "no other song has a floor, and a near miss is not a match");

    check(ez2_speed_step_song(3, -1, 20, "11ambit") == 2 &&
          ez2_speed_step_song(2, -1, 20, "11ambit") == 2,
          "so stepping down stops at 2 there");
    check(ez2_speed_step_song(2, -1, 20, "6dancewith") == 1 &&
          ez2_speed_step_song(0, -1, 20, "6dancewith") == 0,
          "while everything else runs down to 0");
    check(ez2_speed_step_song(20, 1, 20, "11ambit") == 20,
          "and the ceiling is untouched by it");
}

static void test_percent(void)
{
    check(ez2_speed_step_percent(EZ2_SPEED_PCT_DEFAULT, 1) == 275 &&
          ez2_speed_step_percent(EZ2_SPEED_PCT_DEFAULT, -1) == 225,
          "CV2Mix steps its percent by 25");
    check(ez2_speed_step_percent(EZ2_SPEED_PCT_MIN, -1) == EZ2_SPEED_PCT_MIN,
          "and clamps at 50");
    check(ez2_speed_step_percent(990, 1) == EZ2_SPEED_PCT_MAX,
          "and at 999 - which is NOT a multiple of 25");
    check(ez2_speed_step_percent(EZ2_SPEED_PCT_MAX, -1) == 975,
          "so the step down FROM the ceiling is 24, not 25, which is what "
          "puts the sequence back on multiples of 25 (@0x422fe3)");
}

static void test_step_by(void)
{
    check(ez2_speed_step_by(250, 1) == 251 && ez2_speed_step_by(250, -1) == 249,
          "the START+turntable dial steps by 1 (commands 0x22/0x23)");
    check(ez2_speed_step_by(250, 10) == 260 && ez2_speed_step_by(250, -10) == 240,
          "START + keys 4/2 step by 10 (commands 0x24/0x25)");
    check(ez2_speed_step_by(990, 25) == EZ2_SPEED_PCT_MAX,
          "the +25 arm clamps at 999");
    check(ez2_speed_step_by(EZ2_SPEED_PCT_MAX, -25) == 975,
          "and every big step down from the ceiling takes one less - "
          "999 to 975 (@0x422fe3)");
    check(ez2_speed_step_by(EZ2_SPEED_PCT_MAX, -10) == 990,
          "the -10 arm too - 999 to 990, not 989 (@0x4230a6)");
    check(ez2_speed_step_by(EZ2_SPEED_PCT_MAX, -1) == 998,
          "but the dial's -1 is plain - the grid rule is for the big steps");
    check(ez2_speed_step_by(EZ2_SPEED_PCT_MIN, -10) == EZ2_SPEED_PCT_MIN,
          "and the floor holds at 50");
}

static void test_scroll(void)
{
    check(ez2_scroll_bpm(150, 250) == 375,
          "a 150 BPM chart at 2.5x scrolls as if it were 375 BPM");
    check(ez2_scroll_bpm(111, 25) == 27,
          "and the division TRUNCATES - 27.75 is 27, not 28");
    check(ez2_scroll_bpm(0, 250) == 0, "a zero BPM scrolls nowhere");
}

/* A card's speed is the readout: the percent for it, song by song. */
static void test_percent_for(void)
{
    int bpm, p, near_ = 1, home = 1;

    check(ez2_speed_percent_for(0, 150, 375, 1.6f) == 250, "375 is 250% at 150 BPM");
    check(ez2_speed_percent_for(0, 200, 375, 1.6f) == 187, "...and 187% at 200: 374, where 188 is 376, the lower of two as near");
    check(ez2_speed_percent_for(0, 60, 900, 1.6f) == 999, "a slow song stops at the ceiling");
    check(ez2_speed_percent_for(0, 300, 100, 1.6f) == 50, "...and a fast one at the floor");
    check(ez2_speed_percent_for(0, 0, 375, 1.6f) == 0 && ez2_speed_percent_for(0, 150, 0, 1.6f) == 0,
          "nothing to go by is 0");
    check(ez2_speed_percent_for(6, 150, 375, 0.8f) == 500, "a course's readout has its MeasureScale in it");
    for (bpm = 60; bpm <= 400; bpm++) {
        for (p = 100; p <= 500; p += 25)            /* its own number gives the same speed back */
            if (ez2_scroll_bpm(bpm, ez2_speed_percent_for(0, bpm, ez2_scroll_bpm(bpm, p), 1.6f)) !=
                ez2_scroll_bpm(bpm, p))
                home = 0;
        p = ez2_scroll_bpm(bpm, ez2_speed_percent_for(0, bpm, 450, 1.6f)) - 450;
        if (p * 100 > bpm + 100 || p * 100 < -bpm - 100)
            near_ = 0;
    }
    check(home, "a number read off a song is that song's again");
    check(near_, "every tempo comes within a percent's step of it");
}

int main(void)
{
    test_table();
    test_stepping();
    test_percent();
    test_which_model();
    test_song_floor();
    test_step_by();
    test_scroll();
    test_percent_for();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
