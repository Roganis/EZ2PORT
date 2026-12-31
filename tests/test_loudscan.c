/* The loudness sweep. See ../ez2/loudscan.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * A made-up game root and songs folder of sine-wave previews: what is
 * collected (a package stands in for the shipped song of its key), what the
 * workers measure, what loudness.ini says (the port's own reader reads it
 * back), and what the cache saves a second run. The charts' half - the mixer
 * - is ez2render's, checked against the shipped library by its own sweep.
 */
#include "../ez2/loudscan.h"
#include "../ez2/loudness.h"
#include "../ez2/ssf.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define EZ2_TEST_MKDIR(p) _mkdir(p)
#else
#define EZ2_TEST_MKDIR(p) mkdir(p, 0755)
#endif

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

/* `seconds` of a 1 kHz stereo sine, `dbfs` peak (or silence below -150). */
static void put_sine(const char *path, double dbfs, double seconds)
{
    size_t frames = (size_t)(44100 * seconds), f;
    short *pcm = (short *)malloc(frames * 4);
    double a = dbfs < -150.0 ? 0.0 : 32767.0 * pow(10.0, dbfs / 20.0);

    for (f = 0; f < frames; f++)
        pcm[f * 2] = pcm[f * 2 + 1] = (short)(a * sin(2.0 * M_PI * 1000.0 * f / 44100.0));
    ez2_ssf_write(path, 2, 44100, 16, (const unsigned char *)pcm, frames * 4);
    free(pcm);
}

static void put(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");

    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

static const ez2_loud_job *job(const ez2_loud_scan *s, int preview, const char *key)
{
    int i;

    for (i = 0; i < s->n; i++)
        if (s->job[i].preview == preview && strcmp(s->job[i].key, key) == 0)
            return &s->job[i];
    return 0;
}

static ez2_loud_scan scan;

static void stop_now(const ez2_loud_job *j, int finished, int todo, void *user)
{
    (void)j; (void)finished; (void)todo;
    ((ez2_loud_scan *)user)->cancel = 1;
}

int main(void)
{
    const char *tmp = getenv("TMPDIR");
    char base[512], game[600], songs[600], p[800], ini[800], cache[800];
    const ez2_loud_job *j;
    double lufs, peak, ref_play, ref_prev;

    snprintf(base, sizeof base, "%s/ez2_loudscan_test", tmp ? tmp : "/tmp");
    snprintf(game, sizeof game, "%s/game", base);
    snprintf(songs, sizeof songs, "%s/songs", base);
    snprintf(ini, sizeof ini, "%s/loudness.ini", songs);
    snprintf(cache, sizeof cache, "%s/loudness.cache", base);
    EZ2_TEST_MKDIR(base);
    EZ2_TEST_MKDIR(game);
    snprintf(p, sizeof p, "%s/System", game);          EZ2_TEST_MKDIR(p);
    snprintf(p, sizeof p, "%s/System/Preview", game);  EZ2_TEST_MKDIR(p);
    EZ2_TEST_MKDIR(songs);
    snprintf(p, sizeof p, "%s/pkg", songs);            EZ2_TEST_MKDIR(p);
    snprintf(p, sizeof p, "%s/Alpha", songs);          EZ2_TEST_MKDIR(p);
    snprintf(p, sizeof p, "%s/_common", songs);        EZ2_TEST_MKDIR(p);
    remove(cache);
    remove(ini);

    /* the game: three previews, one of them replaced by a package */
    snprintf(p, sizeof p, "%s/System/Preview/alpha.ssf", game); put_sine(p, -6.0, 3.0);
    snprintf(p, sizeof p, "%s/System/Preview/Beta.SSF", game);  put_sine(p, -12.0, 3.0);
    snprintf(p, sizeof p, "%s/System/Preview/gamma.ssf", game); put_sine(p, -20.0, 3.0);
    /* the songs: two packages, and a folder that is not one */
    snprintf(p, sizeof p, "%s/pkg/song.ini", songs);
    put(p, "[Song]\nKey = pkg\nCategory = DJM\n[Assets]\nPreview = Prev.ssf\n");
    snprintf(p, sizeof p, "%s/pkg/prev.ssf", songs);   put_sine(p, -18.0, 3.0);
    snprintf(p, sizeof p, "%s/Alpha/song.ini", songs);
    put(p, "[Song]\nKey = alpha\n[Assets]\nPreview = preview.ssf\n");
    snprintf(p, sizeof p, "%s/Alpha/preview.ssf", songs); put_sine(p, -200.0, 3.0);
    snprintf(p, sizeof p, "%s/_common/x.ssf", songs);  put_sine(p, -3.0, 1.0);

    /* and one in a pack */
    snprintf(p, sizeof p, "%s/My Pack", songs);        EZ2_TEST_MKDIR(p);
    snprintf(p, sizeof p, "%s/My Pack/inside", songs); EZ2_TEST_MKDIR(p);
    snprintf(p, sizeof p, "%s/My Pack/inside/song.ini", songs);
    put(p, "[Song]\nKey = inside\n[Assets]\nPreview = p.ssf\n");
    snprintf(p, sizeof p, "%s/My Pack/inside/p.ssf", songs); put_sine(p, -9.0, 3.0);
    ez2_loud_scan_init(&scan);
    ez2_loud_scan_collect(&scan, game, songs, 0, "inside");
    check(scan.n == 1 && (j = job(&scan, 1, "inside")) && strcmp(j->bank, "My Pack") == 0,
          "a song in a pack is found, its bank the pack");
    ez2_loud_scan_free(&scan);
    remove(p);

    /* ---- collect ---- */
    ez2_loud_scan_init(&scan);
    check(ez2_loud_scan_collect(&scan, game, songs, 0, 0) == 4,
          "four previews: two packages, two shipped (alpha is the package's)");
    check((j = job(&scan, 1, "pkg")) && strcmp(j->bank, "DJM") == 0,
          "  a package's bank is its Category");
    check((j = job(&scan, 1, "alpha")) && !j->game && strcmp(j->bank, "CUSTOM") == 0,
          "  the package stands in for the shipped alpha, bank CUSTOM when unsaid");
    check((j = job(&scan, 1, "beta")) && j->game && strcmp(j->bank, "EZ2") == 0,
          "  a shipped preview's key is its lower-case stem");
    check(!job(&scan, 1, "_common"), "  a folder with no song.ini is not a package");

    /* ---- measure, on more threads than there are files ---- */
    check(ez2_loud_scan_start(&scan, 8) == 0, "the sweep starts");
    ez2_loud_scan_wait(&scan);
    check(!ez2_loud_scan_busy(&scan) && scan.finished == 4 && scan.failed == 0,
          "  every file measured");
    {
        const ez2_loud_job *b = job(&scan, 1, "beta"), *g = job(&scan, 1, "gamma");

        check(b && g && fabs((b->lufs - g->lufs) - 8.0) < 0.05,
              "  8 dB apart in level reads 8 LU apart");
        check(b && fabs(b->peak - -12.0) < 0.01, "  the peak is the sine's");
        check(b && fabs(b->seconds - 3.0) < 0.01, "  and its length");
    }
    check(ez2_loud_job_silent(job(&scan, 1, "alpha")), "  a silent preview is silent");

    /* ---- the file ---- */
    check(ez2_loud_scan_reference(&scan, &ref_play, &ref_prev) == 0 &&
          ref_play == -6.0, "no shipped chart: [Reference] Play falls back to -6");
    check(fabs(ref_prev - (job(&scan, 1, "beta")->lufs + job(&scan, 1, "gamma")->lufs) / 2.0)
          < 1e-9, "  Preview is the median of the game's: the mean of the middle two");
    check(ez2_loud_scan_write(&scan, ini) == 3, "loudness.ini: three entries, the silent one left out");
    check(ez2_loud_lib_load(ini) == 3, "  the port's reader takes all three");
    check(ez2_loud_lib_find(1, "PKG", &lufs, &peak) &&
          fabs(lufs - job(&scan, 1, "pkg")->lufs) < 0.006,
          "  a package preview, found by any case, at its measured figure");
    check(!ez2_loud_lib_find(1, "alpha", 0, 0), "  the silent one is not there");
    check(fabs(ez2_loud_lib_reference(1) - ref_prev) < 0.006, "  [Reference] Preview");

    /* ---- the cache ---- */
    check(ez2_loud_scan_cache_save(&scan, cache), "the cache is written");
    ez2_loud_scan_free(&scan);
    ez2_loud_scan_init(&scan);
    ez2_loud_scan_collect(&scan, game, songs, 0, 0);
    check(ez2_loud_scan_cache_load(&scan, cache) == 4, "a second run finds all four cached");
    ez2_loud_scan_free(&scan);

    snprintf(p, sizeof p, "%s/System/Preview/gamma.ssf", game);
    put_sine(p, -20.0, 4.0);                         /* changed: another size */
    ez2_loud_scan_init(&scan);
    ez2_loud_scan_collect(&scan, game, songs, 0, "gamma, PKG");
    check(scan.n == 2, "--only takes a list of keys, any case");
    check(ez2_loud_scan_cache_load(&scan, cache) == 1, "  the changed file is measured again");
    ez2_loud_scan_start(&scan, 0);
    ez2_loud_scan_wait(&scan);
    check(scan.finished == 1 && fabs(job(&scan, 1, "gamma")->seconds - 4.0) < 0.01,
          "  and only it");
    check(ez2_loud_scan_cache_save(&scan, cache), "  the cache is written again");
    ez2_loud_scan_free(&scan);
    ez2_loud_scan_init(&scan);
    ez2_loud_scan_collect(&scan, game, songs, 0, 0);
    check(ez2_loud_scan_cache_load(&scan, cache) == 4,
          "  what that part-run did not look at stayed in the cache");

    /* ---- a stop ---- */
    ez2_loud_scan_free(&scan);
    ez2_loud_scan_init(&scan);
    ez2_loud_scan_collect(&scan, game, songs, 0, 0);
    scan.on_job = stop_now;
    scan.on_job_user = &scan;
    ez2_loud_scan_start(&scan, 2);
    ez2_loud_scan_wait(&scan);
    check(scan.finished >= 1 && scan.finished <= 2,
          "a stop: each worker finishes the file in its hands, and takes no other");
    ez2_loud_scan_free(&scan);
    ez2_loud_lib_free();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
