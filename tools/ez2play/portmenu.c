/* ez2play/portmenu.c - the test menu's PORT SETTINGS pages.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * Everything here is a PORT setting - settings.ini (../../ez2/portcfg.h),
 * never the game's EZ2AC.ini - and nothing on these pages claims to be the
 * cabinet's. testmenu.c holds the original's pages and opens this one from
 * its ninth row ("PORT SETTINGS (not in the original)", absent in faithful
 * mode).
 *
 * PAGES, NOT ONE LIST. The page was a single list that had outgrown the
 * screen (the drawer squeezed its pitch to fit seventeen rows), and every
 * setting added since the cabinet days - sync, debounce, the tone boosts,
 * loudness, the compressor - was in the file only. It is a hub now:
 *
 *     DISPLAY          widescreen, fullscreen, fills, vsync, hard GPU sync
 *     SOUND            output, device, volume, MASTER SOUND (mastertest.c),
 *                      loudness (and MEASURE LOUDNESS, measure.c), FX boosts
 *     THEMES AND TEXT  theme, its scenes, the native text's language
 *     INPUT            the input map, the two debounces
 *     UPDATES          whether to ask for a newer release, and installing it
 *
 * A ROW IS A SETTING, by name (PS_*), not a row number with a meaning kept
 * in three places: the page tables say which settings a page shows, and one
 * pair of functions per setting builds its choices from what is in force and
 * applies a stepped choice. Only the stepped setting is written to
 * g_cfg_saved and the file - what is in force can include one-run flag
 * overrides (`--wide`, `--fullscreen` ...) that must not end up in it. Every
 * change is saved the moment it is made, so there is no SAVE row to forget.
 *
 * A number a row does not list - a hand-edited `Volume = 45` - is offered as
 * a choice of its own rather than shown as the nearest one, so opening the
 * page never misreports the file (and the old 21-step volume list, past the
 * 16 choices a row holds, could not reach 80..100 % at all).
 */
#include "ez2play.h"

#include "../../ez2/mbcomp.h"
#include "../../platform/common/ezupdate.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <strings.h>

/* ---- the machine's lists: audio devices, languages, themes --------------- */

/* THE DEVICE LIST FOLLOWS THE BACKEND ROW. An ASIO driver and a WASAPI
 * endpoint are different things that number from zero independently, so a
 * list built for one is nonsense under the other - stepping AUDIO OUTPUT
 * rebuilds AUDIO DEVICE under it and drops it back to AUTO. AUTO is first and
 * is what an empty AudioDevice means; a row holds EZ2_MENU_CHOICES, so a
 * machine with more endpoints than that offers the first ones. */
EzAudioDevice g_audiodev[EZ2_MAX_AUDIODEV];
int           g_audiodev_count;
static char   g_audiodev_label[EZ2_MENU_CHOICES][EZ2_MENU_TEXT];

static int audiodev_build(const char **labels)
{
    int q, max = EZ2_MENU_CHOICES - 1;

    g_audiodev_count = ezAudioDevicesFor(g_cfg.audio, g_audiodev,
                                         EZ2_MAX_AUDIODEV);
    if (g_audiodev_count > max)
        g_audiodev_count = max;
    snprintf(g_audiodev_label[0], sizeof g_audiodev_label[0], "AUTO (%s)",
             g_cfg.audio == EZ2_AUDIO_ASIO ? "first driver" : EZ_EXCL_DEFAULT);
    labels[0] = g_audiodev_label[0];
    for (q = 0; q < g_audiodev_count; q++) {
        /* The id is what the row must always show - it is the thing a person
         * types into the file - so the NAME is the half that gets cut when
         * the pair is too long for the label. */
        snprintf(g_audiodev_label[q + 1], sizeof g_audiodev_label[q + 1],
                 "%.15s  %.44s", g_audiodev[q].id, g_audiodev[q].name);
        labels[q + 1] = g_audiodev_label[q + 1];
    }
    return g_audiodev_count + 1;
}

/* THE NATIVE TEXT'S WORDS (TEXT.md): ORIGINAL, then every language the text
 * folder has a strings file for. */
char          g_lang_code[EZ2_MAX_LANGS][16];
static char          g_lang_label[EZ2_MAX_LANGS + 1][40];
int           g_lang_count;

static int lang_build(const char **labels)
{
    static const struct { const char *code, *name; } known[] = {
        { "en", "ENGLISH" }, { "fr", "FRANCAIS" }, { "es", "ESPANOL" },
        { "pt", "PORTUGUES" }, { "de", "DEUTSCH" }, { "ja", "JAPANESE" },
        { "ko", "KOREAN" }, { "it", "ITALIANO" }, { "zh", "CHINESE" },
        { "zh-cn", "CHINESE (SIMPLIFIED)" }, { "zh-tw", "CHINESE (TRADITIONAL)" },
    };
    int q, k;

    g_lang_count = ez2_textspec_languages(g_text_dir, g_lang_code[0],
                                          sizeof g_lang_code[0], EZ2_MAX_LANGS);
    snprintf(g_lang_label[0], sizeof g_lang_label[0], "ORIGINAL");
    labels[0] = g_lang_label[0];
    for (q = 0; q < g_lang_count; q++) {
        const char *name = 0;
        for (k = 0; k < (int)(sizeof known / sizeof known[0]); k++)
            if (strcmp(known[k].code, g_lang_code[q]) == 0)
                name = known[k].name;
        if (name)
            snprintf(g_lang_label[q + 1], sizeof g_lang_label[q + 1], "%s", name);
        else {
            snprintf(g_lang_label[q + 1], sizeof g_lang_label[q + 1], "%s", g_lang_code[q]);
            for (k = 0; g_lang_label[q + 1][k]; k++)
                g_lang_label[q + 1][k] = (char)toupper((unsigned char)g_lang_label[q + 1][k]);
        }
        labels[q + 1] = g_lang_label[q + 1];
    }
    return g_lang_count + 1;
}

/* THE THEME ROW: NONE (the game's own art), then the chain settings.ini
 * names when it holds several themes (`Themes = a,b` - kept as one choice so
 * the page never breaks a list it did not make), then every folder under the
 * config directory's themes/ by its card's name, in folder order. A Themes
 * value naming a folder that is not there shows as itself, MISSING, rather
 * than as NONE - the page shows what the file says. `g_theme_value` is what
 * Themes becomes when that choice is stepped to. */
static char g_theme_value[EZ2_MENU_CHOICES][256];
static char g_theme_label[EZ2_MENU_CHOICES][EZ2_MENU_TEXT];
static int  g_theme_count;

static int theme_name_cmp(const void *a, const void *b)
{
    return strcasecmp((const char *)a, (const char *)b);
}

/* A label the bitmap font can draw: ASCII only (an accented letter's bytes
 * are dropped, not drawn as noise), upper case as the page's other values,
 * cut to what fits beside the row's name. */
static void theme_label(char *out, const char *name, const char *suffix)
{
    int i, k = 0;

    for (i = 0; name[i] && k < 30; i++) {
        unsigned char c = (unsigned char)name[i];

        if (c >= 0x20 && c < 0x7f)
            out[k++] = (char)toupper(c);
    }
    out[k] = 0;
    if (suffix)
        snprintf(out + k, EZ2_MENU_TEXT - (size_t)k, "%s", suffix);
}

static int theme_build(const char **labels)
{
    char dirs[EZ2_MENU_CHOICES][64], themes_dir[2048];
    int n = 0, nd = 0, q, at = -1;

    snprintf(g_theme_label[n], sizeof g_theme_label[n], "NONE  (the game's own)");
    g_theme_value[n++][0] = 0;
    if (strchr(g_cfg.themes, ',') || strchr(g_cfg.themes, ';')) {
        snprintf(g_theme_value[n], sizeof g_theme_value[n], "%s", g_cfg.themes);
        theme_label(g_theme_label[n], g_cfg.themes, 0);
        n++;
    }
    if (ez2_cfgdir()) {
        snprintf(themes_dir, sizeof themes_dir, "%s/themes", ez2_cfgdir());
        nd = ez2_vfs_subdirs(themes_dir, dirs[0], sizeof dirs[0], EZ2_MENU_CHOICES);
        qsort(dirs, (size_t)nd, sizeof dirs[0], theme_name_cmp);
    }
    for (q = 0; q < nd && n < EZ2_MENU_CHOICES; q++) {
        ez2_theme_info info;
        char dir[2200];

        /* a name the play list cannot carry (its separators) is not offered */
        if (strpbrk(dirs[q], ",;") || strstr(dirs[q], ".."))
            continue;
        snprintf(dir, sizeof dir, "%s/%s", themes_dir, dirs[q]);
        ez2_theme_read_info(dir, &info);
        snprintf(g_theme_value[n], sizeof g_theme_value[n], "%s", dirs[q]);
        theme_label(g_theme_label[n], info.name[0] ? info.name : dirs[q], 0);
        n++;
    }
    for (q = 0; q < n; q++)
        if (strcmp(g_theme_value[q], g_cfg.themes) == 0)
            at = q;
    if (at < 0 && n < EZ2_MENU_CHOICES) {
        snprintf(g_theme_value[n], sizeof g_theme_value[n], "%s", g_cfg.themes);
        theme_label(g_theme_label[n], g_cfg.themes, " (MISSING)");
        n++;
    }
    for (q = 0; q < n; q++)
        labels[q] = g_theme_label[q];
    g_theme_count = n;
    return n;
}

/* Which of the THEME row's choices is in force. */
static int theme_index(void)
{
    int q;

    for (q = 0; q < g_theme_count; q++)
        if (strcmp(g_theme_value[q], g_cfg.themes) == 0)
            return q;
    return 0;
}

/* ---- the settings --------------------------------------------------------- */

enum {
    PS_WIDE, PS_FULL, PS_BGA, PS_UI, PS_VSYNC, PS_HARDSYNC,
    PS_AUDIO, PS_AUDIODEV, PS_VOLUME, PS_ATTRACT, PS_ASONG, PS_TABS, PS_LOUDNESS, PS_LTARGET,
    PS_LBOOST, PS_TONEGAIN, PS_TONESTEEP,
    PS_THEME, PS_SCENES, PS_LANG,
    PS_DEBOUNCE, PS_RDEBOUNCE, PS_PERF, PS_UPDATE
};

/* LoudnessTarget on its row: tenths of a LUFS, or this for "the game's". */
#define TARGET_GAME 1

/* A row's choices: what the page shows, and the value each one sets. */
typedef struct choices {
    int  n;
    char label[EZ2_MENU_CHOICES][EZ2_MENU_TEXT];
    int  value[EZ2_MENU_CHOICES];
    int  at;                     /* the one in force */
} choices;

static void add(choices *c, int value, const char *fmt, ...)
{
    va_list ap;

    if (c->n >= EZ2_MENU_CHOICES)
        return;
    va_start(ap, fmt);
    vsnprintf(c->label[c->n], sizeof c->label[c->n], fmt, ap);
    va_end(ap);
    c->value[c->n++] = value;
}

/* A fixed list of words, value = position. */
static void words(choices *c, const char *const *w, int n, int cur)
{
    int i;

    for (i = 0; i < n; i++)
        add(c, i, "%s", w[i]);
    c->at = (cur >= 0 && cur < n) ? cur : 0;
}

/* AN ASCENDING LIST OF NUMBERS. With `offer`, the value in force is put in
 * its place when the list does not have it, so the row shows what the file
 * says. `fmt` labels one number. */
static void push(choices *c, int v, int cur,
                 void (*fmt)(char *out, size_t size, int v))
{
    if (c->n >= EZ2_MENU_CHOICES)
        return;
    fmt(c->label[c->n], sizeof c->label[c->n], v);
    if (v == cur)
        c->at = c->n;
    c->value[c->n++] = v;
}

static void numbers(choices *c, const int *opts, int n, int cur, int offer,
                    void (*fmt)(char *out, size_t size, int v))
{
    int i, put = !offer;

    for (i = 0; i < n; i++) {
        if (!put && opts[i] >= cur) {
            if (opts[i] != cur)
                push(c, cur, cur, fmt);
            put = 1;
        }
        push(c, opts[i], cur, fmt);
    }
    if (!put)
        push(c, cur, cur, fmt);
}

static void fmt_pct(char *o, size_t n, int v)  { snprintf(o, n, "%d%%", v); }
static void fmt_attract(char *o, size_t n, int v)
{
    if (v == 100)
        snprintf(o, n, "100%%  (AS IN PLAY)");
    else if (v == 0)
        snprintf(o, n, "0%%  (SILENT)");
    else
        snprintf(o, n, "%d%%  OF MASTER", v);
}
static void fmt_ms(char *o, size_t n, int v)
{
    if (v) snprintf(o, n, "%d MS", v); else snprintf(o, n, "OFF");
}
static void fmt_boost(char *o, size_t n, int v)
{
    if (v) snprintf(o, n, "+%d DB", v); else snprintf(o, n, "NONE");
}
static void fmt_lufs(char *o, size_t n, int v)
{
    snprintf(o, n, "%.1f LUFS", v / 10.0);
}
static void fmt_tone(char *o, size_t n, int v)
{
    if (v == 0)
        snprintf(o, n, "0%%  (SILENT)");
    else if (v == 100)
        snprintf(o, n, "100%%  (2EZCONFIG)");
    else
        snprintf(o, n, "%d%%", v);
}

/* What a setting's row offers, and which choice is in force. */
static void build(int ps, choices *c)
{
    static const char *const kOnOff[] = { "OFF", "ON" };
    static const char *const kWide[]  = { "OFF  640x480", "ON   854x480 16:9",
                                          "4:3  1440x1080 window" };
    static const char *const kFull[]  = { "OFF", "ON", "EXCLUSIVE" };
    static const char *const kBga[]   = { "COVER", "NATIVE", "BACKDROP" };
    static const char *const kUi[]    = { "BACKDROP ONLY", "PILLARBOX",
                                          "FULL COVER" };
    static const char *const kAudio[] = { "SHARED", "EXCLUSIVE", "ASIO" };
    static const char *const kLoud[]  = { "OFF", "IMPORTED SONGS", "ALL SONGS" };
    static const char *const kSteep[] = { "6 DB/OCT", "12 DB/OCT" };
    static const int kVolume[] = { 0, 10, 20, 30, 40, 50, 60, 65, 70, 75, 80,
                                   85, 90, 95, 100 };
    static const int kAttract[] = { 0, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100 };
    static const int kTarget[] = { -140, -120, -100, -90, -80, -70, -60, -50,
                                   -40 };
    static const int kBoost[]  = { 0, 3, 6, 8, 10, 12, 15, 18, 24 };
    static const int kTone[]   = { 0, 25, 50, 75, 100, 125, 150, 200, 250, 300 };
    static const int kDeb[]    = { 0, 2, 4, 6, 8, 10, 12, 15, 20, 30, 50 };
    static const int kRDeb[]   = { 0, 10, 20, 30, 40, 50, 60, 80, 100, 150, 200 };
    const char *list[EZ2_MENU_CHOICES];
    int n, q, at;

    memset(c, 0, sizeof *c);
    switch (ps) {
    case PS_WIDE:     words(c, kWide, 3, g_cfg.wide); break;
    case PS_FULL:     words(c, kFull, 3, g_cfg.fullscreen); break;
    case PS_BGA:      words(c, kBga, 3, g_cfg.bga_mode); break;
    case PS_UI:       words(c, kUi, 3, g_cfg.ui_mode); break;
    case PS_VSYNC:    words(c, kOnOff, 2, g_cfg.vsync ? 1 : 0); break;
    case PS_HARDSYNC: words(c, kOnOff, 2, g_cfg.hard_sync ? 1 : 0); break;
    /* THREE ON WINDOWS, TWO ELSEWHERE. ASIO on a Linux cabinet would be a
     * row that can be moved and does nothing - ezAudioBackend refuses it -
     * and a setting that silently declines is worse than one not there. */
    case PS_AUDIO:    words(c, kAudio, EZ_AUDIO_ROWS, g_cfg.audio); break;
    case PS_AUDIODEV:
        /* a device the file names that is no longer here (the card was
         * unplugged) falls back to AUTO, not to whatever is at its index */
        n = audiodev_build(list);
        for (at = 0, q = 0; q < g_audiodev_count; q++)
            if (g_cfg.audio_device[0] &&
                strcmp(g_audiodev[q].id, g_cfg.audio_device) == 0)
                at = q + 1;
        words(c, list, n, at);
        break;
    case PS_VOLUME:   numbers(c, kVolume, 15, g_cfg.volume, 1, fmt_pct); break;
    case PS_ATTRACT:  numbers(c, kAttract, 11, g_cfg.attract_volume, 1, fmt_attract); break;
    case PS_LOUDNESS: words(c, kLoud, EZ2_LOUD_MODES, g_cfg.loudness); break;
    case PS_LTARGET:
        /* the game's own level first, then figures for play */
        add(c, TARGET_GAME, "THE GAME'S OWN");
        numbers(c, kTarget, 9, (int)lround(g_cfg.loudness_target * 10.0),
                !g_cfg.loudness_target_game, fmt_lufs);
        if (g_cfg.loudness_target_game)
            c->at = 0;
        break;
    case PS_LBOOST:   numbers(c, kBoost, 9, g_cfg.loudness_max_boost, 1, fmt_boost); break;
    case PS_TONEGAIN: numbers(c, kTone, 10, g_cfg.tone_gain, 1, fmt_tone); break;
    case PS_TONESTEEP: words(c, kSteep, 2, g_cfg.tone_steep ? 1 : 0); break;
    case PS_THEME:
        n = theme_build(list);
        words(c, list, n, ez2_faithful() ? 0 : theme_index());
        break;
    case PS_SCENES:   words(c, kOnOff, 2, g_cfg.scenes ? 1 : 0); break;
    case PS_LANG:
        n = lang_build(list);
        for (at = 0, q = 0; q < g_lang_count; q++)
            if (g_cfg.language[0] && strcmp(g_lang_code[q], g_cfg.language) == 0)
                at = q + 1;
        words(c, list, n, at);
        break;
    case PS_PERF: {
        static const char *const kPerf[] = { "OFF", "FPS", "FULL" };

        words(c, kPerf, 3, g_cfg.perf_overlay);
        break;
    }
    case PS_TABS: {
        static const char *const kTabs[] = { "AUTO", "SHORT", "FULL" };

        words(c, kTabs, 3, g_cfg.song_tabs);
        break;
    }
    case PS_ASONG:     words(c, kOnOff, 2, g_cfg.attract_song ? 1 : 0); break;
    case PS_UPDATE:    words(c, kOnOff, 2, g_cfg.update_check ? 1 : 0); break;
    case PS_DEBOUNCE:  numbers(c, kDeb, 11, g_cfg.debounce, 1, fmt_ms); break;
    case PS_RDEBOUNCE: numbers(c, kRDeb, 11, g_cfg.release_debounce, 1, fmt_ms); break;
    }
}

/* A choice stepped to: put it in force now where it can be, and in the
 * file. Each arm writes its own field of g_cfg and g_cfg_saved and nothing
 * else (see the top of the file). */
static void apply(int ps, int v)
{
    switch (ps) {
    case PS_WIDE:  g_cfg.wide = g_cfg_saved.wide = v; layout_apply(); break;
    case PS_FULL:  g_cfg.fullscreen = g_cfg_saved.fullscreen = v; layout_apply(); break;
    case PS_BGA:   g_cfg.bga_mode = g_cfg_saved.bga_mode = v; layout_apply(); break;
    case PS_UI:    g_cfg.ui_mode = g_cfg_saved.ui_mode = v; layout_apply(); break;
    case PS_VSYNC:
        g_cfg.vsync = g_cfg_saved.vsync = v;
        ezSetVsync(v);
        break;
    case PS_HARDSYNC:
        g_cfg.hard_sync = g_cfg_saved.hard_sync = v;
        ezSetHardSync(v);
        break;
    case PS_AUDIO:
        /* the backend opens at the next launch; its device list is another
         * one, so the device goes back to AUTO (the caller rebuilds it) */
        g_cfg.audio = g_cfg_saved.audio = v;
        g_cfg.audio_device[0] = g_cfg_saved.audio_device[0] = 0;
        break;
    case PS_AUDIODEV:
        if (v > 0 && v - 1 < g_audiodev_count)
            snprintf(g_cfg.audio_device, sizeof g_cfg.audio_device, "%s",
                     g_audiodev[v - 1].id);
        else
            g_cfg.audio_device[0] = 0;
        snprintf(g_cfg_saved.audio_device, sizeof g_cfg_saved.audio_device,
                 "%s", g_cfg.audio_device);
        break;
    case PS_VOLUME:
        /* the mixer takes it on its next buffer */
        g_cfg.volume = g_cfg_saved.volume = v;
        ezp_volume_apply();
        break;
    case PS_ATTRACT:
        /* heard on the title: the test menu itself plays at full volume */
        g_cfg.attract_volume = g_cfg_saved.attract_volume = v;
        ezp_volume_apply();
        break;
    case PS_TABS:       /* the next song select */
        g_cfg.song_tabs = g_cfg_saved.song_tabs = v;
        break;
    case PS_ASONG:      /* the next title */
        g_cfg.attract_song = g_cfg_saved.attract_song = v;
        break;
    /* the levelling is worked out when a song or a preview starts
     * (ezp_loud_trim), so these three are heard from the next one */
    case PS_LOUDNESS:
        g_cfg.loudness = g_cfg_saved.loudness = v;
        break;
    case PS_LTARGET:
        g_cfg.loudness_target_game = g_cfg_saved.loudness_target_game =
            (v == TARGET_GAME);
        if (v != TARGET_GAME)
            g_cfg.loudness_target = g_cfg_saved.loudness_target = v / 10.0;
        break;
    case PS_LBOOST:
        g_cfg.loudness_max_boost = g_cfg_saved.loudness_max_boost = v;
        break;
    case PS_TONEGAIN:   /* play reads it each time a boost is pressed */
        g_cfg.tone_gain = g_cfg_saved.tone_gain = v;
        break;
    case PS_TONESTEEP:
        g_cfg.tone_steep = g_cfg_saved.tone_steep = v;
        ezAudioToneSteep(v);
        break;
    case PS_THEME:
        /* THE PLAY LIST, switched: the theme list is built again exactly as
         * a start would build it (--theme folders first, the HD pack last),
         * the native text's theme styles and the flow inserts are read
         * again, and the next screen opens with the new art and scenes. */
        if (v >= 0 && v < g_theme_count) {
            snprintf(g_cfg.themes, sizeof g_cfg.themes, "%s", g_theme_value[v]);
            snprintf(g_cfg_saved.themes, sizeof g_cfg_saved.themes, "%s",
                     g_cfg.themes);
            themes_register();
            text_manifest_load(g_cfg.language);
            flow_reload();
        }
        break;
    case PS_SCENES:     /* the next screen opens its scene, or does not */
        g_cfg.scenes = g_cfg_saved.scenes = v;
        break;
    case PS_LANG:
        /* the manifest reloads at once; a plate a running screen already
         * holds keeps its words until that screen is built again */
        if (v > 0 && v - 1 < g_lang_count)
            snprintf(g_cfg.language, sizeof g_cfg.language, "%s", g_lang_code[v - 1]);
        else
            g_cfg.language[0] = 0;
        snprintf(g_cfg_saved.language, sizeof g_cfg_saved.language, "%s",
                 g_cfg.language);
        text_manifest_load(g_cfg.language);
        break;
    case PS_PERF:
        g_cfg.perf_overlay = g_cfg_saved.perf_overlay = v;
        ezPerfOverlay(ez2_faithful() ? 0 : v);
        break;
    case PS_UPDATE:     /* the next launch asks, or does not */
        g_cfg.update_check = g_cfg_saved.update_check = v;
        break;
    case PS_DEBOUNCE:
        g_cfg.debounce = g_cfg_saved.debounce = v;
        ezInputDebounce(v);
        break;
    case PS_RDEBOUNCE:
        g_cfg.release_debounce = g_cfg_saved.release_debounce = v;
        ezInputReleaseDebounce(v);
        break;
    }
}

/* ---- the pages ------------------------------------------------------------ */

enum { PR_SET, PR_PAGE, PR_KEYMAP, PR_NOTE, PR_BACK, PR_TOOL, PR_SAVE,
       PR_MEASURE, PR_MASTER, PR_UPDATE, PR_READERS };
enum { P_HUB, P_DISPLAY, P_SOUND, P_THEMES, P_INPUT, P_BENCH, P_UPDATES,
       P_COUNT };
/* a PR_NOTE whose words are worked out when the page opens */
#define NOTE_LOUDNESS 1
#define NOTE_REPORT   2
#define NOTE_UPDATE   3

typedef struct prow {
    int         kind;
    int         arg;        /* PS_* / P_* / NOTE_* */
    const char *label;
} prow;

static const prow kHub[] = {
    { PR_PAGE, P_DISPLAY, "DISPLAY" },
    { PR_PAGE, P_SOUND,   "SOUND" },
    { PR_PAGE, P_THEMES,  "THEMES AND TEXT" },
    { PR_PAGE, P_INPUT,   "INPUT" },
    { PR_PAGE, P_BENCH,   "BENCHMARK & TROUBLESHOOT" },
    { PR_PAGE, P_UPDATES, "UPDATES" },
    { PR_NOTE, 0, "  every change is saved the moment it is made" },
    { PR_BACK, 0, "BACK" },
};
static const prow kDisplay[] = {
    { PR_SET, PS_WIDE,     "WIDESCREEN" },
    { PR_SET, PS_FULL,     "FULLSCREEN" },
    { PR_SET, PS_BGA,      "PLAY BACKGROUND FILL" },
    { PR_SET, PS_UI,       "MENU SCREENS" },
    { PR_SET, PS_TABS,     "SONG TABS" },
    { PR_SET, PS_VSYNC,    "VSYNC" },
    { PR_SET, PS_HARDSYNC, "HARD GPU SYNC" },
    { PR_SET, PS_PERF,     "PERFORMANCE OVERLAY" },
    { PR_NOTE, 0, "  all take effect at once" },
    { PR_BACK, 0, "BACK" },
};
static const prow kSound[] = {
    { PR_SET, PS_AUDIO,     "AUDIO OUTPUT" },
    { PR_SET, PS_AUDIODEV,  "AUDIO DEVICE" },
    { PR_NOTE, 0, "  output and device: next launch" },
    { PR_SET, PS_VOLUME,    "MASTER VOLUME" },
    { PR_SET, PS_ATTRACT,   "ATTRACT VOLUME" },
    { PR_SET, PS_ASONG,     "SONG BETWEEN TITLES" },
    { PR_MASTER, 0,         "MASTER SOUND: HEAR AND SET" },
    { PR_SET, PS_LOUDNESS,  "EVEN LOUDNESS" },
    { PR_SET, PS_LTARGET,   "LOUDNESS TARGET" },
    { PR_SET, PS_LBOOST,    "LOUDNESS MAX BOOST" },
    { PR_NOTE, NOTE_LOUDNESS, 0 },
    { PR_MEASURE, 0,        "MEASURE LOUDNESS" },
    { PR_SET, PS_TONEGAIN,  "FX BOOST STRENGTH" },
    { PR_SET, PS_TONESTEEP, "FX BOOST SLOPE" },
    { PR_BACK, 0, "BACK" },
};
static const prow kThemes[] = {
    { PR_SET, PS_THEME,  "THEME" },
    { PR_SET, PS_SCENES, "THEME SCENES" },
    { PR_SET, PS_LANG,   "TEXT LANGUAGE" },
    { PR_NOTE, 0, "  all three: from the next screen" },
    { PR_NOTE, 0, "  note skins: FX3 on the song select's option page" },
    { PR_BACK, 0, "BACK" },
};
static const prow kInput[] = {
    { PR_KEYMAP, 0, "INPUT MAP" },
    { PR_NOTE, 0, "  keys, pad buttons, hats and the turntables" },
    { PR_READERS, 0, "CARD READERS" },
    { PR_NOTE, 0, "  which one is player 1's and which player 2's" },
    { PR_SET, PS_DEBOUNCE,  "SWITCH DEBOUNCE" },
    { PR_SET, PS_RDEBOUNCE, "RELEASE DEBOUNCE" },
    { PR_NOTE, 0, "  a worn switch's chatter / a pedal springing back" },
    { PR_BACK, 0, "BACK" },
};

#define ROWS(t) ((int)(sizeof (t) / sizeof (t)[0]))

/* BENCHMARK & TROUBLESHOOT (bench.c, BENCHMARK-ROADMAP.md): a door per
 * tool, then the report. A tool changes nothing it does not put back. */
static const prow kBench[] = {
    { PR_TOOL, BENCH_INFO,   "SYSTEM INFO" },
    { PR_TOOL, BENCH_PACING, "FRAME PACING" },
    { PR_TOOL, BENCH_MOTION, "MOTION TESTS" },
    { PR_SET,  PS_PERF,      "PERFORMANCE OVERLAY" },
    { PR_SAVE, 0,          "SAVE REPORT" },
    { PR_NOTE, NOTE_REPORT, 0 },
    { PR_NOTE, 0, "  each tool: TEST leaves it, and puts back what it changed" },
    { PR_BACK, 0, "BACK" },
};

/* UPDATES (update.c): only a release has any (platform/common/ezupdate.h). */
static const prow kUpdates[] = {
    { PR_NOTE, NOTE_UPDATE, 0 },
    { PR_SET, PS_UPDATE, "CHECK AT LAUNCH" },
    { PR_UPDATE, 0,      "CHECK NOW, AND INSTALL" },
    { PR_UPDATE, 1,      "GO BACK TO THE VERSION BEFORE" },
    { PR_BACK, 0, "BACK" },
};

static struct {
    const char *title;
    const char *name;          /* EZ2_TEST_PAGE=port.<name> */
    const prow *rows;
    int         count;
} const kPages[P_COUNT] = {
    { "PORT SETTINGS   (not in the original)", "",  kHub, ROWS(kHub) },
    { "PORT SETTINGS - DISPLAY",          "display", kDisplay, ROWS(kDisplay) },
    { "PORT SETTINGS - SOUND",            "sound",   kSound, ROWS(kSound) },
    { "PORT SETTINGS - THEMES AND TEXT",  "themes",  kThemes, ROWS(kThemes) },
    { "PORT SETTINGS - INPUT",            "input",   kInput, ROWS(kInput) },
    { "BENCHMARK & TROUBLESHOOT",         "bench",   kBench, ROWS(kBench) },
    { "PORT SETTINGS - UPDATES",          "updates", kUpdates, ROWS(kUpdates) },
};

static ez2_menu g_menu[P_COUNT];
static choices  g_choices[P_COUNT][EZ2_MENU_ROWS];
static int      g_saved;           /* the file went out on the last step */

static int page_of(const ez2_menu *m)
{
    int p;

    for (p = 0; p < P_COUNT; p++)
        if (m == &g_menu[p])
            return p;
    return -1;
}

/* What the levelling has to work with, said where it is set. */
static void note_loudness(char *out, size_t n)
{
    char path[1100];
    int count = 0;

    if (ezp_loud_ini(path, sizeof path))
        count = ez2_loud_lib_sync(path);
    if (count > 0)
        snprintf(out, n, "  from the next song; %d charts and previews measured",
                 count);
    else
        snprintf(out, n, "  nothing measured yet: MEASURE LOUDNESS below");
}

/* Where SAVE REPORT wrote, or what it will do. */
static void note_report(char *out, size_t n)
{
    const char *p = bench_last_saved(), *slash;

    if (p && p[0]) {
        slash = strrchr(p, '/');
        snprintf(out, n, "  saved %s", slash ? slash + 1 : p);
    } else
        snprintf(out, n, "  every tool's last result in one file, in the settings folder");
}

/* One setting row, from what is in force. */
static void row_build(int p, int i)
{
    const prow *r = &kPages[p].rows[i];
    choices *c = &g_choices[p][i];
    const char *list[EZ2_MENU_CHOICES];
    int q;

    build(r->arg, c);
    for (q = 0; q < c->n; q++)
        list[q] = c->label[q];
    /* the row owns COPIES of its choice strings (ez2/testmenu.h); a row
     * rebuilt with fewer choices must not keep the old tail */
    g_menu[p].rows[i].choice_count = 0;
    ez2_menu_entry(&g_menu[p], i, r->label, list, c->n);
    g_menu[p].rows[i].value = c->at;
}

/* A page, built again from what is in force, the cursor on its BACK row -
 * every page of the cabinet's opens on its EXIT row, and these keep that. */
static ez2_menu *page_open(int p)
{
    ez2_menu *m = &g_menu[p];
    int i;

    ez2_menu_init(m, kPages[p].title);
    for (i = 0; i < kPages[p].count; i++) {
        const prow *r = &kPages[p].rows[i];

        if (r->kind == PR_SET) {
            row_build(p, i);
        } else if (r->kind == PR_NOTE) {
            char note[EZ2_MENU_TEXT];

            if (r->arg == NOTE_LOUDNESS)
                note_loudness(note, sizeof note);
            else if (r->arg == NOTE_REPORT)
                note_report(note, sizeof note);
            else if (r->arg == NOTE_UPDATE)
                update_note(note, sizeof note);
            ez2_menu_entry(m, i, r->arg ? note : r->label, 0, 0);
            ez2_menu_set_enabled(m, i, 0);     /* a caption, not a stop */
        } else {
            ez2_menu_entry(m, i, r->label, 0, 0);
        }
        /* faithful mode plays no theme (decision 2): NONE, and it stays */
        if (r->kind == PR_SET && r->arg == PS_THEME && ez2_faithful())
            ez2_menu_set_enabled(m, i, 0);
        if (p == P_UPDATES && r->kind != PR_BACK &&
            (!ezUpdateEnabled() || (r->kind == PR_UPDATE && r->arg && !ezUpdateKept())))
            ez2_menu_set_enabled(m, i, 0);
    }
    m->index = m->row_count - 1;
    return m;
}

ez2_menu *portmenu_open(void)
{
    g_saved = 0;
    return page_open(P_HUB);
}

int portmenu_owns(const ez2_menu *m)
{
    return page_of(m) >= 0;
}

ez2_menu *portmenu_page(const char *name)
{
    int p;

    for (p = 0; p < P_COUNT; p++)
        if (strcmp(kPages[p].name, name ? name : "") == 0)
            return page_open(p);
    return 0;
}

void portmenu_step(ez2_menu *m, int dir)
{
    int p = page_of(m), i, v;
    const prow *r;

    if (p < 0)
        return;
    i = m->index;
    r = &kPages[p].rows[i];
    if (r->kind != PR_SET || m->rows[i].choice_count <= 0)
        return;
    if (dir >= 0)
        ez2_menu_next_choice(m);
    else
        ez2_menu_prev_choice(m);
    v = g_choices[p][i].value[m->rows[i].value];
    apply(r->arg, v);
    /* AND THE ROW BELOW NOW MEANS SOMETHING ELSE: endpoint 1 and ASIO
     * driver 1 are different devices with the same id. */
    if (r->arg == PS_AUDIO) {
        int q;

        for (q = 0; q < kPages[p].count; q++)
            if (kPages[p].rows[q].kind == PR_SET &&
                kPages[p].rows[q].arg == PS_AUDIODEV)
                row_build(p, q);
    }
    if (g_cfg_path[0]) {
        ez2_vfs_makedirs(g_cfg_path);
        g_saved = ez2_portcfg_save(g_cfg_path, &g_cfg_saved);
    }
}

ez2_menu *portmenu_enter(ez2_menu *m)
{
    int p = page_of(m);
    const prow *r;

    if (p < 0)
        return m;
    r = &kPages[p].rows[m->index];
    switch (r->kind) {
    case PR_PAGE:
        return page_open(r->arg);
    case PR_KEYMAP:
        run_keymap_page(0, 0);
        return m;
    case PR_READERS:
        cards_setup_page(0, 0);
        return m;
    case PR_TOOL:
        bench_run(r->arg, 0, 0);
        return m;
    case PR_MASTER: {
        int at = m->index;

        run_master_page(0, 0);          /* it sets the volume too */
        m = page_open(p);
        m->index = at;
        return m;
    }
    case PR_MEASURE: {
        /* the page again, for its count of what is measured */
        int at = m->index;

        run_loudness_measure(0, 0);
        m = page_open(p);
        m->index = at;
        return m;
    }
    case PR_UPDATE: {
        int at = m->index;

        run_update(r->arg, 0, 0);
        m = page_open(p);
        m->index = at;
        return m;
    }
    case PR_SAVE: {
        /* the page again, for its caption, the cursor where it was */
        int at = m->index;

        bench_save_report(0, 0);
        m = page_open(p);
        m->index = at;
        return m;
    }
    case PR_BACK:
        if (p == P_HUB)
            return 0;                          /* to the test menu */
        page_open(P_HUB);
        /* back on the hub, on the row of the page just left */
        g_menu[P_HUB].index = p - 1;
        return &g_menu[P_HUB];
    default:
        return m;
    }
}

/* Where the settings go, said on the pages that write them - a setting whose
 * file nobody can find is a setting nobody trusts. Shortened at the home
 * directory and, if still too long, at the front: the tail of a path is the
 * part that identifies it. */
void portmenu_footer(const ez2_menu *m)
{
    const char *home = getenv("HOME");
    char shown[96], note[128];
    size_t hn = home ? strlen(home) : 0;

    if (page_of(m) < 0 || !g_cfg_path[0])
        return;
    if (hn && strncmp(g_cfg_path, home, hn) == 0)
        snprintf(shown, sizeof shown, "~%s", g_cfg_path + hn);
    else
        snprintf(shown, sizeof shown, "%s", g_cfg_path);
    if (strlen(shown) > 52) {
        char cut[96];

        snprintf(cut, sizeof cut, "...%s", shown + strlen(shown) - 49);
        snprintf(shown, sizeof shown, "%s", cut);
    }
    snprintf(note, sizeof note, "%s %s", g_saved ? "saved to" : "settings:", shown);
    ezDrawText(32, SCREEN_H - 64, note, g_saved ? 0xff40ff80 : 0xff707070);
}
