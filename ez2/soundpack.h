/* An added song's sounds in one file, `sounds.zip`.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * WHAT IT IS FOR. The game's `.ssf` is raw PCM, one file per keysound. A song
 * made from a BMS has a thousand and more of them: three packs of such songs
 * are 306,000 files and 55 GB, and 81 GB on a drive that gives a file 128 KB
 * at the least. As OGG in one file they are a seventh of that.
 *
 * WHAT IT IS. A plain zip beside the charts, its entries STORED (they are
 * compressed already), one per sound under the name the `.ezi` resolves to
 * with the extension of what it holds:
 *
 *     kick_01.ogg     Ogg Vorbis, unpacked when the song loads
 *     kick_02.ssf     the game's own format, where that is the smaller
 *     lengths.txt     "<frames at 44.1 kHz> <name>" a line, for the .ogg ones
 *
 * A codec works on blocks, so what it gives back can be a few milliseconds
 * short of what went in; two sounds cut from one recording then click where
 * they meet. tools/packsounds.py encodes a little more than the sound and
 * lengths.txt says where to cut: a sound is as long as it was, to the frame.
 *
 * A sound the zip does not have is looked for beside it, as ever. The game's
 * own songs have no sounds.zip and nothing changes for them.
 */
#ifndef EZ2_SOUNDPACK_H
#define EZ2_SOUNDPACK_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_SOUNDPACK_FILE "sounds.zip"

/* `in` to interleaved stereo s16 at 44.1 kHz, `lead` bytes into the malloc'd
 * `*out`. 1 on success. media/audio.c's; the core has no codec of its own, so
 * a program that plays sounds hands it over before it starts a thread. */
typedef int (*ez2_sound_decoder)(const unsigned char *in, size_t n, size_t lead,
                                 unsigned char **out, size_t *frames);
void ez2_sound_set_decoder(ez2_sound_decoder fn);

/* Bytes read from a sound file, as the .ssf image ez2_ssf_parse takes: `bytes`
 * itself unless it is an Ogg, which is decoded and freed. 0 (and freed) when
 * it cannot be. */
unsigned char *ez2_sound_image(unsigned char *bytes, size_t *n);

typedef struct ez2_soundpack ez2_soundpack;

/* The pack of the song in `dir`, read whole; 0 when it has none or it is
 * damaged. `stop`, may be 0, is asked as it goes and ends it. */
ez2_soundpack *ez2_soundpack_open(const char *dir, int (*stop)(void *), void *arg);
void ez2_soundpack_free(ez2_soundpack *p);
int  ez2_soundpack_count(const ez2_soundpack *p);

/* The sound the `.ezi` calls `name` (ez2_ezi_resolve'd; case and extension do
 * not matter) as a malloc'd .ssf image, or 0. `p` may be 0. Any thread, any
 * number at once. */
unsigned char *ez2_soundpack_read(const ez2_soundpack *p, const char *name, size_t *n);

#ifdef __cplusplus
}
#endif

#endif
