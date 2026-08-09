/* ez2play - a playable chart: scrolling notes, keysounds, judgement, score.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *   ez2play --exe UNPACKED.exe CHART.ez [--root ASSETS] [--auto]
 *           [--speed N] [--frames N] [--shot PATH]
 *
 * This is the first thing in the port that is a GAME rather than a tool. It
 * puts together everything the previous milestones built and adds only the
 * loop between them:
 *
 *   crypt + chart + songini   what to play, and by what rules
 *   ezi + ssf                 what it sounds like
 *   mode                      which tracks are lanes and which are backing
 *   score                     what a press is worth
 *   platform/gl               the window, the audio and the input
 *
 * Keys: S D F J K (+ L ; on 7-lane layouts), A/Q scratch, SPACE pedal, ESC
 * quits. --auto plays it perfectly, which is what makes the loop testable
 * without a person.
 *
 * TIME COMES FROM THE AUDIO DEVICE, not from the frame loop. A rhythm game's
 * "now" has to be what the player hears; see ezAudioTimeMs.
 *
 * NOTHING IT READS MAY BE COMMITTED - it is the user's game data.
 */
#include "../ez2/chart.h"
#include "../ez2/crypt.h"
#include "../ez2/ezi.h"
#include "../ez2/gds.h"
#include "../ez2/keytable.h"
#include "../ez2/mixparam.h"
#include "../ez2/mode.h"
#include "../ez2/ranking.h"
#include "../ez2/score.h"
#include "../ez2/songdb.h"
#include "../ez2/songini.h"
#include "../platform/platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* From the platform layer; not in the seam because only a player needs them. */
unsigned int ezAudioTimeMs(void);
int          ezAudioInit(void);
void         ezAudioShutdown(void);
void         ezSetAssetRoot(const char *root);
void         ezSetTextScale(int scale);

#define SCREEN_W      640
#define SCREEN_H      480
#define JUDGE_LINE    400.0f     /* where notes are hit */
#define LEAD_IN_MS    3000       /* silence before the first note */
#define MAX_NOTES     32768

typedef struct {
    double   time_ms;
    int      lane;               /* index into the mode's lane list */
    int      track;
    unsigned key_index;
    unsigned char velocity, pan;
    unsigned hold_ticks;
    double   hold_ms;
    /* Milliseconds per JUDGE tick (1/192 beat) at this note's position. The
     * windows are beat-relative, so every note carries its own conversion -
     * see ez2_tick_ms() and ../../docs/judge-timing.md. */
    double   tick_ms_size;
    int      judged;
} PlayNote;

typedef struct {
    double   time_ms;
    unsigned key_index;
    unsigned char velocity, pan;
    int      fired;
} AutoNote;

static PlayNote  g_notes[MAX_NOTES];
static int       g_note_count;
static AutoNote  g_auto[MAX_NOTES];
static int       g_auto_count;
static EzSound  *g_samples[EZ2_EZI_SLOTS];

/* ---- loading ------------------------------------------------------------ */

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

/* Load the key tables ONCE, up front, and fail loudly there.
 *
 * Doing it per file made every failure look like a bad file: a mistyped or
 * relative --exe reported "cannot read CHART.ez as a chart", which points at
 * the one thing that was fine. Diagnostics should name the thing that broke. */
static int         keys_ready[EZ2_KEY_COUNT];
static ez2_keytable keys[EZ2_KEY_COUNT];

static int load_keys(const char *exe)
{
    int k, rc;

    for (k = 0; k < EZ2_KEY_COUNT; k++) {
        rc = ez2_keytable_from_exe(exe, (ez2_keykind)k, &keys[k]);
        if (rc != EZ2_KT_OK) {
            fprintf(stderr,
                    "ez2play: --exe %s: %s\n"
                    "  It must point at your own UNPACKED EZ2AC executable, and\n"
                    "  a relative path resolves against the CURRENT directory,\n"
                    "  not the chart's.\n",
                    exe, ez2_keytable_strerror(rc));
            return 0;
        }
        keys_ready[k] = 1;
    }
    return 1;
}

static unsigned char *slurp_decrypted(const char *path, const char *exe,
                                      ez2_keykind kind, size_t *n)
{
    ez2_keytable key;
    unsigned char *raw = slurp(path, n), *plain;

    (void)exe;
    if (!raw)
        return 0;
    if (!keys_ready[kind]) { free(raw); return 0; }
    key = keys[kind];
    plain = (unsigned char *)malloc(*n + 1);
    if (!plain) { free(raw); return 0; }
    ez2_decrypt(raw, *n, plain, &key);
    plain[*n] = 0;
    free(raw);
    return plain;
}

/* The tempo map, same shape as ez2render's. */
typedef struct { unsigned int tick; float bpm; } TempoPoint;
static TempoPoint g_tempo[4096];
static int        g_tempo_count;

static int cmp_tempo(const void *a, const void *b)
{
    unsigned x = ((const TempoPoint *)a)->tick, y = ((const TempoPoint *)b)->tick;
    return x < y ? -1 : (x > y ? 1 : 0);
}

static void build_tempo(const ez2_chart *c)
{
    int t, j;

    g_tempo_count = 0;
    g_tempo[g_tempo_count].tick = 0;
    g_tempo[g_tempo_count].bpm  = (c->bpm > 0.0f) ? c->bpm : 120.0f;
    g_tempo_count++;

    for (t = 0; t < c->track_count; t++)
        for (j = 0; j < c->tracks[t].note_count; j++) {
            const ez2_note *e = &c->tracks[t].notes[j];
            if (e->type != EZ2_NOTE_BPM || !(e->bpm > 0.0f) || e->bpm > 1000.0f)
                continue;
            if (g_tempo_count >= (int)(sizeof g_tempo / sizeof g_tempo[0]))
                break;
            g_tempo[g_tempo_count].tick = e->tick;
            g_tempo[g_tempo_count].bpm  = e->bpm;
            g_tempo_count++;
        }
    qsort(g_tempo, (size_t)g_tempo_count, sizeof g_tempo[0], cmp_tempo);
}

static double tick_ms(unsigned int tick, unsigned int tpm)
{
    double per_beat = (tpm ? tpm : 192) / 4.0;
    double t = 0.0;
    int i;

    for (i = 0; i < g_tempo_count; i++) {
        unsigned from = g_tempo[i].tick;
        unsigned to   = (i + 1 < g_tempo_count) ? g_tempo[i + 1].tick : tick;
        if (from >= tick)
            break;
        if (to > tick)
            to = tick;
        t += (double)(to - from) * 60000.0 / ((double)g_tempo[i].bpm * per_beat);
    }
    return t;
}

/* The seam's input channels are the port's own; the descriptor speaks the
 * game's. This is the whole translation, and it is why EZ2_GDS_KEY_* exist. */
static int gds_key_for_channel(int ch)
{
    switch (ch) {
    case EZ_IN_KEY1: return EZ2_GDS_KEY_1;
    case EZ_IN_KEY2: return EZ2_GDS_KEY_2;
    case EZ_IN_KEY3: return EZ2_GDS_KEY_3;
    case EZ_IN_KEY4: return EZ2_GDS_KEY_4;
    case EZ_IN_KEY5: return EZ2_GDS_KEY_5;
    case EZ_IN_KEY6: return EZ2_GDS_KEY_6;
    case EZ_IN_KEY7: return EZ2_GDS_KEY_7;
    case EZ_IN_SCRATCH_UP:   return EZ2_GDS_SCRATCH_UP;
    case EZ_IN_SCRATCH_DOWN: return EZ2_GDS_SCRATCH_DOWN;
    case EZ_IN_PEDAL:        return EZ2_GDS_PEDAL;
    default: return -1;
    }
}

/* The BPM in effect at `tick`, which is what sizes a judge tick there. */
static double bpm_at(unsigned int tick)
{
    double bpm = 120.0;
    int i;

    for (i = 0; i < g_tempo_count; i++) {
        if (i > 0 && g_tempo[i].tick > tick)
            break;
        bpm = g_tempo[i].bpm;
    }
    return bpm;
}

/* The widest a judge tick ever gets on this chart - the slowest BPM in the
 * map. Only used as a conservative bound for the sorted-note early exit; the
 * judgement itself always uses the note's own tick size. */
static double slowest_tick_ms(void)
{
    double slowest = ez2_tick_ms(120.0);
    int i;

    for (i = 0; i < g_tempo_count; i++) {
        double t = ez2_tick_ms(g_tempo[i].bpm);
        if (t > slowest)
            slowest = t;
    }
    return slowest;
}

static int cmp_note(const void *a, const void *b)
{
    double x = ((const PlayNote *)a)->time_ms, y = ((const PlayNote *)b)->time_ms;
    return x < y ? -1 : (x > y ? 1 : 0);
}

static int cmp_auto(const void *a, const void *b)
{
    double x = ((const AutoNote *)a)->time_ms, y = ((const AutoNote *)b)->time_ms;
    return x < y ? -1 : (x > y ? 1 : 0);
}

/* ---- drawing ------------------------------------------------------------ */

static const unsigned int kLaneColour[] = {
    0xff40a0ff, 0xffffffff, 0xff40a0ff, 0xffffffff, 0xff40a0ff,
    0xffffc040, 0xffffc040, 0xffff4040, 0xff40ff80, 0xffc080ff,
    0xff40a0ff, 0xffffffff, 0xff40a0ff, 0xffffffff, 0xff40a0ff, 0xffffc040
};

static void draw_playfield(int lane_count, double now_ms, double speed,
                           const int *lane_down, const ez2_score *sc,
                           const ez2_song_ini *ini, long total_notes,
                           const char *last_judge, double last_judge_at)
{
    float field_w = 44.0f * lane_count;
    float x0 = (SCREEN_W - field_w) * 0.5f;
    char line[96];
    int i;

    /* The lane bed. */
    ezSetBlend(2, 1);                          /* ONE / ZERO */
    ezFillRect((int)x0, 0, (int)field_w, SCREEN_H, 0xff101018);

    ezSetBlend(5, 6);                          /* SRCALPHA / INVSRCALPHA */
    for (i = 0; i < lane_count; i++) {
        float lx = x0 + 44.0f * i;
        /* A pressed lane lights up - the only feedback that says the port
         * heard the key even when no note was there. */
        if (lane_down[i])
            ezDrawRect(lx + 1, 0, lx + 43, SCREEN_H, 0x18ffffff);
        ezDrawRect(lx + 43, 0, lx + 44, SCREEN_H, 0x30ffffff);
    }

    /* The judgement line. */
    ezDrawRect(x0, JUDGE_LINE - 2, x0 + field_w, JUDGE_LINE + 2, 0xc0ff4040);

    /* Notes, nearest first so an overlap reads correctly. */
    for (i = 0; i < g_note_count; i++) {
        PlayNote *n = &g_notes[i];
        double dt = n->time_ms - now_ms;
        float y, lx, hold_top;

        if (n->judged && n->hold_ticks == 0)
            continue;
        if (dt > 4000.0 || dt < -500.0)
            continue;

        y  = (float)(JUDGE_LINE - dt * speed);
        lx = x0 + 44.0f * n->lane;
        if (y < -40.0f || y > SCREEN_H + 40.0f)
            continue;

        if (n->hold_ms > 0.0) {
            hold_top = (float)(y - n->hold_ms * speed);
            ezDrawRect(lx + 14, hold_top, lx + 30, y,
                       n->judged ? 0x60ffffff : 0x80ffffff);
        }
        ezDrawRect(lx + 3, y - 6, lx + 41, y + 6,
                   n->judged ? 0x40ffffff : kLaneColour[n->lane % 16]);
    }

    /* HUD. */
    ezSetTextScale(2);
    snprintf(line, sizeof line, "COMBO %ld", sc->display_combo);
    ezDrawText(16, 16, line, 0xffffffff);
    snprintf(line, sizeof line, "SCORE %ld", sc->score);
    ezDrawText(16, 32, line, 0xffffffff);
    snprintf(line, sizeof line, "%s %d.%02d%%",
             ez2_rank_name(ez2_score_rank(ez2_score_rate(sc, total_notes))),
             (int)ez2_score_rate(sc, total_notes),
             (int)(ez2_score_rate(sc, total_notes) * 100) % 100);
    ezDrawText(16, 48, line, 0xffffc040);

    snprintf(line, sizeof line, "K %ld C %ld G %ld M %ld",
             sc->counts[EZ2_J_KOOL], sc->counts[EZ2_J_COOL],
             sc->counts[EZ2_J_GOOD], sc->counts[EZ2_J_MISS]);
    ezDrawText(16, 440, line, 0xffa0a0a0);

    /* The gauge, down the right edge. */
    {
        float h = (float)(sc->gauge / sc->gauge_max) * 400.0f;
        ezDrawRect(600, 40, 624, 440, 0x40ffffff);
        ezDrawRect(600, 440 - h, 624, 440,
                   sc->gauge < 30.0f ? 0xffff4040 : 0xff40ff80);
        snprintf(line, sizeof line, "%d", (int)sc->gauge);
        ezDrawText(600, 20, line, 0xffffffff);
    }

    /* The last judgement, fading. */
    if (last_judge && now_ms - last_judge_at < 400.0) {
        ezSetTextScale(3);
        ezDrawText(SCREEN_W / 2 - 30, 300, last_judge, 0xffffffff);
        ezSetTextScale(2);
    }

    snprintf(line, sizeof line, "WINDOW %d %d %d %d T",
             ini->kool_ticks, ini->cool_ticks, ini->good_ticks, ini->miss_ticks);
    ezDrawText(400, 16, line, 0xff808080);
}

/* ---- main --------------------------------------------------------------- */
/* ---- one chart, start to finish ----------------------------------------- */

/* Everything a run of one chart is told, and everything it reports back. They
 * exist because a SESSION plays more than one chart: main used to be the whole
 * program, and a select screen cannot call a program. */
typedef struct {
    const char *exe, *root, *chart_path, *shot, *player;
    int    auto_play, fast, save, frame_limit;
    double speed;
} PlayOpts;

typedef struct {
    ez2_score    sc;
    ez2_chart_id id;
    long         total_notes;
    int          quit;          /* the window closed or ESC was pressed */
    int          played;        /* the loop ran at all */
    int          place;         /* ranking slot 0..4, or -1 for none */
    ez2_ranking  table;
    int          have_table;
} PlayResult;

/* What the PREVIOUS chart left behind. The note arrays are a fixed-size arena
 * rather than an allocation, so a second chart needs only its counts reset -
 * but the sounds are real handles, and not freeing them is how a session loop
 * ends up playing the last song's keysounds over the next one. */
static void reset_chart_state(void)
{
    int i;

    for (i = 0; i < EZ2_EZI_SLOTS; i++)
        if (g_samples[i]) {
            ezSoundFree(g_samples[i]);
            g_samples[i] = 0;
        }
    g_note_count  = 0;
    g_auto_count  = 0;
    g_tempo_count = 0;
}

/* 0 played it, 1 something was wrong, 77 ctest's skip. The platform and the
 * audio device belong to the CALLER - they outlive any one chart. */
static int play_chart(const PlayOpts *o, PlayResult *res)
{
    const char *exe = o->exe, *root = o->root, *chart_path = o->chart_path;
    const char *shot = o->shot, *player = o->player;
    int auto_play = o->auto_play, fast = o->fast, save = o->save;
    int frame_limit = o->frame_limit;
    double speed = o->speed;
    double vclock = 0.0;
    double miss_window_ms = 0.0;               /* the widest MISS window on the chart */
    char sibling[2048];
    unsigned char *chart_bytes = 0, *ini_text = 0, *ezi_text = 0;
    size_t n = 0;
    ez2_chart chart;
    ez2_song_ini ini;
    ez2_ezi index;
    ez2_chart_id id;
    ez2_gds gds;
    int gds_ok = 0;
    ez2_score sc;
    int lanes[EZ2_MAX_LANES], lane_count = 0, lane_down[EZ2_MAX_LANES];
    long total_notes = 0;
    const char *last_judge = 0;
    double last_judge_at = -1e9;
    int i, t, j, frames = 0, running = 1, use_wall = 0;
    double last_now = 0.0;
    unsigned int start_ms = 0;
    int next_auto = 0;

    memset(res, 0, sizeof *res);
    res->place = -1;

    /* --- chart, rules and lanes --- */
    if (!load_keys(exe))
        return 1;
    chart_bytes = slurp_decrypted(chart_path, exe, EZ2_KEY_EZ, &n);
    if (!chart_bytes || ez2_chart_parse(chart_bytes, n, &chart) != EZ2_CHART_OK) {
        if (getenv("EZ2_SKIP_IF_ABSENT")) {
            fprintf(stdout, "SKIP: cannot read %s\n", chart_path);
            return 77;
        }
        fprintf(stderr, "ez2play: cannot read %s as a chart\n", chart_path);
        return 1;
    }
    ez2_chart_id_parse(chart_path, &id);

    /* THE MODE'S .gds IS THE AUTHORITY ON LANE ORDER, and on which key drives
     * which lane (docs/gds-slots.md). ez2_mode_lanes has the right SET but
     * sorts it ascending, which puts the scratch mid-row. Falling back keeps
     * a rootless run playable. */
    if (root && ez2_gds_load_for_mode(root, id.mode_name, &gds) == EZ2_GDS_OK)
        lane_count = ez2_gds_lanes(&gds, 0, lanes, EZ2_MAX_LANES);
    if (lane_count > 0)
        gds_ok = 1;
    else
        lane_count = ez2_mode_lanes(id.mode, lanes, EZ2_MAX_LANES);
    if (lane_count == 0) {
        fprintf(stderr, "ez2play: no lane set for mode '%s'\n",
                id.mode_name[0] ? id.mode_name : "?");
        return 1;
    }

    /* "....ez" -> "....ini": the extension GROWS by one, so this cannot be a
     * two-character overwrite. Getting that wrong silently opened "....in". */
    snprintf(sibling, sizeof sibling, "%s", chart_path);
    { size_t l = strlen(sibling);
      if (l > 3 && l + 2 < sizeof sibling) strcpy(sibling + l - 2, "ini"); }
    ini_text = slurp_decrypted(sibling, exe, EZ2_KEY_INI, &n);
    if (ini_text) ez2_song_ini_parse((const char *)ini_text, n, &ini);
    else          ez2_song_ini_defaults(&ini);
    /* The game judges with the file's windows PLUS 3 ticks (@0x430793), never
     * with the raw ones. Normal mode, so +3. */
    ez2_song_ini_apply_judge_widening(&ini, 0);

    build_tempo(&chart);
    miss_window_ms = (double)ini.miss_ticks * slowest_tick_ms();

    /* --- split the chart into lanes and backing --- */
    for (t = 0; t < chart.track_count; t++) {
        int lane = -1;
        for (i = 0; i < lane_count; i++)
            if (lanes[i] == t) { lane = i; break; }

        for (j = 0; j < chart.tracks[t].note_count; j++) {
            const ez2_note *e = &chart.tracks[t].notes[j];
            double when;

            if (e->type != EZ2_NOTE_NOTE)
                continue;
            when = tick_ms(e->tick, chart.ticks_per_measure) + LEAD_IN_MS;

            if (lane >= 0 && g_note_count < MAX_NOTES) {
                PlayNote *p = &g_notes[g_note_count++];
                p->time_ms   = when;
                p->lane      = lane;
                p->track     = t;
                p->key_index = e->key_index;
                p->velocity  = e->velocity;
                p->pan       = e->pan;
                p->hold_ticks = ez2_note_hold_ticks(e);
                p->hold_ms   = p->hold_ticks
                             ? tick_ms(e->tick + p->hold_ticks,
                                       chart.ticks_per_measure) + LEAD_IN_MS - when
                             : 0.0;
                p->tick_ms_size = ez2_tick_ms(bpm_at(e->tick));
                p->judged    = 0;
                total_notes++;
            } else if (lane < 0 && g_auto_count < MAX_NOTES) {
                AutoNote *a = &g_auto[g_auto_count++];
                a->time_ms   = when;
                a->key_index = e->key_index;
                a->velocity  = e->velocity;
                a->pan       = e->pan;
                a->fired     = 0;
            }
        }
    }
    qsort(g_notes, (size_t)g_note_count, sizeof g_notes[0], cmp_note);
    qsort(g_auto,  (size_t)g_auto_count,  sizeof g_auto[0],  cmp_auto);

    /* --- samples --- */
    snprintf(sibling, sizeof sibling, "%s", chart_path);
    { size_t l = strlen(sibling);
      if (l > 3 && l + 2 < sizeof sibling) strcpy(sibling + l - 2, "ezi"); }
    ezi_text = slurp_decrypted(sibling, exe, EZ2_KEY_EZI, &n);
    if (ezi_text && ez2_ezi_parse((const char *)ezi_text, n, &index) == EZ2_EZI_OK) {
        char dir[1024], swapped[EZ2_EZI_NAME], full[2048];
        const char *slash = strrchr(chart_path, '/');
        snprintf(dir, sizeof dir, "%.*s",
                 slash ? (int)(slash - chart_path) : 1, slash ? chart_path : ".");
        for (i = 0; i < index.count; i++) {
            const ez2_ezi_entry *e = &index.entries[i];
            if (e->note < 0 || e->note >= EZ2_EZI_SLOTS || g_samples[e->note])
                continue;
            if (!ez2_ezi_resolve(e->name, swapped, sizeof swapped))
                continue;
            /* The .ezi may name another song's folder with a relative path. */
            snprintf(full, sizeof full, "%s/%s", dir, swapped);
            g_samples[e->note] = ezSoundLoad(full);
        }
        ez2_ezi_free(&index);
    }

    ez2_score_init(&sc, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    memset(lane_down, 0, sizeof lane_down);

    printf("%s\n  %s %s, %d lanes, %ld notes, %d backing  (%s)\n", chart_path,
           ez2_mode_name(id.mode), ez2_tier_name(id.tier), lane_count,
           total_notes, g_auto_count,
           gds_ok ? "lane order and key map from the mode's .gds"
                  : "no .gds - lane order is a guess");
    printf("  windows %d/%d/%d/%d ticks (+3 widened) = %.0f/%.0f/%.0f/%.0f ms "
           "at %.1f bpm\n",
           ini.kool_ticks, ini.cool_ticks, ini.good_ticks, ini.miss_ticks,
           ini.kool_ticks * ez2_tick_ms(chart.bpm),
           ini.cool_ticks * ez2_tick_ms(chart.bpm),
           ini.good_ticks * ez2_tick_ms(chart.bpm),
           ini.miss_ticks * ez2_tick_ms(chart.bpm), chart.bpm);
    printf("  keys: S D F J K, A/Q scratch, SPACE pedal\n");
    if (g_note_count)
        printf("  first note at %.1f s, last at %.1f s (%d ms lead-in)\n",
               g_notes[0].time_ms / 1000.0,
               g_notes[g_note_count - 1].time_ms / 1000.0, LEAD_IN_MS);

    /* WHICH CLOCK. The audio device is the right one - a rhythm game's "now"
     * is what the player hears - but it only advances if a device is actually
     * consuming frames. With no audio (a headless run, SDL_AUDIODRIVER=dummy)
     * it sits at zero forever and no note ever arrives, which is exactly how
     * the first headless run scored nothing. So: audio when it is moving,
     * wall clock when it is not, and a virtual clock under --fast so a whole
     * chart can be checked in a second instead of two minutes. */
    start_ms = ezAudioTimeMs();
    {
        unsigned int t0 = ezTimeMs();
        ezSleepMs(30);
        if (ezAudioTimeMs() == start_ms) {
            use_wall = 1;
            start_ms = ezTimeMs();
            printf("  (no audio clock - using the wall clock)\n");
        }
        (void)t0;
    }

    while (running && (frame_limit < 0 || frames < frame_limit)) {
        double now;
        EzInputEvent ev[32];
        int nev;

        ezBeginFrame();
        running = ezPlatformPump();
        if (fast) {
            vclock += 8.0;                       /* 8 ms a frame, virtual */
            now = vclock;
        } else {
            now = (double)((use_wall ? ezTimeMs() : ezAudioTimeMs()) - start_ms);
        }

        /* --- backing audio, fired as its time arrives --- */
        while (next_auto < g_auto_count && g_auto[next_auto].time_ms <= now) {
            AutoNote *a = &g_auto[next_auto++];
            EzSound *s = (a->key_index < EZ2_EZI_SLOTS) ? g_samples[a->key_index] : 0;
            if (s) {
                ezSoundVolume(s, (int)(((double)a->velocity - 127.0) / 127.0 * 5000.0));
                ezSoundPan(s, (int)((double)a->pan * 20000.0 / 127.0) - 10000);
                ezSoundPlay(s, 0);
            }
        }

        /* --- input --- */
        nev = ezInputEvents(ev, 32);
        for (i = 0; i < nev; i++) {
            int lane = -1;

            /* Channel to lane. The scratch is two directions onto one lane;
             * beyond that this is positional and follows mode.c's order,
             * which is the part that is NOT verified - see mode.h. */
            switch (ev[i].channel) {
            case EZ_IN_KEY1: case EZ_IN_KEY2: case EZ_IN_KEY3:
            case EZ_IN_KEY4: case EZ_IN_KEY5:
                lane = ev[i].channel - EZ_IN_KEY1;
                break;
            case EZ_IN_KEY6: lane = 5; break;
            case EZ_IN_KEY7: lane = 6; break;
            case EZ_IN_SCRATCH_UP: case EZ_IN_SCRATCH_DOWN:
                lane = lane_count - 2; break;
            case EZ_IN_PEDAL:
                lane = lane_count - 1; break;
            default: break;
            }
            /* With a descriptor, the map is DATA: translate the seam's channel
             * to the game's own and let the .gds say which lane it drives.
             * Both scratch directions resolve to the one turntable lane
             * because the file gives that entry two keys. */
            if (gds_ok) {
                int gk = gds_key_for_channel(ev[i].channel);
                int gl = (gk >= 0) ? ez2_gds_lane_for_key(&gds, 0, gk) : -1;
                if (gl >= 0)
                    lane = gl;
            }
            if (lane < 0 || lane >= lane_count)
                continue;
            lane_down[lane] = ev[i].down;
            if (!ev[i].down || auto_play)
                continue;

            /* The nearest unjudged note in this lane. */
            {
                double press = now;
                int best = -1;
                double best_dt = 1e9;

                for (j = 0; j < g_note_count; j++) {
                    PlayNote *p = &g_notes[j];
                    double dt, win;
                    if (p->judged || p->lane != lane)
                        continue;
                    dt = press - p->time_ms;
                    /* The early exit uses the chart's widest possible window;
                     * candidacy uses this note's own, because a tick is worth
                     * a different number of milliseconds at every BPM. */
                    if (dt < -miss_window_ms) break;        /* sorted by time */
                    win = (double)ini.miss_ticks * p->tick_ms_size;
                    if (dt > win || dt < -win) continue;
                    if (dt < 0 ? -dt : dt) {
                        double a = dt < 0 ? -dt : dt;
                        if (a < best_dt) { best_dt = a; best = j; }
                    } else { best_dt = 0; best = j; }
                }
                if (best >= 0) {
                    ez2_judgement v = ez2_judge(
                        (press - g_notes[best].time_ms) / g_notes[best].tick_ms_size,
                        &ini);
                    if (v != EZ2_J_NONE) {
                        g_notes[best].judged = 1;
                        ez2_score_apply(&sc, v, &ini);
                        if (v != EZ2_J_MISS && g_notes[best].hold_ticks)
                            ez2_score_add_hold_ticks(&sc,
                                ez2_long_note_ticks(g_notes[best].hold_ticks,
                                                    chart.ticks_per_measure, 0));
                        last_judge = ez2_judgement_name(v);
                        last_judge_at = now;
                    }
                }
            }
        }

        /* --- notes that aged out, and auto-play --- */
        for (j = 0; j < g_note_count; j++) {
            PlayNote *p = &g_notes[j];
            if (p->judged)
                continue;
            if (auto_play) {
                if (now < p->time_ms)
                    break;                       /* sorted */
                p->judged = 1;
                ez2_score_apply(&sc, EZ2_J_KOOL, &ini);
                if (p->hold_ticks)
                    ez2_score_add_hold_ticks(&sc,
                        ez2_long_note_ticks(p->hold_ticks,
                                            chart.ticks_per_measure, 0));
                last_judge = "KOOL";
                last_judge_at = now;
            } else if (now - p->time_ms > (double)ini.miss_ticks * p->tick_ms_size) {
                p->judged = 1;
                ez2_score_apply(&sc, EZ2_JUDGE_UNHIT, &ini);
                last_judge = "MISS";
                last_judge_at = now;
            } else {
                break;                           /* sorted */
            }
            /* A judged note still plays its keysound - the notes ARE the
             * music, so a missed note must not silence the song. */
            {
                EzSound *s = (p->key_index < EZ2_EZI_SLOTS)
                           ? g_samples[p->key_index] : 0;
                if (s) {
                    /* The matched setters' arithmetic, not a float paraphrase
                     * of it - two truncating integer divisions in order. The
                     * paraphrase was one lsb low across most of the range;
                     * port/oracle checks this against @0x40f4a0 / @0x40f550
                     * themselves. Unity mix: the port has no per-lane mixer. */
                    ezSoundVolume(s, ez2_ds_level(EZ2_MIX_UNITY, EZ2_MIX_UNITY,
                                                  EZ2_MIX_UNITY, p->velocity));
                    ezSoundPan(s, ez2_ds_pan(EZ2_PAN_CENTRE, p->pan));
                    ezSoundPlay(s, 0);
                }
            }
        }

        last_now = now;
        draw_playfield(lane_count, now, speed, lane_down, &sc, &ini,
                       total_notes, last_judge, last_judge_at);

        ezEndFrame();
        /* Capture the LAST frame, not the first: at frame 1 the lead-in has
         * not elapsed and the field is empty, which looks like a broken
         * renderer rather than a working one. */
        if (shot && frame_limit > 0 && frames == frame_limit - 1)
            printf("screenshot: %s\n", ezScreenShot(shot) ? "written" : "FAILED");
        ezPresent();
        frames++;
        if (frame_limit < 0)
            ezSleepMs(1);
    }

    printf("  ---\n");
    printf("  %d frames, %.1f s of chart on the %s clock\n",
           frames, last_now / 1000.0,
           fast ? "virtual" : (use_wall ? "wall" : "audio"));
    printf("  KOOL %ld  COOL %ld  GOOD %ld  MISS %ld\n",
           sc.counts[EZ2_J_KOOL], sc.counts[EZ2_J_COOL],
           sc.counts[EZ2_J_GOOD], sc.counts[EZ2_J_MISS]);
    printf("  max combo %ld, score %ld, rate %.2f%%, rank %s, gauge %.1f\n",
           sc.max_combo, sc.score, ez2_score_rate(&sc, total_notes),
           ez2_rank_name(ez2_score_rank(ez2_score_rate(&sc, total_notes))),
           sc.gauge);

    /* A machine-checkable verdict. An --auto run that reached the end of the
     * chart must have judged every note KOOL and scored exactly the maximum -
     * the same invariant test_score asserts, but through the whole loop. */
    if (auto_play && sc.counts[EZ2_J_KOOL] == total_notes && total_notes > 0 &&
        sc.score == ez2_score_max(total_notes))
        printf("AUTOPLAY PERFECT\n");

    /* RESULT -> SAVE. The last step of a session, and the first one the port
     * can take without a result screen: the chart's own top five is a
     * sixty-byte file beside the sounds, and finishing a chart is what writes
     * it. See ez2/ranking.h for the four functions that read the writer's
     * rules off the original.
     *
     * The mode name goes in as ez2_mode_name spells it (`5KeyMix`), which is
     * how BOTH of the binary's own tables spell it - the shipped files say
     * `5keyMix`, so some earlier build did not. Only a chart that has never
     * been finished can notice: ez2_ranking_path resolves an existing file
     * case-insensitively and writes back to whatever spelling it found. */
    if (save && root && id.mode != EZ2_MODE_UNKNOWN && id.song[0]) {
        ez2_ranking table;
        int place = ez2_ranking_submit(root, ez2_mode_name(id.mode), id.song,
                                       (int)id.tier, player, (int)sc.score,
                                       &table);
        int k;

        res->place = place;
        res->table = table;
        res->have_table = 1;

        printf("  ---\n");
        if (place < 0)
            printf("  %ld does not make this chart's top five\n", sc.score);
        else
            printf("  placed %d of 5 as %s\n", place + 1, player);
        for (k = 0; k < EZ2_RANK_SLOTS; k++)
            printf("   %d %-8s %8d%s\n", k + 1, table.slots[k].name,
                   table.slots[k].score, k == place ? "  <-" : "");
    } else if (save) {
        fprintf(stderr, "ez2play: --save needs --root and a chart whose name "
                        "gives a mode and a song\n");
    }

    ez2_chart_free(&chart);
    free(chart_bytes);
    free(ini_text);
    free(ezi_text);

    res->sc          = sc;
    res->id          = id;
    res->total_notes = total_notes;
    res->quit        = !running;
    res->played      = 1;
    return 0;
}


int main(int argc, char **argv)
{
    const char *exe = 0, *chart_path = 0, *root = 0, *shot = 0;
    int auto_play = 0, frame_limit = -1, fast = 0, save = 0;
    const char *player = "EZ2AC_FN";
    double speed = 0.5;                        /* pixels per millisecond */
    const char *song_arg = 0, *mode_arg = 0, *tier_arg = 0;
    char picked[1024];
    int i, rc;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--exe") == 0 && i + 1 < argc)        exe = argv[++i];
        else if (strcmp(argv[i], "--song") == 0 && i + 1 < argc) song_arg = argv[++i];
        else if (strcmp(argv[i], "--mode") == 0 && i + 1 < argc) mode_arg = argv[++i];
        else if (strcmp(argv[i], "--tier") == 0 && i + 1 < argc) tier_arg = argv[++i];
        else if (strcmp(argv[i], "--root") == 0 && i + 1 < argc)  root = argv[++i];
        else if (strcmp(argv[i], "--speed") == 0 && i + 1 < argc) speed = atof(argv[++i]);
        else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) frame_limit = atoi(argv[++i]);
        else if (strcmp(argv[i], "--shot") == 0 && i + 1 < argc)  shot = argv[++i];
        else if (strcmp(argv[i], "--auto") == 0)                  auto_play = 1;
        else if (strcmp(argv[i], "--fast") == 0)                  fast = 1;
        else if (strcmp(argv[i], "--save") == 0)                  save = 1;
        else if (strcmp(argv[i], "--name") == 0 && i + 1 < argc) { player = argv[++i]; save = 1; }
        else if (!chart_path)                                     chart_path = argv[i];
    }
    if (!exe)        exe        = getenv("EZ2_EXE");
    if (!chart_path) chart_path = getenv("EZ2_CHART");
    if (!root)       root       = getenv("EZ2_ROOT");

    /* NAME A SONG INSTEAD OF A PATH, which is what select does. The table
     * gives the chart folder and the tiers the mode offers; see
     * ez2/songdb.h. A chart path still works and still wins. */
    if (!chart_path && song_arg && root && mode_arg) {
        ez2_songdb db;

        if (ez2_songdb_open_for_mode(root, mode_arg, exe, &db) == EZ2_SONGDB_OK) {
            const ez2_song_entry *e = ez2_songdb_find(&db, song_arg);
            ez2_song_chart ch[EZ2_SONGDB_STEPS];
            int k, want = ez2_songdb_tier_from_name(tier_arg), m;

            if (e && (k = ez2_songdb_charts(root, e, mode_arg, 1, ch,
                                            EZ2_SONGDB_STEPS)) > 0) {
                for (m = 0; m < k; m++)
                    if (want < 0 || ch[m].tier == want) {
                        snprintf(picked, sizeof picked, "%s", ch[m].path);
                        chart_path = picked;
                        break;
                    }
            }
            if (!chart_path)
                fprintf(stderr, "ez2play: no %s chart for '%s'%s%s\n", mode_arg,
                        song_arg, tier_arg ? " at tier " : "",
                        tier_arg ? tier_arg : "");
            ez2_songdb_free(&db);
        } else {
            fprintf(stderr, "ez2play: no song table for mode '%s' under %s\n",
                    mode_arg, root);
        }
    }

    if (!exe || !chart_path) {
        /* Exit 77 is ctest's skip code: the game is not in this repository, so
         * a machine without it must not fail the suite. */
        if (getenv("EZ2_SKIP_IF_ABSENT")) {
            fputs("SKIP: EZ2_EXE / EZ2_CHART are not set\n", stdout);
            return 77;
        }
        fputs("usage: ez2play --exe UNPACKED.exe CHART.ez [--root ASSETS] "
              "[--auto] [--fast] [--speed N] [--frames N] [--shot PATH]\n"
              "       ez2play --exe UNPACKED.exe --root ASSETS --mode MODE "
              "--song KEY [--tier nm|hd|shd|ex]\n"
              "  --save / --name NNNNNNNN writes the result into the chart's "
              "top five\n"
              "  (ez2judge --list prints a mode's songs)\n",
              stderr);
        return 2;
    }

    /* --- the platform outlives the chart ---------------------------------
     *
     * It used to be opened AFTER the chart parsed, which read better for a
     * one-shot tool and is wrong for a session: the select screen has to be
     * drawn before there is a chart to open at all. */
    if (!load_keys(exe))
        return 1;
    if (!ezPlatformInit(SCREEN_W, SCREEN_H, 0)) {
        if (getenv("EZ2_SKIP_IF_ABSENT")) {
            fputs("SKIP: no platform (no display?)\n", stdout);
            return 77;
        }
        fprintf(stderr, "ez2play: platform init failed\n");
        return 1;
    }
    if (root)
        ezSetAssetRoot(root);
    ezAudioInit();

    {
        PlayOpts o;
        PlayResult res;

        o.exe = exe; o.root = root; o.chart_path = chart_path;
        o.shot = shot; o.player = player;
        o.auto_play = auto_play; o.fast = fast; o.save = save;
        o.frame_limit = frame_limit; o.speed = speed;

        reset_chart_state();
        rc = play_chart(&o, &res);
    }

    reset_chart_state();
    ezAudioShutdown();
    ezPlatformShutdown();
    return rc;
}
