/* ez2play/advanced.c - the result screen's ADVANCED page.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * THE PORT'S OWN (the owner, 2027-01-01): a black key on the result, which had no use
 * there, turns its panel over. Three windows in the manner of the card rank's
 * (rankbar.c), of the same pictures:
 *
 *   SONG RANK   the sum the song's points are made of (ez2/skill.h), its place among the
 *               card's best, and the card's two halves
 *   GAUGE       over the song
 *   TIMING      how many presses were early and late, and by how much
 *
 * Alone the first has the left of the screen; two players have the three each, on their
 * own half. A mode that is in no rank has the last two. */
#include <math.h>
#include <stdarg.h>
#include "ez2play.h"
#include "../../ez2/skill.h"

#define SR(lit) screen_role_ref(spec, (lit))

#define UP       4                      /* the lettering's size against the screen's */
#define PAD      14.0f
#define OPEN_FOR 12
#define MAIN     0x3fceea
#define DIM      0x7d9bb0
#define GOOD     0x5dffa8
#define BAD      0xff5a6a
#define TOP      66.0f
#define FOOT     440.0f
#define GAP      8.0f
#define WIDE     300.0f
#define TEXTS    96
#define HINT_W   200                    /* beside the credit's plate */

typedef struct {
    EzTexture *t;
    float      x, y, w, h;
    unsigned   ink;
} Text;

typedef struct {
    char     s[24];
    float    x, y;
    unsigned ink;
} Number;

static struct {
    const PlayResult *r;
    int        on, frames, duo, ranked;
    EzTexture *mask, *art, *digit[10], *hint[3];
    Text       text[TEXTS];
    Number     number[32];
    int        texts, numbers;
    char       face[1024];
} A;

/* The next "%..." of a text, 0 at its end; "%%" is none. */
static const char *spec_of(const char *s)
{
    for (; (s = strchr(s, '%')) != 0 && s[1] == '%'; s += 2)
        ;
    return s;
}

/* A translation asks for the same values in the same order, or it is not taken. */
static int alike(const char *a, const char *b)
{
    for (a = spec_of(a), b = spec_of(b); a && b; a = spec_of(a + 1), b = spec_of(b + 1)) {
        const size_t n = strcspn(a, "dfs") + 1;

        if (strncmp(a, b, n) != 0)
            return 0;
    }
    return !a && !b;
}

static const char *word(const char *key, const char *en)
{
    char name[64];
    const char *w;

    snprintf(name, sizeof name, "result.adv_%s", key);
    w = ez2_textspec_string(name);
    return w && alike(en, w) ? w : en;
}

/* `align` as ez2_ttf_render_box: 0 = ends at x, 1 = about it, 2 = from it. */
static EzTexture *letters(const char *s, int w, int h, float cap, int align)
{
    unsigned char *rgb = (unsigned char *)calloc((size_t)(w * UP) * (size_t)(h * UP), 3);
    char cjk_face[1024];
    const char *c, *face = A.face;
    EzTexture *t = 0;

    for (c = s; *c && (unsigned char)*c < 0xe0; c++)
        ;
    if (*c && ez2_ttf_find_cjk(cjk_face, sizeof cjk_face, 1))
        face = cjk_face;
    if (rgb && face[0] &&
        ez2_ttf_render_box(face, s, rgb, w * UP, h * UP, align == 2 ? UP : align ? w * UP / 2 : (w - 1) * UP, (h - 4) * UP,
                           cap * UP, align, (w - 2) * UP))
        t = rankbar_lettering(rgb, w * UP, h * UP, 0);
    free(rgb);
    return t;
}

/* Its capitals stand on `y`. */
static void say(const char *s, float x, float y, float cap, int align, int room, unsigned ink)
{
    const int h = (int)cap + 8;
    Text *t = &A.text[A.texts];

    if (A.texts == TEXTS || !s[0] || (t->t = letters(s, room, h, cap, align)) == 0)
        return;
    t->x = align == 2 ? x - 1.0f : align ? x - (float)room * 0.5f : x + 1.0f - (float)room;
    t->y = y - (float)(h - 4);
    t->w = (float)room;
    t->h = (float)h;
    t->ink = ink;
    A.texts++;
}

/* A number in the game's digits that ends at `x` and stands on `y`. */
static void put(float x, float y, unsigned ink, const char *fmt, ...)
{
    Number *n = &A.number[A.numbers];
    va_list ap;

    if (A.numbers == (int)(sizeof A.number / sizeof *A.number))
        return;
    va_start(ap, fmt);
    vsnprintf(n->s, sizeof n->s, fmt, ap);
    va_end(ap);
    n->x = x;
    n->y = y - 13.0f;
    n->ink = ink;
    A.numbers++;
}

/* ---- what the rank's window says ------------------------------------------------ */

static const ez2_score *score_of(int p) { return p ? &A.r->sc2 : &A.r->sc; }
static long notes_of(int p) { return p ? A.r->t2 : A.duo ? A.r->t1 : A.r->total_notes; }

static float rank_h(void) { return A.duo ? 190.0f : FOOT - TOP; }

/* The lines, by the window's height: where each stands. */
static float row(int k)
{
    static const float one[10] = { 50, 76, 102, 128, 166, 188, 236, 274, 312, 346 };
    static const float two[10] = { 33, 48, 63, 78, 98, 110, 129, 146, 163, 177 };

    return TOP + (A.duo ? two : one)[k];
}

static void rank_say(int p, float x)
{
    const ez2_score *sc = score_of(p);
    const long notes = notes_of(p);
    const float cap = A.duo ? 7.0f : 8.0f, r = x + WIDE - PAD - 3.0f, l = x + PAD, mid = x + 176.0f, by = x + 184.0f;
    const double rate = ez2_score_rate(sc, notes), combo = notes > 0 ? (double)sc->max_combo * 100.0 / (double)notes : 0.0;
    const int lost = A.r->stage_failed || sc->failed;
    ez2_skill_row play;
    const ez2_skill_rank *rank = cards_rank_of(p, &play);
    const int ach = rank ? play.ach : ez2_skill_ach(rate, sc->max_combo, notes);
    const int level = rank ? play.level : p ? A.r->level2 : A.r->level;
    const int pts = lost ? 0 : ez2_skill_points(level, ach);
    char s[96];
    int i, k, next;

    say(word("song_rank", "HOW THE SONG RANK IS MADE"), l, TOP + 17.0f, 7.0f, 2, 250, MAIN);
    say(word("rate", "RATE"), l, row(0), cap, 2, 92, 0xffffff);
    put(mid, row(0), 0xffffff, "%.2f", rate);
    say("x 90%", by, row(0), 7.0f, 2, 44, DIM);
    put(r, row(0), 0xffffff, "%.2f", rate * 0.9);
    say(word("max_combo", "MAX COMBO"), l, row(1), cap, 2, 92, 0xffffff);
    put(mid, row(1), 0xffffff, "%.2f", combo > 100.0 ? 100.0 : combo);
    say("x 10%", by, row(1), 7.0f, 2, 44, DIM);
    put(r, row(1), 0xffffff, "+%.2f", (combo > 100.0 ? 100.0 : combo) * 0.1);
    say(word("achievement", "ACHIEVEMENT"), l, row(2), cap, 2, 130, MAIN);
    put(r, row(2), 0xffffff, "%d.%02d", ach / 100, ach % 100);
    say(word("level", "LEVEL"), l, row(3), cap, 2, 92, 0xffffff);
    put(mid, row(3), 0xffffff, "%d", level);
    say("x 10", by, row(3), 7.0f, 2, 44, DIM);
    put(r, row(3), 0xffffff, "%d", level * 10);
    say(word("song", "SONG RANK"), l, row(4), cap + 1.0f, 2, 150, MAIN);
    put(r, row(4), lost ? BAD : GOOD, "%d.%d", pts / 10, pts % 10);

    s[0] = 0;
    if (lost)
        snprintf(s, sizeof s, "%s", word("lost", "NOT CLEARED: NO POINTS"));
    else if (!rank)
        snprintf(s, sizeof s, "%s", word("no_card", "WITH A CARD, IT COUNTS FOR YOUR RANK"));
    else {
        const char *half = play.classic ? word("classic", "CLASSIC") : word("bms", "BMS");

        for (i = 0; i < rank->n && strcmp(rank->row[i].key, play.key) != 0; i++)
            ;
        if (i == rank->n)
            snprintf(s, sizeof s, word("not_best", "NOT IN YOUR %s BEST 25"), half);
        else if (rank->row[i].pts > play.pts)
            snprintf(s, sizeof s, word("better", "YOUR BEST OF IT COUNTS: %d.%d"), rank->row[i].pts / 10, rank->row[i].pts % 10);
        else
            snprintf(s, sizeof s, word("place", "NO. %d IN YOUR %s BEST 25"), i - (play.classic ? 0 : rank->classic) + 1, half);
    }
    say(s, l, row(5), 7.0f, 2, (int)(WIDE - 2.0f * PAD), DIM);
    if (!rank)
        return;
    for (k = 0; k < 2; k++) {
        say(k ? word("bms", "BMS") : word("classic", "CLASSIC"), l, row(6 + k), cap, 2, 110, 0xffffff);
        put(x + 196.0f, row(6 + k), 0xffffff, "%d.%d", rank->half[k] / 10, rank->half[k] % 10);
        snprintf(s, sizeof s, "/ %d.%d", rank->of[k] / 10, rank->of[k] % 10);
        say(s, r, row(6 + k), 7.0f, 0, 80, DIM);
    }
    say(word("card", "CARD RANK"), l, row(8), cap, 2, 110, MAIN);
    put(x + 196.0f, row(8), 0xffffff, "%d.%d", rank->pts / 10, rank->pts % 10);
    snprintf(s, sizeof s, "/ %d.%d", rank->max / 10, rank->max % 10);
    say(s, r, row(8), 7.0f, 0, 80, DIM);
    i = ez2_skill_tier(rank->pts, rank->max, 0, &next);
    if (i < EZ2_SKILL_TIERS - 1) {
        snprintf(s, sizeof s, word("next", "%d.%d MORE FOR THE NEXT COLOUR"), next / 10, next % 10);
        say(s, l, row(9), 7.0f, 2, (int)(WIDE - 2.0f * PAD), DIM);
    }
}

/* ---- the gauge's and the timing's --------------------------------------------------- */

static void graph_at(int p, int which, float at[4])
{
    const float from = A.ranked && A.duo ? TOP + rank_h() + GAP : TOP, h = (FOOT - from - GAP) * 0.5f;

    at[0] = A.duo ? (p ? 326.0f : 14.0f) : A.ranked ? 326.0f : 14.0f;
    at[1] = from + (float)which * (h + GAP);
    at[2] = A.duo || A.ranked ? WIDE : 612.0f;
    at[3] = h;
}

static void gauge_say(int p)
{
    const PlayTrace *t = &A.r->trace;
    float at[4];
    char s[80];
    int i, low = 200;

    graph_at(p, 0, at);
    say(word("gauge", "GAUGE"), at[0] + PAD, at[1] + 17.0f, 7.0f, 2, 110, MAIN);
    for (i = 0; i < t->gauge_n; i++)
        low = t->gauge[p][i] < low ? t->gauge[p][i] : low;
    if (t->gauge_n) {
        snprintf(s, sizeof s, word("gauge_was", "LOWEST %d%%   END %d%%"), (low + 1) / 2, (t->gauge[p][t->gauge_n - 1] + 1) / 2);
        say(s, at[0] + at[2] - PAD - 3.0f, at[1] + 17.0f, 7.0f, 0, 170, 0xffffff);
    }
}

static const unsigned kJudge[5] = { MAIN, GOOD, 0xffd21a, 0xff8f2a, BAD };

/* How far the timing's picture goes: what has all but a hundredth of the presses. */
static int reach(int p)
{
    static const int k[5] = { 20, 30, 50, 75, TRACE_SIDE };
    const PlayTrace *t = &A.r->trace;
    long n = t->early[p] + t->late[p], in;
    int i, b, j;

    for (i = 0; i < 4; i++) {
        for (in = 0, b = TRACE_SIDE - k[i]; b <= TRACE_SIDE + k[i]; b++)
            for (j = 0; j < 5; j++)
                in += t->hit[p][b][j];
        if (in * 100 >= n * 99)
            break;
    }
    return k[i];
}

static long hits(int p)
{
    long n = 0;
    int b, j;

    for (b = 0; b <= 2 * TRACE_SIDE; b++)
        for (j = 0; j < 5; j++)
            n += A.r->trace.hit[p][b][j];
    return n;
}

static void timing_say(int p)
{
    const PlayTrace *t = &A.r->trace;
    const long n = hits(p);
    float at[4], l, r, c;
    char s[80];
    int i;

    graph_at(p, 1, at);
    l = at[0] + PAD;
    r = at[0] + at[2] - PAD - 3.0f;
    c = at[0] + at[2] * 0.5f;
    say(word("timing", "TIMING"), l, at[1] + 17.0f, 7.0f, 2, 60, MAIN);
    if (!n) {
        say(word("no_timing", "NOTHING WAS PRESSED"), c, at[1] + at[3] * 0.5f + 8.0f, 7.0f, 1, 200, DIM);
        return;
    }
    {
        const double ms = t->sum[p] / (double)n;

        snprintf(s, sizeof s, fabs(ms) < 0.05 ? word("on_time", "ON TIME") : ms < 0.0 ? word("ms_early", "%.1f MS EARLY")
                                                                                : word("ms_late", "%.1f MS LATE"), fabs(ms));
        say(s, r, at[1] + 17.0f, 7.0f, 0, 92, 0xffffff);
    }
    for (i = 0; i < 4; i++) {
        static const char *const judge[4][2] = { { "judge.kool", "KOOL" }, { "judge.cool", "COOL" }, { "judge.good", "GOOD" }, { "judge.fail", "FAIL" } };
        const char *w = ez2_textspec_string(judge[i][0]);

        say(w ? w : judge[i][1], l + 62.0f + (float)i * 28.0f, at[1] + 17.0f, 6.0f, 2, 27, kJudge[i]);
    }
    snprintf(s, sizeof s, word("early", "EARLY %ld"), t->early[p]);
    say(s, l, at[1] + at[3] - 8.0f, 7.0f, 2, 100, DIM);
    snprintf(s, sizeof s, word("late", "LATE %ld"), t->late[p]);
    say(s, r, at[1] + at[3] - 8.0f, 7.0f, 0, 100, DIM);
    snprintf(s, sizeof s, "+/- %d MS", reach(p) * TRACE_MS);
    say(s, c, at[1] + at[3] - 8.0f, 7.0f, 1, 80, DIM);
}

/* ---- open and shut --------------------------------------------------------------------- */

void advanced_open(const struct ez2_screen_spec *spec, const PlayResult *r)
{
    char name[64];
    int i;

    memset(&A, 0, sizeof A);
    if (!r || ez2_faithful() || !ez2_ttf_find(A.face, sizeof A.face))
        return;
    A.r = r;
    A.duo = r->duo;
    A.ranked = ez2_skill_mode(r->id.mode);
    A.mask = screen_texture_load(spec, SR("system\\Result\\TT_Result_Main_p_m.bmp"));
    A.art = screen_texture_load(spec, SR("system\\Result\\TT_Result_Main_p.bmp"));
    for (i = 0; i < 10; i++) {
        snprintf(name, sizeof name, "system\\Result\\Font\\SmlFnt_%d.abm", i);
        A.digit[i] = screen_texture_load(spec, SR(name));
    }
    A.hint[0] = letters(word("hint", "BLACK KEYS: ADVANCED"), HINT_W, 16, 7.0f, 2);
    A.hint[1] = letters(word("hint_back", "BLACK KEYS: BACK"), HINT_W, 16, 7.0f, 2);
    A.hint[2] = letters(word("hint_next", "WHITE KEYS: NEXT"), HINT_W, 16, 7.0f, 0);
    say(word("title", "ADVANCED"), 27.0f, 46.0f, 15.0f, 2, 165, 0xffffff);
    for (i = 0; i < (A.duo ? EZ2_PLAYERS : 1); i++) {
        if (A.ranked)
            rank_say(i, i ? 326.0f : 14.0f);
        gauge_say(i);
        timing_say(i);
    }
}

void advanced_close(void)
{
    int i;

    for (i = 0; i < A.texts; i++)
        ezTextureFree(A.text[i].t);
    for (i = 0; i < 10; i++)
        if (A.digit[i]) ezTextureFree(A.digit[i]);
    for (i = 0; i < 3; i++)
        if (A.hint[i]) ezTextureFree(A.hint[i]);
    if (A.mask) ezTextureFree(A.mask);
    if (A.art) ezTextureFree(A.art);
    memset(&A, 0, sizeof A);
}

void advanced_turn(int on)
{
    if (!A.r || A.on == on)
        return;
    A.on = on;
    A.frames = 0;
    if (getenv("EZ2_TRACE_SCREENS"))
        printf("advanced: %s, %d steps of gauge, %ld and %ld presses\n", on ? "on" : "off", A.r->trace.gauge_n, hits(0), hits(1));
}

int advanced_on(void) { return A.on; }

/* ---- the picture ------------------------------------------------------------------------- */

/* The result's panel in any size: its edges as they are, and of its inside the strip that
 * has no word in it. */
static void window(EzTexture *t, const float at[4], int src, int dst, unsigned argb)
{
    static const float v[4][2] = { { 3, 27 }, { 88, 8 }, { 248, 20 } };
    const float h[3] = { 27.0f, at[3] - 47.0f, 20.0f };
    float y = at[1];
    int i, k;

    if (!t)
        return;
    ezBindTexture(0, t);
    ezSetBlend(src, dst);
    for (i = 0; i < 3; y += h[i++])
        for (k = 0; k < 2; k++) {
            const float x = k ? at[0] + at[2] - 20.0f : at[0], w = k ? 20.0f : at[2] - 20.0f;
            const float xy[8] = { x, y, x + w, y, x + w, y + h[i], x, y + h[i] };
            const float uv[4] = { (k ? 571.0f : 213.0f) / 1024.0f, v[i][0] / 512.0f, (k ? 20.0f : 358.0f) / 1024.0f, v[i][1] / 512.0f };

            ezDrawQuad(xy, uv, argb);
        }
}

/* The game's window, `at` x, y, width and height, as far open as `open`. */
static unsigned ink(unsigned rgb, float a);
void advanced_window(EzTexture *mask, EzTexture *art, const float at[4], float open)
{
    window(mask, at, 9, 6, ink(0, open) | rankbar_lit(0xffffff, open));
    window(art, at, 2, 2, rankbar_lit(0xffffff, open));
}

static unsigned ink(unsigned rgb, float a) { return (unsigned)(a * 255.0f) << 24 | rgb; }

static void line(float x, float y, float w, float part, unsigned c, float open)
{
    ezDrawRect(x, y - 1.0f, x + w, y + 1.0f, ink(0x12384c, open));
    ezDrawRect(x, y - 1.0f, x + w * (part < 0.0f ? 0.0f : part > 1.0f ? 1.0f : part) * open, y + 1.0f, ink(c, open));
}

static void rank_draw(int p, float x, float open)
{
    const float at[4] = { x, TOP, WIDE, rank_h() }, l = x + PAD, w = WIDE - 2.0f * PAD - 3.0f;
    ez2_skill_row play;
    const ez2_skill_rank *r = cards_rank_of(p, &play);
    int k;

    advanced_window(A.mask, A.art, at, open);
    ezBindTexture(0, 0);
    ezSetBlend(5, 6);
    ezDrawRect(l, row(4) - (A.duo ? 15.0f : 23.0f), l + w, row(4) - (A.duo ? 14.0f : 22.0f), ink(0x2a7f93, open));
    for (k = 0; r && k < 3; k++) {
        const int pts = k < 2 ? r->half[k] : r->pts, of = k < 2 ? r->of[k] : r->max;

        line(l, row(6 + k) + (A.duo ? 3.5f : 8.0f), w, of > 0 ? (float)pts / (float)of : 0.0f,
             k < 2 ? MAIN : rankbar_colour(ez2_skill_tier(r->pts, r->max, 0, 0), A.frames), open);
    }
}

static void gauge_draw(int p, float open)
{
    const PlayTrace *t = &A.r->trace;
    float at[4], l, w, top, foot, was = 0.0f;
    int i;

    graph_at(p, 0, at);
    advanced_window(A.mask, A.art, at, open);
    l = at[0] + PAD;
    w = at[2] - 2.0f * PAD - 3.0f;
    top = at[1] + 26.0f;
    foot = at[1] + at[3] - 10.0f;
    ezBindTexture(0, 0);
    ezSetBlend(5, 6);
    for (i = 0; i <= 2; i++)
        ezDrawRect(l, top + (foot - top) * (float)i * 0.5f, l + w, top + (foot - top) * (float)i * 0.5f + 1.0f, ink(0x1d4a60, open));
    for (i = 0; i < t->gauge_n && (float)i < open * TRACE_GAUGE; i++) {
        const float v = (float)t->gauge[p][i] / 200.0f, y = foot - v * (foot - top);
        const float x0 = l + w * (float)i / TRACE_GAUGE, x1 = l + w * (float)(i + 1) / TRACE_GAUGE;
        const unsigned c = v < 0.3f ? BAD : MAIN;       /* as the field's own goes red */

        was = i ? was : y;
        ezDrawRectV(x0, y, x1, foot, 0x78000000u | c, 0x10000000u | c);
        ezDrawRect(x0, (y < was ? y : was) - 1.0f, x1, (y < was ? was : y) + 1.0f, 0xff000000u | c);
        was = y;
    }
    if (t->gauge_n && t->gauge_n < TRACE_GAUGE - 2)     /* where it was cut short */
        ezDrawRect(l + w * (float)t->gauge_n / TRACE_GAUGE, top, l + w * (float)t->gauge_n / TRACE_GAUGE + 1.5f, foot, ink(BAD, open));
}

static void timing_draw(int p, float open)
{
    const PlayTrace *t = &A.r->trace;
    const int side = reach(p);
    float at[4], l, w, top, foot, c, step;
    int per, n, i, j, b, most = 1;

    graph_at(p, 1, at);
    advanced_window(A.mask, A.art, at, open);
    if (!hits(p))
        return;
    l = at[0] + PAD;
    w = at[2] - 2.0f * PAD - 3.0f;
    top = at[1] + 26.0f;
    foot = at[1] + at[3] - 22.0f;
    c = l + w * 0.5f;
    per = (int)ceilf((float)(2 * side + 1) * 4.0f / w);  /* bins in a bar, which is four wide at least */
    per |= 1;                                           /* one is about the middle */
    n = (side + per / 2) / per;
    step = w / (float)(2 * n + 1);
    for (i = -n; i <= n; i++) {
        int sum = 0;

        for (b = i * per - per / 2; b <= i * per + per / 2; b++)
            for (j = 0; j < 5 && b >= -TRACE_SIDE && b <= TRACE_SIDE; j++)
                sum += t->hit[p][b + TRACE_SIDE][j];
        most = sum > most ? sum : most;
    }
    ezBindTexture(0, 0);
    ezSetBlend(5, 6);
    ezDrawRect(l, foot, l + w, foot + 1.0f, ink(0x1d4a60, open));
    for (i = -n; i <= n; i++) {
        const float x = c + ((float)i - 0.5f) * step;
        float y = foot;

        for (j = 0; j < 5; j++) {
            int sum = 0;
            float h;

            for (b = i * per - per / 2; b <= i * per + per / 2; b++)
                if (b >= -TRACE_SIDE && b <= TRACE_SIDE)
                    sum += t->hit[p][b + TRACE_SIDE][j];
            h = (foot - top) * open * (float)sum / (float)most;
            if (sum)
                ezDrawRect(x + 0.5f, y - h, x + step - 0.5f, y, ink(kJudge[j], open));
            y -= h;
        }
    }
    ezDrawRect(c - 0.5f, top - 3.0f, c + 0.5f, foot + 3.0f, ink(0xffffff, open * 0.8f));
}

static void hint_draw(int k, float x, float y, float open)
{
    int i;

    if (!A.hint[k])
        return;
    ezSetBlend(5, 6);
    ezBindTexture(0, A.hint[k]);
    for (i = 0; i < 9; i++)
        if (i != 4)
            ezDrawTex(A.hint[k], x + (float)(i % 3 - 1), y + (float)(i / 3 - 1), HINT_W, 16.0f, ink(0, open));
    ezDrawTex(A.hint[k], x, y, HINT_W, 16.0f, ink(0xd8f4ff, open));
}

void advanced_draw(int since)
{
    const float u = 1.0f - (float)(A.frames < OPEN_FOR ? A.frames : OPEN_FOR) / OPEN_FOR, open = 1.0f - u * u * u;
    int p, i, src, dst;

    if (!A.r)
        return;
    ezGetBlend(&src, &dst);
    ezSetCombiner(0);
    if (A.on) {
        A.frames++;
        for (p = 0; p < (A.duo ? EZ2_PLAYERS : 1); p++) {
            if (A.ranked)
                rank_draw(p, p ? 326.0f : 14.0f, open);
            gauge_draw(p, open);
            timing_draw(p, open);
        }
        ezSetBlend(5, 6);
        for (i = 0; i < A.texts; i++) {
            ezBindTexture(0, A.text[i].t);
            ezDrawTex(A.text[i].t, A.text[i].x, A.text[i].y, A.text[i].w, A.text[i].h, ink(A.text[i].ink, open));
        }
        ezSetBlend(2, 2);
        for (i = 0; i < A.numbers; i++)
            rankbar_number(A.digit, A.number[i].s, 2, A.number[i].x, A.number[i].y, rankbar_lit(A.number[i].ink, open));
    }
    if (since > 0) {
        hint_draw(A.on, 27.0f, 447.0f, since < 20 ? (float)since / 20.0f : 1.0f);
        if (A.on)
            hint_draw(2, 613.0f - HINT_W, 447.0f, open);
    }
    ezBindTexture(0, 0);
    ezSetBlend(src, dst);
}
