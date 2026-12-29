/* ez2gfxdemo - drive the platform seam hard enough to prove it works.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *   ez2gfxdemo [ASSET_ROOT] [--frames N]
 *   ez2gfxdemo --uvclamp --shot PATH      one self-checking frame, no assets
 *
 * With an ASSET_ROOT it also loads a real texture through ezPathResolve, using
 * a path spelled the way the game spells it (mixed case, backslashes) - that
 * is the actual test of the resolver, since src/modeselectctor.cpp writes
 * "System\\PatchNote\\..." and "system\\modeselect\\..." three lines apart.
 *
 * --frames N runs headlessly for N frames and exits, so CI can prove the layer
 * initialises, draws and shuts down without a display. Use
 * SDL_VIDEODRIVER=offscreen for the GL backend (it needs a real context) and
 * =dummy for the SDL_Renderer one.
 *
 * --uvclamp is a different kind of run: it draws ONE cell of a synthetic atlas
 * magnified and reads the frame back to prove nothing of the neighbouring cell
 * got into it. See uvclamp_check() for what that catches and why 1:1 rendering
 * cannot see it.
 */
#include "../platform/platform.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

void ezSetAssetRoot(const char *root);   /* bring-up helper, platform/common/ezpath.c */

/* Is the captured frame actually a picture, or is it one flat colour?
 *
 * Worth doing: a rejected blend mode once left every call reporting success
 * while the whole frame came out solid black. "It ran" is not "it drew".
 * Reads the BMP back with no SDL so the check is independent of the layer
 * that produced it. */
static int frame_has_content(const char *path)
{
    FILE *f = fopen(path, "rb");
    unsigned char hdr[54], px[3], first[3];
    unsigned int off;
    int distinct = 0, n = 0;

    if (!f)
        return 0;
    if (fread(hdr, 1, sizeof hdr, f) != sizeof hdr || hdr[0] != 'B' || hdr[1] != 'M') {
        fclose(f);
        return 0;
    }
    off = (unsigned)hdr[10] | ((unsigned)hdr[11] << 8) |
          ((unsigned)hdr[12] << 16) | ((unsigned)hdr[13] << 24);
    if (fseek(f, (long)off, SEEK_SET) != 0) { fclose(f); return 0; }

    if (fread(first, 1, 3, f) != 3) { fclose(f); return 0; }
    while (fread(px, 1, 3, f) == 3) {
        n++;
        if (px[0] != first[0] || px[1] != first[1] || px[2] != first[2]) {
            distinct = 1;
            break;
        }
    }
    fclose(f);
    return n > 0 && distinct;
}

/* ---- the atlas-bleed self check ------------------------------------------
 *
 * A `.str` layer names a RECT of a texture, not a texture: the BGA's art ships
 * as merged atlases and a pose key asks for `0, 0, 0.5, 0.5` of one. Drawn
 * 1:1 - the cabinet's whole world - a bilinear sample lands on a texel centre
 * and what lies past the rect never matters. Magnified, it does: the tap on
 * the far side of the boundary belongs to the NEXT cell, and a bright
 * neighbour paints a white line down the sprite's edge (BeMyBaby, 2026-09-12).
 *
 * So: a 16x16 atlas of four 8x8 cells, the top-left one pure red and the other
 * three pure white, that cell drawn 50x. Every pixel of the quad must be red.
 * Any green or blue in it came from a neighbour, and this is the only test in
 * the suite that can see that - a 640x480 shot of the real thing cannot.
 *
 * It needs no game data, which is why it lives here and not beside ez2bga. */

static int bmp_pixel(const unsigned char *b, size_t n, int x, int y,
                     unsigned char *rgb)
{
    unsigned int off, bpp, row;
    int w, h, top_down;

    if (n < 54 || b[0] != 'B' || b[1] != 'M')
        return 0;
    off = (unsigned)b[10] | ((unsigned)b[11] << 8) |
          ((unsigned)b[12] << 16) | ((unsigned)b[13] << 24);
    w =  (int)((unsigned)b[18] | ((unsigned)b[19] << 8) |
               ((unsigned)b[20] << 16) | ((unsigned)b[21] << 24));
    h =  (int)((unsigned)b[22] | ((unsigned)b[23] << 8) |
               ((unsigned)b[24] << 16) | ((unsigned)b[25] << 24));
    bpp = (unsigned)b[28] | ((unsigned)b[29] << 8);
    top_down = h < 0;
    if (h < 0) h = -h;
    if (w <= 0 || h <= 0 || (bpp != 24 && bpp != 32)) return 0;
    if (x < 0 || y < 0 || x >= w || y >= h) return 0;
    row = ((unsigned)w * bpp / 8u + 3u) & ~3u;
    {
        size_t at = (size_t)off +
                    (size_t)row * (size_t)(top_down ? y : h - 1 - y) +
                    (size_t)x * (bpp / 8u);
        if (at + 3 > n) return 0;
        rgb[2] = b[at];        /* BMP is BGR */
        rgb[1] = b[at + 1];
        rgb[0] = b[at + 2];
    }
    return 1;
}

static int uvclamp_check(const char *shot)
{
    unsigned char atlas[16 * 16 * 4];
    float xy[8], uv[4];
    EzTexture *tex;
    unsigned char *b;
    size_t n;
    FILE *f;
    long sz;
    int x, y, bad = 0, worst = 0;

    for (y = 0; y < 16; y++)
        for (x = 0; x < 16; x++) {
            unsigned char *p = atlas + ((size_t)y * 16 + (size_t)x) * 4;
            int mine = (x < 8 && y < 8);
            p[0] = 255;
            p[1] = mine ? 0 : 255;
            p[2] = mine ? 0 : 255;
            p[3] = 255;
        }
    tex = ezTextureFromPixels(atlas, 16, 16);
    if (!tex) {
        printf("uvclamp: FAIL - no texture\n");
        return 1;
    }

    ezBeginFrame();
    ezSetCombiner(0);
    ezSetBlend(2, 1);                   /* ONE / ZERO, as a .str plate asks */
    ezBindTexture(0, tex);
    ezBindTexture(1, 0);
    /* corners round the quad: TL, TR, BR, BL - ezDrawQuad's order */
    xy[0] = 120.0f; xy[1] =  60.0f;
    xy[2] = 520.0f; xy[3] =  60.0f;
    xy[4] = 520.0f; xy[5] = 460.0f;
    xy[6] = 120.0f; xy[7] = 460.0f;
    uv[0] = 0.0f; uv[1] = 0.0f;         /* offset and SIZE, not corners */
    uv[2] = 0.5f; uv[3] = 0.5f;
    ezDrawQuad(xy, uv, 0xffffffff);
    ezBindTexture(0, 0);
    ezEndFrame();

    if (!ezScreenShot(shot)) {
        printf("uvclamp: FAIL - no screenshot\n");
        ezTextureFree(tex);
        return 1;
    }
    ezTextureFree(tex);

    f = fopen(shot, "rb");
    if (!f) { printf("uvclamp: FAIL - cannot reread %s\n", shot); return 1; }
    fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); printf("uvclamp: FAIL - empty shot\n"); return 1; }
    b = (unsigned char *)malloc((size_t)sz);
    if (!b) { fclose(f); return 1; }
    n = fread(b, 1, (size_t)sz, f);
    fclose(f);

    /* Well inside the quad - ezDrawQuad biases every coordinate one pixel low,
     * so the drawn rect is 119..519 by 59..459; four pixels of margin keeps
     * the check off its own antialiased border. */
    for (y = 63; y <= 455; y++)
        for (x = 123; x <= 515; x++) {
            unsigned char rgb[3];
            int g;
            if (!bmp_pixel(b, n, x, y, rgb)) {
                printf("uvclamp: FAIL - cannot read pixel %d,%d\n", x, y);
                free(b);
                return 1;
            }
            g = rgb[1] > rgb[2] ? rgb[1] : rgb[2];
            if (g > worst) worst = g;
            if (g > 8) bad++;
        }
    free(b);
    if (bad) {
        printf("uvclamp: FAIL - %d pixels carry the neighbouring cell "
               "(worst %d of 255)\n", bad, worst);
        return 1;
    }
    printf("uvclamp: ok - the cell is clean (worst stray channel %d of 255)\n",
           worst);
    return 0;
}

/* EVERY RECIPE UNDER EVERY KIND OF BLEND, on two textures with soft alpha, a
 * coloured half-transparent vertex, forwards and then backwards (the stage
 * state is persistent, so a recipe reads what the ones before it left), and a
 * see-through copy laid back over a part of it. Nothing in it moves:
 * tests/gl21_same.py draws it on OpenGL 3.3 and on 2.1 and wants one picture. */
static int recipes_shot(const char *shot)
{
    static const int blend[6][2] = {
        { 5, 6 }, { 5, 2 }, { 2, 1 }, { 2, 2 }, { 9, 6 }, { 1, 3 }
    };
    unsigned char px[2][32 * 32 * 4];
    EzTexture *tex[2];
    int x, y, k, pass, ok;

    for (k = 0; k < 2; k++) {
        for (y = 0; y < 32; y++)
            for (x = 0; x < 32; x++) {
                unsigned char *p = px[k] + (y * 32 + x) * 4;

                p[0] = (unsigned char)(k ? 255 - x * 8 : x * 8);
                p[1] = (unsigned char)(k ? 40 + y * 4 : y * 8);
                p[2] = (unsigned char)(((x ^ y) & 4) ? 220 : 30);
                p[3] = (unsigned char)(k ? 255 - y * 7 : x < 4 ? 0 : x * 8 + 7);
            }
        tex[k] = ezTextureFromPixels(px[k], 32, 32);
        if (!tex[k])
            return 1;
    }
    ezBeginFrame();
    ezSetCombiner(0);
    ezBindTexture(0, 0);
    ezBindTexture(1, 0);
    ezSetBlend(5, 6);
    for (k = 0; k < 8; k++)
        ezDrawRect(k * 80.0f, 0.0f, k * 80.0f + 80.0f, 480.0f,
                   0xff000000u | (unsigned)(k * 0x1c1008 + 0x203040));
    for (pass = 0; pass < 2; pass++)
        for (k = 0; k < 16 * 6; k++) {
            const int i = pass ? 95 - k : k;

            ezSetCombiner(i % 16);
            ezSetBlend(blend[i / 16][0], blend[i / 16][1]);
            ezBindTexture(0, tex[0]);
            ezBindTexture(1, tex[1]);
            ezDrawTex(tex[0], (float)(i % 16) * 40.0f + 3.0f,
                      (float)(pass * 240 + i / 16 * 40) + 3.0f, 34.0f, 34.0f, 0xa0c0ff60);
        }
    ezSetCombiner(0);
    ezBindTexture(0, 0);
    ezBindTexture(1, 0);
    ezSetBlend(5, 6);
    if (ezSeeThroughBegin()) {
        ezDrawRect(100.0f, 100.0f, 540.0f, 380.0f, 0xff40a0e0);
        ezSeeThroughEnd(0.6f);
    }
    ezEndFrame();
    ok = ezScreenShot(shot);
    ezTextureFree(tex[0]);
    ezTextureFree(tex[1]);
    printf("recipes: %s\n", ok ? "written" : "FAIL");
    return !ok;
}

int main(int argc, char **argv)
{
    const char *root = 0;
    const char *shot = 0;
    int frames = -1;
    EzTexture *tex = 0;
    int i, n = 0, uvclamp = 0, recipes = 0;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc)
            frames = atoi(argv[++i]);
        else if (strcmp(argv[i], "--shot") == 0 && i + 1 < argc)
            shot = argv[++i];
        else if (strcmp(argv[i], "--uvclamp") == 0)
            uvclamp = 1;
        else if (strcmp(argv[i], "--recipes") == 0)
            recipes = 1;
        else
            root = argv[i];
    }

    if (!ezPlatformInit(640, 480, 0)) {
        fprintf(stderr, "ez2gfxdemo: platform init failed\n");
        /* A BOX WITH NO DISPLAY IS NOT A REGRESSION, and saying so is not the
         * same as tolerating one: the exe still fails here, only the ctest
         * harness treats it as a skip - the same EZ2_SKIP_IF_ABSENT contract
         * ez2bga and ez2judge use for missing game data.
         *
         * It earns its keep on the WINDOWS cross build. wine's `windows`
         * video driver needs an X or Wayland display and there is none in a
         * headless build, and SDL's driver cannot be steered around it either
         * - wine deliberately does NOT propagate SDL_VIDEODRIVER or
         * SDL_AUDIODRIVER into the Windows process (it strips them so that a
         * game shipping its own SDL is not broken by the host's settings),
         * which is why every other var in this suite reaches the exe and
         * those two do not. So under wine the GL tests cannot run; they must
         * skip honestly rather than fail. */
        return getenv("EZ2_SKIP_IF_ABSENT") ? 77 : 1;
    }

    if (recipes) {
        int rc = recipes_shot(shot ? shot : "recipes.bmp");
        ezPlatformShutdown();
        return rc;
    }
    if (uvclamp) {
        int rc = uvclamp_check(shot ? shot : "uvclamp.bmp");
        ezPlatformShutdown();
        return rc;
    }

    if (root) {
        /* Two separate things, deliberately probed separately.
         *
         * 1. Case folding and backslashes. src/modeselectctor.cpp:304 asks for
         *    "system\modeselect\0_black.bmp" while line 300 asks for
         *    "System\PatchNote\..." - the disk has one spelling and the game
         *    uses several.
         * 2. The extension. There is not a single .bmp in the asset tree: the
         *    file is 0_black.ABM. KGraphics::loadTexture @0x408d00
         *    (wip/loadtexture.cpp) redirects .bmp to the .abm of the same name
         *    when the flag at KGraphics+0xd4 is set - so the redirect is the
         *    ENGINE's job, above this seam, and it is not optional. */
        static const char *probes[] = {
            "System\\ModeSelect",              /* case folding, two levels */
            "System\\ModeSelect\\0_black.abm", /* what is really on disk */
            "System\\ModeSelect\\0_black.bmp"  /* what the game code asks for */
        };
        char resolved[1024];
        unsigned k;

        ezSetAssetRoot(root);
        for (k = 0; k < sizeof probes / sizeof probes[0]; k++)
            printf("resolve %-34s -> %s\n", probes[k],
                   ezPathResolve(probes[k], resolved, (int)sizeof resolved)
                       ? resolved : "(no match)");

        /* A texture with some structure, so the combiner tiles below show a
         * difference. 0_black.abm is a solid 8x8 fill and would show none. */
        tex = ezTextureLoad("System\\ModeSelect\\diffstyleselect_00.abm");
        if (!tex)
            tex = ezTextureLoad("System\\ModeSelect\\0_black.abm");
        printf("texture: %s\n", tex ? "loaded" : "NOT loaded");
    }

    while (frames < 0 || n < frames) {
        float t = (float)ezTimeMs() * 0.001f;
        int fade;

        if (!ezPlatformPump())
            break;

        ezBeginFrame();

        /* Set the combiner FIRST, as the game does. Without it the device is
         * in D3D's default stage state, where alpha comes from the texture -
         * so an untextured quad is opaque however much alpha its colour
         * carries. That is correct behaviour, and it is why setFade @0x40b080
         * calls m408130(0) before it draws. */
        ezSetCombiner(0);
        ezBindTexture(0, 0);
        ezBindTexture(1, 0);

        /* ezFillRect: the operator pages' caption bar. Integer, unblended,
         * straight into the back buffer (m40a6a0 @0x40a6a0). */
        ezFillRect(0, 0, 0, 64, 0xff202840);    /* w = 0 means full width */
        ezFillRect(40, 96, 240, 120, 0xff803020);

        /* ezDrawRect: absolute edges, blended (drawRect @0x40a4c0). */
        ezSetBlend(5, 6);                       /* SRCALPHA / INVSRCALPHA */
        ezDrawRect(300.0f, 96.0f, 600.0f, 216.0f, 0x8020c040);
        ezDrawRect(340.0f + 40.0f * t, 136.0f, 500.0f, 176.0f, 0xa0ffc020);

        /* The combiner modes, on a real texture. Each tile is the SAME art
         * through a different one of m408130's sixteen recipes - which is the
         * whole reason this backend exists, since SDL_Renderer can express
         * only the first five. */
        if (tex) {
            int m;
            ezSetBlend(5, 6);
            for (m = 0; m < 16; m++) {
                float tx = 40.0f + (float)(m % 8) * 70.0f;
                float ty = 260.0f + (float)(m / 8) * 90.0f;
                ezSetCombiner(m);
                ezBindTexture(0, tex);
                ezBindTexture(1, tex);
                ezDrawTex(tex, tx, ty, 64.0f, 64.0f, 0xffc08040);
            }
            ezSetCombiner(0);
            ezBindTexture(0, 0);
            ezBindTexture(1, 0);
        }

        ezDrawText(48, 24, "EZ2AC port - platform seam smoke test", 0xffffffff);
        ezDrawText(48, 40, "fillRect / drawRect / drawTex / 16 combiners", 0xffc0c0c0);

        /* setFade @0x40b080: ZERO/SRCALPHA plus a screen-covering quad. This
         * is the whole reason the seam needs a blend pair rather than a
         * single enum. */
        fade = (int)(255.0f * (0.75f + 0.25f));
        ezSetBlend(1, 5);                       /* ZERO / SRCALPHA */
        ezDrawRect(-5.0f, -5.0f, 650.0f, 490.0f, (unsigned)fade << 24);

        ezEndFrame();
        /* Read the frame back BEFORE presenting - after RenderPresent the
         * backbuffer is undefined. This is also the only automated proof that
         * the layer draws rather than merely runs. */
        if (shot && n == 0) {
            if (!ezScreenShot(shot)) {
                printf("screenshot: FAILED\n");
            } else if (!frame_has_content(shot)) {
                printf("screenshot: blank frame - every pixel identical\n");
            } else {
                printf("screenshot: written\n");
            }
        }
        ezPresent();

        n++;
        if (frames < 0)
            ezSleepMs(16);
    }

    printf("ez2gfxdemo: %d frames, clean shutdown\n", n);
    if (tex)
        ezTextureFree(tex);
    ezPlatformShutdown();
    return 0;
}
