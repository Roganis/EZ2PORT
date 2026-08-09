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
 * ---- what a section MEANS is still unread ---------------------------------
 *
 * Ten of them exist and all ten are used somewhere (section 0 in 218 files,
 * section 9 in 61). Record types are spread across all of them rather than
 * sorted into them, so a section is not "the .str timeline" and another "the
 * .bmp timeline".
 *
 * An earlier reading here - that type 3 is the normal scene and type 2 a
 * "COOL" alternative, told apart by a `cool` or `iba` token in the NAME - is
 * NOT supported by the library and has been removed. Types 2 and 3 reach the
 * same handler in the parser, and that token appears in only 380 of 15,509
 * events, spread across every type. Whatever selects between parallel scenes
 * is in the sequencer, which is not read yet.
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
