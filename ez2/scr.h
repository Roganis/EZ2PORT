/* EZ2AC `.scr` - the background scene timeline.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * A `.scr` sequences `.str` clips and `.bmp` textures against a song. Loader
 * wrapper @0x45cd40, fix-up pass @0x41b680, sequencer near @0x46be20.
 *
 * TICKS ARE FRAMES AT 60 Hz, not musical ticks - `seconds = tick / 60`. Do not
 * route them through the chart's BPM clock. The prior RE records this as
 * settled after many cabinet iterations, so it is a conclusion, not a guess.
 *
 * ---- the layout, read off @0x41b680 ---------------------------------------
 *
 *     +0x00  "SCR0"
 *     +0x0c  TEN sections, each:
 *              [u32 size]     the authoring tool's byte count - see below
 *              [u32 count]
 *              count records, each:
 *                [u32 tick][u32 type] + a tail whose size the TYPE decides
 *
 *     type 1      8 bytes total, no name    a control record
 *     type 2, 3   136 bytes, name at +8     strcat ".str", loadStr @0x402de0
 *     type 4, 5   164 bytes, name at +36    strcat ".bmp", loadTexture @0x408d00
 *
 * Any other type is a hard error in the original - it logs and returns 0 - and
 * is `EZ2_SCR_ERR_TYPE` here.
 *
 * VERIFIED, NOT INFERRED: walking every SCR0 file in the shipped tree this way
 * lands exactly on the last byte in **294 of 294**. The reader that this
 * replaced scanned for plausible names and read the two words in front, which
 * could not report sections at all and missed the 35 `.bmp` records entirely.
 *
 * **Do not validate against the section `size` word.** The engine never does -
 * it overwrites the header with pointers - and just as well, because the word
 * is computed with 144 for a type-4/5 record where the engine advances 164. It
 * is short by exactly 20 per such record in 23 of the library's 2,940 section
 * headers.
 *
 * ---- what a section IS, read off the sequencer @0x45c6a0 -----------------
 *
 * TEN SECTIONS, TEN CLIP PLAYERS, PLAYED AT ONCE. The scene object holds ten
 * `Obj402860` clip players at +0x1006a0, stride 0x21c, built by the array-ctor
 * iterator @0x41b559 - and the reset @0x41b4a0 walks the ten section headers
 * and the ten players in lockstep. Section `i` drives player `i`. They are
 * concurrent LAYERS, not alternatives, and nothing selects between them.
 *
 * The sequencer is one pass per frame:
 *
 *     (a quoted block of the reconstruction is left out of this copy)
 *
 * In memory each 16-byte header is `{start, playing, cursor, end}`; on disk
 * the first two words are `{size, count}` and the fix-up overwrites them.
 *
 * ---- and what each record type DOES ---------------------------------------
 *
 *     type 1   stop this section's player            @0x402890
 *     type 2   attach the clip, flag 0               @0x4028b0
 *     type 3   attach the clip, flag 1               @0x4028b0
 *     type 4   two fields at +0x10,+0x14 -> @0x406600 on the object at +0x101bb8
 *     type 5   four fields from +8 -> @0x409d90 on the object at +0x102074
 *
 * **So types 2 and 3 differ only in one boolean handed to `attach`** - almost
 * certainly "loop" - and NOT in which timeline they belong to. The earlier
 * reading here, that type 3 was the normal scene and type 2 a "COOL"
 * alternative told apart by a `cool` or `iba` token in the name, was wrong on
 * both counts: the token appears in only 380 of 15,509 events, spread across
 * every type, and the two types reach the same handler.
 *
 * Eleven files have no magic at all; those keep the old name-scanning path and
 * report `section == -1`, because it genuinely cannot tell.
 */
#ifndef EZ2_SCR_H
#define EZ2_SCR_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_SCR_NAME 128
#define EZ2_SCR_SECTIONS 10

/* The record types the fix-up pass @0x41b680 dispatches on. */
typedef enum ez2_scr_rectype {
    EZ2_SCR_CONTROL = 1,   /* 8 bytes, no name */
    EZ2_SCR_STR_A   = 2,   /* names a .str */
    EZ2_SCR_STR_B   = 3,   /* names a .str - same handler as 2 */
    EZ2_SCR_BMP_A   = 4,   /* names a .bmp, and sets three fields the
                              parser writes (a 2.6f among them) */
    EZ2_SCR_BMP_B   = 5    /* names a .bmp */
} ez2_scr_rectype;

typedef struct ez2_scr_event {
    unsigned int tick;                 /* frames at 60 Hz */
    unsigned int type;                 /* an ez2_scr_rectype */
    int          section;              /* 0..9, or -1 in a headerless file */
    char         name[EZ2_SCR_NAME];   /* "" for a control record */
} ez2_scr_event;

typedef struct ez2_scr {
    int            count;
    ez2_scr_event *events;
    int            has_magic;          /* 0 for the legacy headerless files */
    int            section_count[EZ2_SCR_SECTIONS];
} ez2_scr;

/* 1 if this record names a `.str` clip, 0 if a `.bmp` or a control record. */
#define EZ2_SCR_IS_STR(t) ((t) == EZ2_SCR_STR_A || (t) == EZ2_SCR_STR_B)
#define EZ2_SCR_IS_BMP(t) ((t) == EZ2_SCR_BMP_A || (t) == EZ2_SCR_BMP_B)

/* Returns 0, or a negative ez2_scr_err. Caller must ez2_scr_free on success.
 * An empty scene is not an error - a file may legitimately declare ten empty
 * sections. */
int  ez2_scr_parse(const unsigned char *data, size_t n, ez2_scr *out);
void ez2_scr_free(ez2_scr *s);

/* A record's name to the file it means.
 *
 * THE ENGINE DOES NOT strcat THE EXTENSION, IT SETS IT. @0x413000 finds the
 * FIRST `.` in the name and overwrites from there, appending only when there
 * is none - so `WAVE.str` stays `WAVE.str` and a bare `BACK` becomes
 * `BACK.str`. Passing the name through unchanged loses every bare stem, and
 * `bg/rdm/` alone names 130 of them.
 *
 * `ext` is ".str" for a type 2/3 record and ".bmp" for a type 4/5 one. Returns
 * 1 on success. (First dot, not last: a name with two dots truncates at the
 * first, which is what the original does.) */
int ez2_scr_asset_name(const char *record_name, const char *ext,
                       char *out, size_t n);

/* The scene's state at `tick`: for each of the ten sections, the index into
 * `s->events` of the record in force - the last one whose tick has arrived -
 * or -1 for a section that is stopped or has not started.
 *
 * This is the sequencer @0x45c6a0 asked as a question instead of run as a
 * loop, which is what a port wants for scrubbing and for a headless render. A
 * type-1 record stops its section, so it resolves to -1 rather than to itself.
 *
 * `out` must have room for EZ2_SCR_SECTIONS entries. */
void ez2_scr_state_at(const ez2_scr *s, unsigned int tick, int *out);

enum ez2_scr_err {
    EZ2_SCR_OK        =  0,
    EZ2_SCR_ERR_SHORT = -1,
    EZ2_SCR_ERR_EMPTY = -2,   /* headerless, and no names found in it */
    EZ2_SCR_ERR_MEM   = -3,
    EZ2_SCR_ERR_TYPE  = -4,   /* a record type the original rejects too */
    EZ2_SCR_ERR_TRUNC = -5    /* a section runs past the end of the file */
};

const char *ez2_scr_strerror(int err);

#ifdef __cplusplus
}
#endif

#endif /* EZ2_SCR_H */
