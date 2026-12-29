/* The lane covers. See lanecover.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "lanecover.h"

#include <math.h>
#include <stddef.h>

static const char *const kName[EZ2_COVER_DESIGNS] = {
    "BLACK", "FINAL", "FN", "TRAVELER", "NIGHT", "EVOLVE", "AZURE", "STEEL"
};

const char *ez2_cover_name(int design)
{
    return design >= 0 && design < EZ2_COVER_DESIGNS ? kName[design] : "";
}

static void clamp_one(ez2_cover *c, int first)
{
    c->on = c->on != 0;
    if (c->design < 0 || c->design >= EZ2_COVER_DESIGNS)
        c->design = 0;
    if (c->at <= 0)
        c->at = first;
    if (c->at < EZ2_COVER_MIN)
        c->at = EZ2_COVER_MIN;
    if (c->at > EZ2_COVER_MAX)
        c->at = EZ2_COVER_MAX;
}

void ez2_covers_clamp(ez2_covers *c)
{
    clamp_one(&c->cover, EZ2_COVER_FIRST);
    clamp_one(&c->lift, EZ2_LIFT_FIRST);
    if (c->combo < 0 || c->combo > 100)
        c->combo = c->combo < 0 ? 0 : 100;
    if (c->judge < 0 || c->judge > 100)
        c->judge = c->judge < 0 ? 0 : 100;
    if (!c->cover.on || !c->lift.on)
        return;
    if (c->lift.at > EZ2_COVERS_MAX - EZ2_COVER_MIN)
        c->lift.at = EZ2_COVERS_MAX - EZ2_COVER_MIN;
    if (c->cover.at > EZ2_COVERS_MAX - c->lift.at)
        c->cover.at = EZ2_COVERS_MAX - c->lift.at;
}

int ez2_cover_number(const ez2_covers *c, int number)
{
    int seen = 100 - (c->cover.on ? c->cover.at : 0) - (c->lift.on ? c->lift.at : 0);

    return seen >= 100 || seen <= 0 ? number : (number * 100 + seen / 2) / seen;
}

/* ---- the brush --------------------------------------------------------------
 * One pixel at a time. `x` is from the middle of the plate and `y` away from
 * the edge that is seen (up, or for a lift down), in the game's pixels; a shape is its distance, less than 0 inside,
 * and an edge is one pixel of the picture wide. */
typedef struct { float r, g, b, u; } Ink;

static float clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
static float lerp(float a, float b, float t) { return a + (b - a) * t; }

static void over(Ink *p, unsigned rgb, float a)
{
    a = clamp01(a);
    p->r = lerp(p->r, (float)(rgb >> 16 & 255), a);
    p->g = lerp(p->g, (float)(rgb >> 8 & 255), a);
    p->b = lerp(p->b, (float)(rgb & 255), a);
}

static void light(Ink *p, unsigned rgb, float a)
{
    p->r += (float)(rgb >> 16 & 255) * a;
    p->g += (float)(rgb >> 8 & 255) * a;
    p->b += (float)(rgb & 255) * a;
}

static void shade(Ink *p, float k) { p->r *= k; p->g *= k; p->b *= k; }

static float in(const Ink *p, float d) { return clamp01(0.5f - d * p->u); }
static void fill(Ink *p, float d, unsigned rgb, float a) { over(p, rgb, in(p, d) * a); }
static void line(Ink *p, float d, float w, unsigned rgb, float a) { over(p, rgb, in(p, fabsf(d) - w * 0.5f) * a); }
static void glow(Ink *p, float d, float reach, unsigned rgb, float a)
{
    float k = clamp01(1.0f - fabsf(d) / reach);

    light(p, rgb, k * k * a);
}

/* a box about (0, 0), its corners cut by `c` */
static float cut_box(float x, float y, float hw, float hh, float c)
{
    float ax = fabsf(x) - hw, ay = fabsf(y) - hh, d = ax > ay ? ax : ay, e = (ax + ay + c) * 0.70711f;

    return d > e ? d : e;
}

static float round_box(float x, float y, float hw, float hh, float r)
{
    float ax = fabsf(x) - hw + r, ay = fabsf(y) - hh + r;
    float ox = ax > 0.0f ? ax : 0.0f, oy = ay > 0.0f ? ay : 0.0f, i = ax > ay ? ax : ay;

    return sqrtf(ox * ox + oy * oy) + (i < 0.0f ? i : 0.0f) - r;
}

static float ring_d(float x, float y, float r) { return sqrtf(x * x + y * y) - r; }

/* where `y` is in a pattern `pitch` high, about its middle; which one in *k */
static float each(float y, float pitch, int *k)
{
    float n = floorf(y / pitch);

    if (k)
        *k = (int)n;
    return y - (n + 0.5f) * pitch;
}

/* a point of the honeycomb: the distance to its nearest wall */
static float comb(float x, float y, float size)
{
    const float sx = size * 1.73205f, sy = size * 3.0f;
    float ax = x - sx * floorf(x / sx + 0.5f), ay = y - sy * floorf(y / sy + 0.5f);
    float bx = x - sx * (floorf(x / sx) + 0.5f), by = y - sy * (floorf(y / sy) + 0.5f);
    float d;

    if (bx * bx + by * by < ax * ax + ay * ay) {
        ax = bx;
        ay = by;
    }
    ax = fabsf(ax);
    ay = fabsf(ay);
    d = ax * 0.5f + ay * 0.86603f;
    if (ax > d)
        d = ax;
    return sx * 0.5f - d;
}

static float grain(int row, int k)
{
    unsigned v = (unsigned)row * 2654435761u + (unsigned)k * 40503u;

    v ^= v >> 13;
    v *= 1274126177u;
    v ^= v >> 16;
    return (float)(v & 1023) / 1023.0f;
}

/* ---- the designs ------------------------------------------------------------- */

static void black(Ink *p, float x, float y, float hw)
{
    (void)x;
    (void)hw;
    over(p, 0x08090b, 1.0f);
    over(p, 0x15181c, clamp01(1.0f - y / 40.0f));
    line(p, y - 1.5f, 3.0f, 0x6d747c, 1.0f);
}

/* FNEX: night-blue plates edged in cyan, yellow where the hand goes */
static void final_ex(Ink *p, float x, float y, float hw)
{
    float a = fabsf(x), v, d;
    int k;

    over(p, 0x03111b, 1.0f);
    light(p, 0x0a3a50, 0.25f * clamp01(1.0f - y / 260.0f));
    line(p, fabsf(each(x, 8.0f, 0)) - 4.0f, 0.6f, 0x0c3346, 0.55f);
    line(p, fabsf(each(y, 8.0f, 0)) - 4.0f, 0.6f, 0x0c3346, 0.55f);
    if (y > 46.0f) {
        v = each(y - 46.0f, 74.0f, &k);
        d = cut_box(x, v, hw - 9.0f, 31.0f, 12.0f);
        fill(p, d, 0x062433, 0.9f);
        glow(p, d, 9.0f, 0x0a86b0, 0.35f);
        line(p, d, 1.4f, 0x19b4dc, 0.95f);
        line(p, d + 5.0f, 0.8f, 0x0e6787, 0.8f);
        fill(p, cut_box(a - (hw - 20.0f), v, 3.0f, 14.0f, 3.0f), 0x0b566f, 0.9f);
        d = cut_box(x, v, hw * 0.42f, 9.0f, 9.0f);
        fill(p, d, 0x041721, 1.0f);
        line(p, d, 1.2f, k & 1 ? 0x19b4dc : 0xd9e021, 0.9f);
        fill(p, ring_d(each(x, 13.0f, 0), v, 3.0f) + (a > 26.0f ? 99.0f : 0.0f), k & 1 ? 0x35d3f2 : 0xeef05a, 0.95f);
    }
    /* the lower edge: a shallow V, its yellow over its cyan */
    d = y - 30.0f + clamp01((a - hw * 0.35f) / (hw * 0.3f)) * 14.0f;
    fill(p, d, 0x07222f, 1.0f);
    line(p, d, 1.6f, 0xd9e021, 1.0f);
    glow(p, d, 7.0f, 0x8a9010, 0.5f);
    line(p, d + 5.0f, 1.0f, 0x19b4dc, 0.9f);
    d = ring_d(each(x, 16.0f, 0), y - 13.0f, 4.0f) + (a > 32.0f ? 99.0f : 0.0f);
    fill(p, d, a > 16.0f ? 0x35d3f2 : 0xeef05a, 0.95f);
    glow(p, d, 5.0f, 0x2a7a80, 0.5f);
    line(p, y - 1.5f, 3.0f, 0x2fd6ff, 1.0f);
    glow(p, y, 10.0f, 0x0aa0d0, 0.8f);
}

/* FN: white shoulders on royal blue, everything round */
static void fn(Ink *p, float x, float y, float hw)
{
    float a = fabsf(x), v, d, s = x + y;
    int k;

    over(p, 0x0c2f8c, 1.0f);
    light(p, 0x1a4fd0, 0.5f * clamp01(1.0f - y / 220.0f));
    fill(p, fabsf(each(s, 34.0f, 0)) - 8.0f, 0x123da6, 0.75f);
    over(p, 0x07205f, clamp01((a - hw + 14.0f) / 14.0f) * 0.7f);
    if (y > 62.0f) {
        v = each(y - 62.0f, 66.0f, &k);
        d = round_box(x, v, hw * 0.56f, 11.0f, 11.0f);
        fill(p, d - 3.0f, 0x07205f, 0.55f);
        fill(p, d, 0xf2f6ff, 1.0f);
        fill(p, d + 3.0f, k & 1 ? 0x2f6bff : 0x0f2f86, 1.0f);
        fill(p, ring_d(each(x, 14.0f, 0), v, 3.2f) + (a > 28.0f ? 99.0f : 0.0f), 0xf2f6ff, 1.0f);
    }
    d = y - 34.0f + 12.0f * (1.0f - clamp01((a - hw * 0.45f) / 13.0f)) * 1.0f;
    fill(p, d - 3.0f, 0x07205f, 0.6f);
    fill(p, d, 0xf4f7fd, 1.0f);
    over(p, 0xc3cfe8, in(p, d) * clamp01(1.0f - y / 16.0f) * 0.9f);
    d = ring_d(a - (hw - 17.0f), y - 18.0f, 10.0f);
    fill(p, d, 0x0f2f86, 1.0f);
    fill(p, d + 2.4f, 0x2f6bff, 1.0f);
    fill(p, ring_d(a - (hw - 17.0f) + 2.0f, y - 21.0f, 3.4f), 0xa9c6ff, 0.9f);
    fill(p, round_box(x, y - 11.0f, hw * 0.4f, 2.4f, 2.4f), 0x2f6bff, 1.0f);
    line(p, y - 1.5f, 3.0f, 0x2f6bff, 1.0f);
}

/* TIME TRAVELER: a silver frame about blue glass */
static void traveler(Ink *p, float x, float y, float hw, int up)
{
    float a = fabsf(x), v, d, f;
    int k;

    v = each(y - 26.0f, 92.0f, &k);
    f = 0.5f + 0.5f * clamp01((v + 46.0f) / 92.0f);
    over(p, 0xaeb8c4, 1.0f);
    over(p, 0xf0f4f8, f * 0.8f);
    line(p, fabsf(v) - 45.7f, 1.2f, 0x55606e, 1.0f);
    line(p, a - (hw - 4.0f), 1.0f, 0x6b7685, 0.9f);
    fill(p, cut_box(a - (hw - 6.5f), fabsf(v) - 34.0f, 1.6f, 6.0f, 1.0f), 0x2c84d8, 1.0f);
    d = cut_box(x, v, hw - 11.0f, 39.0f, 9.0f);
    fill(p, d - 1.6f, 0x3d4857, 1.0f);
    fill(p, d, 0x04142c, 1.0f);
    if (d < 0.0f) {
        light(p, 0x0b4c9c, 0.55f * clamp01((v + 39.0f) / 78.0f));
        line(p, fabsf(each(v, 5.0f, 0)) - 2.5f, 0.7f, 0x0d3f7c, 0.7f);
        line(p, d + 5.0f, 1.0f, 0x35a8ff, 0.8f);
        glow(p, d, 7.0f, 0x1467c0, 0.7f);
        /* the hands of a clock, and its hours */
        line(p, ring_d(x, v, 21.0f), 1.3f, 0x58c6ff, 0.95f);
        line(p, ring_d(x, v, 26.0f), 0.8f, 0x2c84d8, 0.7f);
        fill(p, round_box(x, up ? v + 7.0f : v - 7.0f, 0.9f, 8.0f, 0.9f), 0xd8f2ff, 1.0f);
        fill(p, round_box(x - 5.0f, v, 6.0f, 0.9f, 0.9f), 0xd8f2ff, 1.0f);
        fill(p, ring_d(x, v, 2.2f), 0xffffff, 1.0f);
        fill(p, cut_box(a, fabsf(v), 1.0f, 99.0f, 0.0f) > cut_box(a, fabsf(v) - 18.5f, 1.0f, 2.0f, 0.0f) ? 99.0f
                : cut_box(a, fabsf(v) - 18.5f, 1.0f, 2.0f, 0.0f), 0x58c6ff, 1.0f);
        light(p, 0xffffff, in(p, x - v * 0.5f + 12.0f) * 0.045f);
    }
    if (y < 26.0f) {
        d = y - 24.0f;
        over(p, 0xe9eef4, 1.0f);
        over(p, 0x99a5b4, clamp01(1.0f - y / 24.0f));
        line(p, d, 1.4f, 0x55606e, 1.0f);
        d = cut_box(x, y - 13.0f, hw * 0.55f, 5.5f, 4.0f);
        fill(p, d - 1.4f, 0x3d4857, 1.0f);
        fill(p, d, 0x06234a, 1.0f);
        fill(p, cut_box(each(x, 9.0f, 0), y - 13.0f, 3.2f, 2.6f, 0.8f) + (d > -2.0f ? 99.0f : 0.0f), 0x35a8ff, 1.0f);
        fill(p, cut_box(a - (hw - 12.0f), y - 13.0f, 5.0f, 2.0f, 1.0f), 0xe2374a, 1.0f);
    }
    line(p, y - 1.5f, 3.0f, 0x35a8ff, 1.0f);
}

/* NIGHT TRAVELER: grey wings with the light behind them */
static void night(Ink *p, float x, float y, float hw)
{
    float a = fabsf(x), v, d, s, m;
    int k;

    over(p, 0x1b1c20, 1.0f);
    fill(p, fabsf(each(x + y, 6.0f, 0)) - 1.4f, 0x222429, 1.0f);
    s = y - a * 0.62f;                  /* a wing's edge falls towards the middle */
    v = each(s + 200.0f, 58.0f, &k);
    m = (v + 29.0f) / 58.0f;
    fill(p, fabsf(v) - 20.0f, 0x7f858e, 1.0f);
    over(p, 0xd9dde2, in(p, fabsf(v) - 20.0f) * clamp01(m * 1.35f - 0.25f) * 0.9f);
    over(p, 0x4a4e56, in(p, fabsf(v) - 20.0f) * clamp01((a / hw - 0.55f) * 1.6f) * 0.75f);
    line(p, v - 20.0f, 1.6f, 0xf4f6f8, 0.9f);
    line(p, v + 9.0f, 1.0f, 0x54585f, 0.9f);
    d = fabsf(v) - 29.0f;               /* between two wings */
    fill(p, fabsf(d) - 3.0f, 0xff7a10, 1.0f);
    fill(p, fabsf(d) - 1.3f, 0xffd860, 1.0f);
    glow(p, d, 15.0f, 0xc04a08, 0.6f);
    d = cut_box(x, y - 21.0f, 15.0f, 40.0f, 10.0f);
    d = a * 0.9f + fabsf(y - 26.0f) * 0.55f - 14.0f;
    fill(p, d - 2.4f, 0x17181b, 1.0f);
    fill(p, d, 0xc9ced4, 1.0f);
    fill(p, d + 3.5f, 0x2a2c31, 1.0f);
    fill(p, d + 7.0f, 0xff8c1a, 1.0f);
    glow(p, d + 7.0f, 7.0f, 0xff6a00, 0.45f);
    line(p, y - 1.5f, 3.0f, 0xffa020, 1.0f);
    glow(p, y, 9.0f, 0xd05008, 0.8f);
}

/* EVOLVE: a crimson machine, and the lozenge in the middle of it */
static void evolve(Ink *p, float x, float y, float hw)
{
    float a = fabsf(x), v, d, q;
    int k;

    v = each(y - 24.0f, 88.0f, &k);
    over(p, 0x2a060d, 1.0f);
    light(p, 0x8c1024, 0.55f * clamp01(1.0f - fabsf(v) / 44.0f));
    d = cut_box(x, v, hw - 6.0f, 41.0f, 14.0f);
    fill(p, d, 0x4c0b17, 0.85f);
    line(p, d, 1.5f, 0xd02040, 0.95f);
    line(p, d + 4.5f, 0.8f, 0x7d1526, 0.9f);
    /* notches and screws of the frame */
    fill(p, cut_box(a - (hw - 9.0f), v, 5.0f, 12.0f, 4.0f), 0x17090c, 1.0f);
    fill(p, cut_box(a - (hw - 10.0f), each(v, 5.0f, 0), 2.2f, 1.2f, 0.4f) + (fabsf(v) > 9.0f ? 99.0f : 0.0f), 0xff4a62, 1.0f);
    fill(p, ring_d(a - (hw - 24.0f), fabsf(v) - 31.0f, 2.2f), 0x17090c, 1.0f);
    q = (a + fabsf(v)) * 0.70711f;
    fill(p, q - 25.0f, 0x17090c, 1.0f);
    line(p, q - 25.0f, 1.4f, 0xe8e0e2, 0.95f);
    line(p, q - 20.0f, 3.2f, 0x4a4a50, 1.0f);
    line(p, q - 14.0f, 3.2f, 0x70707a, 1.0f);
    fill(p, q - 8.0f, 0xc01c38, 1.0f);
    fill(p, q - 4.0f, 0xffc6ce, 1.0f);
    glow(p, q - 8.0f, 9.0f, 0xd01c3c, 0.6f);
    fill(p, cut_box(a, v, 0.9f, 25.0f, 0.0f) + (q < 11.0f ? 99.0f : 0.0f), 0x17090c, 1.0f);
    if (y < 24.0f) {
        over(p, 0x17090c, 1.0f);
        line(p, y - 23.0f, 1.6f, 0xe8e0e2, 0.95f);
        fill(p, cut_box(x, y - 12.0f, hw - 8.0f, 6.0f, 5.0f), 0x7d1526, 1.0f);
        v = each(a + (y - 12.0f) * 0.8f, 13.0f, 0);
        fill(p, fabsf(v) - 3.0f + (cut_box(x, y - 12.0f, hw - 11.0f, 3.6f, 3.0f) > 0.0f ? 99.0f : 0.0f), 0xff4a62, 1.0f);
    }
    line(p, y - 1.5f, 3.0f, 0xff3a56, 1.0f);
    glow(p, y, 9.0f, 0xc01030, 0.8f);
}

/* AEIC: sky, honeycomb, and two ribbons down the sides */
static void azure(Ink *p, float x, float y, float hw)
{
    float a = fabsf(x), d, w, t = clamp01(y / 300.0f);

    over(p, 0x2aa4ea, 1.0f);
    over(p, 0x0a4fb0, t);
    d = comb(x, y - 8.0f, 13.0f);
    over(p, 0xbfeaff, clamp01(1.0f - d / 11.0f) * 0.22f);
    line(p, d, 1.5f, 0xe8f9ff, 0.75f);
    light(p, 0xffffff, in(p, comb(x - 1.2f, y - 9.6f, 13.0f) - 1.8f) * 0.10f);
    w = hw - 13.0f + 5.5f * sinf(y * 0.031f);
    d = w - a;
    fill(p, d - 2.0f, 0x083a86, 0.75f);
    fill(p, d, 0xf3fbff, 1.0f);
    fill(p, d + 3.0f, 0x1f8fe6, 1.0f);
    fill(p, d + 7.5f, 0xe2375c, 1.0f);
    over(p, 0xffffff, in(p, d + 3.0f) * clamp01(0.5f + 0.5f * sinf(y * 0.05f + 1.0f)) * 0.35f);
    d = y - 20.0f - 5.0f * cosf(x / hw * 3.14159f);
    fill(p, d - 2.5f, 0x083a86, 0.6f);
    fill(p, d, 0xf3fbff, 1.0f);
    fill(p, d + 3.0f, 0x1766c8, 1.0f);
    over(p, 0x5fd0ff, in(p, d + 3.0f) * clamp01(y / 22.0f) * 0.75f);
    fill(p, round_box(x, y - 12.0f, 23.0f, 4.0f, 4.0f), 0x062a66, 0.9f);
    fill(p, ring_d(each(x, 10.0f, 0), y - 12.0f, 2.3f) + (a > 20.0f ? 99.0f : 0.0f), 0xbff4ff, 1.0f);
    line(p, y - 1.5f, 3.0f, 0xffffff, 1.0f);
}

/* 3RD STYLE: brushed steel, bolted, with a brass band */
static void steel(Ink *p, float x, float y, float hw, int row)
{
    float a = fabsf(x), v, d, g, t;
    int k;

    v = each(y - 36.0f, 76.0f, &k);
    g = 0.5f + 0.5f * sinf(x * 0.045f + (float)k * 1.3f + v * 0.012f);
    over(p, 0x5c6066, 1.0f);
    over(p, 0xb6bbc1, g * g * 0.85f);
    shade(p, 0.86f + 0.20f * grain(row, 0));
    line(p, v - 37.4f, 1.2f, 0xe6e9ec, 0.9f);
    line(p, v + 37.4f, 1.6f, 0x202226, 1.0f);
    d = ring_d(a - (hw - 11.0f), fabsf(v) - 27.0f, 4.4f);
    fill(p, d - 1.2f, 0x2a2c30, 0.9f);
    fill(p, d, 0xcfd3d8, 1.0f);
    fill(p, fabsf((a - (hw - 11.0f)) + (fabsf(v) - 27.0f)) * 0.70711f - 0.8f + (d > -1.2f ? 99.0f : 0.0f), 0x303338, 1.0f);
    d = cut_box(x - v * 0.35f, v, hw * 0.5f, 10.0f, 4.0f);
    fill(p, d - 1.8f, 0xe3e6e9, 0.8f);
    fill(p, d, 0x141519, 1.0f);
    t = each(x - v * 0.35f, 9.0f, 0);
    fill(p, fabsf(t) - 2.6f + (d > -3.5f ? 99.0f : 0.0f), 0x2c2f35, 1.0f);
    line(p, d + 2.4f, 0.8f, 0x6d727a, 0.8f);
    if (y < 36.0f) {
        t = clamp01(y / 34.0f);
        over(p, 0x6b4408, 1.0f);
        over(p, 0xffe08a, clamp01(1.0f - fabsf(t - 0.68f) * 3.4f));
        over(p, 0xd99a20, clamp01(1.0f - fabsf(t - 0.36f) * 3.6f) * 0.9f);
        shade(p, 0.90f + 0.14f * grain(row, 7));
        line(p, y - 35.0f, 2.0f, 0x1c1408, 1.0f);
        line(p, y - 32.6f, 1.0f, 0xfff2c4, 0.9f);
        d = cut_box(x - (y - 17.0f) * 0.35f, y - 17.0f, hw * 0.62f, 5.4f, 3.0f);
        fill(p, d - 1.4f, 0xfff0bc, 0.8f);
        fill(p, d, 0x1a1206, 1.0f);
        t = each(x - (y - 17.0f) * 0.35f, 8.0f, 0);
        fill(p, fabsf(t) - 2.4f + (d > -2.0f ? 99.0f : 0.0f), fabsf(x) < 20.0f ? 0xffc23c : 0x9a6a14, 1.0f);
    }
    line(p, y - 1.5f, 3.0f, 0xffe9a8, 1.0f);
}

void ez2_cover_paint(int design, int up, int w, int h, float unit, int y0, int y1,
                     unsigned char *rgba)
{
    const float hw = (float)w / unit * 0.5f;
    int px, py;

    for (py = y0 < 0 ? 0 : y0; py < y1 && py < h; py++) {
        const float y = ((float)(up ? py + 1 : h - py) - 0.5f) / unit;
        const int row = (int)floorf(y * 2.0f);
        unsigned char *o = rgba + (size_t)py * (size_t)w * 4;

        for (px = 0; px < w; px++, o += 4) {
            const float x = ((float)px + 0.5f) / unit - hw;
            Ink p;
            float e;

            p.r = p.g = p.b = 0.0f;
            p.u = unit;
            switch (design) {
            case EZ2_COVER_FINAL:    final_ex(&p, x, y, hw); break;
            case EZ2_COVER_FN:       fn(&p, x, y, hw); break;
            case EZ2_COVER_TRAVELER: traveler(&p, x, y, hw, up); break;
            case EZ2_COVER_NIGHT:    night(&p, x, y, hw); break;
            case EZ2_COVER_EVOLVE:   evolve(&p, x, y, hw); break;
            case EZ2_COVER_AZURE:    azure(&p, x, y, hw); break;
            case EZ2_COVER_STEEL:    steel(&p, x, y, hw, row); break;
            default:                 black(&p, x, y, hw); break;
            }
            e = hw - fabsf(x);          /* the sides turn away a little */
            if (e < 5.0f && design != EZ2_COVER_BLACK)
                shade(&p, 0.62f + 0.076f * e);
            o[0] = (unsigned char)(p.r > 255.0f ? 255.0f : p.r);
            o[1] = (unsigned char)(p.g > 255.0f ? 255.0f : p.g);
            o[2] = (unsigned char)(p.b > 255.0f ? 255.0f : p.b);
            o[3] = 255;
        }
    }
}
