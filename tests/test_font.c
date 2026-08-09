/* The game's own bitmap fonts.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The decoding half is self-contained: a synthetic font proves the index
 * arithmetic, the LSB-first column order and the two faithful oddities without
 * any game data. The last block needs EZ2_ROOT and reads the shipped files.
 */
#include "../ez2/font.h"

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

/* A font whose every glyph is a distinct, recognisable pattern: ASCII glyph N
 * has byte N in every row, Hangul glyph N has N's low bits in the first byte
 * of every row. That makes "which glyph did I get" answerable. */
static void synth(ez2_font *f)
{
    int i, r;

    memset(f, 0, sizeof *f);
    for (i = 0; i < EZ2_FONT_ASCII_GLYPHS; i++) {
        for (r = 0; r < 16; r++)
            f->ascii[i * 16 + r] = (unsigned char)i;
        f->advance[i] = 3 + (i & 7);
    }
    for (i = 0; i < EZ2_FONT_KR_GLYPHS; i++)
        for (r = 0; r < 16; r++) {
            f->kr[i * 32 + r * 2]     = (unsigned char)(i & 0xff);
            f->kr[i * 32 + r * 2 + 1] = (unsigned char)((i >> 8) & 0xff);
        }
    f->have_ascii = f->have_kr = 1;
}

static void test_ascii(void)
{
    ez2_font f;
    ez2_glyph g;
    const char *s = "Az";

    synth(&f);

    check(ez2_font_next(&f, &s, &g) && g.code == 'A',
          "an ASCII byte decodes to itself");
    check(g.w == 8 && g.h == 16 && g.stride == 1,
          "and to an 8x16 glyph, one byte a row");
    check(g.advance == 3 + ('A' & 7),
          "with the font's OWN advance - fontEn.dat is proportional");
    check(g.bits && g.bits[0] == 'A', "pointing at glyph 'A's rows");

    check(ez2_font_next(&f, &s, &g) && g.code == 'z', "then the next byte");
    check(!ez2_font_next(&f, &s, &g), "then the terminator stops it");
}

static void test_hangul(void)
{
    ez2_font f;
    ez2_glyph g;
    /* "가" is EUC-KR B0 A1 - the FIRST syllable, glyph 0 by construction. */
    const char *ga = "\xb0\xa1";
    /* "힣" is C8 FE - lead 0xC8, trail 0xFE - the last one, glyph 2349. */
    const char *hih = "\xc8\xfe";
    const char *s;

    synth(&f);

    s = ga;
    check(ez2_font_next(&f, &s, &g) && s == ga + 2,
          "a double-byte character consumes BOTH bytes");
    check(g.w == 16 && g.h == 16 && g.stride == 2,
          "and gives a 16x16 glyph, two bytes a row");
    check(g.advance == EZ2_FONT_KR_ADVANCE,
          "advancing 15, not 16 - the columns overlap by a pixel");
    check(g.bits == f.kr, "B0 A1 is glyph 0: (0xB0-0xB0)*94 + (0xA1-0xA1)");

    s = hih;
    check(ez2_font_next(&f, &s, &g) &&
          g.bits == f.kr + (EZ2_FONT_KR_GLYPHS - 1) * 32,
          "and C8 FE is glyph 2349, the last of the 2350 - so the whole "
          "KS X 1001 syllable block lands exactly inside the file");
}

static void test_oddities(void)
{
    ez2_font f;
    ez2_glyph g;
    const char *s;

    synth(&f);

    /* A lead in the symbol rows: consumed as a pair, no glyph, still 15px. */
    s = "\xa1\xa1";
    check(ez2_font_next(&f, &s, &g) && g.bits == 0 &&
          g.advance == EZ2_FONT_KR_ADVANCE && *s == 0,
          "a lead below 0xB0 eats its pair and draws a 15px blank");

    /* A Hanja lead: the original does NOT eat the trail (@0x406f8a), so the
     * trail is read as the next character. Faithfully reproduced. */
    s = "\xcb\x41";
    check(ez2_font_next(&f, &s, &g) && g.bits == 0 && *s == 0x41,
          "a lead above 0xCA leaves its trail behind - the original's own bug");
    check(ez2_font_next(&f, &s, &g) && g.code == 'A',
          "so the trail comes back as an ASCII character");
}

static void test_bit_order(void)
{
    ez2_font f;
    ez2_glyph g;
    const char *s = "\x01";        /* ASCII glyph 1: every row is 0x01 */

    synth(&f);
    ez2_font_next(&f, &s, &g);

    /* THE MASK TABLE AT 0x487c64 IS 01 02 04 08 10 20 40 80, so bit 0 is the
     * LEFTMOST column. Backwards, every glyph mirrors and still looks like
     * text, which is why this has its own test. */
    check(ez2_font_pixel(&g, 0, 0) == 1, "bit 0 is the LEFTMOST column");
    check(ez2_font_pixel(&g, 7, 0) == 0, "and bit 7 the rightmost");
    check(ez2_font_pixel(&g, 8, 0) == 0, "past the glyph is blank, not wrapped");
}

static void test_width(void)
{
    ez2_font f;

    synth(&f);
    check(ez2_font_text_width(&f, "AB") ==
          (3 + ('A' & 7)) + (3 + ('B' & 7)),
          "a string's width is the sum of its advances");
    check(ez2_font_text_width(&f, "\xb0\xa1\xb0\xa1") == 30,
          "and two syllables are thirty pixels, not thirty-two");
}

/* The shipped files, when they are there. Rendering is the check: a real
 * glyph has to have ink in it, and a blank one has to not. */
static void test_real(void)
{
    const char *root = getenv("EZ2_ROOT");
    ez2_font f;
    ez2_glyph g;
    const char *s;
    int ink, y, x;

    if (!root) {
        printf("skip: EZ2_ROOT unset - the shipped fonts are not checked\n");
        return;
    }
    if (!ez2_font_load(root, &f)) {
        check(0, "the shipped fonts loaded");
        return;
    }
    check(f.have_ascii, "system/common/fontEn.dat is 2,560 bytes as expected");
    check(f.have_kr, "system/common/fontkr.dat is 75,200 bytes as expected");

    /* "입력" - the string testinput.cpp draws at @0x40128c, in the binary as
     * \300\324\267\302. If it renders, the whole chain is right. */
    s = "\xc0\xd4\xb7\xc2";
    ink = 0;
    while (ez2_font_next(&f, &s, &g)) {
        for (y = 0; y < g.h; y++)
            for (x = 0; x < g.w; x++)
                ink += ez2_font_pixel(&g, x, y);
    }
    check(ink > 40, "a real Hangul word has ink in it");
    printf("      \"ipryeok\" (the test-mode title) is %d lit pixels\n", ink);

    /* And a glyph the font does not have must be empty rather than garbage. */
    s = "\xa1\xa1";
    ez2_font_next(&f, &s, &g);
    check(g.bits == 0, "a symbol-row character has no glyph, as designed");

    /* And the first half of it, so a human can see a real syllable. */
    s = "\xc0\xd4";
    if (ez2_font_next(&f, &s, &g) && g.bits) {
        printf("      fontkr \"ip\" (C0 D4), glyph %d:\n",
               (int)(g.bits - f.kr) / 32);
        for (y = 0; y < g.h; y++) {
            char row[24];
            for (x = 0; x < 16; x++)
                row[x] = ez2_font_pixel(&g, x, y) ? '#' : '.';
            row[16] = 0;
            printf("        %s\n", row);
        }
    }

    /* Print 'A' so a human can see the bit order is not mirrored. */
    s = "A";
    if (ez2_font_next(&f, &s, &g)) {
        printf("      fontEn 'A', advance %d:\n", g.advance);
        for (y = 0; y < g.h; y++) {
            char row[16];
            for (x = 0; x < 8; x++)
                row[x] = ez2_font_pixel(&g, x, y) ? '#' : '.';
            row[8] = 0;
            printf("        %s\n", row);
        }
    }
}

int main(void)
{
    test_ascii();
    test_hangul();
    test_oddities();
    test_bit_order();
    test_width();
    test_real();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
