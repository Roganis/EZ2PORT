/* beatmania III BGA - the drawing half. See bm3bga.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The sprite pages stack in the GCU's 1024-pitch VRAM, so a cell's `y` is an
 * absolute row in the concatenation of the pages in order. Each page becomes
 * one texture and each cell a sub-rectangle of whichever page holds its row -
 * `ezTextureSub`, which is exactly the atlas shape the seam already has for
 * `.txg`.
 *
 * Drawing one anim object means walking its run (`FUN_80009268`) and blitting
 * every member whose `[start, end)` window contains the object's frame
 * counter, at the member's interpolated position, scale and alpha
 * (`FUN_80008a9c`), offset by the object's own. That is one `ezDrawTex` each.
 */
#include "bm3bga.h"

#include "../ez2/bm3.h"
#include "../ez2/file.h"
#include "../ez2/vfs.h"
#include "../platform/platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef EZ2_SCENE_THREADS
#include <SDL3/SDL.h>
#endif

#define MAX_PAGES 16
#define DRAW_MAX  256

typedef struct {
    EzTexture *tex;
    int y0, h, w;
} Page;

struct ez2_bm3_scene {
    unsigned char *bytes;
    ez2_bm3        idx;
    ez2_bm3_vm     vm;
    Page           page[MAX_PAGES];
    int            npages;
    EzTexture    **cell;          /* one sub-texture per cell, lazily made */
    int            ncells;
    char           dir[1024];
    int            drawn;
    int            trace;
    int            straddled;     /* the cross-page cells have been built */
    int            pages_done;    /* every sprite page is in, or none is left */
    int            frame;         /* the VM's current 60 Hz frame */
    int            bar;           /* the last bar handed to the VM */
    double         bar_seconds;
    const double  *bars;          /* the song's bar lines, song seconds */
    int            nbars;
    double         origin;        /* the song time this scene came in at */
    float          ox, oy, scale; /* where the 640x480 scene is placed */
#ifdef EZ2_SCENE_THREADS
    /* THE NEXT SCENE'S PAGES DECODE ON A THREAD (PERF-REVIEW.md P10): four
     * megabytes of LZSS a page, inflated and converted on the game thread a
     * page a frame, made a run of long frames after every scheduled change.
     * The worker reads and decodes every page and builds the cells that
     * straddle two; the game thread only uploads, a page a frame. */
    SDL_Thread    *worker;        /* 0 once waited for */
    int            threaded;      /* the pages come from the worker */
    SDL_AtomicInt  decoded;       /* pages the worker has finished, in order */
    SDL_AtomicInt  worker_done;   /* ... and the straddling cells */
    SDL_AtomicInt  cancel;
    char           wpath[MAX_PAGES][1024];
    int            wpaths;
    struct { unsigned char *rgba; int w, h; } dec[MAX_PAGES];
    unsigned char **strad;        /* by cell: a straddling cell's pixels */
#endif
};

/* The page names are absolute inside the disc ("/BG/GIRL/0.GCZ"), so take the
 * leaf and resolve it beside the index; fall back to "<n>.GCZ", which is what
 * every set on disc actually uses. */
static int page_path(ez2_bm3_scene *s, int i, char *out, size_t n)
{
    const char *name = i < s->idx.npage_names ? s->idx.page[i] : "";
    const char *leaf = name;
    const char *p;
    char guess[32];

    for (p = name; *p; p++)
        if (*p == '/' || *p == '\\')
            leaf = p + 1;
    if (*leaf && ez2_vfs_child(s->dir, leaf, out, n))
        return 1;
    snprintf(guess, sizeof guess, "%d.GCZ", i);
    if (ez2_vfs_child(s->dir, guess, out, n))
        return 1;
    if (*leaf) {
        snprintf(out, n, "%s/%s", s->dir, leaf);
        return 1;
    }
    return 0;
}

/* ONE SPRITE PAGE, and the row it starts at. Loading all of them costs a
 * hundred milliseconds or more - four megabytes of LZSS to inflate, convert
 * and upload per page - which is a visible stall if it happens while the song
 * is playing. A beatmania III song changes background four to thirty-one
 * times (../BM3-BGA.md 8.3), so the pages of the NEXT scene are brought in one
 * per frame, well before it is needed, the same way this file already
 * prefetches a `.str` record's textures a texture at a time. */
static int load_page_step(ez2_bm3_scene *s)
{
    unsigned int i = (unsigned int)s->npages;
    char path[2048];
    unsigned char *bytes, *rgba = 0;
    size_t n = 0;
    int w = 0, h = 0, y;

    if (s->pages_done || i >= s->idx.npages || i >= MAX_PAGES) {
        s->pages_done = 1;
        return 0;
    }
    y = i ? s->page[i - 1].y0 + s->page[i - 1].h : 0;
    if (!page_path(s, (int)i, path, sizeof path)) {
        s->pages_done = 1;
        return 0;
    }
    bytes = ez2_file_read(path, &n);
    if (bytes == 0) {
        s->pages_done = 1;
        return 0;
    }
    if (!ez2_bm3_gcz_decode(bytes, n, &rgba, &w, &h)) {
        free(bytes);
        s->pages_done = 1;
        return 0;
    }
    free(bytes);
    s->page[i].tex = ezTextureFromPixels(rgba, w, h);
    free(rgba);
    s->page[i].y0 = y;
    s->page[i].w = w;
    s->page[i].h = h;
    s->npages = (int)i + 1;
    if (s->npages >= (int)s->idx.npages)
        s->pages_done = 1;
    return 1;
}


/* The sub-texture for a cell, made on first use. */

/* A CELL CAN STRADDLE TWO PAGES. The pages are not independent atlases: they
 * are consecutive chunks of one tall stacked VRAM, and a cell's `y` is a row
 * in that whole stack, so nothing stops a rectangle from beginning near the
 * bottom of one page and ending in the next. MEM/GRASS does it three times -
 * its 341-pixel flipbook frames tile a 1024-row page 3 to a row, and every
 * third row of frames crosses a boundary - and rejecting those cells put a
 * six-frame hole in the animation each time round.
 *
 * They are built in one streaming pass the first time one is asked for: decode
 * each page once, copy whatever rows of it each straddling cell needs, free it
 * and move on. Peak cost is one page plus the straddling cells themselves,
 * and the textures are cached like any other cell's. */
static void build_straddling_cells(ez2_bm3_scene *s)
{
    unsigned char **buf;
    int i, j, stack_h;

    /* It needs the height of EVERY page to know where the stack ends, so it
     * cannot run while pages are still arriving one per frame. */
    if (s->straddled || s->ncells <= 0 || s->npages <= 0 || !s->pages_done)
        return;
    s->straddled = 1;
    stack_h = s->page[s->npages - 1].y0 + s->page[s->npages - 1].h;

    buf = (unsigned char **)calloc((size_t)s->ncells, sizeof *buf);
    if (buf == 0)
        return;

    for (i = 0; i < s->ncells; i++) {
        const ez2_bm3_cell *c = &s->idx.cells[i];
        int first = -1;

        if (s->cell[i] || c->w == 0 || c->h == 0)
            continue;
        if ((int)c->y + (int)c->h > stack_h)
            continue;
        for (j = 0; j < s->npages; j++)
            if ((int)c->y >= s->page[j].y0 &&
                (int)c->y < s->page[j].y0 + s->page[j].h) { first = j; break; }
        if (first < 0)
            continue;
        /* only the ones that really cross - the rest take the fast path */
        if ((int)c->y + (int)c->h <= s->page[first].y0 + s->page[first].h)
            continue;
        if ((int)c->x + (int)c->w > s->page[first].w)
            continue;
        buf[i] = (unsigned char *)calloc((size_t)c->w * (size_t)c->h, 4);
    }

    for (j = 0; j < s->npages; j++) {
        char path[2048];
        unsigned char *bytes, *rgba = 0;
        size_t n = 0;
        int w = 0, h = 0, any = 0;

        for (i = 0; i < s->ncells; i++) {
            const ez2_bm3_cell *c = &s->idx.cells[i];

            if (buf[i] && (int)c->y < s->page[j].y0 + s->page[j].h &&
                (int)c->y + (int)c->h > s->page[j].y0) { any = 1; break; }
        }
        if (!any || !page_path(s, j, path, sizeof path))
            continue;
        bytes = ez2_file_read(path, &n);
        if (bytes == 0)
            continue;
        if (!ez2_bm3_gcz_decode(bytes, n, &rgba, &w, &h)) {
            free(bytes);
            continue;
        }
        free(bytes);

        for (i = 0; i < s->ncells; i++) {
            const ez2_bm3_cell *c = &s->idx.cells[i];
            int y, lo, hi;

            if (buf[i] == 0)
                continue;
            lo = (int)c->y > s->page[j].y0 ? (int)c->y : s->page[j].y0;
            hi = (int)c->y + (int)c->h < s->page[j].y0 + s->page[j].h
                 ? (int)c->y + (int)c->h : s->page[j].y0 + s->page[j].h;
            for (y = lo; y < hi; y++) {
                int src = y - s->page[j].y0;

                if (src < 0 || src >= h || (int)c->x + (int)c->w > w)
                    break;
                memcpy(buf[i] + (size_t)(y - (int)c->y) * (size_t)c->w * 4,
                       rgba + ((size_t)src * (size_t)w + (size_t)c->x) * 4,
                       (size_t)c->w * 4);
            }
        }
        free(rgba);
    }

    for (i = 0; i < s->ncells; i++) {
        if (buf[i]) {
            const ez2_bm3_cell *c = &s->idx.cells[i];

            s->cell[i] = ezTextureFromPixels(buf[i], c->w, c->h);
            free(buf[i]);
        }
    }
    free(buf);
}

static EzTexture *cell_tex(ez2_bm3_scene *s, int idx)
{
    const ez2_bm3_cell *c;
    int i;

    if (idx < 0 || idx >= s->ncells || s->cell == 0)
        return 0;
    if (s->cell[idx])
        return s->cell[idx];
    c = &s->idx.cells[idx];
    if (c->w == 0 || c->h == 0)
        return 0;
    for (i = 0; i < s->npages; i++) {
        Page *p = &s->page[i];

        if (p->tex == 0 || c->y < p->y0 || c->y >= p->y0 + p->h)
            continue;
        if ((int)c->x + (int)c->w > p->w)
            return 0;
        if ((int)(c->y - p->y0) + (int)c->h > p->h)
            break;                          /* it crosses into the next page */
        s->cell[idx] = ezTextureSub(p->tex, c->x, c->y - p->y0, c->w, c->h);
        return s->cell[idx];
    }
    build_straddling_cells(s);
    return s->cell[idx];
}

#ifdef EZ2_SCENE_THREADS
/* The worker: every page decoded in order, then the straddling cells cut
 * from the decoded pages (build_straddling_cells' rule, in memory). Reads
 * only what scene_open filled before it started. */
static int SDLCALL decode_pages(void *arg)
{
    ez2_bm3_scene *s = (ez2_bm3_scene *)arg;
    int i, j, n = 0, y0[MAX_PAGES], stack_h = 0;

    for (i = 0; i < s->wpaths; i++) {
        size_t len = 0;
        unsigned char *bytes, *rgba = 0;
        int w = 0, h = 0;

        if (SDL_GetAtomicInt(&s->cancel))
            break;
        bytes = ez2_file_read(s->wpath[i], &len);
        if (!bytes)
            break;
        if (!ez2_bm3_gcz_decode(bytes, len, &rgba, &w, &h)) {
            free(bytes);
            break;
        }
        free(bytes);
        s->dec[i].rgba = rgba;
        s->dec[i].w = w;
        s->dec[i].h = h;
        n = i + 1;
        SDL_SetAtomicInt(&s->decoded, n);
    }
    for (i = 0; i < n; i++) {
        y0[i] = stack_h;
        stack_h += s->dec[i].h;
    }
    if (n > 0 && s->ncells > 0 && !SDL_GetAtomicInt(&s->cancel))
        s->strad = (unsigned char **)calloc((size_t)s->ncells, sizeof *s->strad);
    for (i = 0; s->strad && i < s->ncells; i++) {
        const ez2_bm3_cell *c = &s->idx.cells[i];
        int first = -1, y;

        if (c->w == 0 || c->h == 0 || (int)c->y + (int)c->h > stack_h)
            continue;
        for (j = 0; j < n; j++)
            if ((int)c->y >= y0[j] && (int)c->y < y0[j] + s->dec[j].h) { first = j; break; }
        if (first < 0 || (int)c->y + (int)c->h <= y0[first] + s->dec[first].h ||
            (int)c->x + (int)c->w > s->dec[first].w)
            continue;                   /* inside one page: a sub-texture */
        s->strad[i] = (unsigned char *)calloc((size_t)c->w * (size_t)c->h, 4);
        if (!s->strad[i])
            continue;
        for (y = (int)c->y; y < (int)c->y + (int)c->h; y++) {
            for (j = 0; j < n; j++)
                if (y >= y0[j] && y < y0[j] + s->dec[j].h)
                    break;
            if (j == n || (int)c->x + (int)c->w > s->dec[j].w)
                break;
            memcpy(s->strad[i] + (size_t)(y - (int)c->y) * (size_t)c->w * 4,
                   s->dec[j].rgba + ((size_t)(y - y0[j]) * (size_t)s->dec[j].w +
                                     (size_t)c->x) * 4,
                   (size_t)c->w * 4);
        }
    }
    SDL_SetAtomicInt(&s->worker_done, 1);
    return 0;
}

static void worker_free(ez2_bm3_scene *s)
{
    int i;

    if (s->worker) {
        SDL_SetAtomicInt(&s->cancel, 1);
        SDL_WaitThread(s->worker, 0);
        s->worker = 0;
    }
    for (i = 0; i < MAX_PAGES; i++) {
        free(s->dec[i].rgba);
        s->dec[i].rgba = 0;
    }
    if (s->strad) {
        for (i = 0; i < s->ncells; i++)
            free(s->strad[i]);
        free(s->strad);
        s->strad = 0;
    }
}

/* The game thread's half: the next decoded page uploaded; when the worker is
 * done and every page is in, the straddling cells too. 0 once complete. */
static int upload_page_step(ez2_bm3_scene *s)
{
    int i = s->npages;

    if (s->pages_done)
        return 0;
    if (i < SDL_GetAtomicInt(&s->decoded)) {
        s->page[i].tex = ezTextureFromPixels(s->dec[i].rgba, s->dec[i].w, s->dec[i].h);
        s->page[i].y0 = i ? s->page[i - 1].y0 + s->page[i - 1].h : 0;
        s->page[i].w = s->dec[i].w;
        s->page[i].h = s->dec[i].h;
        s->npages = i + 1;
        return 1;
    }
    if (!SDL_GetAtomicInt(&s->worker_done))
        return 1;                       /* still decoding: nothing this frame */
    if (s->worker) {
        SDL_WaitThread(s->worker, 0);
        s->worker = 0;
    }
    if (s->strad)
        for (i = 0; i < s->ncells; i++)
            if (s->strad[i] && !s->cell[i])
                s->cell[i] = ezTextureFromPixels(s->strad[i], s->idx.cells[i].w,
                                                 s->idx.cells[i].h);
    s->straddled = 1;
    s->pages_done = 1;
    worker_free(s);
    return 0;
}
#endif

static int scene_open(const char *idx_path, ez2_bm3_scene **out, int all)
{
    ez2_bm3_scene *s;
    unsigned char *bytes;
    size_t n = 0;
    const char *slash;

    if (idx_path == 0 || out == 0)
        return 0;
    *out = 0;
    bytes = ez2_file_read(idx_path, &n);
    if (bytes == 0)
        return 0;
    if (!ez2_bm3_looks_like(bytes, n)) {
        free(bytes);
        return 0;
    }
    s = (ez2_bm3_scene *)calloc(1, sizeof *s);
    if (s == 0) {
        free(bytes);
        return 0;
    }
    s->bytes = bytes;
    if (!ez2_bm3_parse(bytes, n, &s->idx)) {
        free(bytes);
        free(s);
        return 0;
    }
    slash = strrchr(idx_path, '/');
    if (slash == 0)
        slash = strrchr(idx_path, '\\');
    snprintf(s->dir, sizeof s->dir, "%.*s",
             slash ? (int)(slash - idx_path) : 1, slash ? idx_path : ".");

    if (all)
        while (load_page_step(s))
            ;
    s->ncells = s->idx.ncells;
    if (s->ncells > 0) {
        s->cell = (EzTexture **)calloc((size_t)s->ncells, sizeof *s->cell);
        if (s->cell == 0) {
            ez2_bm3_scene_close(s);
            return 0;
        }
    }
    /* Now, with the rest of the load: left to the first draw that wants one,
     * it decoded every page again in one frame of play - 8 to 24 ms. */
    if (all)
        build_straddling_cells(s);
    s->bar_seconds = 2.0;
    s->ox = 0.0f; s->oy = 0.0f; s->scale = 1.0f;
    s->frame = -1;
    s->bar = -1;
    ez2_bm3_vm_init(&s->vm, &s->idx, 0);
#ifdef EZ2_SCENE_THREADS
    if (!all && s->ncells > 0) {
        unsigned int i;

        /* the paths here, on this thread; the worker only reads and decodes */
        for (i = 0; i < s->idx.npages && i < MAX_PAGES; i++)
            if (!page_path(s, (int)i, s->wpath[i], sizeof s->wpath[i]))
                break;
        s->wpaths = (int)i;
        s->worker = SDL_CreateThread(decode_pages, "ez2bm3pages", s);
        s->threaded = s->worker != 0;
    }
#endif
    *out = s;
    return 1;
}

int ez2_bm3_scene_open(const char *idx_path, ez2_bm3_scene **out)
{
    return scene_open(idx_path, out, 1);
}

int ez2_bm3_scene_open_deferred(const char *idx_path, ez2_bm3_scene **out)
{
    return scene_open(idx_path, out, 0);
}

int ez2_bm3_scene_load_step(ez2_bm3_scene *s)
{
    if (!s)
        return 0;
#ifdef EZ2_SCENE_THREADS
    if (s->threaded)
        return upload_page_step(s);
#endif
    return load_page_step(s);
}

void ez2_bm3_scene_finish(ez2_bm3_scene *s)
{
    if (!s)
        return;
#ifdef EZ2_SCENE_THREADS
    if (s->threaded) {
        if (s->worker) {                /* the decoding, done now */
            SDL_WaitThread(s->worker, 0);
            s->worker = 0;
        }
        while (upload_page_step(s))
            ;
        return;
    }
#endif
    while (load_page_step(s))
        ;
}

int ez2_bm3_scene_ready(const ez2_bm3_scene *s)
{
    return s && s->pages_done;
}


void ez2_bm3_scene_close(ez2_bm3_scene *s)
{
    int i;

    if (s == 0)
        return;
#ifdef EZ2_SCENE_THREADS
    worker_free(s);                     /* stopped and waited for first */
#endif
    if (s->cell) {
        for (i = 0; i < s->ncells; i++)
            if (s->cell[i])
                ezTextureFree(s->cell[i]);
        free(s->cell);
    }
    for (i = 0; i < s->npages; i++)
        if (s->page[i].tex)
            ezTextureFree(s->page[i].tex);
    ez2_bm3_free(&s->idx);
    free(s->bytes);
    free(s);
}

void ez2_bm3_scene_set_rect(ez2_bm3_scene *s, int x, int y, int w, int h)
{
    float sx, sy;

    if (s == 0 || w <= 0 || h <= 0)
        return;
    sx = (float)w / 640.0f;
    sy = (float)h / 480.0f;
    s->scale = sx < sy ? sx : sy;
    s->ox = (float)x + ((float)w - 640.0f * s->scale) * 0.5f;
    s->oy = (float)y + ((float)h - 480.0f * s->scale) * 0.5f;
}

void ez2_bm3_scene_set_bar_seconds(ez2_bm3_scene *s, double seconds)
{
    if (s && seconds > 0.01)
        s->bar_seconds = seconds;
}

void ez2_bm3_scene_set_bars(ez2_bm3_scene *s, const double *seconds, int n)
{
    if (s) {
        s->bars = n > 0 ? seconds : 0;
        s->nbars = n > 0 ? n : 0;
    }
}

/* THE SONG'S MEASURE COUNT at song time `t`: how many bar lines have passed,
 * the first one counting as 1 (the counter at 0x80103674 starts at 0 and the
 * measure event increments it before anything reads it). */
static int measure_at(const ez2_bm3_scene *s, double t)
{
    int lo = 0, hi = s->nbars;

    if (s->bars == 0)
        return (int)(t / s->bar_seconds) + 1;
    t += 1e-6;
    while (lo < hi) {                       /* lines at or before t */
        int mid = (lo + hi) / 2;

        if (s->bars[mid] <= t)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

void ez2_bm3_scene_set_origin(ez2_bm3_scene *s, double seconds)
{
    if (s == 0)
        return;
    s->origin = seconds > 0.0 ? seconds : 0.0;
    s->bar = s->origin > 0.0 ? measure_at(s, s->origin) : -1;
}

/* Step the VM to `want`.
 *
 * A SMALL STEP BACKWARDS IS NOT A SEEK, AND TREATING IT AS ONE COSTS THE WHOLE
 * BACKGROUND. The clock this is handed in game is `now + ezPresentEtaMs()`
 * (play.c) - a monotonic time plus a PREDICTION of the next present - and the
 * prediction jitters, so it steps back a millisecond or two all the time.
 * Restarting the VM on that put the scene back to frame 0 several times a
 * second: its setup thread ran, its objects were created and immediately
 * destroyed again, and the result was a background that is black almost
 * always. So hold on a small step back and only rewind for a real seek, which
 * is what the tool does when it scrubs. */
#define REWIND_FRAMES 120                   /* two seconds */

static void advance_to(ez2_bm3_scene *s, int want)
{
    int guard = 0;

    if (want < 0)
        want = 0;
    if (want < s->frame - REWIND_FRAMES) {
        ez2_bm3_vm_init(&s->vm, &s->idx, 0);
        s->frame = -1;
        s->bar = s->origin > 0.0 ? measure_at(s, s->origin) : -1;
    } else if (want < s->frame) {
        return;                             /* clock jitter - stay put */
    }
    while (s->frame < want && ++guard < 100000) {
        int next = s->frame + 1;
        int bar = measure_at(s, s->origin + (double)next / 60.0);

        if (bar != s->bar) {
            s->bar = bar;
            ez2_bm3_vm_bar(&s->vm, bar);
        }
        ez2_bm3_vm_tick(&s->vm);
        s->frame = next;
    }
}

/* FUN_80005624 - a scale KEY is a percentage, and the engine's own scale is
 * its RECIPROCAL in 6.6 fixed point: 100% becomes 0x40, and a bigger number
 * means a smaller sprite. Reading the key as a multiplier instead inverts
 * every scaled member, which at small percentages blows one up off the screen. */
static int bm3_scale(int pct)
{
    int sign = 1, v;

    if (pct < 0) { sign = -1; pct = -pct; }
    if (pct == 0)
        return 0xfff * sign;
    v = 0x1900 / pct;
    if (v > 0xfff) v = 0xfff;
    if (v < 1)     v = 1;
    return v * sign;
}

/* THE COMPOSITOR, as FUN_80009268 and FUN_80008a9c have it.
 *
 * A run is walked record by record from its start index until a record with a
 * negative `type`; each record whose frame window contains the object's frame
 * contributes. `type == 0` blits a cell; `type == 2` RECURSES into another run
 * whose start index is the record's `cell` field, with the frame remapped into
 * that run's own timebase. `type == 3` calls a per-scene hook the library's
 * data never installs, so it is left undrawn.
 *
 * Scale is a divisor in 6.6 fixed point - 0x40 is 1:1 and a bigger number is a
 * SMALLER sprite - and it accumulates down the recursion, as does alpha. The
 * position track is sampled against the scale the member INHERITED, not the
 * one it computes for itself, which is why `psx`/`psy` are read before the
 * scale track is applied. */
#define BM3_MAXDEPTH 8

static void draw_run(ez2_bm3_scene *s, int start, int frame,
                     int x, int y, int psx, int psy, int alpha, int depth);

static void draw_record(ez2_bm3_scene *s, const ez2_bm3_anim *a, int frame,
                        int x, int y, int psx, int psy, int alpha, int depth)
{
    int px = 0, py = 0, ksx = 100, ksy = 100, a0 = 16, a1 = 16;
    int sx, sy;

    if (frame < a->start || frame >= a->end)
        return;

    /* `* 64`, not `<< 6`: the original's `slwi` shifts a signed value and a
     * position key is routinely negative, which is undefined in C and which
     * the sanitizer sweep over the whole library flags 72 times. The multiply
     * is the same arithmetic with none of the doubt. */
    if (a->tpos && ez2_bm3_track8(&s->idx, a->tpos, frame, &px, &py)) {
        x += (px * 64) / (psx ? psx : 1);
        y += (py * 64) / (psy ? psy : 1);
    }

    sx = psx;
    sy = psy;
    if (a->tscale && ez2_bm3_track8(&s->idx, a->tscale, frame, &ksx, &ksy)) {
        sx = bm3_scale(ksx) * psx / 64;
        sy = bm3_scale(ksy) * psy / 64;
    }
    if (sx == 0) sx = 1;
    if (sy == 0) sy = 1;

    if (a->talpha && ez2_bm3_track4(&s->idx, a->talpha, frame, &a0, &a1))
        alpha = alpha * a0 / 16;

    if (a->type == 0) {
        EzTexture *t = cell_tex(s, a->cell);
        const ez2_bm3_cell *c;
        float fx, fy, w, h, X, Y;
        unsigned int argb, al;
        int flipx, flipy;

        if (t == 0)
            return;
        c = &s->idx.cells[a->cell];
        /* A NEGATIVE SCALE IS A MIRROR, NOT A MISTAKE. FUN_80006c7c takes the
         * magnitude and sets the sprite command's flip bit instead
         * (`if (scale < 0) { scale = -scale; flags ^= 0x40; }`, and 0x80 for
         * the other axis), so the sprite occupies the same rectangle and is
         * merely sampled backwards. Letting the sign through into the width
         * made it negative, the size guard below threw the whole member away,
         * and 522 mirrored sprites across 76 scenes silently never drew. */
        flipx = sx < 0;
        flipy = sy < 0;
        fx = 64.0f / (float)(flipx ? -sx : sx);
        fy = 64.0f / (float)(flipy ? -sy : sy);
        w = (float)c->w * fx;
        h = (float)c->h * fy;
        /* TOO SMALL TO SEE IS NOT AN ERROR. A scale key of 0% is how a
         * sprite is authored to be absent - `MEM/HEYDJ` shrinks each of its
         * dancers to nothing and pops it out a few frames later - and the
         * engine's own reciprocal turns that into the 0xfff clamp, which is a
         * sprite a pixel or two across. Skipping those is right; the trace
         * says so plainly so nobody reads it as a fault. */
        if (w < 1.0f || h < 1.0f || w > 4096.0f || h > 4096.0f) {
            if (s->trace)
                fprintf(stderr, "  .. cell %d %dx%d is %.1fx%.1f at scale "
                        "(%d,%d) - too small to see\n",
                        a->cell, c->w, c->h, w, h, sx, sy);
            return;
        }
        /* THE PIVOT IS AN ANCHOR, AND IT IS SCALED. `p6`/`p7` name the point
         * inside the cell that sits at the object's position - usually the
         * centre - and the blit subtracts it in the same units the sprite is
         * drawn in, which is what the nested branch does by hand
         * (`x - p6 * 64 / scale`, FUN_80008a9c). Dropping it centres nothing
         * and every sprite hangs off its own top-left corner.
         *
         * This looked wrong once and was removed, on evidence gathered while
         * the keyframe tracks were still being read from the wrong base: with
         * the positions themselves garbage, subtracting a correct anchor made
         * the picture worse. Fix the base first, then judge the anchor. */
        X = (float)x - (float)a->p6 * fx;
        Y = (float)y - (float)a->p7 * fy;

        al = (unsigned int)(alpha * 255 / 16);
        if (al > 255u)
            al = 255u;
        argb = (al << 24) | 0x00ffffffu;

        /* ezDrawTex does NOT bind - it only supplies the quad and the atlas
         * UVs - so an unbound draw comes out as a solid white rectangle. */
        if (s->trace)
            fprintf(stderr,
                    "  d%d cell %-3d %4dx%-4d win[%d,%d) f=%-4d -> "
                    "(%7.1f,%7.1f) %7.1fx%-7.1f scale=(%d,%d) a=%u\n",
                    depth, a->cell, c->w, c->h, a->start, a->end, frame,
                    X, Y, w, h, sx, sy, al);
        ezBindTexture(0, t);
        if (flipx || flipy) {
            /* The quad carries the mirror: the corners go round in the screen
             * order the seam wants, but WHICH screen corner is listed first
             * decides which corner of the cell lands there.
             *
             * THE UV RECT IS THE TEXTURE'S OWN, NOT (0,0,1,1). A cell handle is
             * an ezTextureSub: it shares the page's GL object and stores the
             * cell's PLACE IN THE PAGE, so (0,0,1,1) is the whole atlas - every
             * mirrored sprite drew the entire 960x1024 page squeezed into its
             * rectangle. What a player saw was a smear of unrelated artwork
             * wrapped around the sprites that happened to be mirrored, which is
             * what CORE18's film edges (drawn once unmirrored at x=132 and once
             * mirrored at x=480) looked like. ezDrawTex hides this because it
             * reads the rect itself; a caller that names the region has to ask
             * for it. */
            float u0, v0, u1, v1;
            float x0 = s->ox + X * s->scale, y0 = s->oy + Y * s->scale;
            float x1 = x0 + w * s->scale,    y1 = y0 + h * s->scale;
            float lx = flipx ? x1 : x0, rx = flipx ? x0 : x1;
            float ty = flipy ? y1 : y0, by = flipy ? y0 : y1;
            float xy8[8], uv4[4];

            ezTextureUV(t, &u0, &v0, &u1, &v1);
            xy8[0] = lx; xy8[1] = ty;      /* the cell's top-left goes here */
            xy8[2] = rx; xy8[3] = ty;
            xy8[4] = rx; xy8[5] = by;
            xy8[6] = lx; xy8[7] = by;
            uv4[0] = u0;                   /* offset and SIZE, in texture space */
            uv4[1] = v0;
            uv4[2] = u1 - u0;
            uv4[3] = v1 - v0;
            ezDrawQuad(xy8, uv4, argb);
        } else {
            ezDrawTex(t, s->ox + X * s->scale, s->oy + Y * s->scale,
                      w * s->scale, h * s->scale, argb);
        }
        s->drawn++;
        return;
    }

    if (a->type == 2 && depth < BM3_MAXDEPTH) {
        int inner = (frame - a->start) + a->bias;

        if (s->trace)
            fprintf(stderr, "  d%d nested -> rec %-3d win[%d,%d) f=%-4d "
                    "dur=%d bias=%d at(%d,%d) scale=(%d,%d)\n",
                    depth, a->cell, a->start, a->end, frame, a->dur, a->bias,
                    x, y, sx, sy);

        x -= ((int)a->p6 * 64) / sx;
        y -= ((int)a->p7 * 64) / sy;
        if (a->dur > 0)
            inner = inner * 100 / a->dur;
        draw_run(s, a->cell, inner, x, y, sx, sy, alpha, depth + 1);
    }
}

static void draw_run(ez2_bm3_scene *s, int start, int frame,
                     int x, int y, int psx, int psy, int alpha, int depth)
{
    int k, last = start;
    ez2_bm3_anim r;

    while (last < s->idx.nanims && ez2_bm3_anim_at(&s->idx, last, &r) &&
           r.type >= 0)
        last++;

    /* A RUN'S MEMBERS PAINT BACK TO FRONT, so the run is walked from its LAST
     * record to its first. FUN_80009268 submits them the other way, but the
     * display list it submits into is consumed in reverse, and the same holds
     * for the object list - FUN_80008434 inserts at the head and FUN_80009340
     * walks from there, so the NEWEST object is submitted first and ends up on
     * top, which is what an oldest-first draw already does.
     *
     * This is measured rather than read out of the display-list code, and the
     * measurement is unambiguous: MEM/BUS's run is three staggered copies of
     * the bus followed by a plain brown swatch scaled to 500% - front to back
     * the swatch is an opaque wall over the whole scene, back to front it is
     * the ground the bus stands on. MEM/GOHST, BG/FASTPLAY and the TV screen
     * in MEM/CUTIE04 all come right with it and nothing comes out worse. */
    for (k = last - 1; k >= start; k--) {
        ez2_bm3_anim rec;

        if (!ez2_bm3_anim_at(&s->idx, k, &rec))
            break;
        draw_record(s, &rec, frame, x, y, psx, psy, alpha, depth);
    }
}

void ez2_bm3_scene_draw(ez2_bm3_scene *s, double seconds)
{
    int list[DRAW_MAX];
    int n, i;

    if (s == 0)
        return;
    s->drawn = 0;
    /* the SCENE'S time: a scene that came in at a change starts from its own
     * frame 0 there, not from the song's (ez2_bm3_scene_set_origin) */
    seconds -= s->origin;
    if (seconds < 0.0)
        seconds = 0.0;
    advance_to(s, (int)(seconds * 60.0));

    n = ez2_bm3_vm_draw_list(&s->vm, list, DRAW_MAX);


    if (s->trace)
        fprintf(stderr, "-- %.2fs: %d objects, backdrop %#x\n",
                seconds, n, (unsigned)s->vm.backdrop);

    ezSetCombiner(0);
    ezSetBlend(5, 6);                        /* SRCALPHA / INVSRCALPHA */

    /* The backdrop first, across the whole scene rectangle. The VM keeps it as
     * ARGB1555 with the opacity bit set (opcode 0x0c); expand it to the 8-bit
     * channels the platform seam wants. */
    if (s->vm.backdrop >= 0) {
        unsigned int c = (unsigned int)s->vm.backdrop;
        unsigned int r = (c >> 10) & 0x1f, g = (c >> 5) & 0x1f, b = c & 0x1f;

        ezFillRect((int)s->ox, (int)s->oy,
                   (int)(640.0f * s->scale), (int)(480.0f * s->scale),
                   0xff000000u | (((r << 3) | (r >> 2)) << 16)
                               | (((g << 3) | (g >> 2)) << 8)
                               |  ((b << 3) | (b >> 2)));
    }
    for (i = 0; i < n; i++) {
        const ez2_bm3_obj *o = &s->vm.obj[list[i]];

        if (o->kind == EZ2_BM3_ANIM) {
            if (o->index < 0)
                continue;
            if (s->trace)
                fprintf(stderr, "obj %d: anim rec %d frame %d(draw %d) end %d "
                        "at (%d,%d) scale (%d,%d) alpha %d layer %d flags %#x\n",
                        list[i], o->index, o->frame, o->draw_frame,
                        o->endframe, o->x, o->y,
                        o->sx, o->sy, o->alpha, o->layer, o->flags);
            draw_run(s, o->index, o->draw_frame, o->x, o->y,
                     o->sx ? o->sx : 0x40, o->sy ? o->sy : 0x40, o->alpha, 0);
        } else if (o->kind == EZ2_BM3_CELL) {
            EzTexture *t = cell_tex(s, o->index);

            if (s->trace)
                fprintf(stderr, "obj %d: cell %d at (%d,%d) scale (%d,%d) "
                        "alpha %d layer %d\n", list[i], o->index, o->x, o->y,
                        o->sx, o->sy, o->alpha, o->layer);
            const ez2_bm3_cell *c;
            float fx, fy;
            unsigned int alpha, argb;

            if (t == 0)
                continue;
            c = &s->idx.cells[o->index];
            fx = o->sx ? 64.0f / (float)o->sx : 1.0f;
            fy = o->sy ? 64.0f / (float)o->sy : 1.0f;
            alpha = (unsigned int)(o->alpha * 255 / 16);
            if (alpha > 255u)
                alpha = 255u;
            argb = (alpha << 24) | 0x00ffffffu;
            ezBindTexture(0, t);
            ezDrawTex(t, s->ox + (float)o->x * s->scale,
                      s->oy + (float)o->y * s->scale,
                      (float)c->w * fx * s->scale,
                      (float)c->h * fy * s->scale, argb);
            s->drawn++;
        }
        /* EZ2_BM3_SEQ draws through the PARTS table, which is 20 zero bytes in
         * 489 of the library's 498 scenes - a no-op in this data. */
    }
    ezBindTexture(0, 0);
}

void ez2_bm3_scene_hit(ez2_bm3_scene *s, unsigned int lane_mask)
{
    if (s)
        ez2_bm3_vm_hit(&s->vm, lane_mask);
}

void ez2_bm3_scene_miss(ez2_bm3_scene *s)
{
    if (s)
        ez2_bm3_vm_miss(&s->vm);
}

void ez2_bm3_scene_set_trace(ez2_bm3_scene *s, int on)
{
    if (s)
        s->trace = on;
}

int ez2_bm3_scene_drawn(const ez2_bm3_scene *s) { return s ? s->drawn : 0; }
int ez2_bm3_scene_pages(const ez2_bm3_scene *s) { return s ? s->npages : 0; }
int ez2_bm3_scene_cells(const ez2_bm3_scene *s) { return s ? s->ncells : 0; }
