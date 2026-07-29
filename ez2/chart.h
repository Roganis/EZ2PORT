/* EZ2AC `.ez` charts - the EZFF format.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * THIS IS IN THE "MUST BE EXACT" COLUMN (../../docs/PORTING.md section 4d).
 * Chart interpretation is the game; a port may draw it however it likes but
 * must read it identically. So this file follows the decomp's own MATCHED code
 * rather than the prior RE wherever the two differ - and they do differ.
 *
 * Sources, in order of authority:
 *   ../../src/note.cpp        NoteConvert @0x410ef0 - MATCHED. The record
 *                             layout and the full type table come from here.
 *   ../../wip/loadez-411460.cpp   EzChart::loadEZ - decoded, gives the file
 *                             and track header layouts.
 *   ../../../EZ2REWRITE/reverse-engineering/file-formats.md  the prior RE,
 *                             which supplied the version/record-size table and
 *                             the velocity/pan semantics.
 *
 * A `.ez` on disk is ENCRYPTED. Decrypt it with ez2_decrypt and the EZ2_KEY_EZ
 * table first; what this parses is the plaintext, which begins "EZFF".
 */
#ifndef EZ2_CHART_H
#define EZ2_CHART_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_CHART_NAME 65      /* 64 stored bytes plus a terminator */

/* On-disk record types, straight from the switch in NoteConvert @0x410ef0.
 * The prior RE documented only the first four; the matched code has eight
 * plus an open-ended tail, and a parser that stops at 4 mis-strides nothing
 * (records are fixed width) but silently drops events. */
typedef enum ez2_note_type {
    EZ2_NOTE_NONE   = 0,
    EZ2_NOTE_NOTE   = 1,   /* a playable note or hold */
    EZ2_NOTE_VOLUME = 2,   /* u8 payload */
    EZ2_NOTE_BPM    = 3,   /* f32 payload */
    EZ2_NOTE_BEATS  = 4,   /* u8 payload - beats per measure */
    EZ2_NOTE_MARK   = 5,   /* no payload */
    EZ2_NOTE_T6     = 6,   /* u32 payload */
    EZ2_NOTE_T7     = 7,   /* u32 payload */
    EZ2_NOTE_OTHER  = 8    /* >= 8: two u32 payloads */
} ez2_note_type;

typedef struct ez2_note {
    unsigned int   tick;
    unsigned char  type;        /* ez2_note_type, as stored */

    /* type 1 only. Defaults are velocity 127 (full) and pan 64 (centre). */
    unsigned short key_index;   /* indexes the sibling .ezi's sample list */
    unsigned char  velocity;
    unsigned char  pan;         /* 0 = hard left, 64 = centre, 127 = hard right */
    unsigned char  unknown;
    unsigned short length;      /* see ez2_note_hold_ticks */

    float          bpm;         /* type 3 */
    unsigned char  value;       /* types 2 and 4 */
    unsigned int   raw[2];      /* types >= 6 */
} ez2_note;

/* A hold's duration in ticks, or 0 for a tap.
 *
 * `length` is biased by 6: 0 or 6 is a tap, anything greater is a hold of
 * `length - 6`. Getting this wrong is a known footgun - see the note on
 * record widths in chart.c. */
unsigned int ez2_note_hold_ticks(const ez2_note *n);

typedef struct ez2_track {
    char       name[EZ2_CHART_NAME];
    unsigned int ticks;
    int        note_count;
    ez2_note  *notes;
} ez2_track;

typedef struct ez2_chart {
    int          version;           /* 4..8 */
    char         name[EZ2_CHART_NAME];
    char         name2[EZ2_CHART_NAME];
    unsigned int ticks_per_measure; /* 192 in every modern chart */
    float        bpm;               /* initial */
    float        bpm2;
    unsigned int total_ticks;
    int          track_count;       /* 64 in every modern chart */
    ez2_track   *tracks;
} ez2_chart;

/* Parse decrypted EZFF bytes. Returns 0 or a negative ez2_chart_err. */
int  ez2_chart_parse(const unsigned char *data, size_t n, ez2_chart *out);
void ez2_chart_free(ez2_chart *c);

/* Bytes per note record for a given chart version.
 * 5 fixed bytes plus a per-version payload: v4 = 5, v5/v6 = 6, v7/v8 = 8. */
int  ez2_chart_record_size(int version);

enum ez2_chart_err {
    EZ2_CHART_OK        =  0,
    EZ2_CHART_ERR_SHORT = -1,
    EZ2_CHART_ERR_MAGIC = -2,   /* not "EZFF" - did you forget to decrypt? */
    EZ2_CHART_ERR_VER   = -3,   /* version outside 4..8 */
    EZ2_CHART_ERR_TRACK = -4,   /* a track header is not "EZTR" */
    EZ2_CHART_ERR_TRUNC = -5,
    EZ2_CHART_ERR_COUNT = -6,
    EZ2_CHART_ERR_MEM   = -7
};

const char *ez2_chart_strerror(int err);

#ifdef __cplusplus
}
#endif

#endif /* EZ2_CHART_H */
