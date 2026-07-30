/* ez2render - mix a chart's keysounds to a WAV, with no window and no audio
 * device.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *   ez2render --exe UNPACKED.exe CHART.ez OUT.wav [--seconds N]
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
#include "../ez2/keytable.h"
#include "../ez2/ssf.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OUT_RATE 44100

/* ---- file helpers ------------------------------------------------------- */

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
    b[sz] = 0;
    fclose(f);
    *n = (size_t)sz;
    return b;
}

static unsigned char *slurp_decrypted(const char *path, const char *exe,
                                      ez2_keykind kind, size_t *n)
{
    ez2_keytable key;
    unsigned char *raw = slurp(path, n);
    unsigned char *plain;

    if (!raw)
        return 0;
    if (ez2_keytable_from_exe(exe, kind, &key) != EZ2_KT_OK) {
        free(raw);
        return 0;
    }
    plain = (unsigned char *)malloc(*n + 1);
    if (!plain) { free(raw); return 0; }
    ez2_decrypt(raw, *n, plain, &key);
    plain[*n] = 0;
    free(raw);
    return plain;
}

/* Resolve a possibly-relative, backslashed, wrongly-cased reference against a
 * base directory. The same problem ezPathResolve solves in the platform layer;
 * kept local so this tool does not pull in SDL. */
static int resolve_path(const char *base_dir, const char *ref,
                        char *out, size_t out_size)
{
    char work[4096];
    size_t i, len;

    snprintf(work, sizeof work, "%s/%s", base_dir, ref);
    len = strlen(work);
    for (i = 0; i < len; i++)
        if (work[i] == '\\')
            work[i] = '/';

    /* Fold "a/../b" down to "b". */
    for (;;) {
        char *dotdot = strstr(work, "/../");
        char *prev;
        if (!dotdot)
            break;
        *dotdot = 0;
        prev = strrchr(work, '/');
        if (!prev) { *dotdot = '/'; break; }
        memmove(prev, dotdot + 3, strlen(dotdot + 3) + 1);
    }
    if (strlen(work) + 1 > out_size)
        return 0;
    strcpy(out, work);
    return 1;
}

/* ---- tempo map ---------------------------------------------------------- */

/* The chart stores ticks; audio needs seconds. 192 ticks to a measure and four
 * beats to a measure gives 48 ticks a beat, so a tick is 60 / (bpm * 48)
 * seconds - until a type-3 event changes the BPM, which charts do freely.
 *
 * SIMPLIFICATION, stated rather than hidden: type-4 (beats per measure) events
 * are ignored, so a chart in anything but 4/4 will drift. None of the 5-key
 * charts checked so far carries one. */
typedef struct { unsigned int tick; float bpm; } TempoPoint;

static int cmp_tempo(const void *a, const void *b)
{
    unsigned int x = ((const TempoPoint *)a)->tick;
    unsigned int y = ((const TempoPoint *)b)->tick;
    return x < y ? -1 : (x > y ? 1 : 0);
}

static TempoPoint *build_tempo(const ez2_chart *c, int *count)
{
    TempoPoint *pts;
    int cap = 16, n = 0, t, j;

    pts = (TempoPoint *)malloc((size_t)cap * sizeof *pts);
    if (!pts)
        return 0;
    pts[n].tick = 0;
    pts[n].bpm  = (c->bpm > 0.0f) ? c->bpm : 120.0f;
    n++;

    for (t = 0; t < c->track_count; t++)
        for (j = 0; j < c->tracks[t].note_count; j++) {
            const ez2_note *e = &c->tracks[t].notes[j];
            if (e->type != EZ2_NOTE_BPM || !(e->bpm > 0.0f) || e->bpm > 1000.0f)
                continue;
            if (n == cap) {
                TempoPoint *big = (TempoPoint *)realloc(pts,
                                       (size_t)cap * 2 * sizeof *pts);
                if (!big) { free(pts); return 0; }
                pts = big; cap *= 2;
            }
            pts[n].tick = e->tick;
            pts[n].bpm  = e->bpm;
            n++;
        }

    qsort(pts, (size_t)n, sizeof *pts, cmp_tempo);
    *count = n;
    return pts;
}

static double tick_to_seconds(const TempoPoint *pts, int n, unsigned int tick,
                              unsigned int ticks_per_measure)
{
    double ticks_per_beat = (ticks_per_measure > 0 ? ticks_per_measure : 192) / 4.0;
    double t = 0.0;
    int i;

    for (i = 0; i < n; i++) {
        unsigned int from = pts[i].tick;
        unsigned int to   = (i + 1 < n) ? pts[i + 1].tick : tick;
        if (from >= tick)
            break;
        if (to > tick)
            to = tick;
        t += (double)(to - from) * 60.0 / ((double)pts[i].bpm * ticks_per_beat);
    }
    return t;
}

/* ---- sample bank -------------------------------------------------------- */

typedef struct {
    unsigned char *bytes;      /* the whole .ssf file */
    ez2_ssf        ssf;
    int            loaded;
} Sample;

/* ---- mixing ------------------------------------------------------------- */

/* velocity -> gain. DirectSound works in hundredths of a dB and the engine's
 * curve is linear in dB: at full master and channel it is 50*(vel-127)/127 dB,
 * so 127 is unity and 0 is about -50 dB. */
static double velocity_gain(unsigned char vel)
{
    double db = 50.0 * ((double)vel - 127.0) / 127.0;
    return pow(10.0, db / 20.0);
}

/* pan -> per-side gain. DirectSound ATTENUATES one side rather than panning
 * across, so a centred note leaves a stereo sample untouched. 0 = hard left,
 * 64 = centre, 127 = hard right. */
static void pan_gains(unsigned char pan, double *left, double *right)
{
    double ds_db = (((double)pan * 20000.0 / 127.0) - 10000.0) / 100.0;
    *left = *right = 1.0;
    if (ds_db > 0.0)
        *left = pow(10.0, -ds_db / 20.0);
    else if (ds_db < 0.0)
        *right = pow(10.0, ds_db / 20.0);
}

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

int main(int argc, char **argv)
{
    const char *exe = 0, *chart_path = 0, *out_path = 0;
    double limit_seconds = 0.0;
    char dir[2048], ezi_path[2048];
    const char *slash;
    unsigned char *chart_bytes = 0, *ezi_text = 0;
    size_t chart_n = 0, ezi_n = 0;
    ez2_chart chart;
    ez2_ezi index;
    Sample *bank = 0;
    TempoPoint *tempo = 0;
    int tempo_n = 0;
    double *mix = 0;
    size_t mix_frames = 0;
    long played = 0, missing = 0, unmapped = 0;
    double song_seconds = 0.0;
    int i, t, j, rc = 1;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--exe") == 0 && i + 1 < argc) exe = argv[++i];
        else if (strcmp(argv[i], "--seconds") == 0 && i + 1 < argc)
            limit_seconds = atof(argv[++i]);
        else if (!chart_path) chart_path = argv[i];
        else if (!out_path)   out_path = argv[i];
    }
    if (!exe || !chart_path || !out_path) {
        fputs("usage: ez2render --exe UNPACKED.exe CHART.ez OUT.wav "
              "[--seconds N]\n", stderr);
        return 2;
    }

    /* --- chart --- */
    if (!check_exe(exe))
        return 1;
    chart_bytes = slurp_decrypted(chart_path, exe, EZ2_KEY_EZ, &chart_n);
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
    snprintf(ezi_path, sizeof ezi_path, "%s", chart_path);
    {
        size_t l = strlen(ezi_path);
        if (l > 3)
            snprintf(ezi_path + l - 2, sizeof ezi_path - (l - 2), "ezi");
    }
    ezi_text = slurp_decrypted(ezi_path, exe, EZ2_KEY_EZI, &ezi_n);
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

        if (s->loaded)
            continue;
        if (!ez2_ezi_resolve(e->name, swapped, sizeof swapped) ||
            !resolve_path(dir, swapped, full, sizeof full))
            continue;
        s->bytes = slurp(full, &n);
        if (!s->bytes) { missing++; continue; }
        if (ez2_ssf_parse(s->bytes, n, &s->ssf) != EZ2_SSF_OK) {
            free(s->bytes); s->bytes = 0; missing++; continue;
        }
        s->loaded = 1;
    }

    /* --- tempo map and song length --- */
    tempo = build_tempo(&chart, &tempo_n);
    if (!tempo)
        goto done;
    song_seconds = tick_to_seconds(tempo, tempo_n, chart.total_ticks,
                                   chart.ticks_per_measure) + 2.0;
    if (limit_seconds > 0.0 && limit_seconds < song_seconds)
        song_seconds = limit_seconds;

    mix_frames = (size_t)(song_seconds * OUT_RATE);
    mix = (double *)calloc(mix_frames * 2, sizeof *mix);
    if (!mix)
        goto done;

    /* --- mix every note --- */
    for (t = 0; t < chart.track_count; t++)
        for (j = 0; j < chart.tracks[t].note_count; j++) {
            const ez2_note *e = &chart.tracks[t].notes[j];
            Sample *s;
            double when, gain, lg, rg;
            size_t start, f, frames;

            if (e->type != EZ2_NOTE_NOTE)
                continue;
            if (e->key_index >= EZ2_EZI_SLOTS) { unmapped++; continue; }
            s = &bank[e->key_index];
            if (!s->loaded) { unmapped++; continue; }

            when = tick_to_seconds(tempo, tempo_n, e->tick,
                                   chart.ticks_per_measure);
            if (when >= song_seconds)
                continue;

            gain = velocity_gain(e->velocity);
            pan_gains(e->pan, &lg, &rg);
            start = (size_t)(when * OUT_RATE);
            frames = ez2_ssf_frames(&s->ssf);
            played++;

            /* Sample rates other than 44.1k do occur (about 7% of the
             * library); they are resampled with a nearest-neighbour step,
             * which is fine for a check-by-ear and not fine for a player. */
            for (f = 0; f + start < mix_frames; f++) {
                size_t src = (s->ssf.sample_rate == OUT_RATE)
                           ? f
                           : (size_t)((double)f * s->ssf.sample_rate / OUT_RATE);
                const short *pcm;
                double l, r;

                if (src >= frames)
                    break;
                if (s->ssf.bits != 16)
                    break;                    /* 178,466 of 178,470 are 16-bit */
                pcm = (const short *)(const void *)s->ssf.data;
                if (s->ssf.channels == 2) {
                    l = pcm[src * 2];
                    r = pcm[src * 2 + 1];
                } else {
                    l = r = pcm[src];
                }
                mix[(start + f) * 2]     += l * gain * lg;
                mix[(start + f) * 2 + 1] += r * gain * rg;
            }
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
            if (tempo_n > 1)
                printf(" (%d tempo changes)", tempo_n - 1);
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
    free(tempo);
    if (ezi_text) { ez2_ezi_free(&index); free(ezi_text); }
    ez2_chart_free(&chart);
    free(chart_bytes);
    return rc;
}
