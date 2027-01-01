/* ez2play/scorebar.c - the scores a card's player sees in the song select.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * THE PORT'S OWN (the owner, 2027-01-01): with a card in, FX4 has this window in place of
 * the machine's top five: the machine's best, one's own, and those of up to three rivals,
 * who are chosen on the card reader. Each has its letter, and a rival how far ahead or
 * behind they are. It is made as the result's rank and the tempo are (rankbar.c,
 * bpmbar.c), of the result panel's edges, its digits and its letters, and it comes in as
 * the top five does. Which scores they are is cards.c's to say.
 *
 * Without a card the top five is the game's own, with the letters beside it. */
#include "ez2play.h"

#define SR(lit) screen_role_ref(spec, (lit))

#define W        186.0f
#define RIGHT    633.0f                 /* where it stands at rest, and its upper edge */
#define TOP      127.0f
#define IN       9.0f
#define HEAD     5.0f
#define ROW      37.0f
#define ROW_6    31.0f                  /* with six of them: as high as five */
#define LETTER   30.0f
#define UP       4                      /* the lettering's size against the screen's */
#define WORD_W   96
#define WORD_H   16
#define LIGHT    0x3fceea
#define MACHINE  0xffd21a
#define RIVAL    0xff8f5a
#define AHEAD    0xff9a3c               /* the rival is; behind: */
#define BEHIND   0x5dffa8

static struct {
    int        loaded;
    EzTexture *mask, *art, *digit[10], *letter[11], *letter_m[11], *none;
    char       name[SCORE_ROWS][EZ2_RANK_NAME + 1], tag[SCORE_ROWS][64];
    EzTexture *names[SCORE_ROWS], *tags[SCORE_ROWS];
} B;

static EzTexture *words(const char *text, int cap)
{
    unsigned char *rgb = (unsigned char *)calloc((size_t)(WORD_W * UP) * (WORD_H * UP), 3);
    char face[1024];
    const char *c;
    EzTexture *t = 0;
    int cjk = 0;

    for (c = text; *c; c++)
        cjk |= (unsigned char)*c >= 0xe0;
    if (rgb && ez2_ttf_find(face, sizeof face) && (!cjk || ez2_ttf_find_cjk(face, sizeof face, 1)) &&
        ez2_ttf_render_box(face, text, rgb, WORD_W * UP, WORD_H * UP, UP, 12 * UP, cap * UP, 2, (WORD_W - 2) * UP))
        t = rankbar_lettering(rgb, WORD_W * UP, WORD_H * UP, 0);
    free(rgb);
    return t;
}

/* The result's letters, which are 128 across. */
static void letters_load(const struct ez2_screen_spec *spec)
{
    static const char *const kLetter[11] = { "f", "e", "d", "c", "b", "a", "s", "s1", "s2", "s3", "s4" };
    char name[64];
    int i;

    for (i = 0; i < 11; i++) {
        snprintf(name, sizeof name, SR("system\\Result\\Rank\\rank_%s.abm"), kLetter[i]);
        B.letter[i] = screen_texture_load(spec, name);
        snprintf(name, sizeof name, SR("system\\Result\\Rank\\rank_%s_m.abm"), kLetter[i]);
        B.letter_m[i] = screen_texture_load(spec, name);
    }
}

static const char *said(const char *key, const char *or)
{
    const char *w = ez2_textspec_string(key);

    return w ? w : or;
}

/* What a line is, and of which chart where there are two. */
static void label(const ScoreRow *r, char out[64])
{
    static const char *const kDiff[4][2] = { { "diff.nm", "NM" }, { "diff.hd", "HD" }, { "diff.shd", "SHD" }, { "diff.ex", "EX" } };
    const char *w = r->kind == 0 ? said("select.machine_best", "MACHINE BEST") : r->kind == 2 ? said("select.rival", "RIVAL")
                  : r->side < 0 ? said("select.your_best", "YOUR BEST")
                  : r->side ? said("select.best_2p", "2P BEST") : said("select.best_1p", "1P BEST");

    if (r->tier >= 0 && r->tier < 4)
        snprintf(out, 64, "%s  %s", w, said(kDiff[r->tier][0], kDiff[r->tier][1]));
    else
        snprintf(out, 64, "%s", w);
}

static void load(const struct ez2_screen_spec *spec)
{
    char name[64];
    int i;

    B.mask = screen_texture_load(spec, SR("system\\Result\\TT_Result_Main_p_m.bmp"));
    B.art = screen_texture_load(spec, SR("system\\Result\\TT_Result_Main_p.bmp"));
    for (i = 0; i < 10; i++) {
        snprintf(name, sizeof name, "system\\Result\\Font\\SmlFnt_%d.abm", i);
        B.digit[i] = screen_texture_load(spec, SR(name));
    }
    B.none = words(said("select.no_score", "NO SCORE"), 7);
}

static void ready(const struct ez2_screen_spec *spec, int all)
{
    if (!(B.loaded & 1))
        letters_load(spec);
    if (all && !(B.loaded & 2))
        load(spec);
    B.loaded |= all ? 3 : 1;
}

void scorebar_close(void)
{
    EzTexture **const t[5] = { B.digit, B.letter, B.letter_m, B.tags, B.names };
    static const int n[5] = { 10, 11, 11, SCORE_ROWS, SCORE_ROWS };
    int i, k;

    for (i = 0; i < 5; i++)
        for (k = 0; k < n[i]; k++)
            if (t[i][k]) ezTextureFree(t[i][k]);
    if (B.none) ezTextureFree(B.none);
    if (B.mask) ezTextureFree(B.mask);
    if (B.art) ezTextureFree(B.art);
    memset(&B, 0, sizeof B);
}

static unsigned grey(float a)
{
    const unsigned v = (unsigned)(a * 255.0f);

    return v << 24 | v << 16 | v << 8 | v;
}

void scorebar_letter(const struct ez2_screen_spec *spec, int grade, float x, float y, float size, float light)
{
    ready(spec, 0);
    if (grade < 1 || grade > 11 || light <= 0.0f)
        return;
    if (B.letter_m[grade - 1]) {
        ezBindTexture(0, B.letter_m[grade - 1]);
        ezSetBlend(9, 6);
        ezDrawTex(B.letter_m[grade - 1], x, y, size, size, grey(light));
    }
    if (B.letter[grade - 1]) {
        ezBindTexture(0, B.letter[grade - 1]);
        ezSetBlend(2, 2);
        ezDrawTex(B.letter[grade - 1], x, y, size, size, grey(light));
    }
}

/* Up to `right`; the digits' ink is 11 high, from y + 2. `sign`: a plus or a minus before it. */
static void number(int n, int sign, float right, float y, float size, unsigned rgb)
{
    char s[16];
    int i, k;
    const float step = 9.0f * size;

    snprintf(s, sizeof s, "%d", n);
    k = (int)strlen(s);
    for (i = 0; i < k; i++) {
        EzTexture *t = B.digit[s[i] - '0'];

        ezBindTexture(0, t);
        if (t)
            ezDrawTex(t, right - step * (float)(k - i) - 3.0f * size, y, 16.0f * size, 16.0f * size, rgb);
    }
    if (sign) {
        const float x = right - step * (float)k - 7.0f, m = y + 8.0f * size;

        ezBindTexture(0, 0);
        ezDrawRect(x, m - 0.5f, x + 5.0f, m + 0.5f, rgb);
        if (sign > 0) {
            ezDrawRect(x + 2.0f, m - 2.5f, x + 3.0f, m - 0.5f, rgb);
            ezDrawRect(x + 2.0f, m + 0.5f, x + 3.0f, m + 2.5f, rgb);
        }
    }
}

/* The result's panel, its edges kept: a clear strip of it is drawn out between them. */
static void window(EzTexture *t, float x, float y, float h, int src, int dst, unsigned argb)
{
    static const float col[2][4] = { { 211, 360, 0, W - 20.0f }, { 571, 20, W - 20.0f, 20 } };
    const float row[3][4] = { { 3, 30, 0, 30 }, { 90, 8, 30, h - 50.0f }, { 248, 20, h - 20.0f, 20 } };
    int i, k;

    if (!t)
        return;
    ezBindTexture(0, t);
    ezSetBlend(src, dst);
    for (k = 0; k < 3; k++)
        for (i = 0; i < 2; i++) {
            const float l = x + col[i][2], u = y + row[k][2], r = l + col[i][3], b = u + row[k][3];
            const float xy[8] = { l, u, r, u, r, b, l, b };
            const float uv[4] = { col[i][0] / 1024.0f, row[k][0] / 512.0f, col[i][1] / 1024.0f, row[k][1] / 512.0f };

            ezDrawQuad(xy, uv, argb);
        }
}

static void word(EzTexture *t, float x, float y, unsigned argb)
{
    if (!t)
        return;
    ezBindTexture(0, t);
    ezDrawTex(t, x - 1.0f, y, (float)WORD_W, (float)WORD_H, argb);
}

void scorebar_draw(const struct ez2_screen_spec *spec, const ScoreRow *row, int n, float in, float light)
{
    const float pitch = n > 5 ? ROW_6 : ROW, up = n > 5 ? 3.0f : 0.0f, letter = LETTER - up;
    const float h = HEAD * 2.0f + pitch * (float)n, x = (float)(int)(RIGHT - W + (1.0f - in) * (W + 40.0f) + 0.5f);
    const unsigned a = (unsigned)(light * 255.0f) << 24;
    int i, src, dst;

    if (n <= 0 || light <= 0.0f)
        return;
    ready(spec, 1);
    ezGetBlend(&src, &dst);
    ezSetCombiner(0);
    window(B.mask, x, TOP, h, 9, 6, grey(light));
    window(B.mask, x, TOP, h, 9, 6, grey(light));       /* the disc is under it: darker than one makes it */
    window(B.art, x, TOP, h, 2, 2, grey(light));
    for (i = 0; i < n; i++) {
        const ScoreRow *r = &row[i];
        const float y = TOP + HEAD + pitch * (float)i, nums = x + W - IN - LETTER - 5.0f;
        const unsigned c = r->kind == 0 ? MACHINE : r->kind == 1 ? LIGHT : RIVAL;
        char tag[64];

        label(r, tag);
        if (strcmp(B.tag[i], tag) != 0 || !B.tags[i]) {
            if (B.tags[i]) ezTextureFree(B.tags[i]);
            snprintf(B.tag[i], sizeof B.tag[i], "%s", tag);
            B.tags[i] = words(tag, 7);
        }
        if (strcmp(B.name[i], r->name) != 0 || !B.names[i]) {
            if (B.names[i]) ezTextureFree(B.names[i]);
            snprintf(B.name[i], sizeof B.name[i], "%s", r->name);
            B.names[i] = words(r->name, 9);
        }
        ezBindTexture(0, 0);
        ezSetBlend(5, 6);
        if (r->kind == 1)
            ezDrawRect(x + 1.0f, y + 1.0f, x + W - 2.0f, y + pitch - 1.0f, (unsigned)(light * 38.0f) << 24 | LIGHT);
        if (i)
            ezDrawRect(x + IN, y - 0.5f, x + W - IN, y + 0.5f, (unsigned)(light * 200.0f) << 24 | 0x1c4a62);
        ezDrawRect(x + 2.0f, y + 6.0f, x + 4.0f, y + pitch - 6.0f, a | c);
        word(B.tags[i], x + IN, y + 1.0f - up / 3.0f, a | c);
        word(B.names[i], x + IN, y + 16.0f - up, a | 0xffffff);
        if (!r->score) {
            word(B.none, nums - 50.0f, y + 15.0f - up, a | 0x6d8796);
            continue;
        }
        ezSetBlend(2, 2);
        number(r->score, 0, nums, y + 16.0f - up, 1.0f, rankbar_lit(0xffffff, light));
        if (r->ahead)
            number(r->ahead < 0 ? -r->ahead : r->ahead, r->ahead < 0 ? -1 : 1, nums, y + 3.0f - up / 1.5f, 0.75f,
                   rankbar_lit(r->ahead > 0 ? AHEAD : BEHIND, light));
        scorebar_letter(spec, r->grade, x + W - IN - LETTER + 2.0f, y + 3.0f - up / 3.0f, letter, light);
    }
    ezBindTexture(0, 0);
    ezSetBlend(src, dst);
}
