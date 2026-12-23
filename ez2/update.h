/* A newer release: what GitHub's answer says of it, and what is in it.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The half of the updater with no network and no screen, so that a test can
 * hold it. platform/common/ezupdate.c downloads and puts the files in place;
 * tools/ez2play/update.c is its page.
 *
 * A release is tagged `b<build>` and carries `EZ2PORT-b<build>-<system>`
 * archives (tools/release.py). GitHub states each one's SHA-256, and a
 * download that is not that is not unpacked.
 */
#ifndef EZ2_UPDATE_H
#define EZ2_UPDATE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ez2_update {
    int    build;
    char   url[512];
    char   sha256[65];         /* lower case hex */
    double size;               /* bytes */
} ez2_update;

/* The answer of `releases/latest`. `ending` is this system's archive's
 * ("-windows-x64.zip"); a file that is not at an address starting `from` is
 * refused. 1 with `u` filled, or 0 with a short reason in `err`. */
int ez2_update_parse(const char *json, size_t n, const char *ending,
                     const char *from, ez2_update *u, char *err, size_t errn);

/* 64 hex digits and a NUL. */
void ez2_sha256_hex(const void *data, size_t n, char out[65]);

/* May an archive write this name into the game folder? A plain relative path,
 * and none of the game's own folders or programs, nor the settings'. */
int ez2_update_name_ok(const char *name);

/* Every file of a .zip or a .tar.gz, handed to `fn` (zip.h's contract):
 * the number of them, or -1 with the reason. */
int ez2_update_each(const char *path,
                    int (*fn)(const char *name, const unsigned char *data,
                              size_t n, void *ctx),
                    void *ctx, char *err, size_t errn);

#ifdef __cplusplus
}
#endif

#endif
