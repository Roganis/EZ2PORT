/* ez2play/measure.c - MEASURE LOUDNESS, on the test menu's SOUND page.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * The levelling (EVEN LOUDNESS) works from `<songs root>/loudness.ini`, and
 * that file was written by tools/loudness.py - a separate Python run, one
 * ez2render process per file, that a cabinet had no means to do. The sweep is ez2/loudscan.h now, so the port
 * runs it here: every chart of the game and the user songs mixed as the game
 * mixes it and measured, every preview too, on all but one of the cores
 * while this page draws the count.
 *
 * Only what is new is measured. The results are cached by file size and
 * time in the settings folder's `loudness.cache` (ez2render --library uses
 * the same one), so after an import the run takes as long as the new songs
 * do. TEST stops a run: the files measured so far go into the cache, the
 * old loudness.ini stays as it was, and the next run takes up the rest.
 *
 * Nothing on disk but those two files is written; a song is never touched.
 */
#include "ez2play.h"

#include "../../ez2/loudscan.h"
#include "../../ez2/cfgdir.h"
#include "../../ez2/thread.h"

#define COL_TEXT  0xffffffffu
#define COL_DIM   0xff909090u
#define COL_GOOD  0xff40ff80u
#define COL_WARN  0xffffc040u
#define COL_BAR   0xff00c0ffu
#define COL_TRACK 0xff303030u

enum { M_RUNNING, M_STOPPING, M_DONE, M_STOPPED, M_NOTHING, M_FAILED };

static ez2_loud_scan g_scan;     /* 15k jobs: not on the stack */

/* The cache, in the settings folder; 0 when there is no settings folder. */
static int cache_path(char *out, size_t n)
{
    const char *dir = ez2_cfgdir();

    if (!dir || !dir[0])
        return 0;
    return (size_t)snprintf(out, n, "%s/loudness.cache", dir) < n;
}

static void fmt_time(char *out, size_t n, double seconds)
{
    long s = (long)(seconds + 0.5);

    if (s >= 3600)
        snprintf(out, n, "%ld:%02ld:%02ld", s / 3600, (s / 60) % 60, s % 60);
    else
        snprintf(out, n, "%ld:%02ld", s / 60, s % 60);
}

/* A count of the jobs one predicate picks. */
static int count_jobs(int (*pick)(const ez2_loud_job *))
{
    int i, n = 0;

    for (i = 0; i < g_scan.n; i++)
        if (pick(&g_scan.job[i]))
            n++;
    return n;
}

static int job_failed(const ez2_loud_job *j) { return j->state == EZ2_LJ_FAILED; }

/* What the run found: the game's level and each bank against it. */
static void draw_summary(int y, int written, const char *ini)
{
    ez2_loud_bank rows[12];
    double ref_play, ref_prev;
    char line[160];
    int n, i, from_game, silent, incomplete, bad;

    from_game = ez2_loud_scan_reference(&g_scan, &ref_play, &ref_prev);
    if (written >= 0) {
        const char *slash = strrchr(ini, '/');

        snprintf(line, sizeof line, "wrote %s: %d charts and previews",
                 slash ? slash + 1 : ini, written);
        ezDrawText(20, y, line, COL_GOOD);
    } else {
        snprintf(line, sizeof line, "could not write %s", ini);
        ezDrawText(20, y, line, COL_WARN);
    }
    y += 24;
    if (from_game)
        snprintf(line, sizeof line, "the game's own level: play %.1f LUFS, previews %.1f LUFS",
                 ref_play, ref_prev);
    else
        snprintf(line, sizeof line, "no game charts measured: the reference is %.0f LUFS",
                 ref_play);
    ezDrawText(20, y, line, COL_TEXT);
    y += 28;

    ezDrawText(20, y, "bank     what       files   median   to the game", COL_DIM);
    y += 20;
    n = ez2_loud_scan_banks(&g_scan, rows, 12);
    for (i = 0; i < n && y < 400; i++) {
        snprintf(line, sizeof line, "%-8.8s %-9s %6d %8.1f   %+5.1f dB",
                 rows[i].bank, rows[i].preview ? "previews" : "charts", rows[i].n,
                 rows[i].median,
                 (rows[i].preview ? ref_prev : ref_play) - rows[i].median);
        ezDrawText(20, y, line, COL_TEXT);
        y += 18;
    }

    bad = count_jobs(job_failed);
    silent = count_jobs(ez2_loud_job_silent);
    incomplete = count_jobs(ez2_loud_job_incomplete);
    if (bad || silent || incomplete) {
        snprintf(line, sizeof line, "%d would not open, %d silent (left out), "
                 "%d missing part of their sound", bad, silent, incomplete);
        ezDrawText(20, 410, line, COL_WARN);
    }
}

int run_loudness_measure(int frame_limit, const char *shot)
{
    char cache[1100], ini[1100], last[160], line[200];
    const char *songs = ez2_usersongs_root();
    int frames = 0, running = 1, state = M_RUNNING, written = -1;
    int have_cache, threads, finished = 0, todo = 0, failed = 0;
    double t0 = 0.0, t_end = 0.0;

    /* looking takes a moment on a slow disk: say so first */
    ezBeginFrame();
    fill_screen(0xff000000);
    ezSetTextScale(g_font_ok ? 1 : 2);
    ezDrawText(20, 20, "MEASURE LOUDNESS", COL_TEXT);
    ezDrawText(20, 80, "looking for songs...", COL_DIM);
    ezEndFrame();
    ezPresent();

    ez2_loud_scan_init(&g_scan);
    ezp_loud_ini(ini, sizeof ini);
    ez2_loud_scan_collect(&g_scan, g_import_root, songs, g_game_exe, 0);
    have_cache = cache_path(cache, sizeof cache);
    if (have_cache)
        ez2_loud_scan_cache_load(&g_scan, cache);
    /* one core left to the screen and the sound */
    threads = ez2_cpu_count() - 1;
    if (threads < 1)
        threads = 1;
    if (g_scan.n == 0 || !ini[0])
        state = M_NOTHING;
    else if (ez2_loud_scan_start(&g_scan, threads) != 0)
        state = M_FAILED;
    else
        t0 = ezTimeMsF();
    printf("loudness: %d files, %d cached, measuring on %d threads\n",
           g_scan.n, g_scan.cached, threads);

    while (running && ezPlatformPump()) {
        EzInputEvent ev[16];
        int nev, i, y;

        if (state == M_RUNNING || state == M_STOPPING) {
            ez2_loud_scan_progress(&g_scan, &finished, &todo, &failed,
                                   last, (int)sizeof last);
            if (!ez2_loud_scan_busy(&g_scan)) {
                /* every worker is out of work, or has seen the stop
                 * between two files: gather them, and write */
                ez2_loud_scan_wait(&g_scan);
                t_end = ezTimeMsF();
                if (have_cache && !ez2_loud_scan_cache_save(&g_scan, cache))
                    printf("loudness: cannot write %s\n", cache);
                if (state == M_STOPPING) {
                    state = M_STOPPED;
                } else {
                    written = ez2_loud_scan_write(&g_scan, ini);
                    printf("loudness: %s %s, %d entries\n",
                           written >= 0 ? "wrote" : "could not write", ini, written);
                    ez2_loud_lib_sync(ini);     /* heard from the next song */
                    state = M_DONE;
                }
            }
        }

        ezBeginFrame();
        ezSetCombiner(0);
        ezSetBlend(2, 1);
        fill_screen(0xff000000);
        ezSetTextScale(g_font_ok ? 1 : 2);
        ezDrawText(20, 20, "MEASURE LOUDNESS", COL_TEXT);
        y = 70;
        snprintf(line, sizeof line, "%d charts and previews: %d measured before, %d to measure",
                 g_scan.n, g_scan.cached, g_scan.n - g_scan.cached);
        ezDrawText(20, y, line, COL_DIM);
        y += 34;

        switch (state) {
        case M_RUNNING:
        case M_STOPPING: {
            double el = (ezTimeMsF() - t0) / 1000.0, frac;
            char tleft[32] = "";
            int w = 600;

            frac = todo > 0 ? (double)finished / todo : 1.0;
            ezFillRect(20, y, w, 16, COL_TRACK);
            ezFillRect(20, y, (int)(w * frac), 16, COL_BAR);
            y += 28;
            if (finished > 0 && finished < todo) {
                fmt_time(tleft, sizeof tleft, el / finished * (todo - finished));
                snprintf(line, sizeof line, "%d / %d    about %s left    %d threads",
                         finished, todo, tleft, g_scan.threads);
            } else {
                snprintf(line, sizeof line, "%d / %d    %d threads", finished, todo,
                         g_scan.threads);
            }
            ezDrawText(20, y, line, COL_TEXT);
            y += 24;
            if (last[0]) {
                snprintf(line, sizeof line, "%s", last);
                ezDrawText(20, y, line, COL_DIM);
            }
            y += 24;
            if (failed) {
                snprintf(line, sizeof line, "%d would not open", failed);
                ezDrawText(20, y, line, COL_WARN);
            }
            if (state == M_STOPPING)
                ezDrawText(20, 380, "stopping after the files in hand...", COL_WARN);
            ezDrawText(20, 440, "TEST: stop (what is measured is kept)", COL_DIM);
            break;
        }
        case M_DONE: {
            char took[32];

            fmt_time(took, sizeof took, (t_end - t0) / 1000.0);
            if (todo > 0) {
                snprintf(line, sizeof line, "measured %d file%s in %s", todo,
                         todo == 1 ? "" : "s", took);
                ezDrawText(20, y - 10, line, COL_DIM);
            }
            draw_summary(y + 16, written, ini);
            ezDrawText(20, 440, "the levelling uses it from the next song      TEST: back",
                       COL_DIM);
            break;
        }
        case M_STOPPED:
            snprintf(line, sizeof line, "stopped at %d of %d: they are kept, and the next",
                     finished, todo);
            ezDrawText(20, y, line, COL_WARN);
            ezDrawText(20, y + 22, "run measures only the rest. loudness.ini is unchanged.",
                       COL_WARN);
            ezDrawText(20, 440, "TEST: back", COL_DIM);
            break;
        case M_NOTHING:
            ezDrawText(20, y, !ini[0] ? "there is no settings folder to write loudness.ini to"
                                      : "no songs found to measure", COL_WARN);
            if (!g_game_exe)
                ezDrawText(20, y + 22, "(the game's own charts need its unpacked executable)",
                           COL_DIM);
            ezDrawText(20, 440, "TEST: back", COL_DIM);
            break;
        default:
            ezDrawText(20, y, "the measuring could not start", COL_WARN);
            ezDrawText(20, 440, "TEST: back", COL_DIM);
            break;
        }
        ezEndFrame();
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
        frames++;
        if (frame_limit > 0 && frames >= frame_limit)
            running = 0;
        frame_pace();

        nev = menu_events(ev, 16, TT_NONE);
        for (i = 0; i < nev; i++) {
            if (!ev[i].down || ev[i].channel != EZ_IN_TEST)
                continue;
            if (state == M_RUNNING) {
                g_scan.cancel = 1;
                state = M_STOPPING;
            } else if (state != M_STOPPING) {
                running = 0;
            }
        }
    }

    /* left mid-run (a frame limit, the window closed): stop, and keep it */
    if (state == M_RUNNING || state == M_STOPPING) {
        g_scan.cancel = 1;
        ez2_loud_scan_wait(&g_scan);
        if (have_cache)
            ez2_loud_scan_cache_save(&g_scan, cache);
    }
    ez2_loud_scan_free(&g_scan);
    return 1;
}
