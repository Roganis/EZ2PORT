/* A theme's replacements for the game's files: textures, flipbooks,
 * movies, sounds (EZ2EDIT-ROADMAP.md step 6).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * tools/editor/textures.py, flipbooks.py and sounds.py, in C, rule for
 * rule. A game path (`rel`) is what the tree shows - any case, `.bmp` or
 * `.abm`, `.wav` or `.ssf`; it is resolved against the game root one
 * component at a time ignoring case, and what a theme writes goes at the
 * GAME FILE'S OWN SPELLING under the theme folder, so a theme mirrors the
 * tree. Every write keeps the file it replaces as .bak1..3 (Q8); every
 * reset deletes the theme's copy AND its backups (a theme is a diff).
 *
 * TEXTURES. Export is a PNG of the theme's copy when it has one, else the
 * game's; 24-bit art comes out keyed (black -> transparent, the way the
 * game draws it) unless it is ADDITIVE (blend ONE/ONE or SRCALPHA/ONE -
 * black is its transparency, alpha ignored) or a MASK (9/6, or a *_mask
 * name - kept black and white). Import writes IN THE GAME FILE'S FORMAT,
 * never the picture's: the game's size -> an .abm of the game's depth (32
 * keeps alpha, 24 is flattened on black); exactly twice it -> a BC3 .dds
 * (the HD pack's form); another size only with a fit, else refused. One
 * spelling per texture survives an import (a .dds would win over an .abm).
 * A ZIP (or a folder) holds <game path>.png per texture plus a README.
 *
 * FLIPBOOKS are numbered runs (title0000 .. title0149): the frames come
 * from pictures in name order, a zip, a folder or a video, resampled to
 * the run's length, and nothing is written until every frame fits. A STILL
 * replaces the run with one picture: its first frame, and the clip's layers
 * that flip through the run rewritten to show that one cell (the clip's
 * theme JSON). MOVIES (.spv) become <theme>/<path>.mp4 - copied when the
 * video is already h264 / mpeg4 / vp8 / vp9 in yuv420p (what the port's
 * decoder is built with), re-encoded by the ffmpeg on the PATH otherwise,
 * or encoded from pictures. SOUNDS become <theme>/<path>.ssf, 16-bit (the
 * mixer's), from a WAV directly or anything else through ffmpeg.
 *
 * Returns: 1 done / 0 not, with what happened or why not in `msg`.
 */
#ifndef EZ2EDIT_ASSETS_H
#define EZ2EDIT_ASSETS_H

#include <stddef.h>

#include "picture.h"

#ifdef __cplusplus
extern "C" {
#endif

/* how an import scales a picture of another size: none refuses */
enum { EZ2_ASSET_FIT_NONE = -1 };

/* ---- the files behind a game path ---- */
/* `dir/ref` one component at a time ignoring case, in `dir` ONLY (the
 * engine's ez2_vfs_resolve asks the themes first) */
int  ez2_asset_resolve(const char *dir, const char *ref, char *out, size_t n);
int  ez2_asset_texture_file(const char *root, const char *rel, char *out, size_t n);
/* the theme's spellings of a texture (.abm .bmp .dds), full paths */
int  ez2_asset_theme_textures(const char *theme, const char *rel, char (*out)[1024], int max);
/* the game file relative to the root, in its own spelling */
int  ez2_asset_game_rel(const char *root, const char *file, char *out, size_t n);

/* ---- textures ---- */
/* 0 plain, 1 additive, 2 mask - from how `clip` (a game path, may be 0)
 * draws the texture and from its name */
int  ez2_asset_texture_kind(const char *root, const char *clip, const char *rel);
/* keyed: -1 decides by the kind (24-bit plain art keyed), 0 never, 1 always */
int  ez2_asset_export_png(const char *root, const char *theme, const char *rel, const char *clip,
                          int keyed, const char *png, char *msg, size_t n);
int  ez2_asset_import_texture(const char *root, const char *theme, const char *rel,
                              const char *picture, int fit, char *msg, size_t n);
int  ez2_asset_import_image(const char *root, const char *theme, const char *rel,
                            const ez2_image *img, int fit, char *msg, size_t n);
int  ez2_asset_reset_texture(const char *theme, const char *rel, char *msg, size_t n);

/* A zip - or with `folder` set, a folder - of <game path>.png for `paths`
 * and every texture of `clips`, plus README.txt. Returns the textures written. */
int  ez2_asset_export_set(const char *root, const char *theme, const char *const *paths, int npaths,
                          const char *const *clips, int nclips, const char *dest, int folder,
                          char *msg, size_t n);
/* A zip or a folder of pictures, each at the game path its name spells
 * (<game path>.png, or the game path itself). Returns the textures written. */
int  ez2_asset_import_set(const char *root, const char *theme, const char *src, int fit,
                          char *msg, size_t n);

/* ---- flipbooks ---- */
/* the run `first` belongs to, as game paths relative to the root, in order */
int  ez2_asset_run(const char *root, const char *first, char (*out)[512], int max);
int  ez2_asset_import_run(const char *root, const char *theme, const char *first,
                          const char *const *files, int nfiles, int fit, char *msg, size_t n);
int  ez2_asset_still(const char *root, const char *theme, const char *first, const char *clip,
                     const char *picture, int fit, char *msg, size_t n);
int  ez2_asset_reset_run(const char *root, const char *theme, const char *first, const char *clip,
                         char *msg, size_t n);

/* ---- movies ---- */
int  ez2_asset_movie_file(const char *root, const char *theme, const char *rel, char *out, size_t n);
int  ez2_asset_import_movie(const char *root, const char *theme, const char *rel,
                            const char *const *files, int nfiles, int fps, char *msg, size_t n);
int  ez2_asset_reset_movie(const char *root, const char *theme, const char *rel, char *msg, size_t n);
/* 1 when an ffmpeg can be run from the PATH (asked once): a movie import
 * that is not a plain copy needs one */
int  ez2_asset_have_ffmpeg(void);

/* ---- sounds ---- */
/* the file that plays: the theme's copy first, .wav and .ssf either way */
int  ez2_asset_sound_file(const char *root, const char *theme, const char *rel, char *out, size_t n);
int  ez2_asset_export_wav(const char *root, const char *theme, const char *rel, const char *wav,
                          char *msg, size_t n);
int  ez2_asset_import_sound(const char *root, const char *theme, const char *rel, const char *file,
                            char *msg, size_t n);
int  ez2_asset_reset_sound(const char *theme, const char *rel, char *msg, size_t n);

/* the frames a set of files makes (pictures, zips, folders, videos), `want`
 * of them resampled from however many there are (0 = all); malloc'd
 * array of images, *count set. For the flipbook and the movie. */
ez2_image *ez2_asset_frames(const char *const *files, int nfiles, int want, int *count,
                            char *msg, size_t n);
void ez2_asset_frames_free(ez2_image *f, int count);

#ifdef __cplusplus
}
#endif

#endif
