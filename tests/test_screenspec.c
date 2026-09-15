/* The screen manifest reader (ez2/screenspec.h): the vocabulary parses, the
 * family variants resolve, and a theme overlay changes art and nothing else.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "../ez2/screenspec.h"

#include <stdio.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static const char kGameOver[] =
    "; a comment\n"
    "[screen]\nname = gameover\ncredit = yes\n"
    "[clip.1]\npath = System\\Gameover\\gameover.str\n"
    "path.cv2 = System\\cv2mix\\Gameover\\gameover.str\npast_end = hold\n"
    "cell.4 = a%02d_m.bmp\n"
    "[sound.1]\npath = system\\gameover\\gameover.wav\nloop = yes\n"
    "[phase.1]\nclip = 1\nsound = 1\nmin = 60\npress = playkey\n"
    "press_leaves = yes\nfade_at = 200\nfade = 7\n"
    "[phase.2]\nclip = 1\nend = done | ticks 50 | coin\n";

static const char kTheme[] =
    "[screen]\ncredit = no\n"                      /* refused */
    "[clip.1]\npath = themes\\mine\\gameover.str\nx = 3\ny = -2\n"
    "past_end = dark\n"                             /* refused */
    "[clip.3]\npath = new.str\n"                    /* refused: a new clip */
    "[sound.1]\npath = mine.wav\nloop = no\n"       /* loop refused */
    "[phase.1]\nfade = 99\n";                       /* refused */

int main(void)
{
    ez2_screen_spec s;
    int applied;

    check(ez2_screenspec_parse(kGameOver, sizeof kGameOver - 1, &s), "parses");
    check(strcmp(s.name, "gameover") == 0 && s.credit == 1 && s.coins == 0, "[screen]");
    check(s.nclip == 1 && s.clip[0].npath == 2 && s.clip[0].hold == 1, "clip 1");
    check(strcmp(ez2_screen_variant_path(s.clip[0].path, s.clip[0].npath, "cv2"),
                 "System\\cv2mix\\Gameover\\gameover.str") == 0, "the cv2 variant");
    check(strcmp(ez2_screen_variant_path(s.clip[0].path, s.clip[0].npath, "catch"),
                 "System\\Gameover\\gameover.str") == 0, "an absent family falls back");
    check(s.clip[0].ncell == 1 && s.clip[0].cell[0].layer == 4 &&
          strcmp(s.clip[0].cell[0].path, "a%02d_m.bmp") == 0, "cell.4");
    check(s.nsound == 1 && s.sound[0].loop == 1, "sound 1 loops");
    check(s.nphase == 2 && s.phase[0].clip == 1 && s.phase[0].sound == 1 &&
          s.phase[0].min_ticks == 60 && s.phase[0].press == EZ2_SCREEN_PRESS_PLAYKEY &&
          s.phase[0].press_leaves == 1 && s.phase[0].fade_at == 200 && s.phase[0].fade == 7,
          "phase 1 timing");
    check(s.phase[1].end_done && s.phase[1].end_ticks == 50 && s.phase[1].end_coin,
          "end = done | ticks 50 | coin");

    applied = ez2_screenspec_overlay_text(kTheme, sizeof kTheme - 1, &s);
    check(applied == 4, "the overlay applied the four art keys");
    check(s.refused == 5, "and refused the five timing keys");
    check(strcmp(ez2_screen_variant_path(s.clip[0].path, s.clip[0].npath, ""),
                 "themes\\mine\\gameover.str") == 0, "the theme's clip path");
    check(s.clip[0].x == 3.0f && s.clip[0].y == -2.0f, "the theme's offset");
    check(s.clip[0].hold == 1 && s.credit == 1 && s.sound[0].loop == 1 &&
          s.phase[0].fade == 7 && s.nclip == 1, "nothing else moved");
    check(strcmp(ez2_screen_variant_path(s.sound[0].path, s.sound[0].npath, "cv2"),
                 "mine.wav") == 0, "the theme's sound");

    check(!ez2_screenspec_parse("[screen]\nname=x\n", 16, &s), "no phase = no screen");
    printf("%s\n", failures ? "screenspec: FAIL" : "screenspec: ok");
    return failures ? 1 : 0;
}
