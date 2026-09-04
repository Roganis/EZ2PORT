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

/* THE ROW'S RUNTIME HALF - what the engine keeps beside each row of the cell
 * table (include/obj402860.h): the cursor onto the key in force, and the
 * accumulated VideoBlit the tween writes into (`outs[r]` at head+0x27810).
 * `cp` is the copy the tick hands the blit - it differs from `out` only for
 * the ping-pong frame mode, which computes its cell without storing it. An
 * ez2_str_key IS a VideoBlit with the two ints in front (ez2/str.c reads it
 * at the same offsets the engine leaves it at in the file), so it doubles as
 * the accumulator. */
typedef struct {
    int          cursor;   /* -1 once past the row's last key: RETIRED */
    ez2_str_key  out;
    ez2_str_key  cp;
    int          drawn;    /* the last tick reached this row's draw */
} RowState;

/* One section's loaded clip. `event` is the index into the scene's event list
 * that this was loaded for; -1 means nothing is loaded.
 *
 * THE PLAYER IS STATEFUL, BECAUSE THE ENGINE'S IS. Obj402860's tick
 * @0x403940 does not evaluate "the pose at frame f"; it ADDS the delta key in
 * force to the accumulator once per frame. A stateless drawer that lerps
 * between pose keys - which is what this was - gets the position right by
 * accident (the authoring tool writes the delta as the difference over the
 * span) and everything else wrong: the delta also carries the colour and
 * alpha (every fade in the library is one), the uv offset (a panning
 * backdrop), the quad corners (a zoom) and the angle, and none of those
 * were applied. bg/Feel/s01.str fades its layers in at +5.1 a frame and out
 * at -2.55; the old drawer snapped them. So the section keeps the engine's
 * state - `f8` frames ticked, `retired` rows, the per-row cursors and
 * accumulators - and a draw at frame f is "tick up to f" (seek @0x402d60 is
 * exactly this loop) followed by the blits the last tick produced. */
typedef struct {
    int        event;
    ez2_str    clip;
    LayerTex  *layers;
    RowState  *rows;
    int        f8;         /* the engine's frame counter: the next tick is frame f8 */
    int        played;     /* ticks run since the last seek rewind - NOT reset by a loop */
    int        retired;    /* f20c - rows whose cursor has run off the end */
    int        fc;         /* how many must retire for the table to be done */
    int        loop;       /* f4 - attach()'s flag: 1 rewinds, 0 detaches */
    int        finished;   /* a one-shot that has run out: draws nothing */
} Section;

/* ---- the tween tick, Obj402860::m403940 @0x403940 -------------------------
 *
 * Transcribed from ../../src/accessors.cpp (100% match), minus the draw: this
 * only advances the state and records, per row, the blit to draw. Per row
 * with a track: skip when retired or before its first key; when a later key
 * starts THIS frame, advance the cursor (retire it, and count that, once the
 * last key is reached); a jump key (frametype 0) is copied into the
 * accumulator, and the cursor moves once more if the next key shares its
 * time - that is how the (pose, delta) pairs every clip is authored in hand
 * the delta over; a delta key (frametype 1) is ADDED channel by channel,
 * and its frame mode says how the cell index moves. The speed guard is the
 * engine's own: a layer that does not animate carries +inf there.
 *
 * Two things the engine does by accident are not carried: it reads key[1]
 * past a row's last key (which would be the next row's cell count), and it
 * writes the zeroed speed back into the file image. Neither is reachable
 * in the shipped library - no same-time pair ends at a row's last key
 * (checked over every .str under bg/ and system/). */
/* reset @0x4029xx as the loop rewind calls it: the engine's counter, the
 * retired count and the cursors go back to the start. NOT `played` - that
 * is the port's own count of ticks run, which section_seek compares the
 * caller's frame against, and a loop that reset it would rewind the seek
 * too: every draw past the clip's length would tick forever. (It did.) */
static void rows_reset(Section *s)
{
    int r;

    s->f8 = 0;
    s->retired = 0;
    for (r = 0; r < s->clip.layer_count; r++) {
        s->rows[r].cursor = 0;
        s->rows[r].drawn = 0;
    }
}

static void section_reset(Section *s)
{
    rows_reset(s);
    s->played = 0;
    s->finished = 0;
}

/* attach @0x4028b0: rows to retire = the row count, less one when row 0 has
 * no track at all - which is nearly every clip, layer 0 being the clear
 * colour's slot (see section_draw). Without that adjustment a clip with an
 * empty first row could never finish and never loop. */
static int section_prepare(Section *s, int loop)
{
    s->rows = (RowState *)calloc((size_t)(s->clip.layer_count > 0
                                          ? s->clip.layer_count : 1),
                                 sizeof *s->rows);
    if (s->rows == 0)
        return 0;
    s->loop = loop;
    s->fc = s->clip.layer_count;
    if (s->clip.layer_count > 0 && s->clip.layers[0].key_count == 0)
        s->fc--;
    section_reset(s);
    return 1;
}

static int key_time(const ez2_str_layer *la, int i)
{
    return (i >= 0 && i < la->key_count) ? la->keys[i].framenum : -1;
}

static void blit_add(ez2_str_key *out, const ez2_str_key *k)
{
    int i;

    out->pos[0] += k->pos[0];
    out->pos[1] += k->pos[1];
    for (i = 0; i < 4; i++) out->uv0[i]  += k->uv0[i];
    for (i = 0; i < 4; i++) out->uv1[i]  += k->uv1[i];
    for (i = 0; i < 8; i++) out->quad[i] += k->quad[i];
    for (i = 0; i < 4; i++) out->color[i] += k->color[i];
    out->rotation += k->rotation;
}

/* One frame. Returns 0 when a one-shot table has run out - the engine's
 * `return 0` before the row loop, after which the player draws nothing. */
static int section_tick(Section *s)
{
    int r;

    if (s->retired >= s->fc) {
        if (!s->loop) {
            s->finished = 1;
            return 0;
        }
        rows_reset(s);
    }
    for (r = 0; r < s->clip.layer_count; r++) {
        const ez2_str_layer *la = &s->clip.layers[r];
        RowState *rs = &s->rows[r];
        const ez2_str_key *key;
        int dt, cur;

        rs->drawn = 0;
        if (la->key_count == 0)
            continue;
        if (rs->cursor == -1)
            continue;
        cur = rs->cursor;
        key = &la->keys[cur];
        dt = s->f8 - key->framenum;
        if (dt < 0)
            continue;
        if (dt != 0 && key_time(la, cur + 1) == s->f8) {
            cur++;
            rs->cursor = cur;
            if (cur >= la->key_count - 1) {
                rs->cursor = -1;
                s->retired++;
            }
            key = &la->keys[cur];
        }
        if (key->frametype == 0) {
            rs->out = *key;
            rs->cp  = *key;
            if (rs->cursor != -1 && key_time(la, cur + 1) == key->framenum)
                rs->cursor++;
        } else {
            float speed = key->anim_delta;
            float count = (float)la->texture_count;

            if (!(speed <= 100000.0f))
                speed = 0.0f;
            blit_add(&rs->out, key);
            rs->cp = rs->out;
            switch (key->anim_type) {
            case 1:
                rs->out.texture_id = key->texture_id + rs->out.texture_id;
                rs->cp.texture_id = rs->out.texture_id;
                break;
            case 2:
                rs->out.texture_id = speed + rs->out.texture_id;
                if (rs->out.texture_id >= count)
                    rs->out.texture_id = count - 1.0f;
                rs->cp.texture_id = rs->out.texture_id;
                break;
            case 3:
                rs->out.texture_id = speed + rs->out.texture_id;
                if (rs->out.texture_id >= count)
                    rs->out.texture_id -=
                        (float)(int)(rs->out.texture_id / count) * count;
                rs->cp.texture_id = rs->out.texture_id;
                break;
            case 4:
                rs->out.texture_id -= speed;
                if (0.0f > rs->out.texture_id) {
                    float f = rs->out.texture_id -
                              (float)(int)(rs->out.texture_id / count) * count;
                    if (0.0f > f)
                        f = count + f;
                    rs->out.texture_id = f;
                }
                rs->cp.texture_id = rs->out.texture_id;
                break;
            case 5: {
                int n = (int)((float)dt * speed + rs->out.texture_id);
                int per = la->texture_count - 1;
                int q;

                if (per > 0) {
                    q = n / per;
                    if (q & 1)
                        n = (q + 1) * per - n;
                    else
                        n = n - q * per;
                }
                rs->cp.texture_id = (float)n;
                break;
            }
            default:
                break;
            }
        }
        rs->drawn = 1;
    }
    s->f8++;
    s->played++;
    return 1;
}

/* seek @0x402d60: back to the start when asked for an earlier frame, then
 * tick up to and including `frame`. A finished one-shot stays finished until
 * it is rewound. */
static void section_seek(Section *s, int frame)
{
    if (s->rows == 0)
        return;
    if (frame < 0)
        frame = 0;
    if (frame < s->played - 1 || (s->finished && frame < s->played))
        section_reset(s);
    while (s->played <= frame && !s->finished)
        section_tick(s);
}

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
    free(s->rows);
    s->rows = 0;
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
    int loop = (e->type == EZ2_SCR_LOOP);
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
    if (!section_prepare(s, loop))
        return 0;
    s->event = event_index;
    return 1;
}

/* ---- drawing ------------------------------------------------------------- */

/* The frame after which this layer draws nothing, which is where the clip is
 * over: the engine retires a row's cursor once it passes the row's last key
 * (section_tick above), and the table is done when every row has. What
 * ez2_bga_clip_frames reports. */
static int layer_last_frame(const ez2_str_layer *la)
{
    return la->key_count > 0 ? la->keys[la->key_count - 1].framenum : -1;
}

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
static void draw_blit(const LayerTex *lt, const ez2_str_key *d,
                      float dx, float dy)
{
    float xy[8], uv[4], s, c;
    unsigned int argb;
    int cell = (int)d->texture_id, a, i;

    if (cell < 0 || cell >= lt->count || lt->tex[cell] == 0)
        return;

    argb = (colour_byte(d->color[3]) << 24) | (colour_byte(d->color[0]) << 16) |
           (colour_byte(d->color[1]) <<  8) |  colour_byte(d->color[2]);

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
     * the whole library - drawn single-stage here). */
    for (i = 0; i < 4; i++)
        uv[i] = d->uv0[i];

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
    ezSetCombiner(d->stage_mode >= 0 && d->stage_mode < 5 ? d->stage_mode : 0);
    if (d->src_blend > 0 && d->dst_blend > 0)
        ezSetBlend(d->src_blend, d->dst_blend);
    else
        ezSetBlend(5, 6);
    ezBindTexture(0, lt->tex[cell]);
    ezDrawQuad(xy, uv, argb);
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
static int section_draw(const Section *s, float dx, float dy)
{
    int r, n = 0;

    if (s->rows == 0 || s->finished)
        return 0;
    for (r = 0; r < s->clip.layer_count; r++) {
        const RowState *rs = &s->rows[r];

        if (!rs->drawn)
            continue;
        if (r == 0) {
            unsigned int rgb = (colour_byte(rs->cp.color[0]) << 16) |
                               (colour_byte(rs->cp.color[1]) <<  8) |
                                colour_byte(rs->cp.color[2]);

            ezFillRect(0, 0, 640, 480, 0xff000000u | rgb);
        } else {
            draw_blit(&s->layers[r], &rs->cp, dx, dy);
        }
        n++;
    }
    return n;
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
         * simply how long it has been running. The player loops or
         * finishes BY ITS OWN RULE (section_tick): a type-3 record's clip
         * rewinds once every row has retired, a type-2's goes dark then
         * and stays dark until the section's next record. The header's
         * frame count plays no part - the engine never reads it for this,
         * and using it here made a clip whose keys stop short of it hang
         * on black, and one whose keys run past it cut early. */
        section_seek(&b->sec[i], (int)(tick - e->tick));
        if (section_draw(&b->sec[i], 0.0f, 0.0f) > 0)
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
    /* Looping, as the flavour screens attach theirs (m41b2f0 state 2): a
     * caller that runs past the last key sees the clip start over rather
     * than vanish, and every caller that wants a hold clamps the frame. */
    if (!section_prepare(&c->s, 1)) {
        free_section(&c->s);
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

void ez2_bga_clip_draw(ez2_bga_clip *c, int frame)
{
    ez2_bga_clip_draw_at(c, frame, 0.0f, 0.0f);
}

void ez2_bga_clip_draw_at(ez2_bga_clip *c, int frame, float dx, float dy)
{
    if (c == 0)
        return;
    section_seek(&c->s, frame);
    section_draw(&c->s, dx, dy);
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
