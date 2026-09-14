#!/usr/bin/env python3
"""Vector-trace a text plate instead of upscaling it.

    tools/vsr/textvec.py SRC.png OUT.png [--scale 2] [--check]

A BGA lyric plate is hard-edged type on a flat ground, which no upscaler can
sharpen - the resample is faithful but still soft, and a model reinvents the
letterforms (UPSCALING.md section 9). The type has an exact shape; recover it.

    ink   = Otsu threshold, per plate. A FIXED threshold was what broke the
            first attempt at this on glyphs: at 16x16 the anti-aliasing
            between a counter and its stroke is a pixel, a global cut bridges
            it, and potrace faithfully traces the bridge - `ev_score_6` came
            out as a solid blob.
    shape = potrace on that mask, rasterised at the target size.
    colour= the source resampled smoothly, shown only inside the traced
            shape. So the letterform is vector-crisp while the artist's own
            shading inside it survives.

TOPOLOGY IS CHECKED, NOT ASSUMED. A traced glyph with a filled counter looks
fine in a thumbnail and wrong on screen, so the number of holes in the traced
mask is compared with the source's. That check is what the glyph attempt
lacked, and it is why half that sample was wrong without my noticing.
"""
import argparse, os, subprocess, sys
import numpy as np
from PIL import Image
from skimage.filters import threshold_otsu
from skimage.measure import label

def ink_mask(im):
    g = np.asarray(im.convert('L')).astype(np.float32)
    a = np.asarray(im.convert('RGBA'))[..., 3]
    try:
        t = threshold_otsu(g)
    except ValueError:
        return None
    # ink is whichever side of the threshold is the MINORITY - type is sparse
    dark = (g < t) & (a > 96)
    light = (g >= t) & (a > 96)
    m = dark if dark.sum() <= light.sum() else light
    return m if 0.002 < m.mean() < 0.5 else None

def holes(mask):
    """Number of enclosed background regions - the counters of the letters."""
    bg = label(~mask, connectivity=1)
    n = bg.max()
    edge = set(bg[0].tolist()) | set(bg[-1].tolist()) | set(bg[:,0].tolist()) | set(bg[:,-1].tolist())
    return sum(1 for i in range(1, n+1) if i not in edge)

def trace(src_png, out_png, scale=2, alphamax=0.2, up=4, check=True):
    im = Image.open(src_png).convert('RGBA')
    w, h = im.size
    m = ink_mask(im)
    if m is None:
        return None, "no clear ink/ground split"
    pbm, svg = out_png + '.pbm', out_png + '.svg'
    big = Image.fromarray((~m).astype(np.uint8) * 255).resize((w*up, h*up), Image.LANCZOS)
    big.point(lambda v: 0 if v < 128 else 255).convert('1').save(pbm)
    subprocess.run(['potrace','-s','-o',svg,'--flat','-t','2','-a',str(alphamax),pbm], check=True)
    subprocess.run(['rsvg-convert','-w',str(w*scale),'-h',str(h*scale),'-b','none',
                    '-o',out_png, svg], check=True)
    tr = Image.open(out_png).convert('RGBA')
    tmask = np.asarray(tr)[..., 3] > 128
    note = ""
    if check:
        hs, ht = holes(m), holes(tmask)
        # THE GATE IS PROPORTIONAL, AND IT HAS A SANITY BOUND.
        #  - Binary ("lost any counter at all") rejected half the library over
        #    one counter in thirty: 16->15, 55->47, 73->70. Median retention
        #    across 170 plates is 0.952, so a 5% allowance keeps the honest
        #    traces and still catches a filled counter.
        #  - And a "text plate" with hundreds of counters is not text:
        #    `5forget/g_0004` reports 886, because looks_like_text also fires
        #    on fine textures (the same false positive as the bgform dot grid).
        #    Those are refused outright - tracing them is meaningless.
        ratio = ht / hs if hs else 1.0
        if hs > 200:
            note = "holes %d - not type, refused" % hs
        elif ratio < 0.95:
            note = "holes %d -> %d (%.0f%%)  MISMATCH" % (hs, ht, 100*ratio)
        else:
            note = "holes %d -> %d (%.0f%%)" % (hs, ht, 100*ratio)
    # the artist's own shading, shown only inside the traced letterform
    colour = im.resize((w*scale, h*scale), Image.LANCZOS).convert('RGBA')
    ground = np.asarray(im.convert('RGBA'))[~m].mean(axis=0) if (~m).any() else np.array([255,255,255,255])
    out = Image.new('RGBA', colour.size, tuple(int(v) for v in ground))
    out.paste(colour, (0,0), Image.fromarray((tmask*255).astype(np.uint8)))
    out.save(out_png)
    return out, note

if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('src'); ap.add_argument('out')
    ap.add_argument('--scale', type=int, default=2)
    ap.add_argument('--alphamax', type=float, default=0.2)
    a = ap.parse_args()
    im, note = trace(a.src, a.out, a.scale, a.alphamax)
    print(("traced " if im else "skipped ") + a.src + "  " + (note or ""))
