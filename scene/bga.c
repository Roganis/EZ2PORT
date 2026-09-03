/* The background animation. See bga.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "bga.h"

#include "../ez2/scr.h"
#include "../ez2/str.h"
#include "../ez2/vfs.h"
#include "../ez2/file.h"
#include "../platform/platform.h"
#ifdef EZ2_HAVE_VIDEO
#include "../media/video.h"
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
    int         count;   /* how many slots are filled */
    int         cap;     /* how many the array holds */
} LayerTex;

/* One section's loaded clip. `event` is the index into the scene's event list
 * that this was loaded for; -1 means nothing is loaded. */
typedef struct {
    int        event;
    ez2_str    clip;
    LayerTex  *layers;
} Section;

struct ez2_bga {
    int      have_scene;
    ez2_scr  scr;
    char     dir[1024];          /* where the clips live - beside the .scr */
    Section  sec[EZ2_SCR_SECTIONS];
    int      drawn, missing, decorations;
    unsigned last_tick;
#ifdef EZ2_HAVE_VIDEO
    ez2_video *vid;
    EzTexture *vidtex;
    double     vid_start;        /* song seconds at which the movie's 0 is */
#endif
};

int ez2_bga_open_movie(const char *path, double start_seconds, ez2_bga **out)
{
#ifdef EZ2_HAVE_VIDEO
    ez2_video *v = 0;
    ez2_bga *b;
    int i;

    if (path == 0 || out == 0)
        return EZ2_BGA_ERR_ARG;
    *out = 0;
    if (ez2_video_open(path, &v) != EZ2_VIDEO_OK)
        return EZ2_BGA_ABSENT;
    b = (ez2_bga *)calloc(1, sizeof *b);
    if (b == 0) { ez2_video_close(v); return EZ2_BGA_ERR_MEM; }
    for (i = 0; i < EZ2_SCR_SECTIONS; i++)
        b->sec[i].event = -1;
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


/* ---- one clip ------------------------------------------------------------ */

static void free_section(Section *s)
{
    int L, t;

    if (s->event < 0)
        return;
    for (L = 0; s->layers && L < s->clip.layer_count; L++) {
        for (t = 0; t < s->layers[L].count; t++)
            if (s->layers[L].tex[t])
                ezTextureFree(s->layers[L].tex[t]);
        free(s->layers[L].tex);
    }
    free(s->layers);
    s->layers = 0;
    ez2_str_free(&s->clip);
    s->event = -1;
}

/* Load every layer's texture list relative to `dir` - shared between a
 * scene's sections and the bare-clip API below. */
static int section_load_textures(const char *dir, Section *s)
{
    int L, t;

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
            if (s->layers[L].tex == 0) {
                ez2_str_free(&s->clip);
                return 0;
            }
            s->layers[L].cap = la->texture_count;
        }
        for (t = 0; t < la->texture_count; t++) {
            char leaf[EZ2_STR_NAME + 8], full[2048];

            /* A CLIP'S TEXTURE NAMES ARE BARE STEMS AS OFTEN AS NOT - most
             * carry ".bmp", but bg/7Tempus names `back` and
             * `checkerboard0001`. Same set-extension rule as a scene record
             * (@0x413000); the .bmp then resolves to the .abm on disk through
             * the platform's own fallback. */
            if (!ez2_scr_asset_name(la->textures[t], ".bmp", leaf, sizeof leaf))
                snprintf(leaf, sizeof leaf, "%s", la->textures[t]);

            /* AND THE SPELLING IS NOT THE FILE'S EITHER: a clip names
             * `bar1.abm` where the file is `BAR1.abm`. The clip itself goes
             * through ez2_vfs_child and so resolves; the textures went
             * straight to ezTextureLoad with an ABSOLUTE path, which
             * ezPathResolve cannot match against the asset root, so it fell
             * to the case-sensitive literal. Resolve both spellings of the
             * extension here, where the directory is known. */
            if (!ez2_vfs_child(dir, leaf, full, sizeof full)) {
                char alt[EZ2_STR_NAME + 8];

                if (!ez2_scr_asset_name(leaf, ".abm", alt, sizeof alt) ||
                    !ez2_vfs_child(dir, alt, full, sizeof full))
                    snprintf(full, sizeof full, "%s/%s", dir, leaf);
            }
            s->layers[L].tex[s->layers[L].count++] = ezTextureLoad(full);
        }
    }
    return 1;
}

static int load_section(ez2_bga *b, Section *s, const ez2_scr_event *e,
                        int event_index)
{
    char clip[2048];
    unsigned char *bytes;
    size_t n = 0;

    /* THE EXTENSION IS SET, NOT APPENDED (@0x413000, see ez2/scr.h) - most
     * records already carry ".str" but a bare stem like `BACK` does not, and
     * bg/rdm/ alone names 130 of those. And the spelling is not the file's
     * either: records say DRUM.str where the file is drum.str. */
    {
        char leaf[EZ2_SCR_NAME + 8];

        if (!ez2_scr_asset_name(e->name, ".str", leaf, sizeof leaf))
            return 0;
        if (!ez2_vfs_child(b->dir, leaf, clip, sizeof clip))
            snprintf(clip, sizeof clip, "%s/%s", b->dir, leaf);
    }

    bytes = ez2_file_read(clip, &n);
    if (!bytes)
        return 0;
    if (ez2_str_parse(bytes, n, &s->clip) != EZ2_STR_OK) {
        free(bytes);
        return 0;
    }
    free(bytes);

    if (!section_load_textures(b->dir, s))
        return 0;
    s->event = event_index;
    return 1;
}

/* ---- drawing ------------------------------------------------------------- */

/* ONLY `frametype` 0 IS A POSE. Type-1 records carry a zero quad, a zero
 * position and an alpha of zero - sometimes with negative colour components,
 * which is the tell that they are not colours. Drawing one renders the clip
 * black, which is exactly what the first build of this did. */
static int key_at(const ez2_str_layer *la, int frame, int *next)
{
    int i, cur = -1;

    *next = -1;
    for (i = 0; i < la->key_count; i++) {
        if (la->keys[i].frametype != 0)
            continue;
        if (la->keys[i].framenum <= frame) {
            cur = i;
        } else {
            *next = i;
            break;
        }
    }
    if (*next < 0)
        *next = cur;
    return cur;
}

static float lerp(float a, float b, float t) { return a + (b - a) * t; }

/* Rotation is an index into the engine's 1024-entry table, not radians. */
static float rot_radians(float r)
{
    return (float)(((double)r / 1024.0) * 2.0 * 3.14159265358979323846);
}

/* The frame after which this layer draws nothing. The engine walks a cursor
 * per row and RETIRES it - `if (cursor[r] == -1) continue;` in
 * Obj402860::m403940 @0x403940 - once it passes the row's last key, and
 * isDone() @0x402990 is `f20c >= head->fc`: the count of retired rows against
 * the number of rows. So a row does not hold its last pose forever, it stops,
 * and the clip is over when every row has.
 *
 * This is what the attract screen's closing chart is built on: its moving
 * layer's last key is at frame 81 and the three black layers under it run to
 * 240, so the corridor RETIRES and the black takes over. Holding the last
 * pose instead - which is what this did - left the last frame of the pull-back
 * frozen on screen for the remaining 2.6 seconds. */
static int layer_last_frame(const ez2_str_layer *la)
{
    return la->key_count > 0 ? la->keys[la->key_count - 1].framenum : -1;
}

static void draw_layer(const ez2_str_layer *la, const LayerTex *lt, int frame,
                       float dx, float dy)
{
    int nexti, i;

    if (la->key_count > 0 && frame > layer_last_frame(la))
        return;
    i = key_at(la, frame, &nexti);
    const ez2_str_key *k, *nk;
    float t = 0.0f, xy[8], uv[4], cx = 0.0f, cy = 0.0f, ang;
    unsigned int argb;
    int tex;

    if (i < 0)
        return;
    k  = &la->keys[i];
    nk = &la->keys[nexti];
    if (nk->framenum > k->framenum)
        t = (float)(frame - k->framenum) /
            (float)(nk->framenum - k->framenum);

    tex = ez2_str_cell(la, frame, lt->count);
    if (tex < 0 || tex >= lt->count || lt->tex[tex] == 0)
        return;

    /* The colour is 0..255 per channel, not 0..1. */
    argb = ((unsigned)(k->color[3]) << 24) | ((unsigned)(k->color[0]) << 16) |
           ((unsigned)(k->color[1]) <<  8) |  (unsigned)(k->color[2]);

    /* quad[] is all four x then all four y, and the corners go ROUND the quad
     * - which is the order ezDrawQuad takes. */
    for (i = 0; i < 4; i++) {
        xy[i * 2]     = k->quad[i];
        xy[i * 2 + 1] = k->quad[4 + i];
        cx += k->quad[i] * 0.25f;
        cy += k->quad[4 + i] * 0.25f;
    }

    ang = rot_radians(k->rotation);
    if (ang != 0.0f) {
        float c = (float)cos(ang), s = (float)sin(ang);
        for (i = 0; i < 4; i++) {
            float dx = xy[i * 2] - cx, dy = xy[i * 2 + 1] - cy;
            xy[i * 2]     = cx + dx * c - dy * s;
            xy[i * 2 + 1] = cy + dx * s + dy * c;
        }
    }
    for (i = 0; i < 4; i++) {
        xy[i * 2]     += lerp(k->pos[0], nk->pos[0], t) + dx;
        xy[i * 2 + 1] += lerp(k->pos[1], nk->pos[1], t) + dy;
    }

    /* THE UV RECT IS AN OFFSET AND A SIZE, AND ONLY THE FIRST ONE IS DRAWN.
     * This lerped uv0 toward uv1 on the reading that uv1 is "the next
     * frame's rect, for interpolation" (ez2/str.h, from the RO prior art).
     * The engine's single-texture blit says otherwise - m402f70 @0x402f70
     * (../../src/kgraphicsblit2.cpp:60) reads
     *
     *     (a quoted block of the reconstruction is left out of this copy)
     *
     * and never touches u1/v1/uw1/vh1. Those belong to the two-texture blit
     * m401d80, which m4038f0 @0x4038f0 dispatches to only for a multi-frame
     * layer with stage mode >= 5: a second STAGE's rect, not a second
     * keyframe's. 22.6% of the shipped library's layers have uv0 != uv1 and
     * were being animated by this. */
    for (i = 0; i < 4; i++)
        uv[i] = k->uv0[i];

    /* THE KEY'S OWN BLEND. Every pose carries D3DBLEND src/dst factors -
     * 2/2 (ONE/ONE) for the additive digits and flashes, 9/6 for the disc
     * cursor's mask, 5/6 for the plain plates - and the original sets them
     * per layer draw (the .str reader records them as D3DRS_SRCBLEND /
     * DESTBLEND). A pose without them (both zero) draws SRCALPHA /
     * INVSRCALPHA, which is what every layer used to get. */
    ezSetCombiner(0);
    if (k->src_blend > 0 && k->dst_blend > 0)
        ezSetBlend(k->src_blend, k->dst_blend);
    else
        ezSetBlend(5, 6);
    ezBindTexture(0, lt->tex[tex]);
    ezDrawQuad(xy, uv, argb);
    ezBindTexture(0, 0);
    /* and leave the ordinary blend behind, so a caller drawing its own
     * widgets after a clip is not additive by accident */
    ezSetBlend(5, 6);
}

/* ---- the scene ----------------------------------------------------------- */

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

    b = (ez2_bga *)calloc(1, sizeof *b);
    if (b == 0) { free(bytes); return EZ2_BGA_ERR_MEM; }

    rc = ez2_scr_parse(bytes, n, &b->scr);
    free(bytes);
    if (rc != EZ2_SCR_OK) { free(b); return EZ2_BGA_ERR_PARSE; }
    b->have_scene = 1;

    slash = strrchr(scr_path, '/');
    snprintf(b->dir, sizeof b->dir, "%.*s",
             slash ? (int)(slash - scr_path) : 1, slash ? scr_path : ".");

    for (i = 0; i < EZ2_SCR_SECTIONS; i++)
        b->sec[i].event = -1;
    for (i = 0; i < b->scr.count; i++)
        if (b->scr.events[i].tick > b->last_tick)
            b->last_tick = b->scr.events[i].tick;

    *out = b;
    return EZ2_BGA_OK;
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
            ez2_video *v = 0;

            if (ez2_video_open(vpath, &v) == EZ2_VIDEO_OK) {
                if (b == 0) {
                    b = (ez2_bga *)calloc(1, sizeof *b);
                    if (b == 0) { ez2_video_close(v); return EZ2_BGA_ERR_MEM; }
                    {
                        int i;
                        for (i = 0; i < EZ2_SCR_SECTIONS; i++)
                            b->sec[i].event = -1;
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
    for (i = 0; i < EZ2_SCR_SECTIONS; i++)
        free_section(&b->sec[i]);
    if (b->have_scene)
        ez2_scr_free(&b->scr);
#ifdef EZ2_HAVE_VIDEO
    if (b->vidtex)
        ezTextureFree(b->vidtex);
    if (b->vid)
        ez2_video_close(b->vid);
#endif
    free(b);
}

void ez2_bga_draw(ez2_bga *b, double seconds)
{
    int live[EZ2_SCR_SECTIONS];
    unsigned int tick;
    int i;

    if (b == 0)
        return;
    b->drawn = b->missing = 0;
    if (seconds < 0.0)
        seconds = 0.0;
    tick = (unsigned int)(seconds * 60.0);   /* a .scr tick is a 60 Hz frame */

#ifdef EZ2_HAVE_VIDEO
    /* BEHIND EVERYTHING, and stretched: every .spv in the library is 256x256
     * while the screen is 640x480, which is what the game does too - its
     * placeholder for this layer is Video_Blank_256.bmp. */
    if (b->vid && seconds >= b->vid_start &&
        ez2_video_advance(b->vid, seconds - b->vid_start) >= 0) {
        const unsigned char *px = ez2_video_pixels(b->vid);

        if (px) {
            static const float uv[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
            float xy[8];

            if (b->vidtex == 0)
                b->vidtex = ezTextureFromPixels(px, ez2_video_width(b->vid),
                                                ez2_video_height(b->vid));
            else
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
        int L;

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
            if (!load_section(b, &b->sec[i], e, live[i])) {
                b->missing++;
                continue;
            }
        }
        /* A .scr tick and a .str frame are both 60 Hz, so a clip's frame is
         * simply how long it has been running - MODULO the clip for a
         * type-3 record and BOUNDED by it for a type-2: the player's
         * advance @0x4029b0 rewinds a looping clip when every layer has
         * finished and DETACHES a one-shot one, so a finished one-shot
         * layer goes dark rather than freezing on its last pose. Legacy
         * clips store no frame count and keep the old freeze. */
        {
            int fr = (int)(tick - e->tick);
            int n = b->sec[i].clip.frame_count;

            if (n > 0) {
                if (e->type == EZ2_SCR_LOOP)
                    fr %= n;
                else if (fr >= n)
                    continue;
            }
            for (L = 0; L < b->sec[i].clip.layer_count; L++)
                draw_layer(&b->sec[i].clip.layers[L], &b->sec[i].layers[L],
                           fr, 0.0f, 0.0f);
        }
        b->drawn++;
    }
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
};

ez2_bga_clip *ez2_bga_clip_open(const char *str_path)
{
    ez2_bga_clip *c = (ez2_bga_clip *)calloc(1, sizeof *c);
    unsigned char *bytes;
    size_t n = 0, i, cut = 0;

    if (c == 0)
        return 0;
    for (i = 0; str_path[i]; i++)
        if (str_path[i] == '/' || str_path[i] == '\\')
            cut = i;
    if (cut > 0 && cut < sizeof c->dir)
        snprintf(c->dir, sizeof c->dir, "%.*s", (int)cut, str_path);
    else
        snprintf(c->dir, sizeof c->dir, ".");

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
    if (!section_load_textures(c->dir, &c->s)) {
        free(c);
        return 0;
    }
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

/* The engine's setCell (@0x402910's texture form): the intro clip's layers
 * 4 and 5 carry the MODE'S own text plate, stored into slot 0 of each by
 * the matched constructor @0x46a260. The image path goes through
 * ezTextureLoad, so the platform's case and .bmp->.abm fallbacks apply. */
int ez2_bga_clip_set_texture(ez2_bga_clip *c, int layer, int slot,
                             const char *image_path)
{
    LayerTex *lt;
    EzTexture *t;

    if (c == 0 || layer < 0 || layer >= c->s.clip.layer_count || slot < 0)
        return 0;
    t = ezTextureLoad(image_path);
    if (t == 0)
        return 0;
    lt = &c->s.layers[layer];
    /* A caller may store into a slot the clip itself never declared - the
     * intro's mode plate goes into slot 0 of a layer with no texture list
     * at all - so the array grows here rather than being clamped. */
    if (slot >= lt->cap) {
        int ncap = slot + 1;
        EzTexture **nt = (EzTexture **)realloc(lt->tex,
                                               (size_t)ncap * sizeof *nt);

        if (nt == 0) {
            ezTextureFree(t);
            return 0;
        }
        memset(nt + lt->cap, 0, (size_t)(ncap - lt->cap) * sizeof *nt);
        lt->tex = nt;
        lt->cap = ncap;
    }
    if (slot < lt->count && lt->tex[slot])
        ezTextureFree(lt->tex[slot]);
    while (lt->count <= slot)
        lt->tex[lt->count++] = 0;
    lt->tex[slot] = t;
    return 1;
}

void ez2_bga_clip_draw(const ez2_bga_clip *c, int frame)
{
    ez2_bga_clip_draw_at(c, frame, 0.0f, 0.0f);
}

void ez2_bga_clip_draw_at(const ez2_bga_clip *c, int frame, float dx, float dy)
{
    int L;

    if (c == 0)
        return;
    for (L = 0; L < c->s.clip.layer_count; L++)
        draw_layer(&c->s.clip.layers[L], &c->s.layers[L], frame, dx, dy);
}

void ez2_bga_clip_textures(const ez2_bga_clip *c, int *have, int *want)
{
    int L, t, h = 0, w = 0;

    if (c != 0)
        for (L = 0; L < c->s.clip.layer_count; L++)
            for (t = 0; t < c->s.layers[L].count; t++) {
                w++;
                h += c->s.layers[L].tex[t] != 0;
            }
    if (have) *have = h;
    if (want) *want = w;
}

void ez2_bga_clip_free(ez2_bga_clip *c)
{
    if (c) {
        free_section(&c->s);
        free(c);
    }
}

/* ---- the looping video backdrop ------------------------------------------ */

struct ez2_bga_video {
#ifdef EZ2_HAVE_VIDEO
    ez2_video *vid;
    EzTexture *tex;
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

    if (ez2_video_open(path, &v) != EZ2_VIDEO_OK)
        return 0;
    b = (ez2_bga_video *)calloc(1, sizeof *b);
    if (b == 0) {
        ez2_video_close(v);
        return 0;
    }
    b->vid = v;
    b->duration = ez2_video_duration(v);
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

void ez2_bga_video_draw(ez2_bga_video *b, double seconds)
{
#ifdef EZ2_HAVE_VIDEO
    double t;

    if (b == 0 || b->vid == 0)
        return;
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
    if (ez2_video_advance(b->vid, t) >= 0) {
        const unsigned char *px = ez2_video_pixels(b->vid);

        if (px) {
            if (b->tex == 0)
                b->tex = ezTextureFromPixels(px, ez2_video_width(b->vid),
                                             ez2_video_height(b->vid));
            else
                ezTextureUpdate(b->tex, px);
        }
        video_blit(b);
    }
#else
    (void)b;
    (void)seconds;
#endif
}

void ez2_bga_video_free(ez2_bga_video *b)
{
#ifdef EZ2_HAVE_VIDEO
    if (b) {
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

int ez2_bga_has_scene(const ez2_bga *b) { return b && b->have_scene; }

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
