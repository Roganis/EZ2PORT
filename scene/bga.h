/* The background animation: a `.scr` scene driven against a clock.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * `ez2/scr.c` parses a scene and `ez2/str.c` parses a clip; this is what turns
 * the two into pixels. It lives outside `ez2core` because it draws - it needs
 * the platform seam - and outside the tools because `ez2bga` and `ez2play`
 * both want it and neither should own it.
 *
 * WHAT A SCENE IS (read off the sequencer @0x45c6a0, see `../ez2/scr.h`): ten
 * concurrent sections, each driving its own clip player, all advanced against
 * one 60 Hz clock. Not alternatives - layers. So `ez2_bga_draw` composites up
 * to ten clips per frame, in section order.
 *
 * IT CACHES BY SECTION, and it has to: a clip is a file read plus a dozen
 * texture loads, and the live record only changes every few seconds. A section
 * reloads when its record index changes and not otherwise, which is the
 * difference between "draws the BGA" and "drops to single figures".
 */
#ifndef EZ2_BGA_H
#define EZ2_BGA_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ez2_bga ez2_bga;

/* The scene for a song: `<root>/bg/<song>/<song>.scr`, every component
 * resolved case-insensitively. A song WITHOUT one is the normal case, not an
 * error - 283 of the library's 436 have a scene - and returns EZ2_BGA_ABSENT.
 */
int  ez2_bga_open(const char *root, const char *song, ez2_bga **out);

/* The same from an explicit `.scr` path - or a `.vcq`, or a BARE CLIP. A path
 * naming a `.str`/`.vce` that is not a scene at all is wrapped in the
 * one-record looping scene it would have been, which is what the original's
 * no-BGA fallback plays (@0x401ae7: `Song\Common\<mode>\BG_Base.vce`, a clip
 * with no `.vcq` anywhere beside it). */
int  ez2_bga_open_file(const char *scr_path, ez2_bga **out);
/* NEW - a scene from memory, for the editor (EZ2EDIT-ROADMAP.md P3): `scr`
 * is copied, and its clips resolve from the folder `scr_path` names exactly
 * as if the scene had been opened from there (that file need not exist).
 * An edit is a close and a fresh open; the clips come from their files. */
struct ez2_scr;
int  ez2_bga_open_scr(const struct ez2_scr *scr, const char *scr_path, ez2_bga **out);

/* A FOLDER SEARCHED BEFORE THE SCENE'S OWN FOR EACH TEXTURE, so one shared
 * scene can be personalised per song without a copy of it: the original
 * loads `Song\%s\MiniEyeCatch` over the common background's `Dummy.png`
 * placeholder the same way. "" or NULL turns it off. Set it before the first
 * draw or preload; textures already loaded are not reconsidered. */
void ez2_bga_set_texture_dir(ez2_bga *b, const char *dir);

void ez2_bga_close(ez2_bga *b);

/* Composite the scene as it stands at `seconds`, loading and freeing clips as
 * the sequencer's cursors move. Safe to call every frame. */
void ez2_bga_draw(ez2_bga *b, double seconds);

/* A BACKGROUND THAT IS ONE MOVIE FILE, started `start_seconds` into the
 * song - a user-song package's bmson movie (usersongs.h). Any container the
 * video backend opens; without EZ2_HAVE_VIDEO this returns EZ2_BGA_ABSENT. */
int ez2_bga_open_movie(const char *path, double start_seconds, ez2_bga **out);
/* A BACKGROUND OF PICTURES - a BMS song's (ez2/picbga.h): `path` is the
 * package's ez2bga.txt, its files beside it, read on threads from here on.
 * Stretched to the screen, as the movies are. After ez2_bga_miss the miss
 * track's picture stands in for the others for EZ2_PICBGA_MISS_SECONDS. */
int ez2_bga_open_pictures(const char *path, ez2_bga **out);
/* Load every .str record's clip and textures now, indexed by record, so a
 * record switch during play reads and decodes nothing - the original's own
 * model (its .scr parser loads each clip as it parses). Counts what it
 * loaded; a scene that has nothing to preload (a bare movie) returns 0. */
int ez2_bga_preload(ez2_bga *b, int *clips, int *textures);

/* A beatmania III scene's program is authored BAR BY BAR - its segment
 * playlist advances when the bar counter reaches each segment's own measure
 * (../BM3-BGA.md) - so it has to be told how long a bar is or it drifts away
 * from the music. Four beats at the chart's BPM; ignored by every other
 * scene kind. */
void ez2_bga_set_bar_seconds(ez2_bga *b, double seconds);

/* BETTER: the song's own bar lines, in song seconds (copied). A beatmania III
 * scene then counts bars the way the arcade does - the measure events, the
 * first one counting as 1, the SONG'S count and not the scene's - so a segment
 * authored for bar 11 comes in on the eleventh line, and a song whose bars are
 * not all one length (tempo changes, odd meters) still lands on them. Without
 * it, a bar is set_bar_seconds long from 0. */
void ez2_bga_set_bar_times(ez2_bga *b, const double *seconds, int n);

/* Put a beatmania III scene in this rectangle of the 640x480 design space
 * rather than across the whole screen, so it does not sit under the play
 * field (bm3bga.h). Ignored by every other scene kind. */
void ez2_bga_set_rect(ez2_bga *b, int x, int y, int w, int h);

/* A note was judged. A beatmania III scene needs it (and a background of
 * pictures takes the miss):
 * those backgrounds change picture on every hit, and a generic one has no
 * other source of movement at all (../BM3-BGA.md). Harmless on every other
 * scene kind. */
void ez2_bga_hit(ez2_bga *b, unsigned int lane_mask);
void ez2_bga_miss(ez2_bga *b);

/* AN EZ2DJ 1st BACKGROUND'S TWO CLOCKS. Its records sit on the CHART clock
 * (ez2/scr.h, ez2_scr_from_1st), so the caller that knows the tempo hands
 * over the chart's tick-to-millisecond map once, after opening. Ignored by
 * every other scene kind. */
void ez2_bga_retime(ez2_bga *b, double (*chart_ms)(void *ctx, unsigned int tick),
                    void *ctx);

/* AND ITS JUDGEMENT SWAP - m45cb20 @0x45cb20, gated on the 1st-format flag:
 * a COOL or better (game grade >= 4) restarts slot 1's clip, a MISS (game
 * grade 1) slot 2's, at most once per ten 60 Hz frames of the background's
 * own time. `seconds` is that time - what ez2_bga_draw is given. Ignored by
 * every other scene kind. */
void ez2_bga_judge(ez2_bga *b, int game_grade, double seconds);

/* How many sections drew something on the last ez2_bga_draw, and how many
 * clips could not be found. Diagnostics - a black frame and a missing asset
 * look identical otherwise. */
int  ez2_bga_drawn(const ez2_bga *b);

/* Print every composited sprite of a beatmania III scene as it is drawn; a
 * no-op for every other kind of background. See scene/bm3bga.h. */
void ez2_bga_set_trace(ez2_bga *b, int on);

/* THE BACKGROUND CHANGES DURING THE SONG. A beatmania III song's table entry
 * does not name one scene: it names MEASURES at which the engine throws the
 * current background away and starts another, four to thirty-one times a song
 * (../BM3-BGA.md 8.3). Showing one scene throughout leaves a picture up for
 * four minutes that was meant to be seen for eight bars.
 *
 * A CHANGE IS A TIME, NOT A MEASURE, BY THE TIME IT GETS HERE. This used to
 * take the measure and divide the elapsed time by one bar of the header BPM,
 * which is only the truth on a song whose tempo never moves: bars are not
 * evenly spaced (bmson carries them one by one, and `The Least 100 sec` has
 * 109 of them from 0.1 to 4 beats long), so that put its last change twenty
 * seconds late and two of them past the end of the music. The importer times
 * every measure against the song's own bar lines and writes seconds; whoever
 * still has only a measure multiplies it by the bar themselves.
 *
 * Add the changes in time order, once, before playing. The NEXT scene is
 * opened as soon as the current one starts and its sprite pages are brought in
 * one per frame, so a change costs nothing at the moment it happens. */
int  ez2_bga_add_change(ez2_bga *b, double seconds, const char *scene_path);
int  ez2_bga_missing(const ez2_bga *b);
/* How many flag/cloth decoration records (.scr types 4 and 5 - see scr.h)
 * have become current so far. The port recognizes them and does not render
 * them; a nonzero count is the tools' cue to say so. */
int  ez2_bga_decorations(const ez2_bga *b);

/* ---- a bare .str clip, for the flavour screens ---------------------------
 *
 * The mode intro and the game over are single clips played full screen: the
 * matched DrawModeIntroDirector ctor @0x46a260 attaches Mode_Intro.str and
 * stores the mode's own text plates into layers 4 and 5 (slot 0) - which is
 * what set_texture is for - and system/gameover/gameover.str plays as-is.
 * Textures resolve beside the clip; set_texture goes through ezTextureLoad,
 * so the platform's case and .bmp->.abm fallbacks apply. */
typedef struct ez2_bga_clip ez2_bga_clip;

ez2_bga_clip *ez2_bga_clip_open(const char *str_path);
int  ez2_bga_clip_frames(const ez2_bga_clip *c);
/* frames + 1: the length of one loop of the chart - the state at the last
 * key is drawn once before the reset. Use it for `frame % period`. */
int ez2_bga_clip_period(const ez2_bga_clip *c);
/* The same cell, given a texture the CALLER owns and keeps: the clip never
 * frees it, so a cache of digit tiles can be swapped in and out of a
 * readout every frame at the cost of a pointer store - the original's
 * m_speed[] / speedfont arrays are exactly such a cache (panels.cpp:966).
 * Loading a tile through the path form on every stamp rasterised its text
 * anew each time: "the quick settings during gameplay drop the framerate"
 * (the owner, cabinet 2026-09-12). */
struct EzTexture;
int  ez2_bga_clip_set_texture_ref(ez2_bga_clip *c, int layer, int slot,
                                  struct EzTexture *t);
/* Exchanges a texture the clip owns for `t`, which it owns from here on, and
 * returns the one it had, now the caller's. `t` itself when it cannot. */
struct EzTexture *ez2_bga_clip_swap_texture(ez2_bga_clip *c, int layer, int slot,
                                            struct EzTexture *t);
int  ez2_bga_clip_set_texture(ez2_bga_clip *c, int layer, int slot,
                              const char *image_path);
void ez2_bga_clip_draw(ez2_bga_clip *c, int frame);
/* The same with every row at `much` of its colour and alpha, 0..1: the words and
 * their shade fade as one. */
void ez2_bga_clip_draw_faded(ez2_bga_clip *c, int frame, float much);
/* The same shifted by (dx, dy) - the engine charts carry a per-object origin
 * (f214/f218: the effector ctor @0x41dcc0 gives RubyMix's panel y=55 and the
 * 10K panels x=-239), and the layout inside the .str is authored against it. */
/* A standing offset added to every draw of this clip - a theme's position
 * for a role (ez2/screenspec.h); 0,0 until set. */
void ez2_bga_clip_set_offset(ez2_bga_clip *c, float x, float y);
/* A theme's widescreen anchor for the clip: EZ_ANCHOR_* + 1, 0 = none. */
void ez2_bga_clip_set_anchor(ez2_bga_clip *c, int anchor_plus_one);
/* Re-read the clip under the SAME handle from another file - a manifest
 * re-pointed its role while the screen was up. The offset stays; 1 on
 * success, the old clip on failure. */
int  ez2_bga_clip_reload_from(ez2_bga_clip *c, const char *str_path);
/* NEW - a clip from memory, for the editor (EZ2EDIT-ROADMAP.md P3), so an
 * edit never goes through a scratch file. `s` is copied; `path` is the file
 * the clip stands for (it need not exist) - its textures resolve from that
 * folder, through the theme list, exactly as ez2_bga_clip_open(path) would.
 * The inspector does not list or hot-reload a clip from memory.
 * reload_str swaps a new copy in under the same handle, keeping the
 * textures whose cells did not change, and replays from frame 0, as the
 * file reload does; 0 leaves the clip as it was. */
struct ez2_str;
ez2_bga_clip *ez2_bga_clip_open_str(const struct ez2_str *s, const char *path);
int  ez2_bga_clip_reload_str(ez2_bga_clip *c, const struct ez2_str *s);
/* POSITIONS FOR THE TEXTURES INSIDE CLIPS. A hook the screens install
 * (tools/ez2play/screens.c): asked with the path of every texture a clip
 * loads, it answers a theme's x / y for that texture's role, which then
 * rides on the texture and shifts every blit of it - so a theme moves a
 * plate inside a clip without editing the clip. ez2_bga_clip_refresh_offsets
 * asks again for every texture the clip holds (a manifest reload). */
void ez2_bga_set_texture_offset_hook(int (*hook)(const char *path, float *x, float *y));
void ez2_bga_clip_refresh_offsets(ez2_bga_clip *c);
void ez2_bga_clip_draw_at(ez2_bga_clip *c, int frame, float dx, float dy);
/* THE EDITOR'S PROBE (ez2edit's preview and properties): seek to `frame`
 * and copy what row `layer` would draw there - the tweened key, so the
 * editor can put a hit box exactly where the port puts the sprite -
 * plus the drawn cell's pixel size. 0 when the row draws nothing. */
struct ez2_str_key;
int  ez2_bga_clip_row(ez2_bga_clip *c, int frame, int layer, struct ez2_str_key *out,
                      int *tex_w, int *tex_h);
/* THE SKIN IMPORTER'S VIEW (SKIN-EDITOR-ROADMAP.md C): exactly what row
 * `layer` issues at `frame` - its cell, its four corners (rotation and the
 * texture's standing offset applied, the clip's own offset NOT), its uv
 * rect (offset + size, a VCMF piece folded in), its colour word, blend
 * factors and combiner mode. Row 0 is the clear: `clear` set, `argb` the
 * colour, the whole screen opaque. The same code path the clip's own draw
 * takes, so a baked clip is the drawn one. 0 when the row draws nothing
 * (or its cell did not load). Frames are best visited in order: the
 * player is the engine's stateful one. */
typedef struct ez2_bga_blit {
    int   clear;
    struct EzTexture *tex;
    float xy[8];
    float uv[4];
    unsigned int argb;
    int   src, dst, stage;
} ez2_bga_blit;
int  ez2_bga_clip_blit(ez2_bga_clip *c, int frame, int layer, ez2_bga_blit *out);
int  ez2_bga_clip_layers(const ez2_bga_clip *c);
void ez2_bga_clip_free(ez2_bga_clip *c);
/* How much of the clip actually resolved: `want` texture references, `have`
 * of them loaded. A blank frame is usually a missing texture rather than a
 * bad parse and the two look identical, so the tools report this. */
void ez2_bga_clip_textures(const ez2_bga_clip *c, int *have, int *want);
/* Load every cell at once (a clip loads them as it draws them - O8). For a
 * tool that reports whether the clip RESOLVES rather than what one frame
 * used. Returns 0 only when the layer arrays could not be made. */
int  ez2_bga_clip_load_all(ez2_bga_clip *c);

/* ---- a LOOPING video backdrop, for the interactive screens ---------------
 *
 * Song select and mode select sit on .spv movies (SongSelect_BG.spv,
 * Modeselect_BG.spv) the way a song's background does; the difference is
 * that a screen's loops. Stretched full screen like the in-game layer.
 * Without EZ2_HAVE_VIDEO, open returns 0 and a caller keeps its plain
 * background - the same degradation the BGA path has. */
/* WHICH FILE A MOVIE PATH ACTUALLY PLAYS. The HD pack answers a `.spv` with
 * the same relative path as `.mp4` (ezPathHdVideo); this returns the pack's
 * copy when it has one and can be opened, and `path` itself otherwise.
 *
 * IT IS PUBLIC SO THERE IS ONE PLACE. Every player inside this file goes
 * through it, and so must any tool that opens a movie of its own - ez2bga's
 * `--hd` reported the game's 256x256 `.spv` while the game played the pack's
 * 512x512 `.mp4`, because the tool called ez2_video_open directly. That is
 * the same drift the clip drawer was pulled in here to stop.
 *
 * `buf` holds the answer when it is the pack's; the return value points at
 * `buf` or at `path`. */
const char *ez2_bga_video_source(const char *path, char *buf, int bufSize);

typedef struct ez2_bga_video ez2_bga_video;

ez2_bga_video *ez2_bga_video_open(const char *path);
void ez2_bga_video_draw(ez2_bga_video *v, double seconds);
/* The same frame again, without advancing - for a second pass over the one
 * picture (the widescreen backdrop draws the gutters scaled and the middle
 * native). A no-op before the first draw, or in a build without video. */
void ez2_bga_video_redraw(ez2_bga_video *b);
/* The same clock as _draw, drawing nothing: the frame's texture (0 on a
 * decode error) - a skin's picture slot (SKIN-EDITOR-ROADMAP.md A3). */
struct EzTexture;
struct EzTexture *ez2_bga_video_frame(ez2_bga_video *b, double seconds);
void ez2_bga_video_free(ez2_bga_video *v);

/* The scene's last tick, in seconds - what a caller needs to know whether the
 * animation has run out before the song has. */
double ez2_bga_length(const ez2_bga *b);

/* Which layers this background actually has. A song's background is nearly
 * always one or the other: of the library's songs, 283 have a scene, 152 have
 * a movie, and THREE have both. `has_video` is always 0 in a build without
 * ffmpeg. */
int  ez2_bga_has_scene(const ez2_bga *b);
int  ez2_bga_has_video(const ez2_bga *b);

/* Walk EVERY event in the scene, resolving and loading each clip it names,
 * and report what was found. This is the render path's sweep: a scene drawn at
 * one moment only proves the clip live at that moment, and the library's
 * scenes carry up to 90 events each.
 *
 * Any of the four out-pointers may be null. Returns the number of events
 * examined. It loads and frees as it goes, so it costs the same as playing the
 * scene through without drawing. */
int ez2_bga_check(ez2_bga *b, int *clips_ok, int *clips_missing,
                  int *tex_ok, int *tex_missing);

enum ez2_bga_err {
    EZ2_BGA_OK     =  0,
    EZ2_BGA_ABSENT = -1,   /* this song has no scene */
    EZ2_BGA_ERR_ARG = -2,
    EZ2_BGA_ERR_PARSE = -3,
    EZ2_BGA_ERR_MEM = -4
};

const char *ez2_bga_strerror(int err);

/* 1: the HD pack's movies wait for the exact frame instead of holding the last
 * one when the decoder is late (media/movie.h). For runs nothing paces. */
void ez2_bga_movies_exact(int on);
/* The movies behind songs opened from here on decode on a thread (1), for play
 * against a screen; or in ez2_bga_draw itself (0, the default). */
void ez2_bga_movies_ahead(int on);

#ifdef __cplusplus
}
#endif

#endif /* EZ2_BGA_H */
