/* User songs - the route-3 packages `tools/bmson2ez.py` writes.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * A package is one folder under the user-songs root, named by the song KEY,
 * holding a plaintext `song.ini` and beside it everything a shipped song
 * spreads over `sound/<key>/`, `system/disc/`, `system/songname/`,
 * `system/preview/`, `system/eyecatch/` and `video/<key>/` (BMSON.md,
 * section 7). Nothing in the game tree is touched: the packages are merged
 * into the per-mode song table AFTER `song.bin` is read, and every resolver
 * that would look under the game root asks here first.
 *
 *     [Song]     Key, Title, Artist, Genre, Category (1..47, default 1), Version
 *     [Charts]   <Mode>.<Tier> = <level>      NM / HD / SHD / EX
 *     [Assets]   Disc, Songname, Eyecatch, Preview   (file names in the folder)
 *     [Bga]      File, StartMs, Pictures
 *
 * The chart files are named exactly like shipped ones (`streetmix1p-<key>.ez`
 * and friends), so ez2_songdb_charts and ez2_stage_chart only need the
 * folder swapped; their bytes are PLAINTEXT, which ez2_file_read_decrypted
 * recognises by content. The keysound index may use every slot the record
 * width allows (ezi.h), not the original's 0x800.
 *
 * A PACK is a folder of packages: `<root>/<Pack>/<key>/song.ini`. Its songs join
 * the category of the pack's name, whatever their song.ini says, and it gets a
 * tab and a section in categories.ini by itself (usercats.h).
 *
 * This is a pure lookup module with one piece of process state: the root.
 * It is set once from the command line (or the config directory's `songs/`),
 * and every function returns 0 / does nothing while it is unset. */
#ifndef EZ2_USERSONGS_H
#define EZ2_USERSONGS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

struct ez2_songdb;

/* The packages' parent folder. NULL or "" turns the whole module off. */
void        ez2_usersongs_set_root(const char *dir);
const char *ez2_usersongs_root(void);

/* A bmson folder dropped into the root is converted on the spot: the merge
 * calls the importer for every subfolder that has .bmson files and no
 * song.ini (bmson.h does the work; the caller supplies it so this module
 * stays free of codec libraries). The importer writes `<root>/<key>/`,
 * copies the key to `key_out`, and returns the number of charts written. */
typedef int (*ez2_usersongs_importer)(const char *folder, const char *out_root,
                                      char *key_out, size_t key_n);
void ez2_usersongs_set_importer(ez2_usersongs_importer fn);

/* Called before each folder the importer is about to convert: its name, its
 * position (0-based) and how many folders this pass converts in all. A
 * player sees the conversion as a pause before the song select, so the
 * caller can draw a screen saying which song and how many are left. */
typedef void (*ez2_usersongs_progress)(const char *folder, int index, int total,
                                       void *user);
void ez2_usersongs_set_progress(ez2_usersongs_progress fn, void *user);

/* Run the importer over the root now (the merge does this too). Returns how
 * many folders were converted. */
int ez2_usersongs_import_pending(void);

/* The package folder for `key` (case-insensitive), 1 if it exists. */
int ez2_usersongs_dir(const char *key, char *out, size_t n);

/* LOOK AT THE FOLDER NOW, ON A THREAD, for the merge to come: asked while the
 * title and the mode select show, so the song select need not wait. A merge
 * nobody asked this for looks for itself. The look starts from `index` (a file
 * in the settings folder; songindex.h), so a cold disk is not asked for every
 * song.ini. Both from the main thread; the index is set before the first. */
void ez2_usersongs_set_index(const char *path);
void ez2_usersongs_scan(void);
/* The same index, for a program beside the game: it is the game's, and not written. */
void ez2_usersongs_read_index(const char *path);

/* For the log: how long the last look took until a merge could use it, and in
 * all (0 while it goes on), and how many songs it had to read. Returns how many
 * folders there are. */
int  ez2_usersongs_scan_times(double *first_ms, double *all_ms, int *fresh);

/* Append every package that offers charts for `mode_name` to `db`: one entry
 * per song (key, title as the name, the four tier levels) and its key into
 * the song.ini's category group (1..48; 48, the port's own CUSTOM category
 * after the game's 47, when unsaid). Returns how many
 * were added. Idempotent for a table that already holds the key. */
int ez2_usersongs_merge(struct ez2_songdb *db, const char *mode_name);

/* THE TITLES AS TEXT. A converter's `Songname` is only the title set small in
 * white, 256x32: the words themselves are drawn instead, at the window's size
 * (ez2_textspec_song). The merge does it for every package with a `Converter`;
 * a package made by hand keeps its picture. This does it again for those read
 * so far - after the manifest was loaded anew. */
void ez2_usersongs_titles(void);

/* The full path of a package asset - `kind` is the [Assets] key ("Disc",
 * "Songname", "Eyecatch", "Preview") - 1 if the song is a package and the
 * asset exists. */
int ez2_usersongs_asset(const char *key, const char *kind, char *out, size_t n);

/* 1 when `key` is a package made from a BMS song (its [Song] Converter). */
int ez2_usersongs_is_bms(const char *key);

/* Who made `key`, when its song.ini says so; without who made its video or its notes. */
int ez2_usersongs_artist(const char *key, char *out, size_t n);

/* The game `key` is from, when its song.ini says so ([Song] Version, 0..18 as
 * in the game's own table: Version\\version_NN); -1 = a song of its own. */
int ez2_usersongs_version(const char *key);

/* The package's movie and its start offset in ms; 1 if there is one. */
int ez2_usersongs_bga(const char *key, char *out, size_t n, int *start_ms);

/* The package's picture background, when it has one (picbga.h): the file
 * song.ini's `[Bga] Pictures` names. It says all the movie above does and
 * more, so it is asked for first; the movie is for a port that cannot. */
int ez2_usersongs_bga_pictures(const char *key, char *out, size_t n);

/* The package's BGA SCENE file - a `.vcq` (DJMAX) or `.scr`, resolved in the
 * package folder; 1 if the song.ini's [Bga] Scene names one. Opened with
 * ez2_bga_open_file (scene/bga.h).
 *
 * The name is RESOLVED against the package folder rather than looked up in
 * it, so it may be a relative path (`../_common/Concert/BG_Base.vce`) and
 * several packages may share one scene - which is how the songs with no BGA
 * of their own get a background, as they do in the original. */
int ez2_usersongs_bga_scene(const char *key, char *out, size_t n);

/* THE SCENE CHANGES DURING THE SONG, and this is the schedule. A beatmania III
 * song's table entry names measures at which the background is replaced
 * (../BM3-BGA.md 8.3); a converter resolves each one to a scene and writes
 * them as `[Bga] Scenes = <when>:<path> ...`.
 *
 * `<when>` IS EITHER A TIME OR A MEASURE, and the trailing `s` says which:
 * `28.915s` is seconds from the first note, `53` is a measure index. The
 * measure form is what every package written before 2026-09-15 carries and it
 * cannot be timed without the song's bar lines - the reader has to divide by
 * one bar of the header BPM, which is right only while the tempo never moves.
 * The importer now times each measure against the bmson's own `lines` and
 * writes the seconds; `seconds` is negative when the entry gave a measure.
 *
 * Fills `out` with up to `max` entries in schedule order, each path already
 * resolved against the package, and returns how many. Zero means the song has
 * no schedule, which is every song that is not a beatmania III one and the 38
 * that name a single scene of their own. */
typedef struct {
    int    measure;      /* 0 when the entry gave a time */
    double seconds;      /* < 0 when the entry gave a measure */
    char   path[1024];
} ez2_usersong_scene;

int ez2_usersongs_bga_schedule(const char *key, ez2_usersong_scene *out,
                               int max);

#ifdef __cplusplus
}
#endif

#endif
