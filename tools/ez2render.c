/* ez2render - mix a chart's keysounds to a WAV, with no window and no audio
 * device.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *   ez2render --exe UNPACKED.exe CHART.ez OUT.wav [--seconds N]
 *   ez2render --exe UNPACKED.exe CHART.ez --loudness
 *   ez2render --ssf SOUND.ssf
 *   ez2render --library [--root GAME] [--exe UNPACKED.exe] [--songs DIR]
 *             [-j N] [--out FILE] [--only key,key] [--report-only]
 *
 *   --gain DB     the chart's mix raised (or lowered) by DB first - what the
 *                 loudness levelling (ez2/loudness.h) puts on its voices
 *   --comp PRESET then the mixer's compressor: light, firm, punch, heavy (ez2/mbcomp.h)
 *   --master W,A,S,L[,V]  the rest of the master chain (ez2/master.h): warmth, air
 *                 and width 0..3, limiter 0..2, and at a master volume of V percent
 *                 the output stage as well, so what is written is what is heard
 *   --ring        every sample plays to its own end: no stop at the chart's
 *                 last record (m40fd20), and the WAV runs until the last one
 *                 has finished - a song's BGM tail for a
 *                 video, not what the cabinet plays
 *
 * Both apply to a WAV too, so a preset can be heard against `off`.
 *
 * --loudness writes no WAV: it measures the mix as the voices sum it - NOT
 * normalised, so a sum past full scale shows as a peak over 0 dB - and prints
 * one tab-separated line:
 *
 *     loudness <LUFS> <peak dBFS> <seconds> <notes> <unmapped> <missing> <LRA>
 *
 * --ssf measures one sound file the same way (a preview, at its own rate):
 *
 *     loudness <LUFS> <peak dBFS> <seconds> 0 0 0 <LRA>
 *
 * LRA is the loudness range in LU (EBU Tech 3342) - how far the song moves.
 *
 * The meter is ez2/loudness.h (BS.1770 / EBU R128).
 *
 * --library is the whole sweep (ez2/loudscan.h): every chart and preview of
 * the game and the user songs measured on every core, `<songs>/loudness.ini`
 * written - what the test menu's MEASURE LOUDNESS does, for a script. It
 * was tools/loudness.py. The cache is the settings folder's loudness.cache,
 * the one the test menu uses, so either picks up where the other left off.
 *
 * The mixer itself is ez2/chartmix.h, shared with that sweep.
 *
 * WHY THIS EXISTS. Every format the port has parsed so far was validated in
 * isolation. This is the first thing that puts the whole chain together -
 * decrypt, chart, keysound index, sample, tempo map, velocity and pan - and
 * produces an artefact a human can check by listening. If the tick-to-seconds
 * conversion or the velocity curve is wrong, this is where it becomes obvious,
 * and it is far cheaper to find here than inside a running game loop.
 *
 * It is NOT a player: no judgement, no input, no BGA, no timing loop. It also
 * renders only the keysound track, which is the whole song for EZ2AC - the
 * notes ARE the music.
 *
 * NOTHING IT READS OR WRITES MAY BE COMMITTED - it is the user's game data.
 */
#include "../ez2/chartmix.h"
#include "../ez2/keytable.h"
#include "../ez2/ssf.h"
#include "../ez2/soundpack.h"
#include "../ez2/file.h"
#include "../ez2/loudness.h"
#include "../ez2/master.h"
#include "../ez2/loudscan.h"
#include "../ez2/mbcomp.h"
#include "../ez2/cfgdir.h"
#include "../ez2/thread.h"
#ifdef EZ2_HAVE_VIDEO
#include "../media/audio.h"
#endif

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OUT_RATE EZ2_CHARTMIX_RATE

/* A bad --exe must not be reported as a bad chart: check it once, up front,
 * and name the thing that actually broke. */
static int check_exe(const char *exe)
{
    ez2_keytable k;
    int rc = ez2_keytable_from_exe(exe, EZ2_KEY_EZ, &k);

    if (rc == EZ2_KT_OK)
        return 1;
    fprintf(stderr,
            "%s: --exe %s: %s\n"
            "  It must point at your own UNPACKED EZ2AC executable, and a\n"
            "  relative path resolves against the CURRENT directory.\n",
            "ez2render", exe, ez2_keytable_strerror(rc));
    return 0;
}

/* The line --loudness and --ssf print (see the top of the file). */
static void print_loudness(const ez2_loud *m, long notes, long unmapped,
                           long missing)
{
    printf("loudness\t%.2f\t%.2f\t%.2f\t%ld\t%ld\t%ld\t%.2f\n",
           ez2_loud_integrated(m), ez2_loud_peak_db(m),
           (double)m->frames / m->rate, notes, unmapped, missing,
           ez2_loud_range(m));
}

/* --ssf: one sound file through the meter, at its own rate. */
static int measure_ssf(const char *path)
{
    unsigned char *bytes;
    size_t n = 0, f, frames, k;
    ez2_ssf ssf;
    ez2_loud m;
    float buf[4096 * 2];

    if (!(bytes = ez2_sound_image(ez2_file_read(path, &n), &n)) ||
        ez2_ssf_parse(bytes, n, &ssf) != EZ2_SSF_OK ||
        ez2_loud_init(&m, (double)ssf.sample_rate) != 0) {
        fprintf(stderr, "ez2render: %s is not a sound file\n", path);
        free(bytes);
        return 1;
    }
    frames = ez2_ssf_frames(&ssf);
    for (f = 0; f < frames; f += k) {
        for (k = 0; k < 4096 && f + k < frames; k++) {
            buf[k * 2]     = ez2_ssf_sample(&ssf, f + k, 0);
            buf[k * 2 + 1] = ez2_ssf_sample(&ssf, f + k, 1);
        }
        ez2_loud_add(&m, buf, k);
    }
    print_loudness(&m, 0, 0, 0);
    ez2_loud_free(&m);
    free(bytes);
    return 0;
}

/* ---- --library: the sweep ------------------------------------------------- */

static void library_progress(const ez2_loud_job *j, int finished, int todo,
                             void *user)
{
    (void)j;
    (void)user;
    if (finished % 200 == 0 || finished == todo) {
        printf("  %d/%d\n", finished, todo);
        fflush(stdout);
    }
}

static void list_some(const ez2_loud_scan *s, const char *title,
                      int (*pick)(const ez2_loud_job *))
{
    int i, n = 0;

    for (i = 0; i < s->n; i++)
        if (pick(&s->job[i]))
            n++;
    if (!n)
        return;
    printf("\n%d %s:\n", n, title);
    for (i = 0, n = 0; i < s->n && n < 20; i++)
        if (pick(&s->job[i])) {
            printf("  %s\n", s->job[i].path);
            n++;
        }
}

static int failed(const ez2_loud_job *j) { return j->state == EZ2_LJ_FAILED; }

static int run_library(const char *root, const char *exe, const char *songs,
                       int threads, const char *out, const char *only,
                       int report_only)
{
    static ez2_loud_scan s;
    ez2_loud_bank rows[64];
    char cache[1100], ini[1100], probe[1100];
    double ref_play, ref_prev;
    int n, i;

    if (root && !exe) {
        /* the drop-in's own name for it, as find_game_exe looks first */
        snprintf(probe, sizeof probe, "%s/EZ2AC_Unpacked.exe", root);
        exe = probe;
    }
    if (root && !check_exe(exe))
        return 1;
    if (!songs && ez2_cfgdir()) {
        static char dflt[1100];

        snprintf(dflt, sizeof dflt, "%s/songs", ez2_cfgdir());
        songs = dflt;
    }
    if (only && !report_only && !out) {
        fputs("ez2render: --only measures part of the library; give --out or "
              "--report-only rather than replace loudness.ini with that part\n",
              stderr);
        return 2;
    }

    ez2_loud_scan_init(&s);
    if (ez2_loud_scan_collect(&s, root, songs, root ? exe : 0, only) == 0) {
        fprintf(stderr, "ez2render: nothing to measure (no --root, and no "
                "packages in %s)\n", songs ? songs : "(no songs folder)");
        return 1;
    }
    cache[0] = 0;
    if (ez2_cfgdir())
        snprintf(cache, sizeof cache, "%s/loudness.cache", ez2_cfgdir());
    if (cache[0])
        ez2_loud_scan_cache_load(&s, cache);
    printf("ez2render: %d files, %d cached, %d to measure on %d threads\n",
           s.n, s.cached, s.n - s.cached,
           threads > 0 ? threads : ez2_cpu_count());
    fflush(stdout);
    s.on_job = library_progress;
    if (ez2_loud_scan_start(&s, threads) != 0) {
        fputs("ez2render: cannot start the sweep\n", stderr);
        return 1;
    }
    ez2_loud_scan_wait(&s);
    if (cache[0] && !ez2_loud_scan_cache_save(&s, cache))
        fprintf(stderr, "ez2render: cannot write the cache %s\n", cache);

    if (!ez2_loud_scan_reference(&s, &ref_play, &ref_prev))
        printf("ez2render: no game charts measured - [Reference] falls back "
               "to -6 LUFS\n");
    n = ez2_loud_scan_banks(&s, rows, 64);
    printf("\n%-8s %-8s %5s  %7s %7s %7s  %6s  %s\n", "bank", "what", "n",
           "p10", "median", "p90", "spread", "to reach the game");
    for (i = 0; i < n; i++)
        printf("%-8s %-8s %5d  %7.1f %7.1f %7.1f  %6.1f  %+.1f dB\n",
               rows[i].bank, rows[i].preview ? "preview" : "play", rows[i].n,
               rows[i].p10, rows[i].median, rows[i].p90, rows[i].spread,
               (rows[i].preview ? ref_prev : ref_play) - rows[i].median);
    list_some(&s, "files would not measure", failed);
    list_some(&s, "files are silent (left out)", ez2_loud_job_silent);
    list_some(&s, "charts measured without part of their sound (sample files "
              "missing, or over 5% of notes with no sample) - their figure is low",
              ez2_loud_job_incomplete);
    if (!report_only) {
        if (out)
            snprintf(ini, sizeof ini, "%s", out);
        else
            snprintf(ini, sizeof ini, "%s/loudness.ini", songs);
        if (ez2_loud_scan_write(&s, ini) < 0) {
            fprintf(stderr, "ez2render: cannot write %s\n", ini);
            ez2_loud_scan_free(&s);
            return 1;
        }
        printf("\nwrote %s\n", ini);
    }
    ez2_loud_scan_free(&s);
    return 0;
}

int main(int argc, char **argv)
{
    const char *exe = 0, *chart_path = 0, *out_path = 0;
    const char *root = 0, *songs = 0, *lib_out = 0, *only = 0;
    double limit_seconds = 0.0;
    int check_only = 0, loudness = 0, comp = EZ2_COMP_OFF, ring = 0;
    int library = 0, report_only = 0, threads = 0;
    double gain_db = 0.0;
    ez2_master_set mset = { 0, 0, 0, 0, 0 };
    int chain = 0, volume = 0;
    const char *ssf_path = 0;
    ez2_chartmix mix;
    ez2_chartmix_opts opts;
    int i, rc;

#ifdef EZ2_HAVE_VIDEO
    ez2_sound_set_decoder(ez2_audio_decode_mem);
#endif
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--exe") == 0 && i + 1 < argc) exe = argv[++i];
        else if (strcmp(argv[i], "--seconds") == 0 && i + 1 < argc)
            limit_seconds = atof(argv[++i]);
        else if (strcmp(argv[i], "--check") == 0) check_only = 1;
        else if (strcmp(argv[i], "--loudness") == 0) loudness = 1;
        else if (strcmp(argv[i], "--ring") == 0) ring = 1;
        else if (strcmp(argv[i], "--ssf") == 0 && i + 1 < argc)
            ssf_path = argv[++i];
        else if (strcmp(argv[i], "--gain") == 0 && i + 1 < argc)
            gain_db = atof(argv[++i]);
        else if (strcmp(argv[i], "--master") == 0 && i + 1 < argc)
            chain = sscanf(argv[++i], "%d,%d,%d,%d,%d", &mset.warmth, &mset.air,
                           &mset.width, &mset.limiter, &volume) >= 4;
        else if (strcmp(argv[i], "--comp") == 0 && i + 1 < argc) {
            const char *c = argv[++i];

            comp = !strcmp(c, "light") ? EZ2_COMP_LIGHT
                 : !strcmp(c, "firm")  ? EZ2_COMP_FIRM
                 : !strcmp(c, "punch") ? EZ2_COMP_PUNCH
                 : !strcmp(c, "heavy") ? EZ2_COMP_HEAVY : EZ2_COMP_OFF;
        }
        else if (strcmp(argv[i], "--library") == 0) library = 1;
        else if (strcmp(argv[i], "--root") == 0 && i + 1 < argc) root = argv[++i];
        else if (strcmp(argv[i], "--songs") == 0 && i + 1 < argc) songs = argv[++i];
        else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) lib_out = argv[++i];
        else if (strcmp(argv[i], "--only") == 0 && i + 1 < argc) only = argv[++i];
        else if (strcmp(argv[i], "--report-only") == 0) report_only = 1;
        else if (strcmp(argv[i], "-j") == 0 && i + 1 < argc) threads = atoi(argv[++i]);
        else if (!chart_path) chart_path = argv[i];
        else if (!out_path)   out_path = argv[i];
    }
    if (library) {
        if (!root)
            root = getenv("EZ2_ROOT");
        if (!exe)
            exe = getenv("EZ2_EXE");
        return run_library(root, exe, songs, threads, lib_out, only, report_only);
    }
    if (ssf_path)
        return measure_ssf(ssf_path);
    if ((check_only || loudness) && exe && chart_path)
        out_path = "/dev/null";
    if (!exe || !chart_path || !out_path) {
        fputs("usage: ez2render --exe UNPACKED.exe CHART.ez OUT.wav "
              "[--seconds N]\n"
              "       ez2render --exe UNPACKED.exe CHART.ez --loudness\n"
              "       ez2render --ssf SOUND.ssf\n"
              "       ez2render --library [--root GAME] [--exe UNPACKED.exe] "
              "[--songs DIR] [-j N]\n"
              "                 [--out FILE] [--only key,key] [--report-only]\n",
              stderr);
        return 2;
    }

    if (!check_exe(exe))
        return 1;
    memset(&opts, 0, sizeof opts);
    opts.seconds = limit_seconds;
    opts.ring = ring;
    opts.check_only = check_only;
    rc = ez2_chartmix_render(chart_path, exe, &opts, &mix);
    if (rc != EZ2_CHARTMIX_OK) {
        fprintf(stderr, "ez2render: %s: %s\n", chart_path, ez2_chartmix_strerror(rc));
        ez2_chartmix_free(&mix);
        return 1;
    }

    /* --check resolves the sample bank and stops. The audio path's sweep: a
     * chart that mixes is a chart whose samples were found, and finding them
     * is where the name-and-case rules bite (see scene/bga.c for the same
     * problem twice over). */
    if (check_only) {
        printf("%s\tsamples=%ld/%ld\n", chart_path, mix.samples,
               mix.samples + mix.missing);
        rc = mix.missing ? 1 : 0;
        ez2_chartmix_free(&mix);
        return rc;
    }

    /* --- the levelling's gain, then the compressor, as the mixer runs them
     * (voices, trim, compressor; the tone and the master come after) --- */
    if (gain_db != 0.0 || comp != EZ2_COMP_OFF || chain) {
        static ez2_master ms;
        double g = pow(10.0, gain_db / 20.0);
        float buf[4096 * 2];
        size_t f, k;

        mset.comp = comp;
        ez2_master_init(&ms, OUT_RATE, &mset);
        for (f = 0; f < mix.frames; f += k) {
            for (k = 0; k < 4096 && f + k < mix.frames; k++) {
                buf[k * 2]     = (float)(mix.mix[(f + k) * 2] * g / 32768.0);
                buf[k * 2 + 1] = (float)(mix.mix[(f + k) * 2 + 1] * g / 32768.0);
            }
            ez2_master_effects(&ms, buf, (int)k);
            if (volume > 0) {
                size_t q;

                for (q = 0; q < k * 2; q++)
                    buf[q] *= (float)volume / 100.0f;
                ez2_master_limit(&ms, buf, (int)k);
                for (q = 0; q < k * 2; q++)
                    buf[q] = ez2_master_knee(buf[q]);
            }
            for (k = 0; k < 4096 && f + k < mix.frames; k++) {
                mix.mix[(f + k) * 2]     = buf[k * 2] * 32768.0f;
                mix.mix[(f + k) * 2 + 1] = buf[k * 2 + 1] * 32768.0f;
            }
        }
    }

    /* --- --loudness: the raw sum through the meter, and no file --- */
    if (loudness) {
        ez2_loud m;
        float buf[4096 * 2];
        size_t f, k;

        rc = 1;
        if (ez2_loud_init(&m, OUT_RATE) == 0) {
            for (f = 0; f < mix.frames; f += k) {
                for (k = 0; k < 4096 && f + k < mix.frames; k++) {
                    buf[k * 2]     = mix.mix[(f + k) * 2] / 32768.0f;
                    buf[k * 2 + 1] = mix.mix[(f + k) * 2 + 1] / 32768.0f;
                }
                ez2_loud_add(&m, buf, k);
            }
            print_loudness(&m, mix.played, mix.unmapped, mix.missing);
            ez2_loud_free(&m);
            rc = 0;
        }
        ez2_chartmix_free(&mix);
        return rc;
    }

    /* --- normalise only if we clipped, then write --- */
    rc = 1;
    {
        double peak = 0.0, scale;
        size_t k;
        short *pcm16;
        ez2_ssf outfmt;

        for (k = 0; k < mix.frames * 2; k++) {
            double a = mix.mix[k] < 0 ? -mix.mix[k] : mix.mix[k];
            if (a > peak) peak = a;
        }
        pcm16 = (short *)malloc(mix.frames * 2 * sizeof *pcm16 + 1);
        if (pcm16) {
            scale = (peak > 32767.0) ? 32767.0 / peak : 1.0;
            for (k = 0; k < mix.frames * 2; k++) {
                double v = mix.mix[k] * scale;
                pcm16[k] = (short)(v < -32768.0 ? -32768.0
                                 : (v > 32767.0 ? 32767.0 : v));
            }
            memset(&outfmt, 0, sizeof outfmt);
            outfmt.channels    = 2;
            outfmt.sample_rate = OUT_RATE;
            outfmt.bits        = 16;
            outfmt.block_align = 4;
            outfmt.byte_rate   = OUT_RATE * 4;
            outfmt.data_bytes  = mix.frames * 2 * sizeof *pcm16;
            outfmt.data        = (const unsigned char *)pcm16;

            if (!ez2_ssf_write_wav(&outfmt, out_path)) {
                fprintf(stderr, "ez2render: cannot write %s\n", out_path);
            } else {
                printf("%s\n  \"%s\" v%d, %.2f bpm", chart_path, mix.name,
                       mix.version, mix.bpm);
                if (mix.tempo_changes)
                    printf(" (%d tempo changes)", mix.tempo_changes);
                printf("\n  %ld notes mixed, %ld with no sample, %ld samples missing"
                       " on disk\n", mix.played, mix.unmapped, mix.missing);
                printf("  peak %.0f%s -> %s (%.1fs)\n", peak,
                       scale < 1.0 ? ", normalised" : "", out_path, mix.seconds);
                rc = 0;
            }
            free(pcm16);
        }
    }
    ez2_chartmix_free(&mix);
    return rc;
}
