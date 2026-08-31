/* The canvas and the anchor transform - ONE implementation for every
 * backend.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * ezanchor.c owns the anchor stack, the canvas dimensions and the transform
 * coefficients, and defines the public half of the API (ezPushAnchor,
 * ezPopAnchor, ezSetBaseAnchor, ezGetCanvas, ezSetCanvas - declared in
 * ../platform.h). It is pure arithmetic: no GL call, no SDL call. This
 * header is the private half, for the backend that does the drawing:
 *
 *   - ez_xf_x/ez_xf_y map a design/canvas coordinate through the current
 *     anchor as the LAST step of every draw; ez_xf_w/ez_xf_h scale an
 *     extent. At canvas 640x480 all four are the identity.
 *   - the backend must define ezPlatformCanvasChanged(); ezSetCanvas calls
 *     it after the dimensions move so the backend can re-point whatever
 *     depends on them (the GL uniform and letterbox, the SDL logical
 *     presentation).
 */
#ifndef EZ_ANCHOR_INTERNAL_H
#define EZ_ANCHOR_INTERNAL_H

float ez_xf_x(float x);
float ez_xf_y(float y);
float ez_xf_w(float w);
float ez_xf_h(float h);

int ez_canvas_w(void);
int ez_canvas_h(void);

/* A zero width or height in ezFillRect means the whole screen - KGraphics::
 * m_width/m_height at +0x10/+0x14, always 640x480 in the original - or the
 * whole CANVAS under EZ_ANCHOR_CANVAS. Resolved here so the backends cannot
 * disagree about it. */
void ez_fill_default_size(int *w, int *h);

/* Defined by the BACKEND. Called by ezSetCanvas after the dimensions and the
 * transform have been updated. */
void ezPlatformCanvasChanged(void);

#endif /* EZ_ANCHOR_INTERNAL_H */
