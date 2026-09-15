/* Tests for the .str and .scr WRITERS.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Self-contained, like test_strscr.c: every fixture is built here and no game
 * data is needed. The library-wide byte-identity check is tools/ez2roundtrip.c
 * (ctest `str_scr_roundtrip`, which needs EZ2_ROOT); what this pins is the
 * two properties that check cannot see without the game and that a later
 * "correct" rewrite of the writer would be most tempted to break:
 *
 *   - the section `size` word is summed with the AUTHORING TOOL's 144 for a
 *     type-4/5 record, not the 164 the engine advances by (ez2/scr.h), and
 *     the record's 28 parameter bytes come back verbatim;
 *   - a legacy 88-byte-keyframe clip is written as v148 (MODDING.md decision
 *     4) and the result parses back to the same values.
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

static unsigned int rd32(const unsigned char *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8) |
           ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}

/* ---- .scr --------------------------------------------------------------- */

/* One SCR0 scene: section 0 holds a type-3 clip, a type-4 flag and a type-1
 * stop; section 4 holds a type-2 clip; the other eight are empty. The flag's
 * 28 parameter bytes are a recognisable ramp so a shifted copy shows. */
static void test_scr(void)
{
    ez2_scr s;
    unsigned char *enc = 0;
    size_t en = 0, sec0;
    int rc, i;

    at = 0;
    memcpy(buf, "SCR0", 4); at = 4;
    put32(1); put32(0);                        /* the {1, 0} head, 23 files */
    /* section 0: size is what the tool writes - 136 + 144 + 8, NOT 164 */
    sec0 = at;
    put32(136 + 144 + 8); put32(3);
    put32(120); put32(3); putname("loopclip", 128);
    put32(240); put32(4);
    for (i = 0; i < 28; i++) buf[at++] = (unsigned char)(0x80 + i);
    putname("sun.bmp", 128);
    put32(600); put32(1);
    for (i = 1; i < 10; i++) {
        if (i == 4) { put32(136); put32(1); put32(30); put32(2); putname("once", 128); }
        else        { put32(0);   put32(0); }
    }

    rc = ez2_scr_parse(buf, at, &s);
    check(rc == EZ2_SCR_OK, "fixture parses");
    if (rc != EZ2_SCR_OK)
        return;
    check(s.head[0] == 1 && s.head[1] == 0, "the two head words are kept");
    check(s.count == 4 && s.events[1].type == 4 &&
          s.events[1].deco[0] == 0x80 && s.events[1].deco[27] == 0x9b,
          "a type-4 record's 28 parameter bytes are kept verbatim");
    check(s.events[0].deco[0] == 0 && s.events[3].deco[27] == 0,
          "and a type-2/3 record's are zero");

    rc = ez2_scr_encode(&s, &enc, &en);
    check(rc == EZ2_SCR_OK, "the scene encodes");
    if (rc == EZ2_SCR_OK) {
        check(en == at && memcmp(enc, buf, at) == 0,
              "and comes back byte-identical, size word included");
        check(rd32(enc + sec0) == 136 + 144 + 8,
              "the section size sums a type-4 record as 144, as the tool does");
        free(enc);
    }

    /* the writer's arithmetic is not the reader's advance: change the flag
     * to a cloth (type 5) and the same sum must hold */
    s.events[1].type = 5;
    rc = ez2_scr_encode(&s, &enc, &en);
    if (rc == EZ2_SCR_OK) {
        check(rd32(enc + sec0) == 136 + 144 + 8 && en == at,
              "a type-5 record is summed as 144 too, and occupies 164");
        free(enc);
    }
    ez2_scr_free(&s);

    /* a headerless scene has no SCR0 form */
    memset(&s, 0, sizeof s);
    rc = ez2_scr_encode(&s, &enc, &en);
    check(rc == EZ2_SCR_ERR_UNWRITABLE, "a headerless scene is refused");

    /* a scene built from nothing: ten empty sections */
    memset(&s, 0, sizeof s);
    s.has_magic = 1; s.head[0] = 1; s.head[1] = 1;
    rc = ez2_scr_encode(&s, &enc, &en);
    check(rc == EZ2_SCR_OK && en == 12 + 80, "an empty scene is 92 bytes");
    if (rc == EZ2_SCR_OK) {
        ez2_scr back;
        check(ez2_scr_parse(enc, en, &back) == EZ2_SCR_OK && back.count == 0,
              "and parses back empty");
        ez2_scr_free(&back);
        free(enc);
    }
}

/* ---- .str --------------------------------------------------------------- */

static void v148_key(int frame, float x, float y)
{
    int i;
    put32((unsigned)frame); put32(0);
    putf(x); putf(y);
    putf(0); putf(0); putf(64); putf(64);          /* uv0 */
    putf(0); putf(0); putf(32); putf(32);          /* uv1 */
    for (i = 0; i < 8; i++) putf((float)(i * 10 - 35));
    putf(2.0f); put32(3); putf(0.5f); putf(256.0f);
    putf(255); putf(128); putf(64); putf(255);
    put32(5); put32(6); put32(2);
}

static void test_str_v148(void)
{
    ez2_str s;
    unsigned char *enc = 0;
    size_t en = 0;
    int rc;

    at = 0;
    memcpy(buf, "STRM", 4); at = 4;
    put32(148); put32(60); put32(300); put32(2); zeros(16);
    put32(2); putname("a.bmp", 128); putname("b.bmp", 128);
    put32(2); v148_key(0, 320, 240); v148_key(299, 0.00012f, -1.5f);
    put32(0); put32(1); v148_key(10, 1e-30f, 3.0e38f);

    rc = ez2_str_parse(buf, at, &s);
    check(rc == EZ2_STR_OK && s.variant == EZ2_STR_V148, "v148 fixture parses");
    if (rc != EZ2_STR_OK)
        return;
    rc = ez2_str_encode(&s, &enc, &en);
    check(rc == EZ2_STR_OK, "v148 encodes");
    if (rc == EZ2_STR_OK) {
        check(en == at && memcmp(enc, buf, at) == 0,
              "and comes back byte-identical - floats as bits, pad zero");
        free(enc);
    }
    ez2_str_free(&s);
}

/* The legacy clip from test_strscr.c's fixture family: header {layers+1,0,0},
 * 88-byte keys with the quad BEFORE the uv rect. Written as v148 it must
 * parse back to the same values, and be a v148 file. */
static void test_str_legacy(void)
{
    ez2_str s, back;
    unsigned char *enc = 0;
    size_t en = 0;
    int rc, i;

    at = 0;
    put32(2); put32(0); put32(0);
    put32(1); putname("only.bmp", 128);
    put32(1);
    put32(0); put32(0);
    putf(320); putf(240);
    putf(-256); putf(256); putf(256); putf(-256);
    putf(-256); putf(-256); putf(256); putf(256);
    putf(0); putf(0); putf(512); putf(512);
    putf(255); putf(255); putf(255); putf(255);
    put32(5); put32(6);

    rc = ez2_str_parse(buf, at, &s);
    check(rc == EZ2_STR_OK && s.variant == EZ2_STR_LEGACY, "legacy fixture parses");
    if (rc != EZ2_STR_OK)
        return;
    rc = ez2_str_encode(&s, &enc, &en);
    check(rc == EZ2_STR_OK, "a legacy clip encodes");
    if (rc != EZ2_STR_OK) {
        ez2_str_free(&s);
        return;
    }
    check(en != at, "and NOT as its own bytes - it is written as v148");
    rc = ez2_str_parse(enc, en, &back);
    check(rc == EZ2_STR_OK && back.variant == EZ2_STR_V148,
          "the result is a v148 clip");
    if (rc == EZ2_STR_OK) {
        const ez2_str_key *a = &s.layers[0].keys[0], *b = &back.layers[0].keys[0];
        int same = back.layer_count == 1 && back.layers[0].key_count == 1 &&
                   strcmp(back.layers[0].textures[0], "only.bmp") == 0 &&
                   a->pos[0] == b->pos[0] && a->pos[1] == b->pos[1] &&
                   a->src_blend == b->src_blend && a->dst_blend == b->dst_blend;
        for (i = 0; i < 8; i++) same = same && a->quad[i] == b->quad[i];
        for (i = 0; i < 4; i++) same = same && a->uv0[i] == b->uv0[i] &&
                                         a->uv1[i] == b->uv1[i] &&
                                         a->color[i] == b->color[i];
        check(same, "and carries the same pose - quad, uv, colour, blends");
        ez2_str_free(&back);
    }
    free(enc);
    ez2_str_free(&s);

    /* a VCMF clip has no STRM form */
    memset(&s, 0, sizeof s);
    s.variant = EZ2_STR_VCMF;
    check(ez2_str_encode(&s, &enc, &en) == EZ2_STR_ERR_UNWRITABLE,
          "a VCMF clip is refused");
}

int main(void)
{
    test_scr();
    test_str_v148();
    test_str_legacy();
    printf("%s\n", failures ? "FAILURES" : "all ok");
    return failures ? 1 : 0;
}
