/* THE LATE PRESENT - keeping the input path off the vsync wait.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * Under vsync the swap blocks until the next refresh, and a loop that
 * pumps input at the top of the frame then handles a press only once per
 * refresh: on the cabinet's 60 Hz screen a keysound came up to 16.7 ms
 * after the key, 8 ms on average, on top of the audio chain (the owner,
 * 2026-09-05: "audio latency is much worse when vsync is enabled").
 * LATENCY.md measured the unsynchronised loop at ~1 ms for the same path.
 *
 * The fix keeps vsync and moves the wait. ezPresent, when the play loop has
 * opted in, SKIPS the swap while the next refresh is still further away than
 * a margin, and the loop goes round again - pump, judge, sound, redraw,
 * ~1.3 ms - so a press is heard within a loop period. Just before the
 * predicted vblank the swap is made and blocks for the margin only. The
 * prediction is one period of the display mode after the last swap that
 * blocked (ezlate.c says why it is never measured). A miss costs one refresh
 * and re-syncs on the next return; nothing is ever shown torn.
 *
 * Only the play loop turns this on. The menus pace themselves to 60 with a
 * sleep and present once per pass, and a skipped present there would be a
 * frame nobody saw. */
#ifndef EZ_LATE_H
#define EZ_LATE_H

#include <stdint.h>

/* At the TOP of a pass: 1 = draw this pass, it will be presented (and
 * always 1 when nothing is gating); 0 = no frame this pass - pump, judge,
 * sound and go round. Platform-side, ezPresentDue(). */
int  ez2_late_due(uint64_t now_ns);
/* 1 = swap now, 0 = skip this present. `now_ns` on SDL_GetTicksNS. */
int  ez2_late_gate(uint64_t now_ns);
/* The swap returned at `ret_ns`. */
void ez2_late_returned(uint64_t ret_ns);
/* The swap called at `call_ns` returned at `ret_ns` - the pair says whether
 * it BLOCKED (returned on a vblank) or was queued, which is what the
 * picture's grid must know. Prefer this form. */
void ez2_late_swapped(uint64_t call_ns, uint64_t ret_ns);
/* For the frame trace: presents made and skipped since the last call. */
void ez2_late_stats(unsigned *presented, unsigned *skipped, unsigned *missed);
int  ez2_late_on(void);
/* Of the song playing or just played: the refresh its swaps came back at (0
 * when none blocked) and how many in a hundred blocked. For the log. */
void ez2_late_screen(double *hz, int *blocked_pct);

#endif
