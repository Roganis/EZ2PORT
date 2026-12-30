/* Sample decoding for the port's user songs (bmson.h): any file ffmpeg reads
 * - OGG, WAV, FLAC, MP3 - to 16-bit stereo PCM at 44.1 kHz, the shape the
 * `.ssf` samples carry.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#ifndef EZ2_MEDIA_AUDIO_H
#define EZ2_MEDIA_AUDIO_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Decode `path` into interleaved stereo s16 at 44100 Hz. `*frames` is the
 * frame count; the buffer is malloc'd. Returns 1 on success. */
int ez2_audio_decode(const char *path, short **pcm, size_t *frames);

/* An Ogg in memory, the same way out but `lead` bytes into the buffer, which
 * leaves the caller room for a header (ez2/soundpack.h's decoder). Any thread. */
int ez2_audio_decode_mem(const unsigned char *in, size_t n, size_t lead,
                         unsigned char **out, size_t *frames);

#ifdef __cplusplus
}
#endif

#endif
