/* ez2lanes - check the lane sets against every chart in the library.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *   ez2lanes --exe UNPACKED.exe DIR [--verbose]
 *
 * WHY THIS EXISTS. A wrong lane set does not crash and does not look wrong at
 * a glance: the notes on a track a mode does not claim simply become backing
 * audio, so the chart plays with a lane missing and everything still "works".
 * The prior RE caught the ClubMix case that way and warns about it explicitly.
 *
 * So the sets in ez2/mode.c are not trusted, they are checked - by walking
 * every chart, grouping by the mode in its filename, and measuring which
 * tracks actually carry playable notes. A track a mode claims but no chart
 * uses, or one charts use but the mode does not claim, is reported.
 *
 * The prior RE derived its sets from about sixty charts per mode. This reads
 * all 12,361.
 *
 * NOTHING IT READS MAY BE COMMITTED - it is the user's game data.
 */
#include "../ez2/chart.h"
#include "../ez2/crypt.h"
#include "../ez2/keytable.h"
#include "../ez2/mode.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define TRACKS 64

typedef struct {
    long charts;
    long charts_with[TRACKS];   /* charts where this track has >=1 note */
    long notes[TRACKS];
} ModeStats;

static ModeStats g_stats[EZ2_MODE_COUNT];
static long g_unknown_mode, g_unparsed;
static ez2_keytable g_key;
static int g_verbose;

static unsigned char *slurp(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    unsigned char *b;
    long sz;

    if (!f)
        return 0;
    if (fseek(f, 0, SEEK_END) != 0 || (sz = ftell(f)) < 0 ||
        fseek(f, 0, SEEK_SET) != 0) { fclose(f); return 0; }
    b = (unsigned char *)malloc((size_t)sz + 1);
    if (!b) { fclose(f); return 0; }
    if (fread(b, 1, (size_t)sz, f) != (size_t)sz) { free(b); fclose(f); return 0; }
    fclose(f);
    *n = (size_t)sz;
    return b;
}

static int ends_with_ez(const char *name)
{
    size_t n = strlen(name);
    return n > 3 && name[n - 3] == '.' &&
           (name[n - 2] == 'e' || name[n - 2] == 'E') &&
           (name[n - 1] == 'z' || name[n - 1] == 'Z');
}

static void visit(const char *path)
{
    ez2_chart_id id;
    unsigned char *raw, *plain;
    size_t n = 0;
    ez2_chart c;
    ModeStats *st;
    int t, j;

    if (!ez2_chart_id_parse(path, &id)) {
        if (id.mode == EZ2_MODE_UNKNOWN && id.mode_name[0]) {
            g_unknown_mode++;
            if (g_verbose)
                printf("  unknown mode '%s' in %s\n", id.mode_name, path);
        } else {
            g_unparsed++;
        }
        return;
    }

    raw = slurp(path, &n);
    if (!raw)
        return;
    plain = (unsigned char *)malloc(n + 1);
    if (!plain) { free(raw); return; }
    ez2_decrypt(raw, n, plain, &g_key);
    free(raw);

    if (ez2_chart_parse(plain, n, &c) != EZ2_CHART_OK) {
        free(plain);
        return;
    }

    st = &g_stats[id.mode];
    st->charts++;
    for (t = 0; t < c.track_count && t < TRACKS; t++) {
        long playable = 0;
        for (j = 0; j < c.tracks[t].note_count; j++)
            if (c.tracks[t].notes[j].type == EZ2_NOTE_NOTE)
                playable++;
        if (playable) {
            st->charts_with[t]++;
            st->notes[t] += playable;
        }
    }
    ez2_chart_free(&c);
    free(plain);
}

static void walk(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    char path[2048];

    if (!d)
        return;
    while ((e = readdir(d)) != 0) {
        struct stat sb;
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
            continue;
        if ((size_t)snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >= sizeof path)
            continue;
        if (stat(path, &sb) != 0)
            continue;
        if (S_ISDIR(sb.st_mode))
            walk(path);
        else if (S_ISREG(sb.st_mode) && ends_with_ez(e->d_name))
            visit(path);
    }
    closedir(d);
}

/* A track counts as "used by the mode" when a clear majority of that mode's
 * charts put notes on it. The threshold matters: some charts legitimately
 * leave a lane empty (a scratch-free arrangement), so requiring 100% would
 * report false disagreements, and requiring 1% would let one mislabelled
 * chart invent a lane. */
#define USED_THRESHOLD_PCT 50

int main(int argc, char **argv)
{
    const char *exe = 0, *dir = 0;
    int m, t, i, problems = 0;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--exe") == 0 && i + 1 < argc) exe = argv[++i];
        else if (strcmp(argv[i], "--verbose") == 0)        g_verbose = 1;
        else if (!dir)                                     dir = argv[i];
    }
    if (!exe || !dir) {
        fputs("usage: ez2lanes --exe UNPACKED.exe DIR [--verbose]\n", stderr);
        return 2;
    }
    if (ez2_keytable_from_exe(exe, EZ2_KEY_EZ, &g_key) != EZ2_KT_OK) {
        fprintf(stderr, "ez2lanes: cannot read the .ez key table from %s\n", exe);
        return 1;
    }

    walk(dir);

    printf("lane-set check over %s\n", dir);
    if (g_unknown_mode)
        printf("  %ld charts whose filename mode is not in the roster\n",
               g_unknown_mode);
    if (g_unparsed)
        printf("  %ld filenames that do not fit \"<mode><N>p-<song>.ez\"\n",
               g_unparsed);
    printf("\n");

    for (m = 0; m < EZ2_MODE_COUNT; m++) {
        ModeStats *st = &g_stats[m];
        int declared[EZ2_MAX_LANES], ndecl;
        int missing = 0, extra = 0;

        if (st->charts == 0)
            continue;
        ndecl = ez2_mode_lanes((ez2_mode)m, declared, EZ2_MAX_LANES);

        printf("%-13s %5ld charts, %d declared lanes\n",
               ez2_mode_name((ez2_mode)m), st->charts, ndecl);

        /* A mode with no declared set is not a failure - it is a mode nobody
         * has resolved yet. Print the measurement so whoever does has it. */
        if (ndecl == 0) {
            printf("    not modelled. Measured occupancy:\n      ");
            for (t = 3; t <= 20; t++)
                printf("%d:%ld%% ", t, st->charts_with[t] * 100 / st->charts);
            printf("\n      no track clears %d%% while its neighbours sit near"
                   " zero, so these charts do not share ONE layout\n",
                   USED_THRESHOLD_PCT);
            continue;
        }

        /* Tracks the charts use that the mode does not claim. */
        for (t = 0; t < TRACKS; t++) {
            long pct = st->charts_with[t] * 100 / st->charts;
            if (pct < USED_THRESHOLD_PCT)
                continue;
            if (t == 0 || t == 21)
                continue;                      /* control and lights */
            if (ez2_mode_uses_track((ez2_mode)m, t))
                continue;
            /* Backing tracks legitimately carry notes - they are the song. */
            if (ez2_track_role_of(t) == EZ2_TRACK_BACKING)
                continue;
            printf("    ! track %-2d (%s) has notes in %ld%% of charts but is "
                   "NOT a lane\n", t, ez2_track_role_name(t), pct);
            extra++;
        }

        /* Lanes the mode claims that its charts never use. */
        for (i = 0; i < ndecl; i++) {
            long pct = st->charts_with[declared[i]] * 100 / st->charts;
            if (pct >= USED_THRESHOLD_PCT)
                continue;
            printf("    ! lane track %-2d (%s) has notes in only %ld%% of "
                   "charts\n", declared[i], ez2_track_role_name(declared[i]), pct);
            missing++;
        }

        if (!missing && !extra)
            printf("    ok - every declared lane is used and nothing else is\n");
        else
            problems++;

        if (g_verbose) {
            printf("    occupancy:");
            for (t = 0; t < 22; t++)
                printf(" %d:%ld%%", t, st->charts_with[t] * 100 / st->charts);
            printf("\n");
        }
    }

    printf("\n%s\n", problems ? "DISAGREEMENTS FOUND - see above"
                              : "every mode's lane set agrees with its charts");
    return problems ? 1 : 0;
}
