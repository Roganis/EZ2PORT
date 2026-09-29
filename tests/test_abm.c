/* Tests for the .abm decoder.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Self-contained: every .abm here is BUILT by this file, so no game data is
 * needed and none is committed. The cases are not invented, though - each one
 * is a variant that actually occurs in the game's ~62,000 assets, and the
 * counts in the comments are what a sweep of the real tree reports. They are
 * here so a regression cannot quietly reintroduce a rejection that took a
 * full-tree sweep to find in the first place.
 */
#include "../ez2/abm.h"
#include "../ez2/file.h"

#include <dirent.h>
#include <stdio.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <process.h>
#define getpid_or_zero() _getpid()
#else
#include <unistd.h>
#define getpid_or_zero() getpid()
#endif

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

/* ---- building synthetic .abm files -------------------------------------- */

/* Final EX masks - the ones our target game uses. */
#define XOR_OFF   0x109Au
#define XOR_W     0xCFA1u
#define XOR_H     0x51AEu
#define XOR_BPP   0xB18Fu

static void put32(unsigned char *p, unsigned int v)
{
    p[0] = (unsigned char)v;         p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24);
}

/* Build an .abm: 0x36-byte header, `pal_bytes` of palette, then `body`.
 * `declared_bpp` is what the header claims, which is not always the truth -
 * see the size-derived-depth case below. Caller frees. */
static unsigned char *build(int w, int h, int declared_bpp, unsigned pal_bytes,
                            const unsigned char *palette,
                            const unsigned char *body, size_t body_len,
                            size_t *out_len)
{
    size_t off = 0x36 + pal_bytes;
    size_t n = off + body_len;
    unsigned char *d = (unsigned char *)calloc(1, n);

    if (!d)
        return 0;
    d[0] = 'A'; d[1] = 'W';
    put32(d + 0x0a, (unsigned)off ^ XOR_OFF);
    put32(d + 0x0e, 40);                       /* biSize */
    put32(d + 0x12, (unsigned)w ^ XOR_W);
    put32(d + 0x16, (unsigned)h ^ XOR_H);
    d[0x1a] = 1;                               /* biPlanes */
    put32(d + 0x1c, (unsigned)declared_bpp ^ XOR_BPP);
    if (pal_bytes && palette)
        memcpy(d + 0x36, palette, pal_bytes);
    if (body_len && body)
        memcpy(d + off, body, body_len);
    *out_len = n;
    return d;
}

/* BMP rows run bottom-up, so row 0 of the image is the LAST row of the body. */
static const unsigned char *pixel(const ez2_image *img, int x, int y)
{
    return img->rgba + ((size_t)y * (size_t)img->width + (size_t)x) * 4;
}

static int rgb_is(const unsigned char *p, int r, int g, int b)
{
    return p[0] == r && p[1] == g && p[2] == b;
}

/* ---- cases -------------------------------------------------------------- */

/* 24-bit, the commonest kind by far (25,676 in system/ alone). */
static void test_24bit(void)
{
    /* 2x2, stored bottom-up BGR, rows padded to 4 bytes (2*3=6 -> 8). */
    unsigned char body[16];
    unsigned char *d;
    size_t n;
    ez2_image img;

    memset(body, 0, sizeof body);
    /* bottom row (image y=1): red, green */
    body[0] = 0x00; body[1] = 0x00; body[2] = 0xff;
    body[3] = 0x00; body[4] = 0xff; body[5] = 0x00;
    /* top row (image y=0): blue, white */
    body[8]  = 0xff; body[9]  = 0x00; body[10] = 0x00;
    body[11] = 0xff; body[12] = 0xff; body[13] = 0xff;

    d = build(2, 2, 24, 0, 0, body, sizeof body, &n);
    check(d && ez2_abm_decode(d, n, &img) == EZ2_ABM_OK, "24-bit decodes");
    if (d && img.rgba) {
        check(img.width == 2 && img.height == 2, "24-bit dimensions");
        check(img.bpp == 24 && img.version == 6, "24-bit depth and version");
        check(rgb_is(pixel(&img, 0, 0), 0, 0, 255), "24-bit top-left is blue");
        check(rgb_is(pixel(&img, 1, 0), 255, 255, 255), "24-bit top-right is white");
        check(rgb_is(pixel(&img, 0, 1), 255, 0, 0), "24-bit bottom-left is red");
        check(rgb_is(pixel(&img, 1, 1), 0, 255, 0), "24-bit bottom-right is green");
        ez2_image_free(&img);
    }
    free(d);
}

/* 16-bit RGB555 (7,909 in system/). 5 bits expand to 8 by replication, so a
 * full channel must land on exactly 255 - not 248. */
static void test_16bit(void)
{
    unsigned char body[4];
    unsigned char *d;
    size_t n;
    ez2_image img;
    unsigned int white = (31u << 10) | (31u << 5) | 31u;
    unsigned int red   = 31u << 10;

    body[0] = (unsigned char)white; body[1] = (unsigned char)(white >> 8);
    body[2] = (unsigned char)red;   body[3] = (unsigned char)(red >> 8);

    d = build(2, 1, 16, 0, 0, body, sizeof body, &n);
    check(d && ez2_abm_decode(d, n, &img) == EZ2_ABM_OK, "16-bit decodes");
    if (d && img.rgba) {
        check(rgb_is(pixel(&img, 0, 0), 255, 255, 255),
              "16-bit full channels expand to 255, not 248");
        check(rgb_is(pixel(&img, 1, 0), 255, 0, 0), "16-bit red channel position");
        ez2_image_free(&img);
    }
    free(d);
}

/* 8-bit paletted with a FULL 256-entry palette.
 * Real case: system/modeselect/TT_Inout/circle.abm, 512x512. */
static void test_paletted_full(void)
{
    unsigned char pal[1024];
    unsigned char body[4];
    unsigned char *d;
    size_t n;
    ez2_image img;

    memset(pal, 0, sizeof pal);
    pal[0] = 0x11; pal[1] = 0x22; pal[2] = 0x33;      /* entry 0: BGR */
    pal[7 * 4 + 0] = 0; pal[7 * 4 + 1] = 0; pal[7 * 4 + 2] = 0xff;  /* 7: red */

    body[0] = 0; body[1] = 7; body[2] = 0; body[3] = 0;   /* 2 px + padding */

    d = build(2, 1, 8, 1024, pal, body, sizeof body, &n);
    check(d && ez2_abm_decode(d, n, &img) == EZ2_ABM_OK, "8-bit paletted decodes");
    if (d && img.rgba) {
        check(rgb_is(pixel(&img, 0, 0), 0x33, 0x22, 0x11),
              "palette entries are BGRX, not RGBX");
        check(rgb_is(pixel(&img, 1, 0), 255, 0, 0), "8-bit index selects entry 7");
        ez2_image_free(&img);
    }
    free(d);
}

/* 8-bit with a SHORT palette - 255 entries, not 256. The palette is whatever
 * lies between the header and bfOffBits; assuming 4*2^bpp rejected 11 real
 * files (bg/5lucid/vio*.abm). */
static void test_paletted_short(void)
{
    unsigned char pal[1020];
    unsigned char body[4];
    unsigned char *d;
    size_t n;
    ez2_image img;

    memset(pal, 0, sizeof pal);
    pal[3 * 4 + 0] = 0x10; pal[3 * 4 + 1] = 0x20; pal[3 * 4 + 2] = 0x30;
    body[0] = 3; body[1] = 3; body[2] = 0; body[3] = 0;

    d = build(2, 1, 8, 1020, pal, body, sizeof body, &n);
    check(d && ez2_abm_decode(d, n, &img) == EZ2_ABM_OK,
          "8-bit with a 255-entry palette decodes");
    if (d && img.rgba) {
        check(rgb_is(pixel(&img, 0, 0), 0x30, 0x20, 0x10), "short palette lookup");
        ez2_image_free(&img);
    }
    free(d);
}

/* 1-bit monochrome. Real case: bg/5Explode/git.abm, 200x150, 2-entry palette. */
static void test_1bit(void)
{
    unsigned char pal[8];
    unsigned char body[4];
    unsigned char *d;
    size_t n;
    ez2_image img;

    memset(pal, 0, sizeof pal);
    pal[4] = 0xff; pal[5] = 0xff; pal[6] = 0xff;   /* entry 1 = white */
    body[0] = 0x80; body[1] = body[2] = body[3] = 0;  /* 1,0,0,0,... */

    d = build(4, 1, 1, 8, pal, body, sizeof body, &n);
    check(d && ez2_abm_decode(d, n, &img) == EZ2_ABM_OK, "1-bit decodes");
    if (d && img.rgba) {
        check(rgb_is(pixel(&img, 0, 0), 255, 255, 255),
              "1-bit high bit is the leftmost pixel");
        check(rgb_is(pixel(&img, 1, 0), 0, 0, 0), "1-bit second pixel");
        ez2_image_free(&img);
    }
    free(d);
}

/* 32-bit whose alpha never varies is 24-bit art padded to 32; its stored alpha
 * (usually all zero) must be IGNORED or the sprite disappears. */
static void test_32bit_constant_alpha(void)
{
    unsigned char body[8];
    unsigned char *d;
    size_t n;
    ez2_image img;

    memset(body, 0, sizeof body);
    body[0] = 0xff; body[3] = 0x00;      /* blue, alpha 0 */
    body[6] = 0xff; body[7] = 0x00;      /* red,  alpha 0 */

    d = build(2, 1, 32, 0, 0, body, sizeof body, &n);
    check(d && ez2_abm_decode(d, n, &img) == EZ2_ABM_OK, "32-bit decodes");
    if (d && img.rgba) {
        check(pixel(&img, 0, 0)[3] == 255 && pixel(&img, 1, 0)[3] == 255,
              "constant zero alpha is treated as opaque");
        check(img.has_alpha == 0, "constant alpha does not count as an alpha channel");
        ez2_image_free(&img);
    }
    free(d);
}

static void test_32bit_real_alpha(void)
{
    unsigned char body[8];
    unsigned char *d;
    size_t n;
    ez2_image img;

    memset(body, 0, sizeof body);
    body[3] = 0x00;
    body[7] = 0x80;                      /* alpha VARIES -> a real channel */

    d = build(2, 1, 32, 0, 0, body, sizeof body, &n);
    check(d && ez2_abm_decode(d, n, &img) == EZ2_ABM_OK, "32-bit with alpha decodes");
    if (d && img.rgba) {
        check(pixel(&img, 0, 0)[3] == 0 && pixel(&img, 1, 0)[3] == 0x80,
              "varying alpha is preserved");
        check(img.has_alpha == 1, "varying alpha is reported as an alpha channel");
        ez2_image_free(&img);
    }
    free(d);
}

/* Rows packed tight instead of padded to 4 bytes. 31 real files do this -
 * bg/5hyper/hyperman02.abm is 498 px of 24-bit = 1494 bytes a row, where BMP
 * would use 1496. Detected from the body size, which is unambiguous. */
static void test_unpadded_rows(void)
{
    unsigned char body[6];               /* 1 px of 24-bit x 2 rows, tight */
    unsigned char *d;
    size_t n;
    ez2_image img;

    body[0] = 0; body[1] = 0; body[2] = 0xff;      /* bottom row: red */
    body[3] = 0xff; body[4] = 0; body[5] = 0;      /* top row: blue */

    d = build(1, 2, 24, 0, 0, body, sizeof body, &n);
    check(d && ez2_abm_decode(d, n, &img) == EZ2_ABM_OK, "unpadded rows decode");
    if (d && img.rgba) {
        check(rgb_is(pixel(&img, 0, 0), 0, 0, 255) &&
              rgb_is(pixel(&img, 0, 1), 255, 0, 0),
              "unpadded row stride is derived from the body size");
        ez2_image_free(&img);
    }
    free(d);
}

/* A header that declares a paletted depth but carries no palette and 24-bit
 * pixels. 25 real files do this (bg/7dance/comeon.abm and friends). The size
 * is the tie-breaker: the declared depth simply cannot be right. */
static void test_declared_depth_is_wrong(void)
{
    unsigned char body[8];
    unsigned char *d;
    size_t n;
    ez2_image img;

    memset(body, 0, sizeof body);
    body[0] = 0; body[1] = 0; body[2] = 0xff;      /* 2x1 of 24-bit, padded */
    body[3] = 0xff; body[4] = 0; body[5] = 0;

    d = build(2, 1, 8, 0, 0, body, sizeof body, &n);   /* claims 8bpp, no palette */
    check(d && ez2_abm_decode(d, n, &img) == EZ2_ABM_OK,
          "paletted-with-no-palette falls back to a size-derived depth");
    if (d && img.rgba) {
        check(img.bpp == 24, "the derived depth is 24, not the declared 8");
        check(rgb_is(pixel(&img, 0, 0), 255, 0, 0), "derived-depth pixels are right");
        ez2_image_free(&img);
    }
    free(d);
}

/* Trailing slack. 35,376 real files carry 2 spare bytes after the pixels.
 * They are at the END - proved by decoding a greyscale mask both ways: at the
 * declared offset every pixel is grey, two bytes later only 93% are. */
static void test_trailing_slack(void)
{
    unsigned char body[10];
    unsigned char *d;
    size_t n;
    ez2_image img;

    memset(body, 0, sizeof body);
    body[0] = 0; body[1] = 0; body[2] = 0xff;
    body[3] = 0xff; body[4] = 0; body[5] = 0;
    /* bytes 8..9 are the slack */

    d = build(2, 1, 24, 0, 0, body, sizeof body, &n);
    check(d && ez2_abm_decode(d, n, &img) == EZ2_ABM_OK, "trailing slack decodes");
    if (d && img.rgba) {
        check(rgb_is(pixel(&img, 0, 0), 255, 0, 0),
              "pixels start at the declared offset, slack is at the end");
        ez2_image_free(&img);
    }
    free(d);
}

/* The colour key: a sprite on a black border becomes transparent, a solid
 * fill is left alone (keying it would erase the texture). */
static void test_colour_key(void)
{
    /* 8x8 of 24-bit: 8*3 = 24 bytes a row, already 4-aligned.
     *
     * 8x8 rather than 4x4 on purpose. The "is this a solid fill?" guard samples
     * every second pixel, so a 4x4 gives it only four samples and a quarter-
     * covered sprite reads as uniform. Real assets are never that small - the
     * smallest in the game is 8x8 - so the guard is sound; the fixture just
     * has to be a realistic size for it to be exercised meaningfully. */
    unsigned char body[24 * 8];
    unsigned char *d;
    size_t n;
    ez2_image img;
    int x, y;

    memset(body, 0, sizeof body);
    /* a white 4x4 blob in the middle of a black 8x8 */
    for (y = 2; y <= 5; y++)
        for (x = 2; x <= 5; x++) {
            unsigned char *p = body + y * 24 + x * 3;
            p[0] = p[1] = p[2] = 0xff;
        }

    d = build(8, 8, 24, 0, 0, body, sizeof body, &n);
    if (d && ez2_abm_decode(d, n, &img) == EZ2_ABM_OK) {
        check(ez2_image_punch_key(&img, 1) == 1, "a black border is keyed");
        check(pixel(&img, 0, 0)[3] == 0, "the black border became transparent");
        check(pixel(&img, 3, 3)[3] == 255, "the sprite itself stayed opaque");
        ez2_image_free(&img);
    } else {
        check(0, "colour-key fixture decodes");
    }
    free(d);

    /* A solid ZERO image is keyed away entirely - the game keys every
     * texture on exactly zero with no solid-fill exception, which is why the
     * shipped fill plate system/modeselect/0_black.abm is (8,8,8), not zero:
     * a near-black texel is OPAQUE, not partly keyed. */
    memset(body, 0, sizeof body);
    d = build(8, 8, 24, 0, 0, body, sizeof body, &n);
    if (d && ez2_abm_decode(d, n, &img) == EZ2_ABM_OK) {
        check(ez2_image_punch_key(&img, 0) == 1,
              "a solid zero image is keyed, as the game keys it");
        check(img.rgba[3] == 0, "  ...and its texels are transparent");
        ez2_image_free(&img);
    }
    free(d);
    memset(body, 8, sizeof body);
    d = build(8, 8, 24, 0, 0, body, sizeof body, &n);
    if (d && ez2_abm_decode(d, n, &img) == EZ2_ABM_OK) {
        int keyed = ez2_image_punch_key(&img, 0);
        check(!keyed || img.rgba[3] == 255,
              "an (8,8,8) plate stays fully opaque - the key is exact zero");
        ez2_image_free(&img);
    }
    free(d);

    /* A WHITE BORDER DOES NOT SAVE A BLACK TEXEL: the game keys on zero
     * whatever surrounds it (COLORKEYENABLE is on for every draw). A white
     * plate with a black blob in it is a plate with a hole on the cabinet,
     * and on the game path here; the inspection tools' white path keeps
     * its border vote and sees a white cutout instead. */
    memset(body, 0xff, sizeof body);
    for (y = 2; y <= 5; y++)
        for (x = 2; x <= 5; x++) {
            unsigned char *p = body + y * 24 + x * 3;
            p[0] = p[1] = p[2] = 0;
        }
    d = build(8, 8, 24, 0, 0, body, sizeof body, &n);
    if (d && ez2_abm_decode(d, n, &img) == EZ2_ABM_OK) {
        check(ez2_image_punch_key(&img, 0) == 1,
              "a black blob on white is keyed on the game path");
        check(pixel(&img, 3, 3)[3] == 0, "  ...the blob is the hole");
        check(pixel(&img, 0, 0)[3] == 255, "  ...the white stays");
        ez2_image_free(&img);
    }
    free(d);
    d = build(8, 8, 24, 0, 0, body, sizeof body, &n);
    if (d && ez2_abm_decode(d, n, &img) == EZ2_ABM_OK) {
        check(ez2_image_punch_key(&img, 1) == 1 && pixel(&img, 0, 0)[3] == 0,
              "  ...and the inspection path keys the white border instead");
        ez2_image_free(&img);
    }
    free(d);
}

static void test_rejection(void)
{
    unsigned char buf[128];
    ez2_image img;
    size_t n;
    unsigned char *d;

    memset(buf, 0, sizeof buf);
    check(ez2_abm_decode(buf, 8, &img) == EZ2_ABM_ERR_SHORT, "short input rejected");
    check(ez2_abm_decode(buf, sizeof buf, &img) == EZ2_ABM_ERR_MAGIC,
          "missing AW magic rejected");

    d = build(2, 1, 24, 0, 0, 0, 8, &n);
    if (d) {
        d[0x0a] ^= 0x55;               /* corrupt the masked offset */
        check(ez2_abm_decode(d, n, &img) == EZ2_ABM_ERR_XOR,
              "a header no XOR table explains is rejected");
        free(d);
    }
}

/* ---- the shipped textures, decoded for real -----------------------------
 *
 * Every fixture above is a variant somebody noticed, and this file's own
 * header says the counts in its comments came from a sweep of the real tree -
 * a sweep run by hand, once, that left nothing behind to re-run it.
 *
 * A full pass over all 62,201 .abm decodes clean (2026-08-31): every one is
 * version 6, the Final EX table, and the depths are 24 (38,635), 16 (22,481),
 * 32 (815), 8 (254), 4 (15) and 1 (one file). That pass costs about a minute,
 * almost all of it reading files, which is too much to spend on every run of
 * a suite that otherwise takes twenty seconds - so this decodes a CAP of them
 * by default and the whole tree when asked:
 *
 *     EZ2_ABM_SWEEP=all   decode every .abm
 *     EZ2_ABM_SWEEP=<n>   decode at most n (default 4000, about four seconds)
 *
 * The cap is enough to catch anything broad - a wrong XOR table, a lost
 * depth, a row-padding slip all fail on the first handful. Only a regression
 * confined to a rare file needs the full pass. */
typedef struct { long files, bad; int ver[8]; int depth[40]; } abmsweep;

static void abm_sweep_dir(const char *dir, abmsweep *sw, long cap)
{
    DIR *d = opendir(dir);
    struct dirent *e;

    if (!d)
        return;
    while ((e = readdir(d)) != 0) {
        char path[4096];
        struct stat st;
        const char *dot;

        if (sw->files >= cap)
            break;
        if (e->d_name[0] == '.')
            continue;
        if ((size_t)snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >=
            sizeof path)
            continue;
        if (stat(path, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode)) {
            abm_sweep_dir(path, sw, cap);
            continue;
        }
        dot = strrchr(e->d_name, '.');
        if (!dot || strcasecmp(dot, ".abm") != 0)
            continue;
        {
            size_t n = 0;
            unsigned char *b = ez2_file_read(path, &n);
            ez2_image im;
            int rc;

            sw->files++;
            if (!b) { sw->bad++; continue; }
            rc = ez2_abm_decode(b, n, &im);
            if (rc != EZ2_ABM_OK) {
                sw->bad++;
                if (sw->bad <= 10)
                    printf("      BAD %s: %s\n", path, ez2_abm_strerror(rc));
            } else {
                if (im.version >= 0 && im.version < 8) sw->ver[im.version]++;
                if (im.bpp >= 0 && im.bpp < 40)        sw->depth[im.bpp]++;
                ez2_image_free(&im);
            }
            free(b);
        }
    }
    closedir(d);
}

static void test_shipped_textures(void)
{
    const char *root = getenv("EZ2_ROOT");
    const char *want = getenv("EZ2_ABM_SWEEP");
    abmsweep sw;
    long cap = 4000;
    int i;

    if (!root) {
        printf("skip: EZ2_ROOT unset - the shipped textures are not decoded\n");
        return;
    }
    if (want && strcmp(want, "all") == 0) cap = 1L << 30;
    else if (want)                        cap = atol(want);

    memset(&sw, 0, sizeof sw);
    abm_sweep_dir(root, &sw, cap);
    if (sw.files == 0) {
        printf("skip: no .abm under EZ2_ROOT\n");
        return;
    }
    printf("      .abm %ld decoded, %ld failed; versions", sw.files, sw.bad);
    for (i = 0; i < 8; i++) if (sw.ver[i]) printf(" v%d=%d", i, sw.ver[i]);
    printf("; depths");
    for (i = 0; i < 40; i++) if (sw.depth[i]) printf(" %d=%d", i, sw.depth[i]);
    printf("\n");

    check(sw.files > 1000, "the sweep really did reach the texture tree");
    check(sw.bad == 0, "EVERY shipped .abm it reached decodes");
    check(sw.ver[6] == sw.files - sw.bad,
          "and every one is version 6 - the Final EX XOR table, which is the "
          "target; another version appearing would mean a mixed install");
}

/* THE WRITERS, round-tripped through the decoder: 24-bit art (odd width, so
 * the row padding is exercised) and 32-bit art whose alpha varies, which is
 * what the editor writes for a dropped picture (EZ2EDIT-ROADMAP.md P5). */
static void test_writers(void)
{
    enum { W = 7, H = 5 };
    unsigned char rgb[W * H * 3], rgba[W * H * 4];
    char path[1024];
    const char *tmp = getenv("TMPDIR");
    unsigned char *d;
    size_t n = 0;
    ez2_image img;
    int i, same;

    for (i = 0; i < W * H; i++) {
        rgb[i * 3 + 0] = rgba[i * 4 + 0] = (unsigned char)(i * 7);
        rgb[i * 3 + 1] = rgba[i * 4 + 1] = (unsigned char)(255 - i * 5);
        rgb[i * 3 + 2] = rgba[i * 4 + 2] = (unsigned char)(i * 11 + 3);
        rgba[i * 4 + 3] = (unsigned char)(i * 7 + 1);   /* varies */
    }
    snprintf(path, sizeof path, "%s/ez2_test_abm_%d.abm",
             tmp && tmp[0] ? tmp : "/tmp", (int)getpid_or_zero());

    check(ez2_abm_write(path, rgb, W, H), "the 24-bit writer writes");
    d = ez2_file_read(path, &n);
    check(d && ez2_abm_decode(d, n, &img) == EZ2_ABM_OK, "and it decodes");
    if (d && img.rgba) {
        same = img.width == W && img.height == H && img.bpp == 24 && img.version == 6;
        for (i = 0; same && i < W * H; i++)
            same = !memcmp(img.rgba + i * 4, rgb + i * 3, 3);
        check(same, "24-bit: every pixel back, Final EX header, top-down");
        ez2_image_free(&img);
    }
    free(d);

    check(ez2_abm_write32(path, rgba, W, H), "the 32-bit writer writes");
    d = ez2_file_read(path, &n);
    check(d && n == 0x36 + (size_t)W * H * 4, "32-bit rows are not padded");
    check(d && ez2_abm_decode(d, n, &img) == EZ2_ABM_OK, "and it decodes");
    if (d && img.rgba) {
        same = img.width == W && img.height == H && img.bpp == 32 && img.version == 6;
        check(same && img.has_alpha == 1, "32-bit: a varying alpha reads as an alpha channel");
        check(same && !memcmp(img.rgba, rgba, sizeof rgba),
              "32-bit: every pixel and its alpha back, top-down");
        ez2_image_free(&img);
    }
    free(d);
    remove(path);
}

int main(void)
{
    test_24bit();
    test_16bit();
    test_paletted_full();
    test_paletted_short();
    test_1bit();
    test_32bit_constant_alpha();
    test_32bit_real_alpha();
    test_unpadded_rows();
    test_declared_depth_is_wrong();
    test_trailing_slack();
    test_colour_key();
    test_rejection();
    test_writers();
    test_shipped_textures();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
