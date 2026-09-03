/* Still-image decoding for the port's user songs (bmson.h): PNG, JPEG, BMP
 * and whatever else ffmpeg's image demuxer reads, to top-down RGBA.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#ifndef EZ2_MEDIA_IMAGE_H
#define EZ2_MEDIA_IMAGE_H

#ifdef __cplusplus
extern "C" {
#endif

/* Decode `path` to a malloc'd top-down RGBA buffer. Returns 1 on success. */
int ez2_image_decode_file(const char *path, unsigned char **rgba, int *w, int *h);

#ifdef __cplusplus
}
#endif

#endif
