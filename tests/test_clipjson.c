/* Tests for the JSON edit forms of .str and .scr (ez2/clipjson.h).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Self-contained: a clip and a scene are built in memory, serialised,
 * parsed back and compared FIELD BY FIELD. The library-wide byte-identity
 * check is tools/ez2roundtrip.c --json (ctest str_scr_json_roundtrip, needs
 * EZ2_ROOT); what this pins without the game is the part of the contract
 * that a library sweep only exercises by accident:
 *
 *   - the awkward floats survive as text: 0.1f, 1e-5f, -0.0f (sign bit and
 *     all), 123456.79f, FLT_MAX, a subnormal, and the two non-finite forms
 *     the library actually holds (+inf, the 0xffc00000 NaN) plus a NaN with
 *     an arbitrary payload;
 *   - the record types are spelled as words, the 28 deco bytes come back
 *     verbatim, sections keep their order, and an empty section is `[]`;
 *   - a misspelt field is an error with a location, not a silent default;
 *   - the two refusals: a headerless scene, and a document of the other kind.
 */
#include "../ez2/clipjson.h"

#include <float.h>
#include <math.h>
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

static unsigned bits(float f)
{
    unsigned u;
    memcpy(&u, &f, sizeof u);
    return u;
}

static float from_bits(unsigned u)
{
    float f;
    memcpy(&f, &u, sizeof f);
    return f;
}

/* Bit equality, which is what byte identity needs: -0.0f == 0.0f as floats
 * but they are different bytes, and a NaN is never == anything. */
static int same_f(float a, float b)
{
    return bits(a) == bits(b);
}

static int same_fs(const float *a, const float *b, int n)
{
    int i;
    for (i = 0; i < n; i++)
        if (!same_f(a[i], b[i]))
            return 0;
    return 1;
}

/* ---- the awkward floats ------------------------------------------------- */

/* Not const: the subnormal is filled in at run time (ldexpf), because a
 * literal below FLT_MIN is a warning on clang however representable it is. */
static float awkward[] = {
    0.1f, 1e-5f, -0.0f, 123456.79f, FLT_MAX, -FLT_MAX, FLT_MIN,
    1.17549435e-38f, 0.0f /* the subnormal, set in main */, 0.00012f, 0.3f, 1.0f / 3.0f,
    16777217.0f, 3.0e38f, 1e-30f, 256.0f, -1.5f, 0.5f, 100000.0f,
    1024.0f, 655.36f, 0.0f
};
#define N_AWKWARD ((int)(sizeof awkward / sizeof awkward[0]))

/* ---- .str --------------------------------------------------------------- */

static ez2_str_key make_key(int frame, int i)
{
    ez2_str_key k;
    int j;

    memset(&k, 0, sizeof k);
    k.framenum = frame;
    k.frametype = i & 1;
    k.pos[0] = awkward[i % N_AWKWARD];
    k.pos[1] = awkward[(i + 1) % N_AWKWARD];
    for (j = 0; j < 4; j++) k.uv0[j] = awkward[(i + 2 + j) % N_AWKWARD];
    for (j = 0; j < 4; j++) k.uv1[j] = awkward[(i + 6 + j) % N_AWKWARD];
    for (j = 0; j < 8; j++) k.quad[j] = awkward[(i + 10 + j) % N_AWKWARD];
    k.texture_id = (float)i;
    k.anim_type = i % 6;
    k.anim_delta = (i % 3 == 0) ? from_bits(0x7f800000u)      /* +inf */
                 : (i % 3 == 1) ? awkward[(i + 3) % N_AWKWARD]
                 : from_bits(0xffc00000u);                     /* the x87 NaN */
    k.rotation = awkward[(i + 18) % N_AWKWARD];
    for (j = 0; j < 4; j++) k.color[j] = (float)(255 - i * 7 - j);
    k.src_blend = 5;
    k.dst_blend = 6;
    k.stage_mode = (i == 2) ? 13 : 0;
    return k;
}

static void test_str(void)
{
    ez2_str s, back;
    ez2_str_layer layers[2];
    char tex0[2][EZ2_STR_NAME], tex1[1][EZ2_STR_NAME];
    ez2_str_key keys0[N_AWKWARD], keys1[2];
    char *text = 0;
    size_t tn = 0;
    int rc, i, ok;

    memset(&s, 0, sizeof s);
    memset(layers, 0, sizeof layers);
    memset(tex0, 0, sizeof tex0);
    memset(tex1, 0, sizeof tex1);
    s.variant = EZ2_STR_V148;
    s.fps = 60;
    s.frame_count = 300;
    s.layer_count = 2;
    s.layers = layers;
    strcpy(tex0[0], "title.bmp");
    strcpy(tex0[1], "a \"quoted\" name\\with backslash");
    strcpy(tex1[0], "");
    layers[0].texture_count = 2; layers[0].textures = tex0;
    layers[0].key_count = N_AWKWARD; layers[0].keys = keys0;
    layers[1].texture_count = 1; layers[1].textures = tex1;
    layers[1].key_count = 2; layers[1].keys = keys1;
    for (i = 0; i < N_AWKWARD; i++)
        keys0[i] = make_key(i * 10, i);
    keys1[0] = make_key(0, 3);
    keys1[1] = make_key(299, 4);
    keys1[1].framenum = -1;                      /* a u32 0xffffffff, as an int */
    keys1[1].anim_delta = from_bits(0x7fc12345u); /* a NaN with a payload */
    keys1[1].rotation = from_bits(0xff800000u);   /* -inf */

    rc = ez2_str_to_json(&s, &text, &tn);
    check(rc == 0 && text && tn == strlen(text), "a clip serialises");
    if (rc != 0)
        return;
    check(strstr(text, "\"format\": \"str\"") != 0, "and says it is a clip");
    check(strstr(text, "\"anim_delta\": \"inf\"") != 0, "+inf is the string \"inf\"");
    check(strstr(text, "\"anim_delta\": \"nan\"") != 0,
          "the 0xffc00000 NaN is the string \"nan\"");
    check(strstr(text, "\"nan#0x7fc12345\"") != 0, "another NaN spells its bits");
    check(strstr(text, "\"rotation\": \"-inf\"") != 0, "-inf too");
    check(strstr(text, "0.1,") != 0 || strstr(text, "0.1]") != 0,
          "0.1f is written as 0.1, not 0.100000001");
    check(strstr(text, "123456.79") != 0, "123456.79f keeps its 8 digits");
    check(strstr(text, "-0,") != 0 || strstr(text, "-0]") != 0, "-0.0f keeps its sign");
    check(strstr(text, "\"framenum\": -1,") != 0, "an int field is signed");
    check(strstr(text, "\\\"quoted\\\"") != 0 && strstr(text, "\\\\with") != 0,
          "quotes and backslashes in a name are escaped");
    check(strstr(text, "\"variant\"") == 0 || strstr(text, "\"rects\"") == 0,
          "an STRM clip shows no rects field");

    rc = ez2_str_from_json(text, tn, &back);
    check(rc == 0, "and parses back");
    if (rc != 0) {
        printf("      %s\n", ez2_clipjson_detail());
        free(text);
        return;
    }
    check(back.variant == EZ2_STR_V148 && back.fps == 60 && back.frame_count == 300 &&
          back.layer_count == 2, "header fields");
    check(back.layers[0].texture_count == 2 &&
          strcmp(back.layers[0].textures[0], "title.bmp") == 0 &&
          strcmp(back.layers[0].textures[1], tex0[1]) == 0 &&
          back.layers[1].texture_count == 1 && back.layers[1].textures[0][0] == 0,
          "texture names, escapes and the empty name");
    check(back.layers[0].key_count == N_AWKWARD && back.layers[1].key_count == 2,
          "key counts");
    ok = 1;
    for (i = 0; i < N_AWKWARD + 2; i++) {
        const ez2_str_key *a = i < N_AWKWARD ? &keys0[i] : &keys1[i - N_AWKWARD];
        const ez2_str_key *b = i < N_AWKWARD ? &back.layers[0].keys[i]
                                             : &back.layers[1].keys[i - N_AWKWARD];
        int same = a->framenum == b->framenum && a->frametype == b->frametype &&
                   same_fs(a->pos, b->pos, 2) && same_fs(a->uv0, b->uv0, 4) &&
                   same_fs(a->uv1, b->uv1, 4) && same_fs(a->quad, b->quad, 8) &&
                   same_f(a->texture_id, b->texture_id) && a->anim_type == b->anim_type &&
                   same_f(a->anim_delta, b->anim_delta) && same_f(a->rotation, b->rotation) &&
                   same_fs(a->color, b->color, 4) && a->src_blend == b->src_blend &&
                   a->dst_blend == b->dst_blend && a->stage_mode == b->stage_mode;
        if (!same) {
            printf("      key %d differs\n", i);
            ok = 0;
        }
    }
    check(ok, "every field of every key is bit-identical, awkward floats included");
    ez2_str_free(&back);

    /* the whole thing also survives the binary writer, i.e. what from-json
     * builds is what the encoder accepts */
    {
        unsigned char *enc = 0, *enc2 = 0;
        size_t en = 0, en2 = 0;
        rc = ez2_str_from_json(text, tn, &back);
        check(rc == 0 && ez2_str_encode(&s, &enc, &en) == 0 &&
              ez2_str_encode(&back, &enc2, &en2) == 0 && en == en2 &&
              memcmp(enc, enc2, en) == 0,
              "the original and the JSON-parsed copy encode to the same bytes");
        free(enc);
        free(enc2);
        ez2_str_free(&back);
    }
    free(text);

    /* the failure modes a hand editor hits */
    {
        const char *typo = "{\"format\": \"str\", \"layers\": [{\"textures\": [], "
                           "\"keys\": [{\"colour\": [1, 2, 3, 4]}]}]}";
        const char *other = "{\"format\": \"scr\", \"sections\": []}";
        const char *minimal = "{\"format\": \"str\", \"layers\": [{\"textures\": [\"x.bmp\"], "
                              "\"keys\": [{\"pos\": [320, 240]}]}]}";
        rc = ez2_str_from_json(typo, strlen(typo), &back);
        check(rc == EZ2_CLIPJSON_ERR_SHAPE &&
              strstr(ez2_clipjson_detail(), "layers[0].keys[0]") != 0 &&
              strstr(ez2_clipjson_detail(), "colour") != 0,
              "a misspelt field is an error that names the key and the field");
        rc = ez2_str_from_json(other, strlen(other), &back);
        check(rc == EZ2_CLIPJSON_ERR_FORMAT, "a scene document is refused by a clip reader");
        rc = ez2_str_from_json("nope", 4, &back);
        check(rc == EZ2_CLIPJSON_ERR_SYNTAX, "non-JSON is a syntax error");
        rc = ez2_str_from_json(minimal, strlen(minimal), &back);
        check(rc == 0 && back.variant == EZ2_STR_V148 && back.layer_count == 1 &&
              back.layers[0].key_count == 1 && back.layers[0].keys[0].pos[0] == 320.0f &&
              back.layers[0].keys[0].anim_delta == 0.0f,
              "a minimal hand-written clip defaults what it does not name");
        if (rc == 0)
            ez2_str_free(&back);
        check(ez2_clipjson_probe(minimal, strlen(minimal)) == EZ2_CLIPJSON_STR &&
              ez2_clipjson_probe(other, strlen(other)) == EZ2_CLIPJSON_SCR &&
              ez2_clipjson_probe("[1]", 3) == EZ2_CLIPJSON_NONE,
              "the probe reads the format field");
    }
}

/* ---- .scr --------------------------------------------------------------- */

static void test_scr(void)
{
    ez2_scr s, back;
    ez2_scr_event ev[5];
    char *text = 0;
    size_t tn = 0;
    int rc, i;

    memset(&s, 0, sizeof s);
    memset(ev, 0, sizeof ev);
    s.has_magic = 1;
    s.head[0] = 1; s.head[1] = 0;
    s.count = 5;
    s.events = ev;
    /* built out of section order on purpose: section 4 first, then section
     * 0's three, then section 9 - the text form must group them */
    ev[0].tick = 30;   ev[0].type = EZ2_SCR_CLIP;    ev[0].section = 4; strcpy(ev[0].name, "once");
    ev[1].tick = 120;  ev[1].type = EZ2_SCR_LOOP;    ev[1].section = 0; strcpy(ev[1].name, "loopclip");
    ev[2].tick = 240;  ev[2].type = EZ2_SCR_FLAG;    ev[2].section = 0; strcpy(ev[2].name, "sun.bmp");
    for (i = 0; i < 28; i++) ev[2].deco[i] = (unsigned char)(0x80 + i);
    ev[2].deco[27] = 0xff;
    ev[3].tick = 600;  ev[3].type = EZ2_SCR_CONTROL; ev[3].section = 0;
    ev[4].tick = 0xfffffff0u; ev[4].type = EZ2_SCR_CLOTH; ev[4].section = 9;
    strcpy(ev[4].name, "back-heart.bmp");

    rc = ez2_scr_to_json(&s, &text, &tn);
    check(rc == 0 && text, "a scene serialises");
    if (rc != 0)
        return;
    check(strstr(text, "\"format\": \"scr\"") != 0, "and says it is a scene");
    check(strstr(text, "\"type\": \"loop\"") != 0 && strstr(text, "\"type\": \"flag\"") != 0 &&
          strstr(text, "\"type\": \"control\"") != 0 && strstr(text, "\"type\": \"cloth\"") != 0 &&
          strstr(text, "\"type\": \"clip\"") != 0, "the five record types are words");
    check(strstr(text, "\"tick\": -16") != 0, "a tick is signed, as the engine compares it");
    check(strstr(text, "\"deco\": [128, 129") != 0, "the deco bytes are listed");
    check(strstr(text, "\"type\": \"control\"}") != 0, "a control record has no name");
    check(strstr(text, "\"head\": [1, 0]") != 0, "the head words are kept");

    rc = ez2_scr_from_json(text, tn, &back);
    check(rc == 0, "and parses back");
    if (rc != 0) {
        printf("      %s\n", ez2_clipjson_detail());
        free(text);
        return;
    }
    check(back.has_magic == 1 && back.is_vcqf == 0 && back.head[0] == 1 && back.head[1] == 0,
          "magic and head");
    check(back.count == 5 && back.section_count[0] == 3 && back.section_count[4] == 1 &&
          back.section_count[9] == 1 && back.section_count[1] == 0, "section counts");
    /* section-major order now, as a parsed file would be */
    check(back.count == 5 &&
          back.events[0].section == 0 && back.events[0].tick == 120 &&
          back.events[0].type == EZ2_SCR_LOOP && strcmp(back.events[0].name, "loopclip") == 0 &&
          back.events[1].type == EZ2_SCR_FLAG && strcmp(back.events[1].name, "sun.bmp") == 0 &&
          memcmp(back.events[1].deco, ev[2].deco, 28) == 0 &&
          back.events[2].type == EZ2_SCR_CONTROL && back.events[2].name[0] == 0 &&
          back.events[3].section == 4 && back.events[3].type == EZ2_SCR_CLIP &&
          back.events[4].section == 9 && back.events[4].tick == 0xfffffff0u &&
          strcmp(back.events[4].name, "back-heart.bmp") == 0,
          "every record, grouped by section, deco verbatim");
    {
        int k, zero = 1;
        for (k = 0; k < 28; k++)
            zero = zero && back.events[0].deco[k] == 0 && back.events[2].deco[k] == 0;
        check(zero, "a clip or control record's deco is zero");
    }
    {
        unsigned char *enc = 0, *enc2 = 0;
        size_t en = 0, en2 = 0;
        check(ez2_scr_encode(&s, &enc, &en) == 0 && ez2_scr_encode(&back, &enc2, &en2) == 0 &&
              en == en2 && memcmp(enc, enc2, en) == 0,
              "the original and the JSON-parsed copy encode to the same bytes");
        free(enc);
        free(enc2);
    }
    ez2_scr_free(&back);
    free(text);

    /* the refusals and the hand-written shapes */
    {
        const char *short_form = "{\"format\": \"scr\", \"sections\": [[{\"tick\": 0, "
                                 "\"type\": 3, \"name\": \"back\"}]]}";
        const char *bad_type = "{\"format\": \"scr\", \"sections\": [[{\"tick\": 0, "
                               "\"type\": \"flags\", \"name\": \"x\"}]]}";
        const char *eleven = "{\"format\": \"scr\", \"sections\": [[],[],[],[],[],[],[],[],[],[],[]]}";
        ez2_scr hl;

        memset(&hl, 0, sizeof hl);
        rc = ez2_scr_to_json(&hl, &text, &tn);
        check(rc == EZ2_CLIPJSON_ERR_UNWRITABLE, "a headerless scene has no JSON form");

        rc = ez2_scr_from_json(short_form, strlen(short_form), &back);
        check(rc == 0 && back.count == 1 && back.events[0].type == EZ2_SCR_LOOP &&
              back.head[0] == 1 && back.head[1] == 1 && back.section_count[9] == 0,
              "one section written, nine implied; type as a number; head defaults {1, 1}");
        if (rc == 0) {
            unsigned char *enc = 0;
            size_t en = 0;
            check(ez2_scr_encode(&back, &enc, &en) == 0 && en == 12 + 80 + 136,
                  "and it encodes to a one-record SCR0");
            free(enc);
            ez2_scr_free(&back);
        }
        rc = ez2_scr_from_json(bad_type, strlen(bad_type), &back);
        check(rc == EZ2_CLIPJSON_ERR_SHAPE &&
              strstr(ez2_clipjson_detail(), "sections[0][0].type") != 0,
              "an unknown type word is an error with a location");
        rc = ez2_scr_from_json(eleven, strlen(eleven), &back);
        check(rc == EZ2_CLIPJSON_ERR_SHAPE, "eleven sections is an error");
    }
}

/* Every awkward float, alone, through the text form: the per-value check the
 * writer does is what this trusts, so exercise it on the values the sweep
 * over the library would only meet by luck. */
static void test_floats(void)
{
    int i, ok = 1;

    for (i = 0; i < N_AWKWARD; i++) {
        ez2_str s, back;
        ez2_str_layer L;
        ez2_str_key k;
        char *text = 0;
        size_t tn = 0;

        memset(&s, 0, sizeof s);
        memset(&L, 0, sizeof L);
        memset(&k, 0, sizeof k);
        k.rotation = awkward[i];
        L.key_count = 1; L.keys = &k;
        s.layer_count = 1; s.layers = &L; s.fps = 60;
        if (ez2_str_to_json(&s, &text, &tn) != 0 ||
            ez2_str_from_json(text, tn, &back) != 0) {
            printf("      float %d does not round-trip at all\n", i);
            ok = 0;
            free(text);
            continue;
        }
        if (!same_f(back.layers[0].keys[0].rotation, awkward[i])) {
            printf("      float %d: 0x%08x came back as 0x%08x\n", i, bits(awkward[i]),
                   bits(back.layers[0].keys[0].rotation));
            ok = 0;
        }
        /* a finite float is a NUMBER in the text, never a bit string */
        if (strstr(text, "\"rotation\": \"") != 0) {
            printf("      float %d was written as a string\n", i);
            ok = 0;
        }
        ez2_str_free(&back);
        free(text);
    }
    check(ok, "each awkward float round-trips bit-exact as a plain JSON number");
}

int main(void)
{
    awkward[8] = ldexpf(1.0f, -133);       /* ~9.2e-41, a subnormal */
    test_floats();
    test_str();
    test_scr();
    printf("%s\n", failures ? "FAILURES" : "all ok");
    return failures ? 1 : 0;
}
