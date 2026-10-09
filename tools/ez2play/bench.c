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

static void text(int x, int y, unsigned col, const char *fmt, ...)
    EZ_PRINTFLIKE(4, 5);

static void text(int x, int y, unsigned col, const char *fmt, ...)
{
    char line[256];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    ezDrawText(x, y, line, col);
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
    if (fs.measured_hz > 0.0)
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
    int  unpaced;               /* runs the play loop's way, not frame_pace's */
} bench_tool;

static const bench_tool kTools[BENCH_TOOLS] = {
    { "info", "SYSTEM INFO",
      "FX1 / SERVICE: the other page      TEST: back",
      info_open, 0, info_button, info_draw, info_record, 0 },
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
        int n, i;

        ezBeginFrame();
        ezSetCombiner(0);
        ezSetBlend(2, 1);
        fill_screen(0xff000000);
        ezSetTextScale(g_font_ok ? 1 : 2);
        t->draw(frames);
        ezDrawText(20, 20, t->title, COL_TEXT);
        ezDrawText(20, 446, t->legend, COL_DIM);
        ezEndFrame();
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
        frames++;
        if (frame_limit > 0 && frames >= frame_limit)
            running = 0;
        if (!t->unpaced)
            frame_pace();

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
    if (ok && path && n)
        snprintf(path, n, "%s", g_report_saved);
    return ok;
}

const char *bench_last_saved(void)
{
    return g_report_saved;
}
