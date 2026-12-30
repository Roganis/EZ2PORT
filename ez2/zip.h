/* Zip files: the editor's texture round-trip and the updater's (update.h).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * WRITE stores (method 0): what goes in is PNG, already deflated, so
 * compressing again would buy nothing - and it keeps the writer a page.
 * READ takes stored and deflated entries (method 8, RFC 1951, inflated
 * here), which is what any zip tool a painter re-packs with produces. No
 * Zip64, no encryption, no spanning: refused with a reason. This is the
 * roadmap's miniz without the download.
 */
#ifndef EZ2_ZIP_H
#define EZ2_ZIP_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ez2_zip_w ez2_zip_w;

ez2_zip_w *ez2_zip_create(const char *path);
int  ez2_zip_add(ez2_zip_w *z, const char *name, const void *data, size_t n);
int  ez2_zip_add_file(ez2_zip_w *z, const char *name, const char *file);
/* writes the directory and closes; 1 when every entry went in */
int  ez2_zip_close(ez2_zip_w *z);

/* Every file entry of a zip, in directory order, handed to `fn` (folders
 * skipped). `fn` returns 0 to stop. Returns the entries handed over, or -1
 * with the reason in `err`. */
int  ez2_zip_each(const char *path,
                  int (*fn)(const char *name, const unsigned char *data, size_t n, void *ctx),
                  void *ctx, char *err, size_t errn);

/* Every file of a zip already in memory, where it lies: stored ones only, no
 * copy and no check of their sums. `name` is `len` long and not ended. `fn`
 * returns 0 to give up. 1 when all were handed over, 0 when anything is wrong. */
int  ez2_zip_stored(const unsigned char *zip, size_t n,
                    int (*fn)(const char *name, size_t len, const unsigned char *data,
                              size_t size, void *ctx), void *ctx);

/* RFC 1951 raw deflate -> malloc'd bytes; 0 on a bad stream */
unsigned char *ez2_inflate(const unsigned char *in, size_t n, size_t *out_n);
unsigned long ez2_crc32(const void *data, size_t n);

#ifdef __cplusplus
}
#endif

#endif
