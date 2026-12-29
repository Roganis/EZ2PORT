/* ez2play/mastertest.c - MASTER SOUND, on the test menu's SOUND page: the master
 * chain (ez2/master.h) set by ear, and seen at work.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * A few passages of the game's own songs loop, each mixed from its chart as a
 * stage plays it (ez2/chartmix.h) and at the level the levelling gives it - so
 * what is heard here is what a player will hear, which a preview file, mastered
 * on its own, is not. They are mixed on a thread as the page opens: the one asked
 * for first, then the rest.
 *
 * EFFECT 3 is the comparison: the same passage without any of it, and back. What
 * is drawn is the mixer's own account (ezAudioMasterRead): how far each band and
 * the limiter are turned down, and the sound coming in behind the sound going
 * out, the two lines being all a sound card can play.
 *
 * With no executable to read the charts with, the songs' previews play instead.
 */
#include "ez2play.h"

#include "../../ez2/chartmix.h"
#include "../../ez2/file.h"
#include "../../ez2/master.h"
#include "../../ez2/thread.h"

#include <math.h>

#define COL_TEXT 0xffffffffu
#define COL_DIM  0xff909090u
#define COL_ROW  0xffffe040u
#define COL_IN   0xff585858u
#define COL_OVER 0xffb04030u
#define COL_OUT  0xff30a8f0u
#define COL_GR   0xffffa030u
#define COL_BACK 0xff181818u
#define COL_LINE 0xff707070u

/* ---- the passages --------------------------------------------------------- */

#define HEADROOM_DB 14.0        /* a mix in 16 bits: what a chart peaks at, and more */

static const struct {
    const char *label;
    const char *song, *chart;
    double      from, seconds;
} kExample[] = {
    /* chosen by measuring seventy of the shipped charts (2026-12-29) */
    { "LOUD AND BUSY",    "10gothique",   "streetmix1p-10gothique.ez",   48.0, 20.0 },
    { "QUIET, THEN LOUD", "9legend",      "5keymix1p-9legend.ez",        80.0, 20.0 },
    { "BIG BASS",         "substance",    "5keymix1p-substance.ez",      12.0, 20.0 },
    { "BRIGHT",           "7messier",     "streetmix1p-7messier.ez",     44.0, 20.0 },
    { "WIDE",             "5fallenangel", "streetmix1p-5fallenangel.ez", 20.0, 20.0 },
};
#define EXAMPLES ((int)(sizeof kExample / sizeof kExample[0]))

enum { X_WAIT, X_READY, X_NONE };

static struct {
    ez2_mutex    mu;
    ez2_thread   th;
    int          threaded, want;
    volatile int stop;
    int          state[EXAMPLES];       /* under mu, with `data` */
    EzSoundData *data[EXAMPLES];
    char         chart[EXAMPLES][2048]; /* found before the thread starts */
    char         preview[EXAMPLES][2048];
} g_ex;

typedef struct {
    short *pcm;
    size_t at, from, n;
} Take;

static void take_mix(void *user, const float *lr, size_t frames)
{
    Take *t = (Take *)user;
    const float k = (float)pow(10.0, -HEADROOM_DB / 20.0);
    size_t i;

    for (i = 0; i < frames; i++, t->at++) {
        size_t at = t->at - t->from, edge;
        int ch;

        if (t->at < t->from || at >= t->n)
            continue;
        edge = at < t->n - 1 - at ? at : t->n - 1 - at;
        for (ch = 0; ch < 2; ch++) {
            float v = lr[i * 2 + ch] * k;

            if (edge < 441)             /* its ends meet in silence */
                v *= (float)edge / 441.0f;
            if (v > 32767.0f) v = 32767.0f;
            if (v < -32768.0f) v = -32768.0f;
            t->pcm[at * 2 + ch] = (short)v;
        }
    }
}

static EzSoundData *example_mix(int i)
{
    ez2_chartmix_opts o;
    ez2_chartmix mix;
    EzSoundData *d = 0;
    Take t;

    if (!g_ex.chart[i][0])
        return g_ex.preview[i][0] ? ezSoundRead(g_ex.preview[i], 0, 0) : 0;
    memset(&o, 0, sizeof o);
    o.seconds = kExample[i].from + kExample[i].seconds;
    o.sink = take_mix;
    o.sink_user = &t;
    o.stop = &g_ex.stop;
    t.at = 0;
    t.from = (size_t)(kExample[i].from * EZ2_CHARTMIX_RATE);
    t.n = (size_t)(kExample[i].seconds * EZ2_CHARTMIX_RATE);
    t.pcm = (short *)calloc(t.n, 4);
    if (t.pcm && ez2_chartmix_render(g_ex.chart[i], g_game_exe, &o, &mix) == EZ2_CHARTMIX_OK) {
        if (t.at > t.from)
            d = ezSoundFromPcm(t.pcm, (unsigned)t.n);
        ez2_chartmix_free(&mix);
    }
    free(t.pcm);
    return d;
}

static int example_thread(void *arg)
{
    (void)arg;
    ez2_vfs_game_only(1);
    for (;;) {
        EzSoundData *d;
        int i, k;

        ez2_mutex_lock(&g_ex.mu);
        for (k = 0; k < EXAMPLES; k++) {
            i = (g_ex.want + k) % EXAMPLES;
            if (g_ex.state[i] == X_WAIT)
                break;
        }
        if (g_ex.stop || k == EXAMPLES) {
            ez2_mutex_unlock(&g_ex.mu);
            return 0;
        }
        ez2_mutex_unlock(&g_ex.mu);
        d = example_mix(i);
        ez2_mutex_lock(&g_ex.mu);
        g_ex.data[i] = d;
        g_ex.state[i] = d ? X_READY : X_NONE;
        ez2_mutex_unlock(&g_ex.mu);
    }
}

static void examples_open(void)
{
    const char *root = g_import_root;
    int i, keys;

    memset(&g_ex, 0, sizeof g_ex);
    /* derived here, once: the thread then only reads them */
    keys = g_game_exe && ez2_file_prime_keys(g_game_exe);
    for (i = 0; i < EXAMPLES; i++) {
        char rel[300];

        snprintf(rel, sizeof rel, "sound/%s/%s", kExample[i].song, kExample[i].chart);
        if (!keys || !root || !ez2_vfs_resolve(root, rel, g_ex.chart[i], sizeof g_ex.chart[i]))
            g_ex.chart[i][0] = 0;
        snprintf(rel, sizeof rel, "system/preview/%s.ssf", kExample[i].song);
        if (!root || !ez2_vfs_resolve(root, rel, g_ex.preview[i], sizeof g_ex.preview[i]))
            g_ex.preview[i][0] = 0;
    }
    if (ez2_mutex_init(&g_ex.mu) == 0)
        g_ex.threaded = ez2_thread_start(&g_ex.th, example_thread, 0) == 0;
    if (!g_ex.threaded)
        for (i = 0; i < EXAMPLES; i++)
            g_ex.state[i] = X_NONE;
}

static void examples_close(void)
{
    int i;

    if (g_ex.threaded) {
        ez2_mutex_lock(&g_ex.mu);
        g_ex.stop = 1;
        ez2_mutex_unlock(&g_ex.mu);
        ez2_thread_join(&g_ex.th);      /* no longer than one file's reading */
        ez2_mutex_free(&g_ex.mu);
    }
    for (i = 0; i < EXAMPLES; i++)
        ezSoundDataFree(g_ex.data[i]);
}

/* Passage i's state, and its sound the first time it is there. */
static int example_get(int i, EzSound **snd)
{
    EzSoundData *d = 0;
    int state;

    if (!g_ex.threaded)
        return X_NONE;
    ez2_mutex_lock(&g_ex.mu);
    g_ex.want = i;
    state = g_ex.state[i];
    if (state == X_READY && !*snd) {
        d = g_ex.data[i];
        g_ex.data[i] = 0;
    }
    ez2_mutex_unlock(&g_ex.mu);
    if (d && (*snd = ezSoundFromData(d)) != 0) {
        char key[200];

        snprintf(key, sizeof key, "%s/%s", kExample[i].song, kExample[i].chart);
        if (g_ex.chart[i][0])
            ezSoundTrim(*snd, HEADROOM_DB + ezp_loud_trim(0, key));
        else
            ezSoundTrim(*snd, ezp_loud_trim(1, kExample[i].song));
    }
    return *snd ? X_READY : state == X_READY ? X_NONE : state;
}

/* ---- the page ------------------------------------------------------------- */

enum { R_EXAMPLE, R_COMP, R_WARMTH, R_AIR, R_WIDTH, R_LIMITER, R_VOLUME, R_BACK, R_ROWS };

static const char *const kRow[R_ROWS] = {
    "LISTEN TO", "COMPRESSOR", "WARMTH", "AIR", "WIDTH", "LIMITER", "MASTER VOLUME", "BACK"
};
static const char *const kSays[R_ROWS] = {
    "a passage of the game, as a stage plays it",
    "evens out quiet and loud, in three bands. PUNCH lets the hits through",
    "adds the bass's overtones, so small speakers let it be heard",
    "lifts the treble where there is little of it",
    "opens the stereo sides, the bass stays in the middle",
    "turns loud peaks down instead of cutting them. LOUD keeps more volume",
    "with the limiter on it can go higher and stay clean",
    "every change is saved the moment it is made",
};
static const char *const kComp[]   = { "OFF", "LIGHT", "FIRM", "PUNCH", "HEAVY" };
static const char *const kAmount[] = { "OFF", "LOW", "MEDIUM", "HIGH" };
static const char *const kLimit[]  = { "OFF", "CLEAN", "LOUD" };

static void step(int row, int dir, int *example)
{
    int *v = 0, *saved = 0, n = EZ2_MASTER_AMOUNTS;

    switch (row) {
    case R_EXAMPLE:
        *example = (*example + dir + EXAMPLES) % EXAMPLES;
        return;
    case R_COMP:    v = &g_cfg.compressor; saved = &g_cfg_saved.compressor; n = EZ2_COMP_PRESETS; break;
    case R_WARMTH:  v = &g_cfg.warmth;     saved = &g_cfg_saved.warmth; break;
    case R_AIR:     v = &g_cfg.air;        saved = &g_cfg_saved.air; break;
    case R_WIDTH:   v = &g_cfg.width;      saved = &g_cfg_saved.width; break;
    case R_LIMITER: v = &g_cfg.limiter;    saved = &g_cfg_saved.limiter; n = EZ2_LIMIT_MODES; break;
    case R_VOLUME: {
        int at = (dir > 0 ? g_cfg.volume / 5 : (g_cfg.volume + 4) / 5) + dir;

        g_cfg.volume = g_cfg_saved.volume = (at < 0 ? 20 : at > 20 ? 0 : at) * 5;
        ezp_volume_apply();
        break;
    }
    default:
        return;
    }
    if (v)
        *v = *saved = (*v + dir + n) % n;
    if (g_cfg_path[0]) {
        ez2_vfs_makedirs(g_cfg_path);
        ez2_portcfg_save(g_cfg_path, &g_cfg_saved);
    }
}

void master_apply(int on)
{
    ez2_master_set s = { 0, 0, 0, 0, 0 };

    if (on) {
        s.comp = g_cfg.compressor;
        s.warmth = g_cfg.warmth;
        s.air = g_cfg.air;
        s.width = g_cfg.width;
        s.limiter = g_cfg.limiter;
    }
    ezAudioMaster(&s);
}

static const char *value(int row, int example, char *buf, size_t n)
{
    switch (row) {
    case R_EXAMPLE: return kExample[example].label;
    case R_COMP:    return kComp[g_cfg.compressor];
    case R_WARMTH:  return kAmount[g_cfg.warmth];
    case R_AIR:     return kAmount[g_cfg.air];
    case R_WIDTH:   return kAmount[g_cfg.width];
    case R_LIMITER: return kLimit[g_cfg.limiter];
    case R_VOLUME:  snprintf(buf, n, "%d%%", g_cfg.volume); return buf;
    }
    return "";
}

#define WAVE_N 200              /* columns, three pixels each */
#define WAVE_X 20
#define WAVE_Y 352
#define WAVE_H 50               /* half of it */
#define FULL   (WAVE_H * 0.62)  /* full scale in it: room above for what is over */

typedef struct { float in, out; } Column;

/* what is over full scale drawn shorter, to stay on the page */
static int tall(float peak)
{
    double h = peak <= 1.0f ? peak * FULL : FULL + (peak - 1.0f) * FULL * 0.3;

    return h > WAVE_H ? WAVE_H : (int)h;
}

static void draw_wave(const Column *w, int at)
{
    int i;

    ezFillRect(WAVE_X, WAVE_Y - WAVE_H, WAVE_N * 3, WAVE_H * 2, COL_BACK);
    for (i = 0; i < WAVE_N; i++) {
        const Column *c = &w[(at + i) % WAVE_N];
        int x = WAVE_X + i * 3, h = tall(c->in), o = tall(c->out);
        const int full = (int)FULL;

        if (h > full)
            ezFillRect(x, WAVE_Y - h, 2, h * 2, COL_OVER);
        if (h > 0)
            ezFillRect(x, WAVE_Y - (h < full ? h : full), 2, (h < full ? h : full) * 2, COL_IN);
        if (o > 0)
            ezFillRect(x, WAVE_Y - o, 2, o * 2, COL_OUT);
    }
    ezFillRect(WAVE_X, WAVE_Y - (int)FULL - 1, WAVE_N * 3, 1, COL_LINE);
    ezFillRect(WAVE_X, WAVE_Y + (int)FULL, WAVE_N * 3, 1, COL_LINE);
}

/* One hanging bar: how many dB the sound is turned down there. */
static void draw_down(int x, const char *name, double gr, int on)
{
    const int y = 92, h = 126;
    char num[16];
    int d = (int)(-gr / 12.0 * h + 0.5);

    if (d > h)
        d = h;
    ezDrawText(x, y - 22, name, on ? COL_TEXT : COL_DIM);
    ezFillRect(x, y, 40, h, COL_BACK);
    if (d > 0)
        ezFillRect(x, y, 40, d, COL_GR);
    if (on)
        snprintf(num, sizeof num, "%.1f", gr > -0.05 ? 0.0 : gr);
    ezDrawText(x, y + h + 4, on ? num : "off", on ? COL_TEXT : COL_DIM);
}

static double db(double sum, long frames)
{
    double v = frames > 0 ? sum / (2.0 * (double)frames) : 0.0;

    return v > 1e-9 ? 10.0 * log10(v) : -90.0;
}

int run_master_page(int frame_limit, const char *shot)
{
    EzSound *snd[EXAMPLES];
    static Column wave[WAVE_N];
    int frames = 0, running = 1, row = R_EXAMPLE, example = 0, playing = -1;
    int with = 1, at = 0, i;
    double gr[EZ2_COMP_BANDS] = { 0, 0, 0 }, lim = 0.0, in_sum = 0.0, out_sum = 0.0;
    double held = 0.0;

    memset(snd, 0, sizeof snd);
    memset(wave, 0, sizeof wave);
    examples_open();
    ezAudioMasterMeter(1);
    master_apply(1);

    while (running && ezPlatformPump()) {
        EzInputEvent ev[16];
        ez2_master_meters m;
        char line[120], buf[32];
        int nev, state = example_get(example, &snd[example]);

        if (playing != example && state == X_READY) {
            if (playing >= 0)
                ezSoundStop(snd[playing]);
            ezSoundPlay(snd[example], 1);
            playing = example;
        } else if (playing >= 0 && playing != example) {
            ezSoundStop(snd[playing]);
            playing = -1;
        }

        ezAudioMasterRead(&m);
        /* the bars drop at once and come back slowly, to be read */
        for (i = 0; i < EZ2_COMP_BANDS; i++)
            gr[i] = m.band_gr[i] < gr[i] * 0.94 ? m.band_gr[i] : gr[i] * 0.94;
        lim = m.limit_gr < lim * 0.94 ? m.limit_gr : lim * 0.94;
        in_sum = in_sum * 0.98 + m.in_sum;
        out_sum = out_sum * 0.98 + m.out_sum;
        held = held * 0.98 + (double)m.frames;
        if (m.frames > 0 && playing >= 0) {
            Column *c = &wave[at];

            if (frames & 1) {           /* two frames a column: seven seconds */
                if (m.in_peak > c->in) c->in = (float)m.in_peak;
                if (m.out_peak > c->out) c->out = (float)m.out_peak;
                at = (at + 1) % WAVE_N;
            } else {
                c->in = (float)m.in_peak;
                c->out = (float)m.out_peak;
            }
        }

        ezBeginFrame();
        ezSetCombiner(0);
        ezSetBlend(2, 1);
        fill_screen(0xff000000);
        ezSetTextScale(g_font_ok ? 1 : 2);
        ezDrawText(20, 16, "MASTER SOUND", COL_TEXT);
        for (i = 0; i < R_ROWS; i++) {
            unsigned c = i == row ? COL_ROW : COL_TEXT;

            ezDrawText(20, 56 + i * 24, kRow[i], c);
            ezDrawText(190, 56 + i * 24, value(i, example, buf, sizeof buf), c);
        }
        ezDrawText(20, 256, kSays[row], COL_DIM);

        ezDrawText(400, 46, "TURNED DOWN (DB)", COL_DIM);
        draw_down(400, "LOW", gr[0], with && g_cfg.compressor);
        draw_down(456, "MID", gr[1], with && g_cfg.compressor);
        draw_down(512, "HIGH", gr[2], with && g_cfg.compressor);
        draw_down(576, "LIMIT", lim, with && g_cfg.limiter);

        draw_wave(wave, at);
        if (state == X_WAIT)
            ezDrawText(250, WAVE_Y - 8, "preparing the sound...", COL_TEXT);
        else if (state == X_NONE)
            ezDrawText(210, WAVE_Y - 8, "this passage could not be read", COL_TEXT);
        ezDrawText(20, 280, "coming in", 0xffa0a0a0);
        ezDrawText(120, 280, "too loud to play", 0xffe06050);
        ezDrawText(270, 280, "going out", COL_OUT);
        snprintf(line, sizeof line, "in %.1f   out %.1f dB", db(in_sum, (long)held),
                 db(out_sum, (long)held));
        ezDrawText(440, 280, line, COL_TEXT);

        ezDrawText(20, 414, with ? "EFFECT 3: compare with the sound untouched"
                                 : "UNTOUCHED - EFFECT 3: back to your settings",
                   with ? COL_TEXT : COL_GR);
        ezDrawText(20, 440, "1P START up   2P START down   EFFECT 1 / 4 change   TEST on BACK: leave",
                   COL_DIM);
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
            if (!ev[i].down)
                continue;
            switch (ev[i].channel) {
            case EZ_IN_SERVICE:
            case EZ_IN_P2_START: row = (row + 1) % R_ROWS; break;
            case EZ_IN_START:    row = (row + R_ROWS - 1) % R_ROWS; break;
            case EZ_IN_EFFECT3:
                with = !with;
                master_apply(with);
                break;
            case EZ_IN_TEST:
            case EZ_IN_EFFECT1:
            case EZ_IN_EFFECT4:
                if (row == R_BACK) {
                    if (ev[i].channel != EZ_IN_EFFECT4)
                        running = 0;
                    break;
                }
                step(row, ev[i].channel == EZ_IN_EFFECT4 ? -1 : 1, &example);
                if (row != R_EXAMPLE && row != R_VOLUME)
                    with = 1;           /* a change is there to be heard */
                master_apply(with);
                break;
            default:
                break;
            }
        }
    }
    ezAudioMasterMeter(0);
    master_apply(1);
    examples_close();
    for (i = 0; i < EXAMPLES; i++)
        if (snd[i]) {
            ezSoundStop(snd[i]);
            ezSoundFree(snd[i]);
        }
    return 1;
}
