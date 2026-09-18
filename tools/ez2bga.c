/* ez2bga - play the background animation: `.str` clips, sequenced by a `.scr`.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *   ez2bga --exe UNPACKED.exe --root ASSETS CLIP.str [--frame N] [--shot P]
 *   ...any of them with [--size WxH] to draw into a window of that size, which
 *      is what makes a magnified texture's filtering visible in a shot
 *   ez2bga --root ASSETS SCENE.scr [--at SECONDS] [--list]
 *   ez2bga --root ASSETS MOVIE.spv [--at SECONDS] [--frames N]
 *   ez2bga --serve [--root ASSETS] [--theme DIR ...]     the editor's renderer:
 *          commands on stdin, one per line, answers on stdout (serve_mode):
 *          open PATH | scene PATH | frame N OUT.bmp | boxes N | draws OUT.jsonl | quit
 *   ...any of the three with [--hd PACK] to play the HD pack's copy
 *   ez2bga SCENE/INDEX.IDX [--at S] [--beat N] [--miss N]   beatmania III:
 *      a scene reacts to PLAY, so --beat fires a synthetic note hit every N
 *      frames and --miss a miss; without them most scenes are correct and
 *      completely still (BM3-BGA.md)
 *   ez2bga --blends ROOT CLIP.str...   one line per texture a clip draws:
 *                                      "dir|texture|src/dst" for each blend
 *                                      pair its pose keys carry (hdpack.py's
 *                                      --on-black set comes from this)
 *
 * THE BGA IS TWO THINGS AND ONLY ONE OF THEM IS VIDEO. A `.scr` sequences
 * `.str` layer-animation clips against the song (`ez2/scr.h`), and those clips
 * are drawn from the same `.abm` textures as everything else. Both formats
 * were already parsed and nothing drew them; this is what draws them.
 *
 * The other half - the 256x256 `.spv` movie - is ASF carrying Windows Media
 * Video (../../docs/PORTING.md section 17), decoded through ffmpeg by
 * ../media/video.c. Built without ffmpeg, a clip still plays and `--video`
 * says so rather than failing silently.
 *
 * TICK UNITS DIFFER BETWEEN THE TWO FORMATS and it is easy to conflate them:
 * a `.scr` tick is a frame at 60 Hz (scr.h), while a `.str` carries its own
 * `fps` - 60 in every file seen, but read rather than assumed.
 *
 * NOTHING IT READS MAY BE COMMITTED - it is the user's game data.
 */
#include "../ez2/scr.h"
#include "../ez2/vfs.h"
#include "../scene/bga.h"
#include "../ez2/str.h"
#include "../ez2/theme.h"
#include "../ez2/bm3.h"
#include "../ez2/file.h"
#include "../platform/platform.h"
#ifdef EZ2_HAVE_VIDEO
#include "../media/video.h"
#endif

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ezSetAssetRoot(const char *root);

#define SCREEN_W 640
#define SCREEN_H 480
/* THE WINDOW, WHICH IS NOT THE CANVAS. Every draw below stays in the
 * original's 640x480 design space; only the window the letterbox maps it onto
 * changes. `--size WxH` exists because a whole class of defect is invisible
 * at 1:1 - a texture magnified is filtered, and the filtering is what drags a
 * colour-keyed sprite's key colour into its own edge. A shot taken at 640x480
 * cannot show it. */
static int g_win_w = SCREEN_W, g_win_h = SCREEN_H;
/* THE CLIP DRAWER LIVES IN scene/bga.c, and this tool uses it rather than
 * carrying its own. It used to carry a copy, and the copy fell three fixes
 * behind the original without anything failing: a 64-texture cap the library
 * exceeds (Title.str has 150 cells a layer), the frame-CYCLING rule that
 * makes an animated layer move at all, and the per-key D3D blend factors -
 * without which the title's two logo layers, which ask for ONE/ZERO, drew
 * into whatever blend the previous layer left behind and the whole screen
 * came out black. This tool exists to catch exactly those, and instead it
 * agreed with itself. One drawer, one place. */

#ifdef EZ2_HAVE_VIDEO
/* The movie layer: one texture, replaced in place every frame. It is 256x256
 * in all 162 shipped files and the playfield is 640x480, so it is stretched -
 * which is what the game does too; its placeholder is `video_blank_256.bmp`. */
static int play_video(const char *path, double at, int frames, const char *shot)
{
    ez2_video *v = 0;
    EzTexture *tex = 0;
    char hd[1024];
    /* WHAT THE GAME WOULD PLAY, not what was typed: with --hd, the pack's
     * .mp4 stands in for the .spv (scene/bga.h). Opening the argument
     * directly is what made this tool report 256x256 while the game drew
     * the pack's 512x512. */
    int rc, i;

    path = ez2_bga_video_source(path, hd, (int)sizeof hd);
    rc = ez2_video_open(path, &v);

    if (rc != EZ2_VIDEO_OK) {
        fprintf(stderr, "ez2bga: %s: %s\n", path, ez2_video_strerror(rc));
        return 1;
    }
    printf("%s\n  %s %dx%d, %.2f fps, %.1f s\n", path, ez2_video_codec(v),
           ez2_video_width(v), ez2_video_height(v), ez2_video_fps(v),
           ez2_video_duration(v));

    if (!ezPlatformInit(g_win_w, g_win_h, 0)) {
        if (getenv("EZ2_SKIP_IF_ABSENT")) {
            fputs("SKIP: no platform\n", stdout);
            ez2_video_close(v);
            return 77;
        }
        fprintf(stderr, "ez2bga: platform init failed\n");
        ez2_video_close(v);
        return 1;
    }

    for (i = 0; i < frames; i++) {
        double t = at + (double)i / 60.0;
        const unsigned char *px;

        if (!ezPlatformPump())
            break;
        if (ez2_video_advance(v, t) < 0)
            break;
        px = ez2_video_pixels(v);

        ezBeginFrame();
        ezFillRect(0, 0, SCREEN_W, SCREEN_H, 0xff000000);
        if (px) {
            static const float uv[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
            float xy[8];

            if (!tex)
                tex = ezTextureFromPixels(px, ez2_video_width(v),
                                          ez2_video_height(v));
            else
                ezTextureUpdate(tex, px);

            xy[0] = 0.0f;             xy[1] = 0.0f;              /* TL */
            xy[2] = (float)SCREEN_W;  xy[3] = 0.0f;              /* TR */
            xy[4] = (float)SCREEN_W;  xy[5] = (float)SCREEN_H;   /* BR */
            xy[6] = 0.0f;             xy[7] = (float)SCREEN_H;   /* BL */

            ezSetCombiner(0);
            ezBindTexture(0, tex);
            ezDrawQuad(xy, uv, 0xffffffff);
            ezBindTexture(0, 0);
        }
        ezEndFrame();
        if (shot && i == frames - 1)
            printf("screenshot: %s\n",
                   ezScreenShot(shot) ? "written" : "FAILED");
        ezPresent();
    }
    printf("  held frame at %.2f s\n", ez2_video_time(v));

    if (tex)
        ezTextureFree(tex);
    ezPlatformShutdown();
    ez2_video_close(v);
    return 0;
}
#endif

/* THE BLEND A TEXTURE IS DRAWN UNDER decides how its HD copy must be
 * prepared (UPSCALING.md section 10): art drawn only additive is colour on
 * black and wants the raw colour through the model; a mask wants its
 * pairing; anything alpha-blended wants the key. A clip says which, per
 * pose key, so this walks the clips given and prints, for every texture
 * of every layer, one line per distinct (src, dst) pair over the layer's
 * pose keys - a pair of zeros is the default SRCALPHA / INVSRCALPHA. Names
 * are the clip's own, relative to the clip's folder under ROOT. */
static int blends_mode(int argc, char **argv, int first)
{
    const char *root = argv[first];
    size_t rl = strlen(root);
    int a;

    for (a = first + 1; a < argc; a++) {
        size_t n = 0;
        unsigned char *b = ez2_file_read(argv[a], &n);
        ez2_str s;
        const char *rel = argv[a];
        char dir[2048], *sl;
        int L, t, k;

        if (!b || ez2_str_parse(b, n, &s) != EZ2_STR_OK) { free(b); continue; }
        if (strncmp(rel, root, rl) == 0) rel += rl;
        while (*rel == '/' || *rel == '\\') rel++;
        snprintf(dir, sizeof dir, "%s", rel);
        sl = strrchr(dir, '/');
        if (!sl) sl = strrchr(dir, '\\');
        if (sl) *sl = 0; else dir[0] = 0;
        for (L = 0; L < s.layer_count; L++) {
            const ez2_str_layer *la = &s.layers[L];
            int seen[64][2], ns = 0;

            for (k = 0; k < la->key_count; k++) {
                const ez2_str_key *key = &la->keys[k];
                int sb = key->src_blend, db = key->dst_blend, i;

                if (key->frametype != 0) continue;
                if (sb <= 0 || db <= 0) { sb = 5; db = 6; }
                for (i = 0; i < ns; i++)
                    if (seen[i][0] == sb && seen[i][1] == db) break;
                if (i == ns && ns < 64) { seen[ns][0] = sb; seen[ns][1] = db; ns++; }
            }
            for (t = 0; t < la->texture_count; t++) {
                int i;
                for (i = 0; i < ns; i++)
                    printf("%s|%s|%d/%d\n", dir, la->textures[t], seen[i][0], seen[i][1]);
            }
        }
        ez2_str_free(&s);
        free(b);
    }
    return 0;
}

/* ---- the editor's persistent renderer -------------------------------------
 *
 * tools/clipedit.py used to spawn this program once per preview, half a
 * second a frame. `--serve` keeps the platform up and answers commands on
 * stdin, one per line, each answered on stdout and flushed:
 *
 *   open PATH            a clip (.str or .str.json)   -> ok clip FRAMES FPS LAYERS
 *   scene PATH           a scene (.scr or .scr.json)  -> ok scene
 *   frame N OUT.bmp      render frame N (a tick for a scene) to OUT.bmp -> ok
 *   boxes N              one line per layer that draws at frame N:
 *                        box L x0 y0 x1 y1 x2 y2 x3 y3 TEXW TEXH CELL ROT
 *                        (the corners as the port places them), then `end`
 *   quit
 *
 * The scratch copy the editor renders is a JSON clip under a scratch theme,
 * so `open` on the same path is the reload after an edit; the textures are
 * read again each time (the loader keeps no cache), which is milliseconds
 * for a clip of a few textures. */
static int serve_mode(const char *root)
{
    char line[4096];
    char open_path[2048] = "";
    ez2_bga_clip *clip = 0;
    ez2_bga *bga = 0;

    if (!ezPlatformInit(g_win_w, g_win_h, 0)) {
        fprintf(stderr, "ez2bga: platform init failed\n");
        return 1;
    }
    if (root)
        ezSetAssetRoot(root);
    ezDrawListEnable(1);                /* `draws`: the last frame's quads */
    puts("ready");
    fflush(stdout);
    while (fgets(line, sizeof line, stdin)) {
        size_t len = strlen(line);
        char *arg;

        while (len && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = 0;
        arg = strchr(line, ' ');
        if (arg)
            *arg++ = 0;
        if (strcmp(line, "quit") == 0)
            break;
        if (strcmp(line, "open") == 0 && arg) {
            /* THE SAME CLIP AGAIN IS A RELOAD, NOT AN OPEN: the editor posts
             * the clip on every drag of a sprite, and a reload keeps the
             * textures whose cells did not change (scene/bga.c
             * section_adopt_textures) - 300 ms a frame becomes a few. */
            if (clip && strcmp(open_path, arg) == 0) {
                if (ez2_bga_clip_reload_from(clip, arg)) {
                    int have = 0, want = 0;
                    ez2_bga_clip_textures(clip, &have, &want);
                    printf("ok clip %d textures %d/%d\n", ez2_bga_clip_frames(clip), have, want);
                    fflush(stdout);
                    continue;
                }
                ez2_bga_clip_free(clip);
                clip = 0;
            }
            if (clip) { ez2_bga_clip_free(clip); clip = 0; }
            if (bga)  { ez2_bga_close(bga); bga = 0; }
            snprintf(open_path, sizeof open_path, "%s", arg);
            clip = ez2_bga_clip_open(arg);
            if (clip) {
                int have = 0, want = 0;
                ez2_bga_clip_textures(clip, &have, &want);
                printf("ok clip %d textures %d/%d\n", ez2_bga_clip_frames(clip), have, want);
            } else {
                printf("err cannot open %s\n", arg);
            }
        } else if (strcmp(line, "scene") == 0 && arg) {
            open_path[0] = 0;
            if (clip) { ez2_bga_clip_free(clip); clip = 0; }
            if (bga)  { ez2_bga_close(bga); bga = 0; }
            if (ez2_bga_open_file(arg, &bga) == EZ2_BGA_OK && bga)
                puts("ok scene");
            else {
                bga = 0;
                printf("err cannot open %s\n", arg);
            }
        } else if (strcmp(line, "frame") == 0 && arg) {
            int f = atoi(arg);
            char *out = strchr(arg, ' ');

            if (!out || !(clip || bga)) {
                puts("err frame N OUT.bmp, after open/scene");
            } else {
                out++;
                ezPlatformPump();
                ezBeginFrame();
                ezFillRect(0, 0, SCREEN_W, SCREEN_H, 0xff000000);
                if (clip)
                    ez2_bga_clip_draw(clip, f);
                else
                    ez2_bga_draw(bga, (double)f / 60.0);
                ezEndFrame();
                printf("%s\n", ezScreenShot(out) ? "ok" : "err shot failed");
                ezPresent();
            }
        } else if (strcmp(line, "draws") == 0 && arg) {
            /* the last `frame`'s textured quads as JSON lines (platform.h
             * ezDrawListWrite): a scene's carry `scr:SECTION:RECORD:NAME` */
            puts(ezDrawListWrite(arg) ? "ok" : "err cannot write");
        } else if (strcmp(line, "boxes") == 0 && arg) {
            int f = atoi(arg), L;

            for (L = 0; clip && L < 64; L++) {
                ez2_str_key k;
                int tw = 0, th = 0, i, a;
                float s, c, xy[8];

                if (!ez2_bga_clip_row(clip, f, L, &k, &tw, &th))
                    continue;
                if (L == 0)
                    continue;           /* row 0 is the clear colour */
                a = (int)k.rotation;
                if (a < 0) {
                    s = -(float)sin(((-a) & 0x3ff) * (2.0 * 3.14159265358979323846 / 1024.0));
                    a = -a;
                } else {
                    s = (float)sin((a & 0x3ff) * (2.0 * 3.14159265358979323846 / 1024.0));
                }
                c = (float)cos((a & 0x3ff) * (2.0 * 3.14159265358979323846 / 1024.0));
                for (i = 0; i < 4; i++) {
                    float qx = k.quad[i], qy = k.quad[4 + i];
                    xy[i * 2]     = qx * c - qy * s + k.pos[0];
                    xy[i * 2 + 1] = qx * s + qy * c + k.pos[1];
                }
                printf("box %d %g %g %g %g %g %g %g %g %d %d %d %g\n", L,
                       xy[0], xy[1], xy[2], xy[3], xy[4], xy[5], xy[6], xy[7],
                       tw, th, (int)k.texture_id, k.rotation);
            }
            puts("end");
        } else {
            printf("err unknown command %s\n", line);
        }
        fflush(stdout);
    }
    if (clip) ez2_bga_clip_free(clip);
    if (bga) ez2_bga_close(bga);
    ezPlatformShutdown();
    return 0;
}

int main(int argc, char **argv)
{
    const char *root = 0, *path = 0, *shot = 0, *hd = 0;
    double at = 0.0;
    int frame = 0, frames = 1, i, is_scr = 0, is_spv = 0, want_video = 0;
    int beat = 0, missbeat = 0;
    int list_only = 0, is_scene = 0, check_only = 0, trace = 0, serve = 0;
    const char *changes = 0;
    double bar_seconds = 0.0;
    unsigned char *bytes = 0;
    size_t n = 0;
    ez2_str st;
    ez2_bga_clip *clip = 0;

    if (argc >= 3 && strcmp(argv[1], "--blends") == 0)
        return blends_mode(argc, argv, 2);

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--root") == 0 && i + 1 < argc)       root = argv[++i];
        else if (strcmp(argv[i], "--theme") == 0 && i + 1 < argc) ez2_theme_add(argv[++i]);
        else if (strcmp(argv[i], "--frame") == 0 && i + 1 < argc) frame = atoi(argv[++i]);
        else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) frames = atoi(argv[++i]);
        else if (strcmp(argv[i], "--shot") == 0 && i + 1 < argc)  shot = argv[++i];
        else if (strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
            int w = 0, h = 0;
            if (sscanf(argv[++i], "%dx%d", &w, &h) == 2 && w > 0 && h > 0) {
                g_win_w = w;
                g_win_h = h;
            }
        }
        else if (strcmp(argv[i], "--at") == 0 && i + 1 < argc)    at = atof(argv[++i]);
        else if (strcmp(argv[i], "--video") == 0)                 want_video = 1;
        else if (strcmp(argv[i], "--list") == 0)                  list_only = 1;
        else if (strcmp(argv[i], "--beat") == 0 && i + 1 < argc)  beat = atoi(argv[++i]);
        else if (strcmp(argv[i], "--miss") == 0 && i + 1 < argc)  missbeat = atoi(argv[++i]);
        else if (strcmp(argv[i], "--check") == 0)                 check_only = 1;
        else if (strcmp(argv[i], "--scene") == 0)                 is_scene = 1;
        else if (strcmp(argv[i], "--serve") == 0)                 serve = 1;
        else if (strcmp(argv[i], "--trace") == 0)                  trace = 1;
        /* A BEATMANIA III SONG REPLACES ITS BACKGROUND several times over
         * (../BM3-BGA.md 8.3), so the switch needs driving without a song:
         * `--changes 0:a/INDEX.IDX 8:b/INDEX.IDX` names the measures (or
         * `12.5s:...` the times) and the
         * scenes, and `--bar-seconds` says how long a measure is. */
        else if (strcmp(argv[i], "--changes") == 0 && i + 1 < argc) changes = argv[++i];
        else if (strcmp(argv[i], "--bar-seconds") == 0 && i + 1 < argc)
                                                                   bar_seconds = atof(argv[++i]);
        /* THE HD PACK, so a movie can be checked from the pack HEADLESSLY.
         * `.spv` -> the pack's `.mp4` (ezPathHdVideo) happens inside
         * scene/bga.c, and the game applies it automatically from `hd/`
         * beside the executable; without this there is no way to see which
         * of the two a screen would actually play except by running it. */
        else if (strcmp(argv[i], "--hd") == 0 && i + 1 < argc)    hd = argv[++i];
        else if (!path)                                           path = argv[i];
    }
    if (!root) root = getenv("EZ2_ROOT");
    if (root) ez2_theme_set_root(root);    /* a theme's clip finds the game's textures */
    if (hd) ezHdPackSet(hd);
    if (serve)
        return serve_mode(root);
    /* --video says "the movie", which is what lets the video test name its own
     * source: both tests run this one binary, and sharing EZ2_STR let the
     * video test quietly render a .str and pass. */
    if (!path) path = want_video ? getenv("EZ2_SPV")
                                 : (is_scene ? getenv("EZ2_SCR")
                                             : getenv("EZ2_STR"));

    if (!path) {
        if (getenv("EZ2_SKIP_IF_ABSENT")) {
            fputs("SKIP: no clip given\n", stdout);
            return 77;
        }
        fputs("usage: ez2bga [--root ASSETS] [--hd PACK] [--theme DIR] CLIP.str [--frame N] "
              "[--frames N] [--shot PATH]\n", stderr);
        return 2;
    }

    {   /* A .scr names clips; a .str IS one; a .spv is the movie. */
        size_t l = strlen(path);
        const char *ext = (l > 4) ? path + l - 3 : "";

        is_scr = is_scene ||
                 (l > 4 && (ext[0] == 's' || ext[0] == 'S') &&
                           (ext[1] == 'c' || ext[1] == 'C') &&
                           (ext[2] == 'r' || ext[2] == 'R')) ||
                 /* DJMAX "VCQF" scene (ez2/scr.h) - same sequencer as .scr */
                 (l > 4 && (ext[0] == 'v' || ext[0] == 'V') &&
                           (ext[1] == 'c' || ext[1] == 'C') &&
                           (ext[2] == 'q' || ext[2] == 'Q')) ||
                 /* a beatmania III scene index (BM3-BGA.md); ez2_bga_open_file
                  * recognises it by content and runs its own engine */
                 (l > 4 && (ext[0] == 'i' || ext[0] == 'I') &&
                           (ext[1] == 'd' || ext[1] == 'D') &&
                           (ext[2] == 'x' || ext[2] == 'X'));
        is_spv = want_video ||
                 (l > 4 && (ext[0] == 's' || ext[0] == 'S') &&
                           (ext[1] == 'p' || ext[1] == 'P') &&
                           (ext[2] == 'v' || ext[2] == 'V'));
    }

    if (is_spv) {
#ifdef EZ2_HAVE_VIDEO
        if (root)
            ezSetAssetRoot(root);
        return play_video(path, at, frames > 1 ? frames : 1, shot);
#else
        fputs("ez2bga: built without ffmpeg, so .spv cannot be decoded\n",
              stderr);
        return getenv("EZ2_SKIP_IF_ABSENT") ? 77 : 1;
#endif
    }

    bytes = ez2_file_read(path, &n);
    if (!bytes) {
        if (getenv("EZ2_SKIP_IF_ABSENT")) {
            printf("SKIP: cannot read %s\n", path);
            return 77;
        }
        fprintf(stderr, "ez2bga: cannot read %s\n", path);
        return 1;
    }

    /* A BEATMANIA III SCENE is a different engine end to end - a bytecode VM
     * over sprite pages (BM3-BGA.md) - so it gets its own short path: open it
     * through the seam, draw the moment asked for, and shoot it. */
    if (ez2_bm3_looks_like(bytes, n)) {
        ez2_bga *bga = 0;
        int k;

        free(bytes);
        bytes = 0;
        if (!ezPlatformInit(g_win_w, g_win_h, 0)) {
            fputs("SKIP: no platform\n", stdout);
            return 77;
        }
        if (root)
            ezSetAssetRoot(root);
        if (ez2_bga_open_file(path, &bga) != EZ2_BGA_OK) {
            fprintf(stderr, "ez2bga: %s: not a readable beatmania III scene\n",
                    path);
            ezPlatformShutdown();
            return 1;
        }
        if (bar_seconds > 0.0)
            ez2_bga_set_bar_seconds(bga, bar_seconds);
        if (changes) {
            const char *p = changes;

            while (*p) {
                const char *colon, *end = p;

                while (*end && *end != ' ' && *end != ',')
                    end++;
                colon = p;
                while (colon < end && *colon != ':')
                    colon++;
                if (colon < end) {
                    char rel[1024];
                    size_t len = (size_t)(end - colon - 1);
                    double at;

                    if (len >= sizeof rel)
                        len = sizeof rel - 1;
                    memcpy(rel, colon + 1, len);
                    rel[len] = 0;
                    /* A measure unless it ends in `s`, the same two spellings
                     * `[Bga] Scenes` uses (ez2/usersongs.h). A measure needs
                     * --bar-seconds to become a time. */
                    if (colon > p && (colon[-1] == 's' || colon[-1] == 'S'))
                        at = atof(p);
                    else
                        at = atoi(p) * (bar_seconds > 0.0 ? bar_seconds : 1.0);
                    ez2_bga_add_change(bga, at, rel);
                }
                p = *end ? end + 1 : end;
            }
        }
        ez2_bga_set_trace(bga, trace);

        /* A GENERIC SCENE NEEDS TO BE PLAYED AT. Its setup thread runs once
         * and every later picture is a reaction to a note (BM3-BGA.md), so
         * --beat N drives one synthetic hit every N frames; without it such
         * a scene is correct and completely still. */
        if (beat > 0 || missbeat > 0) {
            int f;

            for (f = 0; f < (int)(at * 60.0); f++) {
                ez2_bga_draw(bga, (double)f / 60.0);
                if (beat > 0 && f % beat == 0)
                    ez2_bga_hit(bga, 1u << ((f / beat) & 7));
                if (missbeat > 0 && f % missbeat == 0)
                    ez2_bga_miss(bga);
            }
        }
        /* The trace goes on only for the frames actually shot; the warm-up
         * above runs hundreds of frames and would bury the interesting one. */
        for (k = 0; k < (frames > 1 ? frames : 1); k++) {
            double t = at + (double)k / 60.0;

            ezBeginFrame();
            ezFillRect(0, 0, SCREEN_W, SCREEN_H, 0xff000000);
            ez2_bga_draw(bga, t);
            ezEndFrame();
            /* THE SHOT COMES BEFORE THE SWAP, like every other path here:
             * ezPresent leaves the back buffer undefined, so a screenshot
             * taken after it is black however much was drawn. */
            if (shot && k == (frames > 1 ? frames : 1) - 1)
                printf("screenshot: %s\n",
                       ezScreenShot(shot) ? "written" : "FAILED");
            ezPresent();
        }
        printf("%s\n  beatmania III scene, %d sprites at %.2fs\n",
               path, ez2_bga_drawn(bga), at);
        ez2_bga_close(bga);
        ezPlatformShutdown();
        return 0;
    }

    if (is_scr) {
        /* THE WHOLE SCENE: ten sections played at once, each with its own clip
         * player, all against one 60 Hz clock (scr.h). ez2_scr_state_at is the
         * sequencer @0x45c6a0 asked as a question, so a headless render can
         * ask for any moment without running the loop up to it. */
        ez2_scr sc;
        int bare = (n >= 4 && (memcmp(bytes, "VCMF", 4) == 0 ||
                               memcmp(bytes, "STRM", 4) == 0));
        int rc;

        /* `--scene` ON A BARE CLIP is the no-BGA fallback (scene/bga.h): one
         * looping record, no sequencer. ez2_scr_parse does not refuse a clip -
         * its headerless fallback scans any buffer for names - so the magic
         * decides here exactly as it does in ez2_bga_open_file, or the listing
         * would describe a scene the renderer is not playing. */
        if (bare) {
            memset(&sc, 0, sizeof sc);
            sc.has_magic = 1;
            sc.section_count[0] = 1;   /* and count 0: there is no event list */
            printf("%s\n  a bare clip, played as one looping record\n", path);
        } else {
            rc = ez2_scr_parse(bytes, n, &sc);
            if (rc != EZ2_SCR_OK) {
                fprintf(stderr, "ez2bga: %s\n", ez2_scr_strerror(rc));
                free(bytes);
                return 1;
            }
            printf("%s\n  %d events%s\n", path, sc.count,
                   sc.is_vcqf ? "  (DJMAX VCQF)" :
                   sc.has_magic ? "" : "  (headerless legacy file)");
        }
        for (i = 0; i < EZ2_SCR_SECTIONS; i++)
            if (sc.section_count[i])
                printf("   section %d: %d records\n", i, sc.section_count[i]);

        if (check_only) {
            /* Walk every event rather than one moment - see scene/bga.h. */
            ez2_bga *bga = 0;
            int seen, cok = 0, cmiss = 0, tok = 0, tmiss = 0;

            ez2_scr_free(&sc);
            free(bytes);
            bytes = 0;
            if (!ezPlatformInit(g_win_w, g_win_h, 0)) {
                fputs("SKIP: no platform\n", stdout);
                return 77;
            }
            if (root)
                ezSetAssetRoot(root);
            if (ez2_bga_open_file(path, &bga) != EZ2_BGA_OK) {
                fprintf(stderr, "%s: will not open\n", path);
                ezPlatformShutdown();
                return 1;
            }
            seen = ez2_bga_check(bga, &cok, &cmiss, &tok, &tmiss);
            printf("%s\tevents=%d\tclips=%d/%d\ttextures=%d/%d\n",
                   path, seen, cok, cok + cmiss, tok, tok + tmiss);
            ez2_bga_close(bga);
            ezPlatformShutdown();
            return (cmiss || tmiss) ? 1 : 0;
        }

        if (list_only || getenv("EZ2_SCR_ALL")) {
            for (i = 0; i < sc.count; i++)
                printf("   sec %2d  %8.2fs  type %u  %s\n",
                       sc.events[i].section, sc.events[i].tick / 60.0,
                       sc.events[i].type, sc.events[i].name);
            ez2_scr_free(&sc);
            free(bytes);
            return 0;
        }
        ez2_scr_free(&sc);
        free(bytes);
        bytes = 0;

        if (!ezPlatformInit(g_win_w, g_win_h, 0)) {
            if (getenv("EZ2_SKIP_IF_ABSENT")) {
                fputs("SKIP: no platform\n", stdout);
                return 77;
            }
            fprintf(stderr, "ez2bga: platform init failed\n");
            return 1;
        }
        if (root)
            ezSetAssetRoot(root);

        /* THE RENDERER LIVES IN scene/bga.c, not here: ez2play needs the same
         * one, and two copies of a compositor is how they drift. */
        {
            ez2_bga *bga = 0;
            int rc2 = ez2_bga_open_file(path, &bga);

            if (rc2 != EZ2_BGA_OK) {
                fprintf(stderr, "ez2bga: %s\n", ez2_bga_strerror(rc2));
                ezPlatformShutdown();
                return 1;
            }
            printf("  scene is %.2fs long\n", ez2_bga_length(bga));

            ezBeginFrame();
            ezFillRect(0, 0, SCREEN_W, SCREEN_H, 0xff000000);
            ez2_bga_draw(bga, at);
            ezEndFrame();
            if (shot)
                printf("screenshot: %s\n",
                       ezScreenShot(shot) ? "written" : "FAILED");
            ezPresent();
            printf("  at %.2fs: %d clips drawn, %d missing\n", at,
                   ez2_bga_drawn(bga), ez2_bga_missing(bga));
            if (ez2_bga_decorations(bga))
                printf("  %d flag/cloth decoration(s) current - recognized, "
                       "not rendered (scr.h)\n", ez2_bga_decorations(bga));
            ez2_bga_close(bga);
        }
        ezPlatformShutdown();
        return 0;
    }

    if (ez2_str_parse(bytes, n, &st) != EZ2_STR_OK) {
        fprintf(stderr, "ez2bga: %s is not a .str\n", path);
        free(bytes);
        return 1;
    }
    printf("%s\n  %s, %d layers, %d frames @%d fps\n", path,
           ez2_str_variant_name(st.variant), st.layer_count, st.frame_count,
           st.fps);

    if (!ezPlatformInit(g_win_w, g_win_h, 0)) {
        if (getenv("EZ2_SKIP_IF_ABSENT")) {
            fputs("SKIP: no platform\n", stdout);
            ez2_str_free(&st);
            free(bytes);
            return 77;
        }
        fprintf(stderr, "ez2bga: platform init failed\n");
        return 1;
    }
    if (root)
        ezSetAssetRoot(root);

    clip = ez2_bga_clip_open(path);

    for (i = 0; i < frames; i++) {
        if (!ezPlatformPump())
            break;
        ezBeginFrame();
        ezFillRect(0, 0, SCREEN_W, SCREEN_H, 0xff000000);
        ez2_bga_clip_draw(clip, frame + i);
        ezEndFrame();
        if (shot && i == frames - 1)
            printf("screenshot: %s\n",
                   ezScreenShot(shot) ? "written" : "FAILED");
        ezPresent();
    }

    {   /* how much of the clip actually resolved - a blank frame is usually a
         * missing texture, not a bad parse, and the two look identical. */
        int have = 0, want = 0;

        ez2_bga_clip_load_all(clip);    /* "does it resolve", not "what did
                                         * this frame need" (scene/bga.h) */
        ez2_bga_clip_textures(clip, &have, &want);
        printf("  textures: %d of %d loaded\n", have, want);
    }

    ez2_bga_clip_free(clip);
    ezPlatformShutdown();
    ez2_str_free(&st);
    free(bytes);
    return 0;
}
