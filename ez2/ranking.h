/* `rank_<mode>_<chart>.bin` — a chart's local top five.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * What the result screen shows and what finishing a chart writes back. Sixty
 * bytes, NOT encrypted - unlike `song.bin` beside it, which needs a cipher and
 * the executable.
 *
 *     +0x00  char name[5][8]   five names, EIGHT bytes each, not terminated
 *     +0x28  int  score[5]
 *
 * The layout is not guessed from the file: the reader's missing-file branch
 * @0x430e62 fills exactly that shape, storing "EZ2AC_FN" a byte at a time with
 * a stride of 8 into one buffer and zeroing `[edx + i*4]` into another, five
 * times. Every shipped file matches - forty bytes of `EZ2AC_FN` then twenty
 * zero bytes - because none of them has ever been played on.
 *
 * The path is `sound\rank_%s_%s%s` (@0x4918a8): the mode name, the song, and a
 * TIER SUFFIX which is one of `.bin`, `-hd.bin`, `-shd.bin`, `-ex.bin`. The
 * mode is spelled as the game spells it (`5keyMix`), which is not how the
 * directories spell it, so lookup goes through ez2_vfs_child like everything
 * else.
 *
 * Two siblings exist and are NOT handled here, because nothing needs them yet:
 * `sound\e_rank_%s_%s%s` @0x4918bc, and `system\ranking\ranking_%s_%s.bin`
 * @0x491984. Their record shape is unread.
 *
 * The other two default names in the binary - `AAAAAAAA` @0x491954 and eight
 * spaces @0x49196c - suggest the entry name is a fixed eight-character field
 * that is padded rather than terminated. Every file confirms it.
 */
#ifndef EZ2_RANKING_H
#define EZ2_RANKING_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_RANK_SLOTS 5
#define EZ2_RANK_NAME  8
#define EZ2_RANK_BYTES (EZ2_RANK_SLOTS * (EZ2_RANK_NAME + 4))   /* 60 */

/* The default the game writes when there is no file: five of these, score 0. */
#define EZ2_RANK_DEFAULT_NAME "EZ2AC_FN"

typedef struct ez2_rank_entry {
    char name[EZ2_RANK_NAME + 1];   /* trailing spaces kept, terminator added */
    int  score;
} ez2_rank_entry;

typedef struct ez2_ranking {
    ez2_rank_entry slots[EZ2_RANK_SLOTS];
} ez2_ranking;

/* Five `EZ2AC_FN` at zero - what @0x430e62 fills in when the file is absent. */
void ez2_ranking_defaults(ez2_ranking *out);

/* Parse exactly EZ2_RANK_BYTES. Returns 0, or a negative ez2_ranking_err. */
int  ez2_ranking_parse(const unsigned char *data, size_t n, ez2_ranking *out);

/* Serialise back to EZ2_RANK_BYTES, so a port that finishes a chart can write
 * the file the game would read. `buf` must hold EZ2_RANK_BYTES. */
void ez2_ranking_write(const ez2_ranking *r, unsigned char *buf);

/* Load a chart's table. `tier` is 0..3 as ez2_songdb numbers them; the file's
 * suffix follows. Missing is not an error - `out` gets the defaults and the
 * call returns EZ2_RANKING_ABSENT, which is what the game does. */
int  ez2_ranking_load(const char *root, const char *mode_name,
                      const char *song, int tier, ez2_ranking *out);

/* Where a score would place, 0..4, or -1 if it does not make the table.
 *
 * Ties do not displace - an equal score places BELOW the one already there,
 * so matching third place lands at four. That is a CHOICE, not a finding: the
 * writer side of this file has not been read, so which way the original breaks
 * a tie is unknown. It is the conventional way round and costs nothing to
 * change if the writer ever says otherwise. */
int  ez2_ranking_place(const ez2_ranking *r, int score);

/* Insert at that place, pushing the rest down and dropping the last. */
void ez2_ranking_insert(ez2_ranking *r, int place, const char *name, int score);

enum ez2_ranking_err {
    EZ2_RANKING_OK     =  0,
    EZ2_RANKING_ABSENT =  1,   /* no file; `out` holds the defaults */
    EZ2_RANKING_ERR_ARG = -1,
    EZ2_RANKING_ERR_SIZE = -2  /* present but not 60 bytes */
};

#ifdef __cplusplus
}
#endif

#endif /* EZ2_RANKING_H */
