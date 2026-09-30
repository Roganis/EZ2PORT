/* A picture made a game texture (EZ2EDIT-ROADMAP.md step 3).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * tools/ez2edit/core/picture.c, with no game data: a picture whose alpha
 * varies is written 32-bit and reads back exactly; an opaque one is written
 * 24-bit (the tree's own depth); the three fits give the size asked for -
 * contain transparent at its border, cover filled edge to edge, stretch the
 * picture's corners on the size's corners; and, when the build has ffmpeg,
 * a PNG (ez2_image_write_png's) reads back as the picture it was.
 */
#include "../tools/ez2edit/core/picture.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static ez2_image make(int w, int h, int varying)
{
    ez2_image im;
    int i;

    memset(&im, 0, sizeof im);
    im.width = w;
    im.height = h;
    im.rgba = (unsigned char *)malloc((size_t)w * h * 4);
    for (i = 0; i < w * h; i++) {
        im.rgba[i * 4 + 0] = (unsigned char)(i * 7);
        im.rgba[i * 4 + 1] = (unsigned char)(200 - i);
        im.rgba[i * 4 + 2] = (unsigned char)(i * 3 + 20);
        im.rgba[i * 4 + 3] = varying ? (unsigned char)(i * 11 + 5) : 255;
    }
    return im;
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    char path[1100], err[512];
    ez2_image a = make(13, 9, 1), b = make(13, 9, 0), back, fit;
    int bits;

    snprintf(path, sizeof path, "%s/test_picture_a.abm", dir);
    bits = ez2_picture_write_abm(&a, path);
    check(bits == 32, "a varying alpha is written 32-bit");
    check(ez2_picture_load(path, &back, err, sizeof err) && back.width == 13 && back.height == 9 &&
          !memcmp(back.rgba, a.rgba, 13 * 9 * 4) && back.has_alpha,
          "and reads back exactly, alpha and all");
    ez2_image_free(&back);
    remove(path);

    snprintf(path, sizeof path, "%s/test_picture_b.abm", dir);
    bits = ez2_picture_write_abm(&b, path);
    check(bits == 24, "an opaque picture is written 24-bit");
    remove(path);

    check(ez2_picture_fit(&b, 26, 9, EZ2_FIT_CONTAIN, &fit) && fit.width == 26 && fit.height == 9,
          "contain gives the size asked for");
    check(fit.rgba[3] == 0 && fit.rgba[(13) * 4 + 3] == 255,
          "contain: transparent at the border, the picture in the middle");
    ez2_image_free(&fit);
    check(ez2_picture_fit(&b, 26, 9, EZ2_FIT_COVER, &fit) && !ez2_picture_alpha_varies(&fit) &&
          fit.rgba[3] == 255, "cover: filled edge to edge");
    ez2_image_free(&fit);
    check(ez2_picture_fit(&b, 26, 18, EZ2_FIT_STRETCH, &fit) && fit.width == 26 && fit.height == 18 &&
          fit.rgba[0] == b.rgba[0] && fit.rgba[1] == b.rgba[1],
          "stretch: the picture's corner on the size's corner");
    ez2_image_free(&fit);

    snprintf(path, sizeof path, "%s/test_picture_c.png", dir);
    if (ez2_image_write_png(&a, path)) {
        if (ez2_picture_load(path, &back, err, sizeof err)) {
            check(back.width == 13 && back.height == 9 && !memcmp(back.rgba, a.rgba, 13 * 9 * 4),
                  "a PNG reads back through ffmpeg as the picture it was");
            ez2_image_free(&back);
        } else {
            printf("note: %s\n", err);  /* a build without ffmpeg reads .abm / .dds only */
        }
        remove(path);
    }
    ez2_image_free(&a);
    ez2_image_free(&b);
    printf(failures ? "\nFAILED (%d)\n" : "\nPASSED\n", failures);
    return failures ? 1 : 0;
}
