/* beatmania III BGA - the drawing half.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * `../ez2/bm3.h` reads the scene and runs its VM; this turns the VM's live
 * object list into pixels through the platform seam, the same way
 * `bga.c`'s `draw_blit` does for `.str` clips. It lives beside that file
 * because it draws and because both `ez2bga` and `ez2play` want it.
 *
 * A scene is opened from its `INDEX.IDX`; the `.GCZ` sprite pages resolve
 * beside it. See ../BM3-BGA.md.
 */
#ifndef EZ2_BM3BGA_H
#define EZ2_BM3BGA_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ez2_bm3_scene ez2_bm3_scene;

/* Open `INDEX.IDX` and load every sprite page it names. Returns 1 on success. */
int  ez2_bm3_scene_open(const char *idx_path, ez2_bm3_scene **out);

/* THE SAME, BUT PAY FOR IT A FRAME AT A TIME. A scene's sprite pages cost a
 * hundred milliseconds or more to inflate and upload, and a beatmania III song
 * replaces its background four to thirty-one times (../BM3-BGA.md 8.3), so the
 * next one is opened this way and stepped while the current one is still on
 * screen. `..._load_step` brings in one page and returns 1 while there is more
 * to do; `..._ready` says whether it can be shown. */
int  ez2_bm3_scene_open_deferred(const char *idx_path, ez2_bm3_scene **out);
int  ez2_bm3_scene_load_step(ez2_bm3_scene *s);
/* Every page in now: waits for the loader thread if it is still decoding.
 * For a change that is due and not ready - the scene the music wants, on
 * time, whatever it costs this one frame. */
void ez2_bm3_scene_finish(ez2_bm3_scene *s);
int  ez2_bm3_scene_ready(const ez2_bm3_scene *s);
void ez2_bm3_scene_close(ez2_bm3_scene *s);

/* Composite the scene as it stands at `seconds`. The VM is stateful, so this
 * steps it forward to the requested frame; asking for an earlier time rewinds
 * by restarting and re-running, which keeps the call a pure function of time
 * the way `ez2_bga_draw` is. */
void ez2_bm3_scene_draw(ez2_bm3_scene *s, double seconds);

/* A note was hit (with the lanes as a bitmask) or missed. A beatmania
 * background changes picture as you play, and for the generic scenes - which
 * is most of the library - that IS the animation: their setup thread runs
 * once and everything after it is driven from here. */
void ez2_bm3_scene_hit(ez2_bm3_scene *s, unsigned int lane_mask);
void ez2_bm3_scene_miss(ez2_bm3_scene *s);

/* Print every composited member to stderr as it is drawn: the recursion depth,
 * the record and its frame window, the cell rectangle in the atlas, and where
 * on the canvas it lands at what size and alpha. This is the only view into
 * what the interpreter believes it is doing, and every decode fault so far has
 * been read off it, so it is a supported switch rather than a print put back
 * each time. `ez2bga --trace` turns it on. */
void ez2_bm3_scene_set_trace(ez2_bm3_scene *s, int on);

/* How many sprites the last draw put on screen, and how many pages loaded. */
int  ez2_bm3_scene_drawn(const ez2_bm3_scene *s);
int  ez2_bm3_scene_pages(const ez2_bm3_scene *s);
int  ez2_bm3_scene_cells(const ez2_bm3_scene *s);

/* WHERE THE SCENE IS PUT, in the port's 640x480 design space. beatmania III
 * centres its play field and draws the background across the whole screen
 * behind it; EZ2 puts the field against one edge, so a BM3 scene lands
 * partly underneath it. Given the free rectangle the scene is scaled
 * uniformly to fit and centred inside it, which keeps every sprite on screen
 * and clear of the field. The default is the full 640x480, so a tool that
 * says nothing gets the scene exactly as authored. */
void ez2_bm3_scene_set_rect(ez2_bm3_scene *s, int x, int y, int w, int h);

/* The bar clock the segment playlist advances on. A scene's program is
 * authored bar by bar, so without a chart to follow this is how fast it
 * moves; the default is 2 seconds a bar. */
void ez2_bm3_scene_set_bar_seconds(ez2_bm3_scene *s, double seconds);

/* THE SONG'S BAR LINES, in song seconds - the measure events the arcade counts
 * (BM3-BGA.md 8.3). With them the bar handed to the program is the SONG'S
 * measure count, 1 on the first line, as FUN_8007a700 passes it to
 * FUN_80043968; without them a bar is `bar_seconds` long from 0. The array is
 * the caller's and must outlive the scene. */
void ez2_bm3_scene_set_bars(ez2_bm3_scene *s, const double *seconds, int n);

/* WHEN THIS SCENE CAME IN, in song seconds. A scene's own clock starts at the
 * change that brought it in - its setup runs then, its animations start then -
 * and the times ez2_bm3_scene_draw is handed are the SONG'S, so this is what
 * is subtracted. The bar that brought it in is not handed to it again: the
 * arcade counts the measure before it swaps. 0 (the default) for the scene a
 * song opens with. */
void ez2_bm3_scene_set_origin(ez2_bm3_scene *s, double seconds);

#ifdef __cplusplus
}
#endif

#endif
