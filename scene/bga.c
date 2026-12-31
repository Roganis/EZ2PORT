/* The background animation. See bga.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "bga.h"

#include "bm3bga.h"
#include "../ez2/bm3.h"

#include "../ez2/scr.h"
#include "../ez2/str.h"
#include "../ez2/strplay.h"
#include "../ez2/vfs.h"
#include "../ez2/file.h"
#include "../ez2/scenetrace.h"
#include "../ez2/picbga.h"
#include "../ez2/util.h"
#include "../ez2/theme.h"
#include "../platform/platform.h"
#include "../platform/common/ezinspect.h"
#ifdef EZ2_HAVE_VIDEO
#include "../media/video.h"
#include "../media/movie.h"
#include "../media/videoplay.h"
#include "../media/image.h"
#endif

#ifdef EZ2_SCENE_THREADS
#include <SDL3/SDL.h>
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A LAYER'S TEXTURE LIST IS AS LONG AS THE CLIP SAYS. This was a fixed 64
 * and the library goes to 551 - system\title\titleloop\Title.str alone
 * carries 150 cells per layer, so the attract screen's animation ran off
 * the end of the array and every cell past 63 drew nothing. */
typedef struct {
    EzTexture **tex;
    /* WHERE IN ITS FILE EACH CELL IS, normalised: {u, v, width, height}, and
     * {0,0,1,1} for a cell that is the whole file. A VCMF texture entry
     * carries a source rect (ez2/str.h) and the ten layers of the DJMAX
     * common background all name `pannel.png`, each taking a different piece
     * of that one sheet. It is folded in here rather than at the draw because
     * this is where the texture's pixel size is known; ezDrawQuad's own
     * half-texel clamp then follows the piece, so a frame's corner cannot
     * bleed its neighbour on the sheet. */
    float     (*cell_uv)[4];
    unsigned char *lent; /* 1 = the slot's texture is the caller's, not freed here */
    /* 1 = load_cell has asked for this cell already, found or not - one per
     * clip texture (texture_count, not cap). */
    unsigned char *tried;
    int         count;   /* how many slots are filled */
    int         cap;     /* how many the array holds */
} LayerTex;

/* One section's loaded clip. `event` is the index into the scene's event list
 * that this was loaded for; -1 means nothing is loaded.
 *
 * THE PLAYER IS STATEFUL, BECAUSE THE ENGINE'S IS - ez2/strplay.h holds
 * the tween (Obj402860's tick @0x403940 transcribed) and the reasons; this
 * file only turns the blit a row wants into a draw. */
/* THE SCENE'S PICTURES, ONCE EACH (PERF-REVIEW.md P8). A .scr names the
 * same clip, and the same textures, in record after record - 5fellhound3
 * loads 4499 textures for 132 files - and each record's section loaded its
 * own copy: a stage load four times longer than it needs, a gigabyte of
 * textures on the heaviest scenes, and a whole section's frees on the frame
 * a record ended. The scene keeps one texture per resolved file here, its
 * sections borrow them (`lent`), and they go when the scene closes. A bare
 * clip (ez2_bga_clip) has no table and owns its textures as before. */
typedef struct {
    char      *path;                /* 0 = empty slot */
    EzTexture *tex;                 /* 0 = asked for and not there */
    int        alias;               /* `path` is a name as a clip spells it
                                     * (cell_key), `tex` another slot's */
} SharedTex;

typedef struct {
    SharedTex *slot;
    int        cap, count;
} TexTable;

typedef struct ClipMovie ClipMovie;

#ifdef EZ2_HAVE_VIDEO
/* One file of a background of pictures. A .bmp cannot carry transparency, so
 * over the base its black is the see-through colour, BMS's own rule: the same
 * file may be wanted both ways. */
typedef struct {
    EzTexture *tex[2];              /* as it is; with its black cut out */
    ez2_videoplay *vid;                 /* or a movie */
    EzTexture *vidtex;
    double     start;               /* the song time its 0 is at, or < 0 */
    /* between the reader and the upload (pics_read, pics_take) */
    unsigned char *px[2];
    int        w[2], h[2];
} PicFile;

typedef struct {
    ez2_picbga list;
    PicFile   *file;                /* one per list.pic */
    int        missed;              /* a miss since the last draw */
    double     miss_at;             /* when the last one was, or < 0 */
    char       dir[1024];
    int        by;                  /* every picture this many times smaller */
    EzTexture *base;                /* what the base showed last */
    /* THE FILES ARE READ ON THREADS, in the order the song shows them. Three
     * hundred small files are three hundred seeks on a hard disk: seconds,
     * on the loading screen, for pictures most of which are a minute away. */
    unsigned char *use;             /* per file: 1 as it is, 2 over the base */
    int       *order, norder, taken;
#ifdef EZ2_SCENE_THREADS
    SDL_Thread   *reader[2];
    SDL_AtomicInt next, cancel;
    SDL_AtomicInt *ready;           /* per place in `order` */
#endif
} PicBga;
#endif

typedef struct {
    int             event;
    ez2_str         clip;
    LayerTex       *layers;
    ez2_str_player  play;
    TexTable       *share;          /* the scene's, or 0 (a bare clip) */
    /* rows [movie_row, movie_end) are a movie's (clip_movie_open): their cells
     * are never loaded; movie_end 0 = none. Movie_frame: the clip's frame */
    ClipMovie *movie;
    int      movie_row, movie_end, movie_frame;
} Section;

struct ez2_bga {
    int      have_scene;
    /* A beatmania III scene: a bytecode program over sprite pages, nothing
     * like a .scr. It owns its own reader, VM and renderer (bm3bga.h). */
    ez2_bm3_scene *bm3;
    /* AND THE ONE AFTER IT. A beatmania III song replaces its background at
     * scheduled measures (bga.h), and a scene costs a hundred milliseconds or
     * more to open, so the next is opened the moment the current one starts
     * and its pages are stepped in one per frame. By the time the measure
     * arrives the swap is a pointer. */
    ez2_bm3_scene *bm3_next;
    struct { double at; char path[1024]; } *bm3_chg;
    int      bm3_nchg, bm3_chg_cap, bm3_chg_at;
    int      bm3_trace;
    double   bm3_bar_seconds;
    double  *bm3_bars;          /* the song's bar lines (ez2_bga_set_bar_times) */
    int      bm3_nbars;
    ez2_scr  scr;
    char     dir[1024];          /* where the clips live - beside the .scr */
    /* AN OVERRIDE FOLDER SEARCHED BEFORE `dir` FOR A TEXTURE, and nothing
     * else. It exists for the shared fallback scene (ez2_bga_set_texture_dir):
     * `Song\Common\<mode>\BG_Base.vce` is ONE clip standing in for every
     * song that has no BGA of its own, and the original personalises it by
     * loading `Song\%s\MiniEyeCatch` over the clip's `Dummy.png` placeholder
     * (the fallback loader @0x401ae7 names both). A per-song folder searched
     * first is that substitution, with no per-song copy of the scene. */
    char     over[1024];
    Section  sec[EZ2_SCR_SECTIONS];
    /* THE NEXT RECORD, LOADING AHEAD OF ITS TIME. A record switch used to
     * read the clip and every one of its textures in the frame it arrived,
     * and with an HD pack - four times the texels, 32-bit - that is tens
     * of milliseconds: a visible hitch at every cut (the owner,
     * 2026-09-05). Each section's next .str record is opened up to
     * PREFETCH_TICKS early and its textures loaded ONE PER FRAME; when the
     * record arrives the slot is handed over, finished synchronously only
     * if the lead was too short. */
    Section  pre[EZ2_SCR_SECTIONS];
    /* THE WHOLE SCENE, LOADED BEFORE THE STAGE. The prefetch above is one
     * texture a frame with a two-second lead, which is enough on a machine
     * where a texture costs a few milliseconds and not on the cabinet,
     * where the same loads - a disk seek, an .abm decode, an upload on a
     * slower GPU - made "micro freezes at every scene change" (the owner,
     * 2026-09-05, Dance Machine). The original never streams: its .scr
     * parser (BackGround::m41b680, ../../src/bgparse.cpp) loads every
     * record's clip through m402de0 as it parses, at stage load. So
     * ez2_bga_preload does the same - every .str record's clip and every
     * texture, indexed by event, handed over as the records arrive. The
     * prefetch remains for a caller that does not preload (ez2bga). */
    Section *cache;
    int      cache_n;
    TexTable textures;               /* the sections' pictures, once each */
    /* A record whose clip would not open, by event: asked for once, not on
     * every frame of its window (PERF-REVIEW.md P13). */
    unsigned char *failed;
    int      drawn, missing, decorations;
    unsigned last_tick;
    /* THE 1st FORMAT'S JUDGEMENT SWAP (ez2_bga_judge): the frame each
     * section's clip was last restarted from, and the debounce's last
     * swap (f10353c). */
    unsigned restart[EZ2_SCR_SECTIONS];
    unsigned judge_at;
#ifdef EZ2_HAVE_VIDEO
    ez2_videoplay *vid;
    EzTexture *vidtex;
    double     vid_start;        /* song seconds at which the movie's 0 is */
    PicBga    *pics;             /* a background of pictures, alone */
#endif
};

#ifdef EZ2_HAVE_VIDEO
/* THE HD PACK STANDS IN FOR A MOVIE THE WAY IT STANDS IN FOR A TEXTURE, and
 * every path that plays one goes through here so it does. The pack's copy is
 * the same relative path with `.mp4` (ezPathHdVideo); when it has none, or
 * when it fails to open, the game's own `.spv` plays and nothing else
 * changes. The frame is stretched to 640x480 with normalised UVs either way,
 * so the pack's size does not have to be the original's. */
static int open_video(const char *path, ez2_video **v)
{
    char hd[1024];

    if (ezPathHdVideo(path, hd, (int)sizeof hd) &&
        ez2_video_open_ahead(hd, v) == EZ2_VIDEO_OK)
        return EZ2_VIDEO_OK;
    return ez2_video_open_ahead(path, v);
}

/* A song's movies decode on a thread of their own (media/videoplay.h). */
static int g_ahead;

static ez2_videoplay *open_play(const char *path)
{
    ez2_video *v = 0;

    return open_video(path, &v) == EZ2_VIDEO_OK ? ez2_videoplay_open(v, g_ahead) : 0;
}

const char *ez2_bga_video_source(const char *path, char *buf, int bufSize)
{
    ez2_video *v = 0;

    if (path && buf && bufSize > 0 && ezPathHdVideo(path, buf, bufSize) &&
        ez2_video_open(buf, &v) == EZ2_VIDEO_OK) {
        ez2_video_close(v);
        return buf;
    }
    return path;
}
#else
const char *ez2_bga_video_source(const char *path, char *buf, int bufSize)
{
    (void)buf; (void)bufSize;   /* no decoder, so nothing can stand in */
    return path;
}
#endif

int ez2_bga_open_movie(const char *path, double start_seconds, ez2_bga **out)
{
#ifdef EZ2_HAVE_VIDEO
    ez2_videoplay *v;
    ez2_bga *b;
    int i;

    if (path == 0 || out == 0)
        return EZ2_BGA_ERR_ARG;
    *out = 0;
    if ((v = open_play(path)) == 0)
        return EZ2_BGA_ABSENT;
    b = (ez2_bga *)calloc(1, sizeof *b);
    if (b == 0) { ez2_videoplay_close(v); return EZ2_BGA_ERR_MEM; }
    for (i = 0; i < EZ2_SCR_SECTIONS; i++)
        b->sec[i].event = b->pre[i].event = -1;
    b->vid = v;
    b->vid_start = start_seconds;
    *out = b;
    return EZ2_BGA_OK;
#else
    (void)path; (void)start_seconds;
    if (out) *out = 0;
    return EZ2_BGA_ABSENT;
#endif
}

#ifdef EZ2_HAVE_VIDEO
/* What a song's pictures may take, decoded. Past it they are all halved, or
 * more, as they load: a set of large frames is an animation, seen for a
 * thirtieth of a second each. */
#define PICS_BYTES (384u << 20)

static void pics_free(PicBga *p)
{
    int i, k;

    if (!p)
        return;
#ifdef EZ2_SCENE_THREADS
    SDL_SetAtomicInt(&p->cancel, 1);
    for (i = 0; i < 2; i++)
        if (p->reader[i])
            SDL_WaitThread(p->reader[i], 0);
    free(p->ready);
#endif
    for (i = 0; p->file && i < p->list.npic; i++) {
        PicFile *f = &p->file[i];

        for (k = 0; k < 2; k++) {
            if (f->tex[k])
                ezTextureFree(f->tex[k]);
            free(f->px[k]);
        }
        if (f->vidtex) ezTextureFree(f->vidtex);
        if (f->vid)    ez2_videoplay_close(f->vid);
    }
    free(p->file);
    free(p->use);
    free(p->order);
    ez2_picbga_free(&p->list);
    free(p);
}

/* `px` made `by` times smaller, in place: the mean of each square. */
static void shrink(unsigned char *px, int *w, int *h, int by)
{
    int sw = *w / by, sh = *h / by, x, y, i, j, c;

    if (by <= 1 || sw < 1 || sh < 1)
        return;
    for (y = 0; y < sh; y++)
        for (x = 0; x < sw; x++) {
            unsigned sum[4] = { 0, 0, 0, 0 };

            for (j = 0; j < by; j++)
                for (i = 0; i < by; i++)
                    for (c = 0; c < 4; c++)
                        sum[c] += px[((size_t)(y * by + j) * *w + (x * by + i)) * 4 + c];
            for (c = 0; c < 4; c++)
                px[((size_t)y * sw + x) * 4 + c] = (unsigned char)(sum[c] / (unsigned)(by * by));
        }
    *w = sw;
    *h = sh;
}

/* One file off the disk, ready to upload. Touches its own PicFile only. */
static void pics_read(PicBga *p, int i)
{
    PicFile *f = &p->file[i];
    const char *name = p->list.pic[i].file, *dot = strrchr(name, '.');
    unsigned char *px = 0;
    char path[2048];
    int w = 0, h = 0, black;
    size_t k, count;

    if (!ez2_vfs_child(p->dir, name, path, sizeof path) ||
        !ez2_image_decode_file(path, &px, &w, &h) || !px)
        return;
    if (p->by == 0) {                       /* the first speaks for the set */
        for (p->by = 1; (double)w * h * 4 * p->norder / ((double)p->by * p->by) > PICS_BYTES; p->by++)
            ;
    }
    black = (p->use[i] & 2) && dot && ez2_ci_equal(dot, ".bmp");
    count = (size_t)w * h;
    if (black) {                            /* cut out before it shrinks */
        unsigned char *q = (unsigned char *)malloc(count * 4);

        if (q) {
            memcpy(q, px, count * 4);
            for (k = 0; k < count; k++)
                if (q[k * 4] == 0 && q[k * 4 + 1] == 0 && q[k * 4 + 2] == 0)
                    q[k * 4 + 3] = 0;
            f->px[1] = q;
            f->w[1] = w;
            f->h[1] = h;
            shrink(q, &f->w[1], &f->h[1], p->by);
        }
    }
    if (black && !(p->use[i] & 1)) {
        free(px);
        return;
    }
    f->px[0] = px;
    f->w[0] = w;
    f->h[0] = h;
    shrink(px, &f->w[0], &f->h[0], p->by);
}

#ifdef EZ2_SCENE_THREADS
static int SDLCALL pics_reader(void *ctx)
{
    PicBga *p = (PicBga *)ctx;
    int at;

    while (!SDL_GetAtomicInt(&p->cancel) &&
           (at = SDL_AddAtomicInt(&p->next, 1)) < p->norder) {
        pics_read(p, p->order[at]);
        SDL_SetAtomicInt(&p->ready[at], 1);
    }
    return 0;
}
#endif

/* What the readers have finished goes to the graphics card, up to `most`
 * bytes of it (always one). 1 while there is more to come. */
static int pics_take(PicBga *p, size_t most)
{
    size_t sent = 0;
    int k;

    while (p->taken < p->norder && (sent == 0 || sent < most)) {
        PicFile *f = &p->file[p->order[p->taken]];

#ifdef EZ2_SCENE_THREADS
        if (!SDL_GetAtomicInt(&p->ready[p->taken]))
            return 1;
#endif
        for (k = 0; k < 2; k++)
            if (f->px[k]) {
                f->tex[k] = ezTextureFromPixels(f->px[k], f->w[k], f->h[k]);
                sent += (size_t)f->w[k] * f->h[k] * 4;
                free(f->px[k]);
                f->px[k] = 0;
            }
        p->taken++;
    }
    return p->taken < p->norder;
}

int ez2_bga_open_pictures(const char *path, ez2_bga **out)
{
    /* what is shown first is there when the song starts; the wait is short
     * enough to pass for loading */
    enum { WAIT_MS = 1000 };
    unsigned char *text;
    char file[2048];
    const char *slash, *back;
    size_t n = 0;
    ez2_bga *b;
    PicBga *p;
    int i, t, at[EZ2_PICBGA_TRACKS] = { 0, 0, 0 }, movies = 0;

    if (path == 0 || out == 0)
        return EZ2_BGA_ERR_ARG;
    *out = 0;
    text = ez2_file_read(path, &n);
    if (!text)
        return EZ2_BGA_ABSENT;
    p = (PicBga *)calloc(1, sizeof *p);
    b = (ez2_bga *)calloc(1, sizeof *b);
    if (!p || !b) { free(text); free(p); free(b); return EZ2_BGA_ERR_MEM; }
    i = ez2_picbga_parse((const char *)text, n, &p->list);
    free(text);
    if (!i) { free(p); free(b); return EZ2_BGA_ERR_PARSE; }
    p->file = (PicFile *)calloc((size_t)p->list.npic, sizeof *p->file);
    p->use = (unsigned char *)calloc((size_t)p->list.npic, 1);
    p->order = (int *)calloc((size_t)p->list.npic, sizeof *p->order);
    if (!p->file || !p->use || !p->order) { pics_free(p); free(b); return EZ2_BGA_ERR_MEM; }
    p->miss_at = -1.0;
    slash = strrchr(path, '/');
    back = strrchr(path, '\\');
    if (back && (!slash || back > slash))
        slash = back;
    snprintf(p->dir, sizeof p->dir, "%.*s", slash ? (int)(slash - path) : 1, slash ? path : ".");

    /* the files in the order the song shows them, and how each is wanted */
    for (;;) {
        int first = -1, pic;

        for (t = 0; t < EZ2_PICBGA_TRACKS; t++)
            if (at[t] < p->list.nev[t] &&
                (first < 0 || p->list.ev[t][at[t]].at < p->list.ev[first][at[first]].at))
                first = t;
        if (first < 0)
            break;
        pic = p->list.ev[first][at[first]++].pic;
        if (pic < 0)
            continue;
        if (!p->use[pic]) {
            p->file[pic].start = -1.0;
            if (ez2_picbga_is_picture(p->list.pic[pic].file))
                p->order[p->norder++] = pic;
            else if (ez2_picbga_is_movie(p->list.pic[pic].file) &&
                     ez2_vfs_child(p->dir, p->list.pic[pic].file, file, sizeof file)) {
                p->file[pic].vid = open_play(file);
                movies += p->file[pic].vid != 0;
            }
        }
        p->use[pic] |= first == EZ2_PICBGA_LAYER ? 2 : 1;
    }
    if (!p->norder && !movies) { pics_free(p); free(b); return EZ2_BGA_ABSENT; }

#ifdef EZ2_SCENE_THREADS
    p->ready = (SDL_AtomicInt *)calloc((size_t)p->norder + 1, sizeof *p->ready);
    if (!p->ready) { pics_free(p); free(b); return EZ2_BGA_ERR_MEM; }
    if (p->norder) {
        Uint64 from = SDL_GetTicks();

        pics_read(p, p->order[0]);          /* it sets the size of the rest */
        if (p->by == 0)
            p->by = 1;
        SDL_SetAtomicInt(&p->ready[0], 1);
        SDL_SetAtomicInt(&p->next, 1);
        for (i = 0; i < 2 && i < p->norder - 1; i++)
            p->reader[i] = SDL_CreateThread(pics_reader, "bga pictures", p);
        if (!p->reader[0])                  /* no threads: all of it, now */
            pics_reader(p);
        while (pics_take(p, (size_t)-1) && SDL_GetTicks() - from < WAIT_MS)
            SDL_Delay(2);
    }
#else
    for (i = 0; i < p->norder; i++) {
        pics_read(p, p->order[i]);
        if (p->by == 0)
            p->by = 1;
    }
    pics_take(p, (size_t)-1);
#endif
    for (i = 0; i < EZ2_SCR_SECTIONS; i++)
        b->sec[i].event = b->pre[i].event = -1;
    b->pics = p;
    *out = b;
    return EZ2_BGA_OK;
}

/* A track's picture over the whole screen; 0 when it has none now. */
static int pics_draw_track(PicBga *p, int track, double seconds)
{
    static const float uv[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    static const float xy[8] = { 0, 0, 640, 0, 640, 480, 0, 480 };
    int e = ez2_picbga_at(&p->list, track, seconds), pic;
    EzTexture *tex;
    PicFile *f;

    if (e < 0 || (pic = p->list.ev[track][e].pic) < 0)
        return 0;
    f = &p->file[pic];
    if (f->vid) {
        /* a movie runs from its event - a miss's, from the miss */
        double start = track == EZ2_PICBGA_MISS ? p->miss_at : p->list.ev[track][e].at;
        int got;

        if (f->start != start) {
            if (f->start >= 0.0)
                ez2_videoplay_rewind(f->vid);
            f->start = start;
        }
        got = ez2_videoplay_at(f->vid, seconds - start);
        if (got >= 0 && ez2_videoplay_pixels(f->vid)) {
            if (f->vidtex == 0)
                f->vidtex = ezTextureFromPixels(ez2_videoplay_pixels(f->vid),
                                                ez2_videoplay_width(f->vid),
                                                ez2_videoplay_height(f->vid));
            else if (got > 0)
                ezTextureUpdate(f->vidtex, ez2_videoplay_pixels(f->vid));
        }
        tex = f->vidtex;
    } else
        tex = track == EZ2_PICBGA_LAYER && f->tex[1] ? f->tex[1] : f->tex[0];
    if (track == EZ2_PICBGA_BASE) {         /* one still on its way: the last stays */
        if (tex)
            p->base = tex;
        else
            tex = p->base;
    }
    if (!tex)
        return 0;
    if (track == EZ2_PICBGA_MISS)           /* it stands in for the others */
        ezDrawRect(0.0f, 0.0f, 641.0f, 481.0f, 0xff000000);
    ezSetCombiner(0);
    ezSetBlend(5, 6);
    ezBindTexture(0, tex);
    ezDrawQuad(xy, uv, 0xffffffff);
    ezBindTexture(0, 0);
    return 1;
}

static int pics_draw(PicBga *p, double seconds)
{
    pics_take(p, 2u << 20);
    if (p->missed) {
        p->missed = 0;
        p->miss_at = seconds;
    }
    if (p->miss_at >= 0.0 && seconds >= p->miss_at &&
        seconds < p->miss_at + EZ2_PICBGA_MISS_SECONDS &&
        pics_draw_track(p, EZ2_PICBGA_MISS, seconds))
        return 1;
    return pics_draw_track(p, EZ2_PICBGA_BASE, seconds) +
           pics_draw_track(p, EZ2_PICBGA_LAYER, seconds);
}
#else
int ez2_bga_open_pictures(const char *path, ez2_bga **out)
{
    (void)path;
    if (out) *out = 0;
    return EZ2_BGA_ABSENT;
}
#endif

const char *ez2_bga_strerror(int err)
{
    switch (err) {
    case EZ2_BGA_OK:        return "ok";
    case EZ2_BGA_ABSENT:    return "this song has no scene";
    case EZ2_BGA_ERR_ARG:   return "bad argument";
    case EZ2_BGA_ERR_PARSE: return "the scene did not parse";
    case EZ2_BGA_ERR_MEM:   return "out of memory";
    default:                return "unknown error";
    }
}


/* The beatmania III change schedule, implemented beside the other bm3 entry
 * points further down. */
static void bm3_apply_changes(ez2_bga *b, double seconds);

/* ---- one clip ------------------------------------------------------------ */

/* POSITIONS FOR THE TEXTURES INSIDE CLIPS (bga.h): the screens' hook, asked
 * with every texture path a clip loads; a yes rides on the texture and
 * every blit of it adds it (draw_blit). */
static int (*g_tex_offset_hook)(const char *path, float *x, float *y);

void ez2_bga_set_texture_offset_hook(int (*hook)(const char *path, float *x, float *y))
{
    g_tex_offset_hook = hook;
}

static void texture_take_offset(EzTexture *tx, const char *path)
{
    float x = 0, y = 0;
    if (tx && g_tex_offset_hook && g_tex_offset_hook(path, &x, &y))
        ezTextureSetOffset(tx, x, y);
}

static unsigned path_hash(const char *p)
{
    unsigned h = 2166136261u;

    while (*p)
        h = (h ^ (unsigned char)*p++) * 16777619u;
    return h;
}

/* The slot `path` has or would go in; 0 when there is no memory for one. */
static SharedTex *table_slot(TexTable *t, const char *path)
{
    unsigned i;

    if (t->count * 10 >= t->cap * 7) {
        int cap = t->cap ? t->cap * 2 : 256, k;
        SharedTex *grown = (SharedTex *)calloc((size_t)cap, sizeof *grown);

        if (!grown)
            return 0;
        for (k = 0; k < t->cap; k++)
            if (t->slot[k].path) {
                unsigned j = path_hash(t->slot[k].path) & (unsigned)(cap - 1);

                while (grown[j].path)
                    j = (j + 1) & (unsigned)(cap - 1);
                grown[j] = t->slot[k];
            }
        free(t->slot);
        t->slot = grown;
        t->cap = cap;
    }
    i = path_hash(path) & (unsigned)(t->cap - 1);
    while (t->slot[i].path) {
        if (strcmp(t->slot[i].path, path) == 0)
            break;
        i = (i + 1) & (unsigned)(t->cap - 1);
    }
    return &t->slot[i];
}

static int table_name(TexTable *t, SharedTex *s, const char *path)
{
    s->path = (char *)malloc(strlen(path) + 1);
    if (!s->path)
        return 0;
    strcpy(s->path, path);
    t->count++;
    return 1;
}

/* The texture for `path`, loaded the first time it is asked for (a failed
 * load is remembered too). `made` = 1 when this call loaded it. */
static EzTexture *table_get(TexTable *t, const char *path, int *made)
{
    SharedTex *s = table_slot(t, path);

    *made = 0;
    if (!s)
        return 0;
    if (s->path)
        return s->tex;
    if (!table_name(t, s, path))
        return 0;
    s->tex = ezTextureLoad(path);
    *made = 1;
    return s->tex;
}

/* A NAME IS RESOLVED ONCE TOO. Finding the file behind a clip's spelling
 * reads a folder when the case differs, and 5fellhound3 did it 4499 times for
 * its 132 files - most of its load. The key holds everything load_cell's
 * lookup depends on; 0 when it does not fit, and the lookup just runs. */
static int cell_key(char *out, size_t n, const char *over, const char *dir,
                    const char *leaf)
{
    return (size_t)snprintf(out, n, "%s\n%s\n%s", over ? over : "", dir,
                            leaf) < n;
}

static void table_alias(TexTable *t, const char *key, EzTexture *tex)
{
    SharedTex *s = table_slot(t, key);

    if (s && !s->path && table_name(t, s, key)) {
        s->tex = tex;
        s->alias = 1;
    }
}

static void table_free(TexTable *t)
{
    int k;

    for (k = 0; k < t->cap; k++)
        if (t->slot[k].path) {
            if (t->slot[k].tex && !t->slot[k].alias)
                ezTextureFree(t->slot[k].tex);
            free(t->slot[k].path);
        }
    free(t->slot);
    memset(t, 0, sizeof *t);
}

static void free_section(Section *s)
{
    int L, t;

    /* No early-out on `event`: a prefetch slot whose open failed halfway
     * has a parsed clip and layer arrays with no event yet. Everything
     * below is safe on a zeroed section. */
    for (L = 0; s->layers && L < s->clip.layer_count; L++) {
        for (t = 0; t < s->layers[L].cap; t++)      /* sparse: cap, not count */
            if (s->layers[L].tex[t] &&
                !(s->layers[L].lent && s->layers[L].lent[t]))
                ezTextureFree(s->layers[L].tex[t]);
        free(s->layers[L].tex);
        free(s->layers[L].cell_uv);
        free(s->layers[L].lent);
        free(s->layers[L].tried);
    }
    free(s->layers);
    s->layers = 0;
    ez2_str_player_free(&s->play);
    ez2_str_free(&s->clip);
    s->event = -1;
}

/* The per-layer texture arrays, empty. `count` then says how many of a
 * layer's cells are loaded so far, which is what lets a section load a
 * texture per frame ahead of its record (section_load_step) and still be
 * drawable in between: the blit skips a cell that is not there yet. */
static int section_alloc_layers(Section *s)
{
    int L;

    if (s->layers)
        return 1;                       /* already there (an adopting reload) */
    s->layers = (LayerTex *)calloc((size_t)s->clip.layer_count,
                                   sizeof *s->layers);
    if (s->layers == 0) {
        ez2_str_free(&s->clip);
        return 0;
    }
    for (L = 0; L < s->clip.layer_count; L++) {
        const ez2_str_layer *la = &s->clip.layers[L];

        if (la->texture_count > 0) {
            s->layers[L].tex = (EzTexture **)calloc((size_t)la->texture_count,
                                                    sizeof *s->layers[L].tex);
            s->layers[L].cell_uv = (float (*)[4])calloc((size_t)la->texture_count,
                                                       sizeof *s->layers[L].cell_uv);
            s->layers[L].tried = (unsigned char *)calloc((size_t)la->texture_count, 1);
            if (s->share)
                s->layers[L].lent = (unsigned char *)calloc((size_t)la->texture_count, 1);
            if (s->layers[L].tex == 0 || s->layers[L].cell_uv == 0 ||
                s->layers[L].tried == 0 || (s->share && s->layers[L].lent == 0)) {
                ez2_str_free(&s->clip);
                return 0;
            }
            s->layers[L].cap = la->texture_count;
        }
    }
    return 1;
}

/* LOAD ONE CELL, BY INDEX. Cells are loaded out of order now - a clip
 * opens with nothing and the draw asks for the cell its frame names
 * (`section_ensure_cells`), which is what makes opening a 450-cell clip
 * instant and a thumbnail one texture instead of four hundred. So `tex[]`
 * is SPARSE: an unloaded slot is 0, every reader checks it, and `count`
 * means only "how far the sequential filler has walked". */
static int load_cell(const char *dir, const char *over, Section *s, int L, int t)
{
    const ez2_str_layer *la = &s->clip.layers[L];

    if (t < 0 || t >= la->texture_count || t >= s->layers[L].cap)
        return 0;
    if (s->layers[L].tex[t])
        return 0;                       /* already in */
    /* AND A CELL THAT IS NOT THERE IS ASKED FOR ONCE. The draw ensures the
     * cells its frame names on every frame, and a missing texture left the
     * slot empty - so a clip naming files the tree does not ship (the
     * select's TT_DiscCur.str: tt_disccur.bmp, _m, _grow) went to the disk
     * three times a frame, and logged it: the console scrolling and the
     * select lagging on the cabinet (the owner, 2026-10-02). */
    if (s->layers[L].tried[t])
        return 0;
    s->layers[L].tried[t] = 1;
    {
        {
            char leaf[EZ2_STR_NAME + 8], full[2048], key[4096];
            SharedTex *known = 0;
            int keyed = 0;

            /* A DJMAX VCMF clip names its frames WITH the real extension
             * (.jpg / .png), mixed within one clip, so use them verbatim -
             * ezTextureLoad decodes those through the ffmpeg image path. An
             * EZ2 clip's texture names are bare stems as often as not (most
             * carry ".bmp", but bg/7Tempus names `back`); set the ".bmp"
             * extension, which resolves to the .abm on disk via the platform. */
            if (s->clip.variant == EZ2_STR_VCMF)
                snprintf(leaf, sizeof leaf, "%s", la->textures[t]);
            else if (!ez2_scr_asset_name(la->textures[t], ".bmp", leaf, sizeof leaf))
                snprintf(leaf, sizeof leaf, "%s", la->textures[t]);

            if (s->share && s->layers[L].lent) {
                keyed = cell_key(key, sizeof key, over, dir, leaf);
                known = keyed ? table_slot(s->share, key) : 0;
                if (known && !known->path)
                    known = 0;
            }
            /* AND THE SPELLING IS NOT THE FILE'S EITHER: a clip names
             * `bar1.abm` where the file is `BAR1.abm`. The clip itself goes
             * through ez2_vfs_child and so resolves; the textures went
             * straight to ezTextureLoad with an ABSOLUTE path, which
             * ezPathResolve cannot match against the asset root, so it fell
             * to the case-sensitive literal. Resolve both spellings of the
             * extension here, where the directory is known. */
            if (!known &&
                !(over && over[0] && ez2_vfs_child(over, leaf, full, sizeof full)) &&
                !ez2_vfs_child(dir, leaf, full, sizeof full)) {
                char alt[EZ2_STR_NAME + 8], rel[1024];
                int found = 0;

                if (ez2_scr_asset_name(leaf, ".abm", alt, sizeof alt) &&
                    ez2_vfs_child(dir, alt, full, sizeof full))
                    found = 1;
                /* A THEME'S CLIP KEEPS THE GAME'S TEXTURES. A clip a theme
                 * ships - a .str or a .str.json at the game path it stands
                 * in for - names its textures beside itself as the game's
                 * does, and the theme usually carries none of them: they
                 * are the game's. So a texture missing beside the clip is
                 * asked for at the SAME relative place under the game root,
                 * which the resolver answers through every theme and then
                 * the tree (ez2/theme.h). Before this, a theme's InsertCoin
                 * clip drew with no textures at all. */
                if (!found && ez2_theme_root()[0] &&
                    ez2_theme_rel_any(dir, rel, sizeof rel)) {
                    char ref[1200];
                    snprintf(ref, sizeof ref, "%s%s%s", rel, rel[0] ? "/" : "", leaf);
                    if (ez2_vfs_resolve(ez2_theme_root(), ref, full, sizeof full))
                        found = 1;
                    else if (ez2_scr_asset_name(leaf, ".abm", alt, sizeof alt)) {
                        snprintf(ref, sizeof ref, "%s%s%s", rel, rel[0] ? "/" : "", alt);
                        if (ez2_vfs_resolve(ez2_theme_root(), ref, full, sizeof full))
                            found = 1;
                    }
                }
                if (!found)
                    snprintf(full, sizeof full, "%s/%s", dir, leaf);
            }
            {
                EzTexture *tx;
                const ez2_str_rect *r = la->rects ? &la->rects[t] : 0;
                float *cu;

                if (known) {
                    tx = known->tex;
                    s->layers[L].lent[t] = 1;
                } else if (s->share && s->layers[L].lent) {
                    int made;

                    tx = table_get(s->share, full, &made);
                    if (made)
                        texture_take_offset(tx, full);
                    if (keyed)
                        table_alias(s->share, key, tx);
                    s->layers[L].lent[t] = 1;      /* the scene's, not ours */
                } else {
                    tx = ezTextureLoad(full);
                    texture_take_offset(tx, full);
                }
                cu = s->layers[L].cell_uv[t];
                int tw = 0, th = 0;

                cu[0] = cu[1] = 0.0f;
                cu[2] = cu[3] = 1.0f;
                /* A CELL THAT IS A PIECE OF ITS FILE (ez2/str.h). The rect is
                 * in the file's own pixels, so it is CHECKED against the
                 * texture rather than trusted: 164 entries in the library name
                 * a rect that does not fit the picture, and those mean the
                 * whole file, exactly as the unset 0xffff does. */
                if (tx && r && r->valid) {
                    ezTextureSize(tx, &tw, &th);
                    if (tw > 0 && th > 0 && r->x1 <= tw && r->y1 <= th) {
                        cu[0] = (float)r->x0 / (float)tw;
                        cu[1] = (float)r->y0 / (float)th;
                        cu[2] = (float)(r->x1 - r->x0) / (float)tw;
                        cu[3] = (float)(r->y1 - r->y0) / (float)th;
                    }
                }
                s->layers[L].tex[t] = tx;
            }
        }
        return 1;
    }
}

/* The next cell the clip still wants, in order. Returns 0 when there is
 * none left to walk. */
static int section_load_step(const char *dir, const char *over, Section *s)
{
    int L;

    for (L = 0; L < s->clip.layer_count; L++) {
        const ez2_str_layer *la = &s->clip.layers[L];

        if (L < s->movie_end && L >= s->movie_row)
            continue;                   /* a movie stands in for this row */
        while (s->layers[L].count < la->texture_count &&
               s->layers[L].tex[s->layers[L].count])
            s->layers[L].count++;       /* a cell a draw already asked for */
        if (s->layers[L].count >= la->texture_count)
            continue;
        load_cell(dir, over, s, L, s->layers[L].count);
        s->layers[L].count++;
        return 1;
    }
    return 0;
}

/* The cells the rows are about to draw, loaded now. A clip that was opened
 * without its textures (ez2_bga_clip_open) fills in as it plays. */
static void section_ensure_cells(const char *dir, const char *over, Section *s)
{
    int r;

    for (r = 0; r < s->clip.layer_count; r++) {
        const ez2_str_key *d = ez2_str_player_row(&s->play, r);

        if (d && !(r < s->movie_end && r >= s->movie_row))
            load_cell(dir, over, s, r, (int)d->texture_id);
    }
}

/* THE TEXTURES A RELOAD CAN KEEP. Re-reading a clip - the inspector's hot
 * reload, and the theme editor on every drag of a sprite - re-read every
 * cell from disk and re-uploaded it: Title.str alone is 450 cells and
 * 300 ms, which is what made dragging in the editor crawl. A cell whose
 * layer, NAME and source rect are unchanged is the same picture, so its
 * handle moves to the new section and the old slot gives up ownership.
 *
 * Cells are adopted from index 0 up and stop at the first that cannot be:
 * `count` is a PREFIX (section_load_step fills at `count`), so a gap would
 * make the loader skip what it has not got. The common edit - a key moved,
 * the texture list untouched - adopts everything and reads nothing. */
static int same_cell(const ez2_str_layer *a, int i, const ez2_str_layer *b, int j)
{
    const ez2_str_rect *ra = a->rects ? &a->rects[i] : 0;
    const ez2_str_rect *rb = b->rects ? &b->rects[j] : 0;

    if (strcmp(a->textures[i], b->textures[j]) != 0)
        return 0;
    if ((ra && ra->valid) != (rb && rb->valid))
        return 0;
    if (ra && ra->valid && rb && rb->valid)
        return ra->x0 == rb->x0 && ra->y0 == rb->y0 &&
               ra->x1 == rb->x1 && ra->y1 == rb->y1;
    return 1;
}

static int section_adopt_textures(Section *dst, Section *src)
{
    int L, t, kept = 0;

    if (!dst->layers || !src->layers)
        return 0;
    for (L = 0; L < dst->clip.layer_count && L < src->clip.layer_count; L++) {
        const ez2_str_layer *nd = &dst->clip.layers[L];
        const ez2_str_layer *od = &src->clip.layers[L];
        LayerTex *dl = &dst->layers[L], *sl = &src->layers[L];

        for (t = 0; t < nd->texture_count && t < dl->cap; t++) {
            int u, hit = -1;

            for (u = 0; u < sl->cap && u < od->texture_count; u++)
                if (sl->tex[u] && same_cell(nd, t, od, u)) {
                    hit = u;
                    break;
                }
            if (hit < 0)
                break;                  /* the prefix ends here */
            dl->tex[t] = sl->tex[hit];
            memcpy(dl->cell_uv[t], sl->cell_uv[hit], sizeof dl->cell_uv[t]);
            if (sl->lent && sl->lent[hit]) {
                if (!dl->lent)
                    dl->lent = (unsigned char *)calloc((size_t)(dl->cap > 0 ? dl->cap : 1), 1);
                if (dl->lent)
                    dl->lent[t] = 1;
            }
            sl->tex[hit] = 0;           /* the old section no longer owns it */
            if (dl->count == t)
                dl->count = t + 1;
            kept++;
        }
    }
    return kept;
}

/* Every layer's texture list at once - shared between a scene's sections
 * and the bare-clip API below. */
static int section_load_textures(const char *dir, const char *over, Section *s)
{
    if (!section_alloc_layers(s))
        return 0;
    while (section_load_step(dir, over, s))
        ;
    return 1;
}

/* Read and parse the record's clip and attach the player; no textures
 * yet. `event` is set, so a caller can tell what the slot holds. */
static int section_open(ez2_bga *b, Section *s, const ez2_scr_event *e,
                        int event_index)
{
    int loop = (e->type == EZ2_SCR_LOOP);
    char clip[2048];
    unsigned char *bytes;
    size_t n = 0;

    s->share = &b->textures;
    if (b->failed && event_index >= 0 && event_index < b->scr.count &&
        b->failed[event_index])
        return 0;                       /* asked for once already */

    /* THE EXTENSION IS SET, NOT APPENDED (@0x413000, see ez2/scr.h) - most
     * records already carry ".str" but a bare stem like `BACK` does not, and
     * bg/rdm/ alone names 130 of those. And the spelling is not the file's
     * either: records say DRUM.str where the file is drum.str. */
    {
        char leaf[EZ2_SCR_NAME + 8];

        /* THE EXTENSION IS SET FOR BOTH KINDS, only the extension differs: a
         * VCQF's clips are `.vce`, an SCR0's `.str`. Taking a VCQF name
         * VERBATIM works only while every record already says `.vce`, and
         * 174 records across four songs (luvflow, extreme, fevergj,
         * savemydream) say **`.clp`** instead - `1-001.clp` for the file
         * `1-001.vce`. Luv Flow played on a black screen because not one of
         * its 66 records resolved. */
        if (b->scr.is_1st)
            /* the 1st format's names already carry the ".str" the engine
             * strcat()s - past a dot too (ez2_scr_from_1st) */
            snprintf(leaf, sizeof leaf, "%s", e->name);
        else if (!ez2_scr_asset_name(e->name, b->scr.is_vcqf ? ".vce" : ".str",
                                     leaf, sizeof leaf))
            return 0;
        if (!ez2_vfs_child(b->dir, leaf, clip, sizeof clip)) {
            /* A THEME'S SCENE KEEPS THE GAME'S CLIPS - a .scr or .scr.json a
             * theme ships names its clips beside itself, and they are the
             * game's, beside the original: asked for at the same relative
             * place under the game root, through every layer (as a theme
             * clip's textures are, section_load_step). */
            char rel[1024], ref[1200];
            if (!(ez2_theme_root()[0] && ez2_theme_rel_any(b->dir, rel, sizeof rel) &&
                  (snprintf(ref, sizeof ref, "%s%s%s", rel, rel[0] ? "/" : "", leaf),
                   ez2_vfs_resolve(ez2_theme_root(), ref, clip, sizeof clip))))
                snprintf(clip, sizeof clip, "%s/%s", b->dir, leaf);
        }
    }

    bytes = ez2_file_read(clip, &n);
    if (!bytes || ez2_str_parse(bytes, n, &s->clip) != EZ2_STR_OK) {
        free(bytes);
        if (event_index >= 0 && event_index < b->scr.count) {
            if (!b->failed)
                b->failed = (unsigned char *)calloc((size_t)b->scr.count, 1);
            if (b->failed)
                b->failed[event_index] = 1;
        }
        return 0;
    }
    free(bytes);

    if (!section_alloc_layers(s))
        return 0;
    if (!ez2_str_player_init(&s->play, &s->clip, loop))
        return 0;
    s->event = event_index;
    return 1;
}

static int load_section(ez2_bga *b, Section *s, const ez2_scr_event *e,
                        int event_index)
{
    if (!section_open(b, s, e, event_index))
        return 0;
    while (section_load_step(b->dir, b->over, s))
        ;
    return 1;
}

/* Hand a prefetched slot over to the live one. The player borrows the
 * clip by address, so it is re-pointed at the clip's new home. */
static void section_move(Section *dst, Section *src)
{
    *dst = *src;
    dst->play.clip = &dst->clip;
    memset(src, 0, sizeof *src);
    src->event = -1;
}

#define PREFETCH_TICKS 120   /* two seconds of 60 Hz frames ahead */

/* The section's next .str record after `tick`, or -1. Events are stored
 * in section order and, within a section, in the order the cursor walks. */
static int next_str_event(const ez2_scr *s, int section, unsigned int tick)
{
    int i;

    for (i = 0; i < s->count; i++) {
        const ez2_scr_event *e = &s->events[i];

        if (e->section == section && e->tick > tick && EZ2_SCR_IS_STR(e->type))
            return i;
    }
    return -1;
}

/* ---- drawing ------------------------------------------------------------- */

/* The frame after which this layer draws nothing, which is where the clip is
 * over: the engine retires a row's cursor once it passes the row's last key
 * (ez2/strplay.h), and the table is done when every row has. What
 * ez2_bga_clip_frames reports. */
static int layer_last_frame(const ez2_str_layer *la)
{
    return la->key_count > 0 ? la->keys[la->key_count - 1].framenum : -1;
}

static float g_fade = 1.0f;             /* ez2_bga_clip_draw_faded */

static unsigned int colour_byte(float f)
{
    /* (int)(double)f, the engine's own truncation, then held to a byte: the
     * engine lets an overshoot wrap into the neighbouring channel, which is
     * only ever a float-rounding artefact at the end of a fade. */
    int v = (int)(double)f;

    return v < 0 ? 0u : v > 255 ? 255u : (unsigned int)v;
}

/* THE SINGLE-TEXTURE BLIT, KGraphics::m402f70 @0x402f70 (100% match,
 * ../../src/kgraphicsblit2.cpp) reduced to what the seam takes: the cell is
 * `frames[(int)frame]`, the colour is the four channels truncated and
 * packed, the four corners are the quad offsets ROTATED ABOUT THE ORIGIN
 * (the engine's 1024-entry tables, so the angle is 1024 to the turn and an
 * int) and then moved to (x, y) plus the chart's own origin. The corner-to-
 * uv pairing is fixed - a with (u, v), b with (u+w, v), c with (u+w, v+h), d
 * with (u, v+h) - whichever way round the quad is; the engine only reorders
 * the vertex slots for the winding, which ezDrawQuad does not need. */
/* The blit's geometry, colour and state - what draw_blit issues, and what
 * the skin importer bakes (ez2_bga_clip_blit). 0 when the row's cell is
 * not loaded. */
static int blit_of(const LayerTex *lt, const ez2_str_key *d,
                   float dx, float dy, ez2_bga_blit *b)
{
    float *xy = b->xy, *uv = b->uv, s, c, ox, oy;
    unsigned int argb;
    int cell = (int)d->texture_id, a, i;

    if (cell < 0 || cell >= lt->cap || lt->tex[cell] == 0)
        return 0;
    b->clear = 0;
    b->tex = lt->tex[cell];
    /* the texture's own standing offset - a theme's position for its role
     * (ez2_bga_set_texture_offset_hook) - on top of the clip's */
    ezTextureOffset(lt->tex[cell], &ox, &oy);
    dx += ox;
    dy += oy;

    argb = (colour_byte(d->color[3] * g_fade) << 24) | (colour_byte(d->color[0] * g_fade) << 16) |
           (colour_byte(d->color[1] * g_fade) <<  8) |  colour_byte(d->color[2] * g_fade);

    a = (int)d->rotation;
    if (a < 0) {
        s = -(float)sin(((-a) & 0x3ff) * (2.0 * 3.14159265358979323846 / 1024.0));
        a = -a;
    } else {
        s = (float)sin((a & 0x3ff) * (2.0 * 3.14159265358979323846 / 1024.0));
    }
    c = (float)cos((a & 0x3ff) * (2.0 * 3.14159265358979323846 / 1024.0));

    /* quad[] is all four x then all four y, corners a, b, c, d going ROUND
     * the quad - the order ezDrawQuad takes. */
    for (i = 0; i < 4; i++) {
        float qx = d->quad[i], qy = d->quad[4 + i];

        xy[i * 2]     = qx * c - qy * s + d->pos[0] + dx;
        xy[i * 2 + 1] = qx * s + qy * c + d->pos[1] + dy;
    }

    /* THE UV RECT IS AN OFFSET AND A SIZE, AND ONLY THE FIRST ONE IS DRAWN:
     * m402f70 reads u0/v0/uw0/vh0 and never the second set, which belongs to
     * the two-texture blit m401d80 (stage mode >= 5, a handful of keys in
     * the whole library - drawn single-stage here).
     *
     * ...and it is RELATIVE TO THE CELL, which is the whole file for an EZ2
     * clip and may be a piece of one for a VCMF cell (LayerTex.cell_uv). The
     * two compose, so a key that asks for the whole cell gets the piece and a
     * key that pans within it pans within the piece; a cell that IS the whole
     * file has {0,0,1,1} here and nothing changes. */
    {
        const float *c = lt->cell_uv ? lt->cell_uv[cell] : 0;

        if (c) {
            uv[0] = c[0] + d->uv0[0] * c[2];
            uv[1] = c[1] + d->uv0[1] * c[3];
            uv[2] = d->uv0[2] * c[2];
            uv[3] = d->uv0[3] * c[3];
        } else {
            for (i = 0; i < 4; i++)
                uv[i] = d->uv0[i];
        }
    }

    /* THE KEY'S OWN BLEND. Every pose carries D3DBLEND src/dst factors -
     * 2/2 (ONE/ONE) for the additive digits and flashes, 9/6 for the disc
     * cursor's mask, 5/6 for the plain plates - and the original sets them
     * per layer draw. A pose without them (both zero) draws SRCALPHA /
     * INVSRCALPHA. */
    /* THE KEY'S STAGE RECIPE: m402f70 calls m408130(d->stageMode) before it
     * draws. Modes 0..4 are the single-stage recipes and go through as
     * they are; a mode of five and up belongs to the two-texture blit the
     * port does not have (a handful of keys library-wide), and draws as
     * mode 0 here. */
    b->argb = argb;
    b->stage = d->stage_mode >= 0 && d->stage_mode < 5 ? d->stage_mode : 0;
    if (d->src_blend > 0 && d->dst_blend > 0) {
        b->src = d->src_blend;
        b->dst = d->dst_blend;
    } else {
        b->src = 5;
        b->dst = 6;
    }
    return 1;
}

static void draw_blit(const LayerTex *lt, const ez2_str_key *d,
                      float dx, float dy)
{
    ez2_bga_blit b;

    if (!blit_of(lt, d, dx, dy, &b))
        return;
    ezSetCombiner(b.stage);
    ezSetBlend(b.src, b.dst);
    ezBindTexture(0, b.tex);
    ezDrawQuad(b.xy, b.uv, b.argb);
    ezBindTexture(0, 0);
    /* and leave the ordinary state behind, so a caller drawing its own
     * widgets after a clip is not additive or modulated by accident */
    ezSetCombiner(0);
    ezSetBlend(5, 6);
}

/* What the last tick produced, in row order. Returns how many rows drew.
 *
 * ROW 0 IS THE CLEAR COLOUR, NOT A SPRITE: the tick's draw tail
 * (@0x403940, `if (r == 0)`) packs row 0's colour and hands it to the
 * device Clear through doOp10, and blits every other row. 363 clips under
 * bg/ carry a track on layer 0 - no textures, a colour, a 128-wide dummy
 * quad - and the old drawer, seeing no texture, drew nothing for them;
 * bg/6dance/q_4.str opens on a (128, 0, 0) clear. A clear covers whatever
 * was composited before it, which is what the engine does too. */
/* THE HD PACK'S MOVIE FOR A CLIP (the wiki, UPSCALING.md 14): `X.mp4`
 * beside where the pack would keep `X.str`'s textures. It stands in for all
 * of the clip's rows, or for those `X.movie` names (`rows = 1-3`), and it is
 * asked by the clip's own frame, so everything around it keeps its timing.
 * `alpha = stacked`: the file's lower half is the picture's alpha.
 *
 * ONE FILE FOR BOTH SHAPES OF SCREEN. The movie is 16:9 and its middle
 * 640x480 IS the original's picture: the wide canvas shows all of it, the
 * 4:3 one that middle. A movie that is not wide goes where the clip would. */
struct ClipMovie {
#ifdef EZ2_HAVE_VIDEO
    ez2_movie *m;
    EzTexture *tex;
#endif
    int row, end;
    int stacked;            /* has an alpha of its own */
    int add;                /* this frame's rows only add light: section_draw */
    char name[64];          /* the file's own, for the trace */
};

#ifdef EZ2_HAVE_VIDEO
static void clip_movie_take(void *ctx, const unsigned char *rgba)
{
    ClipMovie *k = (ClipMovie *)ctx;

    if (k->tex)
        ezTextureUpdate(k->tex, rgba);
    else
        k->tex = ezTextureFromPixels(rgba, ez2_movie_width(k->m), ez2_movie_height(k->m));
}
#endif

static ClipMovie *clip_movie_open(const char *path)
{
#ifdef EZ2_HAVE_VIDEO
    char at[1100], line[128];
    ClipMovie *k;
    FILE *f;
    int stacked = 0;
    size_t n;

    if (!ezPathHdVideo(path, at, 1024))
        return 0;
    k = (ClipMovie *)calloc(1, sizeof *k);
    if (k == 0)
        return 0;
    k->end = 1 << 20;
    n = strlen(at);
    memcpy(at + n - 4, ".movie", 7);
    f = fopen(at, "r");
    if (f) {
        while (fgets(line, sizeof line, f)) {
            int a, b, got = sscanf(line, " rows = %d - %d", &a, &b);

            if (got >= 1) {
                k->row = a;
                k->end = (got == 2 ? b : a) + 1;
            } else if (strstr(line, "alpha") == line && strstr(line, "stacked"))
                stacked = 1;
        }
        fclose(f);
    }
    k->stacked = stacked;
    memcpy(at + n - 4, ".mp4", 5);
    snprintf(k->name, sizeof k->name, "%s", strrchr(at, '/') ? strrchr(at, '/') + 1 : at);
    k->m = ez2_movie_open(at, ezOutputHeight(), stacked);
    if (k->m == 0) {
        free(k);
        return 0;
    }
    return k;
#else
    (void)path;
    return 0;
#endif
}

void ez2_bga_movies_ahead(int on)
{
#ifdef EZ2_HAVE_VIDEO
    g_ahead = on;
#else
    (void)on;
#endif
}

void ez2_bga_movies_exact(int on)
{
#ifdef EZ2_HAVE_VIDEO
    ez2_movie_exact(on);
#else
    (void)on;
#endif
}

static void clip_movie_free(ClipMovie *k)
{
    if (k == 0)
        return;
#ifdef EZ2_HAVE_VIDEO
    if (getenv("EZ2_MOVIE_TRACE"))
        printf("movie: %dx%d closed, late %ld times\n", ez2_movie_width(k->m),
               ez2_movie_height(k->m), ez2_movie_late(k->m));
    ez2_movie_close(k->m);
    if (k->tex)
        ezTextureFree(k->tex);
#endif
    free(k);
}

/* The picture for `ticks` of the 60 Hz clock; 1 when it drew. */
static int clip_movie_draw(ClipMovie *k, double ticks, float dx, float dy)
{
#ifdef EZ2_HAVE_VIDEO
    float uv[4] = { 0.0f, 0.0f, 1.0f, 1.0f }, xy[8], w = 640.0f;
    int cw = 640, ch = 480, wide;
    double aspect;

    if (k == 0)
        return 0;
    if (ez2_scenetrace_on()) {
        long late = ez2_movie_late(k->m);
        int first = k->tex == 0;
        double t = ezTimeMsF();
        char f[160];

        ez2_movie_frame(k->m, (long)(ticks * ez2_movie_fps(k->m) / 60.0 + 0.001),
                        clip_movie_take, k);
        snprintf(f, sizeof f, "\"path\":\"%s\",\"at\":%.0f,\"ms\":%.1f", k->name, ticks,
                 ezTimeMsF() - t);
        if (first)
            ez2_scenetrace_event("movie_first", f);
        else if (ez2_movie_late(k->m) > late)
            ez2_scenetrace_event("movie_late", f);
    } else
        ez2_movie_frame(k->m, (long)(ticks * ez2_movie_fps(k->m) / 60.0 + 0.001),
                        clip_movie_take, k);
    if (k->tex == 0)
        return 0;
    aspect = ez2_movie_aspect(k->m);
    ezGetCanvas(&cw, &ch);
    wide = aspect > 1.5;
    if (wide && cw > 640) {
        w = (float)cw;
    } else if (wide) {
        float keep = (float)((640.0 / 480.0) / aspect);

        uv[0] = 0.5f - keep / 2.0f;
        uv[2] = keep;                   /* offset and SIZE */
    }
    if (wide)
        ezPushAnchor(EZ_ANCHOR_CANVAS);
    xy[0] = dx;     xy[1] = dy;
    xy[2] = dx + w; xy[3] = dy;
    xy[4] = dx + w; xy[5] = dy + 480.0f;
    xy[6] = dx;     xy[7] = dy + 480.0f;
    ezSetCombiner(0);
    if (k->add)
        ezSetBlend(2, 2);
    else
        ezSetBlend(5, 6);   /* its own, not what the last row drawn left */
    ezBindTexture(0, k->tex);
    ezDrawQuad(xy, uv, 0xffffffff);
    ezBindTexture(0, 0);
    if (wide)
        ezPopAnchor();
    return 1;
#else
    (void)k; (void)ticks; (void)dx; (void)dy;
    return 0;
#endif
}

/* Whether the rows a movie stands in for only ADD light on this frame. A movie
 * of some rows is as solid as they are: Mode_Outro's black backing ends at
 * frame 44 and its flash then fades over the song select, which a movie solid
 * to its last frame kept black until 95. Only for named rows: a whole clip's
 * movie is the screen's picture. */
static int movie_rows_add(const Section *s)
{
    int r, shown = 0;

    if (s->movie->stacked || s->movie_row <= 0)
        return 0;
    for (r = s->movie_row; r < s->movie_end && r < s->clip.layer_count; r++) {
        const ez2_str_key *d = ez2_str_player_row(&s->play, r);

        if (d == 0)
            continue;
        if (d->src_blend != 2 || d->dst_blend != 2)
            return 0;
        shown = 1;
    }
    return shown;
}

static int section_draw(const Section *s, float dx, float dy)
{
    int r, n = 0, moved = 0;

    for (r = 0; r < s->clip.layer_count; r++) {
        const ez2_str_key *d = ez2_str_player_row(&s->play, r);

        if (d == 0)
            continue;
        if (r < s->movie_end && r >= s->movie_row) {
            /* once, where the first of the rows it stands in for shows */
            if (!moved && (r > 0 || s->movie_end == 1)) {
                if (s->movie)
                    s->movie->add = movie_rows_add(s);
                moved = clip_movie_draw(s->movie, s->movie_frame, dx, dy);
            }
            continue;
        }
        if (r == 0) {
            unsigned int rgb = (colour_byte(d->color[0]) << 16) |
                               (colour_byte(d->color[1]) <<  8) |
                                colour_byte(d->color[2]);

            ezFillRect(0, 0, 640, 480, 0xff000000u | rgb);
        } else {
            draw_blit(&s->layers[r], d, dx, dy);
        }
        n++;
    }
    return n;
}

/* ---- the scene ----------------------------------------------------------- */

/* The rest of a scene's open once b->scr holds it: its clips resolve from
 * the folder `scr_path` names, and nothing plays until the first draw. */
static void scene_finish(ez2_bga *b, const char *scr_path)
{
    const char *slash;
    int i;

    b->have_scene = 1;
    slash = strrchr(scr_path, '/');
    snprintf(b->dir, sizeof b->dir, "%.*s",
             slash ? (int)(slash - scr_path) : 1, slash ? scr_path : ".");
    for (i = 0; i < EZ2_SCR_SECTIONS; i++)
        b->sec[i].event = b->pre[i].event = -1;
    for (i = 0; i < b->scr.count; i++)
        if (b->scr.events[i].tick > b->last_tick)
            b->last_tick = b->scr.events[i].tick;
}

int ez2_bga_open_file(const char *scr_path, ez2_bga **out)
{
    ez2_bga *b;
    unsigned char *bytes;
    size_t n = 0;
    const char *slash;
    int i, rc;

    if (scr_path == 0 || out == 0)
        return EZ2_BGA_ERR_ARG;
    *out = 0;

    bytes = ez2_file_read(scr_path, &n);
    if (bytes == 0)
        return EZ2_BGA_ABSENT;

    /* A beatmania III INDEX.IDX is a whole other engine - its own reader, VM
     * and sprite-page renderer (bm3bga.h) - so it is recognised here and the
     * .scr path skipped entirely. */
    if (ez2_bm3_looks_like(bytes, n)) {
        ez2_bm3_scene *m = 0;

        free(bytes);
        if (!ez2_bm3_scene_open(scr_path, &m))
            return EZ2_BGA_ERR_PARSE;
        b = (ez2_bga *)calloc(1, sizeof *b);
        if (b == 0) { ez2_bm3_scene_close(m); return EZ2_BGA_ERR_MEM; }
        for (i = 0; i < EZ2_SCR_SECTIONS; i++)
            b->sec[i].event = b->pre[i].event = -1;
        b->bm3 = m;
        *out = b;
        return EZ2_BGA_OK;
    }

    b = (ez2_bga *)calloc(1, sizeof *b);
    if (b == 0) { free(bytes); return EZ2_BGA_ERR_MEM; }

    /* A BARE CLIP IS A ONE-RECORD SCENE, and the original's own fallback is
     * one: a song with no `Song\<key>\BGA` folder - or whose `.vcq` fails to
     * load - lands on @0x401ae7, which plays the shared
     * `Song\Common\<mode>\BG_Base.vce` with no sequencer around it
     * (common.pak carries a `BG_Base.vce` per mode and not one `.vcq`).
     * Rather than carry a second code path for that, wrap the clip in the
     * scene it would have been: section 0, tick 0, type 3 = LOOPING.
     * `is_vcqf` makes section_open take the name verbatim, which is what a
     * real name with its extension wants whether it is .vce or .str.
     *
     * AND THE CLIP MAGIC IS TESTED FIRST, NOT AFTER A FAILED SCENE PARSE:
     * ez2_scr_parse does not fail on a clip. Its headerless "EZ2DJ 1st
     * Background" fallback scans any buffer for plausible names, so a
     * `.vce` came back as a three-event scene of garbage with every
     * section -1, and nothing drew. */
    rc = (n >= 4 && (memcmp(bytes, "VCMF", 4) == 0 ||
                     memcmp(bytes, "STRM", 4) == 0))
         ? EZ2_BGA_ERR_PARSE : ez2_scr_parse(bytes, n, &b->scr);
    if (rc != EZ2_SCR_OK) {
        ez2_str probe;

        if (ez2_str_parse(bytes, n, &probe) != EZ2_STR_OK) {
            free(bytes); free(b); return EZ2_BGA_ERR_PARSE;
        }
        ez2_str_free(&probe);
        memset(&b->scr, 0, sizeof b->scr);
        b->scr.events = (ez2_scr_event *)calloc(1, sizeof *b->scr.events);
        if (b->scr.events == 0) { free(bytes); free(b); return EZ2_BGA_ERR_MEM; }
        b->scr.count = 1;
        b->scr.has_magic = 1;
        b->scr.is_vcqf = 1;
        b->scr.section_count[0] = 1;
        b->scr.events[0].tick = 0;
        b->scr.events[0].type = EZ2_SCR_LOOP;
        b->scr.events[0].section = 0;
        slash = strrchr(scr_path, '/');
        snprintf(b->scr.events[0].name, sizeof b->scr.events[0].name, "%s",
                 slash ? slash + 1 : scr_path);
    }
    free(bytes);
    scene_finish(b, scr_path);
    *out = b;
    return EZ2_BGA_OK;
}

int ez2_bga_open_scr(const ez2_scr *scr, const char *scr_path, ez2_bga **out)
{
    ez2_bga *b;

    if (scr == 0 || scr_path == 0 || out == 0)
        return EZ2_BGA_ERR_ARG;
    *out = 0;
    b = (ez2_bga *)calloc(1, sizeof *b);
    if (b == 0)
        return EZ2_BGA_ERR_MEM;
    if (ez2_scr_copy(scr, &b->scr) != EZ2_SCR_OK) {
        free(b);
        return EZ2_BGA_ERR_MEM;
    }
    scene_finish(b, scr_path);
    *out = b;
    return EZ2_BGA_OK;
}

void ez2_bga_set_rect(ez2_bga *b, int x, int y, int w, int h)
{
    if (b && b->bm3)
        ez2_bm3_scene_set_rect(b->bm3, x, y, w, h);
}

void ez2_bga_hit(ez2_bga *b, unsigned int lane_mask)
{
    if (b && b->bm3)
        ez2_bm3_scene_hit(b->bm3, lane_mask);
}

void ez2_bga_miss(ez2_bga *b)
{
    if (b && b->bm3)
        ez2_bm3_scene_miss(b->bm3);
#ifdef EZ2_HAVE_VIDEO
    if (b && b->pics)
        b->pics->missed = 1;
#endif
}

void ez2_bga_retime(ez2_bga *b, double (*chart_ms)(void *ctx, unsigned int tick),
                    void *ctx)
{
    int i;

    if (b == 0 || b->scr.is_1st != 1)
        return;
    ez2_scr_retime(&b->scr, chart_ms, ctx);
    b->last_tick = 0;
    for (i = 0; i < b->scr.count; i++)
        if (b->scr.events[i].tick > b->last_tick)
            b->last_tick = b->scr.events[i].tick;
}

void ez2_bga_judge(ez2_bga *b, int game_grade, double seconds)
{
    unsigned now;
    int slot;

    if (b == 0 || !b->scr.is_1st)
        return;
    if (seconds < 0.0)
        seconds = 0.0;
    now = (unsigned)(seconds * 60.0);       /* f102118: elapsed ms * 0.06 */
    /* `f102118 - f10353c >= 10`, then COOL-or-better restarts slot 1
     * (m41b2f0(1)) and a MISS slot 2 (m41b2f0(2)); a FAIL does neither. */
    if (now < b->judge_at + 10u)
        return;
    if (game_grade >= 4)
        slot = 1;
    else if (game_grade == 1)
        slot = 2;
    else
        return;
    b->restart[slot] = now;
    b->judge_at = now;
}

void ez2_bga_set_bar_seconds(ez2_bga *b, double seconds)
{
    if (b)
        b->bm3_bar_seconds = seconds;
    if (b && b->bm3)
        ez2_bm3_scene_set_bar_seconds(b->bm3, seconds);
}

void ez2_bga_set_bar_times(ez2_bga *b, const double *seconds, int n)
{
    if (b == 0)
        return;
    free(b->bm3_bars);
    b->bm3_bars = 0;
    b->bm3_nbars = 0;
    if (n > 0 && seconds) {
        b->bm3_bars = (double *)malloc((size_t)n * sizeof *b->bm3_bars);
        if (b->bm3_bars) {
            memcpy(b->bm3_bars, seconds, (size_t)n * sizeof *b->bm3_bars);
            b->bm3_nbars = n;
        }
    }
    if (b->bm3)
        ez2_bm3_scene_set_bars(b->bm3, b->bm3_bars, b->bm3_nbars);
}

void ez2_bga_set_texture_dir(ez2_bga *b, const char *dir)
{
    if (b == 0)
        return;
    snprintf(b->over, sizeof b->over, "%s", dir ? dir : "");
}

/* A SONG'S BACKGROUND IS EITHER A SCENE OR A MOVIE, and measuring the library
 * is what says so: 283 songs have a `bg/<song>/` scene, 152 have a
 * `video/<song>/<song>.spv` movie, and only THREE have both. So this tries
 * each and carries whatever it finds - drawing the movie behind the clips
 * covers the three without needing a rule about them.
 *
 * The path is the original's own: `%s\Video\%s\%s.spv` @0x48e27c, whose
 * three fields are the working directory and the song name twice (@0x46b93e).
 */
int ez2_bga_open(const char *root, const char *song, ez2_bga **out)
{
    char dir[1024], scr[2048], leaf[256];
    ez2_bga *b = 0;
    int rc;

    if (root == 0 || song == 0 || out == 0)
        return EZ2_BGA_ERR_ARG;
    *out = 0;

    if (ez2_vfs_path(dir, sizeof dir, root, "bg", song, (const char *)0)) {
        snprintf(leaf, sizeof leaf, "%s.scr", song);
        if (ez2_vfs_child(dir, leaf, scr, sizeof scr) ||
            /* a folder whose scene is not named after it still has one */
            ez2_vfs_child_ext(dir, ".scr", scr, sizeof scr)) {
            rc = ez2_bga_open_file(scr, &b);
            if (rc != EZ2_BGA_OK && rc != EZ2_BGA_ABSENT)
                return rc;
        }
    }

#ifdef EZ2_HAVE_VIDEO
    if (ez2_vfs_path(dir, sizeof dir, root, "video", song, (const char *)0)) {
        char vpath[2048];

        snprintf(leaf, sizeof leaf, "%s.spv", song);
        if (ez2_vfs_child(dir, leaf, vpath, sizeof vpath) ||
            ez2_vfs_child_ext(dir, ".spv", vpath, sizeof vpath)) {
            ez2_videoplay *v = open_play(vpath);

            if (v) {
                if (b == 0) {
                    b = (ez2_bga *)calloc(1, sizeof *b);
                    if (b == 0) { ez2_videoplay_close(v); return EZ2_BGA_ERR_MEM; }
                    {
                        int i;
                        for (i = 0; i < EZ2_SCR_SECTIONS; i++)
                            b->sec[i].event = b->pre[i].event = -1;
                    }
                }
                b->vid = v;
            }
        }
    }
#endif

    if (b == 0)
        return EZ2_BGA_ABSENT;
    *out = b;
    return EZ2_BGA_OK;
}

void ez2_bga_close(ez2_bga *b)
{
    int i;

    if (b == 0)
        return;
    for (i = 0; i < EZ2_SCR_SECTIONS; i++) {
        free_section(&b->sec[i]);
        free_section(&b->pre[i]);
    }
    for (i = 0; i < b->cache_n; i++)
        free_section(&b->cache[i]);
    free(b->cache);
    table_free(&b->textures);           /* after every section that borrowed */
    free(b->failed);
    if (b->bm3)
        ez2_bm3_scene_close(b->bm3);
    if (b->bm3_next)
        ez2_bm3_scene_close(b->bm3_next);
    free(b->bm3_chg);
    free(b->bm3_bars);
    if (b->have_scene)
        ez2_scr_free(&b->scr);
#ifdef EZ2_HAVE_VIDEO
    if (b->vidtex)
        ezTextureFree(b->vidtex);
    if (b->vid)
        ez2_videoplay_close(b->vid);
    pics_free(b->pics);
#endif
    free(b);
}

void ez2_bga_draw(ez2_bga *b, double seconds)
{
    int live[EZ2_SCR_SECTIONS];
    unsigned int tick;
    int i;
#ifdef EZ2_HAVE_VIDEO
    int vgot;
#endif

    if (b == 0)
        return;
    b->drawn = b->missing = 0;
    if (seconds < 0.0)
        seconds = 0.0;
    if (b->bm3) {
        bm3_apply_changes(b, seconds);
        ez2_bm3_scene_draw(b->bm3, seconds);
        b->drawn = ez2_bm3_scene_drawn(b->bm3);
        return;
    }
    tick = (unsigned int)(seconds * 60.0);   /* a .scr tick is a 60 Hz frame */

#ifdef EZ2_HAVE_VIDEO
    if (b->pics) {
        b->drawn = pics_draw(b->pics, seconds);
        return;
    }
    /* BEHIND EVERYTHING, and stretched: every .spv in the library is 256x256
     * while the screen is 640x480, which is what the game does too - its
     * placeholder for this layer is Video_Blank_256.bmp. */
    /* ...its first picture uploaded before it is due: a texture is made */
    if (b->vid && g_ahead && b->vidtex == 0 && seconds < b->vid_start &&
        ez2_videoplay_at(b->vid, 0.0) > 0)
        b->vidtex = ezTextureFromPixels(ez2_videoplay_pixels(b->vid),
                                        ez2_videoplay_width(b->vid),
                                        ez2_videoplay_height(b->vid));
    if (b->vid && seconds >= b->vid_start &&
        (vgot = ez2_videoplay_at(b->vid, seconds - b->vid_start)) >= 0) {
        const unsigned char *px = ez2_videoplay_pixels(b->vid);

        if (px) {
            static const float uv[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
            float xy[8];

            /* uploaded when a frame came, not on every draw: a 30 fps movie
             * on a 60 Hz screen sent every frame twice (PERF-REVIEW.md P9) */
            if (b->vidtex == 0)
                b->vidtex = ezTextureFromPixels(px, ez2_videoplay_width(b->vid),
                                                ez2_videoplay_height(b->vid));
            else if (vgot > 0)
                ezTextureUpdate(b->vidtex, px);

            xy[0] = 0.0f;   xy[1] = 0.0f;     /* TL */
            xy[2] = 640.0f; xy[3] = 0.0f;     /* TR */
            xy[4] = 640.0f; xy[5] = 480.0f;   /* BR */
            xy[6] = 0.0f;   xy[7] = 480.0f;   /* BL */

            ezSetCombiner(0);
            ezBindTexture(0, b->vidtex);
            ezDrawQuad(xy, uv, 0xffffffff);
            ezBindTexture(0, 0);
            b->drawn++;
        }
    }
#endif

    if (!b->have_scene)
        return;

    ez2_scr_state_at(&b->scr, tick, live);

    for (i = 0; i < EZ2_SCR_SECTIONS; i++) {
        const ez2_scr_event *e;

        if (live[i] < 0) {
            free_section(&b->sec[i]);       /* a type-1 record stops a section */
            continue;
        }
        e = &b->scr.events[live[i]];
        if (!EZ2_SCR_IS_STR(e->type)) {
            /* Types 4 and 5 are the flag and cloth-mesh DECORATIONS
             * (scr.h) - textured 3D ornaments, not clips. The port does
             * not render them; count each once so the tools can say so
             * rather than pretending the record is not there. */
            if (b->sec[i].event != live[i]) {
                free_section(&b->sec[i]);
                b->sec[i].event = live[i];
                b->decorations++;
            }
            continue;
        }

        if (b->sec[i].event != live[i]) {
            free_section(&b->sec[i]);
            if (b->cache && live[i] < b->cache_n && b->cache[live[i]].event == live[i]) {
                /* preloaded at stage load: nothing to read or decode now */
                section_move(&b->sec[i], &b->cache[live[i]]);
            } else if (b->pre[i].event == live[i]) {
                /* the lead was long enough or not: finish what is left */
                int late = 0;

                while (section_load_step(b->dir, b->over, &b->pre[i]))
                    late++;
                if (getenv("EZ2_TRACE_TEXTURES"))
                    fprintf(stderr, "bga: section %d takes record %d prefetched"
                            " (%d cell%s loaded late)\n", i, live[i], late,
                            late == 1 ? "" : "s");
                section_move(&b->sec[i], &b->pre[i]);
            } else if (!load_section(b, &b->sec[i], e, live[i])) {
                b->missing++;
                continue;
            }
        }
        /* and look ahead: open the next record early, one texture a frame */
        {
            int nx = next_str_event(&b->scr, i, tick);

            if (nx >= 0 && b->scr.events[nx].tick - tick <= PREFETCH_TICKS &&
                !(b->cache && nx < b->cache_n && b->cache[nx].event == nx)) {
                if (b->pre[i].event != nx) {
                    free_section(&b->pre[i]);
                    if (!section_open(b, &b->pre[i], &b->scr.events[nx], nx))
                        free_section(&b->pre[i]);
                }
                if (b->pre[i].event == nx)
                    section_load_step(b->dir, b->over, &b->pre[i]);
            }
        }
        /* A .scr tick and a .str frame are both 60 Hz, so a clip's frame is
         * simply how long it has been running. The player loops or
         * finishes BY ITS OWN RULE (ez2/strplay.h): a type-3 record's clip
         * rewinds once every row has retired, a type-2's goes dark then
         * and stays dark until the section's next record. The header's
         * frame count plays no part - the engine never reads it for this,
         * and using it here made a clip whose keys stop short of it hang
         * on black, and one whose keys run past it cut early. */
        {
            /* a 1st-format judgement swap re-attached this clip later than
             * its record (ez2_bga_judge) */
            unsigned start = e->tick;

            if (b->scr.is_1st && b->restart[i] > start && b->restart[i] <= tick)
                start = b->restart[i];
            ez2_str_player_seek(&b->sec[i].play, (int)(tick - start));
        }
        {   /* the theme editor's hit boxes: which section and record drew */
            char tag[160];
            snprintf(tag, sizeof tag, "scr:%d:%d:%s", i, live[i], e->name);
            ezDrawListTag(tag);
        }
        if (section_draw(&b->sec[i], 0.0f, 0.0f) > 0)
            b->drawn++;
        ezDrawListTag(0);
    }
}

int ez2_bga_preload(ez2_bga *b, int *clips, int *textures)
{
    int i, L, nclips = 0, ntex = 0;

    if (clips) *clips = 0;
    if (textures) *textures = 0;
    if (b == 0 || !b->have_scene || b->scr.count <= 0)
        return 0;
    if (b->cache == 0) {
        b->cache = (Section *)calloc((size_t)b->scr.count, sizeof *b->cache);
        if (b->cache == 0)
            return 0;
        b->cache_n = b->scr.count;
        for (i = 0; i < b->cache_n; i++)
            b->cache[i].event = -1;
    }
    for (i = 0; i < b->cache_n; i++) {
        const ez2_scr_event *e = &b->scr.events[i];
        Section *s = &b->cache[i];

        if (!EZ2_SCR_IS_STR(e->type) || s->event == i)
            continue;
        if (!section_open(b, s, e, i)) {
            free_section(s);
            continue;
        }
        section_load_textures(b->dir, b->over, s);
        nclips++;
        for (L = 0; L < s->clip.layer_count; L++)
            ntex += s->layers[L].count;
    }
    if (clips) *clips = nclips;
    if (textures) *textures = ntex;
    return 1;
}


/* ---- the beatmania III change schedule ---------------------------------- */

static void bm3_open_next(ez2_bga *b)
{
    if (b->bm3_next || b->bm3_chg_at >= b->bm3_nchg)
        return;
    if (!ez2_bm3_scene_open_deferred(b->bm3_chg[b->bm3_chg_at].path,
                                     &b->bm3_next))
        b->bm3_next = 0;
}

/* Bring the next scene's pages in, a page a frame (decoded on a thread of its
 * own, scene/bm3bga.c). When the change is DUE and the scene is not in yet -
 * a schedule with two changes a couple of bars apart, or a virtual clock
 * (--fast) running ahead of the loader - it is finished there and then, so
 * the change lands on its frame. */
static void bm3_step_next(ez2_bga *b, double seconds)
{
    if (b->bm3_next == 0 || b->bm3_chg_at >= b->bm3_nchg)
        return;
    if (seconds >= b->bm3_chg[b->bm3_chg_at].at)
        ez2_bm3_scene_finish(b->bm3_next);
    else
        ez2_bm3_scene_load_step(b->bm3_next);
}

static void bm3_apply_changes(ez2_bga *b, double seconds)
{
    if (b->bm3_nchg <= 0)
        return;

    bm3_open_next(b);
    bm3_step_next(b, seconds);

    /* A CHANGE ONLY HAPPENS WHEN THE NEXT SCENE IS READY. Swapping to a
     * half-loaded one would show a background with holes in it, which is worse
     * than the old one staying a moment longer; the schedule is not so tight
     * that a frame or two matters. */
    while (b->bm3_chg_at < b->bm3_nchg &&
           seconds >= b->bm3_chg[b->bm3_chg_at].at &&
           b->bm3_next != 0 && ez2_bm3_scene_ready(b->bm3_next)) {
        ez2_bm3_scene_close(b->bm3);
        b->bm3 = b->bm3_next;
        b->bm3_next = 0;
        b->bm3_chg_at++;
        ez2_bm3_scene_set_bar_seconds(b->bm3, b->bm3_bar_seconds);
        ez2_bm3_scene_set_bars(b->bm3, b->bm3_bars, b->bm3_nbars);
        /* ITS CLOCK STARTS AT THE CHANGE, not at the song's 0: drawing it
         * with the song's time ran a scene that comes in at 30 s through 30 s
         * of its program in one frame, so it arrived half-way through - a
         * picture the arcade shows a bar or ten later, and setup that should
         * have played out in front of the player already over. The SCHEDULED
         * time, not this frame's, so a frame of lateness does not shift it. */
        ez2_bm3_scene_set_origin(b->bm3, b->bm3_chg[b->bm3_chg_at - 1].at);
        ez2_bm3_scene_set_trace(b->bm3, b->bm3_trace);
        if (b->bm3_trace)
            fprintf(stderr, "CHANGE at %.3f s -> %s\n", seconds,
                    b->bm3_chg[b->bm3_chg_at - 1].path);
        bm3_open_next(b);
    }
}

int ez2_bga_add_change(ez2_bga *b, double seconds, const char *scene_path)
{
    if (b == 0 || scene_path == 0 || scene_path[0] == 0)
        return 0;
    if (b->bm3_nchg >= b->bm3_chg_cap) {
        int cap = b->bm3_chg_cap ? b->bm3_chg_cap * 2 : 8;
        void *p = realloc(b->bm3_chg, (size_t)cap * sizeof *b->bm3_chg);

        if (p == 0)
            return 0;
        b->bm3_chg = p;
        b->bm3_chg_cap = cap;
    }
    b->bm3_chg[b->bm3_nchg].at = seconds;
    snprintf(b->bm3_chg[b->bm3_nchg].path,
             sizeof b->bm3_chg[b->bm3_nchg].path, "%s", scene_path);
    b->bm3_nchg++;
    return 1;
}

void ez2_bga_set_trace(ez2_bga *b, int on)
{
    if (b == 0)
        return;
    b->bm3_trace = on;
    if (b->bm3)
        ez2_bm3_scene_set_trace(b->bm3, on);
}

int    ez2_bga_drawn(const ez2_bga *b)   { return b ? b->drawn : 0; }
int    ez2_bga_missing(const ez2_bga *b) { return b ? b->missing : 0; }
int    ez2_bga_decorations(const ez2_bga *b) { return b ? b->decorations : 0; }

/* ---- a bare clip, for the flavour screens --------------------------------
 *
 * The mode intro and the game over are single .str clips played full screen
 * (DrawModeIntroDirector @0x46a260, the gameover directory's own clip), so
 * they need the section machinery without a scene around it. */
struct ez2_bga_clip {
    char    dir[1024];
    Section s;
    /* the scene tracer's (ez2/scenetrace.h): the game path this clip stands
     * for, and whether its first draw has been recorded */
    char    tpath[1024];
    int     tdrawn;
    /* the file it was read from, for the inspector's hot reload */
    char    fpath[1024];
    /* a theme's standing offset for this clip (ez2_bga_clip_set_offset) */
    float   ox, oy;
    /* and its widescreen anchor + 1 (ez2_bga_clip_set_anchor); 0 = the screen's */
    int     anchor;
    ClipMovie *movie;           /* the HD pack's, or 0 */
};

/* THE INSPECTOR'S RELOAD (platform/common/ezinspect.h): the clip's file
 * re-read and re-parsed - a .str or a .str.json alike, ez2_str_parse tells
 * them apart - its textures reloaded, and the new section swapped in under
 * the SAME handle, so the screen that holds it keeps drawing and sees the
 * edit. The player restarts from frame 0; every caller seeks by frame each
 * draw, so nothing else notices. Returns 1 on success; a file that no
 * longer parses leaves the clip as it was. */
/* `fresh.clip` is a parsed clip the section now owns; swap it in under the
 * SAME handle, keeping the textures whose cells did not change. Frees
 * `fresh` and returns 0 if it cannot, leaving the clip as it was. */
static int clip_swap_in(ez2_bga_clip *c, Section *fresh_in)
{
    Section fresh = *fresh_in;

    memset(fresh_in, 0, sizeof *fresh_in);
    /* what the clip already holds, kept (section_adopt_textures); the rest
     * arrives as the draws ask for it, as at open (O8) */
    if (!section_alloc_layers(&fresh))
        return 0;
    section_adopt_textures(&fresh, &c->s);
    if (!ez2_str_player_init(&fresh.play, &fresh.clip, 0)) {
        free_section(&fresh);
        return 0;
    }
    free_section(&c->s);
    /* section_move, not a raw copy: the player BORROWS its clip pointer
     * (ez2/strplay.h - "must outlive the player"), so a struct copy would
     * leave it pointing at this function's local and the reloaded clip
     * would draw nothing at all. */
    section_move(&c->s, &fresh);
    return 1;
}

static int clip_reload(void *handle)
{
    ez2_bga_clip *c = (ez2_bga_clip *)handle;
    Section fresh;
    unsigned char *bytes;
    size_t n = 0;

    if (c == 0 || c->fpath[0] == 0)
        return 0;
    memset(&fresh, 0, sizeof fresh);
    bytes = ez2_file_read(c->fpath, &n);
    if (bytes == 0)
        return 0;
    if (ez2_str_parse(bytes, n, &fresh.clip) != EZ2_STR_OK) {
        free(bytes);
        return 0;
    }
    free(bytes);
    return clip_swap_in(c, &fresh);
}

/* The folder a clip's textures resolve from: the one its path names. */
static void clip_set_dir(ez2_bga_clip *c, const char *path)
{
    size_t i, cut = 0;

    for (i = 0; path[i]; i++)
        if (path[i] == '/' || path[i] == '\\')
            cut = i;
    if (cut > 0 && cut < sizeof c->dir)
        snprintf(c->dir, sizeof c->dir, "%.*s", (int)cut, path);
    else
        snprintf(c->dir, sizeof c->dir, ".");
}

static void clip_trace(const char *ev, const ez2_bga_clip *c, const char *more)
{
    char q[1100], f[1300];

    if (!ez2_scenetrace_on())
        return;
    ez2_scenetrace_quote(c->tpath, q, (int)sizeof q);
    snprintf(f, sizeof f, "\"path\":%s%s%s", q, more ? "," : "", more ? more : "");
    ez2_scenetrace_event(ev, f);
}

/* The rest of an open, for a clip `c` whose c->s.clip is parsed and whose
 * dir is set: `file` is the file it was read from ("" for a clip from
 * memory, which the inspector then neither lists nor reloads). */
static ez2_bga_clip *clip_finish(ez2_bga_clip *c, const char *path, const char *file);

ez2_bga_clip *ez2_bga_clip_open(const char *str_path)
{
    ez2_bga_clip *c = (ez2_bga_clip *)calloc(1, sizeof *c);
    unsigned char *bytes;
    size_t n = 0;

    if (c == 0)
        return 0;
    clip_set_dir(c, str_path);

    bytes = ez2_file_read(str_path, &n);
    if (bytes == 0) {
        free(c);
        return 0;
    }
    if (ez2_str_parse(bytes, n, &c->s.clip) != EZ2_STR_OK) {
        free(bytes);
        free(c);
        return 0;
    }
    free(bytes);
    return clip_finish(c, str_path, str_path);
}

ez2_bga_clip *ez2_bga_clip_open_str(const ez2_str *s, const char *path)
{
    ez2_bga_clip *c;

    if (s == 0 || path == 0)
        return 0;
    c = (ez2_bga_clip *)calloc(1, sizeof *c);
    if (c == 0)
        return 0;
    clip_set_dir(c, path);
    if (ez2_str_copy(s, &c->s.clip) != EZ2_STR_OK) {
        free(c);
        return 0;
    }
    return clip_finish(c, path, "");
}

int ez2_bga_clip_reload_str(ez2_bga_clip *c, const ez2_str *s)
{
    Section fresh;

    if (c == 0 || s == 0)
        return 0;
    memset(&fresh, 0, sizeof fresh);
    if (ez2_str_copy(s, &fresh.clip) != EZ2_STR_OK)
        return 0;
    return clip_swap_in(c, &fresh);
}

/* The section's view of the movie: which rows, which frame. Set at each draw,
 * since a reload swaps the section. */
static void clip_movie_set(ez2_bga_clip *c, int frame)
{
    if (c->movie == 0)
        return;
    c->s.movie = c->movie;
    c->s.movie_row = c->movie->row;
    c->s.movie_end = c->movie->end;
    c->s.movie_frame = frame;
}

static ez2_bga_clip *clip_finish(ez2_bga_clip *c, const char *path, const char *file)
{
    /* NO TEXTURES YET (O8): the arrays are sized and every cell is 0. The
     * draw loads the cell its frame names and one more besides, so a clip
     * is ready in milliseconds and a caller that only ever draws one frame
     * - a thumbnail - reads one picture instead of the whole flipbook.
     * Title.str went from 730 ms to open to 8. */
    if (!section_alloc_layers(&c->s)) {
        free(c);
        return 0;
    }
    snprintf(c->fpath, sizeof c->fpath, "%s", file);
    ez2_scenetrace_path(path, c->tpath, (int)sizeof c->tpath);
    if (ez2_scenetrace_on()) {
        char more[96];
        snprintf(more, sizeof more, "\"layers\":%d,\"frames\":%d,\"fps\":%d",
                 c->s.clip.layer_count, c->s.clip.frame_count, c->s.clip.fps);
        clip_trace("clip_open", c, more);
    }
    if (c->fpath[0]) {
        ezInspectSetReloader(clip_reload);
        ezInspectClipOpen(c, c->tpath, c->fpath, c->s.clip.layer_count, c->s.clip.frame_count);
    }
    /* ONE-SHOT, like attach's flag 0: a caller that runs its frame past
     * the last key sees the clip go dark and STAY dark, which is what the
     * stateless drawer did and what every caller was written against - the
     * in-game effector panel lets its frame run on to 9999 so the .str's
     * own tail slides the panel away, and with the player looping here it
     * popped back up every period (the owner, 2026-09-05). A caller that
     * wants a loop takes the frame modulo ez2_bga_clip_frames, as they all
     * do; the rewind from a smaller frame replays from the start. */
    if (!ez2_str_player_init(&c->s.play, &c->s.clip, 0)) {
        free_section(&c->s);
        free(c);
        return 0;
    }
    c->movie = clip_movie_open(path);
    clip_movie_set(c, 0);
    return c;
}

int ez2_bga_clip_frames(const ez2_bga_clip *c)
{
    /* NOT the header's frame_count: the clip is over when its last row
     * retires, which is the largest last-key time over the rows, and a
     * looping chart restarts THERE (m403940 calls reset() on isDone()).
     * Common\Pressstart.str is the tell - a 240-frame header whose every
     * key is at 60 or below, so the prompt blinks once a second and not
     * once every four. */
    int L, last = -1;

    if (c == 0)
        return 0;
    for (L = 0; L < c->s.clip.layer_count; L++) {
        int n = layer_last_frame(&c->s.clip.layers[L]);

        if (n > last)
            last = n;
    }
    return last > 0 ? last : c->s.clip.frame_count;
}

/* THE LOOP IS ONE FRAME LONGER THAN THE CLIP. m403940 @0x403940 ticks a
 * chart, and only on the NEXT tick does isDone() (every row retired, i.e.
 * the tick that reached the last key) reset it - so the state at the last
 * key is drawn once, and then frame 0. Measured on the original (tools/
 * oracle, 2026-09-08): Title.str's flipbook, two frames an image, holds
 * image 0 for THREE frames at the wrap (chart frames 300, 0, 1);
 * songselect_layout.str's `loop` layer the same at 301; Title_Intro\
 * Coin.str shows its frame 0 once more after 0..118. A looping draw takes
 * `frame % ez2_bga_clip_period()`, and frame == ez2_bga_clip_frames() is
 * the last key's own picture. */
int ez2_bga_clip_period(const ez2_bga_clip *c)
{
    int n = ez2_bga_clip_frames(c);

    return n > 0 ? n + 1 : 0;
}

/* The engine's setCell (@0x402910's texture form): the intro clip's layers
 * 4 and 5 carry the MODE'S own text plate, stored into slot 0 of each by
 * the matched constructor @0x46a260. The image path goes through
 * ezTextureLoad, so the platform's case and .bmp->.abm fallbacks apply. */
/* Store `t` into a cell. `lent` = the caller keeps ownership (the FX panel's
 * digit cache, ez2play/select.c) and the clip will neither free it nor free
 * it on replacement; 0 = the clip owns it, as every path-loaded cell. */
static int clip_store(ez2_bga_clip *c, int layer, int slot, EzTexture *t, int lent)
{
    LayerTex *lt;

    lt = &c->s.layers[layer];
    /* A caller may store into a slot the clip itself never declared - the
     * intro's mode plate goes into slot 0 of a layer with no texture list
     * at all - so the array grows here rather than being clamped. */
    if (slot >= lt->cap) {
        int ncap = slot + 1;
        EzTexture **nt = (EzTexture **)realloc(lt->tex,
                                               (size_t)ncap * sizeof *nt);

        unsigned char *nl;

        if (nt == 0) {
            if (!lent) ezTextureFree(t);
            return 0;
        }
        memset(nt + lt->cap, 0, (size_t)(ncap - lt->cap) * sizeof *nt);
        lt->tex = nt;
        nl = (unsigned char *)realloc(lt->lent, (size_t)ncap);
        if (nl == 0) {
            if (!lent) ezTextureFree(t);
            return 0;
        }
        memset(nl + lt->cap, 0, (size_t)(ncap - lt->cap));
        lt->lent = nl;
        lt->cap = ncap;
    }
    if (lt->lent == 0) {
        lt->lent = (unsigned char *)calloc((size_t)(lt->cap > 0 ? lt->cap : 1), 1);
        if (lt->lent == 0) {
            if (!lent) ezTextureFree(t);
            return 0;
        }
    }
    if (slot < lt->count && lt->tex[slot] && !lt->lent[slot])
        ezTextureFree(lt->tex[slot]);
    while (lt->count <= slot)
        lt->tex[lt->count++] = 0;
    lt->tex[slot]  = t;
    lt->lent[slot] = (unsigned char)(lent != 0);
    /* AND ITS UV: a stored cell is a whole picture. This used to come from
     * the eager load that had already filled the slot; with the lazy load
     * (O8) the slot was never loaded, so an unset {0,0,0,0} sampled nothing
     * and the mode intro's mode plate drew as empty. */
    if (lt->cell_uv && slot < lt->cap) {
        lt->cell_uv[slot][0] = 0.0f;
        lt->cell_uv[slot][1] = 0.0f;
        lt->cell_uv[slot][2] = 1.0f;
        lt->cell_uv[slot][3] = 1.0f;
    }
    return 1;
}

int ez2_bga_clip_set_texture(ez2_bga_clip *c, int layer, int slot,
                             const char *image_path)
{
    EzTexture *t;

    if (c == 0 || layer < 0 || layer >= c->s.clip.layer_count || slot < 0)
        return 0;
    t = ezTextureLoad(image_path);
    if (t == 0)
        return 0;
    return clip_store(c, layer, slot, t, 0);
}

int ez2_bga_clip_set_texture_ref(ez2_bga_clip *c, int layer, int slot,
                                 EzTexture *t)
{
    if (c == 0 || layer < 0 || layer >= c->s.clip.layer_count || slot < 0 || t == 0)
        return 0;
    return clip_store(c, layer, slot, t, 1);
}

EzTexture *ez2_bga_clip_swap_texture(ez2_bga_clip *c, int layer, int slot, EzTexture *t)
{
    LayerTex *lt;
    EzTexture *was;

    if (c == 0 || t == 0 || layer < 0 || layer >= c->s.clip.layer_count || slot < 0)
        return t;
    lt = &c->s.layers[layer];
    if (slot >= lt->cap || lt->tex[slot] == 0 || (lt->lent && lt->lent[slot]))
        return t;
    was = lt->tex[slot];
    lt->tex[slot] = t;
    return was;
}

void ez2_bga_clip_draw(ez2_bga_clip *c, int frame)
{
    ez2_bga_clip_draw_at(c, frame, 0.0f, 0.0f);
}

void ez2_bga_clip_draw_faded(ez2_bga_clip *c, int frame, float much)
{
    g_fade = much;
    ez2_bga_clip_draw(c, frame);
    g_fade = 1.0f;
}

int ez2_bga_clip_reload_from(ez2_bga_clip *c, const char *str_path)
{
    char keep_f[1024], keep_d[1024], keep_t[1024];

    if (!c || !str_path || !str_path[0])
        return 0;
    memcpy(keep_f, c->fpath, sizeof keep_f);
    memcpy(keep_d, c->dir, sizeof keep_d);
    memcpy(keep_t, c->tpath, sizeof keep_t);
    snprintf(c->fpath, sizeof c->fpath, "%s", str_path);
    clip_set_dir(c, str_path);
    ez2_scenetrace_path(str_path, c->tpath, (int)sizeof c->tpath);
    if (!clip_reload(c)) {
        memcpy(c->fpath, keep_f, sizeof c->fpath);
        memcpy(c->dir, keep_d, sizeof c->dir);
        memcpy(c->tpath, keep_t, sizeof c->tpath);
        return 0;
    }
    ezInspectClipClose(c);
    ezInspectClipOpen(c, c->tpath, c->fpath, c->s.clip.layer_count, c->s.clip.frame_count);
    return 1;
}

void ez2_bga_clip_refresh_offsets(ez2_bga_clip *c)
{
    int L, t;
    if (!c || !g_tex_offset_hook)
        return;
    for (L = 0; L < c->s.clip.layer_count; L++)
        for (t = 0; t < c->s.layers[L].cap; t++) {      /* sparse (O8) */
            EzTexture *tx = c->s.layers[L].tex[t];
            float x = 0, y = 0;
            if (!tx) continue;
            if (!g_tex_offset_hook(ezTextureName(tx), &x, &y))
                x = y = 0.0f;
            ezTextureSetOffset(tx, x, y);
        }
}

void ez2_bga_clip_set_offset(ez2_bga_clip *c, float x, float y)
{
    if (c) {
        c->ox = x;
        c->oy = y;
    }
}

void ez2_bga_clip_set_anchor(ez2_bga_clip *c, int anchor_plus_one)
{
    if (c)
        c->anchor = anchor_plus_one;
}

void ez2_bga_clip_draw_at(ez2_bga_clip *c, int frame, float dx, float dy)
{
    if (c == 0)
        return;
    if (c->anchor > 0) {
        /* a theme's anchor for the whole clip (decision 9): every layer,
         * masks with their plates, moves together */
        int a = c->anchor;
        c->anchor = 0;
        ezPushAnchor(a - 1);
        ez2_bga_clip_draw_at(c, frame, dx, dy);
        ezPopAnchor();
        c->anchor = a;
        return;
    }
    dx += c->ox;
    dy += c->oy;
    if (!c->tdrawn && ez2_scenetrace_on()) {
        char more[96];
        c->tdrawn = 1;
        snprintf(more, sizeof more, "\"clipframe\":%d,\"dx\":%g,\"dy\":%g", frame, dx, dy);
        clip_trace("clip_draw", c, more);
    }
    ezInspectClipDraw(c, frame, dx, dy);
    ez2_str_player_seek(&c->s.play, frame);
    clip_movie_set(c, frame);
    /* the cells this frame draws, and ONE more of the rest per draw, so a
     * clip that plays has its flipbook in well before it needs it (O8; the
     * scene's sections are filled by its own prefetch instead) */
    section_ensure_cells(c->dir, 0, &c->s);
    section_load_step(c->dir, 0, &c->s);
    ezDrawListTag(c->tpath);            /* the theme editor's hit boxes */
    section_draw(&c->s, dx, dy);
    ezDrawListTag(0);
}

int ez2_bga_clip_row(ez2_bga_clip *c, int frame, int layer, struct ez2_str_key *out,
                     int *tex_w, int *tex_h)
{
    const ez2_str_key *d;
    int cell;

    if (tex_w) *tex_w = 0;
    if (tex_h) *tex_h = 0;
    if (!c || layer < 0 || layer >= c->s.clip.layer_count)
        return 0;
    ez2_str_player_seek(&c->s.play, frame);
    d = ez2_str_player_row(&c->s.play, layer);
    if (!d)
        return 0;
    if (out)
        *out = *d;
    cell = (int)d->texture_id;
    if (cell >= 0 && cell < c->s.layers[layer].count && c->s.layers[layer].tex[cell])
        ezTextureSize(c->s.layers[layer].tex[cell], tex_w, tex_h);
    return 1;
}

int ez2_bga_clip_blit(ez2_bga_clip *c, int frame, int layer, ez2_bga_blit *out)
{
    const ez2_str_key *d;

    if (!c || !out || layer < 0 || layer >= c->s.clip.layer_count)
        return 0;
    ez2_str_player_seek(&c->s.play, frame);
    section_ensure_cells(c->dir, 0, &c->s);
    d = ez2_str_player_row(&c->s.play, layer);
    if (!d)
        return 0;
    if (layer == 0) {
        /* the clear colour (section_draw): the whole screen, opaque */
        memset(out, 0, sizeof *out);
        out->clear = 1;
        out->argb = 0xff000000u | (colour_byte(d->color[0]) << 16) |
                    (colour_byte(d->color[1]) << 8) | colour_byte(d->color[2]);
        out->src = 2;
        out->dst = 1;
        return 1;
    }
    return blit_of(&c->s.layers[layer], d, 0.0f, 0.0f, out);
}

int ez2_bga_clip_layers(const ez2_bga_clip *c)
{
    return c ? c->s.clip.layer_count : 0;
}

int ez2_bga_clip_load_all(ez2_bga_clip *c)
{
    /* Every cell now, the way a clip used to open (O8 made that lazy): for
     * a TOOL that asks "does this clip resolve?" - ez2bga --check, the
     * census - where "what this frame needed" is not the question. */
    if (c == 0)
        return 0;
    return section_load_textures(c->dir, 0, &c->s);
}

void ez2_bga_clip_textures(const ez2_bga_clip *c, int *have, int *want)
{
    int L, t, h = 0, w = 0;

    /* WANT is what the clip names, HAVE what is in - and with the lazy
     * load (O8) those differ until it has played: a caller that wants to
     * know whether the clip RESOLVES must draw it first (ez2bga --check
     * does), not read this at open. */
    if (c != 0)
        for (L = 0; L < c->s.clip.layer_count; L++) {
            w += c->s.clip.layers[L].texture_count;
            for (t = 0; t < c->s.layers[L].cap; t++)
                h += c->s.layers[L].tex[t] != 0;
        }
    if (have) *have = h;
    if (want) *want = w;
}

void ez2_bga_clip_free(ez2_bga_clip *c)
{
    if (c) {
        ezInspectClipClose(c);
        if (c->tpath[0] && ez2_scenetrace_on())
            clip_trace("clip_free", c, 0);
        clip_movie_free(c->movie);
        free_section(&c->s);
        free(c);
    }
}

/* ---- the looping video backdrop ------------------------------------------ */

struct ez2_bga_video {
#ifdef EZ2_HAVE_VIDEO
    ClipMovie *movie;           /* the HD pack's, in place of the rest */
    ez2_video *vid;
    EzTexture *tex;
    double     ticks;               /* the movie's place, in 60ths */
    double     base;               /* the loop's start on the caller's clock */
    double     duration;
#else
    int        unused;
#endif
};

ez2_bga_video *ez2_bga_video_open(const char *path)
{
#ifdef EZ2_HAVE_VIDEO
    ez2_video *v = 0;
    ez2_bga_video *b;

    b = (ez2_bga_video *)calloc(1, sizeof *b);
    if (b == 0)
        return 0;
    b->movie = clip_movie_open(path);
    if (b->movie == 0 && open_video(path, &v) != EZ2_VIDEO_OK) {
        free(b);
        return 0;
    }
    b->vid = v;
    b->duration = ez2_video_duration(v);
    if (ez2_scenetrace_on()) {
        char rel[1024], q[1100], f[1200];
        ez2_scenetrace_path(path, rel, (int)sizeof rel);
        ez2_scenetrace_quote(rel, q, (int)sizeof q);
        snprintf(f, sizeof f, "\"path\":%s,\"seconds\":%.3f", q, b->duration);
        ez2_scenetrace_event("video_open", f);
    }
    return b;
#else
    (void)path;
    return 0;
#endif
}

/* Put the frame that is already decoded on screen, at the design size, and
 * advance nothing. ez2_bga_video_draw is the per-frame call and it only draws
 * when the decoder actually produced a picture, so a caller that wants the
 * SAME frame drawn twice - a widescreen backdrop painting the gutters with a
 * scaled copy and the middle with the real one - has to ask for the second
 * pass explicitly rather than calling draw again. */
#ifdef EZ2_HAVE_VIDEO
static void video_blit(ez2_bga_video *b)
{
    static const float uv[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    float xy[8];

    if (b && b->movie) {
        clip_movie_draw(b->movie, b->ticks, 0.0f, 0.0f);
        return;
    }
    if (b == 0 || b->tex == 0)
        return;

    xy[0] = 0.0f;   xy[1] = 0.0f;
    xy[2] = 640.0f; xy[3] = 0.0f;
    xy[4] = 640.0f; xy[5] = 480.0f;
    xy[6] = 0.0f;   xy[7] = 480.0f;

    ezSetCombiner(0);
    ezBindTexture(0, b->tex);
    ezDrawQuad(xy, uv, 0xffffffff);
    ezBindTexture(0, 0);
}
#endif

void ez2_bga_video_redraw(ez2_bga_video *b)
{
#ifdef EZ2_HAVE_VIDEO
    video_blit(b);
#else
    (void)b;
#endif
}

/* Advance to `seconds` and refresh the texture; 1 when there is a picture
 * to show (see ez2_bga_video_draw for the loop and the error rule). */
#ifdef EZ2_HAVE_VIDEO
static int video_advance(ez2_bga_video *b, double seconds)
{
    double t;

    if (b && b->movie) {
        if (seconds < b->base)
            b->base = seconds;
        b->ticks = (seconds - b->base) * 60.0;
        return 1;
    }
    if (b == 0 || b->vid == 0)
        return 0;
    t = seconds - b->base;
    if (t < 0.0) {
        b->base = seconds;
        t = 0.0;
    }
    /* Loop by REWINDING, which is what ez2_video_rewind exists for; a small
     * margin keeps the last frame from strobing at the seam. */
    if (b->duration > 0.5 && t >= b->duration - 0.1) {
        ez2_video_rewind(b->vid);
        b->base = seconds;
        t = 0.0;
    }
    /* The blit stays INSIDE the guard: on a decode error the movie
     * disappears rather than freezing on the last good frame - the callers'
     * veils and fills are behind it for exactly that case. */
    {
        int got = ez2_video_advance(b->vid, t);

        if (got >= 0) {
            const unsigned char *px = ez2_video_pixels(b->vid);

            if (px) {
                if (b->tex == 0)
                    b->tex = ezTextureFromPixels(px, ez2_video_width(b->vid),
                                                 ez2_video_height(b->vid));
                else if (got > 0)       /* a new frame came */
                    ezTextureUpdate(b->tex, px);
            }
            return 1;
        }
    }
    return 0;
}
#endif

void ez2_bga_video_draw(ez2_bga_video *b, double seconds)
{
#ifdef EZ2_HAVE_VIDEO
    if (video_advance(b, seconds))
        video_blit(b);
#else
    (void)b;
    (void)seconds;
#endif
}

EzTexture *ez2_bga_video_frame(ez2_bga_video *b, double seconds)
{
#ifdef EZ2_HAVE_VIDEO
    if (!video_advance(b, seconds))
        return 0;
    if (b->movie) {
        ez2_movie_frame(b->movie->m, (long)(b->ticks * ez2_movie_fps(b->movie->m) / 60.0 + 0.001),
                        clip_movie_take, b->movie);
        return b->movie->tex;
    }
    return b->tex;
#else
    (void)b;
    (void)seconds;
    return 0;
#endif
}

void ez2_bga_video_free(ez2_bga_video *b)
{
#ifdef EZ2_HAVE_VIDEO
    if (b) {
        clip_movie_free(b->movie);
        if (b->tex)
            ezTextureFree(b->tex);
        if (b->vid)
            ez2_video_close(b->vid);
        free(b);
    }
#else
    (void)b;
#endif
}
double ez2_bga_length(const ez2_bga *b)  { return b ? b->last_tick / 60.0 : 0.0; }

int ez2_bga_has_video(const ez2_bga *b)
{
#ifdef EZ2_HAVE_VIDEO
    return b && b->vid != 0;
#else
    (void)b;
    return 0;
#endif
}

int ez2_bga_has_scene(const ez2_bga *b) { return b && (b->have_scene || b->bm3 != 0); }

int ez2_bga_check(ez2_bga *b, int *clips_ok, int *clips_missing,
                  int *tex_ok, int *tex_missing)
{
    int i, seen = 0, cok = 0, cmiss = 0, tok = 0, tmiss = 0;

    if (b == 0)
        return 0;

    for (i = 0; i < b->scr.count; i++) {
        const ez2_scr_event *e = &b->scr.events[i];
        Section tmp;

        if (!EZ2_SCR_IS_STR(e->type))
            continue;
        seen++;

        memset(&tmp, 0, sizeof tmp);
        tmp.event = -1;
        if (!load_section(b, &tmp, e, i)) {
            cmiss++;
            continue;
        }
        cok++;
        {
            int L, t;
            for (L = 0; L < tmp.clip.layer_count; L++)
                for (t = 0; t < tmp.layers[L].count; t++) {
                    if (tmp.layers[L].tex[t]) tok++;
                    else                      tmiss++;
                }
        }
        free_section(&tmp);
    }

    if (clips_ok)      *clips_ok = cok;
    if (clips_missing) *clips_missing = cmiss;
    if (tex_ok)        *tex_ok = tok;
    if (tex_missing)   *tex_missing = tmiss;
    return seen;
}
