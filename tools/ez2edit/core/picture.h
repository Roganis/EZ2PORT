/* A picture dropped into the editor, made a game texture (EZ2EDIT-ROADMAP.md
 * step 3).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * LOAD reads what a theme author has: the game's own .abm and a pack's
 * .dds natively, and - through ez2media's ffmpeg, when the build has it -
 * PNG, JPEG, BMP, WebP, GIF, TGA and the FIRST FRAME of a video. The result
 * is top-down RGBA with `has_alpha` set when the alpha VARIES (ez2/abm.h's
 * meaning: a constant alpha is no alpha).
 *
 * WRITE makes it an .abm the game reads: 32-bit BGRA when the alpha varies,
 * else 24-bit - the tree's own depth for art the game colour-keys on black
 * (ez2_abm_write / ez2_abm_write32, P5).
 *
 * FIT takes it to another picture's size, for a replacement: stretch (both
 * axes to the size), contain (all of it, the rest transparent) or cover
 * (all of the size, the overflow cropped), resampled bilinearly.
 *
 * Replaced in the editor's use of tools/editor/decode.py (the batch tools
 * keep their Python). SVG is not read: it needs a rasteriser the tree does
 * not carry (nanosvg - a download; ask before adding it).
 */
#ifndef EZ2EDIT_PICTURE_H
#define EZ2EDIT_PICTURE_H

#include <stddef.h>

#include "../../../ez2/abm.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum ez2_fit { EZ2_FIT_STRETCH = 0, EZ2_FIT_CONTAIN, EZ2_FIT_COVER } ez2_fit;

int  ez2_picture_load(const char *path, ez2_image *out, char *err, size_t errn);
int  ez2_picture_fit(const ez2_image *in, int w, int h, ez2_fit mode, ez2_image *out);
/* Returns the bits written (24 or 32), or 0. The file it replaces, if any,
 * is kept as .bak1 .. .bak3 (core/io.h). */
int  ez2_picture_write_abm(const ez2_image *img, const char *path);
/* has_alpha recomputed from the pixels: 1 when the alpha is not constant */
int  ez2_picture_alpha_varies(const ez2_image *img);

#ifdef __cplusplus
}
#endif

#endif
