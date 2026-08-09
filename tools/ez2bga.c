/* ez2bga - play the background animation: `.str` clips, sequenced by a `.scr`.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *   ez2bga --exe UNPACKED.exe --root ASSETS CLIP.str [--frame N] [--shot P]
 *   ez2bga --root ASSETS SCENE.scr [--at SECONDS] [--list]
 *   ez2bga --root ASSETS MOVIE.spv [--at SECONDS] [--frames N]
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
#include "../ez2/str.h"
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
#define MAX_TEX  64

/* One loaded layer: its textures, resolved once. */
typedef struct {
    EzTexture *tex[MAX_TEX];
    int        count;
} LayerTex;

static unsigned char *slurp(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    unsigned char *b;
    long sz;

    if (!f)
        return 0;
    if (fseek(f, 0, SEEK_END) != 0 || (sz = ftell(f)) < 0 ||
        fseek(f, 0, SEEK_SET) != 0) { fclose(f); return 0; }
    b = (unsigned char *)malloc((size_t)sz + 1);
    if (!b) { fclose(f); return 0; }
    if (fread(b, 1, (size_t)sz, f) != (size_t)sz) { free(b); fclose(f); return 0; }
    b[sz] = 0;
    fclose(f);
    *n = (size_t)sz;
    return b;
}

/* A clip's textures live beside it. The names in the file carry no directory,
 * and the game's own loader resolves them against the clip's folder. */
static void load_layers(const ez2_str *st, const char *clip_path,
                        LayerTex *out)
{
    char dir[1024];
    const char *slash = strrchr(clip_path, '/');
    int L, t;

    snprintf(dir, sizeof dir, "%.*s",
             slash ? (int)(slash - clip_path) : 1, slash ? clip_path : ".");

    for (L = 0; L < st->layer_count; L++) {
        const ez2_str_layer *la = &st->layers[L];

        out[L].count = 0;
        for (t = 0; t < la->texture_count && t < MAX_TEX; t++) {
            char full[2048];
            snprintf(full, sizeof full, "%s/%s", dir, la->textures[t]);
            out[L].tex[out[L].count++] = ezTextureLoad(full);
        }
    }
}

/* The keyframe in force at `frame`, and the one after it.
 *
 * ONLY `frametype` 0 IS A POSE. Every layer interleaves type-0 keys with
 * type-1 records that carry a zero quad, a zero position and an alpha of zero
 * - and sometimes NEGATIVE colour components, which is the tell that they are
 * not colours at all. Taking the nearest key without filtering draws that
 * record instead, and a type-1's alpha of zero renders the whole clip black.
 * That is exactly what the first build of this tool did.
 *
 * (What type 1 IS - a tween or per-frame delta - is not read yet, and nothing
 * here needs it: the type-0 keys carry the poses and interpolating between
 * them animates the clip.)
 *
 * A frame before the first pose or after the last clamps, which is what makes
 * a clip hold rather than vanish. */
static int key_at(const ez2_str_layer *la, int frame, int *next)
{
    int i, cur = -1;

    *next = -1;
    for (i = 0; i < la->key_count; i++) {
        if (la->keys[i].frametype != 0)
            continue;
        if (la->keys[i].framenum <= frame) {
            cur = i;
        } else {
            *next = i;
            break;
        }
    }
    if (*next < 0)
        *next = cur;
    return cur;
}

static float lerp(float a, float b, float t) { return a + (b - a) * t; }

/* ROTATION IS AN INDEX INTO A 1024-ENTRY TABLE, not radians - str.h records
 * that the engine masks with 0x3ff and 1024 is a full turn. */
static float rot_radians(float r)
{
    return (float)(((double)r / 1024.0) * 2.0 * 3.14159265358979323846);
}

static void draw_layer(const ez2_str_layer *la, const LayerTex *lt, int frame)
{
    int nexti, i = key_at(la, frame, &nexti);
    const ez2_str_key *k, *nk;
    float t = 0.0f, xy[8], uv[4], cx = 0.0f, cy = 0.0f, ang;
    unsigned int argb;
    int tex;

    if (i < 0)
        return;
    k  = &la->keys[i];
    nk = &la->keys[nexti];
    if (nk->framenum > k->framenum)
        t = (float)(frame - k->framenum) /
            (float)(nk->framenum - k->framenum);

    tex = (int)k->texture_id;
    if (tex < 0 || tex >= lt->count || lt->tex[tex] == 0)
        return;

    /* The colour is 0..255 per channel, not 0..1 (str.h). */
    argb = ((unsigned)(k->color[3]) << 24) | ((unsigned)(k->color[0]) << 16) |
           ((unsigned)(k->color[1]) <<  8) |  (unsigned)(k->color[2]);

    /* quad[] is ALL FOUR X THEN ALL FOUR Y - the order a reader does not
     * expect, and str.h flags it. The corners go ROUND the quad (a real clip
     * reads x = -64, 64, 64, -64 against y = -64, -64, 64, 64), which is the
     * order ezDrawQuad takes. */
    for (i = 0; i < 4; i++) {
        xy[i * 2]     = k->quad[i];
        xy[i * 2 + 1] = k->quad[4 + i];
        cx += k->quad[i] * 0.25f;
        cy += k->quad[4 + i] * 0.25f;
    }

    ang = rot_radians(k->rotation);
    if (ang != 0.0f) {
        float c = (float)cos(ang), s = (float)sin(ang);
        for (i = 0; i < 4; i++) {
            float dx = xy[i * 2] - cx, dy = xy[i * 2 + 1] - cy;
            xy[i * 2]     = cx + dx * c - dy * s;
            xy[i * 2 + 1] = cy + dx * s + dy * c;
        }
    }
    for (i = 0; i < 4; i++) {
        xy[i * 2]     += lerp(k->pos[0], nk->pos[0], t);
        xy[i * 2 + 1] += lerp(k->pos[1], nk->pos[1], t);
    }

    /* THE UV RECT IS AN OFFSET AND A SIZE, which str.h calls the single
     * easiest thing to get wrong silently. Interpolated toward uv1. */
    for (i = 0; i < 4; i++)
        uv[i] = lerp(k->uv0[i], k->uv1[i], t);

    ezSetCombiner(0);
    ezBindTexture(0, lt->tex[tex]);
    ezDrawQuad(xy, uv, argb);
    ezBindTexture(0, 0);
}

#ifdef EZ2_HAVE_VIDEO
/* The movie layer: one texture, replaced in place every frame. It is 256x256
 * in all 162 shipped files and the playfield is 640x480, so it is stretched -
 * which is what the game does too; its placeholder is `video_blank_256.bmp`. */
static int play_video(const char *path, double at, int frames, const char *shot)
{
    ez2_video *v = 0;
    EzTexture *tex = 0;
    int rc = ez2_video_open(path, &v), i;

    if (rc != EZ2_VIDEO_OK) {
        fprintf(stderr, "ez2bga: %s: %s\n", path, ez2_video_strerror(rc));
        return 1;
    }
    printf("%s\n  %s %dx%d, %.2f fps, %.1f s\n", path, ez2_video_codec(v),
           ez2_video_width(v), ez2_video_height(v), ez2_video_fps(v),
           ez2_video_duration(v));

    if (!ezPlatformInit(SCREEN_W, SCREEN_H, 0)) {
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

int main(int argc, char **argv)
{
    const char *root = 0, *path = 0, *shot = 0;
    double at = 0.0;
    int frame = 0, frames = 1, i, is_scr = 0, is_spv = 0, want_video = 0;
    int list_only = 0, is_scene = 0;
    unsigned char *bytes = 0;
    size_t n = 0;
    ez2_str st;
    LayerTex *layers = 0;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--root") == 0 && i + 1 < argc)       root = argv[++i];
        else if (strcmp(argv[i], "--frame") == 0 && i + 1 < argc) frame = atoi(argv[++i]);
        else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) frames = atoi(argv[++i]);
        else if (strcmp(argv[i], "--shot") == 0 && i + 1 < argc)  shot = argv[++i];
        else if (strcmp(argv[i], "--at") == 0 && i + 1 < argc)    at = atof(argv[++i]);
        else if (strcmp(argv[i], "--video") == 0)                 want_video = 1;
        else if (strcmp(argv[i], "--list") == 0)                  list_only = 1;
        else if (strcmp(argv[i], "--scene") == 0)                 is_scene = 1;
        else if (!path)                                           path = argv[i];
    }
    if (!root) root = getenv("EZ2_ROOT");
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
        fputs("usage: ez2bga [--root ASSETS] CLIP.str [--frame N] "
              "[--frames N] [--shot PATH]\n", stderr);
        return 2;
    }

    {   /* A .scr names clips; a .str IS one; a .spv is the movie. */
        size_t l = strlen(path);
        const char *ext = (l > 4) ? path + l - 3 : "";

        is_scr = is_scene ||
                 (l > 4 && (ext[0] == 's' || ext[0] == 'S') &&
                           (ext[1] == 'c' || ext[1] == 'C') &&
                           (ext[2] == 'r' || ext[2] == 'R'));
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

    bytes = slurp(path, &n);
    if (!bytes) {
        if (getenv("EZ2_SKIP_IF_ABSENT")) {
            printf("SKIP: cannot read %s\n", path);
            return 77;
        }
        fprintf(stderr, "ez2bga: cannot read %s\n", path);
        return 1;
    }

    if (is_scr) {
        /* THE WHOLE SCENE: ten sections played at once, each with its own clip
         * player, all against one 60 Hz clock (scr.h). ez2_scr_state_at is the
         * sequencer @0x45c6a0 asked as a question, so a headless render can
         * ask for any moment without running the loop up to it. */
        ez2_scr sc;
        int rc = ez2_scr_parse(bytes, n, &sc);
        int live[EZ2_SCR_SECTIONS];
        unsigned int tick;
        int L, drawn = 0, missing = 0;

        if (rc != EZ2_SCR_OK) {
            fprintf(stderr, "ez2bga: %s\n", ez2_scr_strerror(rc));
            free(bytes);
            return 1;
        }
        printf("%s\n  %d events%s\n", path, sc.count,
               sc.has_magic ? "" : "  (headerless legacy file)");
        for (i = 0; i < EZ2_SCR_SECTIONS; i++)
            if (sc.section_count[i])
                printf("   section %d: %d records\n", i, sc.section_count[i]);

        if (list_only || getenv("EZ2_SCR_ALL")) {
            for (i = 0; i < sc.count; i++)
                printf("   sec %2d  %8.2fs  type %u  %s\n",
                       sc.events[i].section, sc.events[i].tick / 60.0,
                       sc.events[i].type, sc.events[i].name);
            ez2_scr_free(&sc);
            free(bytes);
            return 0;
        }

        tick = (unsigned int)(at * 60.0);
        ez2_scr_state_at(&sc, tick, live);
        printf("  at %.2fs (tick %u):\n", at, tick);

        if (!ezPlatformInit(SCREEN_W, SCREEN_H, 0)) {
            if (getenv("EZ2_SKIP_IF_ABSENT")) {
                fputs("SKIP: no platform\n", stdout);
                ez2_scr_free(&sc);
                free(bytes);
                return 77;
            }
            fprintf(stderr, "ez2bga: platform init failed\n");
            ez2_scr_free(&sc);
            free(bytes);
            return 1;
        }
        if (root)
            ezSetAssetRoot(root);

        ezBeginFrame();
        ezFillRect(0, 0, SCREEN_W, SCREEN_H, 0xff000000);

        for (L = 0; L < EZ2_SCR_SECTIONS; L++) {
            const ez2_scr_event *e;
            char clip[2048];
            const char *slash;
            unsigned char *cb;
            size_t cn = 0;
            ez2_str cs;
            LayerTex *lt;
            int k;

            if (live[L] < 0)
                continue;
            e = &sc.events[live[L]];
            if (!EZ2_SCR_IS_STR(e->type)) {
                printf("   sec %d  type %u  %s  (not a clip - skipped)\n",
                       L, e->type, e->name);
                continue;
            }

            /* The clip lives beside the scene, and the record already carries
             * the ".str" the engine strcats on - but not its spelling: the
             * records say DRUM.str where the file is drum.str. Case-insensitive
             * resolution is not politeness here, it is the difference between
             * a scene and a black screen. */
            {
                char dir[1024];

                slash = strrchr(path, '/');
                snprintf(dir, sizeof dir, "%.*s",
                         slash ? (int)(slash - path) : 1, slash ? path : ".");
                if (!ez2_vfs_child(dir, e->name, clip, sizeof clip))
                    snprintf(clip, sizeof clip, "%s/%s", dir, e->name);
            }
            cb = slurp(clip, &cn);
            if (!cb || ez2_str_parse(cb, cn, &cs) != EZ2_STR_OK) {
                printf("   sec %d  %-24s  MISSING\n", L, e->name);
                free(cb);
                missing++;
                continue;
            }
            lt = (LayerTex *)calloc((size_t)cs.layer_count, sizeof *lt);
            if (lt) {
                load_layers(&cs, clip, lt);
                /* A .scr tick and a .str frame are both 60 Hz, so the clip's
                 * frame is simply how long it has been running. */
                for (k = 0; k < cs.layer_count; k++)
                    draw_layer(&cs.layers[k], &lt[k], (int)(tick - e->tick));
                for (k = 0; k < cs.layer_count; k++) {
                    int t;
                    for (t = 0; t < lt[k].count; t++)
                        if (lt[k].tex[t])
                            ezTextureFree(lt[k].tex[t]);
                }
                free(lt);
            }
            printf("   sec %d  %-24s  frame %u\n", L, e->name,
                   tick - e->tick);
            drawn++;
            ez2_str_free(&cs);
            free(cb);
        }

        ezEndFrame();
        if (shot)
            printf("screenshot: %s\n",
                   ezScreenShot(shot) ? "written" : "FAILED");
        ezPresent();
        printf("  %d clips drawn, %d missing\n", drawn, missing);

        ezPlatformShutdown();
        ez2_scr_free(&sc);
        free(bytes);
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

    if (!ezPlatformInit(SCREEN_W, SCREEN_H, 0)) {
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

    layers = (LayerTex *)calloc((size_t)st.layer_count, sizeof *layers);
    if (layers)
        load_layers(&st, path, layers);

    for (i = 0; i < frames; i++) {
        int L;

        if (!ezPlatformPump())
            break;
        ezBeginFrame();
        ezFillRect(0, 0, SCREEN_W, SCREEN_H, 0xff000000);
        for (L = 0; layers && L < st.layer_count; L++)
            draw_layer(&st.layers[L], &layers[L], frame + i);
        ezEndFrame();
        if (shot && i == frames - 1)
            printf("screenshot: %s\n",
                   ezScreenShot(shot) ? "written" : "FAILED");
        ezPresent();
    }

    {   /* how much of the clip actually resolved - a blank frame is usually a
         * missing texture, not a bad parse, and the two look identical. */
        int L, have = 0, want = 0;
        for (L = 0; layers && L < st.layer_count; L++) {
            int t;
            for (t = 0; t < layers[L].count; t++) {
                want++;
                have += layers[L].tex[t] != 0;
            }
        }
        printf("  textures: %d of %d loaded\n", have, want);
    }

    for (i = 0; layers && i < st.layer_count; i++) {
        int t;
        for (t = 0; t < layers[i].count; t++)
            if (layers[i].tex[t])
                ezTextureFree(layers[i].tex[t]);
    }
    free(layers);
    ezPlatformShutdown();
    ez2_str_free(&st);
    free(bytes);
    return 0;
}
