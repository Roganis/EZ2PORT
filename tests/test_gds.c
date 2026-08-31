/* The `.gds` mode descriptor - lane order, which is data.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Self-contained: the sample below is written out here rather than read from
 * the game, so this runs on a machine with no game data. A sweep over the real
 * descriptors is available through EZ2_ROOT and skips itself without it.
 */
#include "../ez2/gds.h"

#include <dirent.h>
#include <stdio.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

/* The shape every shipped descriptor uses, CRLF and all. Two keys on the
 * first entry is the turntable. */
static const char kSample[] =
    "[General]\r\n"
    "NumberOfSlot=2\r\n"
    "\r\n"
    "[Slot1]\r\n"
    "NumberOfTrack=7\r\n"
    "Track1 = \r\n"
    "{\r\n"
    "    Key=15,16\r\n"
    "    SongTrack=10\r\n"
    "}\r\n"
    "Track2 = \r\n"
    "{\r\n"
    "    Key=10,-1\r\n"
    "    SongTrack=3\r\n"
    "}\r\n"
    "Track3 =\r\n"
    "{\r\n"
    "    Key=11,-1\r\n"
    "    SongTrack=4\r\n"
    "}\r\n"
    "\r\n"
    "[Slot2]\r\n"
    "NumberOfTrack=1\r\n"
    "Track1 =\r\n"
    "{\r\n"
    "    Key=23,24\r\n"
    "    SongTrack=12\r\n"
    "}\r\n"
    "\r\n"
    "[ShowCredit]\r\n"
    "Something=1\r\n";

static void test_parse(void)
{
    ez2_gds g;
    int tracks[EZ2_GDS_MAX_TRACKS], n;

    check(ez2_gds_parse(kSample, sizeof kSample - 1, &g) == EZ2_GDS_OK,
          "a descriptor parses");
    check(g.slot_count == 2 && g.slots_seen == 2,
          "[General] NumberOfSlot and both [SlotN] sections were seen");
    check(g.slots[0].declared == 7 && g.slots[0].count == 3,
          "NumberOfTrack is kept as written and the entries counted separately "
          "- a truncated file must not be read as if it were whole");

    n = ez2_gds_lanes(&g, 0, tracks, EZ2_GDS_MAX_TRACKS);
    check(n == 3 && tracks[0] == 10 && tracks[1] == 3 && tracks[2] == 4,
          "LANE ORDER IS FILE ORDER: the scratch (track 10) is lane 0, not "
          "wherever an ascending sort would put it");

    check(g.slots[0].lanes[0].key == 15 && g.slots[0].lanes[0].key2 == 16,
          "two keys on one lane - the turntable, up and down");
    check(g.slots[0].lanes[1].key == 10 && g.slots[0].lanes[1].key2 == -1,
          "and a single-key lane leaves the second column at -1");

    check(ez2_gds_lane_for_key(&g, 0, 16) == 0,
          "either scratch channel resolves to the shared lane");
    check(ez2_gds_lane_for_key(&g, 0, 11) == 2, "and a key lane to its own");
    check(ez2_gds_lane_for_key(&g, 0, 99) == -1, "an unmapped channel is -1");

    n = ez2_gds_lanes(&g, 1, tracks, EZ2_GDS_MAX_TRACKS);
    check(n == 1 && tracks[0] == 12, "player 2 has its own slot");
}

/* The `N` in `TrackN` is consumed as a token and never used as an index
 * (@0x420f60 walks a pointer), so out-of-order labels must NOT be sorted. */
static void test_labels_are_not_indices(void)
{
    static const char text[] =
        "[Slot1]\n"
        "NumberOfTrack=3\n"
        "Track1 = { Key=1,-1\nSongTrack=7 }\n"
        "Track3 = { Key=2,-1\nSongTrack=8 }\n"
        "Track2 = { Key=3,-1\nSongTrack=9 }\n";
    ez2_gds g;
    int tracks[EZ2_GDS_MAX_TRACKS], n;

    ez2_gds_parse(text, sizeof text - 1, &g);
    n = ez2_gds_lanes(&g, 0, tracks, EZ2_GDS_MAX_TRACKS);
    check(n == 3 && tracks[0] == 7 && tracks[1] == 8 && tracks[2] == 9,
          "labelled 1,3,2 and read 1,3,2 - the label is not an index");
}

static void test_rejects_junk(void)
{
    ez2_gds g;
    static const char none[] = "[General]\nNumberOfSlot=2\n";

    check(ez2_gds_parse(none, sizeof none - 1, &g) == EZ2_GDS_ERR_NO_SLOT,
          "a descriptor with no [SlotN] is an error, not an empty success");
    check(ez2_gds_parse(0, 0, &g) == EZ2_GDS_ERR_ARG, "and a null text is one");
}

/* ---- the real descriptors, when they are present ------------------------ */

static int sweep_one(const char *path, int *lanes_out)
{
    FILE *f = fopen(path, "rb");
    char *buf;
    long sz;
    ez2_gds g;
    int n = 0;

    if (!f)
        return -1;
    fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
    buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return -1; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf); fclose(f); return -1;
    }
    fclose(f);
    if (ez2_gds_parse(buf, (size_t)sz, &g) == EZ2_GDS_OK)
        n = ez2_gds_lanes(&g, 0, lanes_out, EZ2_GDS_MAX_TRACKS);
    free(buf);
    return n;
}

/* ---- and EVERY descriptor, not the eight named below --------------------
 *
 * test_real_descriptors opens eight by name and the CV2 sub-modes by hand.
 * The tree ships **23**. The gap is the modes nobody thought to list, and a
 * descriptor that failed to parse would take its whole mode with it - which
 * is exactly how AndromedaMix was briefly written off as having no data.
 *
 * Small enough to sweep in full on every run; no cap, no env var. */
typedef struct { int files, bad, lanes0_scratch; } gdssweep;

static void gds_sweep_dir(const char *dir, gdssweep *sw)
{
    DIR *d = opendir(dir);
    struct dirent *e;

    if (!d)
        return;
    while ((e = readdir(d)) != 0) {
        char path[4096];
        struct stat st;
        const char *dot;

        if (e->d_name[0] == '.')
            continue;
        if ((size_t)snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >=
            sizeof path)
            continue;
        if (stat(path, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode)) {
            gds_sweep_dir(path, sw);
            continue;
        }
        dot = strrchr(e->d_name, '.');
        if (!dot || strcasecmp(dot, ".gds") != 0)
            continue;
        {
            int lanes[EZ2_GDS_MAX_TRACKS];
            int n = sweep_one(path, lanes);

            sw->files++;
            if (n <= 0) {
                sw->bad++;
                printf("      UNPARSED %s\n", path);
            } else if (lanes[0] == 10) {
                sw->lanes0_scratch++;
            }
        }
    }
    closedir(d);
}

static void test_all_descriptors(void)
{
    const char *root = getenv("EZ2_ROOT");
    gdssweep sw;

    if (!root) {
        printf("skip: EZ2_ROOT unset - the descriptors are not swept\n");
        return;
    }
    memset(&sw, 0, sizeof sw);
    gds_sweep_dir(root, &sw);
    if (sw.files == 0) {
        printf("skip: no .gds under EZ2_ROOT\n");
        return;
    }
    printf("      .gds %d: unparsed %d, scratch at lane 0 in %d\n",
           sw.files, sw.bad, sw.lanes0_scratch);
    check(sw.files >= 20, "the sweep really did reach the descriptors");
    check(sw.bad == 0, "EVERY shipped .gds parses and yields lanes - the CV2 "
                       "sub-modes and the modes nobody lists by name included");
}

static void test_real_descriptors(void)
{
    const char *root = getenv("EZ2_ROOT");
    static const char *const names[] = {
        "system/5keymix/5keymix.gds", "system/clubmix/ClubMix.gds",
        "system/7streetmix/7StreetMix.gds", "system/spacemix/SpaceMix.gds",
        "system/scratchmix/ScratchMix.gds", "system/streetmix/STREETMix.gds",
        "system/radiomix/RadioMix.gds", "system/rubymix/rubyMix.gds"
    };
    char path[2048];
    size_t i;
    int found = 0, scratch_first = 1;

    if (!root) {
        printf("skip: EZ2_ROOT unset - the real descriptors are not checked\n");
        return;
    }
    for (i = 0; i < sizeof names / sizeof names[0]; i++) {
        int lanes[EZ2_GDS_MAX_TRACKS];
        int n;

        snprintf(path, sizeof path, "%s/%s", root, names[i]);
        n = sweep_one(path, lanes);
        if (n <= 0)
            continue;
        found++;
        if (lanes[0] != 10)
            scratch_first = 0;
        printf("      %-34s %d lanes, first %d\n", names[i], n, lanes[0]);
    }
    check(found > 0, "at least one real descriptor was read");
    check(!found || scratch_first,
          "every one-player mode puts the scratch (track 10) at lane 0 - the "
          "thing an ascending sort gets wrong");

    /* CV2MIX IS A CONTAINER OF SUB-MODES, not a mode. Ten descriptors live
     * under system/CV2Mix/<sub>/, and AndromedaMix's is one of them - which
     * is why that mode was briefly written off as having no data at all. It
     * has a descriptor and one chart, and both work.
     *
     * The lookup already reaches them, so this is a regression test for a
     * path that is easy to lose and hard to notice. */
    {
        ez2_gds g;
        int lanes[EZ2_GDS_MAX_TRACKS], n = 0;

        if (ez2_gds_load_for_mode(root, "AndromedaMix", &g) == EZ2_GDS_OK) {
            n = ez2_gds_lanes(&g, 0, lanes, EZ2_GDS_MAX_TRACKS);
            printf("      %-34s %d lanes, first %d\n",
                   "AndromedaMix (under CV2Mix/)", n, n ? lanes[0] : -1);
        }
        check(n == 18,
              "AndromedaMix resolves through system/CV2Mix/ - 18 lanes, the "
              "widest layout in the game");
    }
}

/* HOW MANY STAGES A SESSION PLAYS is in the descriptor, and it is not the
 * same for every mode. Getting this from a constant makes a Radio course stop
 * one stage short of what its own stage.ini lists. */
static void test_stage_counts(void)
{
    /* A [General]-only file is EZ2_GDS_ERR_NO_SLOT by design, so these carry
     * a minimal slot - the point is the stage keys, not the rejection. Slots
     * are [SlotN] with N starting at ONE, and entries are TrackN blocks. */
    static const char kIni[] =
        "[General]\r\n"
        "NumberOfSlot=1\r\n"
        "UseChainPlay=0\r\n"
        "MaxBaseStage=4\r\n"
        "MaxBonusStage=0\r\n"
        "[Slot1]\r\n"
        "NumberOfTrack=1\r\n"
        "Track1 =\r\n"
        "{\r\n"
        "    Key=15,16\r\n"
        "    SongTrack=10\r\n"
        "}\r\n";
    static const char kSilent[] =
        "[General]\r\n"
        "NumberOfSlot=1\r\n"
        "[Slot1]\r\n"
        "NumberOfTrack=1\r\n"
        "Track1 =\r\n"
        "{\r\n"
        "    Key=15,16\r\n"
        "    SongTrack=10\r\n"
        "}\r\n";
    static const char *const kThree[] = {
        "5KeyMix", "ClubMix", "SpaceMix", "StreetMix", "ScratchMix", "RubyMix"
    };
    static const char *const kFour[] = {
        "5RadioMix", "RadioMix", "10RadioMix", "14RadioMix"
    };
    const char *root = getenv("EZ2_ROOT");
    ez2_gds g;
    size_t i;
    int threes = 0, fours = 0;

    check(ez2_gds_parse(kIni, sizeof kIni - 1, &g) == EZ2_GDS_OK &&
          g.max_base_stage == 4 && g.max_bonus_stage == 0 &&
          g.use_chain_play == 0,
          "the [General] stage keys parse");

    check(ez2_gds_parse(kSilent, sizeof kSilent - 1, &g) == EZ2_GDS_OK &&
          g.max_base_stage == 0,
          "a descriptor that does not say leaves it 0, so a caller can tell "
          "'not stated' from 'three'");

    if (!root) {
        printf("skip: EZ2_ROOT unset - the real stage counts are not checked\n");
        return;
    }
    for (i = 0; i < sizeof kThree / sizeof kThree[0]; i++)
        if (ez2_gds_load_for_mode(root, kThree[i], &g) == EZ2_GDS_OK)
            threes += (g.max_base_stage == 3);
    for (i = 0; i < sizeof kFour / sizeof kFour[0]; i++)
        if (ez2_gds_load_for_mode(root, kFour[i], &g) == EZ2_GDS_OK)
            fours += (g.max_base_stage == 4);

    printf("      %d ordinary modes say 3, %d Radio modes say 4\n",
           threes, fours);
    check(threes == (int)(sizeof kThree / sizeof kThree[0]),
          "every ordinary mode's descriptor says three stages");
    check(fours == (int)(sizeof kFour / sizeof kFour[0]),
          "and all FOUR Radio modes say four - matching the four stages their "
          "stage.ini courses list, which is the whole reason this is read "
          "rather than hardcoded");
}

int main(void)
{
    test_parse();
    test_labels_are_not_indices();
    test_rejects_junk();
    test_real_descriptors();
    test_all_descriptors();
    test_stage_counts();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
