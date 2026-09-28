/* Tests for mode identification, track roles and lane sets.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Self-contained. The lane SETS are additionally checked against every chart
 * in the library by tools/ez2lanes - that is where they were verified; these
 * tests pin the conclusions so they cannot drift.
 */
#include "../ez2/mode.h"

#include <stdio.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static void test_filename_parse(void)
{
    ez2_chart_id id;

    check(ez2_chart_id_parse("5keymix1p-6dancewith-hd.ez", &id), "a plain name parses");
    check(id.mode == EZ2_MODE_5KEY, "5keymix is 5KeyMix");
    check(id.players == 1, "the player count");
    check(strcmp(id.song, "6dancewith-hd") == 0, "the song token keeps its suffix");
    /* And the STEM does not. Anything keyed by song plus tier - the ranking
     * file, `rank_<mode>_<stem><tier>.bin` - needs the two apart, or it asks
     * for `6dancewith-hd` + `-hd.bin`. That really happened. */
    check(strcmp(id.stem, "6dancewith") == 0, "the stem drops the tier suffix");
    check(id.tier == EZ2_TIER_HD, "-hd is the HD tier");

    check(ez2_chart_id_parse("/a/b/streetmix1p-song.ez", &id), "a full path parses");
    check(id.mode == EZ2_MODE_STREET && id.tier == EZ2_TIER_NM,
          "no suffix is the NM tier");

    check(ez2_chart_id_parse("7streetmix1p-x-shd.ez", &id) &&
          id.mode == EZ2_MODE_7STREET && id.tier == EZ2_TIER_SHD, "-shd");
    check(ez2_chart_id_parse("clubmix1p-x-ex.ez", &id) &&
          id.mode == EZ2_MODE_CLUB && id.tier == EZ2_TIER_EX, "-ex");

    /* The split is on "<digit>p-", not on a prefix list. Matching prefixes
     * would let "RadioMix" swallow the three that end with it. */
    check(ez2_chart_id_parse("10radiomix1p-x.ez", &id) && id.mode == EZ2_MODE_10RADIO,
          "10radiomix is not RadioMix");
    check(ez2_chart_id_parse("14radiomix1p-x.ez", &id) && id.mode == EZ2_MODE_14RADIO,
          "14radiomix is not RadioMix");
    check(ez2_chart_id_parse("5radiomix1p-x.ez", &id) && id.mode == EZ2_MODE_5RADIO,
          "5radiomix is not RadioMix");
    check(ez2_chart_id_parse("radiomix1p-x.ez", &id) && id.mode == EZ2_MODE_RADIO,
          "radiomix on its own is RadioMix");

    /* Radio suffixes are STAGE numbers, not difficulty tiers. */
    check(ez2_chart_id_parse("5radiomix1p-x-r2.ez", &id) &&
          id.tier == EZ2_TIER_NONE && strcmp(id.suffix, "r2") == 0,
          "a radio stage suffix is not a tier");
    check(strcmp(id.stem, "x-r2") == 0,
          "and a non-tier suffix stays in the stem - it is part of the name");
    check(ez2_chart_id_parse("5radiomix1p-x-rd1.ez", &id) && id.tier == EZ2_TIER_NONE,
          "nor is -rd1");

    check(ez2_chart_id_parse("catch1p-x.ez", &id) && id.mode == EZ2_MODE_CATCH,
          "the filename spells EZ2CATCH as \"catch\"");

    /* Five charts in the library carry names the game's own table does not
     * contain - 5keymode, scrachmix, 10stmix. They sit beside correctly named
     * duplicates, and since the game builds its paths FROM the table it can
     * never request them: they are dead files, and are not aliased here. */
    check(!ez2_chart_id_parse("5keymode1p-jmj.ez", &id),
          "a name outside the roster is rejected, not guessed at");
    check(id.mode == EZ2_MODE_UNKNOWN && strcmp(id.mode_name, "5keymode") == 0,
          "but what it said is reported");
    check(!ez2_chart_id_parse("notachart.txt", &id), "a non-chart name is rejected");
}

static void test_track_roles(void)
{
    check(ez2_track_role_of(0)  == EZ2_TRACK_CONTROL,     "track 0 is control");
    check(ez2_track_role_of(1)  == EZ2_TRACK_BACKING,     "1-2 are backing");
    check(ez2_track_role_of(3)  == EZ2_TRACK_KEY_1P &&
          ez2_track_role_of(7)  == EZ2_TRACK_KEY_1P,      "3-7 are 1P keys");
    check(ez2_track_role_of(8)  == EZ2_TRACK_EFFECTOR_1P, "8-9 are 1P effectors");
    check(ez2_track_role_of(10) == EZ2_TRACK_SCRATCH_1P,  "10 is 1P scratch");
    check(ez2_track_role_of(11) == EZ2_TRACK_PEDAL_1P,    "11 is 1P pedal");
    check(ez2_track_role_of(12) == EZ2_TRACK_EFFECTOR_2P, "12-13 are 2P effectors");
    check(ez2_track_role_of(14) == EZ2_TRACK_KEY_2P &&
          ez2_track_role_of(18) == EZ2_TRACK_KEY_2P,      "14-18 are 2P keys");
    check(ez2_track_role_of(19) == EZ2_TRACK_SCRATCH_2P,  "19 is 2P scratch");
    check(ez2_track_role_of(20) == EZ2_TRACK_PEDAL_2P,    "20 is 2P pedal");
    check(ez2_track_role_of(21) == EZ2_TRACK_LIGHTS,      "21 is cabinet lighting");
    check(ez2_track_role_of(40) == EZ2_TRACK_BACKING,     "22+ are backing");
}

static void test_lane_sets(void)
{
    int t[EZ2_MAX_LANES];

    check(ez2_mode_lanes(EZ2_MODE_5KEY, t, EZ2_MAX_LANES) == 5 &&
          t[0] == 3 && t[4] == 7, "5KeyMix is tracks 3-7 and nothing else");

    check(ez2_mode_lanes(EZ2_MODE_STREET, t, EZ2_MAX_LANES) == 7 &&
          t[5] == 10 && t[6] == 11,
          "StreetMix adds the scratch and the pedal");
    check(ez2_mode_lanes(EZ2_MODE_RUBY, t, EZ2_MAX_LANES) == 7,
          "RubyMix shares Street's layout while staying its own mode");
    check(ez2_mode_lanes(EZ2_MODE_5RADIO, t, EZ2_MAX_LANES) == 7,
          "5RadioMix runs on the Street layout too");

    check(ez2_mode_lanes(EZ2_MODE_7STREET, t, EZ2_MAX_LANES) == 9,
          "7StreetMix promotes the two 1P effectors to keys 6 and 7");
    check(ez2_mode_lanes(EZ2_MODE_RADIO, t, EZ2_MAX_LANES) == 9,
          "RADIOMIX IS 7-KEY, not 5 - the number in the name is the layout, "
          "and plain RadioMix has none");

    /* The one the prior RE warns about, now confirmed on 1,150 charts: the
     * right hand is 12-16, and tracks 17-18 carry notes in 0% of them. */
    check(ez2_mode_lanes(EZ2_MODE_CLUB, t, EZ2_MAX_LANES) == 13, "ClubMix has 13 lanes");
    check(ez2_mode_uses_track(EZ2_MODE_CLUB, 12) &&
          ez2_mode_uses_track(EZ2_MODE_CLUB, 13) &&
          ez2_mode_uses_track(EZ2_MODE_CLUB, 16),
          "ClubMix's right hand is tracks 12-16");
    check(!ez2_mode_uses_track(EZ2_MODE_CLUB, 17) &&
          !ez2_mode_uses_track(EZ2_MODE_CLUB, 18),
          "and NOT 17-18 - that mapping would drop every effector note into "
          "the backing audio, silently");

    check(ez2_mode_lanes(EZ2_MODE_SPACE, t, EZ2_MAX_LANES) == 16 &&
          !ez2_mode_uses_track(EZ2_MODE_SPACE, 11),
          "SpaceMix is 14 keys and two scratches, no pedal");

    check(ez2_mode_lanes(EZ2_MODE_CATCH, t, EZ2_MAX_LANES) == 12 &&
          !ez2_mode_uses_track(EZ2_MODE_CATCH, 19),
          "EZ2CATCH is ClubMix without the second scratch");

    check(ez2_mode_lanes(EZ2_MODE_SCRATCH, t, EZ2_MAX_LANES) == 5,
          "ScratchMix uses the 5-key set");

    /* CV2Mix's 112 charts do not share one layout - measured occupancy runs
     * 93% on the 1P keys down through 43% on the 2P side with nothing near
     * zero. Left unmodelled rather than guessed. */
    check(ez2_mode_lanes(EZ2_MODE_CV2, t, EZ2_MAX_LANES) == 0,
          "CV2Mix has no single lane set, and is not given one");
}

static void test_names(void)
{
    check(strcmp(ez2_mode_name(EZ2_MODE_CLUB), "ClubMix") == 0, "mode names");
    check(strcmp(ez2_mode_name(EZ2_MODE_CATCH), "EZ2CATCH") == 0,
          "EZ2CATCH keeps the table's spelling");
    check(strcmp(ez2_tier_name(EZ2_TIER_SHD), "SHD") == 0, "tier names");
    check(strcmp(ez2_track_role_name(10), "1P scratch") == 0, "role names");
}

/* CV2MIX IS A CONTAINER OF TEN MODES, and a song's `kind` byte says which -
 * not the variant tag in its name. The tags correlate but do not decide: `5o`
 * and `5s` charts both occur with kind 7, so a mapping built from names gets
 * those wrong. */
static void test_cv2_submodes(void)
{
    check(ez2_cv2_submode(0) && strcmp(ez2_cv2_submode(0), "5KeyMix") == 0,
          "kind 0 is 5KeyMix - the table at 0x48f520 in its own order");
    check(ez2_cv2_submode(5) && strcmp(ez2_cv2_submode(5), "AndromedaMix") == 0,
          "kind 5 is AndromedaMix");
    check(ez2_cv2_submode(7) && strcmp(ez2_cv2_submode(7), "StreetMix1st") == 0,
          "and kind 7 is StreetMix1st - the one that carries BOTH a 5o and a "
          "5s tag, which is what rules the tag out as the discriminator");
    check(ez2_cv2_submode(-1) == 0 && ez2_cv2_submode(EZ2_CV2_SUBMODES) == 0,
          "an out-of-range kind names nothing rather than reading past the "
          "table");
}

/* Which runners give two players the DrawModeIntro between stages: the
 * five that carry `else if (countListA() >= 2 && g_elemCount <= 1)` in
 * moderunner.cpp. ClubMix @0x417670, Ez2Catch @0x4160e0 and SpaceMix
 * @0x417850 only run it after a first-stage death. */
static void test_duo_intro(void)
{
    check(ez2_mode_duo_intro(EZ2_MODE_5KEY) && ez2_mode_duo_intro(EZ2_MODE_7STREET) &&
          ez2_mode_duo_intro(EZ2_MODE_STREET) && ez2_mode_duo_intro(EZ2_MODE_RUBY) &&
          ez2_mode_duo_intro(EZ2_MODE_SCRATCH),
          "5Key, 7Street, Street, Ruby and Scratch show two players the intro");
    check(!ez2_mode_duo_intro(EZ2_MODE_CLUB) && !ez2_mode_duo_intro(EZ2_MODE_CATCH) &&
          !ez2_mode_duo_intro(EZ2_MODE_SPACE),
          "ClubMix, Ez2Catch and SpaceMix do not");
    check(!ez2_mode_duo_intro(EZ2_MODE_RADIO) && !ez2_mode_duo_intro(EZ2_MODE_CV2) &&
          !ez2_mode_duo_intro(EZ2_MODE_UNKNOWN),
          "nor do the radio modes, CV2 or an unknown mode");
}

/* The CV2 sub-kind is the original's g_mixStyle: the play director copies
 * g_mixStyleNames[g_mixStyle] into its style tag, and that table is
 * ez2_cv2_submode's. 7 is StreetMix1st - the value every `g_mixStyle == 7`
 * in the play screen tests (no READY count, its own GaugeOver, the note
 * counter's heads-only arm @0x42f354). */
static void test_cv2_kind(void)
{
    int k, ok = 1;

    for (k = 0; k < EZ2_CV2_SUBMODES; k++)
        ok &= ez2_cv2_submode_kind(ez2_cv2_submode(k)) == k;
    check(ok, "every CV2 sub-mode name maps back to its own kind");
    check(ez2_cv2_submode_kind("streetmix1st") == 7,
          "StreetMix1st is kind 7, whatever the case - the table says "
          "StreetMix1st, the songs' .gds folders streetmix1st");
    check(ez2_cv2_submode_kind("5KeyMix2") == -1 &&
          ez2_cv2_submode_kind(0) == -1,
          "and anything else is -1, never a guess");
}

int main(void)
{
    test_cv2_kind();
    test_duo_intro();
    test_cv2_submodes();
    test_filename_parse();
    test_track_roles();
    test_lane_sets();
    test_names();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
