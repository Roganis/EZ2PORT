/* The speed modifier — how fast the notes scroll.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * THERE ARE TWO MODELS, not one with two ranges, and which applies depends on
 * the mode. Both are read off the effector's key handler @0x422f30.
 *
 * ---- the twelve normal modes: an INDEX ------------------------------------
 *
 * `g_speedIndex` @0x1b2e914 runs 0..20 and indexes a table of 21 floats at
 * **0x48e6c8**, read at @0x41cca3. They are
 *
 *     0.25, 0.5, 0.75, 1.0, ... 5.25        — 0.25 to 5.25, step 0.25
 *
 * which matches the twenty-one `Effector_Speed_%02d` textures the effector
 * loads. Stepping is clamped to 20 (@0x422f8a), and to **3** when the CV2
 * sub-mode is StreetMix1st (@0x422f96) — that layout offers only four speeds.
 * The default is index 5 (1.5x) at @0x4241b3, though @0x448a41 sets 7 (2.0x)
 * on another path.
 *
 * ---- CV2Mix: a PERCENT ----------------------------------------------------
 *
 * `g_speedPercent` @0x1b2e890 runs 50..999 in steps of 25 (@0x422f4d and
 * @0x422fe3), so 0.50x to 9.99x — a finer and much wider range than the index
 * gives. Its default is 250 (2.5x).
 *
 * ---- what the scroll rate actually is -------------------------------------
 *
 * `update2` @0x41e76e computes
 *
 *     scrollBpm = songBpm * speedPercent / 100          (integer division)
 *
 * so the effector's readout is a BPM, not a multiplier: a 150 BPM chart at
 * 2.5x scrolls as if it were 375 BPM. The division truncates.
 */
#ifndef EZ2_SPEED_H
#define EZ2_SPEED_H

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_SPEED_STEPS        21    /* the table at 0x48e6c8 */
#define EZ2_SPEED_DEFAULT      5     /* 1.5x, @0x4241b3 */
#define EZ2_SPEED_MAX_1ST      3     /* StreetMix1st stops here, @0x422f96 */

#define EZ2_SPEED_PCT_MIN      50    /* CV2Mix, @0x422ffb */
#define EZ2_SPEED_PCT_MAX      999   /* @0x422f62 */
#define EZ2_SPEED_PCT_STEP     25
#define EZ2_SPEED_PCT_DEFAULT  250

/* The multiplier for an index, or 0 outside 0..20. */
float ez2_speed_multiplier(int index);

/* The same as the percent the scroll formula wants: 0.25x is 25. Exact,
 * because every step is a multiple of 0.25. */
int   ez2_speed_percent(int index);

/* Step an index up or down by `delta`, clamped. `max_index` is
 * EZ2_SPEED_STEPS - 1 normally and EZ2_SPEED_MAX_1ST for StreetMix1st. */
int   ez2_speed_step(int index, int delta, int max_index);

/* Step a CV2 percent, clamped to 50..999. The original's step DOWN from the
 * ceiling is 24 rather than 25 (@0x422fe3), which is what keeps the sequence
 * on multiples of 25 after a clamp to 999. */
int   ez2_speed_step_percent(int percent, int delta);

/* The general step out of the effector sink @0x422f20: the dial is +/-1
 * (commands 0x22/0x23), START+keys 4/2 are +/-10 (0x24/0x25), and the
 * effector pair's +/-25 lives above. Any negative step bigger than one
 * takes one less from the 999 ceiling. Clamped to [50, 999]. */
int   ez2_speed_step_by(int percent, int delta);

/* What the effector's readout shows, and what the notes move at:
 * `songBpm * percent / 100`, truncating, exactly as @0x41e76e does it. */
int   ez2_scroll_bpm(int song_bpm, int percent);

#ifdef __cplusplus
}
#endif

#endif /* EZ2_SPEED_H */
