/* ez2play/warm.c - the next screen, made ready while this one is up.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * A screen used to read and decode everything it shows between two frames:
 * half a second and more with the HD pack, several on a cold hard disk. The
 * screen before it has seconds to spare, so it asks here for the next one's:
 *
 *   the pictures  through the texture prefetch (platform.h), which leaves
 *                 ezTextureLoad the upload alone;
 *   the files     - movies, clips, sounds, a song's samples - read once and
 *                 thrown away on a thread, so the disk's part is over and the
 *                 system's file cache answers.
 *
 * Nothing waits for any of it: what is not ready is loaded as it always was.
 * Off with the prefetch (a counted run, --fast, EZ2_PREFETCH=0). */
#include "ez2play.h"
#include "warmlist.h"
#include "../../ez2/thread.h"
#include "../../ez2/util.h"

#include <dirent.h>
#include <sys/stat.h>

#define WARM_FILES 1500
#define WARM_ART   600
#define WARM_FILE_MAX (64L << 20)       /* a movie longer than this streams */

static struct {
    int          on, started, stop;
    ez2_thread   th;
    ez2_mutex    mu;                    /* `stop` */
    char       **file;
    int          n;
} g_warm;

static int warm_stopped(void)
{
    int s;

    ez2_mutex_lock(&g_warm.mu);
    s = g_warm.stop;
    ez2_mutex_unlock(&g_warm.mu);
    return s;
}

/* A file read, or a folder's files and its folders'. 0 when told to stop. */
static int warm_read(const char *path, int depth)
{
    static char buf[1 << 18];           /* one thread at a time */
    long got = 0;
    size_t n;
    DIR *d;
    FILE *f;

    if (warm_stopped())
        return 0;
    d = depth > 0 ? opendir(path) : 0;
    if (d) {
        struct dirent *e;
        char at[2400];
        int go = 1;

        while (go && (e = readdir(d)) != 0) {
            const char *ext = strrchr(e->d_name, '.');

            if (e->d_name[0] == '.')
                continue;
            snprintf(at, sizeof at, "%s/%s", path, e->d_name);
            go = warm_read(at, ext ? 0 : depth - 1);
        }
        closedir(d);
        return go;
    }
    f = fopen(path, "rb");
    if (!f)
        return 1;
    while (got < WARM_FILE_MAX && (n = fread(buf, 1, sizeof buf, f)) > 0) {
        got += (long)n;
        if (warm_stopped())
            break;
    }
    fclose(f);
    return 1;
}

static int warm_run(void *arg)
{
    int i;

    (void)arg;
    for (i = 0; i < g_warm.n; i++)
        if (!warm_read(g_warm.file[i], 6))
            break;
    return 0;
}

/* The reading ends at the block it is on. */
void warm_stop(void)
{
    int i;

    if (!g_warm.started)
        return;
    ez2_mutex_lock(&g_warm.mu);
    g_warm.stop = 1;
    ez2_mutex_unlock(&g_warm.mu);
    ez2_thread_join(&g_warm.th);
    g_warm.started = 0;
    for (i = 0; i < g_warm.n; i++)
        free(g_warm.file[i]);
    free(g_warm.file);
    g_warm.file = 0;
    g_warm.n = 0;
}

void warm_on(int on)
{
    if (on && !g_warm.on) {
        g_warm.on = ez2_mutex_init(&g_warm.mu) == 0;
    } else if (!on && g_warm.on) {
        warm_stop();
        ez2_mutex_free(&g_warm.mu);
        g_warm.on = 0;
    }
}

static int warm_begin(void)
{
    if (!g_warm.on)
        return 0;
    warm_stop();
    g_warm.file = (char **)calloc(WARM_FILES, sizeof *g_warm.file);
    return g_warm.file != 0;
}

static void warm_file(const char *path)
{
    if (g_warm.n < WARM_FILES && (g_warm.file[g_warm.n] = strdup(path)) != 0)
        g_warm.n++;
}

/* A game file, and the pack's movie beside it. */
static void warm_ref(const char *root, const char *ref)
{
    char at[2048], movie[1100];

    if (!ez2_vfs_resolve(root, ref, at, sizeof at))
        return;
    /* the pack's movie stands in for a .spv, and joins a .str */
    if (ezPathHdVideo(at, movie, 1024)) {
        warm_file(movie);
        if (ez2_ci_equal(at + strlen(at) - 4, ".spv"))
            return;
    }
    warm_file(at);
}

static void warm_go(void)
{
    g_warm.stop = 0;
    g_warm.started = ez2_thread_start(&g_warm.th, warm_run, 0) == 0;
}

static void warm_refs(const char *root, const char *const *ref)
{
    if (!warm_begin())
        return;
    for (; *ref; ref++)
        warm_ref(root, *ref);
    warm_go();
}

/* The pictures of `list`, `first` (may be 0) before them. */
static void warm_art(const char *const *first, const char *const *list, const char *mode_name)
{
    int m = mode_name ? (int)ez2_mode_from_name(mode_name) : -1, n = 0, k;
    char *buf = (char *)malloc((size_t)WARM_ART * 128);
    const char *path[WARM_ART];

    for (k = 0; buf && k < 2; k++) {
        const char *const *p = k ? list : first;

        for (; p && *p && n < WARM_ART; p++) {
            char *at = buf + (size_t)n * 128;
            int len = snprintf(at, 128, "system/");

            if (strstr(*p, "%02d")) {
                if (m < 0 || m >= 12)
                    continue;
                snprintf(at + len, 128 - (size_t)len, *p, m + 1);
            } else if (strstr(*p, "%s")) {
                if (m < 0)
                    continue;
                snprintf(at + len, 128 - (size_t)len, *p, mode_name);
            } else {
                snprintf(at + len, 128 - (size_t)len, "%s", *p);
            }
            path[n++] = at;
        }
    }
    if (n)
        ezTexturePrefetch(path, n);
    free(buf);
}

/* The mode select, asked by the title. */
void warm_mode_select(const char *root)
{
    static const char *const files[] = {
        "system/title/Title_Outro/Intro.str",
        "system/modeselect/bg/Modeselect_BG.spv",
        "system/modeselect/Modeselect_BGM.ssf",
        "system/modeselect/VF_ModeInout/Mode_Intro.str",
        "system/modeselect/ModeIntro.ssf",
        0
    };

    if (!g_warm.on)
        return;
    warm_refs(root, files);
    warm_art(0, kModeArt, 0);
}

/* The song select and the mode's plate that leads there: asked by the mode
 * select (no mode yet), again when one is confirmed, and by the result. */
void warm_song_select(const char *root, const char *mode_name)
{
    static const char *const plate[] = {
        "modeselect/VF_ModeInout/modetext%02d.abm",
        "modeselect/VF_ModeInout/modetext%02d_m.abm",
        0
    };
    static const char *const files[] = {
        "system/modeselect/VF_ModeInout/Mode_Intro.str",
        "system/modeselect/ModeIntro.ssf",
        "system/modeselect/VF_ModeInout/Mode_Outro.str",
        "system/modeselect/modeoutro.ssf",
        "system/SongSelect/bg/default/songselect_bg.str",
        "system/SongSelect/VF/songselect_layout.str",
        "system/SongSelect/select2.ssf",
        "system/SongSelect/Decide.ssf",
        "system/SongSelect/LevelChange.ssf",
        "system/SongSelect/NoLevelChange.ssf",
        "system/SongSelect/EffectTab.ssf",
        "system/SongSelect/EffectSound.ssf",
        "system/SongSelect/SkinChange.ssf",
        0
    };

    if (!g_warm.on || (mode_name && ez2_mode_from_name(mode_name) == EZ2_MODE_CV2))
        return;                         /* CV2's screen shares none of it */
    warm_refs(root, files);
    warm_art(plate, kSelectArt, mode_name);
}

/* The stage's panel, asked by the song select, which is up for longer than any
 * other screen: the mode's own folder, the game's and the pack's. */
void warm_stage(const char *root, const char *mode_name)
{
    static const char *const dirs[] = {
        /* what every stage of the mode opens, then the skins one of which it does */
        "system/%s/panel/system", "system/InGameEffector", "system/BattleMode",
        "system/%s/panel", 0
    };
    const char *base[2];
    int b, i;

    base[0] = root;
    base[1] = ezHdPack();
    if (!warm_begin())
        return;
    for (i = 0; dirs[i]; i++)
        for (b = 0; b < 2; b++) {
            char ref[128], at[2048];

            snprintf(ref, sizeof ref, dirs[i], mode_name);
            if (base[b] && base[b][0] && ez2_vfs_resolve(base[b], ref, at, sizeof at))
                warm_file(at);
        }
    warm_go();
}

/* The result, asked by the stage once its song plays. */
void warm_result(const char *root, const char *mode_name)
{
    static const char *const files[] = {
        "system/result/BG/Result_bg.spv",
        "system/result/result_bgm.ssf",
        "system/result/rank.ssf",
        0
    };

    if (!g_warm.on || ez2_mode_from_name(mode_name) == EZ2_MODE_CV2)
        return;
    warm_refs(root, files);
    warm_art(0, kResultArt, mode_name);
}

/* The samples beside a chart, asked when it is picked: a thousand small
 * files, which a hard disk reads in the time the song's picture is up. */
void warm_song(const char *chart_path)
{
    char dir[2048], at[2400];
    const char *slash = strrchr(chart_path, '/');
    struct dirent *e;
    DIR *d;

    if (!g_warm.on || !slash || slash == chart_path)
        return;
    snprintf(dir, sizeof dir, "%.*s", (int)(slash - chart_path), chart_path);
    d = opendir(dir);
    if (!d || !warm_begin()) {
        if (d)
            closedir(d);
        return;
    }
    while ((e = readdir(d)) != 0) {
        const char *ext = strrchr(e->d_name, '.');

        if (!ext || !(ez2_ci_equal(ext, ".ssf") || ez2_ci_equal(ext, ".ez") ||
                      ez2_ci_equal(ext, ".ezi")))
            continue;
        snprintf(at, sizeof at, "%s/%s", dir, e->d_name);
        warm_file(at);
    }
    closedir(d);
    warm_go();
}
