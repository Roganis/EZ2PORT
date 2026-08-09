/* ez2bga - play the background animation: `.str` clips, sequenced by a `.scr`.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *   ez2bga --exe UNPACKED.exe --root ASSETS CLIP.str [--frame N] [--shot P]
 *   ez2bga --exe UNPACKED.exe --root ASSETS SCENE.scr [--at SECONDS]
 *
 * THE BGA IS TWO THINGS AND ONLY ONE OF THEM IS VIDEO. A `.scr` sequences
 * `.str` layer-animation clips against the song (`ez2/scr.h`), and those clips
 * are drawn from the same `.abm` textures as everything else. Both formats
 * were already parsed and nothing drew them; this is what draws them.
 *
 * The other half - the 256x256 `.spv` movie - is Windows Media (see
 * ../../docs/PORTING.md section 17) and needs a decoder this deliberately does
 * not have. A clip plays without it.
 *
 * TICK UNITS DIFFER BETWEEN THE TWO FORMATS and it is easy to conflate them:
 * a `.scr` tick is a frame at 60 Hz (scr.h), while a `.str` carries its own
 * `fps` - 60 in every file seen, but read rather than assumed.
 *
 * NOTHING IT READS MAY BE COMMITTED - it is the user's game data.
 */
#include "../ez2/scr.h"
#include "../ez2/str.h"
#include "../platform/platform.h"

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

int main(int argc, char **argv)
{
    const char *root = 0, *path = 0, *shot = 0;
    int frame = 0, frames = 1, i, is_scr = 0;
    unsigned char *bytes = 0;
    size_t n = 0;
    ez2_str st;
    LayerTex *layers = 0;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--root") == 0 && i + 1 < argc)       root = argv[++i];
        else if (strcmp(argv[i], "--frame") == 0 && i + 1 < argc) frame = atoi(argv[++i]);
        else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) frames = atoi(argv[++i]);
        else if (strcmp(argv[i], "--shot") == 0 && i + 1 < argc)  shot = argv[++i];
        else if (!path)                                           path = argv[i];
    }
    if (!root) root = getenv("EZ2_ROOT");
    if (!path) path = getenv("EZ2_STR");

    if (!path) {
        if (getenv("EZ2_SKIP_IF_ABSENT")) {
            fputs("SKIP: no clip given\n", stdout);
            return 77;
        }
        fputs("usage: ez2bga [--root ASSETS] CLIP.str [--frame N] "
              "[--frames N] [--shot PATH]\n", stderr);
        return 2;
    }

    {   /* A .scr names clips; a .str IS one. Only the second draws yet. */
        size_t l = strlen(path);
        is_scr = (l > 4 && (path[l - 3] == 's' || path[l - 3] == 'S') &&
                           (path[l - 2] == 'c' || path[l - 2] == 'C') &&
                           (path[l - 1] == 'r' || path[l - 1] == 'R'));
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
        /* Report the timeline. Playing it needs the clips resolved against the
         * song's folder, which is the next step and not this one. */
        ez2_scr sc;
        int rc = ez2_scr_parse(bytes, n, &sc);

        if (rc != EZ2_SCR_OK) {
            fprintf(stderr, "ez2bga: %s\n", ez2_scr_strerror(rc));
            free(bytes);
            return 1;
        }
        printf("%s\n  %d events%s\n", path, sc.count,
               sc.has_magic ? "" : "  (headerless legacy file)");
        for (i = 0; i < sc.count && i < 20; i++)
            printf("   %8.2fs  type %u  %-28s%s\n",
                   sc.events[i].tick / 60.0, sc.events[i].type,
                   sc.events[i].name,
                   ez2_scr_is_cool(&sc.events[i]) ? "  [COOL]" : "");
        if (sc.count > 20)
            printf("   ... %d more\n", sc.count - 20);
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
