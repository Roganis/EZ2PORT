/* Writing a file the player would miss: scores, settings, key map, lamps.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * `fopen(path, "wb")` empties the file before a byte of the new one exists, so
 * a cabinet switched off at the wrong moment, or a full disk, left nothing at
 * all. Here the new contents go to `<path>.tmp`, reach the disk, and only then
 * take the old file's place in one step: whatever happens, `path` is either
 * the old file or the new one. */
#ifndef EZ2_SAVEFILE_H
#define EZ2_SAVEFILE_H

#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ez2_savefile {
    FILE *f;
    char  path[2048];              /* what it replaces, links followed */
    char  tmp[2048 + 8];
} ez2_savefile;

/* Open the temporary file; write to the FILE* it returns. 0 on failure. */
FILE *ez2_savefile_open(ez2_savefile *s, const char *path);

/* Finish: 1 when `path` now holds the new contents, 0 when anything went
 * wrong - in which case `path` is as it was. Always closes. */
int   ez2_savefile_commit(ez2_savefile *s);

/* Give up: the temporary file goes, `path` is as it was. */
void  ez2_savefile_abandon(ez2_savefile *s);

/* Both steps for contents already in memory. */
int   ez2_savefile_write(const char *path, const void *data, size_t n);

/* `from` takes `to`'s place in one step, on Windows too. 1 on success. */
int   ez2_savefile_replace(const char *from, const char *to);

#ifdef __cplusplus
}
#endif

#endif
