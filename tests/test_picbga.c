/* The picture background's file and clock (ez2/picbga.h).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "../ez2/picbga.h"

#include <stdio.h>
#include <string.h>

static int fails;
static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "ok:  " : "FAIL:", what);
    fails += !ok;
}

/* the picture a track shows at a time, by its number; 0 = none */
static int shown(const ez2_picbga *p, int track, double at)
{
    int e = ez2_picbga_at(p, track, at);
    return e < 0 || p->ev[track][e].pic < 0 ? 0 : p->pic[p->ev[track][e].pic].id;
}

int main(void)
{
    static const char text[] =
        "# a comment\r\n"
        "picture 1 ez2bga0001.png\r\n"
        "picture 2 with a space.bmp\n"
        "picture 3 clip.WMV\n"
        "\n"
        "base 2000 2\n"                 /* out of order on purpose */
        "base 1000 1\n"
        "base 3000 9\n"                 /* no such picture: goes away */
        "base 4000 1\n"
        "base 4000 3\n"                 /* two at one time: the later line */
        "layer 1500 2\n"
        "layer 1600 0\n"
        "miss 0 3\n"
        "sparkle 5 5\n"                 /* a word of a later version */
        "base oops\n"
        "base 5000 1";                  /* no newline at the end */
    ez2_picbga p;
    char many[4096];
    size_t n = 0;
    int i, ok;

    check(ez2_picbga_parse(text, sizeof text - 1, &p) == 1, "the file parses");
    check(p.npic == 3 && strcmp(p.pic[0].file, "ez2bga0001.png") == 0 &&
          strcmp(p.pic[1].file, "with a space.bmp") == 0, "  its three files, a CR and a space survived");
    check(shown(&p, EZ2_PICBGA_BASE, 0.5) == 0, "  nothing before the first change");
    check(shown(&p, EZ2_PICBGA_BASE, 1.0) == 1 && shown(&p, EZ2_PICBGA_BASE, 1.999) == 1 &&
          shown(&p, EZ2_PICBGA_BASE, 2.0) == 2, "  each from its own time on");
    check(shown(&p, EZ2_PICBGA_BASE, 3.5) == 0, "  a number with no file shows nothing");
    check(shown(&p, EZ2_PICBGA_BASE, 4.5) == 3, "  the later of two at one time");
    check(shown(&p, EZ2_PICBGA_BASE, 99.0) == 1, "  the last one stays, and the last line counted");
    check(shown(&p, EZ2_PICBGA_LAYER, 1.55) == 2 && shown(&p, EZ2_PICBGA_LAYER, 1.7) == 0,
          "  the layer comes and goes by itself");
    check(shown(&p, EZ2_PICBGA_MISS, 0.0) == 3, "  the miss picture");
    ez2_picbga_free(&p);
    check(p.npic == 0 && ez2_picbga_at(&p, 0, 1.0) == -1, "freed, it is empty");

    check(!ez2_picbga_parse("base 0 1\n", 9, &p) && !ez2_picbga_parse("", 0, &p) &&
          !ez2_picbga_parse(0, 0, &p), "a file that shows nothing is refused");
    n += (size_t)snprintf(many, sizeof many, "picture 7 a.png\n");
    for (i = 0; i < 200; i++)
        n += (size_t)snprintf(many + n, sizeof many - n, "base %d 7\n", i * 10);
    ok = ez2_picbga_parse(many, n, &p) && p.nev[0] == 200;
    for (i = 0; ok && i < 200; i++)
        ok = ez2_picbga_at(&p, 0, i * 0.01 + 0.005) == i;
    check(ok, "two hundred changes, each found at its time");
    ez2_picbga_free(&p);
    check(ez2_picbga_is_movie("a.b.MP4") && !ez2_picbga_is_movie("mp4") &&
          ez2_picbga_is_picture("x.Bmp") && !ez2_picbga_is_picture("x.txt") &&
          !ez2_picbga_is_picture(0), "kinds by the name's end");
    printf("%s\n", fails ? "FAILED" : "PASSED");
    return fails ? 1 : 0;
}
