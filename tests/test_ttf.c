/* The port's own fonts, and what one lacks taken from the others (ez2/ttf.c).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * test_ttf [OUT.ppm [DIR]]: also a picture of the names, the same on every system. DIR has
 * the port's fonts/. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../ez2/ttf.h"

static int g_fail;

static void check(int ok, const char *what)
{
    printf("%s: %s\n", ok ? "ok" : "FAIL", what);
    g_fail += !ok;
}

static int draw(const char *font, const char *text, unsigned char *rgb, int w, int h)
{
    memset(rgb, 0, (size_t)w * (size_t)h * 3);
    return ez2_ttf_render_box(font, text, rgb, w, h, w - 8, h * 3 / 4, (float)h * 0.4f, 0, w - 16);
}

int main(int argc, char **argv)
{
    enum { W = 900, H = 60, NAMES = 6 };
    static const char *const kName[] = {
        "\xe5\xbd\xbc\xe5\xb2\xb8\xe5\xb8\xb0\xe8\x88\xaa-idling mix-",             /* the owner's cabinet: a box for the third */
        "\xe5\xa4\xa9\xe4\xbd\xbf\xe3\x81\x9f\xe3\x81\xa1\xe3\x81\xae\xe3\x83\xac\xe3\x82\xaf\xe3\x82\xa4\xe3\x82\xa8\xe3\x83\xa0",
        "\xec\x86\x8d\xec\x82\xad\xec\x97\xac\xec\xa4\x98 Love",
        "A\xe2\x99\xa5" "B \xe2\x98\x86 \xe2\x86\x92 \xce\xbb \xe2\x88\x9e",
        "\xe5\xb8\xb0 \xec\x86\x8d \xe8\xbf\x99",                                   /* three scripts at once */
        "\xe2\x9d\xa4 \xe2\x9c\xa6 \xe2\x98\xba \xe2\x9a\xa1 \xe2\x99\xaa",                       /* signs */
    };
    static const char kNone[] = "a\xf4\x8f\xbf\xbd" "b";                            /* U+10FFFD: nobody's */
    static unsigned char a[W * H * 3], b[W * H * 3];
    char roboto[1024], cjk[1024], light[1024];
    int i;

    ez2_ttf_set_dir(argc > 2 ? argv[2] : EZ2_SOURCE_DIR "/tests");
    check(ez2_ttf_find(roboto, sizeof roboto), "a font for Latin");
    check(ez2_ttf_missing(roboto, "Plain Name 123") == 0, "a plain name lacks nothing");
    check(ez2_ttf_missing(roboto, kNone) == 1, "what no font has is counted");
    check(draw(roboto, kNone, a, W, H) && draw(roboto, "a?b", b, W, H) && memcmp(a, b, sizeof a) == 0,
          "and is a question mark, not a box");
    check(draw(roboto, "a\xef\xb8\x8f\xe2\x80\x8b" "b", a, W, H) && draw(roboto, "ab", b, W, H) && memcmp(a, b, sizeof a) == 0,
          "a joiner or a variation selector is nothing at all");
    check(ez2_ttf_width(roboto, "a\xef\xb8\x8f" "b", 20.0f) == ez2_ttf_width(roboto, "ab", 20.0f), "nor has it a width");
    check(ez2_ttf_missing("/no/such/font", "a") == -1, "no font, no answer");

    check(ez2_ttf_find_cjk(cjk, sizeof cjk, 1) && strstr(cjk, "fonts/NotoSansCJK-Bold.ttc") &&
          strncmp(cjk, "/usr", 4) != 0, "the one for Japanese is the port's own");
    check(ez2_ttf_find_cjk(light, sizeof light, 0) && strstr(light, "fonts/NotoSansCJK-Regular.ttc") &&
          strncmp(light, "/usr", 4) != 0, "and so is the light one");
    for (i = 0; i < NAMES; i++)
        check(ez2_ttf_missing(roboto, kName[i]) == 0 && ez2_ttf_missing(cjk, kName[i]) == 0 &&
              ez2_ttf_missing(light, kName[i]) == 0, "a name has all its characters");
    for (i = 0; i < 4; i++) {
        char face[1100];

        snprintf(face, sizeof face, "%s#%d", cjk, i);
        draw(face, "\xe7\x9b\xb4\xe9\xaa\xa8", i ? b : a, W, H);
        if (i == 2)
            check(memcmp(a, b, sizeof a) != 0, "Chinese has its own form of a character Japanese has too");
    }
    if (argc > 1) {
        FILE *f = fopen(argv[1], "wb");

        if (f) {
            fprintf(f, "P6\n%d %d\n255\n", W, H * NAMES * 2);
            for (i = 0; i < NAMES * 2; i++) {
                draw(i < NAMES ? roboto : cjk, kName[i % NAMES], a, W, H);
                fwrite(a, 1, sizeof a, f);
            }
            fclose(f);
        }
    }
    printf(g_fail ? "%d FAILED\n" : "all good\n", g_fail);
    return g_fail != 0;
}
