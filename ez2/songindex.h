/* The added songs' folder, as it was when last looked at - and kept in a file.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Every added song has its own small song.ini. Opening them all is nothing
 * from memory and sixteen milliseconds EACH from a cold hard disk, so two
 * thousand songs made the first song select of the day wait half a minute.
 * One file holds the text of them all: a folder whose own time has not moved
 * is taken from it, and only the others are opened.
 *
 * A folder's time moves when a file is made, renamed or deleted in it, NOT
 * when song.ini is edited in place. A `verify` pass asks every song.ini for
 * its time and size as well, which costs a question a song and no reading.
 *
 * A folder that is no song - no song.ini, no .bmson - may be a PACK, a folder of
 * songs: those one level down are in the table too, as "Pack/song", and the pack
 * itself as "Pack/". Songs outside packs come first, then the packs by name.
 *
 * A table and its files never change once made: a scan makes a new table that
 * shares the files that stood still. So a thread may scan while others read. */
#ifndef EZ2_SONGINDEX_H
#define EZ2_SONGINDEX_H

#include "keymap.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ez2_songfile {
    char     *folder;           /* its path under the root; a pack's ends in '/' */
    long long dir_time;         /* the folder's */
    long long ini_time;         /* song.ini's, and its size: -1 without one */
    long long ini_size;
    int       bmson;            /* no song.ini, but .bmson files to convert */
    char     *text;             /* song.ini, NUL-terminated */
    size_t    text_n;
    void     *parsed;           /* what `parse` made of the text */
} ez2_songfile;

typedef struct ez2_songtable {
    int            n;
    ez2_songfile **file;
    ez2_keymap     by_folder;   /* the whole path */
    ez2_keymap     by_name;     /* ez2_songfile_name: no packs */
} ez2_songtable;

typedef void *(*ez2_songparse)(const char *text, size_t n);

/* The folder as it is now. What `old` (may be 0) knows and is still true is
 * shared, not read again. `*fresh`, when given, counts what was read or has
 * gone. 0 on no memory. */
ez2_songtable *ez2_songtable_scan(const char *root, const ez2_songtable *old,
                                  int verify, ez2_songparse parse, int *fresh);
/* The table alone; its files may belong to others too. */
void ez2_songtable_free(ez2_songtable *t);
/* With its files, for one that shares none and was made with no `parse`. */
void ez2_songtable_free_all(ez2_songtable *t);

/* The song's own folder name, without its pack's. */
const char *ez2_songfile_name(const ez2_songfile *f);
/* The name of the pack the song is in, 1 if it is in one. */
int         ez2_songfile_pack(const ez2_songfile *f, char *out, size_t n);

int ez2_songtable_has_pack(const ez2_songtable *t, const char *name);
/* The song by that name: of two, the first that has a song.ini. */
const ez2_songfile *ez2_songtable_find(const ez2_songtable *t, const char *name);

/* The file: written in one step; read back only when whole and for `root`. */
int            ez2_songtable_save(const ez2_songtable *t, const char *root, const char *path);
ez2_songtable *ez2_songtable_load(const char *path, const char *root, ez2_songparse parse);

#ifdef __cplusplus
}
#endif

#endif /* EZ2_SONGINDEX_H */
