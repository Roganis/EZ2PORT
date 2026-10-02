/* THE INSPECTOR (MODDING.md 2.6) - an overlay on any screen, and hot reload.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * F12 toggles it (EZ2_INSPECT=1 starts with it on). It draws, over whatever
 * the screen drew: the screen's name and its frame counter, every clip that
 * is open right now - its game path, layers, the frame it last drew and
 * where - the last inputs that arrived, and the themes in force. It is what
 * a theme author looks at to learn which role a thing on screen is.
 *
 * HOT RELOAD: every open clip's file is watched, and a clip whose file
 * changed on disk (a `.str` or `.str.json` saved from an editor, in a theme
 * or the tree) is reloaded in place within half a second, keeping its
 * handle, so the screen shows the edit without leaving it. A screen
 * manifest that changes is noted on the overlay - the screen reads it on its
 * next visit. A TEXTURE with a file behind it - a theme's .abm / .dds or the
 * tree's own - is watched too, polled in slices, and re-read into the same
 * handle, so every clip cell and every screen holding it shows the new
 * pixels; a native-text plate or a pixel-built texture has no file and is
 * not. A SOUND with a file behind it is watched the same way and re-read
 * into its handle - a looping song restarts, a one-shot is ready for its
 * next play - and a channel that borrowed the old data is unbound.
 *
 * All of this is a port tool: ez2play enables it only outside faithful mode,
 * and with it disabled every hook below is one integer test. The clip player
 * registers its clips (scene/bga.c) and lends the reloader. */
#ifndef EZ_INSPECT_H
#define EZ_INSPECT_H

#ifdef __cplusplus
extern "C" {
#endif

/* 0 off; EZ_INSPECT_OVERLAY: F12 shows the overlay, and files are watched
 * only while it is up (a cabinet: a game thread that stat()s files mid-song
 * is a hitch, and nobody edits there) - textures and sounds are not
 * registered; EZ_INSPECT_WATCH: everything is watched all the time (a
 * developer's run, ez2edit's live session). Either way the watch is spread:
 * a sweep every half second, a few files a frame. */
void ezInspectEnable(int level);       /* EZ_INSPECT_* (platform.h) */
void ezInspectToggle(void);
int  ezInspectOn(void);

/* From the platform: one per frame, and the draw at present time. */
void ezInspectFrame(void);
void ezInspectDraw(void);
/* An input event the screen drained (channel, down). */
void ezInspectInput(int channel, int down);

/* From the clip player. `game_path` is what the screen asked for (relative
 * to the game root), `file` the file that answered it. */
void ezInspectClipOpen(void *clip, const char *game_path, const char *file,
                       int layers, int frames);
void ezInspectClipDraw(void *clip, int frame, float dx, float dy);
void ezInspectClipClose(void *clip);
/* The reloader the clip player lends: re-read `clip` from its file. */
void ezInspectSetReloader(int (*reload)(void *clip));

/* From the texture loader: every texture with a file behind it (a theme's
 * or the tree's), and the reloader that re-reads one into the same handle.
 * Thousands may be open at once, so they are polled in slices. */
void ezInspectTextureOpen(void *tex, const char *game_path, const char *file);
void ezInspectTextureClose(void *tex);
void ezInspectSetTextureReloader(int (*reload)(void *tex));

/* From the sound loader: every sound with a file behind it, and the
 * reloader that re-reads one into the same handle. */
void ezInspectSoundOpen(void *snd, const char *game_path, const char *file);
void ezInspectSoundClose(void *snd);
void ezInspectSetSoundReloader(int (*reload)(void *snd));

/* A manifest the screens read (a screens/ ini): watched for the overlay's
 * "changed" note. */
void ezInspectWatchManifest(const char *file);

#ifdef __cplusplus
}
#endif
#endif
