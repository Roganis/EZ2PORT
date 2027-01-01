/* What a font lacks, taken from the system's others (ez2/ttf.c).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * test_ttf [OUT.ppm [FONT]]: also a picture of the names, for the eye. */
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
    enum { W = 900, H = 60 };
    static const char *const kName[] = {
        "\xe5\xbd\xbc\xe5\xb2\xb8\xe5\xb8\xb0\xe8\x88\xaa-idling mix-",             /* the owner's cabinet: a box for the third */
        "\xe5\xa4\xa9\xe4\xbd\xbf\xe3\x81\x9f\xe3\x81\xa1\xe3\x81\xae\xe3\x83\xac\xe3\x82\xaf\xe3\x82\xa4\xe3\x82\xa8\xe3\x83\xa0",
        "\xec\x86\x8d\xec\x82\xad\xec\x97\xac\xec\xa4\x98 Love",
        "A\xe2\x99\xa5" "B \xe2\x98\x86 \xe2\x86\x92 \xce\xbb \xe2\x88\x9e",
        "\xe5\xb8\xb0 \xec\x86\x8d \xe8\xbf\x99",                                   /* three scripts at once */
    };
    static const char kNone[] = "a\xf4\x8f\xbf\xbd" "b";                            /* U+10FFFD: nobody's */
    static unsigned char a[W * H * 3], b[W * H * 3];
    const char *roboto = EZ2_SOURCE_DIR "/third_party/fonts/Roboto-Bold.ttf";
    char cjk[1024];
    int i, some = 0;

    if (argc > 2)
        roboto = argv[2];
    check(ez2_ttf_missing(roboto, "Plain Name 123") == 0, "a plain name lacks nothing");
    check(ez2_ttf_missing(roboto, kNone) == 1, "what no font has is counted");
    check(draw(roboto, kNone, a, W, H) && draw(roboto, "a?b", b, W, H) && memcmp(a, b, sizeof a) == 0,
          "and is a question mark, not a box");
    check(draw(roboto, "a\xef\xb8\x8f\xe2\x80\x8b" "b", a, W, H) && draw(roboto, "ab", b, W, H) && memcmp(a, b, sizeof a) == 0,
          "a joiner or a variation selector is nothing at all");
    check(ez2_ttf_width(roboto, "a\xef\xb8\x8f" "b", 20.0f) == ez2_ttf_width(roboto, "ab", 20.0f), "nor has it a width");
    check(ez2_ttf_missing("/no/such/font", "a") == -1, "no font, no answer");

    for (i = 0; i < 5; i++) {
        const int n = ez2_ttf_missing(roboto, kName[i]);

        printf("name %d: %d missing\n", i, n);
        some += n == 0;
    }
    if (ez2_ttf_find_cjk(cjk, sizeof cjk, 1) && (strstr(cjk, "CJK") || strstr(cjk, "malgun"))) {
        printf("this machine's: %s\n", cjk);
        check(some == 5, "this machine has fonts for every one of them");
        check(draw(roboto, kName[0], a, W, H) && draw(cjk, kName[0], b, W, H), "both draw");
        for (i = 0; i < 5; i++)
            check(ez2_ttf_missing(cjk, kName[i]) == 0, "nothing missing from a name the cabinet's font is asked for");
    }
    if (argc > 1) {
        FILE *f = fopen(argv[1], "wb");

        if (f) {
            fprintf(f, "P6\n%d %d\n255\n", W, H * 10);
            for (i = 0; i < 10; i++) {
                draw(i < 5 ? roboto : cjk, kName[i % 5], a, W, H);
                fwrite(a, 1, sizeof a, f);
            }
            fclose(f);
        }
    }
    printf(g_fail ? "%d FAILED\n" : "all good\n", g_fail);
    return g_fail != 0;
}
