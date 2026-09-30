/* Saving what the editor edits (EZ2EDIT-ROADMAP.md step 2).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * SAVE writes the JSON edit form (ez2/clipjson.h, MODDING.md decision 3)
 * into the theme at the clip's game path - <theme>/<game path>.json, e.g.
 * .../themes/mine/bg/Complex/b3.str.json - which the port plays in the
 * clip's place and a running `ez2play --theme` reloads (the inspector's
 * watcher). The file it replaces is kept as .bak1 .. .bak3, the rotation
 * clipedit.py does. It is then read back and must be the document again.
 *
 * ONE THING SAVE MUST NOT LEAVE BEHIND: the resolver takes a theme's
 * binary NAME.str before its NAME.str.json (ez2/vfs.c theme_first), so a
 * theme holding both would go on playing the binary. When the theme has
 * that binary, Save rewrites it too (and says so).
 *
 * EXPORT writes the binary .str beside the JSON - what a cabinet reads.
 * A clip outside the game tree saves as <file>.json beside itself (or over
 * itself when it is JSON), and never overwrites a binary it was read from.
 *
 * DRAFTS: every 30 s of unsaved edits the document goes to
 * <config>/ez2edit/drafts/, and opening that clip again offers it back.
 */
#ifndef EZ2EDIT_IO_H
#define EZ2EDIT_IO_H

#include <stddef.h>

#include "doc_clip.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Where Save writes `json` and where the theme's binary lives (or Export
 * would put it) for `d` under `theme` ("" for none). */
void ez2_io_targets(const ez2_doc_clip *d, const char *theme,
                    char *json, size_t jn, char *bin, size_t bn);

/* Returns 1, with what was done in `msg`; 0 with why not. On 1 the
 * document's file is the saved JSON. */
int  ez2_io_save(ez2_doc_clip *d, const char *theme, char *msg, size_t n);
int  ez2_io_export(ez2_doc_clip *d, const char *theme, char *msg, size_t n);

/* The document's draft file; write it, read it back into `out`, or drop
 * it. read returns 1 only for a draft that differs from `d`'s document and
 * is newer than the file it was opened from. */
int  ez2_io_draft_path(const ez2_doc_clip *d, char *out, size_t n);
int  ez2_io_draft_write(const ez2_doc_clip *d);
int  ez2_io_draft_read(const ez2_doc_clip *d, ez2_str *out);
void ez2_io_draft_drop(const ez2_doc_clip *d);

/* `path` kept as path.bak1 .. .bak3 before it is overwritten. */
void ez2_io_rotate_backups(const char *path);

#ifdef __cplusplus
}
#endif

#endif
