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
 * The pictures every mode's select and result share are few (150 megabytes
 * with the HD pack): the first screen asks for them all and they stay.
 *
 * Nothing waits for any of it: what is not ready is loaded as it always was.
 * NOR DOES THE ASKING: finding the files and letting the last screens' pictures
 * go is two milliseconds with everything in memory, and a disk's seeks without.
 * The screen writes down what it wants; the thread does the rest, the wait for
 * the thread before it included.
 * Off with the prefetch (a counted run, --fast, EZ2_PREFETCH=0). */
#include "ez2play.h"
#include "warmlist.h"
#include "../../ez2/thread.h"
#include "../../ez2/soundpack.h"
#include "../../ez2/usersongs.h"
#include "../../ez2/util.h"

#include <dirent.h>
#include <sys/stat.h>

#define WARM_FILES 1500
#define WARM_ART   600
#define WARM_FILE_MAX (64L << 20)       /* a movie longer than this streams */

typedef struct WarmJob {
    struct WarmJob *prev;               /* told to stop; this one's thread joins it */
    ez2_thread   th;
    int          stop;                  /* under g_warm.mu */
    char       **file;                  /* what to read, */
    char        *ref;                   /* and by each: a name still to find? */
    int          n;
    char        *root;                  /* where those are looked for */
    char        *art;                   /* the pictures, 128 bytes a name */
    int          art_n;
} WarmJob;

static struct {
    int          on, kept;              /* kept: warm_keep has asked */
    ez2_mutex    mu;                    /* every job's `stop` */
    WarmJob     *job;                   /* the last one started */
} g_warm;

static int warm_stopped(const WarmJob *j)
{
    int s;

    ez2_mutex_lock(&g_warm.mu);
    s = j->stop;
    ez2_mutex_unlock(&g_warm.mu);
    return s;
}

/* A file read, or a folder's files and its folders'. 0 when told to stop. */
static int warm_read(const WarmJob *j, const char *path, int depth)
{
    static char buf[1 << 18];           /* one thread at a time */
    long got = 0;
    size_t n;
    DIR *d;
    FILE *f;

    if (warm_stopped(j))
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
            go = warm_read(j, at, ext ? 0 : depth - 1);
        }
        closedir(d);
        return go;
    }
    f = fopen(path, "rb");
    if (!f)
        return 1;
    while (got < WARM_FILE_MAX && (n = fread(buf, 1, sizeof buf, f)) > 0) {
        got += (long)n;
        if (warm_stopped(j))
            break;
    }
    fclose(f);
    return 1;
}

static void warm_free(WarmJob *j)
{
    int i;

    for (i = 0; i < j->n; i++)
        free(j->file[i]);
    free(j->file);
    free(j->ref);
    free(j->root);
    free(j->art);
    free(j);
}

/* A game file, and the pack's movie beside it. 0 when told to stop. */
static int warm_ref(const WarmJob *j, const char *ref)
{
    char at[2048], movie[1100];

    if (!ez2_vfs_resolve(j->root, ref, at, sizeof at))
        return !warm_stopped(j);
    /* the pack's movie stands in for a .spv, and joins a .str */
    if (ezPathHdVideo(at, movie, 1024)) {
        if (!warm_read(j, movie, 0))
            return 0;
        if (ez2_ci_equal(at + strlen(at) - 4, ".spv"))
            return 1;
    }
    return warm_read(j, at, 0);
}

static int warm_names(char *art, int n, const char *const *list, const char *mode_name);

/* The menus' pictures for every mode, for good. */
static void warm_keep(void)
{
    enum { MAX = 1200 };
    char *art = (char *)malloc((size_t)MAX * 128);
    const char **path = (const char **)malloc(MAX * sizeof *path);
    int n = 0, m, i, k, u;

    for (m = 0; art && path && m < 12; m++) {
        const char *name = ez2_mode_name((ez2_mode)m);

        if (!name || m == EZ2_MODE_CV2)
            continue;
        if (n + 500 > MAX)
            break;
        i = n;
        n = warm_names(art, n, kModeArt, name);
        n = warm_names(art, n, kSelectArt, name);
        n = warm_names(art, n, kResultArt, name);
        for (u = i; i < n; i++) {               /* most are every mode's */
            for (k = 0; k < u; k++)
                if (strcmp(art + (size_t)k * 128, art + (size_t)i * 128) == 0)
                    break;
            if (k == u)
                memmove(art + (size_t)u++ * 128, art + (size_t)i * 128, 128);
        }
        n = u;
    }
    if (art && path) {
        for (i = 0; i < n; i++)
            path[i] = art + (size_t)i * 128;
        ezTexturePrefetchKeep(path, n);
    }
    free(path);
    free(art);
}

static int warm_run(void *arg)
{
    WarmJob *j = (WarmJob *)arg;
    const char *path[WARM_ART + 16];
    int i;

    if (j->prev) {
        ez2_thread_join(&j->prev->th);
        warm_free(j->prev);
        j->prev = 0;
    }
    for (i = 0; i < j->art_n; i++)
        path[i] = j->art + (size_t)i * 128;
    if (j->art_n && !warm_stopped(j)) {
        if (!g_warm.kept) {             /* one of these threads runs at a time */
            g_warm.kept = 1;
            warm_keep();
        }
        ezTexturePrefetch(path, j->art_n);
    }
    for (i = 0; i < j->n; i++)
        if (!(j->ref[i] ? warm_ref(j, j->file[i]) : warm_read(j, j->file[i], 6)))
            break;
    return 0;
}

static void warm_tell(WarmJob *j)
{
    ez2_mutex_lock(&g_warm.mu);
    j->stop = 1;
    ez2_mutex_unlock(&g_warm.mu);
}

/* The reading ends at the block it is on, and this waits for that. */
void warm_stop(void)
{
    if (!g_warm.job)
        return;
    warm_tell(g_warm.job);
    ez2_thread_join(&g_warm.job->th);   /* which has joined those before it */
    warm_free(g_warm.job);
    g_warm.job = 0;
}

void warm_on(int on)
{
    if (on && !g_warm.on) {
        g_warm.on = ez2_mutex_init(&g_warm.mu) == 0;
        if (g_warm.on)
            ez2_before_change_set(EZ2_READER_FILES, warm_stop);
    } else if (!on && g_warm.on) {
        warm_stop();
        ez2_before_change_set(EZ2_READER_FILES, 0);
        ez2_mutex_free(&g_warm.mu);
        g_warm.on = g_warm.kept = 0;
    }
}

int warm_is_on(void)
{
    return g_warm.on;
}

static WarmJob *warm_begin(const char *root)
{
    WarmJob *j = g_warm.on ? (WarmJob *)calloc(1, sizeof *j) : 0;

    if (!j)
        return 0;
    j->file = (char **)calloc(WARM_FILES, sizeof *j->file);
    j->ref = (char *)calloc(WARM_FILES, 1);
    j->root = strdup(root ? root : "");
    if (!j->file || !j->ref || !j->root) {
        warm_free(j);
        return 0;
    }
    return j;
}

static void warm_add(WarmJob *j, const char *name, int ref)
{
    if (j->n < WARM_FILES && (j->file[j->n] = strdup(name)) != 0)
        j->ref[j->n++] = (char)ref;
}

/* In the place of the one before, which stops. */
static void warm_go(WarmJob *j)
{
    j->prev = g_warm.job;
    if (j->prev)
        warm_tell(j->prev);
    if (ez2_thread_start(&j->th, warm_run, j) == 0) {
        g_warm.job = j;
        return;
    }
    j->prev = 0;
    warm_stop();
    warm_free(j);
}

static void warm_refs(WarmJob *j, const char *const *ref)
{
    for (; *ref; ref++)
        warm_add(j, *ref, 1);
}

/* `list`'s names for a mode (0: those of no mode alone) into `art` from the
 * `n`th, WARM_ART more at most. Returns how many there are now. */
static int warm_names(char *art, int n, const char *const *list, const char *mode_name)
{
    int m = mode_name ? (int)ez2_mode_from_name(mode_name) : -1, end = n + WARM_ART;

    for (; list && *list && n < end; list++) {
        char *at = art + (size_t)n * 128;
        int len = snprintf(at, 128, "system/");

        if (strstr(*list, "%02d")) {
            if (m < 0 || m >= 12)
                continue;
            snprintf(at + len, 128 - (size_t)len, *list, m + 1);
        } else if (strstr(*list, "%s")) {
            if (m < 0)
                continue;
            snprintf(at + len, 128 - (size_t)len, *list, mode_name);
        } else {
            snprintf(at + len, 128 - (size_t)len, "%s", *list);
        }
        n++;
    }
    return n;
}

/* The pictures of `list`, `first` (may be 0) before them. */
static void warm_art(WarmJob *j, const char *const *first, const char *const *list,
                     const char *mode_name)
{
    /* `first`, the plates, is a few names: room for them past the list's */
    j->art = (char *)malloc((size_t)(WARM_ART + 16) * 128);
    if (!j->art)
        return;
    j->art_n = warm_names(j->art, 0, first, mode_name);
    j->art_n = warm_names(j->art, j->art_n, list, mode_name);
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

    WarmJob *j = warm_begin(root);

    if (!j)
        return;
    warm_refs(j, files);
    warm_art(j, 0, kModeArt, 0);
    warm_go(j);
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
    /* ...and with two players the option layers with their own keys on them */
    static const char *const plate2[] = {
        "modeselect/VF_ModeInout/modetext%02d.abm",
        "modeselect/VF_ModeInout/modetext%02d_m.abm",
        "SongSelect/Effector/p_effectpop.bmp#p1",
        "SongSelect/Effector/p_effectpop.bmp#p2",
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

    WarmJob *j;

    if (mode_name && ez2_mode_from_name(mode_name) == EZ2_MODE_CV2)
        return;                         /* CV2's screen shares none of it */
    j = warm_begin(root);
    if (!j)
        return;
    warm_refs(j, files);
    warm_art(j, g_p2_join && mode_name && ez2_mode_from_name(mode_name) != EZ2_MODE_CATCH &&
                ez2_mode_from_name(mode_name) != EZ2_MODE_RUBY ? plate2 : plate, kSelectArt, mode_name);
    warm_go(j);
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
    WarmJob *j = warm_begin(root);

    base[0] = root;
    base[1] = ezHdPack();
    if (!j)
        return;
    for (i = 0; dirs[i]; i++)
        for (b = 0; b < 2; b++) {
            char ref[128], at[2048];

            snprintf(ref, sizeof ref, dirs[i], mode_name);
            if (base[b] && base[b][0] && ez2_vfs_resolve(base[b], ref, at, sizeof at))
                warm_add(j, at, 0);
        }
    warm_go(j);
}

/* A picture of one song's own: the player's folder's, else the game's. */
static void warm_song_art(WarmJob *j, const char *song, const char *kind, const char *dir)
{
    char at[2048];

    if (!j->art || j->art_n >= WARM_ART)
        return;
    if (!(strcmp(kind, "Songname") == 0 ? user_title_art(song, at, sizeof at)
                                        : ez2_usersongs_asset(song, kind, at, sizeof at)))
        snprintf(at, sizeof at, "system/%s/%s.abm", dir, song);
    if (strlen(at) < 128)
        strcpy(j->art + (size_t)j->art_n++ * 128, at);
}

/* The result, asked by the stage once its song plays. */
void warm_result(const char *root, const char *mode_name, const char *song, int level)
{
    static const char *const files[] = {
        "system/result/Result_Panel.str",
        "system/result/result_1p.str",
        "system/result/Allcombo.str",
        "system/title/Common/ver.str",
        "system/title/Common/ver_over.str",
        "system/result/1psongrank.str",
        "system/result/Result_eff.str",
        "system/result/NextStage.ssf",
        "system/RSname/RSongDraw.str",
        "system/result/Stage/Result_Stage.str",
        "system/result/bg.str",
        "system/result/rank.ssf",
        "system/result/result_bgm.ssf",
        "system/result/BG/Result_bg.spv",
        0
    };

    const int m = (int)ez2_mode_from_name(mode_name);
    WarmJob *j;
    char art[256];

    if (m == EZ2_MODE_CV2)
        return;
    snprintf(art, sizeof art, "%s", song);
    if (m >= EZ2_MODE_5RADIO && m <= EZ2_MODE_14RADIO)
        strip_variant(art);             /* as the result does */
    j = warm_begin(root);
    if (!j)
        return;
    warm_refs(j, files);
    warm_art(j, 0, kResultArt, mode_name);
    warm_song_art(j, art, "Songname", "SongName");
    warm_song_art(j, art, "Disc", "resultdisc");
    if (level >= 0 && level < 100 && j->art && j->art_n < WARM_ART)
        snprintf(j->art + (size_t)j->art_n++ * 128, 128, "system/result/Lvfont/LV%02d.abm", level);
    warm_go(j);
}

/* The samples beside a chart, asked when it is picked: a thousand small
 * files, which a hard disk reads in the time the song's picture is up. */
void warm_song(const char *chart_path)
{
    char dir[2048], at[2400];
    const char *slash = strrchr(chart_path, '/');
    struct dirent *e;
    WarmJob *j;
    DIR *d;

    if (!g_warm.on || !slash || slash == chart_path)
        return;
    snprintf(dir, sizeof dir, "%.*s", (int)(slash - chart_path), chart_path);
    d = opendir(dir);
    if (!d)
        return;
    j = warm_begin(0);
    if (!j) {
        closedir(d);
        return;
    }
    while ((e = readdir(d)) != 0) {
        const char *ext = strrchr(e->d_name, '.');

        if (!ext || !(ez2_ci_equal(ext, ".ssf") || ez2_ci_equal(ext, ".ez") ||
                      ez2_ci_equal(ext, ".ezi") || ez2_ci_equal(e->d_name, EZ2_SOUNDPACK_FILE)))
            continue;
        snprintf(at, sizeof at, "%s/%s", dir, e->d_name);
        warm_add(j, at, 0);
    }
    closedir(d);
    warm_go(j);
}
