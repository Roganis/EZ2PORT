/* The native-text manifest: parsing, lookup, rendering at scale, the mask
 * twin, the language override (textspec.h).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "../ez2/textspec.h"
#include "../ez2/ttf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <direct.h>
#define EZ2_TEST_MKDIR(p) _mkdir(p)
#else
#define EZ2_TEST_MKDIR(p) mkdir(p, 0755)
#endif

static int fails;
static void check(int ok, const char *what)
{
    printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) fails++;
}

static void put(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (f) { fputs(text, f); fclose(f); }
}

/* the ink's bounding box and its brightest colour */
static void ink(const unsigned char *rgba, int w, int h, int mask,
                int *x0, int *y0, int *x1, int *y1, unsigned char *bright)
{
    int x, y;
    *x0 = w; *y0 = h; *x1 = -1; *y1 = -1;
    bright[0] = bright[1] = bright[2] = 0;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            const unsigned char *p = rgba + ((size_t)y * w + x) * 4;
            int is_ink = mask ? (p[0] != 255) : (p[3] != 0);
            if (!is_ink) continue;
            if (x < *x0) *x0 = x;
            if (x > *x1) *x1 = x;
            if (y < *y0) *y0 = y;
            if (y > *y1) *y1 = y;
            if (!mask && (int)p[0] + p[1] + p[2] > (int)bright[0] + bright[1] + bright[2])
                memcpy(bright, p, 3);
        }
}

int main(void)
{
    char dir[600], path[800], manifest[2048];
    const char *tmp = getenv("TMPDIR");
    unsigned char *px, bright[3];
    int w, h, lw, lh, x0, y0, x1, y1, n;

    snprintf(dir, sizeof dir, "%s/ez2_textspec_test", tmp ? tmp : "/tmp");
    EZ2_TEST_MKDIR(dir);
    ez2_ttf_set_dir(EZ2_SOURCE_DIR "/tests");            /* ../third_party/fonts */

    snprintf(manifest, sizeof manifest,
             "[fonts]\nbold = %s/third_party/fonts/Roboto-Bold.ttf\n"
             "light = %s/third_party/fonts/FiraSans-Light.ttf\n\n"
             "; a plate with a mask twin\n"
             "[system\\Demo\\plate.bmp]\nsize = 128,16\n"
             "mask = system/Demo/plate_mask.abm\n"
             "line = demo.hello | 64,13,10 | bold | ff8000 | center | 0\n\n"
             "[system/demo/broken.abm]\nline = demo.hello | 1,1,1 | bold | ffffff | left\n\n"
             "; art with words: the pack's copy still holds them\n"
             "[system/Demo/boxed.abm]\nsize = 64,16\nbase = pack\nbox = 8,2,23,13 | 204060 | 4\n"
             "line = \"I\" | 50,13,10 | bold | ffffff | left\n\n"
             "[system/Demo/lifted.abm]\nsize = 64,16\nclean = 4,2,40,12\n"
             "base = pack+clean\nmask = system/Demo/lifted_m.abm\n"
             "line = demo.hello | 6,12,8 | bold | ffffff | left | 34\n\n"
             "; white ink in a red halo\n"
             "[system/Demo/glow.abm]\nsize = 64,16\n"
             "mask = system/Demo/glow_m.abm\nshadow = 2\n"
             "line = demo.hello | 32,12,8 | bold | ffffff/ff0000 | center | 0\n",
             EZ2_SOURCE_DIR, EZ2_SOURCE_DIR);
    snprintf(path, sizeof path, "%s/manifest.ini", dir);   put(path, manifest);
    snprintf(path, sizeof path, "%s/strings.ini", dir);    put(path, "demo.hello = HELLO\n");
    snprintf(path, sizeof path, "%s/strings.xx.ini", dir); put(path, "demo.hello = II\n");

    check(ez2_textspec_count() == 0 && !ez2_textspec_has("system/Demo/plate.abm"),
          "inert before load");
    n = ez2_textspec_load(dir, 0);
    check(n == 7, "load: the plates and their mask twins (the sizeless entry dropped)");
    check(ez2_textspec_over_base("system/Demo/lifted.abm") &&
          ez2_textspec_clean_pack("system/Demo/lifted.abm") &&
          ez2_textspec_clean_pack("system/Demo/lifted_m.abm"),
          "base = pack+clean: over the art, and the pack copy is cleaned too, twin included");
    check(!ez2_textspec_clean_pack("system/Demo/plate.bmp"), "a plain plate cleans no pack copy");
    {
        /* an icon's shadow right beside the words: the mask's ground is white,
         * and that is what the words leave (a black box behind the hint) */
        static unsigned char m[64 * 16 * 4];
        int i, white = 1;

        memset(m, 255, sizeof m);
        for (i = 0; i < 64 * 16; i++)
            if (i % 64 < 4 || (i % 64 > 8 && i % 64 < 30)) m[i * 4] = m[i * 4 + 1] = m[i * 4 + 2] = 0;
        ez2_textspec_clean("system/Demo/lifted_m.abm", m, 64, 16, 64, 16);
        for (i = 4; i <= 40; i++)
            white &= m[(7 * 64 + i) * 4] == 255;
        check(white && !m[(7 * 64 + 2) * 4], "a mask cleaned beside an icon is white, and the icon stays");
    }
    {
        /* a DARK mask twin carries no words: the words would be a shadow the
         * game never drew (the V-ranking name panel, TEXT.md section 9) */
        unsigned char *base = (unsigned char *)malloc(64 * 16 * 4), *over;
        int k, any = 0;
        for (k = 0; k < 64 * 16; k++) { base[k * 4] = base[k * 4 + 1] = base[k * 4 + 2] = 60; base[k * 4 + 3] = 255; }
        over = ez2_textspec_render_over("system/Demo/lifted_m.abm", base, 64, 16, 64, 16);
        if (over) { for (k = 0; k < 64 * 16 * 4; k++) if (over[k] != base[k]) any = 1; free(over); }
        check(over && !any, "a dark mask twin stays its cleaned base - no words cut into it");
        for (k = 0; k < 64 * 16; k++) base[k * 4] = base[k * 4 + 1] = base[k * 4 + 2] = 255;
        over = ez2_textspec_render_over("system/Demo/lifted_m.abm", base, 64, 16, 64, 16);
        any = 0;
        if (over) { for (k = 0; k < 64 * 16 * 4; k++) if (over[k] != base[k]) any = 1; free(over); }
        check(over && any, "a white mask twin takes the words as a darken");
        free(base);
    }
    {
        unsigned char *base = (unsigned char *)calloc(128 * 32, 4), *over;
#define AT(x, y) (over + ((size_t)(y) * 128 + (size_t)(x)) * 4)
        over = ez2_textspec_render_over("system/Demo/boxed.abm", base, 128, 32, 64, 16);
        check(over && AT(30, 14)[0] == 0x20 && AT(30, 14)[1] == 0x40 && AT(30, 14)[2] == 0x60 && AT(30, 14)[3] == 255,
              "box: its colour, at the art's scale");
        check(over && AT(16, 4)[3] == 0 && AT(47, 27)[3] == 0 && AT(16, 14)[3] == 255 && AT(47, 14)[3] == 255,
              "box: round corners, both edges in");
        check(over && AT(15, 14)[3] == 0 && AT(48, 14)[3] == 0, "box: nothing past it");
#undef AT
        free(over);
        free(base);
    }
    check(ez2_textspec_has("system/Demo/plate.abm"), "has: the manifest's path");
    check(ez2_textspec_has("SYSTEM\\demo\\PLATE.BMP"), "has: any case, either slash, .bmp");
    check(ez2_textspec_has("system/Demo/plate_mask.abm"), "has: the mask twin");
    check(!ez2_textspec_has("system/demo/broken.abm"), "has: not the entry without a size");
    check(ez2_textspec_string("demo.hello") && strcmp(ez2_textspec_string("demo.hello"), "HELLO") == 0,
          "string: the original");

    px = ez2_textspec_render("system/Demo/plate.abm", 1, &w, &h, &lw, &lh);
    check(px != 0 && w == 128 && h == 16 && lw == 128 && lh == 16, "render x1: the tile");
    if (px) {
        ink(px, w, h, 0, &x0, &y0, &x1, &y1, bright);
        check(x1 > x0 && y1 > y0, "render x1: there is ink");
        check(x0 > 20 && x1 < 108 && (x0 + x1) / 2 > 56 && (x0 + x1) / 2 < 72,
              "render x1: centred on column 64");
        check(y1 == 13 && y0 >= 2 && y0 <= 4, "render x1: capitals ten tall on the baseline row 13");
        check(bright[0] > 200 && bright[1] > 100 && bright[1] < 160 && bright[2] < 40,
              "render x1: the colour is the entry's orange");
        free(px);
    }
    px = ez2_textspec_render("system/Demo/plate.abm", 3, &w, &h, &lw, &lh);
    check(px != 0 && w == 384 && h == 48 && lw == 128 && lh == 16, "render x3: three times the tile, same logical size");
    if (px) {
        ink(px, w, h, 0, &x0, &y0, &x1, &y1, bright);
        check(y1 == 39 && (x0 + x1) / 2 > 180 && (x0 + x1) / 2 < 204, "render x3: geometry scaled with it");
        free(px);
    }
    px = ez2_textspec_render("system/Demo/plate_mask.abm", 1, &w, &h, &lw, &lh);
    check(px != 0 && w == 128 && h == 16, "mask: rendered from the plate's lines");
    if (px) {
        ink(px, w, h, 1, &x0, &y0, &x1, &y1, bright);
        check(px[0] == 255 && px[1] == 255 && px[2] == 255 && px[3] == 255, "mask: white outside the text");
        check(x1 > x0 && y1 == 13, "mask: black where the text is, same rows");
        free(px);
    }
    /* `shadow = 2`: the twin is dark past the letters' edge, and only near it */
    px = ez2_textspec_render("system/Demo/glow_m.abm", 1, &w, &h, &lw, &lh);
    if (px) {
        int grey = 0, k;

        for (k = 0; k < w * h; k++)
            grey += px[k * 4] > 20 && px[k * 4] < 235;
        ink(px, w, h, 1, &x0, &y0, &x1, &y1, bright);
        check(y1 >= 13 && y1 <= 15 && grey > 20 && px[0] == 255, "mask: a soft shadow round the words");
        free(px);
    } else
        check(0, "mask: a soft shadow round the words");
    check(ez2_textspec_render("system/nothing.abm", 1, &w, &h, &lw, &lh) == 0, "render: no entry, no pixels");
    px = ez2_textspec_render("system/Demo/glow.abm", 2, &w, &h, &lw, &lh);
    check(px != 0 && w == 128, "glow: rendered at scale 2");
    if (px) {
        /* the letters are white; just outside them the halo is red and
         * nothing else is - so somewhere a pixel is red with little green */
        int k, red = 0, white = 0;
        for (k = 0; k < w * h; k++) {
            if (px[k * 4] > 200 && px[k * 4 + 1] > 200) white++;
            else if (px[k * 4] > 100 && px[k * 4 + 1] < 40) red++;
        }
        check(white > 0 && red > 0, "glow: white ink with red round it");
        free(px);
    }
    /* the alpha render (a scene's): the halo fades out in alpha, never into
     * an opaque dark pixel, and the letters stay solid white */
    px = ez2_textspec_render_alpha("system/Demo/glow.abm", 2, &w, &h, &lw, &lh);
    check(px != 0 && w == 128, "glow alpha: rendered at scale 2");
    if (px) {
        int k, faint = 0, dark = 0, white = 0;
        for (k = 0; k < w * h; k++) {
            const unsigned char *o = px + k * 4;
            if (o[3] > 0 && o[3] < 128) faint++;
            if (o[3] > 0 && o[0] < 60 && o[1] < 60 && o[2] < 60) dark++;
            if (o[3] == 255 && o[0] > 200 && o[1] > 200 && o[2] > 200) white++;
        }
        check(faint > 0 && dark == 0 && white > 0,
              "glow alpha: the halo fades in alpha, no black, the ink solid");
        free(px);
    }

    /* A THEME'S COPY restyles a plate the default has, never its words. */
    {
        int refused = 0, applied;

        snprintf(path, sizeof path, "%s/theme_manifest.ini", dir);
        put(path, "[system/Demo/plate.bmp]\n"
                  "line = demo.hello | 4,13,10 | light | 00ff00 | left | 0\n"
                  "line = demo.other | 4,13,10 | light | 00ff00 | left | 0\n"
                  "size = 1,1\nmask = system/Demo/x.abm\n\n"
                  "[system/Demo/new.abm]\nline = demo.hello | 1,13,10 | bold | ffffff | left\n\n"
                  "[fonts]\nnosuch = x.ttf\n");
        applied = ez2_textspec_overlay(path, &refused);
        check(applied == 1 && refused == 5, "theme overlay: one restyle, five refusals");
        check(!ez2_textspec_has("system/Demo/new.abm"), "theme overlay: a new plate is not added");
        px = ez2_textspec_render("system/Demo/plate.abm", 1, &w, &h, &lw, &lh);
        check(px != 0 && w == 128 && h == 16, "theme overlay: the tile keeps its size");
        if (px) {
            ink(px, w, h, 0, &x0, &y0, &x1, &y1, bright);
            check(x0 < 12 && bright[1] > 200 && bright[0] < 40,
                  "theme overlay: left-aligned at x 4, green, the same words");
            free(px);
        }
        check(ez2_textspec_overlay("/nonexistent/manifest.ini", &refused) == 0,
              "theme overlay: no file, nothing applied");
    }

    n = ez2_textspec_load(dir, "xx");
    check(n == 7 && strcmp(ez2_textspec_string("demo.hello"), "II") == 0, "language: strings.xx.ini overrides");
    n = ez2_textspec_load(dir, "zz");
    check(n == 7 && strcmp(ez2_textspec_string("demo.hello"), "HELLO") == 0, "language: a missing file leaves the originals");
    /* an added song's title (ez2_textspec_song) */
    check(ez2_textspec_song("mysong", "My Song", 0) == 1 &&
          strcmp(ez2_textspec_words("system\\SongName\\MySong.bmp"), "My Song") == 0,
          "song: a title becomes a plate");
    px = ez2_textspec_render("system/songname/mysong.abm", 2, &w, &h, &lw, &lh);
    check(px != 0 && lw == 256 && lh == 32 && w == 512, "song: drawn at the window's scale");
    free(px);
    {
        unsigned g = ez2_textspec_generation();

        check(ez2_textspec_song("mysong", "My Song", 0) == 1 && ez2_textspec_generation() == g &&
              ez2_textspec_song("mysong", "Your Song", 0) == 1 && ez2_textspec_generation() != g &&
              strcmp(ez2_textspec_words("system/songname/mysong.abm"), "Your Song") == 0,
              "song: the same again is nothing, a new title takes its place");
    }
    {
        /* the lower rows, where a title alone has nothing */
        unsigned char *one = ez2_textspec_render("system/songname/mysong.abm", 1, &w, &h, &lw, &lh), *two;
        unsigned g = ez2_textspec_generation();
        int k, low1 = 0, low2 = 0;

        check(ez2_textspec_song("mysong", "Your Song", "An Artist") == 1 && ez2_textspec_generation() != g,
              "song: an artist is given to one that had none");
        g = ez2_textspec_generation();
        check(ez2_textspec_song("mysong", "Your Song", "An Artist") == 1 && ez2_textspec_generation() == g &&
              strstr(ez2_textspec_words("system/songname/mysong.abm"), "Your Song") != 0,
              "song: ...once, and the title is still the title");
        two = ez2_textspec_render("system/songname/mysong.abm", 1, &w, &h, &lw, &lh);
        for (k = 25 * 256; one && two && k < 27 * 256; k++) {
            low1 += one[k * 4 + 3] > 64;
            low2 += two[k * 4 + 3] > 64;
        }
        check(low2 > low1 + 10, "song: the artist is a smaller line under the title");
        free(one);
        free(two);
        check(ez2_textspec_song("mysong", "Your Song", "") == 1, "song: and it can go again");
    }
    check(!ez2_textspec_song("other", "", 0) && !ez2_textspec_has("system/songname/other.abm"),
          "song: no title, no plate");
    /* an added bank's tab (ez2_textspec_bank) */
    check(ez2_textspec_bank("system/x/bank_01.abm", "CONV", 128, 62, 35) == 1 &&
          strcmp(ez2_textspec_words("System\\X\\bank_01.bmp"), "CONV") == 0, "bank: a name becomes a plate");
    px = ez2_textspec_render("system/x/bank_01.abm", 4, &w, &h, &lw, &lh);
    check(px != 0 && lw == 128 && lh == 16 && w == 512, "bank: drawn at the window's scale");
    free(px);
    check(ez2_textspec_bank("system/x/bank_01.abm", "MINE", 200, 100, 180) == 1 &&
          strcmp(ez2_textspec_words("system/x/bank_01.abm"), "MINE") == 0, "bank: a new name takes its place");
    ez2_textspec_unload();
    check(!ez2_textspec_song("mysong", "My Song", 0), "song: nothing without a manifest");
    check(ez2_textspec_count() == 0 && ez2_textspec_string("demo.hello") == 0, "unload");
    check(ez2_textspec_load("/nonexistent/dir", 0) == 0, "load: no manifest, inert");

    printf("%s\n", fails ? "FAILED" : "all passed");
    return fails ? 1 : 0;
}
