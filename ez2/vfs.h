/* Case-insensitive path resolution against the game's data tree.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * THE GAME'S OWN PATHS DO NOT MATCH ITS FILES' SPELLING, and it never had to
 * care because Windows does not. Three examples, all real:
 *
 *     the .gds        `System\streetmix\streetmix.gds`  vs  `STREETMix.gds`
 *     a song folder   song.bin's key `dirtyd`           vs  `sound/DirtyD/`
 *     a chart         `5keymix1p-...`                   vs  `5Keymix1p-...`
 *
 * On a case-sensitive filesystem every one of those is a missing file. Sweeping
 * the shipped library made the scale plain: of 436 song-table keys, 340 match a
 * folder exactly and ALL 436 match one case-insensitively.
 *
 * So this is not a convenience - a port that resolves paths literally cannot
 * open most of the game. It lives in the core rather than in `platform/`
 * because `ez2judge` and the asset tools build with no SDL at all, and because
 * which file a name means is data-tree knowledge, not a rendering concern.
 *
 * Windows keeps the literal path: the filesystem already does this job there.
 */
#ifndef EZ2_VFS_H
#define EZ2_VFS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Find the child of `dir` whose name equals `name` ignoring case, and write
 * the full path to `out`. Returns 1 on success, 0 if there is no such child.
 *
 * An exact match wins if one exists, so a tree that really does contain both
 * `Foo` and `foo` resolves the way the caller asked. */
int ez2_vfs_child(const char *dir, const char *name, char *out, size_t n);

/* The first child of `dir` whose name ends with `ext` (compared ignoring
 * case, e.g. ".gds"). Returns 1 on success. Directories with more than one
 * match resolve to an unspecified one of them - every use so far is a
 * directory that holds exactly one. */
int ez2_vfs_child_ext(const char *dir, const char *ext, char *out, size_t n);

/* `dir/a/b/...` resolved one component at a time, each ignoring case. Pass the
 * components as a null-terminated argument list. Returns 1 on success. */
int ez2_vfs_path(char *out, size_t n, const char *dir, ...);

/* A RELATIVE REFERENCE resolved against `dir`, one component at a time and
 * each ignoring case. Backslashes count as separators, `.` is skipped and
 * `..` pops - which a `.ezi` needs, because it may name another song's folder
 * (`..\other\foo.ssf`).
 *
 * This exists because both `ez2play` and `ez2render` built these paths
 * literally and had already drifted - one folded `..` and the other did not -
 * and neither resolved case, so a `.ezi` naming `IP_17.ssf` against a file
 * called `ip_17.ssf` silently lost the sample. Returns 1 on success. */
int ez2_vfs_resolve(const char *dir, const char *ref, char *out, size_t n);

#ifdef __cplusplus
}
#endif

#endif /* EZ2_VFS_H */
