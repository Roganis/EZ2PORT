/* ez2play/rankbar.c - the rank on the result screen.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * THE PORT'S OWN (the owner, 2026-12-26): what the song brought to the rank its
 * player's card has (ez2/skill.h), in a window under the score panel. It is made of the
 * game's own pictures: the panel's upper and lower edge put together, and its digits.
 * Alone it is as wide as the panel; in a battle each side has one under its grade,
 * beside the option icons. Three numbers, each under its word: what the song is worth by
 * itself, what it added, and the rank, which counts up from what it was. The line
 * at its foot is the way to the next colour: it fills with them, and starts again in the
 * new one.
 *
 * A NEW COLOUR has a banner before the screen goes, moved as the battle's "1P WIN"
 * (battle_result_1p.str): a band of light opens and trembles, the word comes in from
 * the right in the old colour, and a sweep leaves it in the new one. After a battle it
 * follows the winner's, on the side whose card it is.
 *
 * Nothing is drawn for a play that is in no rank, so without a card the
 * screen is the original's. */
#include <math.h>
#include "ez2play.h"
#include "../../ez2/skill.h"

#define SR(lit) screen_role_ref(spec, (lit))

#define OPEN_AT   95                    /* once the panel stands */
#define OPEN_FOR  14
#define COUNT_AT  128
#define COUNT_FOR 45
#define FLASH_FOR 30
#define UP        4                     /* the lettering's size against the screen's */
#define LABEL_W   64
#define LABEL_H   20

/* Where the window is cut from the panel's picture (1024x512), and where it stands. */
typedef struct {
    const char *mask, *art, *digit;
    float       x[2], y, w;             /* each side's */
    struct { float u, v, w, h, x, y; } cut[4];
    int         cuts;
    float       pad_l, pad_r, word, num, line, line_in, cap, widest;
    unsigned    ink;                    /* the panel's words' */
    float       in, in_h;               /* the glass inside the frame */
} Window;

static const Window kOne = {
    "system\\Result\\TT_Result_Main_p_m.bmp", "system\\Result\\TT_Result_Main_p.bmp",
    "system\\Result\\Font\\SmlFnt_%c.abm",
    { 233.0f, 233.0f }, 380.0f, 380.0f,
    { { 211, 3, 380, 20, 0, 0 }, { 211, 248, 380, 20, 0, 20 } }, 2,
    23.0f, 31.0f, -1.0f, 18.0f, 38.0f, 2.0f, 7.0f, 64.0f, 0x3fceea, 2.0f, 38.0f
};
/* the left half of player 1's frame and the right half of player 2's */
static const Window kTwo = {
    "system\\Result\\Battle\\TT_Battle_Result_p_m.bmp", "system\\Result\\Battle\\TT_Battle_Result_p.bmp",
    "system\\Result\\Battle\\SmlFnt_%c.abm",
    { 29.0f, 415.0f }, 377.0f, 196.0f,
    { { 220, 81, 98, 22, 0, 0 }, { 704, 81, 98, 22, 98, 0 }, { 220, 324, 98, 34, 0, 22 }, { 704, 324, 98, 34, 98, 22 } }, 4,
    15.0f, 15.0f, 4.0f, 23.0f, 40.0f, 14.0f, 6.0f, 49.0f, 0x17dfe8, 10.0f, 36.0f
};

static struct {
    const Window *win;
    EzTexture *digit[10], *mask, *art, *label[3];
    int        label_w[3];
    int        tier[EZ2_PLAYERS], flash[EZ2_PLAYERS];
    EzTexture *up[3];                   /* the banner's word: its edge, its black, its face */
    int        from[EZ2_PLAYERS], to[EZ2_PLAYERS];
} B;

/* White letters, their edge in the alpha. */
EzTexture *rankbar_lettering(const unsigned char *rgb, int w, int h, int *right)
{
    unsigned char *rgba = (unsigned char *)malloc((size_t)w * (size_t)h * 4);
    EzTexture *t;
    int i;

    if (!rgba)
        return 0;
    for (i = 0; i < w * h; i++) {
        rgba[i * 4] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 0xff;
        rgba[i * 4 + 3] = rgb[i * 3];
        if (right && rgb[i * 3] && i % w > *right)
            *right = i % w;
    }
    t = ezTextureFromPixels(rgba, w, h);
    free(rgba);
    return t;
}

/* "RANK UP" in the slant of the game's "1P WIN", 46 high, as convex pieces (upright
 * here; word_far leans them), and the streaks the letters trail. */
#define WORD_W 512
#define WORD_H 64
#define WORD_X 3                        /* the pictures' size against the screen's */
#define LEAN   0.42f
static const float kWord[][8] = {
    /* R */ { 0, 0, 60, 0, 60, 10, 0, 10 }, { 0, 0, 15, 0, 15, 46, 0, 46 }, { 46, 0, 60, 0, 60, 30, 46, 30 },
            { 0, 20, 60, 20, 60, 30, 0, 30 }, { 22, 30, 41, 30, 62, 46, 43, 46 },
    /* A */ { 70, 0, 130, 0, 130, 10, 70, 10 }, { 70, 0, 85, 0, 85, 46, 70, 46 }, { 115, 0, 130, 0, 130, 46, 115, 46 },
            { 70, 22, 130, 22, 130, 32, 70, 32 },
    /* N */ { 140, 0, 200, 0, 200, 10, 140, 10 }, { 140, 0, 155, 0, 155, 46, 140, 46 }, { 185, 0, 200, 0, 200, 46, 185, 46 },
    /* K */ { 210, 0, 225, 0, 225, 46, 210, 46 }, { 222, 18, 252, 0, 272, 0, 236, 26 }, { 228, 20, 240, 14, 272, 46, 252, 46 },
    /* U */ { 304, 0, 319, 0, 319, 46, 304, 46 }, { 349, 0, 364, 0, 364, 46, 349, 46 }, { 304, 36, 364, 36, 364, 46, 304, 46 },
    /* P */ { 374, 0, 434, 0, 434, 10, 374, 10 }, { 374, 0, 389, 0, 389, 46, 374, 46 }, { 420, 0, 434, 0, 434, 30, 420, 30 },
            { 374, 20, 434, 20, 434, 30, 374, 30 }
};
static const float kStreak[][3] = { { -26, 40, 14 }, { -12, 6, 10 }, { 440, 22, 26 }, { 436, 38, 20 }, { 276, 28, 22 }, { 64, 40, 18 } };

/* How far (x, y) is outside the nearest piece; inside it is below nought. */
static float word_far(float x, float y)
{
    float best = 99.0f;
    size_t i;
    int k;

    for (i = 0; i < sizeof kWord / sizeof *kWord; i++) {
        const float *q = kWord[i];
        float in = -99.0f, out = 1e9f;

        for (k = 0; k < 4; k++) {
            const int m = (k + 1) & 3;
            const float ay = q[k * 2 + 1], by = q[m * 2 + 1];
            const float ax = q[k * 2] + (46.0f - ay) * LEAN, bx = q[m * 2] + (46.0f - by) * LEAN;
            const float ex = bx - ax, ey = by - ay, len = ex * ex + ey * ey, px = x - ax, py = y - ay;
            const float side = (ey * px - ex * py) / sqrtf(len);
            float u = (px * ex + py * ey) / len, dx, dy;

            u = u < 0.0f ? 0.0f : u > 1.0f ? 1.0f : u;
            dx = px - ex * u;
            dy = py - ey * u;
            in = side > in ? side : in;
            out = dx * dx + dy * dy < out ? dx * dx + dy * dy : out;
        }
        out = in <= 0.0f ? in : sqrtf(out);
        best = out < best ? out : best;
    }
    return best;
}

static unsigned char edge(float far)    /* the cover of a pixel whose middle is `far` outside */
{
    const float a = 0.5f - far * WORD_X;

    return (unsigned char)(a <= 0.0f ? 0 : a >= 1.0f ? 255 : (int)(a * 255.0f + 0.5f));
}

static void word_make(void)
{
    enum { W = WORD_W * WORD_X, H = WORD_H * WORD_X };
    unsigned char *rgba[3];
    int i, x, y;

    for (i = 0; i < 3; i++)
        rgba[i] = (unsigned char *)malloc((size_t)W * H * 4);
    for (y = 0; y < H && rgba[0] && rgba[1] && rgba[2]; y++)
        for (x = 0; x < W; x++) {
            /* the word's own origin is at 32,9 of its picture */
            const float wx = ((float)x + 0.5f) / WORD_X - 32.0f, wy = ((float)y + 0.5f) / WORD_X - 9.0f;
            const float far = word_far(wx, wy), v = wy / 46.0f;
            unsigned char *o = rgba[0] + (y * W + x) * 4, *b = rgba[1] + (y * W + x) * 4, *f = rgba[2] + (y * W + x) * 4;
            /* full above, dark at the foot, as the game's */
            const float light = v < 0.55f ? 1.0f : v < 1.0f ? 1.55f - v : 0.55f;
            float line = 99.0f;
            size_t k;

            for (k = 0; k < sizeof kStreak / sizeof *kStreak; k++) {
                const float sx = wx - kStreak[k][0] - (46.0f - kStreak[k][1]) * LEAN, dy = wy - kStreak[k][1];
                const float dx = sx < 0.0f ? -sx : sx > kStreak[k][2] ? sx - kStreak[k][2] : 0.0f;
                const float d = sqrtf(dx * dx + dy * dy) - 1.0f;

                line = d < line ? d : line;
            }
            o[0] = o[1] = o[2] = 0xff;
            o[3] = edge(far - 7.5f < line ? far - 7.5f : line);
            b[0] = b[1] = b[2] = 0x04;
            b[3] = edge(far - 5.0f);
            f[0] = f[1] = f[2] = (unsigned char)(light * 255.0f);
            f[3] = edge(far);
        }
    for (i = 0; i < 3; i++) {
        if (rgba[0] && rgba[1] && rgba[2])
            B.up[i] = ezTextureFromPixels(rgba[i], W, H);
    }
    for (i = 0; i < 3; i++)
        free(rgba[i]);
}

void rankbar_open(const struct ez2_screen_spec *spec, int duo)
{
    enum { TW = LABEL_W * UP, LH = LABEL_H * UP };
    static const char *const word[3][2] = { { "result.song_rank", "SONG RANK" }, { "result.rank_added", "RANK ADDED" },
                                            { "result.card_rank", "CARD RANK" } };
    unsigned char *rgb;
    char font[1024], name[160];
    int i;

    memset(&B, 0, sizeof B);
    B.tier[0] = B.tier[1] = -1;
    for (i = 0; i < EZ2_PLAYERS && !cards_rank_brought(i, 0, 0, 0, 0); i++)
        ;
    if (i == EZ2_PLAYERS || !ez2_ttf_find(font, sizeof font) ||
        (rgb = (unsigned char *)calloc((size_t)TW * LH, 3)) == 0)
        return;
    B.win = duo ? &kTwo : &kOne;
    for (i = 0; i < (duo ? EZ2_PLAYERS : 1); i++) {
        int was, now, max;

        if (!cards_rank_brought(i, 0, &was, &now, &max))
            continue;
        B.from[i] = ez2_skill_tier(was, max, 0, 0);
        B.to[i] = ez2_skill_tier(now, max, 0, 0);
        if (B.to[i] > B.from[i] && !B.up[0])
            word_make();
    }
    B.mask = screen_texture_load(spec, SR(B.win->mask));
    B.art = screen_texture_load(spec, SR(B.win->art));
    for (i = 0; i < 10; i++) {
        snprintf(name, sizeof name, B.win->digit, '0' + i);
        B.digit[i] = screen_texture_load(spec, SR(name));
    }
    for (i = 0; i < 3; i++) {
        const char *w = ez2_textspec_string(word[i][0]), *c;
        char face[1024];
        int cjk = 0, right = 0;

        w = w ? w : word[i][1];
        for (c = w; *c; c++)
            cjk |= (unsigned char)*c >= 0xe0;
        snprintf(face, sizeof face, "%s", font);
        if (cjk && !ez2_ttf_find_cjk(face, sizeof face, 1))
            continue;
        memset(rgb, 0, (size_t)TW * LH * 3);
        if (ez2_ttf_render_box(face, w, rgb, TW, LH, UP, 15 * UP, (int)(B.win->cap * UP), 2, (int)B.win->widest * UP))
            B.label[i] = rankbar_lettering(rgb, TW, LH, &right);
        B.label_w[i] = right / UP + 1;
    }
    free(rgb);
}

void rankbar_close(void)
{
    int i;

    for (i = 0; i < 10; i++)
        if (B.digit[i]) ezTextureFree(B.digit[i]);
    for (i = 0; i < 3; i++)
        if (B.up[i]) ezTextureFree(B.up[i]);
    if (B.mask) ezTextureFree(B.mask);
    if (B.art) ezTextureFree(B.art);
    for (i = 0; i < 3; i++)
        if (B.label[i]) ezTextureFree(B.label[i]);
    memset(&B, 0, sizeof B);
}

/* A colour for the additive blend, which knows no alpha. */
unsigned rankbar_lit(unsigned rgb, float a)
{
    return 0xff000000u | (unsigned)((float)(rgb >> 16 & 255) * a) << 16 | (unsigned)((float)(rgb >> 8 & 255) * a) << 8 |
           (unsigned)((float)(rgb & 255) * a);
}

static float letter_w(char c) { return c == '.' ? 4.0f : 9.0f; }

/* The game has no plus and no white dot among its digits, so those are drawn, in the
 * digits' own stroke. */
void rankbar_number(EzTexture *const digit[10], const char *s, int align, float x, float y, unsigned rgb)
{
    float w = 0.0f;
    int i;

    for (i = 0; s[i]; i++)
        w += letter_w(s[i]);
    x = (float)(int)(x - w * (float)align * 0.5f);
    for (i = 0; s[i]; x += letter_w(s[i++])) {
        if (s[i] >= '0' && s[i] <= '9') {
            EzTexture *t = digit[s[i] - '0'];

            ezBindTexture(0, t);
            if (t)
                ezDrawTex(t, x - 3.0f, y, 16.0f, 16.0f, rgb);
            continue;
        }
        ezBindTexture(0, 0);
        if (s[i] == '.')
            ezDrawRect(x + 1.0f, y + 11.0f, x + 3.0f, y + 13.0f, rgb);
        else {
            ezDrawRect(x, y + 7.0f, x + 8.0f, y + 9.0f, rgb);
            ezDrawRect(x + 3.0f, y + 4.0f, x + 5.0f, y + 7.0f, rgb);
            ezDrawRect(x + 3.0f, y + 9.0f, x + 5.0f, y + 12.0f, rgb);
        }
    }
}

/* "432.1" in column `col`: from `x` on, about it, or up to it. */
static void number(int tenths, int col, float x, float y, unsigned rgb)
{
    char s[24];

    snprintf(s, sizeof s, "%s%d.%d", col == 1 ? "+" : "", tenths / 10, tenths % 10);
    rankbar_number(B.digit, s, col, x, y, rgb);
}

/* One of the panel's two pictures, as its clip draws them: what it dims, what it adds. */
static void window(EzTexture *t, float x, float y, int src, int dst, unsigned argb)
{
    int i;

    if (!t)
        return;
    ezBindTexture(0, t);
    ezSetBlend(src, dst);
    for (i = 0; i < B.win->cuts; i++) {
        const float l = x + B.win->cut[i].x, u = y + B.win->cut[i].y, r = l + B.win->cut[i].w, b = u + B.win->cut[i].h;
        const float xy[8] = { l, u, r, u, r, b, l, b };
        const float uv[4] = { B.win->cut[i].u / 1024.0f, B.win->cut[i].v / 512.0f, B.win->cut[i].w / 1024.0f, B.win->cut[i].h / 512.0f };

        ezDrawQuad(xy, uv, argb);
    }
}

static unsigned mixed(unsigned a, unsigned b, float t)
{
    unsigned out = 0;
    int i;

    for (i = 0; i < 24; i += 8) {
        const float x = (float)(a >> i & 255), y = (float)(b >> i & 255);

        out |= (unsigned)(x + (y - x) * t + 0.5f) << i;
    }
    return out;
}

unsigned rankbar_colour(int tier, int frames)
{
    /* the reader's own (its ui.cpp) */
    static const unsigned k[EZ2_SKILL_TIERS - 1] = { 0xf2fbff, 0xff8f2a, 0xffd21a, 0x52e06a, 0x4d9bff,
                                                     0xc07bff, 0xff5a6a, 0xd08a52, 0xc9d6e2, 0xffc53a };
    static const unsigned r[6] = { 0xff5a6a, 0xffa030, 0xffe640, 0x5dffa8, 0x40c4ff, 0xc98cff };

    if (tier < EZ2_SKILL_TIERS - 1)
        return k[tier < 0 ? 0 : tier];
    return mixed(r[frames / 32 % 6], r[(frames / 32 + 1) % 6], (float)(frames % 32) / 32.0f);
}

static float ease(float u) { return u <= 0.0f ? 0.0f : u >= 1.0f ? 1.0f : 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u); }

void rankbar_draw(int frames, int duo)
{
    const Window *win = B.win;
    int p, src, dst;

    if (!win || frames < OPEN_AT)
        return;
    ezGetBlend(&src, &dst);
    ezSetCombiner(0);
    for (p = 0; p < (duo ? EZ2_PLAYERS : 1); p++) {
        const float x = win->x[p], y = win->y, left = x + win->pad_l, right = x + win->w - win->pad_r;
        const float open = ease((float)(frames - OPEN_AT) / OPEN_FOR), n = ease((float)(frames - COUNT_AT) / COUNT_FOR);
        const float col[3] = { left, (left + right) * 0.5f, right }, l0 = x + win->line_in, l1 = x + win->w - win->line_in;
        const unsigned a = (unsigned)(open * 255.0f);
        int song, was, now, max, pts, tier, pct, k;
        unsigned c;

        if (!cards_rank_brought(p, &song, &was, &now, &max))
            continue;
        pts  = was + (int)((float)(now - was) * n + 0.5f);
        tier = ez2_skill_tier(pts, max, &pct, 0);
        if (B.tier[p] >= 0 && tier > B.tier[p])
            B.flash[p] = FLASH_FOR;
        B.tier[p] = tier;
        c = rankbar_colour(tier, frames);
        window(B.mask, x, y, 9, 6, a << 24 | a << 16 | a << 8 | a);
        window(B.art, x, y, 2, 2, rankbar_lit(0xffffff, open));
        ezBindTexture(0, 0);
        ezSetBlend(5, 6);
        ezDrawRect(l0, y + win->line - 1.0f, l1, y + win->line + 1.0f, a << 24 | 0x12384c);
        if (pct > 0)
            ezDrawRect(l0, y + win->line - 1.0f, l0 + (l1 - l0) * open * (float)pct / 100.0f, y + win->line + 1.0f, a << 24 | c);
        if (B.flash[p] > 0) {           /* a new colour: the glass lights up in it */
            ezDrawRect(x + win->in, y + win->in, x + win->w - win->in, y + win->in + win->in_h - (duo ? 0.0f : 2.0f),
                       (unsigned)(B.flash[p] * 150 / FLASH_FOR) << 24 | c);
            c = mixed(c, 0xffffff, (float)B.flash[p] / FLASH_FOR);
            B.flash[p]--;
        }
        for (k = 0; k < 3; k++)
            if (B.label[k]) {
                ezBindTexture(0, B.label[k]);
                ezDrawTex(B.label[k], col[k] - (float)(B.label_w[k] * k) * 0.5f - 1.0f, y + win->word, (float)LABEL_W,
                          (float)LABEL_H, a << 24 | win->ink);
            }
        ezSetBlend(2, 2);
        number(song, 0, col[0], y + win->num, rankbar_lit(0xffffff, open));
        number(now - was, 1, col[1], y + win->num,
               rankbar_lit(now > was ? 0x5dffa8 : 0x7d9bb0, ease((float)(frames - COUNT_AT + 10) / 14.0f)));
        number(pts, 2, col[2], y + win->num, rankbar_lit(c, open));
        ezBindTexture(0, 0);
    }
    ezSetBlend(src, dst);
}

int rankbar_up(void) { return B.up[0] && B.up[1] && B.up[2]; }

/* A strip of one of the word's pictures, in parts of its size. */
static void word_part(EzTexture *t, const float at[4], float a, float b, float v0, float v1, unsigned argb)
{
    const float l = at[0] + at[2] * a, r = at[0] + at[2] * b, u = at[1] + at[3] * v0, d = at[1] + at[3] * v1;
    const float xy[8] = { l, u, r, u, r, d, l, d }, uv[4] = { a, v0, b - a, v1 - v0 };

    ezBindTexture(0, t);
    if (b > a)
        ezDrawQuad(xy, uv, argb);
}

/* The word about `cx`: left of `split` (0..1 of its width) in `now`, the rest in `was`. */
static void word_draw(float cx, float cy, float size, float split, unsigned was, unsigned now)
{
    const float at[4] = { cx - WORD_W * size * 0.5f, cy - WORD_H * size * 0.5f, WORD_W * size, WORD_H * size };
    int k, s;

    ezSetBlend(5, 6);
    for (k = 0; k < 2; k++)
        word_part(B.up[0], at, k ? split : 0.0f, k ? 1.0f : split, 0.0f, 1.0f, 0xff000000u | mixed(k ? was : now, 0, 0.55f));
    word_part(B.up[1], at, 0.0f, 1.0f, 0.0f, 1.0f, 0xffffffffu);
    for (k = 0; k < 2; k++)
        word_part(B.up[2], at, k ? split : 0.0f, k ? 1.0f : split, 0.0f, 1.0f, 0xff000000u | (k ? was : now));
    for (s = 0; s < 14; s++)            /* white from above, in steps: a quad has one colour */
        word_part(B.up[2], at, 0.0f, 1.0f, (float)s * 0.045f, (float)(s + 1) * 0.045f,
                  (unsigned)(s < 6 ? 235 : 235 * (14 - s) / 9) << 24 | 0xffffff);
}

/* `n` ticks into the banner; `on` = the light is already there (the winner's). */
void rankbar_draw_up(int n, int duo, int on)
{
    static const float at[6] = { 2.0f, 5.0f, 13.0f, 51.0f, 59.0f, 62.0f };   /* battle_rback1's rows */
    const float y = 222.0f, left = -640.0f, right = 1280.0f;
    const float turn = ease((float)(n - RANKUP_TURN) / 24.0f);
    const int both = duo && B.to[0] > B.from[0] && B.to[1] > B.from[1], who = B.to[0] > B.from[0] ? 0 : 1;
    int p, src, dst;

    if (!rankbar_up() || n < 0)
        return;
    ezGetBlend(&src, &dst);
    ezSetCombiner(0);
    if (n >= 20 || !on) {
        const float u = (float)n / 15.0f;
        const float half = n < 15 ? 150.0f * (1.0f - (1.0f - u) * (1.0f - u)) : n & 2 ? 141.0f : 149.0f;
        const unsigned c = 0xff000000u | (both ? 0x6be4ff : mixed(rankbar_colour(B.from[who], n), rankbar_colour(B.to[who], n), turn));
        float v[6];
        int i;

        for (i = 0; i < 6; i++)
            v[i] = y - half + half * 2.0f * at[i] / 64.0f;
        ezBindTexture(0, 0);
        ezSetBlend(2, 2);
        ezDrawRectV(left, v[0], right, v[1], 0xff000000u, c);
        ezDrawRectV(left, v[1], right, v[2], c, 0xffffffffu);
        ezDrawRect(left, v[2], right, v[3], 0xffffffffu);
        ezDrawRectV(left, v[3], right, v[4], 0xffffffffu, c);
        ezDrawRectV(left, v[4], right, v[5], c, 0xff000000u);
    }
    for (p = 0; p < (duo ? EZ2_PLAYERS : 1) && n >= 10; p++) {
        const float in = 1.0f - (float)(n - 10) / 15.0f, out = (float)(n - RANKUP_TICKS) / 16.0f;
        const float size = duo ? 0.58f : 1.0f;
        float x = !duo ? 320.0f : p ? 480.0f : 160.0f;

        if (B.to[p] <= B.from[p])
            continue;
        if (in > 0.0f)
            x += 600.0f * in * in;
        if (out > 0.0f)
            x -= 604.0f * (out < 1.0f ? 1.0f - (1.0f - out) * (1.0f - out) : 1.0f);
        word_draw(x, y, size, turn, rankbar_colour(B.from[p], n), rankbar_colour(B.to[p], n));
        if (turn > 0.0f && turn < 1.0f) {       /* the sweep's own light */
            const float g = x + WORD_W * size * (turn - 0.5f);

            ezBindTexture(0, 0);
            ezDrawRect(g - 3.0f * size, y - 34.0f * size, g + 3.0f * size, y + 34.0f * size, 0xe0000000u | rankbar_colour(B.to[p], n));
        }
    }
    ezBindTexture(0, 0);
    ezSetBlend(src, dst);
}
