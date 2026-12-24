/* The canvas and the anchor transform - shared by every backend.
 * See ezanchor.h for the contract.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * This used to live twice, once per backend, and the two copies had already
 * drifted in shape by the time they were merged. It is pure arithmetic; the
 * one thing a backend has to know - "the canvas changed" - arrives through
 * ezPlatformCanvasChanged().
 */
#include "../platform.h"
#include "ezanchor.h"

/* Design space - the game's own screen. Same values every backend used. */
#define EZ_SCREEN_W 640
#define EZ_SCREEN_H 480

#define MAX_ANCHORS 8
#define ANCHOR_PLACE (-1)       /* ezPushPlace's entries, never a caller's */

static int   g_canvas_w = EZ_SCREEN_W, g_canvas_h = EZ_SCREEN_H;
static float g_xf_sx = 1.0f, g_xf_sy = 1.0f, g_xf_dx = 0.0f, g_xf_dy = 0.0f;
static int   g_anchor[MAX_ANCHORS] = { EZ_ANCHOR_CENTER };
static float g_place[MAX_ANCHORS][3];    /* scale, dx, dy of an ANCHOR_PLACE */
static int   g_anchor_depth;
static int   g_anchor_over;   /* pushes deeper than the stack; popped first */

static void anchor_apply(int a)
{
    float gutter = (float)(g_canvas_w - EZ_SCREEN_W);
    float s, s2;

    g_xf_sx = g_xf_sy = 1.0f;
    g_xf_dy = 0.0f;
    switch (a) {
    case ANCHOR_PLACE:
        g_xf_sx = g_xf_sy = g_place[g_anchor_depth][0];
        g_xf_dx = g_place[g_anchor_depth][1];
        g_xf_dy = g_place[g_anchor_depth][2];
        break;
    case EZ_ANCHOR_LEFT:
    case EZ_ANCHOR_CANVAS:
        g_xf_dx = 0.0f;
        break;
    case EZ_ANCHOR_RIGHT:
        g_xf_dx = gutter;
        break;
    case EZ_ANCHOR_COVER:
        s  = (float)g_canvas_w / (float)EZ_SCREEN_W;
        s2 = (float)g_canvas_h / (float)EZ_SCREEN_H;
        if (s2 > s)
            s = s2;
        g_xf_sx = g_xf_sy = s;
        g_xf_dx = (float)g_canvas_w * 0.5f - (float)EZ_SCREEN_W * 0.5f * s;
        g_xf_dy = (float)g_canvas_h * 0.5f - (float)EZ_SCREEN_H * 0.5f * s;
        break;
    case EZ_ANCHOR_CENTER:
    default:
        g_xf_dx = gutter * 0.5f;
        break;
    }
}

float ez_xf_x(float x) { return x * g_xf_sx + g_xf_dx; }
float ez_xf_y(float y) { return y * g_xf_sy + g_xf_dy; }
float ez_xf_w(float w) { return w * g_xf_sx; }
float ez_xf_h(float h) { return h * g_xf_sy; }

int ez_canvas_w(void) { return g_canvas_w; }
int ez_canvas_h(void) { return g_canvas_h; }

void ez_fill_default_size(int *w, int *h)
{
    int canvas = g_anchor[g_anchor_depth] == EZ_ANCHOR_CANVAS;

    if (w && *w == 0) *w = canvas ? g_canvas_w : EZ_SCREEN_W;
    if (h && *h == 0) *h = canvas ? g_canvas_h : EZ_SCREEN_H;
}

void ezPushAnchor(int a)
{
    if (g_anchor_depth + 1 < MAX_ANCHORS)
        g_anchor[++g_anchor_depth] = a;
    else
        g_anchor_over++;
    anchor_apply(g_anchor[g_anchor_depth]);
}

void ezPushPlace(float scale, float dx, float dy)
{
    if (g_anchor_depth + 1 < MAX_ANCHORS) {
        g_anchor[++g_anchor_depth] = ANCHOR_PLACE;
        g_place[g_anchor_depth][0] = scale;
        g_place[g_anchor_depth][1] = dx;
        g_place[g_anchor_depth][2] = dy;
    } else
        g_anchor_over++;
    anchor_apply(g_anchor[g_anchor_depth]);
}

void ezPopAnchor(void)
{
    if (g_anchor_over > 0)
        g_anchor_over--;
    else if (g_anchor_depth > 0)
        g_anchor_depth--;
    anchor_apply(g_anchor[g_anchor_depth]);
}

/* The BOTTOM of the stack - what a draw gets when nothing has pushed. It is
 * EZ_ANCHOR_CENTER, which is why untouched code stays pillarboxed and
 * correct. A whole screen changes its default by setting this once rather
 * than by wrapping every draw it makes. */
void ezSetBaseAnchor(int a)
{
    g_anchor[0] = a;
    if (g_anchor_depth == 0)
        anchor_apply(g_anchor[0]);
}

void ezGetCanvas(int *w, int *h)
{
    if (w) *w = g_canvas_w;
    if (h) *h = g_canvas_h;
}

void ezSetCanvas(int w, int h)
{
    if (w <= 0 || h <= 0)
        return;
    g_canvas_w = w;
    g_canvas_h = h;
    anchor_apply(g_anchor[g_anchor_depth]);
    ezPlatformCanvasChanged();
}
