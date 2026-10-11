/* ez2play/bench.c - the test menu's BENCHMARK & TROUBLESHOOT tools.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * BENCHMARK-ROADMAP.md is the plan. The tools are opened from PORT SETTINGS
 * -> BENCHMARK & TROUBLESHOOT (portmenu.c) and each runs full screen in the
 * loop below - the HARNESS - which owns what every tool shares:
 *
 *   - the cabinet's buttons only: TEST leaves, every other button is the
 *     tool's, and the footer says which does what (no keyboard on the
 *     machine);
 *   - what a tool toggles for an A/B is put back when it is left (the
 *     owner's Q1: temporary, a SAVE THESE row writes them) - the tool's own
 *     `close`;
 *   - its findings go into the report as its own section when it is left,
 *     replacing what it recorded last time; SAVE REPORT writes every
 *     section to <config>/benchmark-YYYYMMDD-HHMMSS.txt;
 *   - `--frames`/`--shot` capture it like any screen, and
 *     EZ2_TEST_PAGE=bench.<tool> opens one directly.
 *
 * The figures come from the platform's histories (platform.h:
 * ezFrameHistory, ezClockHistory, ezAudioStats) through ez2/framestats.h -
 * never worked out here - so the page and the report cannot disagree.
 */
#include "ez2play.h"

#include "../../ez2/benchreport.h"
#include "../../ez2/framestats.h"
#include "../../ez2/util.h"

#include <stdarg.h>
#include <time.h>

/* ---- the report ----------------------------------------------------------- */

static ez2_report g_report;
static int        g_report_ready;
static char       g_report_saved[1100];

static ez2_report *report(void)
{
    if (!g_report_ready) {
        ez2_report_init(&g_report);
        g_report_ready = 1;
    }
    return &g_report;
}

/* ---- drawing -------------------------------------------------------------- */

#define COL_TEXT   0xffffffffu
#define COL_DIM    0xff909090u
#define COL_KEY    0xff80c0ffu
#define COL_GOOD   0xff40ff80u
#define COL_WARN   0xffffd040u
#define COL_BAD    0xffff5050u
#define LINE_H     18
#define VALUE_X    170
#define VALUE_CHARS 56

/* THE TEXT IS CACHED AS TEXTURES. ezDrawText draws a quad per lit pixel -
 * a couple of thousand a line - and these pages redraw every frame: on the
 * cabinet the FRAME PACING page spent ~11 ms a frame on its own words and
 * measured that instead of the machine (2026-10-09). A string is drawn once
 * into a texture (ezTextTexture) and shown as one tinted quad; one not shown
 * for two seconds is let go, and the harness empties the cache on leaving. */
#define TEXT_CACHE 160

static struct {
    char       s[160];
    unsigned   col;
    EzTexture *t;
    int        w, h;
    unsigned   used;
} g_tc[TEXT_CACHE];
static unsigned g_tc_frame;

static void text_cache_clear(void)
{
    int i;

    for (i = 0; i < TEXT_CACHE; i++) {
        if (g_tc[i].t)
            ezTextureFree(g_tc[i].t);
        memset(&g_tc[i], 0, sizeof g_tc[i]);
    }
}

/* Once a frame: let go of what has not been shown for two seconds. */
static void text_cache_tick(void)
{
    int i;

    g_tc_frame++;
    for (i = 0; i < TEXT_CACHE; i++)
        if (g_tc[i].t && g_tc_frame - g_tc[i].used > 120) {
            ezTextureFree(g_tc[i].t);
            memset(&g_tc[i], 0, sizeof g_tc[i]);
        }
}

static void text_draw(int x, int y, unsigned col, const char *line)
{
    int i, free_at = -1, old = 0;

    if (!line[0])
        return;
    for (i = 0; i < TEXT_CACHE; i++) {
        if (g_tc[i].t && g_tc[i].col == col && strcmp(g_tc[i].s, line) == 0)
            break;
        if (!g_tc[i].t && free_at < 0)
            free_at = i;
        if (g_tc[i].t && g_tc[i].used < g_tc[old].used)
            old = i;
    }
    if (i == TEXT_CACHE) {
        i = free_at >= 0 ? free_at : old;
        if (g_tc[i].t)
            ezTextureFree(g_tc[i].t);
        memset(&g_tc[i], 0, sizeof g_tc[i]);
        g_tc[i].t = ezTextTexture(line, &g_tc[i].w, &g_tc[i].h);
        if (!g_tc[i].t)
            return;
        snprintf(g_tc[i].s, sizeof g_tc[i].s, "%s", line);
        g_tc[i].col = col;
    }
    g_tc[i].used = g_tc_frame;
    ezSetBlend(5, 6);
    draw_texture(g_tc[i].t, (float)x, (float)y, (float)g_tc[i].w,
                 (float)g_tc[i].h, col);
    ezSetBlend(2, 1);
}

static void text(int x, int y, unsigned col, const char *fmt, ...)
    EZ_PRINTFLIKE(4, 5);

static void text(int x, int y, unsigned col, const char *fmt, ...)
{
    char line[256];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    text_draw(x, y, col, line);
}

/* ---- SYSTEM INFO ---------------------------------------------------------- */

/* One line of the info: a key and its value, to the screen's list and to the
 * report alike, so the two say the same thing. */
typedef struct info_sink {
    ez2_report *r;                      /* or 0 */
    char  key[40][24];
    char  val[40][96];
    int   n;
    int   columns;                      /* the first `columns` entries are
                                           short: two to a line on screen */
} info_sink;

static void info(info_sink *s, const char *key, const char *fmt, ...)
    EZ_PRINTFLIKE(3, 4);

static void info(info_sink *s, const char *key, const char *fmt, ...)
{
    char v[256];
    const char *home = getenv("HOME");
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(v, sizeof v, fmt, ap);
    va_end(ap);
    /* the home folder as ~, as the settings footer shows it */
    if (home && home[0] && strncmp(v, home, strlen(home)) == 0) {
        char t[256];

        snprintf(t, sizeof t, "~%s", v + strlen(home));
        snprintf(v, sizeof v, "%s", t);
    }
    if (s->r)
        ez2_report_kv(s->r, key, "%s", v);
    if (s->n < 40) {
        snprintf(s->key[s->n], sizeof s->key[s->n], "%s", key);
        snprintf(s->val[s->n], sizeof s->val[s->n], "%s", v);
        s->n++;
    }
}

static const char *backend_name(int b)
{
    return b == EZ_AUDIO_ASIO ? "ASIO" : b == EZ_AUDIO_EXCLUSIVE ? "EXCLUSIVE"
                                                                 : "SHARED";
}

/* The machine and what it is doing. */
static void info_machine(info_sink *s)
{
    EzSystemInfo si;
    EzAudioStats as;
    EzPadDevice pads[8];
    static double iv[EZ_FRAME_HISTORY], sw[EZ_FRAME_HISTORY], wk[EZ_FRAME_HISTORY];
    ez2_frame_summary fs;
    int n, q;

    ezSystemInfo(&si);
    info(s, "build", "ez2play build %d %s%s", EZ2PORT_BUILD, EZ2PORT_GIT,
         EZ2PORT_DIRTY);
    info(s, "system", "%s, %d cores, %d MB RAM", si.os, si.cpu_cores, si.ram_mb);
    info(s, "gpu", "%s / %s", si.gpu_vendor, si.gpu_renderer);
    info(s, "gl", "%s", si.gl_version);
    info(s, "display", "%s  %dx%d @ %.2f Hz (reported)", si.display, si.mode_w,
         si.mode_h, si.mode_hz);

    n = ezFrameHistory(iv, sw, wk, EZ_FRAME_HISTORY);
    ez2_frame_summarize(iv, sw, wk, n, 0.0, &fs);
    if (!ezVsyncActive())
        info(s, "measured", "vsync off - the screen is not measured");
    else if (fs.measured_hz > 0.0)
        info(s, "measured", "%.2f Hz - %.0f%% of swaps wait for the screen",
             fs.measured_hz, fs.blocking * 100.0);
    else
        info(s, "measured", "none - %.0f%% of swaps wait for the screen",
             fs.blocking * 100.0);
    info(s, "window", "%dx%d, %s", si.window_w, si.window_h,
         si.fullscreen == 2 ? "fullscreen, its own display mode"
         : si.fullscreen == 1 ? "fullscreen on the desktop" : "a window");
    info(s, "sync", "vsync %s, hard sync %s", ezVsyncActive() ? "on" : "off",
         g_cfg.hard_sync ? "on" : "off");
    if (fs.n > 0)
        info(s, "frames", "%.1f fps, p99 %.1f ms, worst %.1f ms, %d hitches "
             "in the last %d presents", fs.fps, fs.p99_ms, fs.worst_ms, fs.late,
             fs.n);
    else
        info(s, "frames", "no presents yet");

    ezAudioStats(&as);
    info(s, "audio", "%s%s (asked: %s), device %s",
         backend_name(as.backend), as.exclusive ? " - the device taken" : "",
         backend_name(g_cfg.audio),
         g_cfg.audio_device[0] ? g_cfg.audio_device : "auto");
    if (as.period_frames > 0)
        info(s, "audio period", "%d frames, %.1f ms at %d Hz; calls every %.2f ms "
             "(spread %.2f), %d late", as.period_frames, as.period_ms, as.rate,
             as.call_mean_ms, as.call_spread_ms, as.late_calls);
    else
        info(s, "audio period", "the mixer has not been called yet");
    if (as.window_s >= 5.0)
        info(s, "audio drift", "%+.0f ppm against the wall clock over %.0f s",
             as.drift_ppm, as.window_s);

    n = ezPadDevices(pads, 8);
    if (n == 0)
        info(s, "input", "no pads - keyboard only");
    for (q = 0; q < n; q++)
        info(s, q ? "" : "input", "%s  %s (%d buttons, %d axes)", pads[q].key,
             pads[q].name, pads[q].buttons, pads[q].axes);
    info(s, "turntables", "1P %s, 2P %s",
         ezAnalogVirtual(EZ_TT_P1) ? "virtual (the scratch keys)" : "analog",
         ezAnalogVirtual(EZ_TT_P2) ? "virtual (the scratch keys)" : "analog");
}

/* The settings in force - settings.ini's own lines, as the writer writes
 * them, a `*` on any a launch flag overrode for this run - and the content. */
static void info_settings(info_sink *s)
{
    char tmp[1200], line[256], saved[64][128];
    int nsaved = 0, pass;
    FILE *f;

    if (!ez2_cfgdir())
        return;
    snprintf(tmp, sizeof tmp, "%s/.bench-settings.tmp", ez2_cfgdir());
    /* pass 0: what the file holds; pass 1: what is in force, compared */
    for (pass = 0; pass < 2; pass++) {
        if (!ez2_portcfg_save(tmp, pass ? &g_cfg : &g_cfg_saved))
            return;
        if (!(f = fopen(tmp, "rb")))
            return;
        while (fgets(line, sizeof line, f)) {
            char *eq, *k, *v;
            int q, differs = 1;

            line[strcspn(line, "\r\n")] = 0;
            if (line[0] == ';' || line[0] == '[' || !(eq = strchr(line, '=')))
                continue;
            if (pass == 0) {
                if (nsaved < 64)
                    snprintf(saved[nsaved++], sizeof saved[0], "%s", line);
                continue;
            }
            for (q = 0; q < nsaved; q++)
                if (strcmp(saved[q], line) == 0)
                    differs = 0;
            *eq = 0;
            k = ez2_trim(line);
            v = ez2_trim(eq + 1);
            info(s, k, "%s%s", v[0] ? v : "(empty)", differs ? "  * this run" : "");
        }
        fclose(f);
    }
    remove(tmp);
    s->columns = s->n;
    {
        const char *root = ez2_usersongs_root();
        char lpath[1100];
        int count = 0;

        if (root && root[0]) {
            snprintf(lpath, sizeof lpath, "%s/loudness.ini", root);
            count = ez2_loud_lib_sync(lpath);
        }
        info(s, "songs root", "%s", root && root[0] ? root : "(none)");
        info(s, "loudness.ini", "%d charts and previews measured", count);
        info(s, "settings file", "%s", g_cfg_path[0] ? g_cfg_path : "(none)");
    }
}

static int g_info_page;

static void info_open(void)
{
    g_info_page = 0;
}

static void info_button(int ch)
{
    if (ch == EZ_IN_EFFECT1 || ch == EZ_IN_SERVICE || ch == EZ_IN_P2_START ||
        ch == EZ_IN_START)
        g_info_page ^= 1;
}

static void info_draw(int frames)
{
    static info_sink s;
    int i, y = 56;

    /* built again twice a second: the frame and audio figures move */
    if (frames % 30 == 0 || s.n == 0) {
        memset(&s, 0, sizeof s);
        if (g_info_page == 0)
            info_machine(&s);
        else
            info_settings(&s);
    }
    /* the settings, two to a line: key and value fit in half the width */
    for (i = 0; i < s.columns; i++) {
        int x = (i % 2) ? 330 : 24;

        text(x, y, COL_KEY, "%s", s.key[i]);
        /* a launch flag's override, in another colour */
        text(x + 150, y, strstr(s.val[i], "* this run") ? COL_WARN : COL_TEXT,
             "%.18s", s.val[i]);
        if (i % 2)
            y += LINE_H;
    }
    if (s.columns % 2)
        y += LINE_H;
    if (s.columns)
        y += LINE_H / 2;
    for (; i < s.n && y < 428; i++, y += LINE_H) {
        const char *v = s.val[i];

        text(24, y, COL_KEY, "%s", s.key[i]);
        /* a long value goes on under itself, broken at a space */
        while ((int)strlen(v) > VALUE_CHARS && y < 410) {
            int cut = VALUE_CHARS;

            while (cut > 20 && v[cut] != ' ')
                cut--;
            if (v[cut] != ' ')
                cut = VALUE_CHARS;          /* a path: no space to break at */
            text(VALUE_X, y, COL_TEXT, "%.*s", cut, v);
            v += cut + (v[cut] == ' ');
            y += LINE_H;
        }
        text(VALUE_X, y, COL_TEXT, "%.*s", VALUE_CHARS, v);
    }
    text(500, 22, COL_DIM, "page %d/2", g_info_page + 1);
}

static void info_record(ez2_report *r)
{
    info_sink s;

    memset(&s, 0, sizeof s);
    s.r = r;
    info_machine(&s);
    ez2_report_line(r, "%s", "");
    info_settings(&s);
}

/* ---- the sync switches, shared by the timing tools ------------------------ */

/* VSYNC, HARD SYNC AND THE LOOP, on FX2 / FX3 / FX4 in every tool that
 * times frames. TEMPORARY (the owner's Q1): what was in force on entry is
 * put back on leaving, unless SERVICE saved the new state to settings.ini -
 * the saved state is then the one to put back. */
static struct {
    int vsync0, hard0;             /* in force on entry, or last saved */
    int vsync, hard, play;
    int saved;                     /* SERVICE wrote them */
    double window_at;              /* the measuring window's start */
    int settle;                    /* frames until the window starts again */
} S;

/* THE DRIVER TAKES A FEW FRAMES TO CHANGE MODE after a switch, and the
 * frames in between are its, not the setting's: the cabinet's first window
 * after turning vsync on showed one 33 ms frame at its very start
 * (2026-10-09). So a window starts at once, and again ten frames later. */
#define SETTLE_FRAMES 10

static void sync_window(void)
{
    ezFrameHistoryReset();
    S.window_at = ezTimeMsF();
    S.settle = SETTLE_FRAMES;
}

/* Once a frame, from a timing tool's draw. */
static void sync_tick(void)
{
    if (S.settle > 0 && --S.settle == 0) {
        ezFrameHistoryReset();
        S.window_at = ezTimeMsF();
    }
}

static void sync_apply(void)
{
    ezSetVsync(S.vsync);
    ezSetHardSync(S.hard);
    /* the play loop's late present: gates only under vsync (ezlate.h) */
    ezSetLatePresent(S.play);
    sync_window();
}

static void sync_open(int play)
{
    S.vsync0 = S.vsync = ezVsyncActive();
    S.hard0 = S.hard = g_cfg.hard_sync;
    S.play = play;
    S.saved = 0;
    sync_apply();
}

static void sync_close(void)
{
    ezSetVsync(S.vsync0);
    ezSetHardSync(S.hard0);
    ezSetLatePresent(0);
    ezFrameHistoryReset();
}

static int sync_play(void)
{
    return S.play;
}

/* 1 when the button was one of the switches (or SERVICE's save). */
static int sync_button(int ch)
{
    switch (ch) {
    case EZ_IN_EFFECT2: S.vsync ^= 1; sync_apply(); return 1;
    case EZ_IN_EFFECT3: S.hard ^= 1;  sync_apply(); return 1;
    case EZ_IN_EFFECT4: S.play ^= 1;  sync_apply(); return 1;
    case EZ_IN_SERVICE:
        g_cfg.vsync = g_cfg_saved.vsync = S.vsync;
        g_cfg.hard_sync = g_cfg_saved.hard_sync = S.hard;
        if (g_cfg_path[0]) {
            ez2_vfs_makedirs(g_cfg_path);
            S.saved = ez2_portcfg_save(g_cfg_path, &g_cfg_saved);
        }
        if (S.saved) {
            S.vsync0 = S.vsync;
            S.hard0 = S.hard;
        }
        return 1;
    default:
        return 0;
    }
}

static void sync_label(char *out, size_t n)
{
    snprintf(out, n, "%s loop, vsync %s, hard sync %s", S.play ? "play" : "menu",
             S.vsync ? "on" : "off", S.hard ? "on" : "off");
}

/* ---- FRAME PACING --------------------------------------------------------- */

/* Is it smooth, and if not, where does the time go - live, with the sync
 * switches on the buttons for an A/B, and a 20 s recording into the report
 * for each state tried. Toggles are TEMPORARY (Q1): put back on leaving
 * unless SERVICE saved them. */

#define PACE_GRAPH_N   300           /* bars: 2 px each across 600 */
#define PACE_REC_MS    20000.0
#define PACE_REC_MAX   8192          /* 20 s at up to ~400 fps */
#define PACE_RUNS      8

typedef struct pace_run {
    char label[96];
    int  vsync;                      /* whether a wait was the screen's */
    ez2_frame_summary s;
    int  hist[25];                   /* 2 ms buckets, 0..50 ms */
} pace_run;

static struct {
    int load;                        /* extra full-screen layers */
    /* the recording */
    int recording;
    double rec_at;
    unsigned long long rec_seq;
    double *rec_iv, *rec_sw, *rec_wk;
    int rec_n;
    pace_run runs[PACE_RUNS];
    int nruns;
} P;

static void pace_open(void)
{
    memset(&P.runs, 0, sizeof P.runs);
    P.load = 0;
    P.recording = 0;
    P.nruns = 0;
    if (!P.rec_iv) {
        P.rec_iv = (double *)malloc(PACE_REC_MAX * sizeof *P.rec_iv);
        P.rec_sw = (double *)malloc(PACE_REC_MAX * sizeof *P.rec_sw);
        P.rec_wk = (double *)malloc(PACE_REC_MAX * sizeof *P.rec_wk);
    }
    sync_open(0);
}

static void pace_close(void)
{
    sync_close();
}

static void pace_label(char *out, size_t n)
{
    char sync[80];

    sync_label(sync, sizeof sync);
    snprintf(out, n, "%s, load %d", sync, P.load);
}

static void pace_button(int ch)
{
    if (sync_button(ch)) {
        P.recording = 0;                    /* a switch ends a recording */
        return;
    }
    switch (ch) {
    case EZ_IN_EFFECT1:                     /* record 20 s */
        if (!P.recording && P.rec_iv && P.rec_sw && P.rec_wk) {
            P.recording = 1;
            P.rec_at = ezTimeMsF();
            P.rec_seq = ezFrameHistorySeq();
            P.rec_n = 0;
        }
        break;
    case EZ_IN_START:
        if (P.load < 64) { P.load += 8; P.recording = 0; sync_window(); }
        break;
    case EZ_IN_P2_START:
        if (P.load > 0)  { P.load -= 8; P.recording = 0; sync_window(); }
        break;
    default:
        break;
    }
}

/* The recording's new presents since its last look. */
static void pace_collect(void)
{
    static double iv[EZ_FRAME_HISTORY], sw[EZ_FRAME_HISTORY], wk[EZ_FRAME_HISTORY];
    unsigned long long seq = ezFrameHistorySeq();
    int fresh, have, k;

    if (seq < P.rec_seq)                    /* the window started again */
        P.rec_seq = 0;
    fresh = (int)(seq - P.rec_seq);

    if (fresh <= 0)
        return;
    if (fresh > EZ_FRAME_HISTORY)
        fresh = EZ_FRAME_HISTORY;
    have = ezFrameHistory(iv, sw, wk, fresh);
    for (k = 0; k < have && P.rec_n < PACE_REC_MAX; k++, P.rec_n++) {
        P.rec_iv[P.rec_n] = iv[k];
        P.rec_sw[P.rec_n] = sw[k];
        P.rec_wk[P.rec_n] = wk[k];
    }
    P.rec_seq = seq;
}

static void pace_finish(void)
{
    pace_run *r;

    if (P.nruns == PACE_RUNS) {             /* the oldest gives way */
        memmove(&P.runs[0], &P.runs[1], sizeof P.runs[0] * (PACE_RUNS - 1));
        P.nruns--;
    }
    r = &P.runs[P.nruns++];
    pace_label(r->label, sizeof r->label);
    r->vsync = S.vsync;
    ez2_frame_summarize(P.rec_iv, P.rec_sw, P.rec_wk, P.rec_n, 0.0, &r->s);
    ez2_histogram(P.rec_iv, P.rec_n, 0.0, 2.0, r->hist, 25);
    P.recording = 0;
}

static void pace_draw(int frames)
{
    static double iv[EZ_FRAME_HISTORY], sw[EZ_FRAME_HISTORY], wk[EZ_FRAME_HISTORY];
    ez2_frame_summary s;
    int n, i, y;
    double hz = ezDisplayRefreshHz(), scale_ms;
    const float gx = 20.0f, gy = 62.0f, gh = 140.0f;
    char label[96];

    (void)frames;
    sync_tick();
    /* THE LOAD: full-screen blended layers, real fill-rate on the GPU, to
     * find the headroom - where `hitches` starts to climb */
    if (P.load > 0) {
        ezSetBlend(5, 6);
        for (i = 0; i < P.load; i++)
            ezDrawRect(0.0f, 0.0f, 640.0f, 480.0f, 0x03203040);
        ezSetBlend(2, 1);
    }
    if (P.recording) {
        pace_collect();
        if (ezTimeMsF() - P.rec_at >= PACE_REC_MS || P.rec_n >= PACE_REC_MAX)
            pace_finish();
    }

    n = ezFrameHistory(iv, sw, wk, EZ_FRAME_HISTORY);
    /* the figures four times a second: steady enough to read, and the
     * words stay the same between (the text cache) */
    {
        static ez2_frame_summary held;
        static double held_at = -1e9;

        if (ezTimeMsF() - held_at >= 250.0) {
            ez2_frame_summarize(iv, sw, wk, n, 0.0, &held);
            held_at = ezTimeMsF();
        }
        s = held;
    }

    /* THE GRAPH: the last presents, one 2 px bar each, newest on the
     * right; a line at one refresh and at two */
    scale_ms = (s.worst_ms > 48.0) ? 100.0 : 50.0;
    ezDrawRect(gx, gy, gx + 600.0f, gy + gh, 0xff101820);
    {
        int from = n > PACE_GRAPH_N ? n - PACE_GRAPH_N : 0;

        for (i = from; i < n; i++) {
            double v = iv[i] > scale_ms ? scale_ms : iv[i];
            float h = (float)(v / scale_ms * gh), x = gx + (float)(i - from) * 2.0f;
            unsigned col = (s.p50_ms > 0.0 && iv[i] > s.p50_ms * 2.5) ? COL_BAD
                         : (s.p50_ms > 0.0 && iv[i] > s.p50_ms * 1.5) ? COL_WARN
                                                                       : COL_GOOD;

            ezDrawRect(x, gy + gh - h, x + 2.0f, gy + gh, col);
        }
    }
    if (hz > 1.0) {
        int k;

        for (k = 1; k <= 2; k++) {
            float ly = gy + gh - (float)(1000.0 / hz * k / scale_ms * gh);

            if (ly > gy)
                ezDrawLine(gx, ly, gx + 600.0f, ly, 0x80ffffff, 0x80ffffff);
        }
    }
    text(560, (int)gy + 2, COL_DIM, "%.0f ms", scale_ms);
    text(380, 42, COL_DIM, "lines: 1 and 2 refreshes");

    y = (int)(gy + gh) + 8;
    pace_label(label, sizeof label);
    text(24, y, COL_KEY, "%s", label);
    y += LINE_H;
    text(24, y, COL_TEXT, "%.1f fps   p50 %.2f   p99 %.2f   worst %.2f ms",
         s.fps, s.p50_ms, s.p99_ms, s.worst_ms);
    y += LINE_H;
    text(24, y, s.late ? COL_WARN : COL_TEXT,
         "spread %.2f ms   %d hitches in %d presents", s.spread_ms,
         s.late, s.n);
    y += LINE_H;
    /* "before the swap" holds more than the game's work: the menu loop's
     * 60 fps sleep, or the play loop's passes between frames */
    text(24, y, COL_TEXT, "swap %.2f ms, before it %.2f ms (%s)", s.swap_ms,
         s.work_ms, S.play ? "game + passes between frames" : "game + the 60 fps sleep");
    y += LINE_H;
    /* ONLY UNDER VSYNC is a swap that waited a wait for the screen: with
     * vsync off and hard sync on it waits for the GPU (glFinish), and the
     * cabinet read "211.50 Hz measured" that way (2026-10-09) */
    if (!S.vsync)
        text(24, y, COL_TEXT, "refresh %.2f Hz reported; vsync off - the "
             "screen is not measured", hz);
    else if (s.measured_hz > 0.0)
        text(24, y, COL_TEXT, "refresh %.2f Hz reported, %.2f Hz measured "
             "(%.0f%% of swaps wait)", hz, s.measured_hz, s.blocking * 100.0);
    else
        text(24, y, COL_TEXT, "refresh %.2f Hz reported; not measurable - "
             "%.0f%% of swaps wait", hz, s.blocking * 100.0);
    y += LINE_H;
    if (P.recording)
        text(24, y, COL_WARN, "RECORDING  %d / %.0f s",
             (int)((ezTimeMsF() - P.rec_at) / 1000.0), PACE_REC_MS / 1000.0);
    else if (S.saved)
        text(24, y, COL_GOOD, "vsync %s and hard sync %s saved to settings.ini",
             S.vsync ? "on" : "off", S.hard ? "on" : "off");
    y += LINE_H + 4;
    for (i = P.nruns > 4 ? P.nruns - 4 : 0; i < P.nruns; i++, y += LINE_H)
        text(24, y, COL_DIM, "#%d %.36s: %.1f fps, p99 %.1f, %d hitches",
             i + 1, P.runs[i].label, P.runs[i].s.fps, P.runs[i].s.p99_ms,
             P.runs[i].s.late);
}

static void pace_record(ez2_report *r)
{
    int i, b;

    if (P.nruns == 0) {
        ez2_report_line(r, "no recording made (FX1 records 20 s)");
        return;
    }
    for (i = 0; i < P.nruns; i++) {
        const pace_run *p = &P.runs[i];
        char hist[256];
        int k = 0;

        ez2_report_line(r, "run %d: %s", i + 1, p->label);
        ez2_report_kv(r, "  presents", "%d (%.1f fps)", p->s.n, p->s.fps);
        ez2_report_kv(r, "  interval ms", "mean %.2f  p50 %.2f  p99 %.2f  worst %.2f  "
                      "best %.2f", p->s.mean_ms, p->s.p50_ms, p->s.p99_ms,
                      p->s.worst_ms, p->s.best_ms);
        ez2_report_kv(r, "  spread ms", "%.3f", p->s.spread_ms);
        ez2_report_kv(r, "  hitches", "%d (over 1.5x the median)", p->s.late);
        ez2_report_kv(r, "  swap / work ms", "%.2f / %.2f", p->s.swap_ms, p->s.work_ms);
        ez2_report_kv(r, "  refresh", "%.2f Hz reported, %s", ezDisplayRefreshHz(),
                      !p->vsync ? "vsync off - not measured"
                      : p->s.measured_hz > 0.0 ? "measured below" : "not measurable");
        if (p->vsync && p->s.measured_hz > 0.0)
            ez2_report_kv(r, "  measured", "%.3f Hz (%.0f%% of swaps waited)",
                          p->s.measured_hz, p->s.blocking * 100.0);
        for (b = 0; b < 25; b++)
            if (p->hist[b])
                k += snprintf(hist + k, sizeof hist - (size_t)k, "%s%d-%d:%d",
                              k ? " " : "", b * 2, b * 2 + 2, p->hist[b]);
        ez2_report_kv(r, "  histogram ms", "%s", hist);
    }
}

/* ---- MOTION TESTS --------------------------------------------------------- */

/* "The numbers are fine but it still judders" - answered by eye, or by a
 * phone camera. FX1 cycles four patterns, 1P/2P START change the speed, and
 * the sync switches are the timing tools' own (FX2-FX4, SERVICE). The loop
 * starts as the PLAY loop: the judder is seen in play. */

enum { MO_BARS, MO_NOTES, MO_SKIP, MO_UFO, MO_PATTERNS };

static const char *const kMotionName[MO_PATTERNS] = {
    "SCROLL BARS", "NOTE STRIP", "FRAME-SKIP CHECKER", "MOVING BLOCK"
};
/* px a frame (bars, block), or the play field's speed (notes) */
static const double kPxFrame[] = { 1, 2, 3, 4, 6, 8 };
static const double kNoteSpeed[] = { 1.0, 1.5, 2.0, 2.5, 3.0, 4.0, 5.0, 6.0, 8.0 };
#define NOTE_BPM 150.0

static struct {
    int pattern, speed[MO_PATTERNS];
    unsigned drawn;                 /* frames drawn since the pattern began */
    double disp_ofs;                /* the picture clock, as play.c keeps it */
    int disp_locked;
} M;

/* THE PICTURE'S CLOCK, exactly as play.c computes `disp`: the wall clock,
 * following the sound card's distance from it slowly, a jump of more than
 * 30 ms taken at once, plus the late present's lead to the refresh the
 * frame will be shown on. The sound card runs whether or not anything
 * plays, so this is the clock the notes move by. */
static double motion_disp(void)
{
    double now = ezAudioTimeMsF(), wall = ezTimeMsF(), ofs;

    if (now <= 0.0)
        return wall + ezPresentEtaMs();
    ofs = now - wall;
    if (!M.disp_locked || ofs - M.disp_ofs > 30.0 || M.disp_ofs - ofs > 30.0) {
        M.disp_ofs = ofs;
        M.disp_locked = 1;
    } else {
        M.disp_ofs += (ofs - M.disp_ofs) * 0.02;
    }
    return wall + M.disp_ofs + ezPresentEtaMs();
}

static double motion_hz(void)
{
    double hz = ezDisplayRefreshHz();

    return hz > 1.0 ? hz : 60.0;
}

static int motion_speeds(int pattern)
{
    return pattern == MO_NOTES ? (int)(sizeof kNoteSpeed / sizeof kNoteSpeed[0])
                               : (int)(sizeof kPxFrame / sizeof kPxFrame[0]);
}

static void motion_open(void)
{
    memset(&M, 0, sizeof M);
    M.speed[MO_BARS] = 3;            /* 4 px a frame, as EZ2_TEST_SCROLL */
    M.speed[MO_NOTES] = 3;           /* x2.5 */
    M.speed[MO_UFO] = 3;
    sync_open(1);
    ezTraceClock(-1.0);
}

static void motion_button(int ch)
{
    int n = motion_speeds(M.pattern);

    if (sync_button(ch))
        return;
    switch (ch) {
    case EZ_IN_EFFECT1:
        M.pattern = (M.pattern + 1) % MO_PATTERNS;
        M.drawn = 0;
        sync_window();
        break;
    case EZ_IN_START:
        if (M.speed[M.pattern] < n - 1) { M.speed[M.pattern]++; sync_window(); }
        break;
    case EZ_IN_P2_START:
        if (M.speed[M.pattern] > 0) { M.speed[M.pattern]--; sync_window(); }
        break;
    default:
        break;
    }
}

/* What a speed is in pixels a refresh, and the steps it lands as on a
 * whole-pixel screen: 6.25 px a refresh is 6-6-6-7, the original's own
 * fractional scroll as well, not a fault. */
static void motion_step_note(char *out, size_t n, double px_refresh)
{
    double f = px_refresh - floor(px_refresh);

    if (f < 0.01 || f > 0.99)
        snprintf(out, n, "%.0f px a refresh - an even step", px_refresh);
    else
        snprintf(out, n, "%.2f px a refresh - steps of %d and %d, by design",
                 px_refresh, (int)floor(px_refresh), (int)floor(px_refresh) + 1);
}

static void motion_draw(int frames)
{
    double disp = motion_disp(), hz = motion_hz();
    int sp = M.speed[M.pattern], i;
    char note[96];

    (void)frames;
    sync_tick();
    ezTraceClock(disp);
    switch (M.pattern) {
    case MO_BARS: {
        /* WHITE counts the frames drawn and reads no clock: a stutter in
         * it is the display chain - the driver, the compositor, a scaler -
         * repeating or dropping a frame. YELLOW is placed by the picture's
         * clock at the same speed: a stutter in yellow ALONE is our timing. */
        double px = kPxFrame[sp];
        /* down a 320 px track above the readouts, wrapping */
        float yw = 40.0f + (float)fmod(M.drawn * px, 320.0);
        float yy = (float)fmod(disp * px * hz / 1000.0, 320.0);

        if (yy < 0.0f)
            yy += 320.0f;
        yy += 40.0f;
        ezDrawRect(160.0f, yw, 240.0f, yw + 28.0f, 0xffffffff);
        ezDrawRect(260.0f, yy, 340.0f, yy + 28.0f, 0xffffff00);
        text(370, 70, COL_TEXT, "WHITE: %.0f px a drawn frame", px);
        text(370, 88, COL_DIM, "a stutter = the display");
        text(370, 106, COL_DIM, "chain repeats or drops");
        text(370, 140, 0xffffff00, "YELLOW: the play clock,");
        text(370, 158, COL_DIM, "the same speed - a stutter");
        text(370, 176, COL_DIM, "in yellow alone = timing");
        motion_step_note(note, sizeof note, px);
        break;
    }
    case MO_NOTES: {
        /* five lanes of notes moving exactly as the play field moves them:
         * by the picture's clock, at the play field's own px a beat */
        double speed = kNoteSpeed[sp], beat = 60000.0 / NOTE_BPM;
        double pxms = 48.0 * 1.6 * speed / beat;
        const float target = 340.0f, lx = 140.0f, lw = 44.0f;
        long k0 = (long)floor((disp - 500.0) / (beat / 2.0)), k;

        for (i = 0; i < 5; i++)
            ezDrawRect(lx + i * (lw + 4.0f), 40.0f, lx + i * (lw + 4.0f) + lw,
                       366.0f, 0xff101820);
        ezDrawRect(lx, target, lx + 5.0f * (lw + 4.0f) - 4.0f, target + 3.0f,
                   0xffff4040);
        for (k = k0; k < k0 + 64; k++) {
            double t = k * beat / 2.0;
            float y = (float)(target - (t - disp) * pxms), x;

            if (y < 48.0f || y > 366.0f)
                continue;
            x = lx + (float)((k % 5 + 5) % 5) * (lw + 4.0f);
            ezDrawRect(x + 2.0f, y - 8.0f, x + lw - 2.0f, y,
                       (k % 2) ? 0xff60a0ff : 0xffffffff);
        }
        text(420, 70, COL_TEXT, "speed x%.1f, %.0f BPM", speed, NOTE_BPM);
        text(420, 88, COL_DIM, "%.3f px a ms", pxms);
        motion_step_note(note, sizeof note, pxms * 1000.0 / hz);
        break;
    }
    case MO_SKIP: {
        /* one box lit per drawn frame, in turn: photographed over ten
         * refreshes every box shows once; a box missing is a dropped
         * frame, a brighter one a repeated one - a scaler between the PC
         * and the screen, which no software can see */
        int lit = (int)(M.drawn % 10);

        for (i = 0; i < 10; i++)
            ezDrawRect(40.0f + i * 58.0f, 150.0f, 40.0f + i * 58.0f + 50.0f, 200.0f,
                       i == lit ? 0xffffffff : 0xff202830);
        /* drawn with ezDrawText: a number that changes every frame would
         * be a new texture every frame */
        {
            char fr[32];

            snprintf(fr, sizeof fr, "frame %u", M.drawn);
            ezDrawText(40, 220, fr, COL_TEXT);
        }
        text(40, 250, COL_DIM, "photograph it with an exposure of ten refreshes");
        text(40, 268, COL_DIM, "(1/6 s at 60 Hz): each box lit once = nothing lost;");
        text(40, 286, COL_DIM, "a box missing = a dropped frame, a brighter box =");
        text(40, 304, COL_DIM, "a repeated one");
        snprintf(note, sizeof note, "one box a drawn frame");
        break;
    }
    default: {
        /* the pursuit test: a block crossing at a known speed - blur and
         * stutter judged by eye. Top row by frames, bottom row by the clock. */
        double px = kPxFrame[sp];
        float xf = (float)fmod(M.drawn * px, 700.0) - 60.0f;
        float xc = (float)fmod(disp * px * hz / 1000.0, 700.0) - 60.0f;

        ezDrawRect(xf, 140.0f, xf + 60.0f, 200.0f, 0xffffffff);
        ezDrawRect(xc, 240.0f, xc + 60.0f, 300.0f, 0xffffff00);
        text(24, 120, COL_DIM, "by frames drawn");
        text(24, 220, COL_DIM, "by the play clock");
        motion_step_note(note, sizeof note, px);
        break;
    }
    }
    M.drawn++;

    {
        static double steps[EZ_FRAME_HISTORY];
        ez2_frame_summary c;
        int n = ezClockHistory(steps, EZ_FRAME_HISTORY);
        char sync[80];

        {
            static ez2_frame_summary held;
            static double held_at = -1e9;

            if (ezTimeMsF() - held_at >= 250.0) {
                ez2_frame_summarize(steps, 0, 0, n, 0.0, &held);
                held_at = ezTimeMsF();
            }
            c = held;
        }
        sync_label(sync, sizeof sync);
        text(24, 50, COL_KEY, "%d/%d %s", M.pattern + 1, MO_PATTERNS,
             kMotionName[M.pattern]);
        text(24, 380, COL_DIM, "%s", note);
        text(24, 398, COL_DIM, "%s, the screen %.2f Hz", sync, hz);
        text(24, 416, c.spread_ms > 1.0 ? COL_WARN : COL_DIM,
             "play clock: steps of %.2f ms, spread %.2f ms (want well under 1)",
             c.mean_ms, c.spread_ms);
    }
}

static void motion_close(void)
{
    sync_close();
    ezTraceClock(-1.0);
}

static void motion_record(ez2_report *r)
{
    static double iv[EZ_FRAME_HISTORY], steps[EZ_FRAME_HISTORY];
    ez2_frame_summary f, c;
    char sync[80];
    int n;

    n = ezFrameHistory(iv, 0, 0, EZ_FRAME_HISTORY);
    ez2_frame_summarize(iv, 0, 0, n, 0.0, &f);
    n = ezClockHistory(steps, EZ_FRAME_HISTORY);
    ez2_frame_summarize(steps, 0, 0, n, 0.0, &c);
    sync_label(sync, sizeof sync);
    ez2_report_kv(r, "last pattern", "%s", kMotionName[M.pattern]);
    ez2_report_kv(r, "sync", "%s", sync);
    ez2_report_kv(r, "frames", "%.1f fps, spread %.2f ms, %d hitches in %d",
                  f.fps, f.spread_ms, f.late, f.n);
    ez2_report_kv(r, "play clock steps", "mean %.2f ms, spread %.3f ms, "
                  "best %.2f, worst %.2f", c.mean_ms, c.spread_ms, c.best_ms,
                  c.worst_ms);
    ez2_report_line(r, "(what was SEEN - which bar stuttered - is the owner's "
                    "to note: a camera or an eye, not this file)");
}

/* ---- the tools ------------------------------------------------------------ */

typedef struct bench_tool {
    const char *name;           /* EZ2_TEST_PAGE=bench.<name>; the report's section */
    const char *title;
    const char *legend;
    void (*open)(void);
    void (*close)(void);        /* put back what it changed (Q1) */
    void (*button)(int channel);
    void (*draw)(int frames);
    void (*record)(ez2_report *r);
    /* 1 while the tool wants the PLAY loop's way - unpaced, drawing only
     * the passes the late present chooses - rather than frame_pace's */
    int  (*play_loop)(void);
} bench_tool;

static const bench_tool kTools[BENCH_TOOLS] = {
    { "info", "SYSTEM INFO",
      "FX1 / SERVICE: the other page      TEST: back",
      info_open, 0, info_button, info_draw, info_record, 0 },
    { "pacing", "FRAME PACING",
      "FX1 record 20 s   FX2 vsync   FX3 hard sync   FX4 menu/play loop\n"
      "1P/2P START load +/-   SERVICE save vsync+sync   TEST back",
      pace_open, pace_close, pace_button, pace_draw, pace_record, sync_play },
    { "motion", "MOTION TESTS",
      "FX1 next pattern   1P/2P START faster/slower   FX2 vsync   FX3 sync\n"
      "FX4 menu/play loop   SERVICE save vsync+sync   TEST back",
      motion_open, motion_close, motion_button, motion_draw, motion_record, sync_play },
};

int bench_tool_by_name(const char *name)
{
    int t;

    for (t = 0; t < BENCH_TOOLS; t++)
        if (name && strcmp(kTools[t].name, name) == 0)
            return t;
    return -1;
}

int bench_run(int tool, int frame_limit, const char *shot)
{
    const bench_tool *t;
    int frames = 0, running = 1;

    if (tool < 0 || tool >= BENCH_TOOLS)
        return 0;
    t = &kTools[tool];
    if (t->open)
        t->open();
    while (running && ezPlatformPump()) {
        EzInputEvent ev[32];
        int n, i, play = t->play_loop && t->play_loop();

        /* the play loop's way: only the pass the late present chose draws,
         * the rest pump and go round (play.c, ezPresentDue) */
        if (!play || ezPresentDue()) {
            const char *nl;

            ezBeginFrame();
            ezSetCombiner(0);
            ezSetBlend(2, 1);
            fill_screen(0xff000000);
            ezSetTextScale(g_font_ok ? 1 : 2);
            text_cache_tick();
            t->draw(frames);
            text_draw(20, 20, COL_TEXT, t->title);
            /* the legend, on one line or two */
            if ((nl = strchr(t->legend, '\n')) != 0) {
                char first[160];

                snprintf(first, sizeof first, "%.*s", (int)(nl - t->legend), t->legend);
                text_draw(20, 440, COL_DIM, first);
                text_draw(20, 458, COL_DIM, nl + 1);
            } else {
                text_draw(20, 446, COL_DIM, t->legend);
            }
            ezEndFrame();
            if (frame_limit > 0 && frames == frame_limit - 1)
                take_shot(shot);
            ezPresent();
            frames++;
            if (frame_limit > 0 && frames >= frame_limit)
                running = 0;
        }
        if (!play)
            frame_pace();
        else
            ezSleepMs(1);           /* as play.c's loop does between passes */

        n = menu_events(ev, 32, TT_NONE);
        for (i = 0; i < n; i++) {
            if (!ev[i].down)
                continue;
            if (ev[i].channel == EZ_IN_TEST) {
                running = 0;
                break;
            }
            if (t->button)
                t->button(ev[i].channel);
        }
    }
    if (t->record) {
        ez2_report_begin(report(), t->name);
        t->record(report());
    }
    if (t->close)
        t->close();
    text_cache_clear();
    return 1;
}

/* ---- SAVE REPORT ---------------------------------------------------------- */

/* The last `lines` lines of the log, into the report's own section. */
static void record_log_tail(ez2_report *r, int lines)
{
    const char *path = ezLogPath();
    static char ring[500][200];
    char line[200];
    int n = 0, i, first;
    FILE *f;

    if (lines <= 0 || !path || !path[0] || !(f = fopen(path, "rb")))
        return;
    if (lines > 500)
        lines = 500;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        snprintf(ring[n % lines], sizeof ring[0], "%s", line);
        n++;
    }
    fclose(f);
    ez2_report_begin(r, "log");
    first = n > lines ? n - lines : 0;
    for (i = first; i < n; i++)
        ez2_report_line(r, "%s", ring[i % lines]);
}

int bench_save_report(char *path, size_t n)
{
    ez2_report *r = report();
    char title[160];
    time_t now = time(0);
    struct tm when, *lt = localtime(&now);
    int ok;

    if (!ez2_cfgdir())
        return 0;
    when = lt ? *lt : (struct tm){ 0 };
    /* SYSTEM INFO is taken now, every time - the rest are each tool's last */
    ez2_report_begin(r, "info");
    info_record(r);
    record_log_tail(r, 500);
    snprintf(title, sizeof title,
             "EZ2PORT benchmark report - %04d-%02d-%02d %02d:%02d:%02d",
             when.tm_year + 1900, when.tm_mon + 1, when.tm_mday, when.tm_hour,
             when.tm_min, when.tm_sec);
    ok = ez2_report_save(r, title, ez2_cfgdir(), &when, g_report_saved,
                         sizeof g_report_saved);
    /* said in the log too: a report nobody can find is a report not sent */
    if (ok)
        ezLogf("bench: report saved to %s\n", g_report_saved);
    else
        ezLogf("bench: the report could not be written in %s\n", ez2_cfgdir());
    if (ok && path && n)
        snprintf(path, n, "%s", g_report_saved);
    return ok;
}

const char *bench_last_saved(void)
{
    return g_report_saved;
}
