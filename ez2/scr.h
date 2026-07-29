/* EZ2AC `.scr` - the background scene timeline.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * A `.scr` sequences `.str` clips against a song: a list of
 * (tick, type, clip name). Loader wrapper @0x45cd40, parser @0x41b680, and the
 * per-frame sequencer near @0x46be20.
 *
 * TICKS ARE FRAMES AT 60 Hz, not musical ticks - `seconds = tick / 60`. Do not
 * route them through the chart's BPM clock. The prior RE records this as
 * settled after many cabinet iterations, so it is a conclusion, not a guess.
 *
 * The `type` field distinguishes parallel timelines. 3 is the normal scene and
 * 2 is a "COOL" / high-gauge alternative whose ticks restart at zero. Which
 * block is which is decided BY NAME (a `cool` or `iba` token), not by tick or
 * by order.
 */
#ifndef EZ2_SCR_H
#define EZ2_SCR_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_SCR_NAME 128

typedef struct ez2_scr_event {
    unsigned int tick;                 /* frames at 60 Hz */
    unsigned int type;                 /* 2 = COOL timeline, 3 = normal */
    char         name[EZ2_SCR_NAME];   /* the .str clip to start */
} ez2_scr_event;

typedef struct ez2_scr {
    int            count;
    ez2_scr_event *events;
    int            has_magic;          /* 0 for the 12 legacy headerless files */
} ez2_scr;

/* Returns 0, or a negative ez2_scr_err. Caller must ez2_scr_free on success.
 *
 * HOW THIS PARSES, AND WHY. A record carrying a clip name is 136 bytes
 * ([u32 tick][u32 type][char[128] name]), but those records are interleaved
 * with 8-byte control records whose grammar is NOT fully resolved - see
 * ../../docs/PORTING.md section 9. Rather than guess at that grammar, this
 * SCANS for clip names and reads the two words in front of each, which is what
 * the prior RE settled on and what a player actually needs. The cost is that
 * the control records are not reported; nothing in the port reads them yet.
 */
int  ez2_scr_parse(const unsigned char *data, size_t n, ez2_scr *out);
void ez2_scr_free(ez2_scr *s);

/* Does this event belong to the parallel "COOL" timeline? Decided by name, per
 * the prior RE - a tick or order test gets it wrong. */
int  ez2_scr_is_cool(const ez2_scr_event *e);

enum ez2_scr_err {
    EZ2_SCR_OK        =  0,
    EZ2_SCR_ERR_SHORT = -1,
    EZ2_SCR_ERR_EMPTY = -2,   /* no clip references found at all */
    EZ2_SCR_ERR_MEM   = -3
};

const char *ez2_scr_strerror(int err);

#ifdef __cplusplus
}
#endif

#endif /* EZ2_SCR_H */
