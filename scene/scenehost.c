/* Scenes drawn by EZ2DEMOSCENE on the port's GL context - see scenehost.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "scenehost.h"

#include "../platform/platform.h"

#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <windows.h>
#define LIB_NAME "ez2embed.dll"
static void *lib_open(const char *p)            { return (void *)LoadLibraryA(p); }
static void *lib_sym(void *h, const char *n)    { return (void *)GetProcAddress((HMODULE)h, n); }
#else
#include <dlfcn.h>
#define LIB_NAME "libez2embed.so"
static void *lib_open(const char *p)            { return dlopen(p, RTLD_NOW | RTLD_LOCAL); }
static void *lib_sym(void *h, const char *n)    { return dlsym(h, n); }
#endif

/* Recording limits: values and words by id, events per frame, lanes. The
 * values run to the deck's (EZS_SIG_DECK_*, 256..327 with player two's). */
#define REC_SIGNALS 384
#define REC_EVENTS  256
#define REC_TEXTS   16
#define REC_LANES   40
#define REC_MEASURES 64
#define REC_WORDS   192     /* named words (set_word): the mode select alone sends ~80 */
#define REC_LISTS   8       /* lists a frame (the song select sends five) */
#define REC_ITEMS   64      /* entries a list */
#define REC_IWORDS  6       /* words an entry */

/* THE FRAME BUDGET. What the scene may take of a frame, GPU and CPU
 * together; over it for a while, the scene steps down a level. */
enum {
    LOAD_FULL,          /* full size, every frame */
    LOAD_HALF_SIZE,     /* rendered at half width and height */
    LOAD_HALF_RATE,     /* ... and every other frame, the last picture between */
    LOAD_OFF            /* not drawn: the port draws its own field and BGA */
};
static const char *const load_name[] = {
    "full size", "half size", "half size, every other frame", "off"
};

struct ez2_scene {
    EzsScene  *scene;
    EzTexture *tex, *tex_half, *shown;
    int        w, h;
    int        failed;
    /* the budget (see above) */
    int        level;
    double     budget_ms;       /* 0 = no governor */
    double     ema_ms;          /* the cost, smoothed */
    double     gpu_ms;          /* the newest GPU figure, -1 before any */
    int        settle;          /* renders to ignore after a change */
    /* LIVE RELOAD (SKIN-EDITOR-ROADMAP.md D2): the file the scene came from,
     * as it was then - EZ2SKIN saving it again re-opens it in place - and
     * what the scene was told once that a new one must be told again */
    char       path[1024];
    long long  mtime, fsize;
    unsigned   reload_tick;
    /* the theme's words.ini as it was handed over (THEME_WORDS below) */
    char       wpath[1100];
    long long  wmtime;
    char       wtext[REC_TEXTS][160];
    unsigned char wtext_set[REC_TEXTS];
    struct { char name[48]; char value[160]; } wword[REC_WORDS];
    int        nwword;
    unsigned char roles[64];
    int        nroles;
    int        over, under;     /* renders in a row over / well under */
    unsigned   frame;
    float      pending_dt;      /* time of the frames a half rate skipped */
    EzGpuTimer *timer;
    double     last_ms, sum_ms, window_ms, window_start;
    unsigned   count, window_count;
    unsigned   window_hits[EZS_HIT_KINDS];  /* EZ2_SCENE_TIMES */
    unsigned   window_hits2[EZS_HIT_KINDS]; /* player two's */
    unsigned   window_bursts;
    float      last_combo, last_gauge;
    float      last_combo2, last_gauge2;
    int        duo;                         /* player two's values seen */
    int        menu;                        /* menu values seen */
    float      last_item, last_count, last_scroll;
    unsigned   window_menu[3];              /* moves, decides, backs */
    /* THE RECORDING (ez2_scene_record): what this frame told the scene,
     * written as one line when it draws. */
    FILE      *rec;                         /* g_rec, shared */
    double     rec_field_t;
    double     rec_line_t, rec_dt;          /* the last line written, the ms since */
    char       rec_screen[32];              /* written on the first line */
    int        rec_new;
    char      *rbuf;                        /* the line being built */
    size_t     rlen, rcap;
    float      rsig[REC_SIGNALS];
    unsigned char rsig_set[REC_SIGNALS], rsig_dirty[REC_SIGNALS];
    unsigned   rhit[REC_EVENTS][2], njh;    /* hits: kind, lane (+1) */
    int        rjudged[REC_EVENTS][2], nrj; /* notes judged: lane, kind */
    char       rtext[REC_TEXTS][160];
    unsigned char rtext_dirty[REC_TEXTS];
    EzsNote   *rnotes;                      /* the latest field */
    int        rn, rncap, rfield_new;
    EzsNoteBeam *rbeams;                    /* ... and its notes' beams */
    int        rnb, rnbcap;
    EzsLane    rlanes[REC_LANES];
    int        rnl;
    EzsMeasure rmeasures[REC_MEASURES];     /* the latest measure lines */
    int        rnm;
    unsigned char rroles[REC_LANES];        /* lane roles, written once */
    int        rnroles, rroles_new;
    /* named words: the last value of each, for the recording's diff */
    struct { char name[48]; char value[160]; unsigned char dirty; } rword[REC_WORDS];
    int        nrword;
    /* the texture each picture slot was last given (ez2_scene_image) */
    struct { char slot[48]; const struct EzTexture *t; char name[160]; } rimg[64];
    int        nrimg;
    /* this frame's lists (set_list), for the line */
    struct {
        char    stream[32];
        EzsItem item[REC_ITEMS];
        struct { char name[16]; char value[96]; } word[REC_ITEMS][REC_IWORDS];
        unsigned char nword[REC_ITEMS];
        int     n;
    } rlist[REC_LISTS];
    int        nrlist;
};

/* One library and one host for the process: the port has one GL context. */
static const EzsApi *g_api;
static EzsHost      *g_host;
static int           g_tried;
static void        (*g_finish)(void);     /* EZ2_SCENE_TIMES=2 */
/* The recording is the process's, not a scene's: every screen's scene
 * appends to one file on one clock. */
static FILE         *g_rec;
static char          g_rec_path[1024];
static double        g_rec_t0;

static const char *api_error(void)
{
    const char *e = g_api && g_api->last_error ? g_api->last_error(g_host) : 0;
    return e && e[0] ? e : "no reason given";
}

static int host_up(void)
{
    char path[1100];
    const char *env;
    void *lib;
    EzsApiFn fn;

    if (g_tried)
        return g_host != 0;
    g_tried = 1;

    env = getenv("EZ2_EMBED_LIB");
    if (env && env[0])
        snprintf(path, sizeof path, "%s", env);
    else {
        char dir[1024];
        if (!ezExeDir(dir, sizeof dir))
            dir[0] = 0;
        snprintf(path, sizeof path, "%s%s" LIB_NAME, dir, dir[0] ? "/" : "");
    }
    lib = lib_open(path);
    if (!lib) {
        ezLogf("scene: no scene library at %s - scenes off\n", path);
        return 0;
    }
    fn = (EzsApiFn)lib_sym(lib, EZS_API_SYMBOL);
    g_api = fn ? fn() : 0;
    if (!g_api || g_api->abi != EZS_ABI ||
        g_api->size < (uint32_t)(offsetof(EzsApi, last_error) + sizeof g_api->last_error)) {
        ezLogf("scene: %s is not ABI %d (has %u) - scenes off\n", path, EZS_ABI,
               g_api ? g_api->abi : 0u);
        g_api = 0;
        return 0;
    }
    {
        double t0 = ezTimeMsF();
        g_host = g_api->host_new((EzsGetProc)ezPlatformGLGetProc);
        ezPlatformGLStateReset();
        if (!g_host) {
            ezLogf("scene: the library refused this GL context: %s - scenes off\n",
                   api_error());
            return 0;
        }
        ezLogf("scene: %s up in %.0f ms\n", path, ezTimeMsF() - t0);
    }
    return 1;
}

/* ---- the recording --------------------------------------------------------
 * One JSON object per frame, in the order the frames drew:
 *
 *   {"ez2rec":1,"from":"ez2play"}                                (header)
 *   {"t":16.7,"ms":1234.5,"b":2.5625,"bpm":111.00,"dt":16.67,
 *    "new":"select",              a scene's first frame: its screen
 *    "s":[[id,value],...],        values that changed this frame
 *    "h":[[kind,lane],...],       hits (lane -1 = none)
 *    "j":[[lane,kind],...],       notes judged (bursts)
 *    "x":[[id,"words"],...],      words that changed
 *    "w":[["name","words"],...],  named words that changed
 *    "L":[["stream",[[offset,index,v0,v1,v2,v3,{"name":"words"}],...]],...]
 *                                 the lists sent this frame
 *    "f":{"n":[[x,w,head,tail,lane,player,flags],...],
 *         "l":[[x,w,lane,player,held],...],
 *         "m":[[at,player],...]}}  the field and its measure lines, at most 60 Hz
 *    "r":[role,...],              the lanes' roles (EZS_LANE_*), by lane index
 *
 * `t` is milliseconds since the recording began; ms/b/bpm/dt the clock the
 * scene was given. One run is one file: each screen's scene (the play
 * screen's, the menus') appends to it, and the line with "new" starts a
 * fresh scene - nothing it was told before carries over. EZ2SKIN's ez_game::record reads it back as the same
 * calls, so a scene in the editor sees what it would see in the game. */

static void rec_put(ez2_scene *s, const char *fmt, ...)
{
    va_list ap;
    int n;

    for (;;) {
        va_start(ap, fmt);
        n = vsnprintf(s->rbuf ? s->rbuf + s->rlen : 0,
                      s->rbuf ? s->rcap - s->rlen : 0, fmt, ap);
        va_end(ap);
        if (n < 0)
            return;
        if (s->rbuf && s->rlen + (size_t)n < s->rcap) {
            s->rlen += (size_t)n;
            return;
        }
        {
            size_t cap = (s->rcap ? s->rcap * 2 : 4096) + (size_t)n + 1;
            char *b = (char *)realloc(s->rbuf, cap);

            if (!b)
                return;
            s->rbuf = b;
            s->rcap = cap;
        }
    }
}

static void rec_string(ez2_scene *s, const char *str)
{
    const unsigned char *p;

    rec_put(s, "\"");
    for (p = (const unsigned char *)(str ? str : ""); *p; p++) {
        if (*p == '"' || *p == '\\')
            rec_put(s, "\\%c", *p);
        else if (*p < 0x20)
            rec_put(s, "\\u%04x", *p);
        else
            rec_put(s, "%c", *p);
    }
    rec_put(s, "\"");
}

/* Write this frame's line and start the next. */
static void rec_flush(ez2_scene *s, const EzsClock *ck)
{
    double now = ezTimeMsF();
    unsigned i;
    int k, first;

    /* AT MOST 60 LINES A SECOND. The port draws uncapped (hundreds of
     * frames a second with no vsync to wait on), and a line a frame made a
     * stage's recording 4 MB. A frame inside the 60 Hz step is folded into
     * the next line: values and words as last set, hits and judged notes
     * kept in order, its dt added. A new screen is written at once. */
    s->rec_dt += ck->dt_ms;
    if (!s->rec_new && now - s->rec_line_t < 1000.0 / 60.0 - 0.5 &&
        s->njh + 32 < REC_EVENTS && s->nrj + 32 < REC_EVENTS)
        return;
    s->rec_line_t = now;
    s->rlen = 0;
    rec_put(s, "{\"t\":%.1f,\"ms\":%.1f,\"b\":%.4f,\"bpm\":%.2f,\"dt\":%.2f",
            now - g_rec_t0, ck->song_ms, ck->beat, ck->bpm, s->rec_dt);
    s->rec_dt = 0.0;
    if (s->rec_new) {
        rec_put(s, ",\"new\":");
        rec_string(s, s->rec_screen);
        s->rec_new = 0;
    }
    for (first = 1, i = 0; i < REC_SIGNALS; i++)
        if (s->rsig_dirty[i]) {
            rec_put(s, "%s[%u,%g]", first ? ",\"s\":[" : ",", i, s->rsig[i]);
            s->rsig_dirty[i] = 0;
            first = 0;
        }
    if (!first) rec_put(s, "]");
    for (i = 0; i < s->njh; i++)
        rec_put(s, "%s[%u,%d]", i ? "," : ",\"h\":[", s->rhit[i][0], (int)s->rhit[i][1] - 1);
    if (s->njh) rec_put(s, "]");
    for (k = 0; k < s->nrj; k++)
        rec_put(s, "%s[%d,%d]", k ? "," : ",\"j\":[", s->rjudged[k][0], s->rjudged[k][1]);
    if (s->nrj) rec_put(s, "]");
    for (first = 1, i = 0; i < REC_TEXTS; i++)
        if (s->rtext_dirty[i]) {
            rec_put(s, "%s[%u,", first ? ",\"x\":[" : ",", i);
            rec_string(s, s->rtext[i]);
            rec_put(s, "]");
            s->rtext_dirty[i] = 0;
            first = 0;
        }
    if (!first) rec_put(s, "]");
    for (first = 1, k = 0; k < s->nrword; k++)
        if (s->rword[k].dirty) {
            rec_put(s, "%s[", first ? ",\"w\":[" : ",");
            rec_string(s, s->rword[k].name);
            rec_put(s, ",");
            rec_string(s, s->rword[k].value);
            rec_put(s, "]");
            s->rword[k].dirty = 0;
            first = 0;
        }
    if (!first) rec_put(s, "]");
    for (k = 0; k < s->nrlist; k++) {
        int e, w;

        rec_put(s, "%s[", k ? "," : ",\"L\":[");
        rec_string(s, s->rlist[k].stream);
        rec_put(s, ",[");
        for (e = 0; e < s->rlist[k].n; e++) {
            const EzsItem *it = &s->rlist[k].item[e];
            rec_put(s, "%s[%.4g,%d,%.6g,%.6g,%.6g,%.6g,{", e ? "," : "", it->offset, it->index,
                    it->value[0], it->value[1], it->value[2], it->value[3]);
            for (w = 0; w < s->rlist[k].nword[e]; w++) {
                rec_put(s, "%s", w ? "," : "");
                rec_string(s, s->rlist[k].word[e][w].name);
                rec_put(s, ":");
                rec_string(s, s->rlist[k].word[e][w].value);
            }
            rec_put(s, "}]");
        }
        rec_put(s, "]]");
    }
    if (s->nrlist) rec_put(s, "]");
    s->nrlist = 0;
    if (s->rfield_new && now - s->rec_field_t >= 1000.0 / 60.0 - 0.5) {
        rec_put(s, ",\"f\":{\"n\":[");
        for (k = 0; k < s->rn; k++) {
            const EzsNote *n = &s->rnotes[k];
            rec_put(s, "%s[%.4g,%.4g,%.4g,%.4g,%d,%d,%d]", k ? "," : "",
                    n->x, n->w, n->head, n->tail, n->lane, n->player, n->flags);
        }
        rec_put(s, "],\"l\":[");
        for (k = 0; k < s->rnl; k++) {
            const EzsLane *l = &s->rlanes[k];
            rec_put(s, "%s[%.4g,%.4g,%d,%d,%d]", k ? "," : "",
                    l->x, l->w, l->lane, l->player, l->held);
        }
        if (s->rnb == s->rn && s->rn > 0) {
            /* the notes' beams, note for note (up base, up length, down ...) */
            rec_put(s, "],\"b\":[");
            for (k = 0; k < s->rnb; k++) {
                const EzsNoteBeam *b = &s->rbeams[k];
                rec_put(s, "%s[%.4g,%.4g,%.4g,%.4g,%.4g,%.4g]", k ? "," : "", b->up_base,
                        b->up_len, b->down_base, b->down_len, b->body_base, b->body_len);
            }
        }
        rec_put(s, "],\"m\":[");
        for (k = 0; k < s->rnm; k++)
            rec_put(s, "%s[%.4g,%d]", k ? "," : "", s->rmeasures[k].at,
                    s->rmeasures[k].player);
        rec_put(s, "]}");
        s->rec_field_t = now;
        s->rfield_new = 0;
    }
    if (s->rroles_new) {
        rec_put(s, ",\"r\":[");
        for (k = 0; k < s->rnroles; k++)
            rec_put(s, "%s%d", k ? "," : "", s->rroles[k]);
        rec_put(s, "]");
        s->rroles_new = 0;
    }
    rec_put(s, "}\n");
    fwrite(s->rbuf, 1, s->rlen, s->rec);
    s->njh = 0;
    s->nrj = 0;
}

void ez2_scene_record(ez2_scene *s, const char *path, const char *screen)
{
    if (!s || !path || !path[0] || s->rec)
        return;
    if (!g_rec || strcmp(path, g_rec_path) != 0) {
        if (g_rec)
            fclose(g_rec);
        g_rec = fopen(path, "wb");
        if (!g_rec) {
            ezLogf("scene: cannot record to %s\n", path);
            return;
        }
        snprintf(g_rec_path, sizeof g_rec_path, "%s", path);
        g_rec_t0 = ezTimeMsF();
        fprintf(g_rec, "{\"ez2rec\":1,\"from\":\"ez2play\"}\n");
        ezLogf("scene: recording what the scenes are told to %s\n", path);
    }
    s->rec = g_rec;
    s->rec_field_t = -1e9;
    s->rec_line_t = -1e9;
    s->rec_new = 1;
    snprintf(s->rec_screen, sizeof s->rec_screen, "%s", screen && screen[0] ? screen : "screen");
}

int ez2_scene_library_state(void)
{
    return g_tried ? g_host != 0 : -1;
}

ez2_scene *ez2_scene_open_recorder(void)
{
    /* No library, no picture: ez2_scene_draw writes the frame's line and
     * returns 0, so the caller draws what it always draws. */
    return (ez2_scene *)calloc(1, sizeof(ez2_scene));
}

/* THE THEME'S WORDS (owner, 2026-10-02): one words.ini beside a theme's
 * theme.ini holds the theme's words for the game's, for every scene of it.
 * The scene's theme is the first folder above its file holding a
 * theme.ini; each `from = to` line of its [words] (everywhere) and
 * [words.<only>] sections goes to the scene as a swap, after the scene's
 * own word map. Its path and time are kept: a change re-opens the scene,
 * as a change of the scene's own file does. */
static long long file_mtime(const char *path)
{
    struct stat st;

    return path[0] && stat(path, &st) == 0 ? (long long)st.st_mtime : -1;
}

static void theme_words_path(const char *spec, char *out, size_t n)
{
    char dir[1024], probe[1100];
    char *cut;
    int up;
    struct stat st;

    out[0] = 0;
    if (strlen(spec) >= sizeof dir)
        return;
    snprintf(dir, sizeof dir, "%s", spec);
    for (up = 0; up < 4; up++) {
        cut = strrchr(dir, '/');
        if (!cut || (strrchr(dir, '\\') && strrchr(dir, '\\') > cut))
            cut = strrchr(dir, '\\');
        if (!cut)
            return;
        *cut = 0;
        snprintf(probe, sizeof probe, "%s/theme.ini", dir);
        if (stat(probe, &st) == 0) {
            snprintf(out, n, "%s/words.ini", dir);
            return;
        }
    }
}

static int lower_ascii(int c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}

static int strncasecmp_ascii(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) {
        int d = lower_ascii((unsigned char)*a) - lower_ascii((unsigned char)*b);

        if (d || !*a)
            return d;
    }
    return 0;
}

static int strcasecmp_ascii(const char *a, const char *b)
{
    return strncasecmp_ascii(a, b, (size_t)-1);
}

static char *trim(char *t)
{
    char *e;

    while (*t == ' ' || *t == '\t')
        t++;
    e = t + strlen(t);
    while (e > t && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n'))
        *--e = 0;
    return t;
}

static void theme_words(ez2_scene *s, EzsScene *sc)
{
    FILE *f;
    char line[512], only[256];
    int inside = 0, n = 0;

    if (!s->wpath[0])
        return;
    s->wmtime = file_mtime(s->wpath);
    if (g_api->size < (uint32_t)(offsetof(EzsApi, add_word_swap) + sizeof g_api->add_word_swap))
        return;
    f = fopen(s->wpath, "rb");
    if (!f)
        return;
    only[0] = 0;
    while (fgets(line, sizeof line, f)) {
        char *t = trim(line), *eq;

        if (!t[0] || t[0] == ';' || t[0] == '#')
            continue;
        if (t[0] == '[') {
            char *end = strchr(t, ']');

            if (end)
                *end = 0;
            t = trim(t + 1);
            inside = 0;
            if (strcasecmp_ascii(t, "words") == 0) {
                inside = 1;
                only[0] = 0;
            } else if (strncasecmp_ascii(t, "words.", 6) == 0) {
                inside = 1;
                snprintf(only, sizeof only, "%s", trim(t + 6));
            }
            continue;
        }
        eq = strchr(t, '=');
        if (!inside || !eq)
            continue;
        *eq = 0;
        if (!trim(t)[0])
            continue;
        g_api->add_word_swap(sc, trim(t), trim(eq + 1), only);
        n++;
    }
    fclose(f);
    if (n)
        ezLogf("scene: %d of the theme's words from %s\n", n, s->wpath);
}

ez2_scene *ez2_scene_open(const char *spec, int w, int h)
{
    ez2_scene *s;
    EzsScene *sc;
    unsigned char *black;

    if (!spec || !spec[0] || w <= 0 || h <= 0 || !host_up())
        return 0;
    sc = g_api->scene_open(g_host, spec);
    ezPlatformGLStateReset();
    if (!sc) {
        ezLogf("scene: %s did not open: %s\n", spec, api_error());
        return 0;
    }
    /* The picture lands in a texture the port owns and draws like any
     * other; the library only ever writes into it. */
    black = (unsigned char *)calloc((size_t)w * (size_t)h, 4);
    s = (ez2_scene *)calloc(1, sizeof *s);
    if (!black || !s) {
        free(black);
        free(s);
        g_api->scene_free(sc);
        return 0;
    }
    s->tex = ezTextureFromPixels(black, w, h);
    free(black);
    if (!s->tex) {
        g_api->scene_free(sc);
        free(s);
        return 0;
    }
    s->scene = sc;
    s->w = w;
    s->h = h;
    {
        struct stat st;

        if (stat(spec, &st) == 0 && strlen(spec) < sizeof s->path) {
            snprintf(s->path, sizeof s->path, "%s", spec);
            s->mtime = (long long)st.st_mtime;
            s->fsize = (long long)st.st_size;
        }
    }
    theme_words_path(spec, s->wpath, sizeof s->wpath);
    theme_words(s, sc);
    s->shown = s->tex;
    s->timer = ezGpuTimerNew();
    s->gpu_ms = -1.0;
    s->settle = 90;            /* the first frames compile the pipelines */
    {
        const char *e = getenv("EZ2_SCENE_BUDGET_MS");
        double hz = ezDisplayRefreshHz();

        /* Half a frame of the display by default: 8.3 ms at 60 Hz. */
        s->budget_ms = e && e[0] ? atof(e) : hz > 1.0 ? 500.0 / hz : 8.0;
    }
    ezLogf("scene: %s at %dx%d, budget %.2f ms a frame%s\n", spec, w, h,
           s->budget_ms, s->budget_ms > 0 ? "" : " (no governor)");
    return s;
}

void ez2_scene_set_rate(ez2_scene *s, double hz)
{
    const char *e = getenv("EZ2_SCENE_BUDGET_MS");

    if (!s || hz <= 1.0 || (e && e[0]) || s->budget_ms <= 0.0)
        return;
    s->budget_ms = 500.0 / hz;
}

void ez2_scene_close(ez2_scene *s)
{
    if (!s)
        return;
    if (s->rec)
        fflush(s->rec);             /* the file stays open for the next screen */
    free(s->rbuf);
    free(s->rnotes);
    free(s->rbeams);
    if (s->count)
        ezLogf("scene: %u frames, mean %.2f ms in the library\n",
               s->count, s->sum_ms / s->count);
    if (s->scene && g_api) {
        g_api->scene_free(s->scene);
        ezPlatformGLStateReset();
    }
    ezTextureFree(s->tex);
    ezTextureFree(s->tex_half);
    ezGpuTimerFree(s->timer);
    free(s);
}

/* One step of the governor after a render that cost `cost_ms`. */
static void budget_step(ez2_scene *s, double cost_ms)
{
    double per_frame;

    if (s->budget_ms <= 0.0)
        return;
    if (s->settle > 0) {
        s->settle--;
        s->ema_ms = cost_ms;
        return;
    }
    s->ema_ms += (cost_ms - s->ema_ms) * 0.1;
    /* at half rate a render's cost is spread over two frames */
    per_frame = s->level >= LOAD_HALF_RATE ? s->ema_ms * 0.5 : s->ema_ms;
    s->over = per_frame > s->budget_ms ? s->over + 1 : 0;
    s->under = (per_frame < s->budget_ms * 0.4 && s->level > LOAD_FULL) ? s->under + 1 : 0;
    if (s->over >= 60) {
        s->level++;
        ezLogf("scene: over budget (%.2f ms a frame, budget %.2f) - %s%s\n",
               per_frame, s->budget_ms, load_name[s->level],
               s->level == LOAD_OFF ? ": the port draws the field and the background again" : "");
    } else if (s->under >= 600) {
        s->level--;
        ezLogf("scene: well under budget (%.2f ms a frame) - back to %s\n",
               per_frame, load_name[s->level]);
    } else {
        return;
    }
    s->over = s->under = 0;
    s->settle = 30;
}

/* The scene's file saved again (EZ2SKIN's editor, a theme author): open it
 * anew in place of the old one, twice a second at most - and only once the
 * file has stopped changing, so a save in progress is never read. A file
 * that does not open keeps the old scene on, and says why. */
static void scene_reload(ez2_scene *s)
{
    struct stat st;
    EzsScene *sc;
    int k;

    if (!s->path[0] || ++s->reload_tick % 30u != 0u)
        return;
    if (stat(s->path, &st) != 0)
        return;
    if ((long long)st.st_mtime == s->mtime && (long long)st.st_size == s->fsize &&
        file_mtime(s->wpath) == s->wmtime)
        return;
    s->mtime = (long long)st.st_mtime;
    s->fsize = (long long)st.st_size;
    sc = g_api->scene_open(g_host, s->path);
    ezPlatformGLStateReset();
    if (!sc) {
        ezLogf("scene: %s changed but did not open: %s - the old one stays\n", s->path,
               api_error());
        return;
    }
    g_api->scene_free(s->scene);
    s->scene = sc;
    theme_words(s, sc);
    s->failed = 0;
    s->level = LOAD_FULL;
    s->settle = 90;
    s->nrimg = 0;                   /* its pictures go again */
    for (k = 0; k < REC_TEXTS; k++)
        if (s->wtext_set[k] &&
            g_api->size >= (uint32_t)(offsetof(EzsApi, set_text) + sizeof g_api->set_text))
            g_api->set_text(sc, (uint32_t)k, s->wtext[k]);
    for (k = 0; k < s->nwword; k++)
        if (g_api->size >= (uint32_t)(offsetof(EzsApi, set_word) + sizeof g_api->set_word))
            g_api->set_word(sc, s->wword[k].name, s->wword[k].value);
    if (s->nroles > 0 &&
        g_api->size >= (uint32_t)(offsetof(EzsApi, set_lane_roles) + sizeof g_api->set_lane_roles))
        g_api->set_lane_roles(sc, s->roles, s->nroles);
    ezLogf("scene: %s changed - reopened\n", s->path);
}

int ez2_scene_draw(ez2_scene *s, const EzsClock *clock,
                   float x, float y, float w, float h)
{
    static int times = -1;
    EzsClock ck;
    EzTexture *target;
    int tw, th;
    double t0, t1;
    int rc;

    if (s && s->rec && clock)
        rec_flush(s, clock);
    if (s && s->scene)
        scene_reload(s);
    if (!s || !s->scene || s->failed || s->level >= LOAD_OFF)
        return 0;
    if (times < 0) {
        const char *e = getenv("EZ2_SCENE_TIMES");
        times = e ? atoi(e) : 0;
        /* 2 = wait for the GPU on both sides, so the figure is the scene's
         * whole cost and not just the commands it queued */
        if (times >= 2)
            g_finish = (void (*)(void))ezPlatformGLGetProc("glFinish");
    }
    s->frame++;
    ck = *clock;
    if (s->level >= LOAD_HALF_RATE && (s->frame & 1)) {
        /* Skipped: the last picture again, and its time is not lost - the
         * next render's clock carries it (hits and bursts age by it). */
        s->pending_dt += clock->dt_ms;
        goto draw;
    }
    ck.dt_ms += s->pending_dt;
    s->pending_dt = 0.0f;

    tw = s->w;
    th = s->h;
    target = s->tex;
    if (s->level >= LOAD_HALF_SIZE) {
        tw = s->w / 2 > 8 ? s->w / 2 : 8;
        th = s->h / 2 > 8 ? s->h / 2 : 8;
        if (!s->tex_half) {
            unsigned char *black = (unsigned char *)calloc((size_t)tw * (size_t)th, 4);

            s->tex_half = black ? ezTextureFromPixels(black, tw, th) : 0;
            free(black);
        }
        if (s->tex_half)
            target = s->tex_half;
        else {
            tw = s->w;
            th = s->h;
        }
    }

    if (g_finish)
        g_finish();
    t0 = ezTimeMsF();
    g_api->set_clock(s->scene, &ck);
    ezGpuTimerBegin(s->timer);
    rc = g_api->render(s->scene, ezTextureGL(target), tw, th);
    ezGpuTimerEnd(s->timer);
    if (g_finish)
        g_finish();
    ezPlatformGLStateReset();
    t1 = ezTimeMsF();
    if (rc != 0) {
        ezLogf("scene: render failed (%d): %s - drawing without it\n", rc, api_error());
        s->failed = 1;
        return 0;
    }
    s->shown = target;
    s->last_ms = t1 - t0;
    /* EZ2_SCENE_TIMES: a render that held the frame up (a first frame's
     * bakes, a pipeline built late) is named as it happens */
    if (times && s->last_ms > 12.0)
        ezLogf("scene: render %u of %s took %.1f ms\n", s->frame, s->path, s->last_ms);
    s->sum_ms += s->last_ms;
    s->count++;
    s->gpu_ms = ezGpuTimerMs(s->timer);
    /* The frame pays the thread's time and the GPU's (the GPU figure is a
     * few frames old: the timer never waits for it). */
    budget_step(s, s->last_ms + (s->gpu_ms > 0 ? s->gpu_ms : 0.0));
    if (s->level >= LOAD_OFF)
        return 0;

    if (times) {
        if (!s->window_count)
            s->window_start = t0;
        s->window_ms += s->last_ms;
        s->window_count++;
        if (t1 - s->window_start >= 2000.0) {
            const unsigned *hh = s->window_hits;

            ezLogf("scene: %u renders, mean %.2f ms%s, GPU %.2f ms, %s - beat %.2f at %.1f bpm"
                   " - hits K%u C%u G%u M%u F%u, bursts %u, combo %.0f, gauge %.2f\n",
                   s->window_count, s->window_ms / s->window_count,
                   g_finish ? " with the GPU" : "", s->gpu_ms, load_name[s->level],
                   clock->beat, clock->bpm,
                   hh[EZS_HIT_KOOL], hh[EZS_HIT_COOL], hh[EZS_HIT_GOOD],
                   hh[EZS_HIT_MISS], hh[EZS_HIT_FAIL], s->window_bursts,
                   s->last_combo, s->last_gauge);
            if (s->menu) {
                ezLogf("scene:   menu - item %.0f of %.0f, scroll %.2f; moves %u, decides %u, backs %u\n",
                       s->last_item, s->last_count, s->last_scroll,
                       s->window_menu[0], s->window_menu[1], s->window_menu[2]);
                memset(s->window_menu, 0, sizeof s->window_menu);
            }
            if (s->duo) {
                const unsigned *h2 = s->window_hits2;

                ezLogf("scene:   player two - hits K%u C%u G%u M%u F%u, combo %.0f, gauge %.2f\n",
                       h2[EZS_HIT_KOOL], h2[EZS_HIT_COOL], h2[EZS_HIT_GOOD],
                       h2[EZS_HIT_MISS], h2[EZS_HIT_FAIL], s->last_combo2, s->last_gauge2);
            }
            s->window_ms = 0;
            s->window_count = 0;
            memset(s->window_hits, 0, sizeof s->window_hits);
            memset(s->window_hits2, 0, sizeof s->window_hits2);
            s->window_bursts = 0;
        }
    }

draw:
    /* A plain textured quad, set up the way every such draw is (the D3D
     * shape: the caller binds and picks the combiner), opaque. */
    ezSetCombiner(0);
    ezBindTexture(0, s->shown);
    ezSetBlend(2, 1);                   /* ONE / ZERO: the picture is opaque */
    /* ezDrawTex lands a pixel up and left (the original's rule); the scene's
     * picture must land exactly - its plates carry that rule themselves */
    ezDrawTex(s->shown, x + 1.0f, y + 1.0f, w, h, 0xffffffffu);
    ezSetBlend(5, 6);
    ezBindTexture(0, 0);
    return 1;
}

void ez2_scene_signal(ez2_scene *s, unsigned id, float value)
{
    if (s && s->rec && id < REC_SIGNALS &&
        (!s->rsig_set[id] || s->rsig[id] != value)) {
        s->rsig[id] = value;
        s->rsig_set[id] = 1;
        s->rsig_dirty[id] = 1;
    }
    if (!s || !s->scene || s->failed || s->level >= LOAD_OFF)
        return;
    if (id == EZS_SIG_COMBO_COUNT)
        s->last_combo = value;
    else if (id == EZS_SIG_GAUGE)
        s->last_gauge = value;
    else if (id == EZS_SIG_MENU_ITEM) {
        s->last_item = value;
        s->menu = 1;
    } else if (id == EZS_SIG_MENU_COUNT)
        s->last_count = value;
    else if (id == EZS_SIG_MENU_SCROLL)
        s->last_scroll = value;
    else if (id == EZS_SIG_P2 + EZS_SIG_COMBO_COUNT) {
        s->last_combo2 = value;
        s->duo = 1;
    } else if (id == EZS_SIG_P2 + EZS_SIG_GAUGE)
        s->last_gauge2 = value;
    g_api->set_signal(s->scene, id, value);
}

void ez2_scene_hit(ez2_scene *s, unsigned kind, int lane, double song_ms)
{
    if (s && s->rec && s->njh < REC_EVENTS) {
        s->rhit[s->njh][0] = kind;
        s->rhit[s->njh][1] = (unsigned)(lane + 1);
        s->njh++;
    }
    if (!s || !s->scene || s->failed || s->level >= LOAD_OFF)
        return;
    if (kind < EZS_HIT_KINDS)
        s->window_hits[kind]++;
    else if (kind >= EZS_HIT_P2 && kind - EZS_HIT_P2 < EZS_HIT_KINDS)
        s->window_hits2[kind - EZS_HIT_P2]++;
    else if (kind >= EZS_HIT_MENU_MOVE && kind <= EZS_HIT_MENU_BACK)
        s->window_menu[kind - EZS_HIT_MENU_MOVE]++;
    g_api->hit(s->scene, kind, lane, song_ms);
}

int ez2_scene_field(ez2_scene *s, const EzsNote *notes, int n,
                    const EzsLane *lanes, int lanes_n)
{
    if (s && s->rec) {
        if (n > s->rncap) {
            EzsNote *b = (EzsNote *)realloc(s->rnotes, (size_t)n * sizeof *b);
            if (b) { s->rnotes = b; s->rncap = n; }
        }
        s->rn = n <= s->rncap ? n : s->rncap;
        if (s->rn > 0)
            memcpy(s->rnotes, notes, (size_t)s->rn * sizeof *notes);
        s->rnl = lanes_n < REC_LANES ? lanes_n : REC_LANES;
        if (s->rnl > 0)
            memcpy(s->rlanes, lanes, (size_t)s->rnl * sizeof *lanes);
        s->rfield_new = 1;
    }
    if (!s || !s->scene || s->failed || s->level >= LOAD_OFF ||
        g_api->size < (uint32_t)(offsetof(EzsApi, set_field) + sizeof g_api->set_field))
        return s && s->rec && !s->scene;    /* a recorder takes the field */
    g_api->set_field(s->scene, notes, n, lanes, lanes_n);
    return 1;
}

void ez2_scene_lane_roles(ez2_scene *s, const unsigned char *roles, int n)
{
    if (s && roles) {
        s->nroles = n < 0 ? 0 : n > (int)sizeof s->roles ? (int)sizeof s->roles : n;
        memcpy(s->roles, roles, (size_t)s->nroles);
    }
    if (s && s->rec) {
        s->rnroles = n < REC_LANES ? (n > 0 ? n : 0) : REC_LANES;
        if (s->rnroles > 0)
            memcpy(s->rroles, roles, (size_t)s->rnroles);
        s->rroles_new = 1;
    }
    if (!s || !s->scene || s->failed || s->level >= LOAD_OFF ||
        g_api->size < (uint32_t)(offsetof(EzsApi, set_lane_roles) + sizeof g_api->set_lane_roles))
        return;
    g_api->set_lane_roles(s->scene, roles, n);
}

void ez2_scene_measures(ez2_scene *s, const EzsMeasure *lines, int n)
{
    if (s && s->rec) {
        s->rnm = n < REC_MEASURES ? (n > 0 ? n : 0) : REC_MEASURES;
        if (s->rnm > 0)
            memcpy(s->rmeasures, lines, (size_t)s->rnm * sizeof *lines);
    }
    if (!s || !s->scene || s->failed || s->level >= LOAD_OFF ||
        g_api->size < (uint32_t)(offsetof(EzsApi, set_measures) + sizeof g_api->set_measures))
        return;
    g_api->set_measures(s->scene, lines, n);
}

void ez2_scene_note_beams(ez2_scene *s, const EzsNoteBeam *beams, int n)
{
    if (s && s->rec) {
        if (n > s->rnbcap) {
            EzsNoteBeam *b = (EzsNoteBeam *)realloc(s->rbeams, (size_t)n * sizeof *b);
            if (b) { s->rbeams = b; s->rnbcap = n; }
        }
        s->rnb = n <= s->rnbcap ? (n > 0 ? n : 0) : s->rnbcap;
        if (s->rnb > 0)
            memcpy(s->rbeams, beams, (size_t)s->rnb * sizeof *beams);
    }
    if (!s || !s->scene || s->failed || s->level >= LOAD_OFF ||
        g_api->size < (uint32_t)(offsetof(EzsApi, set_note_beams) + sizeof g_api->set_note_beams))
        return;
    g_api->set_note_beams(s->scene, beams, n);
}

void ez2_scene_note_judged(ez2_scene *s, int lane, unsigned kind)
{
    if (s && s->rec && s->nrj < REC_EVENTS) {
        s->rjudged[s->nrj][0] = lane;
        s->rjudged[s->nrj][1] = (int)kind;
        s->nrj++;
    }
    if (!s || !s->scene || s->failed || s->level >= LOAD_OFF ||
        g_api->size < (uint32_t)(offsetof(EzsApi, note_judged) + sizeof g_api->note_judged))
        return;
    s->window_bursts++;
    g_api->note_judged(s->scene, lane, kind);
}

void ez2_scene_text(ez2_scene *s, unsigned id, const char *utf8)
{
    if (s && id < REC_TEXTS) {
        snprintf(s->wtext[id], sizeof s->wtext[id], "%s", utf8 ? utf8 : "");
        s->wtext_set[id] = 1;
    }
    if (s && s->rec && id < REC_TEXTS && strcmp(s->rtext[id], utf8 ? utf8 : "") != 0) {
        snprintf(s->rtext[id], sizeof s->rtext[id], "%s", utf8 ? utf8 : "");
        s->rtext_dirty[id] = 1;
    }
    if (!s || !s->scene || s->failed || s->level >= LOAD_OFF ||
        g_api->size < (uint32_t)(offsetof(EzsApi, set_text) + sizeof g_api->set_text))
        return;
    g_api->set_text(s->scene, id, utf8 ? utf8 : "");
}

double ez2_scene_last_ms(const ez2_scene *s)
{
    return s ? s->last_ms : 0.0;
}

void ez2_scene_word(ez2_scene *s, const char *name, const char *utf8)
{
    if (!name || !name[0])
        return;
    if (!utf8)
        utf8 = "";
    if (s) {
        int k;

        for (k = 0; k < s->nwword && strcmp(s->wword[k].name, name) != 0; k++)
            ;
        if (k == s->nwword && k < REC_WORDS)
            snprintf(s->wword[s->nwword++].name, sizeof s->wword[0].name, "%s", name);
        else if (k == s->nwword) {
            static int told;

            if (!told++)
                ezLogf("scene: more than %d words - \"%s\" and later ones are not kept "
                       "over a reload or recorded\n", REC_WORDS, name);
        }
        if (k < s->nwword)
            snprintf(s->wword[k].value, sizeof s->wword[k].value, "%s", utf8);
    }
    if (s && s->rec) {
        int k;

        for (k = 0; k < s->nrword; k++)
            if (strcmp(s->rword[k].name, name) == 0)
                break;
        if (k == s->nrword && k < REC_WORDS) {
            snprintf(s->rword[k].name, sizeof s->rword[k].name, "%s", name);
            s->rword[k].value[0] = 0;
            /* an empty word is recorded too: the scene knows it (it shows
             * nothing), where an unrecorded one shows its {name} */
            s->rword[k].dirty = 1;
            s->nrword++;
        }
        if (k < s->nrword && strcmp(s->rword[k].value, utf8) != 0) {
            snprintf(s->rword[k].value, sizeof s->rword[k].value, "%s", utf8);
            s->rword[k].dirty = 1;
        }
    }
    if (!s || !s->scene || s->failed || s->level >= LOAD_OFF ||
        g_api->size < (uint32_t)(offsetof(EzsApi, set_word) + sizeof g_api->set_word))
        return;
    g_api->set_word(s->scene, name, utf8);
}

int ez2_scene_wants_image(ez2_scene *s, const char *slot)
{
    if (!s || !s->scene || s->failed || s->level >= LOAD_OFF || !slot ||
        g_api->size < (uint32_t)(offsetof(EzsApi, wants_image) + sizeof g_api->wants_image))
        return 0;
    return g_api->wants_image(s->scene, slot) != 0;
}

void ez2_scene_image(ez2_scene *s, const char *slot, struct EzTexture *t)
{
    int k, w = 0, h = 0;
    unsigned char *px;

    if (!s || !s->scene || s->failed || s->level >= LOAD_OFF || !slot ||
        g_api->size < (uint32_t)(offsetof(EzsApi, set_image_pixels) +
                                 sizeof g_api->set_image_pixels))
        return;
    /* A still picture goes over once, as pixels: its texture may be in any
     * GL format (an HD pack's BC3), which a GPU copy would not take. */
    for (k = 0; k < s->nrimg; k++)
        if (strcmp(s->rimg[k].slot, slot) == 0)
            break;
    /* the same handle AND the same picture: a freed texture's address comes
     * back for the next one loaded */
    if (k < s->nrimg && s->rimg[k].t == t &&
        (!t || strcmp(s->rimg[k].name, ezTextureName(t) ? ezTextureName(t) : "") == 0))
        return;
    if (k == s->nrimg) {
        if (k == (int)(sizeof s->rimg / sizeof s->rimg[0]))
            k = s->nrimg = 0;                    /* full: start over */
        snprintf(s->rimg[k].slot, sizeof s->rimg[k].slot, "%s", slot);
        s->nrimg++;
    }
    s->rimg[k].t = t;
    snprintf(s->rimg[k].name, sizeof s->rimg[k].name, "%s",
             t && ezTextureName(t) ? ezTextureName(t) : "");
    if (!t) {
        g_api->set_image(s->scene, slot, 0u, 0, 0);
        return;
    }
    /* A NATIVE-TEXT PLATE GOES OVER WITH REAL ALPHA. The port's plates copy
     * the game's colour-keyed ones - a glow fading into opaque black - and
     * a scene draws them over its own art, where that black was a box round
     * every glowing song title (lune's wheel, 2026-10-03). */
    px = ezTextureTextPixels(t, &w, &h);
    if (!px)
        px = ezTexturePixels(t, &w, &h);
    if (px) {
        int lw = 0, lh = 0;

        ezTextureSize(t, &lw, &lh);
        g_api->set_image_pixels(s->scene, slot, px, w, h, (float)lw, (float)lh);
    }
    free(px);
}

void ez2_scene_image_live(ez2_scene *s, const char *slot, struct EzTexture *t)
{
    int w = 0, h = 0;

    if (!s || !s->scene || s->failed || s->level >= LOAD_OFF || !slot ||
        g_api->size < (uint32_t)(offsetof(EzsApi, set_image) + sizeof g_api->set_image))
        return;
    if (t)
        ezTextureGLSize(t, &w, &h);
    g_api->set_image(s->scene, slot, t ? ezTextureGL(t) : 0u, w, h);
}

int ez2_scene_wants_list(ez2_scene *s, const char *stream)
{
    if (!s || !stream)
        return 0;
    if (s->rec)
        return 1;
    if (!s->scene || s->failed || s->level >= LOAD_OFF ||
        g_api->size < (uint32_t)(offsetof(EzsApi, wants_list) + sizeof g_api->wants_list))
        return 0;
    return g_api->wants_list(s->scene, stream) != 0;
}

void ez2_scene_list(ez2_scene *s, const char *stream, const EzsItem *items, int n)
{
    if (!s || !stream)
        return;
    if (s->rec) {
        int k;

        /* a list sent again before the line is written replaces its copy */
        for (k = 0; k < s->nrlist; k++)
            if (strcmp(s->rlist[k].stream, stream) == 0)
                break;
        if (k == s->nrlist) {
            if (s->nrlist >= REC_LISTS)
                goto send;
            s->nrlist++;
        }

        snprintf(s->rlist[k].stream, sizeof s->rlist[k].stream, "%s", stream);
        s->rlist[k].n = n < REC_ITEMS ? (n > 0 ? n : 0) : REC_ITEMS;
        if (s->rlist[k].n)
            memcpy(s->rlist[k].item, items, (size_t)s->rlist[k].n * sizeof *items);
        memset(s->rlist[k].nword, 0, sizeof s->rlist[k].nword);
    }
send:
    if (!s->scene || s->failed || s->level >= LOAD_OFF ||
        g_api->size < (uint32_t)(offsetof(EzsApi, set_list) + sizeof g_api->set_list))
        return;
    g_api->set_list(s->scene, stream, items, n);
}

void ez2_scene_item_word(ez2_scene *s, const char *stream, int i, const char *name,
                         const char *utf8)
{
    if (!s || !stream || !name)
        return;
    if (s->rec) {
        int k;
        for (k = s->nrlist - 1; k >= 0; k--)
            if (strcmp(s->rlist[k].stream, stream) == 0)
                break;
        if (k >= 0 && i >= 0 && i < s->rlist[k].n && s->rlist[k].nword[i] < REC_IWORDS) {
            int w = s->rlist[k].nword[i]++;
            snprintf(s->rlist[k].word[i][w].name, sizeof s->rlist[k].word[i][w].name, "%s", name);
            snprintf(s->rlist[k].word[i][w].value, sizeof s->rlist[k].word[i][w].value, "%s",
                     utf8 ? utf8 : "");
        }
    }
    if (!s->scene || s->failed || s->level >= LOAD_OFF ||
        g_api->size < (uint32_t)(offsetof(EzsApi, set_item_word) + sizeof g_api->set_item_word))
        return;
    g_api->set_item_word(s->scene, stream, i, name, utf8 ? utf8 : "");
}

void ez2_scene_transition(ez2_scene *s, const char *screen, float gap, int leaving)
{
    if (!s || !s->scene || s->failed || s->level >= LOAD_OFF ||
        g_api->size < (uint32_t)(offsetof(EzsApi, set_transition) + sizeof g_api->set_transition))
        return;
    g_api->set_transition(s->scene, screen ? screen : "", gap, leaving ? 1 : 0);
}

int ez2_scene_transition_timing(ez2_scene *s, const char *screen, float *out_s, float *in_s,
                                float *hold_s)
{
    float o = 0.0f, i = 0.0f, h = 0.0f;
    int ok = s && s->scene && !s->failed &&
             g_api->size >= (uint32_t)(offsetof(EzsApi, transition_timing) +
                                       sizeof g_api->transition_timing);

    if (ok)
        g_api->transition_timing(s->scene, screen ? screen : "", &o, &i, &h);
    if (out_s)
        *out_s = o;
    if (in_s)
        *in_s = i;
    if (hold_s)
        *hold_s = h;
    return ok;
}

int ez2_scene_has_transition_api(void)
{
    return g_api &&
           g_api->size >= (uint32_t)(offsetof(EzsApi, set_transition) + sizeof g_api->set_transition);
}

void ez2_scene_image_gl(ez2_scene *s, const char *slot, unsigned int gl, int w, int h)
{
    if (!s || !s->scene || s->failed || s->level >= LOAD_OFF || !slot ||
        g_api->size < (uint32_t)(offsetof(EzsApi, set_image) + sizeof g_api->set_image))
        return;
    g_api->set_image(s->scene, slot, gl, w, h);
}
