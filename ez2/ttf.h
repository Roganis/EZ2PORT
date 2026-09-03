/* TrueType text for the port's own art: the imported songs' title plates.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The shipped `system/songname/*.abm` plates are rasterised art: a bold
 * humanist sans, white, antialiased, RIGHT-aligned nine pixels from the
 * plate's edge, capitals nine pixels tall on a baseline at row 23 of 32. The
 * game's bitmap font (font.h) cannot make that, so an imported song's plate
 * is rendered from a TrueType face through stb_truetype (third_party/) and
 * the closest bold sans the machine has - Roboto if present, else Open Sans,
 * Liberation Sans, DejaVu Sans, or Windows' Arial / Segoe UI Bold.
 * `EZ2_TITLE_FONT=<file>` names one explicitly. */
#ifndef EZ2_TTF_H
#define EZ2_TTF_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The first usable face from the search list (or EZ2_TITLE_FONT); 1 if found. */
int ez2_ttf_find(char *out, size_t n);

/* Render `text` (UTF-8) white on black into a top-down RGB buffer of w x h:
 * capitals `cap_px` tall, the last glyph ending at `right_x`, the baseline
 * at `baseline_y`; a line too wide for the plate is scaled down to fit.
 * Returns 1 on success, 0 when the face cannot be read (the buffer is then
 * left as it was). */
int ez2_ttf_render(const char *font_path, const char *text,
                   unsigned char *rgb, int w, int h,
                   int right_x, int baseline_y, float cap_px);

#ifdef __cplusplus
}
#endif

#endif
