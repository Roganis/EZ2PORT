/* ez2play/bpmbar.c - the song's tempo, in the song select.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * THE PORT'S OWN (the owner, 2026-12-30): under the levels, for a chart whose tempo
 * changes, a window in the manner of the result's rank (rankbar.c), of the same pictures:
 * the result panel's edges and its digits. It has the tempo from the first note to the
 * last as a line; with too many changes for one, the three tempos the song is longest at
 * (ez2/bpmline.h says which). The tempo it is longest at is the light blue one, what is
 * faster is orange and what is slower is green.
 *
 * The chart is read on a thread once the cursor rests (ahead.c). A song with one tempo
 * has no window, and the screen is the original's. */
#include <math.h>
#include "ez2play.h"
#include "../../ez2/bpmline.h"

#define SR(lit) screen_role_ref(spec, (lit))

#define W        184.0f
#define H        50.0f
#define IN       8.0f                   /* the line's room at each side */
#define UP       4                      /* the lettering's size against the screen's */
#define WORD_W   168
#define WORD_H   12
#define PART_W   40
#define REST     8                      /* frames the cursor stands before the chart is read */
#define OPEN_FOR 14
#define MAIN     0x3fceea
#define FASTER   0xff9a3c
#define SLOWER   0x5dffa8

static struct {
    char        path[1024];             /* the chart it is about */
    int         rest;                   /* frames on it; -1 = asked for */
    int         open;                   /* frames since the window is there */
    ez2_bpmline line;
    int         loaded;
    EzTexture  *mask, *art, *digit[10], *word[2], *part[EZ2_BPMLINE_TOP];
} B;

static EzTexture *words(const char *text, int w, int align)
{
    unsigned char *rgb = (unsigned char *)calloc((size_t)(w * UP) * (WORD_H * UP), 3);
    char face[1024];
    const char *c;
    EzTexture *t = 0;
    int cjk = 0;

    for (c = text; *c; c++)
        cjk |= (unsigned char)*c >= 0xe0;
    if (rgb && ez2_ttf_find(face, sizeof face) && (!cjk || ez2_ttf_find_cjk(face, sizeof face, 1)) &&
        ez2_ttf_render_box(face, text, rgb, w * UP, WORD_H * UP, align == 2 ? UP : align ? w * UP / 2 : (w - 1) * UP, 9 * UP,
                           7 * UP, align, (w - 2) * UP))
        t = rankbar_lettering(rgb, w * UP, WORD_H * UP, 0);
    free(rgb);
    return t;
}

static void load(const struct ez2_screen_spec *spec)
{
    static const char *const word[2][2] = { { "select.bpm_changes", "BPM CHANGES" }, { "select.bpm_most", "MOST PLAYED BPM" } };
    char name[64];
    int i;

    B.loaded = 1;
    B.mask = screen_texture_load(spec, SR("system\\Result\\TT_Result_Main_p_m.bmp"));
    B.art = screen_texture_load(spec, SR("system\\Result\\TT_Result_Main_p.bmp"));
    for (i = 0; i < 10; i++) {
        snprintf(name, sizeof name, "system\\Result\\Font\\SmlFnt_%d.abm", i);
        B.digit[i] = screen_texture_load(spec, SR(name));
    }
    for (i = 0; i < 2; i++) {
        const char *w = ez2_textspec_string(word[i][0]);

        B.word[i] = words(w ? w : word[i][1], WORD_W, 2);
    }
}

static void parts_free(void)
{
    int i;

    for (i = 0; i < EZ2_BPMLINE_TOP; i++) {
        if (B.part[i]) ezTextureFree(B.part[i]);
        B.part[i] = 0;
    }
}

void bpmbar_close(void)
{
    int i;

    parts_free();
    for (i = 0; i < 10; i++)
        if (B.digit[i]) ezTextureFree(B.digit[i]);
    for (i = 0; i < 2; i++)
        if (B.word[i]) ezTextureFree(B.word[i]);
    if (B.mask) ezTextureFree(B.mask);
    if (B.art) ezTextureFree(B.art);
    memset(&B, 0, sizeof B);
}

/* The chart the cursor is on, "" for none. Another of the same song keeps the window
 * up while it is read, and most often has the same line. */
static void follow(const char *path, ez2_mode mode)
{
    ez2_bpmline got;
    int r;

    if (strcmp(B.path, path) != 0) {
        const char *s = strrchr(path, '/');

        if (!s || strncmp(B.path, path, (size_t)(s - path + 1)) != 0) {
            memset(&B.line, 0, sizeof B.line);
            B.open = 0;
        }
        snprintf(B.path, sizeof B.path, "%s", path);
        B.rest = 0;
    }
    if (!path[0] || B.rest == -2)
        return;
    if (B.rest >= 0) {
        if (++B.rest < REST)
            return;
        B.rest = -1;
        ahead_tempo(path, mode);
    }
    r = ahead_tempo_take(&got);
    if (r == 0)
        return;
    if (r < 0) {                        /* it was dropped: again */
        B.rest = 0;
        return;
    }
    B.rest = -2;
    if (memcmp(&got, &B.line, sizeof got) != 0) {
        int i;

        if (got.kind != B.line.kind || got.kind == EZ2_BPMLINE_NONE)
            B.open = 0;
        B.line = got;
        parts_free();
        for (i = 0; got.kind == EZ2_BPMLINE_TOPS && i < got.tops; i++) {
            char s[8];
            const int pct = (int)(got.top[i].part * 100.0f + 0.5f);

            snprintf(s, sizeof s, "%d%%", pct < 1 ? 1 : pct);
            B.part[i] = words(s, PART_W, 1);
        }
    }
    if (getenv("EZ2_TRACE_SCREENS")) {
        printf("tempo: %s, %s, %d moves:", strrchr(path, '/') ? strrchr(path, '/') + 1 : path,
               got.kind == EZ2_BPMLINE_TOPS ? "most" : got.kind == EZ2_BPMLINE_LINE ? "line" : "one", got.moves);
        for (r = 0; r < (got.kind == EZ2_BPMLINE_TOPS ? got.tops : got.n); r++)
            printf(" %g", (double)(got.kind == EZ2_BPMLINE_TOPS ? got.top[r].bpm : got.seg[r].bpm));
        printf("\n");
    }
}

/* The slowest and the fastest of a chart's tempo, `lo` 0 where there is one: for the songs the
 * game's table, which has them for its own, does not know. 0 = not read yet. */
int bpmbar_range(const char *path, float *lo, float *hi)
{
    const char *s = strrchr(path, '/');
    int i;

    if (!s || strncmp(B.path, path, (size_t)(s - path + 1)) != 0)
        return 0;
    *lo = *hi = 0.0f;
    for (i = 0; i < B.line.n; i++) {
        const float b = B.line.seg[i].bpm > 999.0f ? 999.0f : B.line.seg[i].bpm;

        if (b < 1.0f)                   /* a stop */
            continue;
        if (*hi == 0.0f || b > *hi) *hi = b;
        if (*lo == 0.0f || b < *lo) *lo = b;
    }
    if (*hi - *lo < 0.01f)
        *lo = 0.0f;
    return *hi > 0.0f;
}

static unsigned colour(float bpm)
{
    const float m = B.line.top[0].bpm;

    return bpm > m * 1.02f ? FASTER : bpm < m * 0.98f ? SLOWER : MAIN;
}

static int whole(float bpm) { return bpm >= 9999.0f ? 9999 : (int)(bpm + 0.5f); }

static float number_w(int n) { return n > 999 ? 36.0f : n > 99 ? 27.0f : n > 9 ? 18.0f : 9.0f; }

/* About `cx`; the digits' ink is 11 high, from y + 2. */
static void number(int n, float cx, float y, unsigned rgb)
{
    char s[8];
    float x = (float)(int)(cx - number_w(n) * 0.5f + 0.5f);
    int i;

    snprintf(s, sizeof s, "%d", n);
    for (i = 0; s[i]; i++, x += 9.0f) {
        EzTexture *t = B.digit[s[i] - '0'];

        ezBindTexture(0, t);
        if (t)
            ezDrawTex(t, x - 3.0f, y, 16.0f, 16.0f, rgb);
    }
}

/* The result's panel as its clip draws it: its upper and lower edge brought together, and
 * all but the frame at the right pressed into this window's width, for the panel's own
 * fall of light. */
static void window(EzTexture *t, float x, float y, int src, int dst, unsigned argb)
{
    static const float cut[4][7] = { { 211, 3, 360, 30, 0, 0, 164 }, { 571, 3, 20, 30, 164, 0, 20 },
                                     { 211, 248, 360, 20, 0, 30, 164 }, { 571, 248, 20, 20, 164, 30, 20 } };
    int i;

    if (!t)
        return;
    ezBindTexture(0, t);
    ezSetBlend(src, dst);
    for (i = 0; i < 4; i++) {
        const float l = x + cut[i][4], u = y + cut[i][5], r = l + cut[i][6], b = u + cut[i][3];
        const float xy[8] = { l, u, r, u, r, b, l, b };
        const float uv[4] = { cut[i][0] / 1024.0f, cut[i][1] / 512.0f, cut[i][2] / 1024.0f, cut[i][3] / 512.0f };

        ezDrawQuad(xy, uv, argb);
    }
}

static float seg_end(int i) { return i + 1 < B.line.n ? B.line.seg[i + 1].at : (float)B.line.seconds; }

/* The tempo over the song. Its height is by ratio, as the eye takes the speed. */
static void draw_line(float x, float y, float open)
{
    const float left = x + IN, wide = W - IN * 2.0f, top = y + 27.0f, foot = y + 44.0f;
    const unsigned a = (unsigned)(open * 255.0f);
    float lo = 1e9f, hi = 0.0f, mid, span, was = 0.0f, put[EZ2_BPMLINE_MAX][2];
    int i, k, n = 0, done[EZ2_BPMLINE_MAX] = { 0 }, shown[EZ2_BPMLINE_MAX];

    for (i = 0; i < B.line.n; i++) {
        lo = B.line.seg[i].bpm < lo ? B.line.seg[i].bpm : lo;
        hi = B.line.seg[i].bpm > hi ? B.line.seg[i].bpm : hi;
    }
    span = logf(hi / lo);
    mid = logf(hi * lo) * 0.5f;
    span = span < 0.35f ? 0.35f : span;     /* a little faster looks it */
    ezBindTexture(0, 0);
    ezSetBlend(5, 6);
    for (i = 0; i < B.line.n; i++) {
        const float l = left + wide * open * B.line.seg[i].at / (float)B.line.seconds;
        float r = left + wide * open * seg_end(i) / (float)B.line.seconds;
        const float v = (top + foot) * 0.5f - (logf(B.line.seg[i].bpm) - mid) / span * (foot - top - 2.0f);
        const unsigned c = colour(B.line.seg[i].bpm);

        r = r < l + 1.0f ? l + 1.0f : r;
        ezDrawRectV(l, v, r, foot + 2.0f, (a * 90 / 255) << 24 | c, (a * 14 / 255) << 24 | c);
        if (i)                          /* the step to it */
            ezDrawRect(l - 0.5f, was < v ? was : v, l + 0.5f, (was < v ? v : was) + 1.0f, (a * 150 / 255) << 24 | 0xc8e6f0);
        ezDrawRect(l, v - 1.0f, r, v + 1.0f, a << 24 | c);
        was = v;
    }
    /* The numbers where there is room: the slowest and the fastest, which may be short and
     * have one place, the main tempo, then whichever lasts longest; one that was said
     * already only where the stretch is as wide as its number, and the steps of a slide
     * last. A long stretch has its number about its middle or beside it. */
    ezSetBlend(2, 2);
    for (k = 0; k < B.line.n; k++) {
        float best = -1.0f, cx = 0.0f, w, l, r;
        int at = -1, num, step;

        for (i = 0; i < B.line.n; i++) {
            const float bpm = B.line.seg[i].bpm;
            float len = seg_end(i) - B.line.seg[i].at;
            int said = 0, m;

            for (m = 0; m < n; m++)
                said |= shown[m] == whole(bpm);
            if (said && len * wide < number_w(whole(bpm)) * 0.7f * (float)B.line.seconds)
                continue;
            len += said ? 5000.0f : bpm == hi || bpm == lo ? 30000.0f : colour(bpm) == MAIN ? 20000.0f : len > B.line.seconds * 0.03 ? 10000.0f : 0.0f;
            if (!done[i] && len > best) {
                best = len;
                at = i;
            }
        }
        if (at < 0)
            break;
        done[at] = 1;
        num = whole(B.line.seg[at].bpm);
        w = number_w(num);
        l = left + wide * B.line.seg[at].at / (float)B.line.seconds + w * 0.5f;
        r = left + wide * seg_end(at) / (float)B.line.seconds - w * 0.5f;
        if (l > r)
            l = r = (l + r) * 0.5f;
        for (step = 0; step < 60; step++) {
            cx = (l + r) * 0.5f + (float)((step + 1) / 2) * (step & 1 ? 3.0f : -3.0f);
            if (step && (cx < l || cx > r))
                continue;
            cx = cx < left + w * 0.5f ? left + w * 0.5f : cx > left + wide - w * 0.5f ? left + wide - w * 0.5f : cx;
            for (i = 0; i < n && (cx + w * 0.5f + 5.0f < put[i][0] || cx - w * 0.5f - 5.0f > put[i][1]); i++)
                ;
            if (i == n)
                break;
        }
        if (step == 60)
            continue;
        put[n][0] = cx - w * 0.5f;
        put[n][1] = cx + w * 0.5f;
        shown[n++] = num;
        number(num, cx, y + 10.0f, rankbar_lit(colour(B.line.seg[at].bpm) == MAIN ? 0xffffff : colour(B.line.seg[at].bpm), open));
    }
}

/* The tempos it is longest at, and for how much of it. */
static void draw_tops(float x, float y, float open)
{
    const float left = x + IN, wide = W - IN * 2.0f;
    const unsigned a = (unsigned)(open * 255.0f);
    float at = left;
    int i;

    for (i = 0; i < B.line.tops; i++) {
        const float cx = left + wide * ((float)i + 0.5f) / EZ2_BPMLINE_TOP;
        const unsigned c = colour(B.line.top[i].bpm);
        const float to = at + wide * open * B.line.top[i].part;

        ezSetBlend(2, 2);
        number(whole(B.line.top[i].bpm), cx, y + 12.0f, rankbar_lit(i ? c : 0xffffff, open));
        ezSetBlend(5, 6);
        if (B.part[i]) {
            ezBindTexture(0, B.part[i]);
            ezDrawTex(B.part[i], cx - PART_W * 0.5f + 1.0f, y + 27.0f, PART_W, WORD_H, a << 24 | (i ? 0xa9c6d4 : MAIN));
        }
        ezBindTexture(0, 0);
        ezDrawRect(at, y + 42.0f, to - 1.0f, y + 45.0f, a << 24 | c);
        at = to;
    }
    ezBindTexture(0, 0);
    if (left + wide * open > at)
        ezDrawRect(at, y + 42.0f, left + wide * open, y + 45.0f, a << 24 | 0x12384c);
}

void bpmbar_draw(const struct ez2_screen_spec *spec, const char *path, ez2_mode mode, float x, float y, float show)
{
    float open;
    unsigned a;
    int src, dst;

    follow(path ? path : "", mode);
    if (B.line.kind == EZ2_BPMLINE_NONE || show <= 0.0f)
        return;
    if (!B.loaded)
        load(spec);
    B.open += B.open < OPEN_FOR;
    open = 1.0f - (float)B.open / OPEN_FOR;
    open = 1.0f - open * open * open;
    open *= show < 1.0f ? show : 1.0f;
    a = (unsigned)(open * 255.0f);
    ezGetBlend(&src, &dst);
    ezSetCombiner(0);
    window(B.mask, x, y, 9, 6, a << 24 | a << 16 | a << 8 | a);
    window(B.art, x, y, 2, 2, rankbar_lit(0xffffff, open));
    ezSetBlend(5, 6);
    if (B.word[B.line.kind == EZ2_BPMLINE_TOPS]) {
        ezBindTexture(0, B.word[B.line.kind == EZ2_BPMLINE_TOPS]);
        ezDrawTex(B.word[B.line.kind == EZ2_BPMLINE_TOPS], x + IN - 1.0f, y + 1.0f, WORD_W, WORD_H, a << 24 | MAIN);
    }
    if (B.line.kind == EZ2_BPMLINE_LINE)
        draw_line(x, y, open);
    else
        draw_tops(x, y, open);
    ezBindTexture(0, 0);
    ezSetBlend(src, dst);
}
