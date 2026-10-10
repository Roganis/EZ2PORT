/* ez2render - mix a chart's keysounds to a WAV, with no window and no audio
 * device.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *   ez2render --exe UNPACKED.exe CHART.ez OUT.wav [--seconds N]
 *   ez2render --exe UNPACKED.exe CHART.ez --loudness
 *   ez2render --ssf SOUND.ssf
 *
 *   --gain DB     the chart's mix raised (or lowered) by DB first - what the
 *                 loudness levelling (ez2/loudness.h) puts on its voices
 *   --comp PRESET then the mixer's compressor, light | firm (ez2/mbcomp.h)
 *   --ring        every sample plays to its own end: no stop at the chart's
 *                 last record (m40fd20), and the WAV runs until the last one
 *                 has finished - a song's BGM tail for a video
 *                 (tools/bm3videos.py), not what the cabinet plays
 *
 * Both apply to a WAV too, so a preset can be heard against `off`.
 *
 * --loudness writes no WAV: it measures the mix as the voices sum it - NOT
 * normalised, so a sum past full scale shows as a peak over 0 dB - and prints
 * one tab-separated line for tools/loudness.py:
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
#include "../ez2/chart.h"
#include "../ez2/crypt.h"
#include "../ez2/ezi.h"
#include "../ez2/vfs.h"
#include "../ez2/keytable.h"
#include "../ez2/ssf.h"
#include "../ez2/file.h"
#include "../ez2/kezvoice.h"
#include "../ez2/mixparam.h"
#include "../ez2/loudness.h"
#include "../ez2/mbcomp.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OUT_RATE 44100

/* ---- file helpers ------------------------------------------------------- */



/* Resolve a possibly-relative, backslashed, wrongly-cased reference against a
 * base directory. The same problem ezPathResolve solves in the platform layer;
 * kept local so this tool does not pull in SDL. */
/* Sample paths go through ez2/vfs.c now: this had its own resolver that
 * folded `..` but did not resolve case, so a .ezi naming IP_17.ssf against a
 * file called ip_17.ssf lost the sample - 1,229 of them in a 400-chart
 * sample. ez2play had a third version that did not even fold `..`. */

/* ---- tempo map ---------------------------------------------------------- */

/* The chart stores ticks; audio needs seconds. 192 ticks to a measure and four
 * beats to a measure gives 48 ticks a beat, so a tick is 60 / (bpm * 48)
 * seconds - until a type-3 event changes the BPM, which charts do freely.
 *
 * SIMPLIFICATION, stated rather than hidden: type-4 (beats per measure) events
 * are ignored, so a chart in anything but 4/4 will drift. None of the 5-key
 * charts checked so far carries one. */
/* The tempo map lives in ez2/chart.c - it was three copies, one per tool. */

/* ---- sample bank -------------------------------------------------------- */

typedef struct {
    unsigned char *bytes;      /* the whole .ssf file */
    ez2_ssf        ssf;
    int            loaded;
} Sample;

/* ---- mixing ------------------------------------------------------------- */

/* THE ENGINE'S OWN LEVEL AND PAN, as the player uses them. Each note goes
 * through ez2/kezvoice.h - KEZPlayer's voices: a voice belongs to a SAMPLE
 * (two buffers each, round robin), a track entry points at its last one,
 * the track's VOLUME records scale every later note on it, a note with byte
 * 9 of 0x14 cuts the buffer it replaces, and the walk's end stops every
 * entry's buffer (m40fd20). The level and pan it returns are DirectSound's
 * hundredths of a dB - an attenuation, and a pan that attenuates one side
 * rather than panning across. This tool used to mix every note as a free
 * copy of its sample with its own velocity curve, which is not what the
 * cabinet plays: a retriggered buffer restarts, it does not stack. */
static double ds_gain(int hundredths)
{
    return pow(10.0, (double)hundredths / 2000.0);
}

static void ds_pan_gains(int pan, double *left, double *right)
{
    *left = *right = 1.0;
    if (pan > 0)
        *left = ds_gain(-pan);
    else if (pan < 0)
        *right = ds_gain(pan);
}

/* One buffer's current playback: from `start` (an output frame) until the
 * buffer is restarted or stopped. */
typedef struct {
    int    on;
    size_t start;
    int    level, pan;
} Playing;

/* Mix a finished playback of sample `smp` into `mix`, cut at `end`. */
static void mix_playback(double *mix, size_t mix_frames, const Sample *smp,
                         const Playing *pb, size_t end)
{
    size_t f, frames = ez2_ssf_frames(&smp->ssf);
    double gain = ds_gain(pb->level), lg, rg;

    ds_pan_gains(pb->pan, &lg, &rg);
    /* Sample rates other than 44.1k do occur (about 8% of the library);
     * they are resampled with a nearest-neighbour step, which is fine for a
     * check-by-ear and not fine for a player. The step and the end test are
     * ez2/ssf.h's, shared with the live mixer. */
    for (f = 0; pb->start + f < mix_frames && pb->start + f < end; f++) {
        size_t src = ez2_ssf_src_frame(f, smp->ssf.sample_rate, OUT_RATE);
        double l, r;

        if (src >= frames)
            break;
        /* Any width, 16-bit units (ez2_ssf_sample). */
        l = ez2_ssf_sample(&smp->ssf, src, 0) * 32768.0;
        r = ez2_ssf_sample(&smp->ssf, src, 1) * 32768.0;
        mix[(pb->start + f) * 2]     += l * gain * lg;
        mix[(pb->start + f) * 2 + 1] += r * gain * rg;
    }
}

/* The walk's records in the order it applies them: a merged list of every
 * note and volume record, by tick, tracks in order within a tick. */
typedef struct {
    unsigned int tick;
    int          track, index;
} WalkRec;

static int cmp_walk(const void *a, const void *b)
{
    const WalkRec *x = (const WalkRec *)a, *y = (const WalkRec *)b;

    if (x->tick != y->tick)
        return x->tick < y->tick ? -1 : 1;
    if (x->track != y->track)
        return x->track < y->track ? -1 : 1;
    return x->index < y->index ? -1 : x->index > y->index;
}

static ez2_kez g_kez;          /* 64 KB of round robin - not on the stack */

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

    if (!(bytes = ez2_file_read(path, &n)) ||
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

int main(int argc, char **argv)
{
    const char *exe = 0, *chart_path = 0, *out_path = 0;
    double limit_seconds = 0.0;
    int check_only = 0, loudness = 0, comp = EZ2_COMP_OFF, ring = 0;
    double gain_db = 0.0;
    const char *ssf_path = 0;
    char dir[2048], ezi_path[2048];
    const char *slash;
    unsigned char *chart_bytes = 0, *ezi_text = 0;
    size_t chart_n = 0, ezi_n = 0;
    ez2_chart chart;
    ez2_ezi index;
    Sample *bank = 0;
    ez2_tempo tempo;
    double *mix = 0;
    size_t mix_frames = 0;
    long played = 0, missing = 0, unmapped = 0;
    double song_seconds = 0.0;
    int i, t, j, rc = 1;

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
        else if (strcmp(argv[i], "--comp") == 0 && i + 1 < argc) {
            const char *c = argv[++i];

            comp = !strcmp(c, "light") ? EZ2_COMP_LIGHT
                 : !strcmp(c, "firm")  ? EZ2_COMP_FIRM : EZ2_COMP_OFF;
        }
        else if (!chart_path) chart_path = argv[i];
        else if (!out_path)   out_path = argv[i];
    }
    if (ssf_path)
        return measure_ssf(ssf_path);
    if ((check_only || loudness) && exe && chart_path)
        out_path = "/dev/null";
    if (!exe || !chart_path || !out_path) {
        fputs("usage: ez2render --exe UNPACKED.exe CHART.ez OUT.wav "
              "[--seconds N]\n"
              "       ez2render --exe UNPACKED.exe CHART.ez --loudness\n"
              "       ez2render --ssf SOUND.ssf\n", stderr);
        return 2;
    }

    /* --- chart --- */
    if (!check_exe(exe))
        return 1;
    chart_bytes = ez2_file_read_decrypted(chart_path, exe, EZ2_KEY_EZ, &chart_n);
    if (!chart_bytes) {
        fprintf(stderr, "ez2render: cannot read/decrypt %s\n", chart_path);
        return 1;
    }
    if (ez2_chart_parse(chart_bytes, chart_n, &chart) != EZ2_CHART_OK) {
        fprintf(stderr, "ez2render: %s is not a chart\n", chart_path);
        free(chart_bytes);
        return 1;
    }

    /* --- the sibling .ezi, same basename --- */
    slash = strrchr(chart_path, '/');
    snprintf(dir, sizeof dir, "%.*s", slash ? (int)(slash - chart_path) : 1,
             slash ? chart_path : ".");
    /* Case-resolved: two of the library's indexes are spelled .EZI and .ezI,
     * and string surgery finds neither. */
    if (!ez2_vfs_sibling(chart_path, "ezi", ezi_path, sizeof ezi_path))
        snprintf(ezi_path, sizeof ezi_path, "%s", chart_path);
    ezi_text = ez2_file_read_decrypted(ezi_path, exe, EZ2_KEY_EZI, &ezi_n);
    if (!ezi_text || ez2_ezi_parse((char *)ezi_text, ezi_n, &index) != EZ2_EZI_OK) {
        fprintf(stderr, "ez2render: cannot read the keysound index %s\n", ezi_path);
        goto done;
    }

    /* --- load every sample the index names --- */
    bank = (Sample *)calloc(EZ2_EZI_SLOTS, sizeof *bank);
    if (!bank)
        goto done;
    for (i = 0; i < index.count; i++) {
        const ez2_ezi_entry *e = &index.entries[i];
        char swapped[EZ2_EZI_NAME], full[2048];
        size_t n = 0;
        Sample *s = &bank[e->note];

        /* a note named twice keeps its LAST sample (loadEZI @0x411090) */
        if (ez2_ezi_lookup(&index, e->note) != e)
            continue;
        if (!ez2_ezi_resolve(e->name, swapped, sizeof swapped) ||
            !ez2_vfs_resolve(dir, swapped, full, sizeof full))
            continue;
        s->bytes = ez2_file_read(full, &n);
        if (!s->bytes) { missing++; continue; }
        if (ez2_ssf_parse(s->bytes, n, &s->ssf) != EZ2_SSF_OK) {
            free(s->bytes); s->bytes = 0; missing++; continue;
        }
        s->loaded = 1;
    }

    /* --check resolves the sample bank and stops. The audio path's sweep: a
     * chart that mixes is a chart whose samples were found, and finding them
     * is where the name-and-case rules bite (see scene/bga.c for the same
     * problem twice over). */
    if (check_only) {
        long have = 0, want = 0;
        int b;

        for (b = 0; b < EZ2_EZI_SLOTS; b++)
            if (bank[b].loaded)
                have++;
        want = have + missing;
        printf("%s\tsamples=%ld/%ld\n", chart_path, have, want);
        rc = missing ? 1 : 0;
        goto done;
    }

    /* --- tempo map and song length --- */
    if (ez2_tempo_build(&chart, &tempo) != EZ2_CHART_OK)
        goto done;
    song_seconds = ez2_tempo_seconds(&tempo, chart.total_ticks,
                                   chart.ticks_per_measure) + 2.0;
    if (ring)
        for (t = 0; t < chart.track_count; t++)
            for (j = 0; j < chart.tracks[t].note_count; j++) {
                const ez2_note *e = &chart.tracks[t].notes[j];
                const Sample *smp = &bank[e->key_index];
                double end;

                if (e->type != EZ2_NOTE_NOTE || !smp->loaded ||
                    smp->ssf.sample_rate <= 0)
                    continue;
                end = ez2_tempo_seconds(&tempo, e->tick, chart.ticks_per_measure) +
                      (double)ez2_ssf_frames(&smp->ssf) / smp->ssf.sample_rate + 0.5;
                if (end > song_seconds)
                    song_seconds = end;
            }
    if (limit_seconds > 0.0 && limit_seconds < song_seconds)
        song_seconds = limit_seconds;

    mix_frames = (size_t)(song_seconds * OUT_RATE);
    mix = (double *)calloc(mix_frames * 2, sizeof *mix);
    if (!mix)
        goto done;

    /* --- walk the chart, as the player's clock does --- */
    {
        WalkRec *walk = 0;
        Playing *pb = 0;
        size_t nwalk = 0, w;
        unsigned int last_tick = 0;
        int nvoice = 2 * EZ2_KEZ_IDS, q, stops[2 * EZ2_KEZ_ENTRIES], ns;

        for (t = 0; t < chart.track_count; t++)
            nwalk += (size_t)chart.tracks[t].note_count;
        walk = (WalkRec *)calloc(nwalk ? nwalk : 1, sizeof *walk);
        pb = (Playing *)calloc((size_t)nvoice, sizeof *pb);
        if (!walk || !pb) {
            free(walk); free(pb);
            goto done;
        }
        nwalk = 0;
        for (t = 0; t < chart.track_count; t++)
            for (j = 0; j < chart.tracks[t].note_count; j++) {
                const ez2_note *e = &chart.tracks[t].notes[j];

                /* THE WALK ENDS AT ITS LAST RECORD, of any type */
                if (e->tick > last_tick)
                    last_tick = e->tick;
                if (e->type != EZ2_NOTE_NOTE && e->type != EZ2_NOTE_VOLUME)
                    continue;
                walk[nwalk].tick = e->tick;
                walk[nwalk].track = t;
                walk[nwalk].index = j;
                nwalk++;
            }
        qsort(walk, nwalk, sizeof *walk, cmp_walk);
        ez2_kez_reset(&g_kez);

        for (w = 0; w < nwalk; w++) {
            const ez2_note *e =
                &chart.tracks[walk[w].track].notes[walk[w].index];
            double when = ez2_tempo_seconds(&tempo, e->tick,
                                            chart.ticks_per_measure);
            size_t now = (size_t)(when * OUT_RATE);
            ez2_kez_play pl;
            int loaded;

            if (when >= song_seconds)
                break;
            if (e->type == EZ2_NOTE_VOLUME) {
                ez2_kez_track_volume(&g_kez, walk[w].track, e->value);
                continue;
            }
            loaded = bank[e->key_index].loaded;
            if (!loaded)
                unmapped++;
            pl = ez2_kez_trigger(&g_kez, walk[w].track, e->key_index, loaded,
                                 e->velocity, e->pan, e->unknown);
            if (pl.stop != EZ2_KEZ_NONE && pb[pl.stop].on) {
                mix_playback(mix, mix_frames,
                             &bank[EZ2_KEZ_VOICE_ID(pl.stop)], &pb[pl.stop], now);
                pb[pl.stop].on = 0;
            }
            if (pl.voice == EZ2_KEZ_NONE)
                continue;
            /* m40f520: stop, rewind, play - the buffer's last playback ends
             * here, and it starts again from the top */
            if (pb[pl.voice].on)
                mix_playback(mix, mix_frames,
                             &bank[EZ2_KEZ_VOICE_ID(pl.voice)], &pb[pl.voice], now);
            pb[pl.voice].on = 1;
            pb[pl.voice].start = now;
            pb[pl.voice].level = pl.level;
            pb[pl.voice].pan = pl.pan;
            played++;
        }

        /* m40fd20 at the last record: every entry's current buffer stops */
        if (!ring) {
            size_t end = (size_t)(ez2_tempo_seconds(&tempo, last_tick,
                                                    chart.ticks_per_measure) * OUT_RATE);

            ns = ez2_kez_walk_end(&g_kez, stops, (int)(sizeof stops / sizeof stops[0]));
            for (q = 0; q < ns; q++)
                if (pb[stops[q]].on) {
                    mix_playback(mix, mix_frames, &bank[EZ2_KEZ_VOICE_ID(stops[q])],
                                 &pb[stops[q]], end);
                    pb[stops[q]].on = 0;
                }
        }
        /* and anything an entry let go of rings out */
        for (q = 0; q < nvoice; q++)
            if (pb[q].on)
                mix_playback(mix, mix_frames, &bank[EZ2_KEZ_VOICE_ID(q)], &pb[q],
                             mix_frames);
        free(walk);
        free(pb);
    }

    /* --- the levelling's gain, then the compressor, as the mixer runs them
     * (voices, trim, compressor; the tone and the master come after) --- */
    if (gain_db != 0.0 || comp != EZ2_COMP_OFF) {
        static ez2_mbcomp mb;
        double g = pow(10.0, gain_db / 20.0);
        float buf[4096 * 2];
        size_t f, k;

        ez2_mbcomp_init(&mb, OUT_RATE, comp);
        for (f = 0; f < mix_frames; f += k) {
            for (k = 0; k < 4096 && f + k < mix_frames; k++) {
                buf[k * 2]     = (float)(mix[(f + k) * 2] * g / 32768.0);
                buf[k * 2 + 1] = (float)(mix[(f + k) * 2 + 1] * g / 32768.0);
            }
            ez2_mbcomp_process(&mb, buf, (int)k);
            for (k = 0; k < 4096 && f + k < mix_frames; k++) {
                mix[(f + k) * 2]     = buf[k * 2] * 32768.0;
                mix[(f + k) * 2 + 1] = buf[k * 2 + 1] * 32768.0;
            }
        }
    }

    /* --- --loudness: the raw sum through the meter, and no file --- */
    if (loudness) {
        ez2_loud m;
        float buf[4096 * 2];
        size_t f, k;

        if (ez2_loud_init(&m, OUT_RATE) != 0)
            goto done;
        for (f = 0; f < mix_frames; f += k) {
            for (k = 0; k < 4096 && f + k < mix_frames; k++) {
                buf[k * 2]     = (float)(mix[(f + k) * 2] / 32768.0);
                buf[k * 2 + 1] = (float)(mix[(f + k) * 2 + 1] / 32768.0);
            }
            ez2_loud_add(&m, buf, k);
        }
        print_loudness(&m, played, unmapped, missing);
        ez2_loud_free(&m);
        rc = 0;
        goto done;
    }

    /* --- normalise only if we clipped, then write --- */
    {
        double peak = 0.0;
        size_t k;
        short *pcm16;
        ez2_ssf outfmt;

        for (k = 0; k < mix_frames * 2; k++) {
            double a = mix[k] < 0 ? -mix[k] : mix[k];
            if (a > peak) peak = a;
        }
        pcm16 = (short *)malloc(mix_frames * 2 * sizeof *pcm16);
        if (!pcm16)
            goto done;
        {
            double scale = (peak > 32767.0) ? 32767.0 / peak : 1.0;
            for (k = 0; k < mix_frames * 2; k++) {
                double v = mix[k] * scale;
                pcm16[k] = (short)(v < -32768.0 ? -32768.0
                                 : (v > 32767.0 ? 32767.0 : v));
            }
            memset(&outfmt, 0, sizeof outfmt);
            outfmt.channels    = 2;
            outfmt.sample_rate = OUT_RATE;
            outfmt.bits        = 16;
            outfmt.block_align = 4;
            outfmt.byte_rate   = OUT_RATE * 4;
            outfmt.data_bytes  = mix_frames * 2 * sizeof *pcm16;
            outfmt.data        = (const unsigned char *)pcm16;

            if (!ez2_ssf_write_wav(&outfmt, out_path)) {
                fprintf(stderr, "ez2render: cannot write %s\n", out_path);
                free(pcm16);
                goto done;
            }
            printf("%s\n  \"%s\" v%d, %.2f bpm", chart_path, chart.name,
                   chart.version, chart.bpm);
            if (tempo.count > 1)
                printf(" (%d tempo changes)", tempo.count - 1);
            printf("\n  %ld notes mixed, %ld with no sample, %ld samples missing"
                   " on disk\n", played, unmapped, missing);
            printf("  peak %.0f%s -> %s (%.1fs)\n", peak,
                   scale < 1.0 ? ", normalised" : "", out_path, song_seconds);
        }
        free(pcm16);
    }
    rc = 0;

done:
    if (bank) {
        for (i = 0; i < EZ2_EZI_SLOTS; i++)
            free(bank[i].bytes);
        free(bank);
    }
    free(mix);
    ez2_tempo_free(&tempo);
    if (ezi_text) { ez2_ezi_free(&index); free(ezi_text); }
    ez2_chart_free(&chart);
    free(chart_bytes);
    return rc;
}
