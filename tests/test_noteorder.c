/* The note-order shuffles.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The properties tested here are the ones read off the binary, not the ones
 * that would make a shuffle "good": the same-half constraint, the vetoes, the
 * bounded retry, and above all that a note is never lost or duplicated.
 */
#include "../ez2/noteorder.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

/* A chart with `tracks` tracks; track t gets notes at the given ticks, each
 * tagged with its origin in key_index so a swap can be followed. */
static void build_chart(ez2_chart *c, int tracks)
{
    memset(c, 0, sizeof *c);
    c->track_count = tracks;
    c->ticks_per_measure = 192;
    c->tracks = (ez2_track *)calloc((size_t)tracks, sizeof *c->tracks);
}

static void add_note(ez2_chart *c, int t, unsigned tick, unsigned short tag)
{
    ez2_track *tr = &c->tracks[t];
    tr->notes = (ez2_note *)realloc(tr->notes,
                                    (size_t)(tr->note_count + 1) * sizeof *tr->notes);
    memset(&tr->notes[tr->note_count], 0, sizeof *tr->notes);
    tr->notes[tr->note_count].tick = tick;
    tr->notes[tr->note_count].type = EZ2_NOTE_NOTE;
    tr->notes[tr->note_count].key_index = tag;
    tr->note_count++;
}

static void free_chart(ez2_chart *c)
{
    int i;
    for (i = 0; i < c->track_count; i++)
        free(c->tracks[i].notes);
    free(c->tracks);
}

static int total_notes(const ez2_chart *c)
{
    int i, n = 0;
    for (i = 0; i < c->track_count; i++)
        n += c->tracks[i].note_count;
    return n;
}

static void test_locked(void)
{
    check(ez2_note_order_locked(15) && ez2_note_order_locked(17) &&
          ez2_note_order_locked(23) && ez2_note_order_locked(25),
          "the four ids @0x421490 returns 1 for are vetoed");
    check(!ez2_note_order_locked(16) && !ez2_note_order_locked(18) &&
          !ez2_note_order_locked(24),
          "and their neighbours are not - the set is not a range");
    check(!ez2_note_order_locked(14) && !ez2_note_order_locked(26) &&
          !ez2_note_order_locked(0) && !ez2_note_order_locked(9999),
          "anything outside 15..25 falls through the range check to 0");
    check(!ez2_note_order_locked(-1),
          "and an unmapped lane (-1) is never vetoed, so a caller that has no "
          "control ids yet gets the full shuffle rather than none of it");
}

/* HALF's whole point: both picks land in the same half. */
static void test_half_stays_in_one_half(void)
{
    ez2_lane_map lm;
    ez2_rng rng = EZ2_RNG_INIT;
    int i, both_halves_seen_lower = 0, seen_upper = 0, bad = 0;

    memset(&lm, 0, sizeof lm);
    lm.count = 8;
    for (i = 0; i < 8; i++) { lm.track[i] = 3 + i; lm.control[i] = -1; }

    for (i = 0; i < 400; i++) {
        int a, b;
        if (!ez2_note_order_pick(&lm, EZ2_ORDER_HALF, &rng, 0, 64, &a, &b))
            continue;
        if ((a < 4) != (b < 4))
            bad++;
        if (a < 4) both_halves_seen_lower = 1; else seen_upper = 1;
    }
    check(bad == 0,
          "HALF never pairs a lower-half lane with an upper-half one - the "
          "same-half property is what ties it to HRANDOM");
    check(both_halves_seen_lower && seen_upper,
          "and it does use both halves, so the constraint is not just a stuck "
          "generator");
}

static void test_plain_and_inner_range(void)
{
    ez2_lane_map lm;
    ez2_rng rng = EZ2_RNG_INIT;
    int i, maxseen = -1, cross = 0;

    memset(&lm, 0, sizeof lm);
    lm.count = 8;
    for (i = 0; i < 8; i++) { lm.track[i] = 3 + i; lm.control[i] = -1; }

    for (i = 0; i < 400; i++) {
        int a, b;
        if (!ez2_note_order_pick(&lm, EZ2_ORDER_INNER, &rng, 0, 64, &a, &b))
            continue;
        if (a > maxseen) maxseen = a;
        if (b > maxseen) maxseen = b;
    }
    check(maxseen >= 0 && maxseen <= 5,
          "INNER draws from n-2, so the last two lanes never come up - the "
          "cheap form of the same exclusion the veto does by id");

    ez2_rng_seed(&rng, 1);
    maxseen = -1;
    for (i = 0; i < 400; i++) {
        int a, b;
        if (!ez2_note_order_pick(&lm, EZ2_ORDER_PLAIN, &rng, 0, 64, &a, &b))
            continue;
        if (a > maxseen) maxseen = a;
        if (b > maxseen) maxseen = b;
        if ((a < 4) != (b < 4)) cross = 1;
    }
    check(maxseen == 7, "PLAIN reaches every lane, including the last");
    check(cross, "and it crosses the halves, which is what separates it from "
                 "HALF");
}

static void test_rejections(void)
{
    ez2_lane_map lm;
    ez2_rng rng = EZ2_RNG_INIT;
    ez2_order_state st = EZ2_ORDER_STATE_INIT;
    int i, a, b, hits = 0;

    memset(&lm, 0, sizeof lm);
    lm.count = 4;
    for (i = 0; i < 4; i++) { lm.track[i] = 3 + i; lm.control[i] = -1; }

    /* Veto two of the four and no draw may name them. */
    lm.control[1] = 15;
    lm.control[3] = 25;
    for (i = 0; i < 200; i++) {
        if (!ez2_note_order_pick(&lm, EZ2_ORDER_PLAIN, &rng, 0, 64, &a, &b))
            continue;
        hits++;
        if (a == 1 || a == 3 || b == 1 || b == 3) {
            check(0, "a vetoed lane was drawn");
            return;
        }
    }
    check(hits > 0, "a vetoed lane is never drawn (and some draw succeeded)");

    /* Two lanes sharing a track can never pair with each other. */
    memset(&lm, 0, sizeof lm);
    lm.count = 2;
    lm.track[0] = lm.track[1] = 7;
    lm.control[0] = lm.control[1] = -1;
    check(!ez2_note_order_pick(&lm, EZ2_ORDER_PLAIN, &rng, 0, 64, &a, &b),
          "two lanes on the SAME TRACK are rejected, and the draw gives up "
          "after its retries rather than spinning");

    /* The LOCKED lane is refused - the one the lane-swap option moved the
     * scratch to, not the previous step's picks. See ez2_order_state. */
    memset(&lm, 0, sizeof lm);
    lm.count = 4;
    for (i = 0; i < 4; i++) { lm.track[i] = 3 + i; lm.control[i] = -1; }
    st.have_lock = 1; st.locked = 1;
    for (i = 0; i < 200; i++) {
        if (!ez2_note_order_pick(&lm, EZ2_ORDER_PLAIN, &rng, &st, 64, &a, &b))
            continue;
        if (a == 1 || b == 1) {
            check(0, "the locked lane was drawn");
            return;
        }
    }
    check(1, "the locked lane is never drawn");

    /* And with the flag clear it IS drawn - the lock is opt-in, so a port that
     * left the flag set would quietly shrink every mode by one lane. */
    st.have_lock = 0;
    {
        int seen = 0;
        for (i = 0; i < 200 && !seen; i++)
            if (ez2_note_order_pick(&lm, EZ2_ORDER_PLAIN, &rng, &st, 64,
                                    &a, &b) && (a == 1 || b == 1))
                seen = 1;
        check(seen, "and with the flag clear that lane is in play again");
    }
}

/* THE ONE THAT MATTERS: a shuffle moves notes, it does not lose them. */
static void test_swap_conserves_notes(void)
{
    ez2_chart c;
    int i, before, after, moved = 0;

    build_chart(&c, 24);
    /* Track 3 has three notes in the window, track 4 has ONE - the uneven
     * case, which a match-pairs-in-place swap would silently drop. */
    add_note(&c, 3, 10, 100);
    add_note(&c, 3, 20, 101);
    add_note(&c, 3, 30, 102);
    add_note(&c, 3, 99, 103);          /* outside the window */
    add_note(&c, 4, 20, 200);
    add_note(&c, 4, 99, 201);          /* outside the window */

    before = total_notes(&c);
    ez2_note_order_swap(&c, 3, 4, 0, 50);
    after = total_notes(&c);

    check(before == after,
          "an UNEVEN swap conserves every note - three notes against one, "
          "which is the case a naive pair-swap loses");
    check(c.tracks[3].note_count == 2 && c.tracks[4].note_count == 4,
          "and the counts follow the windows: 3 keeps its out-of-window note "
          "plus the one it received, 4 gets all three");

    for (i = 0; i < c.tracks[4].note_count; i++)
        if (c.tracks[4].notes[i].key_index >= 100 &&
            c.tracks[4].notes[i].key_index < 200)
            moved++;
    check(moved == 3, "all three of track 3's window notes arrived on track 4");

    for (i = 1; i < c.tracks[4].note_count; i++)
        if (c.tracks[4].notes[i].tick < c.tracks[4].notes[i - 1].tick) {
            check(0, "the result is still tick-ordered");
            free_chart(&c);
            return;
        }
    check(1, "the result is still tick-ordered");

    check(c.tracks[3].notes[c.tracks[3].note_count - 1].key_index == 103,
          "and a note outside the window is left where it was");

    free_chart(&c);
}

static void test_apply_conserves_and_bounds(void)
{
    ez2_chart c;
    ez2_lane_map lm;
    ez2_rng rng = EZ2_RNG_INIT;
    ez2_order_state st = EZ2_ORDER_STATE_INIT;
    int i, before, swaps;

    build_chart(&c, 24);
    memset(&lm, 0, sizeof lm);
    lm.count = 6;
    for (i = 0; i < 6; i++) {
        lm.track[i] = 3 + i;
        lm.control[i] = -1;
        add_note(&c, 3 + i, 10u * (unsigned)i, (unsigned short)(10 + i));
        add_note(&c, 3 + i, 500, (unsigned short)(90 + i));
    }
    before = total_notes(&c);

    swaps = ez2_note_order_apply(&c, &lm, EZ2_ORDER_PLAIN, &rng, &st, 0, 100);
    check(swaps > 0 && swaps <= EZ2_ORDER_STEPS,
          "apply makes at least one swap and never more than the sixteen the "
          "original's counter allows");
    check(total_notes(&c) == before,
          "and over a whole invocation not one note is lost or duplicated");

    free_chart(&c);
}

static void test_guards(void)
{
    ez2_lane_map lm;
    ez2_rng rng = EZ2_RNG_INIT;
    int a, b;

    memset(&lm, 0, sizeof lm);
    lm.count = 4;
    check(!ez2_note_order_pick(&lm, EZ2_ORDER_OFF, &rng, 0, 64, &a, &b),
          "OFF draws nothing");
    check(!ez2_note_order_pick(0, EZ2_ORDER_PLAIN, &rng, 0, 64, &a, &b) &&
          !ez2_note_order_pick(&lm, EZ2_ORDER_PLAIN, 0, 0, 64, &a, &b),
          "null arguments are refused rather than crashing");
    lm.count = 1;
    check(!ez2_note_order_pick(&lm, EZ2_ORDER_PLAIN, &rng, 0, 64, &a, &b),
          "a mode with one lane has nothing to swap");
    check(ez2_note_order_apply(0, &lm, EZ2_ORDER_PLAIN, &rng, 0, 0, 9) == 0,
          "and apply on a null chart is a no-op");
}

/* ------------------------------------------------------------------ options
 *
 * A 7-key 1P lane map, in the shape the shipped `.gds` files give: five keys,
 * the two low keys, the turntable and the pedal, with the control ids the
 * transforms actually test. Tracks are numbered so a mirror is easy to read. */
static void build_7key(ez2_lane_map *lm)
{
    static const int ids[]    = { 15, 10, 11, 12, 13, 14, 6, 7, 17 };
    static const int tracks[] = {  0,  1,  2,  3,  4,  5, 6, 7,  8 };
    int i;

    memset(lm, 0, sizeof *lm);
    lm->count = (int)(sizeof ids / sizeof ids[0]);
    for (i = 0; i < lm->count; i++) {
        lm->control[i] = ids[i];
        lm->track[i]   = tracks[i];
    }
}

/* Which track each lane's notes ended up in, followed by the tag every note
 * was born with. Returns lane -> original track. */
static void read_back(const ez2_chart *c, const ez2_lane_map *lm, int *out)
{
    int i;
    for (i = 0; i < lm->count; i++) {
        const ez2_track *t = &c->tracks[lm->track[i]];
        out[i] = t->note_count ? (int)t->notes[0].key_index : -1;
    }
}

static void seed_one_per_lane(ez2_chart *c, const ez2_lane_map *lm)
{
    int i;
    for (i = 0; i < lm->count; i++)
        add_note(c, lm->track[i], 100u, (unsigned short)lm->track[i]);
}

static void test_option_names(void)
{
    check(ez2_order_option_parse("random") == EZ2_OPT_RANDOM &&
          ez2_order_option_parse("MIRROR-A") == EZ2_OPT_MIRROR_A &&
          ez2_order_option_parse("mirror_a") == EZ2_OPT_MIRROR_A &&
          ez2_order_option_parse("") == EZ2_OPT_NONE,
          "option names parse case- and separator-insensitively");
    check(ez2_order_option_parse("nonsense") == -1,
          "an unknown option is rejected, not silently OFF");
    check(ez2_order_option_effect(EZ2_OPT_RANDOM) == 3 &&
          ez2_order_option_effect(EZ2_OPT_FR) == 3,
          "RANDOM and FR share effect id 3 - the whole reason FR needed a flag");
    check(ez2_order_option_effect(EZ2_OPT_SP) == 26 &&
          ez2_order_option_effect(EZ2_OPT_KEY) == 25 &&
          ez2_order_option_effect(EZ2_OPT_MIRROR_A) == 31,
          "the mirrors carry the ids the dispatcher switches on");
    check(!ez2_order_option_is_random(EZ2_OPT_MIRROR) &&
          ez2_order_option_is_random(EZ2_OPT_PS),
          "the four mirrors are fixed and everything else draws");
}

static void test_fr_is_the_only_mode_dependent_one(void)
{
    check(ez2_order_option_strategy(EZ2_OPT_FR, EZ2_MODE_CLUB) ==
              EZ2_ORDER_HALF &&
          ez2_order_option_strategy(EZ2_OPT_FR, EZ2_MODE_10RADIO) ==
              EZ2_ORDER_HALF,
          "FR is HALF on the two modes @0x421c7a routes to the HALF test");
    check(ez2_order_option_strategy(EZ2_OPT_FR, EZ2_MODE_7STREET) ==
              EZ2_ORDER_INNER &&
          ez2_order_option_strategy(EZ2_OPT_FR, EZ2_MODE_RADIO) ==
              EZ2_ORDER_INNER,
          "and INNER on the two the other test covers");
    check(ez2_order_option_strategy(EZ2_OPT_FR, EZ2_MODE_SPACE) ==
              EZ2_ORDER_PLAIN &&
          ez2_order_option_strategy(EZ2_OPT_FR, EZ2_MODE_14RADIO) ==
              EZ2_ORDER_PLAIN,
          "SpaceMix and 14RadioMix get PLAIN - the setter/reader disagreement, "
          "read as-is");
    check(ez2_order_option_strategy(EZ2_OPT_RANDOM, EZ2_MODE_CLUB) ==
              EZ2_ORDER_PLAIN &&
          ez2_order_option_strategy(EZ2_OPT_MIRROR, EZ2_MODE_CLUB) ==
              EZ2_ORDER_OFF,
          "no other option varies with the mode");
}

/* THE MENU IS A RING, AND IT EXPLAINS THE FR DISCREPANCY. */
static void test_per_mode_menus(void)
{
    int m, off_reachable = 1;

    check(ez2_order_option_next(EZ2_MODE_CV2, EZ2_OPT_RANDOM) == EZ2_OPT_NONE,
          "CV2Mix's ring is two long - OFF and RANDOM and nothing else");
    check(ez2_order_option_next(EZ2_MODE_CATCH, EZ2_OPT_SRANDOM) ==
              EZ2_OPT_MIRROR,
          "EZ2CATCH jumps SRANDOM straight to MIRROR, skipping four values");
    check(ez2_order_option_next(EZ2_MODE_5KEY, EZ2_OPT_PS) == EZ2_OPT_MIRROR,
          "and 5KeyMix skips the same block one value later");

    /* The one that matters: FR is offered by exactly the modes whose reader
     * gives it a real strategy. */
    check(ez2_order_option_available(EZ2_MODE_7STREET, EZ2_OPT_FR) &&
          ez2_order_option_available(EZ2_MODE_RADIO, EZ2_OPT_FR) &&
          ez2_order_option_available(EZ2_MODE_CLUB, EZ2_OPT_FR) &&
          ez2_order_option_available(EZ2_MODE_10RADIO, EZ2_OPT_FR),
          "FR is on the four modes @0x421c75 routes to HALF or INNER");
    check(!ez2_order_option_available(EZ2_MODE_SPACE, EZ2_OPT_FR) &&
          !ez2_order_option_available(EZ2_MODE_14RADIO, EZ2_OPT_FR),
          "and NOT on SpaceMix or 14RadioMix - which is why the setter listing "
          "them and the reader not is a dead branch, not a bug");
    check(!ez2_order_option_available(EZ2_MODE_STREET, EZ2_OPT_FR) &&
          !ez2_order_option_available(EZ2_MODE_5KEY, EZ2_OPT_FR),
          "nor on any mode the setter never listed");

    check(ez2_order_option_available(EZ2_MODE_RADIO, EZ2_OPT_MIRROR_A) &&
          ez2_order_option_available(EZ2_MODE_7STREET, EZ2_OPT_MIRROR_A),
          "MIRROR_A is offered only by the two 7-key modes...");
    check(!ez2_order_option_available(EZ2_MODE_STREET, EZ2_OPT_MIRROR_A) &&
          !ez2_order_option_available(EZ2_MODE_CLUB, EZ2_OPT_MIRROR_A),
          "...which are the only ones whose lanes cover its whole id set");

    /* Every ring must close, or a menu built from it hangs. */
    for (m = 0; m < EZ2_MODE_COUNT; m++) {
        ez2_order_option v = EZ2_OPT_NONE;
        int i, closed = 0;
        for (i = 0; i < EZ2_OPT_COUNT + 2; i++) {
            v = ez2_order_option_next((ez2_mode)m, v);
            if (v == EZ2_OPT_NONE) { closed = 1; break; }
        }
        if (!closed) off_reachable = 0;
    }
    check(off_reachable,
          "every mode's ring returns to OFF within one lap - a menu that could "
          "not be turned off would be a hang, not a wrong value");

    check(ez2_order_option_available(EZ2_MODE_STREET, EZ2_OPT_NONE),
          "OFF is available everywhere by definition");
}

static void test_mirror_reverses_the_row(void)
{
    ez2_lane_map lm;
    ez2_chart c;
    int got[EZ2_MAX_LANES], i, ok = 1;

    build_7key(&lm);
    build_chart(&c, 32);
    c.total_ticks = 1000;
    seed_one_per_lane(&c, &lm);

    check(ez2_note_order_apply_option(&c, &lm, EZ2_OPT_MIRROR, EZ2_MODE_STREET,
                                      0) == lm.count / 2,
          "MIRROR on an ordinary mode is count/2 swaps and needs no rng");
    read_back(&c, &lm, got);
    for (i = 0; i < lm.count; i++)
        if (got[i] != lm.track[lm.count - 1 - i])
            ok = 0;
    check(ok, "and it is a straight reverse of the lane row");
    check(total_notes(&c) == lm.count, "with every note still present");
    free_chart(&c);
}

static void test_key_and_sp_touch_different_lanes(void)
{
    ez2_lane_map lm;
    ez2_chart c;
    int got[EZ2_MAX_LANES];

    build_7key(&lm);
    build_chart(&c, 32);
    c.total_ticks = 1000;
    seed_one_per_lane(&c, &lm);

    ez2_note_order_apply_option(&c, &lm, EZ2_OPT_KEY, EZ2_MODE_STREET, 0);
    read_back(&c, &lm, got);
    /* lanes 0 (turntable, id 15) and 8 (pedal, id 17) are in no key set */
    check(got[0] == 0 && got[8] == 8,
          "KEY leaves the turntable and the pedal exactly where they were");
    /* the key run is lanes 1..7, ids 10,11,12,13,14,6,7 - reversed */
    check(got[1] == 7 && got[7] == 1 && got[4] == 4,
          "and reverses the seven keys among themselves");
    free_chart(&c);

    build_chart(&c, 32);
    c.total_ticks = 1000;
    seed_one_per_lane(&c, &lm);
    ez2_note_order_apply_option(&c, &lm, EZ2_OPT_SP, EZ2_MODE_STREET, 0);
    read_back(&c, &lm, got);
    check(got[0] == 8 && got[8] == 0,
          "SP swaps the turntable with the pedal");
    check(got[1] == 1 && got[7] == 7, "and leaves every key alone");
    free_chart(&c);
}

static void test_mirror_a_takes_everything(void)
{
    ez2_lane_map lm;
    ez2_chart c;
    int got[EZ2_MAX_LANES], i, ok = 1;

    build_7key(&lm);
    build_chart(&c, 32);
    c.total_ticks = 1000;
    seed_one_per_lane(&c, &lm);

    ez2_note_order_apply_option(&c, &lm, EZ2_OPT_MIRROR_A, EZ2_MODE_STREET, 0);
    read_back(&c, &lm, got);
    for (i = 0; i < lm.count; i++)
        if (got[i] != lm.track[lm.count - 1 - i])
            ok = 0;
    check(ok, "MIRROR_A's id set covers every 1P lane, so it is a full reverse");
    free_chart(&c);
}

static void test_mirrors_are_noops_without_control_ids(void)
{
    ez2_lane_map lm;
    ez2_chart c;
    int i;

    memset(&lm, 0, sizeof lm);
    lm.count = 6;
    for (i = 0; i < lm.count; i++) { lm.track[i] = i; lm.control[i] = -1; }
    build_chart(&c, 32);
    c.total_ticks = 1000;
    seed_one_per_lane(&c, &lm);

    check(ez2_note_order_apply_option(&c, &lm, EZ2_OPT_KEY, EZ2_MODE_STREET,
                                      0) == 0,
          "KEY does nothing on a lane map with no control ids");
    check(ez2_note_order_apply_option(&c, &lm, EZ2_OPT_MIRROR, EZ2_MODE_STREET,
                                      0) == 3,
          "but MIRROR still works there - it goes by lane position, not by id");
    free_chart(&c);
}

static void test_windowed_options_stay_inside_their_window(void)
{
    ez2_lane_map lm;
    ez2_chart c;
    ez2_rng rng = EZ2_RNG_INIT;
    int before, i;

    build_7key(&lm);
    build_chart(&c, 32);
    c.total_ticks = 192 * 4;
    for (i = 0; i < lm.count; i++) {
        add_note(&c, lm.track[i], 10u,  (unsigned short)lm.track[i]);
        add_note(&c, lm.track[i], 500u, (unsigned short)lm.track[i]);
    }
    before = total_notes(&c);
    ez2_rng_seed(&rng, 12345u);
    check(ez2_note_order_apply_option(&c, &lm, EZ2_OPT_SRANDOM,
                                      EZ2_MODE_STREET, &rng) > 0,
          "SRANDOM swaps something on a four-measure chart");
    check(total_notes(&c) == before, "and conserves every note");
    free_chart(&c);

    build_chart(&c, 32);
    c.total_ticks = 192 * 40;
    for (i = 0; i < lm.count; i++)
        add_note(&c, lm.track[i], 100u, (unsigned short)lm.track[i]);
    before = total_notes(&c);
    ez2_rng_seed(&rng, 999u);
    check(ez2_note_order_apply_option(&c, &lm, EZ2_OPT_PS, EZ2_MODE_STREET,
                                      &rng) > 0 &&
          total_notes(&c) == before,
          "PS's eight-measure window conserves them too");
    free_chart(&c);
}

/* A hold must never be cut in half by a window boundary: the original stretches
 * the window past it (@0x42184c) and so does this. */
static void test_a_hold_is_not_cut_at_a_window_boundary(void)
{
    ez2_lane_map lm;
    ez2_chart c;
    ez2_rng rng = EZ2_RNG_INIT;
    int i, holds = 0;

    build_7key(&lm);
    build_chart(&c, 32);
    c.total_ticks = 192 * 4;
    for (i = 0; i < lm.count; i++) {
        add_note(&c, lm.track[i], 40u, (unsigned short)lm.track[i]);
        /* length is biased by 6, so this is a hold of 100 ticks that spans
         * the 48-tick window boundaries three times over. */
        c.tracks[lm.track[i]].notes[0].length = 106;
    }
    ez2_rng_seed(&rng, 7u);
    ez2_note_order_apply_option(&c, &lm, EZ2_OPT_SRANDOM, EZ2_MODE_STREET,
                               &rng);
    for (i = 0; i < c.track_count; i++) {
        int j;
        for (j = 0; j < c.tracks[i].note_count; j++)
            if (ez2_note_hold_ticks(&c.tracks[i].notes[j]) == 100u)
                holds++;
    }
    check(holds == lm.count,
          "every hold survives whole - none was split across a window edge");
    free_chart(&c);
}

/* The three directors' hold-veto rules, at their boundary cells (PORT-DELTAS
 * findings 13/14). The candidate is the lane's last note STRICTLY before the
 * slice start. EVERYTHING HERE IS IN GAME TICKS, four to a chart tick: the
 * shuffles run after EzChart::rescale @0x411c10 has scaled each record's
 * start by 4 and a hold's width by 4 (a tap's 0 or 6 is left alone), so the
 * `start` passed in, the +8 slack and the widths are all game ticks. The old
 * cells here were in chart ticks and pinned the slack four times too wide. */
static void test_hold_veto_per_mode(void)
{
    ez2_chart c;

    /* A hold at chart tick 40, raw length 8: game start 160, width 32, so it
     * ends at game tick 192. */
    build_chart(&c, 2);
    c.total_ticks = 192;
    add_note(&c, 0, 40u, 1);
    c.tracks[0].notes[0].length = 8;

    check(ez2_order_hold_veto(&c, 0, 180u, EZ2_MODE_STREET) &&
          ez2_order_hold_veto(&c, 0, 180u, EZ2_MODE_SCRATCH) &&
          ez2_order_hold_veto(&c, 0, 180u, EZ2_MODE_CATCH),
          "a slice starting inside a hold vetoes the lane in every mode");
    check(ez2_order_hold_veto(&c, 0, 200u, EZ2_MODE_STREET) &&
          !ez2_order_hold_veto(&c, 0, 200u, EZ2_MODE_SCRATCH),
          "EZ2DJ keeps it locked 8 GAME ticks past the hold (200 <= 160+32+8); "
          "ScratchMix frees it as the hold ends");
    check(!ez2_order_hold_veto(&c, 0, 201u, EZ2_MODE_STREET),
          "and game tick 201 is the first EZ2DJ slice that may swap it - the "
          "+8 is inclusive, and it is 2 chart ticks, not 8");
    check(ez2_order_hold_veto(&c, 0, 191u, EZ2_MODE_CATCH) &&
          !ez2_order_hold_veto(&c, 0, 192u, EZ2_MODE_CATCH),
          "Catch's test is `start < s + w`: live up to the hold's end and not "
          "past it");
    check(!ez2_order_hold_veto(&c, 1, 200u, EZ2_MODE_STREET),
          "a lane with no record before the slice is never vetoed");
    free_chart(&c);

    /* The width threshold differs too: >= 6 against > 6, observable only on
     * a record of raw width exactly 6 - which rescale does NOT scale, so it
     * spans 6 game ticks, not 24. */
    build_chart(&c, 1);
    c.total_ticks = 192;
    add_note(&c, 0, 46u, 1);                     /* game start 184 */
    c.tracks[0].notes[0].length = 6;
    check(ez2_order_hold_veto(&c, 0, 190u, EZ2_MODE_STREET) &&
          ez2_order_hold_veto(&c, 0, 190u, EZ2_MODE_SCRATCH),
          "a width-6 record overlapping the slice vetoes under >= 6 "
          "(EZ2DJ and ScratchMix both)");
    check(ez2_order_hold_veto(&c, 0, 198u, EZ2_MODE_STREET) &&
          !ez2_order_hold_veto(&c, 0, 199u, EZ2_MODE_STREET) &&
          !ez2_order_hold_veto(&c, 0, 191u, EZ2_MODE_SCRATCH),
          "and its span is 184..184+6(+8): unscaled, as rescale leaves a tap");
    check(!ez2_order_hold_veto(&c, 0, 190u, EZ2_MODE_CATCH),
          "but Catch's w > 6 lets a width-6 record swap - the deltas' "
          "'a hold of exactly 6 is swappable in Catch and not elsewhere'");
    free_chart(&c);
}

/* SRANDOM's slice is `f34c / 4` = 48 GAME ticks = 12 chart ticks, a quarter
 * beat (m4219c0 @0x4219c0, tpb 192 game ticks a beat); the port had it at 48
 * CHART ticks, a whole beat. One lane of notes on every chart tick, shuffled
 * against an empty one: every place the lane changes must sit on a 12-tick
 * slice edge (the bounds are inclusive, so the edge note belongs to both),
 * and some must fall between the old 48-tick edges. */
static void test_srandom_slices_a_quarter_beat(void)
{
    ez2_lane_map lm;
    ez2_chart c;
    ez2_rng rng = EZ2_RNG_INIT;
    int *lane_of, n, i, j, off_grid = 0, off_slice = 0;

    /* Three lanes: with two, each of a slice's six tries swaps the same
     * pair and an even count of swaps is the identity. */
    memset(&lm, 0, sizeof lm);
    lm.count = 3;
    for (i = 0; i < 3; i++) {
        lm.track[i] = i;
        lm.control[i] = -1;
    }
    build_chart(&c, 3);
    c.total_ticks = 192 * 4;
    for (i = 0; i < 192 * 4; i++)
        add_note(&c, 0, (unsigned)i, (unsigned short)(i + 1));
    ez2_rng_seed(&rng, 5u);
    ez2_note_order_apply_option(&c, &lm, EZ2_OPT_SRANDOM, EZ2_MODE_STREET,
                                &rng);

    n = 192 * 4;
    lane_of = (int *)calloc((size_t)n, sizeof *lane_of);
    for (i = 0; i < 3; i++)
        for (j = 0; j < c.tracks[i].note_count; j++)
            lane_of[c.tracks[i].notes[j].tick] = i;
    for (i = 1; i < n; i++)
        if (lane_of[i] != lane_of[i - 1]) {
            if (i % 12 != 0 && i % 12 != 1)
                off_slice++;
            if (i % 48 != 0 && i % 48 != 1)
                off_grid++;
        }
    check(total_notes(&c) == n, "the shuffle moves notes, never loses one");
    check(off_slice == 0,
          "every lane change sits on a 12-chart-tick slice edge");
    printf("      (%d lane changes off the old whole-beat edges)\n", off_grid);
    check(off_grid > 0,
          "and some fall between the old whole-beat edges - the slice is a "
          "quarter beat, not a beat");
    free(lane_of);
    free_chart(&c);
}

/* m45e4e0 @0x45e4e0 / m46cdc0 @0x46cdc0: after a windowed shuffle the
 * ScratchMix and Catch directors shorten every hold of GAME width >= 0x1e by
 * 0x12 game ticks. In chart ticks that is length >= 8 (width 32; 7 is 28) and
 * 4.5 off, stored as length - 5 - the tail 2 game ticks early, every
 * instalment count exact - and a hold never falls to a tap (7 at least). The
 * EZ2DJ pair has no such call. */
static void test_scratch_and_catch_trim_wide_holds(void)
{
    static const unsigned short len_in[4]  = { 30, 12, 8, 7 };
    static const unsigned short len_out[4] = { 25,  7, 7, 7 };
    ez2_lane_map lm;
    ez2_chart c;
    ez2_rng rng = EZ2_RNG_INIT;
    int m;

    for (m = 0; m < 3; m++) {
        static const ez2_mode modes[3] =
            { EZ2_MODE_STREET, EZ2_MODE_SCRATCH, EZ2_MODE_CATCH };
        int k;

        for (k = 0; k < 4; k++) {
            int i, ok = 1;

            build_7key(&lm);
            build_chart(&c, 32);
            c.total_ticks = 192 * 2;
            for (i = 0; i < lm.count; i++) {
                add_note(&c, lm.track[i], 20u, (unsigned short)lm.track[i]);
                c.tracks[lm.track[i]].notes[0].length = len_in[k];
            }
            ez2_rng_seed(&rng, 5u);
            ez2_note_order_apply_option(&c, &lm, EZ2_OPT_SRANDOM, modes[m], &rng);
            for (i = 0; i < c.track_count; i++) {
                int j;
                for (j = 0; j < c.tracks[i].note_count; j++) {
                    unsigned short want = modes[m] == EZ2_MODE_STREET
                                              ? len_in[k] : len_out[k];
                    ok &= c.tracks[i].notes[j].length == want;
                }
            }
            if (modes[m] == EZ2_MODE_STREET)
                check(ok, "EZ2DJ leaves hold widths alone");
            else if (k == 0)
                check(ok, "ScratchMix/Catch trim length 30 (game 120) to 25 "
                          "(game 102, stored 100)");
            else if (k == 1)
                check(ok, "length 12 (game 48) to 7 (game 30, stored 28)");
            else if (k == 2)
                check(ok, "length 8 (game 32 >= 30) is trimmed but stays a "
                          "hold at 7 (game 14)");
            else
                check(ok, "length 7 (game 28 < 30) is left alone - the old "
                          "chart-tick test (>= 30) missed everything under 30");
            free_chart(&c);
        }
    }
}

/* EZ2CATCH's three transforms (CATCH-REVIEW.md C9/C10), off
 * System\ez2catch\ez2catch.gds's Slot1 - thirteen entries, tracks
 * 10,3..7,11..16,19 under keys 15,10..14,17,18..22,23. */
static void build_catch(ez2_lane_map *lm)
{
    static const int ids[]    = { 15, 10, 11, 12, 13, 14, 17,
                                  18, 19, 20, 21, 22, 23 };
    static const int tracks[] = { 10,  3,  4,  5,  6,  7, 11,
                                  12, 13, 14, 15, 16, 19 };
    int i;

    memset(lm, 0, sizeof *lm);
    lm->count = (int)(sizeof ids / sizeof ids[0]);
    for (i = 0; i < lm->count; i++) {
        lm->control[i] = ids[i];
        lm->track[i]   = tracks[i];
    }
}

static void test_catch_transforms(void)
{
    ez2_lane_map lm;
    ez2_chart c;
    ez2_rng rng = EZ2_RNG_INIT;
    int i, seed, moved10 = 0, moved11 = 0, moved19 = 0, six = 1;

    /* MIRROR - m46cf00 pairs entry i with count-i-2 */
    build_catch(&lm);
    build_chart(&c, 22);
    for (i = 0; i < lm.count; i++)
        add_note(&c, lm.track[i], 10u, (unsigned short)lm.track[i]);
    ez2_note_order_apply_option(&c, &lm, EZ2_OPT_MIRROR, EZ2_MODE_CATCH, NULL);
    check(c.tracks[16].note_count == 1 && c.tracks[16].notes[0].key_index == 10 &&
          c.tracks[10].notes[0].key_index == 16,
          "Catch MIRROR swaps track 10 with 16 (entry 0 with entry 11)");
    check(c.tracks[19].notes[0].key_index == 19,
          "and leaves the last entry, track 19, where it is");
    check(c.tracks[11].notes[0].key_index == 7 &&
          c.tracks[7].notes[0].key_index == 11 &&
          c.tracks[6].notes[0].key_index == 12,
          "the rest pair (i, 11 - i): 3<->15, 4<->14, 5<->13, 6<->12, 7<->11");
    free_chart(&c);

    /* RANDOM - m46e3e0: six swaps, entries 0..11, no locks */
    for (seed = 1; seed <= 200; seed++) {
        int n;

        build_chart(&c, 22);
        for (i = 0; i < lm.count; i++)
            add_note(&c, lm.track[i], 10u, (unsigned short)lm.track[i]);
        ez2_rng_seed(&rng, (unsigned)seed);
        n = ez2_note_order_apply_option(&c, &lm, EZ2_OPT_RANDOM,
                                        EZ2_MODE_CATCH, &rng);
        six &= (n == 6);
        moved10 |= c.tracks[10].notes[0].key_index != 10;
        moved11 |= c.tracks[11].note_count != 1 ||
                   c.tracks[11].notes[0].key_index != 11;
        moved19 |= c.tracks[19].note_count != 1 ||
                   c.tracks[19].notes[0].key_index != 19;
        free_chart(&c);
    }
    check(six, "Catch RANDOM is exactly six swaps");
    check(moved10 && moved11,
          "and moves the scratch and pedal columns (15/17 are not locked)");
    check(!moved19, "but never the last entry (rand() % (count - 1))");
}

static void test_option_argument_checking(void)
{
    ez2_lane_map lm;
    ez2_chart c;

    build_7key(&lm);
    build_chart(&c, 32);
    c.total_ticks = 100;
    check(ez2_note_order_apply_option(0, &lm, EZ2_OPT_MIRROR, EZ2_MODE_STREET,
                                      0) == -1 &&
          ez2_note_order_apply_option(&c, 0, EZ2_OPT_MIRROR, EZ2_MODE_STREET,
                                      0) == -1,
          "a null chart or lane map is refused");
    check(ez2_note_order_apply_option(&c, &lm, EZ2_OPT_RANDOM, EZ2_MODE_STREET,
                                      0) == -1,
          "and a random option with no rng is refused rather than guessed at");
    check(ez2_note_order_apply_option(&c, &lm, EZ2_OPT_NONE, EZ2_MODE_STREET,
                                      0) == 0,
          "OFF is a no-op");
    free_chart(&c);
}

int main(void)
{
    test_locked();
    test_half_stays_in_one_half();
    test_plain_and_inner_range();
    test_rejections();
    test_swap_conserves_notes();
    test_apply_conserves_and_bounds();
    test_guards();

    test_option_names();
    test_fr_is_the_only_mode_dependent_one();
    test_per_mode_menus();
    test_mirror_reverses_the_row();
    test_key_and_sp_touch_different_lanes();
    test_mirror_a_takes_everything();
    test_mirrors_are_noops_without_control_ids();
    test_windowed_options_stay_inside_their_window();
    test_a_hold_is_not_cut_at_a_window_boundary();
    test_hold_veto_per_mode();
    test_srandom_slices_a_quarter_beat();
    test_scratch_and_catch_trim_wide_holds();
    test_catch_transforms();
    test_option_argument_checking();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
