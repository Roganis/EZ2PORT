/* EZ2AC `.str` - layer animation clips.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * A `.str` is a Ragnarok-Online-derived `STRM` clip: a fixed frame rate, a
 * frame count, and a stack of layers, each owning a list of texture names and
 * a list of keyframes. The engine reads one through KGraphics::loadStr
 * @0x402de0 and hands the result to Obj402860::attach @0x4028b0.
 *
 * THREE VARIANTS SHIP IN THE GAME, all handled here. See ../../docs/PORTING.md
 * section 9 for how each was established.
 *
 *   v148     "STRM" + u32 148     10,579 files - the modern one
 *   ascii    "STRM 1.0.0 \0"           1 file
 *   legacy   no magic at all          13 files - 88-byte keyframes
 *
 * PROVENANCE: the v148 layout is RE knowledge from ../../../EZ2REWRITE
 * (reverse-engineering/file-formats.md, citing github.com/skardach/
 * ro-str-viewer). The other two were derived here. See ../ATTRIBUTION.md.
 */
#ifndef EZ2_STR_H
#define EZ2_STR_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_STR_NAME 128

typedef enum ez2_str_variant {
    EZ2_STR_V148 = 0,     /* "STRM" + u32 148 */
    EZ2_STR_ASCII,        /* "STRM 1.0.0 \0"  */
    EZ2_STR_LEGACY,       /* no magic; 88-byte keyframes */
    EZ2_STR_VCMF          /* DJMAX "VCMF" clip: 140-byte texture entries, the
                           * same 124-byte v148 keyframe (see str.c) */
} ez2_str_variant;

typedef struct ez2_str_key {
    int   framenum;
    int   frametype;
    float pos[2];         /* x, y in screen pixels */
    /* THE UV RECT IS [u, v, WIDTH, HEIGHT] - an offset and a SIZE, not
     * end-coordinates. The prior RE calls this the single most important
     * gotcha in the format, and it is easy to get wrong silently. */
    float uv0[4];
    /* NOT a next-frame rect, and NOT interpolated toward: the engine's
     * single-texture blit m402f70 @0x402f70 reads uv0 alone
     * (../../src/kgraphicsblit2.cpp:60). uv1 is the SECOND TEXTURE STAGE's
     * rect, used only by the two-texture blit m401d80 @0x401d80, which
     * m4038f0 @0x4038f0 dispatches to for a multi-frame layer whose stage
     * mode is 5 or more. The port drew neither stage that way and lerped
     * uv0 toward uv1 instead, which animated 22.6% of the library's
     * layers that should have been still. */
    float uv1[4];
    /* Draw-quad corners, ordered ax,bx,cx,dx then ay,by,cy,dy - all four x
     * before all four y, which is not the order a reader expects. */
    float quad[8];
    float texture_id;
    int   anim_type;
    float anim_delta;
    /* Rotation as an index into the engine's 1024-entry sin/cos tables
     * (@0x4a5228 / @0x4a6228); 1024 is a full turn, and the engine masks with
     * 0x3ff. Not radians. */
    float rotation;
    float color[4];       /* R,G,B,A in 0..255, not 0..1 */
    int   src_blend;      /* D3DRS_SRCBLEND  */
    int   dst_blend;      /* D3DRS_DESTBLEND */
    /* THE TEXTURE STAGE RECIPE, VideoBlit +0x70 `stageMode` - an INT, one of
     * KGraphics::m408130's sixteen (../../src/kgraphics2.cpp). The blit
     * dispatcher m4038f0 sends a multi-cell layer with a mode of five or
     * more to the two-texture blit; everything else draws single-stage
     * under this recipe. It was read as a float `blend` ("inter-frame
     * blend factor", from the RO prior art) and never used; the library
     * carries 0 on 99.97% of keys, with 2, 5, 13 and 15 on the rest. */
    int   stage_mode;
} ez2_str_key;

/* WHERE IN ITS FILE A CELL ACTUALLY IS - a VCMF texture entry's 12 trailing
 * bytes, `u16 x0, y0, x1, y1` and a word. The same picture file is named by
 * ten layers of the DJMAX common background and each one takes a DIFFERENT
 * PIECE of it: `pannel.png` is a 128x128 sheet holding the four corners and
 * the four edges of one picture frame, and the ten layers assemble them
 * around the song's jacket. Drawing the whole sheet in each slot - which is
 * what an entry without this read does - puts ten complete little frames on
 * the screen instead of one big one (the owner, 2026-09-14).
 *
 * `x0 == 0xffff` is the unset rect: use the whole file, which is what 26,085
 * of the library's 29,500 entries say. 599 carry a real sub-rect. A rect that
 * does not fit the file it names is ignored the same way - 164 do not, all of
 * them entries whose word is 1, so the word is not a flag this needs.
 *
 * `valid` is 0 for an STRM clip, which has no such bytes at all. */
typedef struct ez2_str_rect {
    int valid;
    int x0, y0, x1, y1;
} ez2_str_rect;

typedef struct ez2_str_layer {
    int            texture_count;
    char         (*textures)[EZ2_STR_NAME];
    ez2_str_rect  *rects;        /* texture_count of them, or null */
    int            key_count;
    ez2_str_key   *keys;
} ez2_str_layer;

typedef struct ez2_str {
    ez2_str_variant variant;
    int             fps;           /* 60 in every file seen */
    int             frame_count;
    int             layer_count;
    int             subtype;       /* VCMF only: file+8; 2/3 add a 92-byte
                                    * per-layer header (0 for BGA clips) */
    ez2_str_layer  *layers;
} ez2_str;

/* WHICH CELL OF `la`'s TEXTURE LIST IS ON SCREEN AT `frame`, given that the
 * layer resolved `count` of them; -1 when it has none. This is the layer's
 * frame-CYCLING rule - `anim_type` / `anim_delta` - in CLOSED FORM over the
 * frame index. scene/bga.c no longer draws through it: it keeps the engine's
 * own per-row state and ticks the delta keys (every channel, not just the
 * cell), which is what the original's tween @0x403940 does. This stays as
 * the format's statement of the rule and as the tests' cross-check; the two
 * agree wherever the per-tick step is constant, which is every mode. */
int  ez2_str_cell(const ez2_str_layer *la, int frame, int count);

/* Returns 0, or a negative ez2_str_err. Caller must ez2_str_free on success. */
int  ez2_str_parse(const unsigned char *data, size_t n, ez2_str *out);
void ez2_str_free(ez2_str *s);
/* A deep copy - layers, texture names, rects and keys - into `out`, which
 * the caller ez2_str_frees. An editor keeps its own clip and hands the
 * player a copy (scene/bga.h ez2_bga_clip_open_str). Returns EZ2_STR_OK, or
 * EZ2_STR_ERR_MEM with `out` left empty. */
int  ez2_str_copy(const ez2_str *src, ez2_str *out);

/* THE WRITER, AND IT WRITES v148 ONLY (MODDING.md section 5, decision 4).
 *
 * `ez2_str_encode` lays the clip out as a v148 file in a malloc'd buffer the
 * caller frees; `ez2_str_write` does the same to a path. A clip that came in
 * as v148 comes out BYTE-IDENTICAL - verified over the whole library by
 * tools/ez2roundtrip.c, and it can be, because the reader drops nothing: the
 * 16 header pad bytes are zero in all 10,579 files, every 128-byte texture
 * name is zero past its NUL, and no file carries a byte after its last key.
 * An `ascii` or `legacy` clip is written as v148 too and is therefore NOT
 * byte-identical to its source - the engine reads the result the same way,
 * which is what a mod needs; the 14 such files are excluded from the identity
 * test by variant. A VCMF clip is refused (EZ2_STR_ERR_UNWRITABLE): the
 * reader rescaled it into EZ2's screen and masked its frametypes, and the
 * cabinet has no reader for it anyway.
 *
 * Floats are written as their bits. Counts are checked against the reader's
 * own limits, so what this writes always parses back. */
int  ez2_str_encode(const ez2_str *s, unsigned char **out, size_t *n);
int  ez2_str_write(const char *path, const ez2_str *s);

enum ez2_str_err {
    EZ2_STR_OK        =  0,
    EZ2_STR_ERR_SHORT = -1,
    EZ2_STR_ERR_MAGIC = -2,   /* no variant's header fits */
    EZ2_STR_ERR_COUNT = -3,   /* a count is implausible */
    EZ2_STR_ERR_TRUNC = -4,   /* the body runs past the end of the file */
    EZ2_STR_ERR_MEM   = -5,
    EZ2_STR_ERR_UNWRITABLE = -6,   /* the writer has no form for this clip */
    EZ2_STR_ERR_IO    = -7    /* the file could not be created or written */
};

const char *ez2_str_strerror(int err);
const char *ez2_str_variant_name(ez2_str_variant v);

#ifdef __cplusplus
}
#endif

#endif /* EZ2_STR_H */
