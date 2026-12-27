/* The keysound voices - KEZPlayer's bind, level and release rules.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Every expectation is read from the original's bytes: m40f650 @0x40f650 (the
 * pair's round robin), m40fbf0 @0x40fbf0 (the bind, and the 0x14 cut at
 * 0x40fc23), setVolume @0x40f4a0 (the entry's +0x18 at 0x40f4c1), applyEvent
 * @0x40fc50 kind 4, and the release's slot 33 @0x4100d0.
 */
#include "../ez2/kezvoice.h"
#include "../ez2/mixparam.h"
#include "../ez2/score.h"

#include <stdio.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static ez2_kez k;       /* 64 KB of round robin - not on the stack */

static void test_reset(void)
{
    ez2_kez_reset(&k);
    check(k.entries[0].track_vol == 127 && k.entries[0].pan_pos == 64 &&
          k.entries[0].voice == EZ2_KEZ_NONE &&
          k.entries[0].sample == EZ2_KEZ_NONE,
          "an entry starts unbound at volume 127, centre (f18 = 0x7f, "
          "f20 = 0x40)");
    check(ez2_kez_release(&k, 0) == EZ2_KEZ_NONE,
          "and releasing an unbound entry stops nothing (the +0x24 guard)");
}

static void test_bind(void)
{
    ez2_kez_play p;
    int first;

    ez2_kez_reset(&k);
    p = ez2_kez_trigger(&k, 0, 5, 1, 127, 64, 0);
    first = p.voice;
    check(first == EZ2_KEZ_VOICE(5, 1) && p.stop == EZ2_KEZ_NONE,
          "the first trigger takes the pair's CLONE: m40f650 steps its "
          "cursor before reading, 0 -> 1");
    p = ez2_kez_trigger(&k, 0, 5, 1, 127, 64, 0);
    check(p.voice == first && p.stop == EZ2_KEZ_NONE,
          "the same sample again keeps the buffer - m40fbf0 returns at "
          "0x40fbfa and m40f520 restarts it");

    p = ez2_kez_trigger(&k, 0, 7, 1, 127, 64, 0);
    check(p.voice == EZ2_KEZ_VOICE(7, 1) && p.stop == EZ2_KEZ_NONE,
          "A DIFFERENT SAMPLE LEAVES THE OLD ONE RINGING: the new buffer is "
          "installed and the old one only let go (0x40fc2f)");
    p = ez2_kez_trigger(&k, 0, 9, 1, 127, 64, EZ2_KEZ_CUT_FLAG);
    check(p.voice == EZ2_KEZ_VOICE(9, 1) && p.stop == EZ2_KEZ_VOICE(7, 1),
          "unless the note's byte 9 is 0x14, which stops it first (0x40fc23)");

    p = ez2_kez_trigger(&k, 0, 11, 0, 127, 64, EZ2_KEZ_CUT_FLAG);
    check(p.voice == EZ2_KEZ_VOICE(9, 1) && p.stop == EZ2_KEZ_NONE &&
          k.entries[0].sample == 9,
          "a sample that is not loaded changes nothing, and the retrigger "
          "replays the buffer the entry already had");
}

static void test_pair(void)
{
    ez2_kez_play a, b, c;

    ez2_kez_reset(&k);
    a = ez2_kez_trigger(&k, 0, 152, 1, 127, 10, 0);
    b = ez2_kez_trigger(&k, 1, 152, 1, 127, 117, 0);
    check(a.voice != b.voice &&
          EZ2_KEZ_VOICE_ID(a.voice) == 152 && EZ2_KEZ_VOICE_ID(b.voice) == 152,
          "two lanes on one sample get the pair's TWO buffers - "
          "11stargazer's paired long notes at pans 10 and 117 both sound");
    check(a.pan != b.pan, "each at its own pan");
    c = ez2_kez_trigger(&k, 2, 152, 1, 127, 64, 0);
    check(c.voice == a.voice,
          "and a third takes the first buffer back - two voices a sample, "
          "no more");
}

static void test_level(void)
{
    ez2_kez_play p;

    ez2_kez_reset(&k);
    p = ez2_kez_trigger(&k, 3, 1, 1, 127, 64, 0);
    check(p.level == 0, "a full note on an untouched track is unity (0)");

    ez2_kez_track_volume(&k, 3, 111);
    check(k.entries[3].voice == p.voice,
          "a VOLUME record does not touch the bound buffer (kind 4 only "
          "stores +0x18)");
    p = ez2_kez_trigger(&k, 3, 1, 1, 127, 64, 0);
    check(p.level == -630,
          "the next trigger takes it: track 111, note 127 is -630 - "
          "q1 = 127*127*111/16129 = 111, q2 = 111*127*5000/16129 = 4370");
    p = ez2_kez_trigger(&k, 3, 1, 1, 64, 64, 0);
    check(p.level == -2798,
          "and track 111 with note 64 is -2798 (q2 = 111*64*5000/16129 = "
          "2202): both truncating divisions, in order");
    check(p.level == ez2_ds_level(127, 111, 127, 64),
          "which is ez2_ds_level with +0x18 in the mix_a place");
    p = ez2_kez_trigger(&k, 4, 1, 1, 127, 64, 0);
    check(p.level == 0, "another track keeps its own 127");

    ez2_kez_set_pan_pos(&k, 5, 0);
    p = ez2_kez_trigger(&k, 5, 2, 1, 127, 64, 0);
    check(p.pan == ez2_ds_pan(0, 64) && p.pan < 0,
          "the entry's lane position pulls the note's pan (setPan's +0x20): "
          "player one's side in two-player is left");
}

static void test_release(void)
{
    ez2_kez_play p;

    ez2_kez_reset(&k);
    p = ez2_kez_trigger(&k, 0, 5, 1, 127, 64, 0);
    check(ez2_kez_release(&k, 0) == p.voice,
          "a failed release stops the entry's current buffer (0x4100d0)");
    check(!ez2_kez_release_cuts(EZ2_J_KOOL) && !ez2_kez_release_cuts(EZ2_J_COOL) &&
          !ez2_kez_release_cuts(EZ2_J_GOOD),
          "a tail let go inside the GOOD window keeps ringing");
    check(ez2_kez_release_cuts(EZ2_J_FAIL),
          "the FAIL band is the grader's 2, and cuts");
    check(ez2_kez_release_cuts(EZ2_J_NONE),
          "and so does no window at all - the grader turns 0 into 2");
}

/* C4 - m40fd20 @0x40fd20 at the walk's end: slot 5 on every entry's
 * current buffer, and on nothing else. */
static void test_walk_end(void)
{
    int out[8], n;
    ez2_kez_play old;

    ez2_kez_reset(&k);
    check(ez2_kez_walk_end(&k, out, 8) == 0,
          "with nothing bound the walk's end stops nothing");
    old = ez2_kez_trigger(&k, 0, 5, 1, 127, 64, 0);
    ez2_kez_trigger(&k, 0, 7, 1, 127, 64, 0);   /* 5's buffer let go */
    ez2_kez_trigger(&k, 3, 9, 1, 127, 64, 0);
    n = ez2_kez_walk_end(&k, out, 8);
    check(n == 2 &&
          ((out[0] == EZ2_KEZ_VOICE(7, 1) && out[1] == EZ2_KEZ_VOICE(9, 1)) ||
           (out[1] == EZ2_KEZ_VOICE(7, 1) && out[0] == EZ2_KEZ_VOICE(9, 1))),
          "every entry's CURRENT buffer is stopped - the port let them ring "
          "past the chart's last record");
    check(out[0] != old.voice && out[1] != old.voice,
          "and a buffer an entry let go of is not among them - it rings on");
}

/* One file on two keys of one chord, in a BMS song: heard once. */
static void test_moment(void)
{
    ez2_kez_moment m;

    ez2_kez_moment_reset(&m);
    check(ez2_kez_moment_sounds(&m, 2, 0.0),
          "the first key of the pair sounds, at time 0 too");
    check(!ez2_kez_moment_sounds(&m, 4, 0.0), "the second, with it, does not");
    check(!ez2_kez_moment_sounds(&m, 4, 30.0), "nor a hand's spread later");
    check(ez2_kez_moment_sounds(&m, 2, 60.0),
          "the key that sounded, pressed again, sounds again");
    check(ez2_kez_moment_sounds(&m, 4, 60.0 + EZ2_KEZ_MOMENT_MS),
          "and long after, the other one does");
}

int main(void)
{
    test_reset();
    test_bind();
    test_pair();
    test_level();
    test_release();
    test_walk_end();
    test_moment();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
