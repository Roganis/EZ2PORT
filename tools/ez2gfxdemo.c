/* ez2gfxdemo - drive the platform seam hard enough to prove it works.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *   ez2gfxdemo [ASSET_ROOT] [--frames N]
 *
 * With an ASSET_ROOT it also loads a real texture through ezPathResolve, using
 * a path spelled the way the game spells it (mixed case, backslashes) - that
 * is the actual test of the resolver, since src/modeselectctor.cpp writes
 * "System\\PatchNote\\..." and "system\\modeselect\\..." three lines apart.
 *
 * --frames N runs headlessly for N frames and exits, so CI can prove the layer
 * initialises, draws and shuts down without a display (SDL_VIDEODRIVER=dummy).
 */
#include "../platform/platform.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

void ezSetAssetRoot(const char *root);   /* bring-up helper, see sdl_platform.c */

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

int main(int argc, char **argv)
{
    const char *root = 0;
    const char *shot = 0;
    int frames = -1;
    EzTexture *tex = 0;
    int i, n = 0;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc)
            frames = atoi(argv[++i]);
        else if (strcmp(argv[i], "--shot") == 0 && i + 1 < argc)
            shot = argv[++i];
        else
            root = argv[i];
    }

    if (!ezPlatformInit(640, 480, 0)) {
        fprintf(stderr, "ez2gfxdemo: platform init failed\n");
        return 1;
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

        tex = ezTextureLoad("System\\ModeSelect\\0_black.abm");
        printf("texture: %s (an .abm is an obfuscated RGB555 BMP - a decoder"
               " is still owed)\n", tex ? "loaded" : "NOT loaded");
    }

    while (frames < 0 || n < frames) {
        float t = (float)ezTimeMs() * 0.001f;
        int fade;

        if (!ezPlatformPump())
            break;

        ezBeginFrame();

        /* ezFillRect: the operator pages' caption bar. Integer, unblended,
         * straight into the back buffer (m40a6a0 @0x40a6a0). */
        ezSetBlend(2, 1);                       /* ONE / ZERO - opaque */
        ezFillRect(0, 0, 0, 64, 0xff202840);    /* w = 0 means full width */
        ezFillRect(40, 96, 240, 120, 0xff803020);

        /* ezDrawRect: absolute edges, blended (drawRect @0x40a4c0). */
        ezSetBlend(5, 6);                       /* SRCALPHA / INVSRCALPHA */
        ezDrawRect(300.0f, 96.0f, 600.0f, 216.0f, 0x8020c040);
        ezDrawRect(340.0f + 40.0f * t, 136.0f, 500.0f, 176.0f, 0xa0ffc020);

        /* ezDrawTex: a real asset if we have one. */
        if (tex) {
            ezSetCombiner(0);
            ezBindTexture(0, tex);
            ezDrawTex(tex, 40.0f, 260.0f, 0.0f, 0.0f, 0xffffffff);
        }

        ezDrawText(48, 24, "EZ2AC port - platform seam smoke test", 0xffffffff);
        ezDrawText(48, 40, "fillRect / drawRect / drawTex / text", 0xffc0c0c0);

        /* setFade @0x40b080: ZERO/SRCALPHA plus a screen-covering quad. This
         * is the whole reason the seam needs a blend pair rather than a
         * SDL_BlendMode enum. */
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
