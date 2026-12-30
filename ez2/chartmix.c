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
#include "soundpack.h"
#include "file.h"
#include "kezvoice.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__SSE2__)
#include <emmintrin.h>
#endif

#define OUT_RATE EZ2_CHARTMIX_RATE

typedef struct {
    unsigned char *bytes;      /* the whole .ssf file (the song's, with one) */
    ez2_ssf        ssf;
    int            loaded;
    int            id;         /* which file: the same number, the same sound */
} Sample;

/* ---- a folder's samples, and the mixes heard in it ------------------------ */

enum { F_ABSENT, F_BAD, F_READ, F_DROPPED };     /* DROPPED: read it again */

typedef struct {
    char          *name;       /* as the index gives it, lower case */
    char          *path;
    int            packed;      /* in the song's pack, not at `path` */
    unsigned char *bytes;
    size_t         n;
    ez2_ssf        ssf;
    int            state, used;
} SongFile;

typedef struct {
    unsigned long long a, b;
    size_t frames;
    long   n;
    int    tag;
} SongMix;

/* What a folder's samples may hold between two charts. The whole of a folder
 * with ten remixes in it is more than a cabinet has for each of its cores. */
#define SONG_KEEP ((size_t)160 << 20)

struct ez2_chartmix_song {
    char      dir[2048];
    SongFile *file;
    int       nfile, capfile;
    int      *slot, nslot;      /* open addressing on the name; -1 empty */
    ez2_soundpack *pack;        /* or null: loose files */
    size_t    held;             /* bytes in memory */
    int       use;              /* the render's number */
    SongMix  *mix;
    int       nmix, capmix;
};

static unsigned long long hash_bytes(unsigned long long h, const void *p, size_t n)
{
    const unsigned char *c = (const unsigned char *)p;

    while (n--)
        h = (h ^ *c++) * 1099511628211ull;
    return h;
}

ez2_chartmix_song *ez2_chartmix_song_new(void)
{
    return (ez2_chartmix_song *)calloc(1, sizeof(ez2_chartmix_song));
}

static void song_empty(ez2_chartmix_song *s)
{
    int i;

    for (i = 0; i < s->nfile; i++) {
        free(s->file[i].name);
        free(s->file[i].path);
        free(s->file[i].bytes);
    }
    ez2_soundpack_free(s->pack);
    s->pack = 0;
    free(s->slot);
    s->slot = 0;
    s->nslot = s->nfile = s->nmix = 0;
    s->held = 0;
}

void ez2_chartmix_song_free(ez2_chartmix_song *s)
{
    if (!s)
        return;
    song_empty(s);
    free(s->file);
    free(s->mix);
    free(s);
}

static int song_slot(const ez2_chartmix_song *s, const char *name)
{
    unsigned at = (unsigned)(hash_bytes(1469598103934665603ull, name, strlen(name)) >> 20);

    for (;; at++) {
        int i = s->slot[at & (unsigned)(s->nslot - 1)];

        if (i < 0 || strcmp(s->file[i].name, name) == 0)
            return (int)(at & (unsigned)(s->nslot - 1));
    }
}

/* A sample at another rate (or of 8 bits) as the mixer would read it at the
 * output's, once for all its playbacks. Left as it is when there is no memory. */
static void song_file_ready(SongFile *f)
{
    size_t frames = ez2_ssf_frames(&f->ssf), n = 0, k, room;
    short *pcm;

    if (f->ssf.bits > 16 || f->ssf.sample_rate <= 0 || !frames ||
        (f->ssf.bits == 16 && f->ssf.sample_rate == OUT_RATE))
        return;
    room = (size_t)((double)frames * OUT_RATE / f->ssf.sample_rate) + 4;
    if (!(pcm = (short *)malloc(room * 4)))
        return;
    while (n < room && (k = ez2_ssf_src_frame(n, f->ssf.sample_rate, OUT_RATE)) < frames) {
        pcm[n * 2]     = (short)(ez2_ssf_sample(&f->ssf, k, 0) * 32768.0f);
        pcm[n * 2 + 1] = (short)(ez2_ssf_sample(&f->ssf, k, 1) * 32768.0f);
        n++;
    }
    free(f->bytes);
    f->bytes = (unsigned char *)pcm;
    f->n = room * 4;
    f->ssf.channels = 2;
    f->ssf.sample_rate = OUT_RATE;
    f->ssf.byte_rate = OUT_RATE * 4;
    f->ssf.block_align = 4;
    f->ssf.bits = 16;
    f->ssf.data_bytes = n * 4;
    f->ssf.data = f->bytes;
}

/* The file `name` of the song's folder, read; 0 out of memory. */
static SongFile *song_file(ez2_chartmix_song *s, const char *name)
{
    char low[EZ2_EZI_NAME], full[2048];
    SongFile *f;
    int i, at;

    for (i = 0; name[i] && i < EZ2_EZI_NAME - 1; i++)
        low[i] = name[i] >= 'A' && name[i] <= 'Z' ? (char)(name[i] + 32) : name[i];
    low[i] = 0;
    if ((s->nfile + 1) * 2 > s->nslot) {
        int n = s->nslot ? s->nslot * 2 : 4096, *slot = (int *)malloc((size_t)n * sizeof *slot);

        if (!slot)
            return 0;
        for (i = 0; i < n; i++)
            slot[i] = -1;
        free(s->slot);
        s->slot = slot;
        s->nslot = n;
        for (i = 0; i < s->nfile; i++)
            s->slot[song_slot(s, s->file[i].name)] = i;
    }
    at = song_slot(s, low);
    if (s->slot[at] < 0) {
        if (s->nfile == s->capfile) {
            int cap = s->capfile ? s->capfile * 2 : 1024;
            SongFile *grown = (SongFile *)realloc(s->file, (size_t)cap * sizeof *grown);

            if (!grown)
                return 0;
            s->file = grown;
            s->capfile = cap;
        }
        f = &s->file[s->nfile];
        memset(f, 0, sizeof *f);
        if (!(f->name = strdup(low)))
            return 0;
        s->slot[at] = s->nfile++;
        if ((f->bytes = ez2_soundpack_read(s->pack, name, &f->n)) != 0) {
            f->packed = 1;
            f->state = F_DROPPED;
        } else if (ez2_vfs_resolve(s->dir, name, full, sizeof full)) {
            f->state = F_DROPPED;
            if (!(f->path = strdup(full)))
                f->state = F_BAD;
        }
    }
    f = &s->file[s->slot[at]];
    if (f->state == F_DROPPED) {
        if (!f->bytes)
            f->bytes = f->packed ? ez2_soundpack_read(s->pack, name, &f->n)
                                 : ez2_sound_image(ez2_file_read(f->path, &f->n), &f->n);
        if (f->bytes && ez2_ssf_parse(f->bytes, f->n, &f->ssf) == EZ2_SSF_OK) {
            song_file_ready(f);
            f->state = F_READ;
            s->held += f->n;
        } else {
            free(f->bytes);
            f->bytes = 0;
            f->state = F_BAD;
        }
    }
    f->used = s->use;
    return f;
}

/* Over what may be held: what this chart does not use goes. */
static void song_trim(ez2_chartmix_song *s)
{
    int i;

    for (i = 0; i < s->nfile && s->held > SONG_KEEP; i++) {
        SongFile *f = &s->file[i];

        if (f->state != F_READ || f->used == s->use)
            continue;
        free(f->bytes);
        f->bytes = 0;
        f->state = F_DROPPED;
        s->held -= f->n;
    }
}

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

/* `n` frames of 16-bit at the output's rate, straight into the mix. */
static void mix_run(float *mix, const unsigned char *p, int channels, size_t n,
                    float gl, float gr)
{
    size_t f = 0;

#if defined(__SSE2__)
    const __m128 g = _mm_setr_ps(gl, gr, gl, gr);

    for (; f + 4 <= n; f += 4) {
        __m128i s;
        __m128 a, b;

        if (channels == 2) {
            s = _mm_loadu_si128((const __m128i *)(const void *)(p + f * 4));
        } else {
            s = _mm_loadl_epi64((const __m128i *)(const void *)(p + f * 2));
            s = _mm_unpacklo_epi16(s, s);
        }
        a = _mm_cvtepi32_ps(_mm_srai_epi32(_mm_unpacklo_epi16(s, s), 16));
        b = _mm_cvtepi32_ps(_mm_srai_epi32(_mm_unpackhi_epi16(s, s), 16));
        _mm_storeu_ps(mix + f * 2, _mm_add_ps(_mm_loadu_ps(mix + f * 2), _mm_mul_ps(a, g)));
        _mm_storeu_ps(mix + f * 2 + 4,
                      _mm_add_ps(_mm_loadu_ps(mix + f * 2 + 4), _mm_mul_ps(b, g)));
    }
#endif
    for (; f < n; f++) {
        const unsigned char *q = p + f * 2 * (size_t)channels;
        const unsigned char *r = channels == 2 ? q + 2 : q;

        mix[f * 2]     += (float)(short)(unsigned short)(q[0] | (q[1] << 8)) * gl;
        mix[f * 2 + 1] += (float)(short)(unsigned short)(r[0] | (r[1] << 8)) * gr;
    }
}

/* Mix a finished playback of sample `smp` into `mix`, cut at `end`. */
/* `mix` is the output from frame `from` on, `mix_frames` where it ends. */
static void mix_playback(float *mix, size_t from, size_t mix_frames, const Sample *smp,
                         const Playing *pb, size_t end)
{
    size_t f = from > pb->start ? from - pb->start : 0;
    size_t frames = ez2_ssf_frames(&smp->ssf);
    double gain = ds_gain(pb->level), lg, rg;

    ds_pan_gains(pb->pan, &lg, &rg);
    /* nine samples in ten */
    if (smp->ssf.bits == 16 && smp->ssf.sample_rate == OUT_RATE &&
        (smp->ssf.channels == 1 || smp->ssf.channels == 2) &&
        smp->ssf.block_align == 2 * smp->ssf.channels) {
        size_t n = end < mix_frames ? end : mix_frames;

        n = n > pb->start ? n - pb->start : 0;
        if (n > frames)
            n = frames;
        if (n > f)
            mix_run(mix + (pb->start + f - from) * 2,
                    smp->ssf.data + f * (size_t)smp->ssf.block_align, smp->ssf.channels,
                    n - f, (float)(gain * lg), (float)(gain * rg));
        return;
    }
    /* Sample rates other than 44.1k do occur (about 8% of the library);
     * they are resampled with a nearest-neighbour step - ssf.h's, shared
     * with the live mixer, as is the end test. */
    for (; pb->start + f < mix_frames && pb->start + f < end; f++) {
        size_t src = ez2_ssf_src_frame(f, smp->ssf.sample_rate, OUT_RATE);
        double l, r;

        if (src >= frames)
            break;
        /* Any width, 16-bit units (ez2_ssf_sample). */
        l = ez2_ssf_sample(&smp->ssf, src, 0) * 32768.0;
        r = ez2_ssf_sample(&smp->ssf, src, 1) * 32768.0;
        mix[(pb->start + f - from) * 2]     += (float)(l * gain * lg);
        mix[(pb->start + f - from) * 2 + 1] += (float)(r * gain * rg);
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

/* What the walk decides: every playback, start to end, in the order they end. */
typedef struct {
    Playing pb;
    int     sample;
    size_t  end;
} Heard;

typedef struct {
    Heard *h;
    size_t n, cap;
} Plan;

static int plan_add(Plan *p, const Playing *pb, int sample, size_t end)
{
    if (p->n == p->cap) {
        size_t cap = p->cap ? p->cap * 2 : 4096;
        Heard *grown = (Heard *)realloc(p->h, cap * sizeof *grown);

        if (!grown)
            return -1;
        p->h = grown;
        p->cap = cap;
    }
    p->h[p->n].pb = *pb;
    p->h[p->n].sample = sample;
    p->h[p->n++].end = end;
    return 0;
}

/* The mix the plan makes, as two sums over its playbacks - which chart's track
 * each was on does not come into it. */
static void plan_sum(const Plan *p, const Sample *bank, size_t frames, SongMix *m)
{
    size_t i;

    memset(m, 0, sizeof *m);
    m->frames = frames;
    for (i = 0; i < p->n; i++) {
        const Heard *h = &p->h[i];
        const Sample *s = &bank[h->sample];
        size_t len = ez2_ssf_frames(&s->ssf), end = h->end < frames ? h->end : frames;
        long long v[5];
        unsigned long long x;

        /* where it falls silent: cut, or run out */
        if (s->ssf.sample_rate > 0)
            len = (size_t)(((unsigned long long)len * OUT_RATE + (unsigned)s->ssf.sample_rate - 1) /
                           (unsigned)s->ssf.sample_rate);
        if (end > h->pb.start + len)
            end = h->pb.start + len;
        if (end <= h->pb.start)
            continue;
        v[0] = s->id;
        v[1] = (long long)h->pb.start;
        v[2] = (long long)end;
        v[3] = h->pb.level;
        v[4] = h->pb.pan;
        x = hash_bytes(1469598103934665603ull, v, sizeof v);
        m->a += x;
        x ^= x >> 31;
        x *= 0x9e3779b97f4a7c15ull;
        m->b += x ^ (x >> 29);
        m->n++;
    }
}

static int cmp_heard(const void *a, const void *b)
{
    size_t x = ((const Heard *)a)->pb.start, y = ((const Heard *)b)->pb.start;

    return x < y ? -1 : x > y;
}

/* The plan mixed and handed over, a window at a time. */
#define WINDOW 8192
static int plan_play(Plan *p, const Sample *bank, size_t frames, const ez2_chartmix_opts *o)
{
    float *buf = (float *)malloc(WINDOW * 2 * sizeof *buf);
    size_t *on = (size_t *)malloc((p->n ? p->n : 1) * sizeof *on);
    size_t at, next = 0, non = 0, k, n;

    if (!buf || !on) {
        free(buf);
        free(on);
        return -1;
    }
    qsort(p->h, p->n, sizeof *p->h, cmp_heard);
    for (at = 0; at < frames; at += n) {
        n = frames - at < WINDOW ? frames - at : WINDOW;
        memset(buf, 0, n * 2 * sizeof *buf);
        while (next < p->n && p->h[next].pb.start < at + n)
            on[non++] = next++;
        for (k = 0; k < non; ) {
            const Heard *h = &p->h[on[k]];
            const Sample *s = &bank[h->sample];

            mix_playback(buf, at, at + n, s, &h->pb, h->end);
            if (h->end <= at + n ||
                ez2_ssf_at_end(at + n - h->pb.start, ez2_ssf_frames(&s->ssf),
                               s->ssf.sample_rate, OUT_RATE))
                on[k] = on[--non];          /* over */
            else
                k++;
        }
        o->sink(o->sink_user, buf, n);
    }
    free(buf);
    free(on);
    return 0;
}

/* The walk itself, as the player's clock runs it. 0, or -1 out of memory. */
static int walk_chart(const ez2_chart *chart, const ez2_tempo *tempo,
                      Sample *bank, int ring, ez2_chartmix *out, Plan *plan)
{
    WalkRec *walk = 0;
    Playing *pb = 0;
    ez2_kez *kez = 0;              /* 64 KB of round robin - not on the stack */
    size_t nwalk = 0, w;
    unsigned int last_tick = 0;
    int nvoice = 2 * EZ2_KEZ_IDS, bad = 0, q, t, j, stops[2 * EZ2_KEZ_ENTRIES], ns;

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
            bad |= plan_add(plan, &pb[pl.stop], EZ2_KEZ_VOICE_ID(pl.stop), now);
            pb[pl.stop].on = 0;
        }
        if (pl.voice == EZ2_KEZ_NONE)
            continue;
        /* m40f520: stop, rewind, play - the buffer's last playback ends
         * here, and it starts again from the top */
        if (pb[pl.voice].on)
            bad |= plan_add(plan, &pb[pl.voice], EZ2_KEZ_VOICE_ID(pl.voice), now);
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
                bad |= plan_add(plan, &pb[stops[q]], EZ2_KEZ_VOICE_ID(stops[q]), end);
                pb[stops[q]].on = 0;
            }
    }
    /* and anything an entry let go of rings out */
    for (q = 0; q < nvoice; q++)
        if (pb[q].on)
            bad |= plan_add(plan, &pb[q], EZ2_KEZ_VOICE_ID(q), out->frames);
    free(walk);
    free(pb);
    free(kez);
    return bad;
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
    Plan plan = { 0, 0, 0 };
    ez2_soundpack *pack = 0;
    ez2_chartmix_song *song;
    int have_chart = 0, have_index = 0, have_tempo = 0;
    int i, t, j, rc;

    memset(out, 0, sizeof *out);
    if (!opts)
        opts = &none;
    song = opts->song;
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

    if (song) {
        if (strcmp(song->dir, dir) != 0) {
            song_empty(song);
            snprintf(song->dir, sizeof song->dir, "%s", dir);
            song->pack = ez2_soundpack_open(dir, 0, 0);
        }
        song->use++;
    } else {
        pack = ez2_soundpack_open(dir, 0, 0);
    }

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

        if (opts->stop && *opts->stop) {
            rc = EZ2_CHARTMIX_STOPPED;
            goto done;
        }
        /* a note named twice keeps its LAST sample (loadEZI @0x411090) */
        if (ez2_ezi_lookup(&index, e->note) != e)
            continue;
        if (!ez2_ezi_resolve(e->name, swapped, sizeof swapped))
            continue;
        if (song) {
            SongFile *f = song_file(song, swapped);

            if (!f || f->state == F_BAD) { out->missing++; continue; }
            if (f->state != F_READ)
                continue;
            s->bytes = f->bytes;
            s->ssf = f->ssf;
            s->id = (int)(f - song->file);
            s->loaded = 1;
            out->samples++;
            continue;
        }
        if (!(s->bytes = ez2_soundpack_read(pack, swapped, &n))) {
            if (!ez2_vfs_resolve(dir, swapped, full, sizeof full))
                continue;
            s->bytes = ez2_sound_image(ez2_file_read(full, &n), &n);
        }
        if (!s->bytes) { out->missing++; continue; }
        if (ez2_ssf_parse(s->bytes, n, &s->ssf) != EZ2_SSF_OK) {
            free(s->bytes); s->bytes = 0; out->missing++; continue;
        }
        s->loaded = 1;
        out->samples++;
    }
    if (song)
        song_trim(song);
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
    if (walk_chart(&chart, &tempo, bank, opts->ring, out, &plan) != 0) {
        rc = EZ2_CHARTMIX_MEMORY;
        goto done;
    }
    if (song && opts->tag > 0) {
        SongMix m;

        plan_sum(&plan, bank, out->frames, &m);
        for (i = 0; i < song->nmix; i++)
            if (song->mix[i].a == m.a && song->mix[i].b == m.b &&
                song->mix[i].n == m.n && song->mix[i].frames == m.frames) {
                out->same_as = song->mix[i].tag;
                rc = EZ2_CHARTMIX_OK;
                goto done;
            }
        if (song->nmix == song->capmix) {
            int cap = song->capmix ? song->capmix * 2 : 64;
            SongMix *grown = (SongMix *)realloc(song->mix, (size_t)cap * sizeof *grown);

            if (grown) {
                song->mix = grown;
                song->capmix = cap;
            }
        }
        m.tag = opts->tag;
        if (song->nmix < song->capmix)
            song->mix[song->nmix++] = m;
    }
    if (opts->sink ? plan_play(&plan, bank, out->frames, opts) != 0
                   : !(out->mix = (float *)calloc(out->frames * 2 + 2, sizeof *out->mix))) {
        /* nothing was mixed under this tag */
        if (song && song->nmix && song->mix[song->nmix - 1].tag == opts->tag)
            song->nmix--;
        rc = EZ2_CHARTMIX_MEMORY;
        goto done;
    }
    if (out->mix) {
        size_t k;

        for (k = 0; k < plan.n; k++)
            mix_playback(out->mix, 0, out->frames, &bank[plan.h[k].sample], &plan.h[k].pb,
                         plan.h[k].end);
    }
    rc = EZ2_CHARTMIX_OK;

done:
    ez2_soundpack_free(pack);
    free(plan.h);
    if (bank) {
        for (i = 0; !song && i < EZ2_EZI_SLOTS; i++)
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
        ez2_chartmix_free(out);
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
    case EZ2_CHARTMIX_STOPPED:   return "stopped";
    }
    return "unknown error";
}
