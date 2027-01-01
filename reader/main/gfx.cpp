/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
#include "gfx.h"

#include <cmath>
#include <cstring>

#ifdef ESP_PLATFORM
#include "esp_attr.h"
#else
#define IRAM_ATTR
#define DRAM_ATTR
#endif

#define TILE    8
#define TX      (GW / TILE)
#define TY      (GH / TILE)
#define LIST    160
#define IDS     1024
#define BUDGET  37000                        /* pixels a picture; the wire has 41700 */
#define WINDOW  65                           /* what opening a window costs, in pixels */

enum Op : uint8_t { SPRITE, WIDE, TEXT, RECT, PANEL, BAND, RING, RECORD, QR };

struct Cmd {
    uint16_t    id;
    Op          op;
    uint8_t     a;
    int16_t     x, y, w, h;
    int16_t     x0, y0, x1, y1;              /* what of it shows */
    uint16_t    c;
    int16_t     s;                           /* shine, thickness or turn */
    const void *p;
    char        t[32];
};

static const uint8_t *s_as;

static inline const uint8_t *in(uint32_t off) { return s_as + off; }
static Cmd            s_list[2][LIST];
static int            s_n[2], s_cur;
static int16_t        s_where[IDS];          /* in the last list, by id */
static int            s_id, s_a = 32;
static Rect           s_clip;
static uint32_t       s_dirty[TY];
static int            s_left;
static int            s_from;                /* the row of tiles a late picture goes on from */

static uint8_t  s_polar[92][92][2];          /* radius (halves), angle */
static uint16_t s_band_c[GW];
static uint8_t  s_band_a[GW], s_band_l[GW];

static inline uint16_t mix(uint16_t d, uint16_t s, uint32_t a)
{
    uint32_t D = (d | (uint32_t)d << 16) & 0x07E0F81F, S = (s | (uint32_t)s << 16) & 0x07E0F81F;
    D = (D + ((S - D) * a >> 5)) & 0x07E0F81F;
    return (uint16_t)(D | D >> 16);
}

uint16_t gfx_mix(uint16_t from, uint16_t to, int a) { return mix(from, to, a < 0 ? 0 : a > 32 ? 32 : a); }

void gfx_init(const uint8_t *assets)
{
    s_as = assets;
    for (int y = 0; y < 92; y++) {
        for (int x = 0; x < 92; x++) {
            float dx = x - 45.5f, dy = y - 45.5f, r = sqrtf(dx * dx + dy * dy) * 2;
            s_polar[y][x][0] = (uint8_t)(r > 255 ? 255 : r + .5f);
            s_polar[y][x][1] = (uint8_t)(int)(atan2f(dy, dx) * 40.7437f + 256);
        }
    }
    for (int x = 0; x < GW; x++) {
        float u = x / 223.f, v = u < .55f ? .05f + u / .55f * .50f : .55f + (u - .55f) / .45f * .20f;
        s_band_a[x] = (uint8_t)(v * 32);
        s_band_c[x] = mix(rgb(0x0a4c9a), rgb(0x1272d8), u < .55f ? 0 : u > 1 ? 32 : (int)((u - .55f) / .45f * 32));
        s_band_l[x] = (uint8_t)(u < .6f ? 5 + u / .6f * 27 : 32);
    }
    gfx_all();
}

void gfx_all(void)
{
    for (auto &r : s_dirty) r = (1u << TX) - 1;
}

/* ---- the list --------------------------------------------------------------- */

void gfx_begin(void)
{
    s_cur ^= 1;
    s_n[s_cur] = 0;
    s_id   = 0;
    s_a    = 32;
    s_clip = { 0, 0, GW, GH };
}

void gfx_id(int id) { s_id = id; }
void gfx_alpha(int a) { s_a = a; }
void gfx_unclip(Rect o) { s_clip = o; }

Rect gfx_clip(Rect r)
{
    Rect o = s_clip;
    int  x0 = r.x > o.x ? r.x : o.x, y0 = r.y > o.y ? r.y : o.y;
    int  x1 = r.x + r.w < o.x + o.w ? r.x + r.w : o.x + o.w, y1 = r.y + r.h < o.y + o.h ? r.y + r.h : o.y + o.h;
    s_clip = { (int16_t)x0, (int16_t)y0, (int16_t)(x1 > x0 ? x1 - x0 : 0), (int16_t)(y1 > y0 ? y1 - y0 : 0) };
    return o;
}

/* (bx, by, bw, bh): where it can leave ink. */
static Cmd *add(Op op, int x, int y, int w, int h, int a, int bx, int by, int bw, int bh)
{
    int id = s_id++;
    int x0 = bx > s_clip.x ? bx : s_clip.x, y0 = by > s_clip.y ? by : s_clip.y;
    int x1 = bx + bw < s_clip.x + s_clip.w ? bx + bw : s_clip.x + s_clip.w;
    int y1 = by + bh < s_clip.y + s_clip.h ? by + bh : s_clip.y + s_clip.h;

    a = a * s_a >> 5;
    if (x0 >= x1 || y0 >= y1 || a <= 0 || s_n[s_cur] == LIST || id >= IDS) {
        return nullptr;
    }
    Cmd *c = &s_list[s_cur][s_n[s_cur]++];
    memset(c, 0, sizeof *c);
    c->id = id; c->op = op; c->a = a > 32 ? 32 : a;
    c->x = x; c->y = y; c->w = w; c->h = h;
    c->x0 = x0; c->y0 = y0; c->x1 = x1; c->y1 = y1;
    c->s = NO_SHINE;
    return c;
}
#define ADD(op, x, y, w, h, a) add(op, x, y, w, h, a, x, y, w, h)

void gfx_sprite(const Sprite &s, int x, int y, int a)
{
    if (Cmd *c = ADD(SPRITE, x, y, s.w, s.h, a)) c->p = &s;
}

/* A shine that is not over the thing now is no shine: nothing to send. */
static int shine_on(int s, int x, int w, int h)
{
    return s > x - 16 && s < x + w + h / 2 + 16 ? s : NO_SHINE;
}

void gfx_wide(const Sprite &s, int x, int y, int w, int a, int shine)
{
    if (Cmd *c = ADD(WIDE, x, y, w, s.h, a)) { c->p = &s; c->s = shine_on(shine, x, w, s.h); }
}

static const Glyph *next_glyph(const Font &f, const char *&s)
{
    uint8_t ch = (uint8_t)*s++;
    if (ch == 0xE2) {                        /* the only one beyond ASCII: a long dash */
        while ((*s & 0xC0) == 0x80) s++;
        return &f.g[95];
    }
    return &f.g[ch < 32 || ch > 126 ? '?' - 32 : ch - 32];
}

int gfx_text_width(const Font &f, const char *s)
{
    int w = 0;
    while (*s) w += next_glyph(f, s)->adv;
    return (w + 8) / 16;
}

void gfx_text(const Font &f, const char *s, int x, int w, int mid, Align al, uint16_t col, int a, int shine)
{
    char t[32];
    int  n = 0;
    while (s[n] && n < 31) { t[n] = s[n]; n++; }
    t[n] = 0;
    int tw = gfx_text_width(f, t);
    while (tw > w && n > 2) {                /* too long: cut, with two dots */
        t[--n] = 0; t[n - 1] = t[n - 2] = '.';
        tw = gfx_text_width(f, t);
    }
    x += al == LEFT ? 0 : al == RIGHT ? w - tw : (w - tw) / 2;

    int y = mid + (f.cap + 1) / 2, pen = 0, l = 999, r = -999, u = 999, d = -999;
    for (const char *q = t; *q;) {
        const Glyph *g = next_glyph(f, q);
        if (g->w) {
            int gx = (pen + 8) / 16 + g->x;
            if (gx < l) l = gx;
            if (gx + g->w > r) r = gx + g->w;
            if (g->y < u) u = g->y;
            if (g->y + g->h > d) d = g->y + g->h;
        }
        pen += g->adv;
    }
    if (r < l) { s_id++; return; }
    if (Cmd *c = add(TEXT, x, y, tw, f.size, a, x + l, y + u, r - l, d - u)) {
        c->p = &f; c->c = col; memcpy(c->t, t, n);
        c->s = shine_on(shine, x, tw, f.size);
    }
}

void gfx_rect(int x, int y, int w, int h, uint16_t col, int a)
{
    if (Cmd *c = ADD(RECT, x, y, w, h, a)) c->c = col;
}
void gfx_qr(const uint64_t *rows, int serial, int x, int y, int side, int scale)
{
    if (Cmd *c = ADD(QR, x, y, side * scale, side * scale, 32)) { c->p = rows; c->s = serial; c->c = scale; }
}

void gfx_panel(int x, int y, int w, int h) { ADD(PANEL, x, y, w, h, 32); }
void gfx_band(int x, int y, int w, int h) { ADD(BAND, x, y, w, h, 32); }
void gfx_ring(int x, int y, int r, int thick, uint16_t col, int a)
{
    if (Cmd *c = ADD(RING, x - r - 1, y - r - 1, 2 * r + 2, 2 * r + 2, a)) { c->c = col; c->s = thick; }
}
void gfx_record(int x, int y, int turn)
{
    if (Cmd *c = ADD(RECORD, x - 46, y - 46, 92, 92, 32)) c->s = turn & 255;
}
/* ---- pixels ------------------------------------------------------------------ */

static inline int shine_at(int s, int x, int row)
{
    int d = x + row / 2 - s;
    if (d < 0) d = -d;
    return d < 16 ? 16 - d : 0;
}

/* Row `y` of `c`, from x0 to x1, over `o` (which is at x0). */
static void IRAM_ATTR draw_row(const Cmd &c, int y, int x0, int x1, uint16_t *o)
{
    const int n = x1 - x0, row = y - c.y, a = c.a;

    switch (c.op) {
    case SPRITE: {
        const Sprite   &s  = *(const Sprite *)c.p;
        const uint16_t *px = (const uint16_t *)in(s.px) + row * s.w + x0 - c.x;
        if (!s.al) {
            if (a == 32) memcpy(o, px, n * 2);
            else for (int i = 0; i < n; i++) o[i] = mix(o[i], px[i], a);
            return;
        }
        const uint8_t *al = in(s.al) + row * s.w + x0 - c.x;
        for (int i = 0; i < n; i++) {
            int v = a == 32 ? al[i] : al[i] * a >> 5;
            if (v == 32) o[i] = px[i];
            else if (v) o[i] = mix(o[i], px[i], v);
        }
        return;
    }
    case WIDE: {
        const Sprite   &s   = *(const Sprite *)c.p;
        const uint16_t *px  = (const uint16_t *)(s_as + s.px) + row * s.w;
        const uint8_t  *al  = s_as + s.al + row * s.w;
        const int       end = s.w / 2, right = c.w - (s.w - end - 1);
        for (int i = 0, x = x0 - c.x; i < n; i++, x++) {
            int      k = x < end ? x : x >= right ? s.w - (c.w - x) : end;
            int      v = al[k] * a >> 5;
            uint16_t p = px[k];
            if (!v) continue;
            if (c.s != NO_SHINE) p = mix(p, 0xFFFF, shine_at(c.s, x + c.x, row));
            o[i] = v == 32 ? p : mix(o[i], p, v);
        }
        return;
    }
    case TEXT: {
        const Font &f   = *(const Font *)c.p;
        int         pen = 0;
        for (const char *q = c.t; *q;) {
            const Glyph *g  = next_glyph(f, q);
            int          gx = c.x + (pen + 8) / 16 + g->x, gr = row - g->y;
            pen += g->adv;
            if (gr < 0 || gr >= g->h || gx >= x1 || gx + g->w <= x0) continue;
            const uint8_t *al = s_as + g->off + gr * g->w;
            int            i  = gx < x0 ? x0 - gx : 0, e = gx + g->w > x1 ? x1 - gx : g->w;
            for (; i < e; i++) {
                int v = al[i] * a >> 5;
                if (!v) continue;
                uint16_t p = c.s == NO_SHINE ? c.c : mix(c.c, 0xFFFF, 2 * shine_at(c.s, gx + i, row + f.size));
                uint16_t &d = o[gx + i - x0];
                d = v == 32 ? p : mix(d, p, v);
            }
        }
        return;
    }
    case RECT:
        if (a == 32) for (int i = 0; i < n; i++) o[i] = c.c;
        else for (int i = 0; i < n; i++) o[i] = mix(o[i], c.c, a);
        return;
    case PANEL: {
        if (row < 2 || row >= c.h - 2) {
            for (int i = 0; i < n; i++) o[i] = rgb(0x12b4ff);
            return;
        }
        int      u = row * 100 / c.h;
        uint16_t p = u < 40 ? mix(rgb(0x101820), rgb(0x060a10), u * 32 / 40) : mix(rgb(0x060a10), rgb(0x04070c), (u - 40) * 32 / 60);
        for (int i = 0; i < n; i++) o[i] = mix(o[i], p, 30);
        if (x0 == c.x) o[0] = rgb(0x0b5f8e);
        if (x1 == c.x + c.w) o[n - 1] = rgb(0x0b5f8e);
        return;
    }
    case BAND:
        for (int i = 0, x = x0 - c.x; i < n; i++, x++) {
            if (row >= c.h - 2) o[i] = mix(o[i], mix(rgb(0x22b8ff), rgb(0xd8f8ff), x < 134 ? 0 : (x - 134) * 32 / 90), s_band_l[x]);
            else if (row == 0) o[i] = mix(o[i], rgb(0x1c8cf0), x * 19 / 224);
            else o[i] = mix(o[i], s_band_c[x], s_band_a[x]);
        }
        return;
    case RING: {
        const float cx = c.x + c.w * .5f - .5f, cy = c.y + c.h * .5f - .5f, r = c.w * .5f - 1, dy = y - cy;
        for (int i = 0; i < n; i++) {
            float dx = x0 + i - cx, d = fabsf(sqrtf(dx * dx + dy * dy) - (r - c.s * .5f)) - c.s * .5f;
            if (d < 1) o[i] = mix(o[i], c.c, d <= 0 ? a : (int)((1 - d) * a));
        }
        return;
    }
    case QR: {
        const uint64_t bits = ((const uint64_t *)c.p)[row / c.c];
        for (int i = 0, x = x0 - c.x; i < n; i++, x++) if (bits >> (x / c.c) & 1) o[i] = 0;
        return;
    }
    case RECORD:
        for (int i = 0, x = x0 - c.x; i < n; i++, x++) {
            const int r = s_polar[row][x][0], w = s_polar[row][x][1], t = (uint8_t)(w - c.s);
            uint16_t  p;
            int       v = 32;
            if (r > 91) continue;
            if (r < 11) p = rgb(0x061326);
            else if (r < 42) p = r > 18 && r < 34 && t < 40 ? rgb(0xd8f8ff) : r > 39 ? rgb(0x0b3f66) : rgb(0x1c8cd8);     /* the label, and a mark that shows it turning */
            else if (r > 84) {
                p = t < 26 || (t > 85 && t < 111) || (t > 170 && t < 196) ? rgb(0xd8f8ff) : rgb(0x19a8f0);
                if (r == 91) v = 16;
            } else {                         /* grooves, and the light that lies still on them */
                int k = (w * 2 + 40) & 255, g = k < 128 ? k : 255 - k;
                p = mix(rgb(0x05101f), rgb(0x2a86c8), (g > 84 ? (g - 84) * 3 / 5 : 0) + (r % 10 < 2 ? 9 : 0));
            }
            v = v * (x < 40 ? 14 + x * 18 / 40 : 32) >> 5;
            o[i] = v == 32 ? p : mix(o[i], p, v);
        }
        return;
    }
}

static bool covers(const Cmd &c, const Rect &r)
{
    if (c.a != 32 || c.x0 > r.x || c.y0 > r.y || c.x1 < r.x + r.w || c.y1 < r.y + r.h) return false;
    return c.op == RECT || (c.op == SPRITE && !((const Sprite *)c.p)->al);
}

void IRAM_ATTR gfx_compose(Rect r, uint16_t *out)
{
    const Cmd *l = s_list[s_cur];
    const int  n = s_n[s_cur];
    int        i = n - 1;

    while (i > 0 && !covers(l[i], r)) i--;
    if (n == 0 || !covers(l[i], r)) memset(out, 0, (size_t)r.w * r.h * 2);
    for (; i < n; i++) {
        const Cmd &c  = l[i];
        const int  x0 = c.x0 > r.x ? c.x0 : r.x, x1 = c.x1 < r.x + r.w ? c.x1 : r.x + r.w;
        const int  y0 = c.y0 > r.y ? c.y0 : r.y, y1 = c.y1 < r.y + r.h ? c.y1 : r.y + r.h;
        if (x0 >= x1) continue;
        for (int y = y0; y < y1; y++) draw_row(c, y, x0, x1, out + (y - r.y) * r.w + x0 - r.x);
    }
}

/* ---- what changed ------------------------------------------------------------- */

static void mark(const Cmd &c)
{
    const int      a = c.x0 / TILE, b = (c.x1 - 1) / TILE;
    const uint32_t m = ((2u << b) - 1) & ~((1u << a) - 1);
    for (int y = c.y0 / TILE; y <= (c.y1 - 1) / TILE; y++) s_dirty[y] |= m;
}

static void compare(void)
{
    const Cmd *now = s_list[s_cur], *was = s_list[s_cur ^ 1];
    const int  n = s_n[s_cur], m = s_n[s_cur ^ 1];

    memset(s_where, -1, sizeof s_where);
    for (int i = 0; i < m; i++) s_where[was[i].id] = i;
    for (int i = 0; i < n; i++) {
        const int k = s_where[now[i].id];
        s_where[now[i].id] = -1;
        if (k >= 0 && memcmp(&now[i], &was[k], sizeof(Cmd)) == 0) {
            continue;
        }
        mark(now[i]);
        if (k >= 0) mark(was[k]);
    }
    for (int i = 0; i < m; i++) {
        if (s_where[was[i].id] == i) mark(was[i]);
    }
}

static void IRAM_ATTR swap(uint16_t *p, int n)
{
    uint32_t *t = (uint32_t *)p;
    for (n = (n + 1) / 2; n-- > 0; t++) *t = (*t & 0x00FF00FF) << 8 | (*t >> 8 & 0x00FF00FF);
}

int gfx_left(void) { return s_left; }

GfxStats IRAM_ATTR gfx_end(uint16_t *(*buf)(int), void (*send)(int, int, int, int, const uint16_t *))
{
    GfxStats st = {};
    int      left = BUDGET, at = s_from;

    compare();
    s_from = 0;
    s_left = 0;
    for (auto d : s_dirty) s_left += __builtin_popcount(d) * TILE * TILE;
    if (s_left > BUDGET) s_left = BUDGET;
    /* Row by row of tiles, from where the last picture had to stop. A run goes
     * over one clean tile rather than open a second window, and down as long as
     * the rows below have the same run. */
    for (int k = 0; k < TY && left > 0; k++, at = at + 1 == TY ? 0 : at + 1) {
        while (s_dirty[at]) {
            int a = __builtin_ctz(s_dirty[at]), b = a;
            while (b < TX && (s_dirty[at] >> b & 1 || (b + 1 < TX && s_dirty[at] >> (b + 1) & 1))) b++;
            const uint32_t run = ((1u << (b - a)) - 1) << a;
            const int      w = (b - a) * TILE, most = GFX_BLOCK / w / TILE;
            const uint32_t is = s_dirty[at] & run;
            int            rows = 1;
            while (rows < most && at + rows < TY && (s_dirty[at + rows] & run) == is &&
                   !(a > 0 && s_dirty[at + rows] >> (a - 1) & 1) && !(b < TX && s_dirty[at + rows] >> b & 1)) {
                rows++;
            }
            uint16_t *o = buf(w * rows * TILE);
            if (!o) { left = 0; break; }
            for (int i = 0; i < rows; i++) s_dirty[at + i] &= ~run;
            const Rect r = { (int16_t)(a * TILE), (int16_t)(at * TILE), (int16_t)w, (int16_t)(rows * TILE) };
            gfx_compose(r, o);
            swap(o, r.w * r.h);
            send(r.x, r.y, r.w, r.h, o);
            s_left -= r.w * r.h;
            st.px += r.w * r.h;
            st.rects++;
            left -= r.w * r.h + WINDOW;
            if (left <= 0) break;
        }
        if (left <= 0) s_from = at;
    }
    for (auto d : s_dirty) st.late += __builtin_popcount(d);
    if (!st.late) s_from = 0;
    return st;
}
