/* The screen manifest reader (ez2/screenspec.h): the vocabulary parses, the
 * family variants resolve, and a theme overlay changes art and nothing else.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "../ez2/screenspec.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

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
    "[clip.1]\npath = themes\\mine\\gameover.str\nx = 3\ny = -2\nanchor = right\n"
    "past_end = dark\n"                             /* refused */
    "[clip.3]\npath = new.str\n"                    /* refused: a new clip */
    "[sound.1]\npath = mine.wav\nloop = no\n"       /* loop refused */
    "[phase.1]\nfade = 99\n";                       /* refused */

int main(void)
{
    static ez2_screen_spec s;   /* big (~380 KB): off the stack */
    int applied;

    check(ez2_screenspec_parse(kGameOver, sizeof kGameOver - 1, &s), "parses");
    check(strcmp(s.name, "gameover") == 0 && s.credit == 1 && s.coins == 0, "[screen]");
    check(s.nclip == 1 && s.clip[0].npath == 2 && s.clip[0].hold == 1 &&
          strcmp(s.clip[0].role, "1") == 0 && ez2_screen_clip_get(&s, "1") == &s.clip[0], "clip 1");
    check(strcmp(ez2_screen_variant_path(s.clip[0].path, s.clip[0].npath, "cv2"),
                 "System\\cv2mix\\Gameover\\gameover.str") == 0, "the cv2 variant");
    check(strcmp(ez2_screen_variant_path(s.clip[0].path, s.clip[0].npath, "catch"),
                 "System\\Gameover\\gameover.str") == 0, "an absent family falls back");
    check(s.clip[0].ncell == 1 && s.clip[0].cell[0].layer == 4 &&
          strcmp(s.clip[0].cell[0].path, "a%02d_m.bmp") == 0, "cell.4");
    check(s.nsound == 1 && s.sound[0].loop == 1, "sound 1 loops");
    check(s.nphase == 2 && strcmp(s.phase[0].clip, "1") == 0 && strcmp(s.phase[0].sound, "1") == 0 &&
          s.phase[0].min_ticks == 60 && s.phase[0].press == EZ2_SCREEN_PRESS_PLAYKEY &&
          s.phase[0].press_leaves == 1 && s.phase[0].fade_at == 200 && s.phase[0].fade == 7,
          "phase 1 timing");
    check(s.phase[1].end_done && s.phase[1].end_ticks == 50 && s.phase[1].end_coin,
          "end = done | ticks 50 | coin");

    applied = ez2_screenspec_overlay_text(kTheme, sizeof kTheme - 1, &s);
    check(applied == 5, "the overlay applied the five art keys (path, x, y, anchor, the sound's path)");
    check(s.refused == 5, "and refused the five timing keys");
    check(strcmp(ez2_screen_variant_path(s.clip[0].path, s.clip[0].npath, ""),
                 "themes\\mine\\gameover.str") == 0, "the theme's clip path");
    check(s.clip[0].x == 3.0f && s.clip[0].y == -2.0f, "the theme's offset");
    check(s.clip[0].hold == 1 && s.credit == 1 && s.sound[0].loop == 1 &&
          s.phase[0].fade == 7 && s.nclip == 1, "nothing else moved");
    check(strcmp(ez2_screen_variant_path(s.sound[0].path, s.sound[0].npath, "cv2"),
                 "mine.wav") == 0, "the theme's sound");

    check(!ez2_screenspec_parse("[screen]\nfade=3\n", 16, &s), "no name, no phase and no role = nothing");
    check(ez2_screenspec_parse("[screen]\nname=x\n", 16, &s), "a name alone is a screen (play.ini)");
    {
        static const char kRoles[] =
            "[clip.logo]\npath = a\\Logo.str\nx = 4\n"
            "[texture.plate]\npath = p\\%s.bmp\n"
            "[texture.plate.one]\nx = 64\ny = 131\n"
            "[movie.bg]\npath = m.spv\n[sound.bgm]\npath = t.wav\n";
        check(ez2_screenspec_parse(kRoles, sizeof kRoles - 1, &s) && s.nphase == 0,
              "a role manifest parses without phases");
        check(ez2_screen_clip_get(&s, "LOGO") && ez2_screen_clip_get(&s, "logo")->x == 4.0f,
              "a clip role, ignoring case");
        check(ez2_screen_texture_get(&s, "plate") && !ez2_screen_texture_get(&s, "plate")->has_xy &&
              ez2_screen_texture_get(&s, "plate.one") && ez2_screen_texture_get(&s, "plate.one")->has_xy &&
              ez2_screen_texture_get(&s, "plate.one")->y == 131.0f, "texture roles with and without a position");
        check(ez2_screen_movie_get(&s, "bg") && ez2_screen_sound_get(&s, "bgm") &&
              !ez2_screen_clip_get(&s, "nothere"), "movie and sound roles, and a miss");
        check(ez2_screenspec_overlay_text("[clip.new]\npath = x\n", 21, &s) == 0 && s.refused == 1,
              "an overlay may not add a role");
    }
    {
        static const char kPos[] =
            "[texture.system/songselect/vf/o_scrollcusor.bmp]\nx = 10\ny = 20\n"
            "[texture.system/disc/%s.abm]\nx = -3\n"
            "[clip.system/songselect/effector/effectpanel_%d.str]\ny = 7\n"
            "[texture.system/nowhere/a.bmp]\npath = elsewhere\n";
        float x = 0, y = 0;
        check(ez2_screenspec_parse(kPos, sizeof kPos - 1, &s), "positions parse");
        check(ez2_screen_role_offset(&s, "/games/ez2/system/SongSelect/VF/O_SCROLLCUSOR.abm", &x, &y) == 0,
              "a different extension is a different file");
        check(ez2_screen_role_offset(&s, "/games/ez2/system/SongSelect/VF/O_SCROLLCUSOR.bmp", &x, &y) &&
              x == 10.0f && y == 20.0f, "a resolved path matches by its tail, any case");
        check(ez2_screen_role_offset(&s, "system\\disc\\11stargazer.abm", &x, &y) && x == -3.0f,
              "%s matches a component");
        check(!ez2_screen_role_offset(&s, "system\\disc\\sub\\11stargazer.abm", &x, &y),
              "but not across a separator");
        check(ez2_screen_role_offset(&s, "System/SongSelect/Effector/EffectPanel_7.str", &x, &y) && y == 7.0f,
              "%d matches digits");
        check(!ez2_screen_role_offset(&s, "system/nowhere/a.bmp", &x, &y),
              "a role without a position gives none");
    }
    /* A THEME'S ANCHOR (decision 9): named and path-keyed roles, any case,
     * canvas refused */
    {
        static const char base[] = "[screen]\nname = t\n[clip.logo]\npath = a.str\n"
                                   "[texture.system/x/%s.bmp]\npath = system\\x\\%s.bmp\n";
        static const char over[] = "[clip.logo]\nanchor = RIGHT\n"
                                   "[texture.system/x/%s.bmp]\nanchor = cover\n"
                                   "[texture.other]\nanchor = canvas\n";
        static ez2_screen_spec t;
        int before;
        check(ez2_screenspec_parse(base, sizeof base - 1, &t), "anchor: base parses");
        check(ez2_screen_clip_get(&t, "logo")->anchor == 0, "anchor: none by default");
        before = t.refused;
        ez2_screenspec_overlay_text(over, sizeof over - 1, &t);
        check(ez2_screen_clip_get(&t, "logo")->anchor == EZ2_SCREEN_ANCHOR_RIGHT, "anchor: a theme anchors a clip");
        check(ez2_screen_role_anchor(&t, "C:/game/System/X/plate.bmp") == EZ2_SCREEN_ANCHOR_COVER &&
              ez2_screen_role_anchor(&t, "system/y/plate.bmp") == 0,
              "anchor: a path-keyed role by the path's tail");
        check(t.refused == before + 1, "anchor: canvas is refused");
    }
    printf("%s\n", failures ? "screenspec: FAIL" : "screenspec: ok");
    /* A SCENE ROLE (SCENE-RENDERER.md step 4): a theme may ADD one, and its
     * path is the theme's - relative to the folder holding its screens/.
     * (POSIX only: the folders are made with mkdtemp.) */
#ifndef _WIN32
    {
        char dir[] = "/tmp/ez2_scenespec_XXXXXX", p1[512], p2[512], out[512], want[600];
        FILE *f;
        static ez2_screen_spec t;

        if (!mkdtemp(dir)) {
            check(0, "scene: a temporary folder");
        } else {
            snprintf(p1, sizeof p1, "%s/screens", dir);
            mkdir(p1, 0755);
            snprintf(p1, sizeof p1, "%s/screens/title.ini", dir);
            f = fopen(p1, "w");
            if (f) { fputs("[screen]\nname = title\n[clip.background]\npath = a.str\n", f); fclose(f); }
            snprintf(p2, sizeof p2, "%s/theme", dir);
            mkdir(p2, 0755);
            snprintf(p2, sizeof p2, "%s/theme/screens", dir);
            mkdir(p2, 0755);
            snprintf(p2, sizeof p2, "%s/theme/screens/title.ini", dir);
            f = fopen(p2, "w");
            if (f) { fputs("[scene.background]\npath = scenes/menu.ez2.json\n", f); fclose(f); }

            check(ez2_screenspec_load(p1, &t) && t.nscene == 0, "scene: none in the port's own manifest");
            check(ez2_screenspec_overlay(p2, &t) == 1 && t.refused == 0,
                  "scene: a theme's overlay may add one");
            snprintf(want, sizeof want, "%s/theme/scenes/menu.ez2.json", dir);
            check(ez2_screen_scene_file(&t, "BACKGROUND", out, sizeof out) && strcmp(out, want) == 0,
                  "scene: its path is the theme's");
            check(!ez2_screen_scene_file(&t, "overlay", out, sizeof out), "scene: a missing role");
            ez2_screenspec_overlay_text("[scene.x]\npath = /abs/s.ez2.json\n", 34, &t);
            check(ez2_screen_scene_file(&t, "x", out, sizeof out) && strcmp(out, "/abs/s.ez2.json") == 0,
                  "scene: an absolute path stays");
            remove(p2);
            snprintf(p2, sizeof p2, "%s/theme/screens", dir); rmdir(p2);
            snprintf(p2, sizeof p2, "%s/theme", dir); rmdir(p2);
            remove(p1);
            snprintf(p1, sizeof p1, "%s/screens", dir); rmdir(p1);
            rmdir(dir);
        }
    }
#endif
    {
        /* THE INVENTORY (SKIN-EDITOR-ROADMAP.md A2): `data` is kept per role,
         * the clear colour and the draw order too; an overlay may not set it */
        static const char inv[] =
            "[screen]\nname = x\nclear = 101018\n"
            "[movie.bg]\npath = m.spv\ndata = loop, backdrop\n"
            "[clip.a]\npath = a.str\ndata = loop, when Credit enough ; a comment\n"
            "[texture.b]\npath = b.bmp\ndata = at 1 2, blend 9 6\n";
        static const char over[] = "[clip.a]\ndata = none\n";
        static ez2_screen_spec u;

        check(ez2_screenspec_parse(inv, sizeof inv - 1, &u), "inventory parses");
        check(strcmp(u.clip[0].data, "loop, when Credit enough") == 0, "clip data, comment cut");
        check(strcmp(u.movie[0].data, "loop, backdrop") == 0, "movie data");
        check(strcmp(u.texture[0].data, "at 1 2, blend 9 6") == 0, "texture data");
        check(u.clear == 0xff101018u, "the clear colour");
        check(u.movie[0].order == 0 && u.clip[0].order == 1 && u.texture[0].order == 2,
              "the manifest's order across kinds");
        u.refused = 0;
        ez2_screenspec_overlay_text(over, sizeof over - 1, &u);
        check(strcmp(u.clip[0].data, "loop, when Credit enough") == 0 && u.refused == 1,
              "a theme may not set data");
    }
    return failures ? 1 : 0;
}
