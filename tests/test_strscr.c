/* Tests for the .str and .scr parsers.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Self-contained: every fixture is built here, so no game data is needed and
 * none is committed. As with test_abm.c, the cases are not invented - each is
 * a variant that occurs in the game's 7,289 .str and 314 .scr files, and the
 * comments name the file that forced it.
 */
#include "../ez2/scr.h"
#include "../ez2/str.h"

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

/* ---- little-endian builders --------------------------------------------- */

static unsigned char buf[8192];
static size_t at;

static void put32(unsigned int v)
{
    buf[at++] = (unsigned char)v;         buf[at++] = (unsigned char)(v >> 8);
    buf[at++] = (unsigned char)(v >> 16); buf[at++] = (unsigned char)(v >> 24);
}

static void putf(float f)
{
    unsigned int u;
    memcpy(&u, &f, sizeof u);
    put32(u);
}

static void putname(const char *s, size_t field)
{
    size_t l = strlen(s);
    memset(buf + at, 0, field);
    memcpy(buf + at, s, l < field ? l : field - 1);
    at += field;
}

static void zeros(size_t n) { memset(buf + at, 0, n); at += n; }

/* ---- .str --------------------------------------------------------------- */

/* v148: "STRM" + 148, 16 bytes of padding, then layers. 10,579 files. */
static void test_str_v148(void)
{
    ez2_str s;
    int i;

    at = 0;
    memcpy(buf + at, "STRM", 4); at += 4;
    put32(148); put32(60); put32(240); put32(2);
    zeros(16);

    /* layer 0: empty. Real files do this - system/Warning_Short.str's first
     * layer has no textures and no keyframes, which is exactly why the header
     * looked 8 bytes longer than it is. */
    put32(0);            /* textures */
    put32(0);            /* keyframes */

    /* layer 1: one texture, one keyframe */
    put32(1);
    putname("warning.bmp", 128);
    put32(1);
    put32(7);            /* framenum   */
    put32(1);            /* frametype  */
    putf(320.0f); putf(240.0f);                      /* pos  */
    putf(0.0f); putf(0.0f); putf(64.0f); putf(32.0f); /* uv0: offset + SIZE */
    putf(1.0f); putf(2.0f); putf(3.0f); putf(4.0f);   /* uv1  */
    for (i = 0; i < 8; i++) putf((float)(i + 1));     /* quad */
    putf(5.0f);          /* textureId  */
    put32(3);            /* animType   */
    putf(0.5f);          /* animDelta  */
    putf(256.0f);        /* rotation - a LUT index, 1024 = a full turn */
    putf(255.0f); putf(128.0f); putf(64.0f); putf(32.0f);   /* RGBA 0..255 */
    put32(5); put32(6);  /* src/dst blend */
    putf(0.25f);         /* inter-frame blend */

    check(ez2_str_parse(buf, at, &s) == EZ2_STR_OK, "v148 .str parses");
    check(s.variant == EZ2_STR_V148, "v148 variant detected");
    check(s.fps == 60 && s.frame_count == 240 && s.layer_count == 2,
          "v148 header fields");
    if (s.layer_count == 2) {
        ez2_str_key *k = &s.layers[1].keys[0];
        check(s.layers[0].texture_count == 0 && s.layers[0].key_count == 0,
              "an empty first layer is a layer, not a header mis-read");
        check(strcmp(s.layers[1].textures[0], "warning.bmp") == 0,
              "texture name");
        check(k->framenum == 7 && k->frametype == 1, "keyframe ints");
        check(k->pos[0] == 320.0f && k->pos[1] == 240.0f, "keyframe position");
        check(k->uv0[2] == 64.0f && k->uv0[3] == 32.0f,
              "uv rect is [u,v,WIDTH,HEIGHT] - offset and size, not corners");
        check(k->quad[0] == 1.0f && k->quad[7] == 8.0f, "draw quad");
        check(k->rotation == 256.0f, "rotation is a 1024-step LUT index");
        check(k->color[0] == 255.0f && k->color[3] == 32.0f, "colour is 0..255");
        check(k->src_blend == 5 && k->dst_blend == 6, "blend pair");
        check(k->blend == 0.25f, "inter-frame blend factor");
    }
    ez2_str_free(&s);
}

/* "STRM 1.0.0 \0" in place of magic + version. One file: bg/2ndjewel/765.str. */
static void test_str_ascii(void)
{
    ez2_str s;

    at = 0;
    memcpy(buf + at, "STRM 1.0.0 ", 11); at += 11;
    buf[at++] = 0;
    put32(60); put32(100); put32(1);
    zeros(16);
    put32(1); putname("a.bmp", 128);
    put32(0);

    check(ez2_str_parse(buf, at, &s) == EZ2_STR_OK, "ascii-magic .str parses");
    check(s.variant == EZ2_STR_ASCII, "ascii variant detected");
    check(s.layer_count == 1 && s.frame_count == 100, "ascii header fields");
    ez2_str_free(&s);
}

/* Legacy: no magic, a 12-byte header whose first word is layerCount + 1, and
 * 88-byte keyframes that put the QUAD BEFORE THE UV and carry no uv1,
 * textureId, animType or rotation. 13 files, e.g. bg/Reggaerm/noname0004.str.
 *
 * The field order here is the one derived from that file, where it yields
 * pos (320,240) and a centred 512x512 quad. Any other alignment yields noise. */
static void test_str_legacy(void)
{
    ez2_str s;
    int i;

    at = 0;
    put32(2);            /* layerCount + 1 */
    put32(0); put32(0);
    put32(1); putname("coolbakb", 128);
    put32(1);
    put32(0); put32(0);                              /* framenum, frametype */
    putf(320.0f); putf(240.0f);                      /* pos */
    putf(-256.0f); putf(256.0f); putf(256.0f); putf(-256.0f);   /* quad x */
    putf(-256.0f); putf(-256.0f); putf(256.0f); putf(256.0f);   /* quad y */
    for (i = 0; i < 4; i++) putf(0.0f);              /* uv */
    for (i = 0; i < 4; i++) putf(255.0f);            /* RGBA */
    put32(2); put32(1);                              /* src=ONE dst=ZERO */

    check(ez2_str_parse(buf, at, &s) == EZ2_STR_OK, "legacy .str parses");
    check(s.variant == EZ2_STR_LEGACY, "legacy variant detected");
    check(s.layer_count == 1, "legacy layer count is the first word minus one");
    if (s.layer_count == 1 && s.layers[0].key_count == 1) {
        ez2_str_key *k = &s.layers[0].keys[0];
        check(k->pos[0] == 320.0f && k->pos[1] == 240.0f, "legacy position");
        check(k->quad[0] == -256.0f && k->quad[4] == -256.0f,
              "legacy quad comes BEFORE the uv rect, unlike v148");
        check(k->color[0] == 255.0f, "legacy colour");
        check(k->src_blend == 2 && k->dst_blend == 1, "legacy blend pair");
        check(k->uv1[0] == k->uv0[0],
              "legacy uv1 mirrors uv0 so a renderer needs no special case");
    } else {
        check(0, "legacy layer contents");
    }
    ez2_str_free(&s);
}

static void test_str_rejection(void)
{
    ez2_str s;

    at = 0;
    memcpy(buf + at, "STRM", 4); at += 4;
    put32(148); put32(60); put32(10); put32(1);
    zeros(16);
    put32(1);            /* claims a texture ... */
    zeros(64);           /* ... but only half its name is present */
    check(ez2_str_parse(buf, at, &s) == EZ2_STR_ERR_TRUNC,
          "a truncated .str is rejected, not read past the end");

    at = 0;
    memcpy(buf + at, "NOPE", 4); at += 4;
    put32(1); put32(2); put32(3);
    zeros(24);
    check(ez2_str_parse(buf, at, &s) == EZ2_STR_ERR_MAGIC,
          "a file matching no variant is rejected");
}

/* ---- .scr --------------------------------------------------------------- */

static void put_scr_named(unsigned tick, unsigned type, const char *name)
{
    put32(tick); put32(type); putname(name, 128);
}

static void put_scr_control(unsigned tick, unsigned type)
{
    put32(tick); put32(type);
}

static void test_scr(void)
{
    ez2_scr s;

    at = 0;
    memcpy(buf + at, "SCR0", 4); at += 4;
    put32(1); put32(1); put32(6576); put32(54);          /* 20-byte header */

    put_scr_named(582, 3, "whibg.str");
    put_scr_named(1094, 2, "coolbg.str");
    /* An 8-byte control record between two named ones. This interleaving is
     * what makes the stride variable and why the parser scans. */
    put_scr_control(1465, 1);
    put_scr_named(1512, 3, "logic01.str");
    put_scr_control(0, 0);                                /* block terminator */
    /* A .bmp rather than a clip - bg/frantic/sdfdsfsdf.scr does this. */
    put_scr_named(2000, 2, "back-tile.bmp");

    check(ez2_scr_parse(buf, at, &s) == EZ2_SCR_OK, "SCR0 parses");
    check(s.has_magic == 1, "SCR0 magic detected");
    check(s.count == 4, "control records are skipped, named records are kept");
    if (s.count == 4) {
        check(s.events[0].tick == 582 && s.events[0].type == 3 &&
              strcmp(s.events[0].name, "whibg.str") == 0, "first event");
        check(s.events[1].tick == 1094 &&
              strcmp(s.events[1].name, "coolbg.str") == 0,
              "event after which a control record follows");
        check(s.events[2].tick == 1512 &&
              strcmp(s.events[2].name, "logic01.str") == 0,
              "the record after a control record is found at the right offset");
        check(strcmp(s.events[3].name, "back-tile.bmp") == 0,
              "a .bmp name is a valid scene record");
        check(ez2_scr_is_cool(&s.events[1]) == 1 &&
              ez2_scr_is_cool(&s.events[0]) == 0,
              "the COOL timeline is identified BY NAME, not by tick or order");
    }
    ez2_scr_free(&s);
}

/* Legacy: no SCR0 magic, and the name is a bare stem with no extension.
 * bg/freedom/freedom.scr names "BLACKBG". */
static void test_scr_legacy(void)
{
    ez2_scr s;

    at = 0;
    put32(6); put32(0); put32(0);
    put_scr_named(0, 2, "BLACKBG");
    put_scr_named(300, 2, "IBASCENE");

    check(ez2_scr_parse(buf, at, &s) == EZ2_SCR_OK, "legacy .scr parses");
    check(s.has_magic == 0, "legacy .scr has no magic");
    check(s.count == 2, "bare stems are found when there is no extension");
    if (s.count == 2) {
        check(strcmp(s.events[0].name, "BLACKBG") == 0, "bare stem name");
        check(ez2_scr_is_cool(&s.events[1]) == 1,
              "an 'iba' token also marks the COOL timeline");
    }
    ez2_scr_free(&s);
}

static void test_scr_rejection(void)
{
    ez2_scr s;

    /* A name whose preceding type word is not a small enum is not a record.
     * This is the guard that lets the name rule stay loose enough to accept
     * bare stems: four bytes of text read as a u32 land in the millions,
     * which no real type does. */
    at = 0;
    memcpy(buf + at, "SCR0", 4); at += 4;
    put32(1); put32(1); put32(0); put32(0);
    put32(0);            /* tick */
    put32(0x12345678);   /* type - far too large to be the real enum */
    putname("ghost.str", 128);
    check(ez2_scr_parse(buf, at, &s) == EZ2_SCR_ERR_EMPTY,
          "a name whose type word is not a small enum is not a record");

    at = 0;
    memcpy(buf + at, "SCR0", 4); at += 4;
    put32(1); put32(1); put32(0); put32(0);
    zeros(64);
    check(ez2_scr_parse(buf, at, &s) == EZ2_SCR_ERR_EMPTY,
          "a .scr with no records is reported empty, not silently accepted");
}

int main(void)
{
    test_str_v148();
    test_str_ascii();
    test_str_legacy();
    test_str_rejection();
    test_scr();
    test_scr_legacy();
    test_scr_rejection();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
