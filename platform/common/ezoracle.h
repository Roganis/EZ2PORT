/* The port's half of the screen oracle - the recorder and script driver
 * that mirror third_party/2EZConfig-V2/src/2ez-dll/oracle_screen.cpp inside the
 * original. Same script (../../ez2/oscript.h), same output files, so
 * tools/oracle/compare.py can diff a port run against an original run
 * frame by frame. Design: ../../tools/oracle/README.md.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * Environment:
 *   EZ2_ORACLE_OUT=DIR        record into DIR (made); nothing happens without it
 *   EZ2_ORACLE_SCRIPT=FILE    drive the session from FILE (alone, with no
 *                             EZ2_ORACLE_OUT: drive it and record nothing -
 *                             not faithful, so themes and scenes draw)
 *   EZ2_ORACLE_PIXELS=N       dump the frame every N presents (1), 0 = never
 *   EZ2_ORACLE_MAX_FRAMES=N   safety stop (36000)
 *
 * Everything here is internal to the platform layer except ezOracleScreen,
 * which platform.h declares for the screens to call. */
#ifndef EZ_ORACLE_H
#define EZ_ORACLE_H

/* 1 when recording or scripting is on. Cheap; call it before building a
 * record. */
int  ez2_oracle_on(void);

/* A draw pass begins (ezBeginFrame). The play loop under its late-present
 * gate draws several passes per swap and only the last is shown; a pass
 * that starts before a present discards the one before it. */
void ez2_oracle_begin(void);

/* One draw, before it is issued. Coordinates are the ones handed to the
 * quad emitter (canvas pixels, after the original's one-pixel bias), so
 * they compare with the original's vertex x/y directly. `type` follows
 * D3DPRIMITIVETYPE (5 = triangle strip); a fill that never went through
 * the 3D pipeline in the original is type 0. */
void ez2_oracle_draw(int type, const char *tex0, const char *tex1, int mode,
                     int src, int dst, const float *xy8, const float *uv8,
                     const unsigned int *argb4, int nverts);

/* One present, after the swap. `rgba` is the frame top-down, `w` x `h`, or
 * null when the backend cannot read it back; the oracle only asks for it
 * when this frame is due (ez2_oracle_wants_pixels). Delivers the script's
 * actions for the frame that just ended. */
int  ez2_oracle_wants_pixels(void);
void ez2_oracle_frame(const unsigned char *rgba, int w, int h);

/* The script asked to stop, or the frame cap hit: the pump returns 0. */
int  ez2_oracle_quit_requested(void);

#endif
