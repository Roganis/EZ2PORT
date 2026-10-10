/* A chart's keysounds mixed offline. See chartmix.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "chartmix.h"
#include "chart.h"
#include "ezi.h"
#include "vfs.h"
#include "ssf.h"
#include "file.h"
#include "kezvoice.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OUT_RATE EZ2_CHARTMIX_RATE

typedef struct {
    unsigned char *bytes;      /* the whole .ssf file */
    ez2_ssf        ssf;
    int            loaded;
} Sample;

/* THE ENGINE'S OWN LEVEL AND PAN, as the player uses them. Each note goes
 * through kezvoice.h - KEZPlayer's voices: a voice belongs to a SAMPLE (two
 * buffers each, round robin), a track entry points at its last one, the
 * track's VOLUME records scale every later note on it, a note with byte 9 of
 * 0x14 cuts the buffer it replaces, and the walk's end stops every entry's
 * buffer (m40fd20). The level and pan it returns are DirectSound's
 * hundredths of a dB - an attenuation, and a pan that attenuates one side
 * rather than panning across. A retriggered buffer restarts, it does not
 * stack. */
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
static void mix_playback(float *mix, size_t mix_frames, const Sample *smp,
                         const Playing *pb, size_t end)
{
    size_t f, frames = ez2_ssf_frames(&smp->ssf);
    double gain = ds_gain(pb->level), lg, rg;

    ds_pan_gains(pb->pan, &lg, &rg);
    /* Sample rates other than 44.1k do occur (about 8% of the library);
     * they are resampled with a nearest-neighbour step - ssf.h's, shared
     * with the live mixer, as is the end test. */
    for (f = 0; pb->start + f < mix_frames && pb->start + f < end; f++) {
        size_t src = ez2_ssf_src_frame(f, smp->ssf.sample_rate, OUT_RATE);
        double l, r;

        if (src >= frames)
            break;
        /* Any width, 16-bit units (ez2_ssf_sample). */
        l = ez2_ssf_sample(&smp->ssf, src, 0) * 32768.0;
        r = ez2_ssf_sample(&smp->ssf, src, 1) * 32768.0;
        mix[(pb->start + f) * 2]     += (float)(l * gain * lg);
        mix[(pb->start + f) * 2 + 1] += (float)(r * gain * rg);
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

/* The walk itself, as the player's clock runs it. 0, or -1 out of memory. */
static int walk_chart(const ez2_chart *chart, const ez2_tempo *tempo,
                      Sample *bank, int ring, ez2_chartmix *out)
{
    WalkRec *walk = 0;
    Playing *pb = 0;
    ez2_kez *kez = 0;              /* 64 KB of round robin - not on the stack */
    size_t nwalk = 0, w;
    unsigned int last_tick = 0;
    int nvoice = 2 * EZ2_KEZ_IDS, q, t, j, stops[2 * EZ2_KEZ_ENTRIES], ns;

    for (t = 0; t < chart->track_count; t++)
        nwalk += (size_t)chart->tracks[t].note_count;
    walk = (WalkRec *)calloc(nwalk ? nwalk : 1, sizeof *walk);
    pb = (Playing *)calloc((size_t)nvoice, sizeof *pb);
    kez = (ez2_kez *)malloc(sizeof *kez);
    if (!walk || !pb || !kez) {
        free(walk); free(pb); free(kez);
        return -1;
    }
    nwalk = 0;
    for (t = 0; t < chart->track_count; t++)
        for (j = 0; j < chart->tracks[t].note_count; j++) {
            const ez2_note *e = &chart->tracks[t].notes[j];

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
    ez2_kez_reset(kez);

    for (w = 0; w < nwalk; w++) {
        const ez2_note *e = &chart->tracks[walk[w].track].notes[walk[w].index];
        double when = ez2_tempo_seconds(tempo, e->tick, chart->ticks_per_measure);
        size_t now = (size_t)(when * OUT_RATE);
        ez2_kez_play pl;
        int loaded;

        if (when >= out->seconds)
            break;
        if (e->type == EZ2_NOTE_VOLUME) {
            ez2_kez_track_volume(kez, walk[w].track, e->value);
            continue;
        }
        loaded = bank[e->key_index].loaded;
        if (!loaded)
            out->unmapped++;
        pl = ez2_kez_trigger(kez, walk[w].track, e->key_index, loaded,
                             e->velocity, e->pan, e->unknown);
        if (pl.stop != EZ2_KEZ_NONE && pb[pl.stop].on) {
            mix_playback(out->mix, out->frames,
                         &bank[EZ2_KEZ_VOICE_ID(pl.stop)], &pb[pl.stop], now);
            pb[pl.stop].on = 0;
        }
        if (pl.voice == EZ2_KEZ_NONE)
            continue;
        /* m40f520: stop, rewind, play - the buffer's last playback ends
         * here, and it starts again from the top */
        if (pb[pl.voice].on)
            mix_playback(out->mix, out->frames,
                         &bank[EZ2_KEZ_VOICE_ID(pl.voice)], &pb[pl.voice], now);
        pb[pl.voice].on = 1;
        pb[pl.voice].start = now;
        pb[pl.voice].level = pl.level;
        pb[pl.voice].pan = pl.pan;
        out->played++;
    }

    /* m40fd20 at the last record: every entry's current buffer stops */
    if (!ring) {
        size_t end = (size_t)(ez2_tempo_seconds(tempo, last_tick,
                                                chart->ticks_per_measure) * OUT_RATE);

        ns = ez2_kez_walk_end(kez, stops, (int)(sizeof stops / sizeof stops[0]));
        for (q = 0; q < ns; q++)
            if (pb[stops[q]].on) {
                mix_playback(out->mix, out->frames,
                             &bank[EZ2_KEZ_VOICE_ID(stops[q])], &pb[stops[q]], end);
                pb[stops[q]].on = 0;
            }
    }
    /* and anything an entry let go of rings out */
    for (q = 0; q < nvoice; q++)
        if (pb[q].on)
            mix_playback(out->mix, out->frames, &bank[EZ2_KEZ_VOICE_ID(q)],
                         &pb[q], out->frames);
    free(walk);
    free(pb);
    free(kez);
    return 0;
}

int ez2_chartmix_render(const char *chart_path, const char *exe,
                        const ez2_chartmix_opts *opts, ez2_chartmix *out)
{
    static const ez2_chartmix_opts none;
    char dir[2048], ezi_path[2048];
    const char *slash, *bslash;
    unsigned char *chart_bytes = 0, *ezi_text = 0;
    size_t chart_n = 0, ezi_n = 0;
    ez2_chart chart;
    ez2_ezi index;
    ez2_tempo tempo;
    Sample *bank = 0;
    int have_chart = 0, have_index = 0, have_tempo = 0;
    int i, t, j, rc;

    memset(out, 0, sizeof *out);
    if (!opts)
        opts = &none;
    if (!chart_path)
        return EZ2_CHARTMIX_NO_FILE;

    /* --- chart --- */
    chart_bytes = ez2_file_read_decrypted(chart_path, exe, EZ2_KEY_EZ, &chart_n);
    if (!chart_bytes)
        return EZ2_CHARTMIX_NO_FILE;
    if (ez2_chart_parse(chart_bytes, chart_n, &chart) != EZ2_CHART_OK) {
        free(chart_bytes);
        return EZ2_CHARTMIX_NOT_CHART;
    }
    have_chart = 1;
    snprintf(out->name, sizeof out->name, "%s", chart.name);
    out->version = chart.version;
    out->bpm = chart.bpm;

    /* --- the sibling .ezi, same basename --- */
    slash = strrchr(chart_path, '/');
    bslash = strrchr(chart_path, '\\');
    if (bslash && (!slash || bslash > slash))
        slash = bslash;
    snprintf(dir, sizeof dir, "%.*s", slash ? (int)(slash - chart_path) : 1,
             slash ? chart_path : ".");
    /* Case-resolved: two of the library's indexes are spelled .EZI and .ezI,
     * and string surgery finds neither. */
    if (!ez2_vfs_sibling(chart_path, "ezi", ezi_path, sizeof ezi_path))
        snprintf(ezi_path, sizeof ezi_path, "%s", chart_path);
    ezi_text = ez2_file_read_decrypted(ezi_path, exe, EZ2_KEY_EZI, &ezi_n);
    if (!ezi_text || ez2_ezi_parse((char *)ezi_text, ezi_n, &index) != EZ2_EZI_OK) {
        rc = EZ2_CHARTMIX_NO_INDEX;
        goto done;
    }
    have_index = 1;

    /* --- load every sample the index names --- */
    bank = (Sample *)calloc(EZ2_EZI_SLOTS, sizeof *bank);
    if (!bank) {
        rc = EZ2_CHARTMIX_MEMORY;
        goto done;
    }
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
        if (!s->bytes) { out->missing++; continue; }
        if (ez2_ssf_parse(s->bytes, n, &s->ssf) != EZ2_SSF_OK) {
            free(s->bytes); s->bytes = 0; out->missing++; continue;
        }
        s->loaded = 1;
        out->samples++;
    }
    if (opts->check_only) {
        rc = EZ2_CHARTMIX_OK;
        goto done;
    }

    /* --- tempo map and song length --- */
    if (ez2_tempo_build(&chart, &tempo) != EZ2_CHART_OK) {
        rc = EZ2_CHARTMIX_TEMPO;
        goto done;
    }
    have_tempo = 1;
    out->tempo_changes = tempo.count > 0 ? tempo.count - 1 : 0;
    out->seconds = ez2_tempo_seconds(&tempo, chart.total_ticks,
                                     chart.ticks_per_measure) + 2.0;
    if (opts->ring)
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
                if (end > out->seconds)
                    out->seconds = end;
            }
    if (opts->seconds > 0.0 && opts->seconds < out->seconds)
        out->seconds = opts->seconds;

    out->frames = (size_t)(out->seconds * OUT_RATE);
    out->mix = (float *)calloc(out->frames * 2 + 2, sizeof *out->mix);
    if (!out->mix || walk_chart(&chart, &tempo, bank, opts->ring, out) != 0) {
        rc = EZ2_CHARTMIX_MEMORY;
        goto done;
    }
    rc = EZ2_CHARTMIX_OK;

done:
    if (bank) {
        for (i = 0; i < EZ2_EZI_SLOTS; i++)
            free(bank[i].bytes);
        free(bank);
    }
    if (have_tempo)
        ez2_tempo_free(&tempo);
    if (have_index)
        ez2_ezi_free(&index);
    free(ezi_text);
    if (have_chart)
        ez2_chart_free(&chart);
    free(chart_bytes);
    if (rc != EZ2_CHARTMIX_OK) {
        free(out->mix);
        out->mix = 0;
        out->frames = 0;
    }
    return rc;
}

void ez2_chartmix_free(ez2_chartmix *m)
{
    if (!m)
        return;
    free(m->mix);
    m->mix = 0;
    m->frames = 0;
}

const char *ez2_chartmix_strerror(int rc)
{
    switch (rc) {
    case EZ2_CHARTMIX_OK:        return "ok";
    case EZ2_CHARTMIX_NO_FILE:   return "cannot read/decrypt the chart";
    case EZ2_CHARTMIX_NOT_CHART: return "not a chart";
    case EZ2_CHARTMIX_NO_INDEX:  return "cannot read the keysound index";
    case EZ2_CHARTMIX_TEMPO:     return "bad tempo map";
    case EZ2_CHARTMIX_MEMORY:    return "out of memory";
    }
    return "unknown error";
}
