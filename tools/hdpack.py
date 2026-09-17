#!/usr/bin/env python3
"""hdpack - build an HD texture pack for the EZ2AC port (UPSCALING.md, route C).

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tools/hdpack.py --root "<game root>" --out <exe dir>/hd
                    [--only system/disc,system/eyecatch,bg | --only "*/note/*"]
                    [--scale 4] [--big-scale 2] [--big 512] [--dry-run]
                    [--upscaler "realesrgan-ncnn-vulkan -i {in} -o {out} -s {scale} -n realesrgan-x4plus-anime"]
                    [--plain-filter sharp|lanczos] [--plain-rect "PAT:x,y,w,h"]
                    [--asset build/ez2asset] [--jobs N] [--force]

    tools/hdpack.py --repair --out <exe dir>/hd --root "<game root>"

For every .abm under the chosen folders it writes `<out>/<same relative
path>` as a 32-bit .abm with a real alpha channel, `scale` times larger
(`big-scale` for art whose longer side is `big` or more - the 1024x512
eyecatches are already close to a 4K screen's need). The port uses the pack
automatically when it sits beside the executable as `hd/`, draws each pack
texture at the ORIGINAL's logical size, and falls back to the game tree for
anything the pack lacks - so a partial pack is fine, and the game's files
are never touched.

The pipeline per texture:
  1. `ez2asset png --key-black` decodes the .abm to RGBA with the game's own
     colour key (exact black -> transparent);
  2. the transparent texels get the nearest opaque colour bled into them -
     BEFORE the upscaler, because a keyed texel's RGB is the key's own BLACK
     and any filter mixes it into the edge, which is what gave the first
     pack a dark border on 62 of its 115 textures (see `unfringe`);
  3. the upscaler: an external command (Real-ESRGAN, waifu2x, ... any tool
     that takes a PNG in and writes a PNG out; `{in}` `{out}` `{scale}` are
     substituted), or, for the `--plain` set and when none is given, the
     `--plain-filter` resample - `sharp` by default, which keeps the artist's
     pixels and antialiases the step, because Lanczos left the key panel
     visibly softer than the model's press art beside it;
  4. the fringe is repaired within two source pixels of the opaque art, the
     size is checked to be an integer multiple (an atlas' cell grid must
     survive), and the result is written as 32-bit .abm.

`--repair` is step 4 alone, over a pack that already exists: no upscaler, no
rebuild, alpha untouched.

Deps: Pillow, numpy; ffmpeg is not needed. A pack is DERIVED from the game's
art and belongs beside the game data, never in a repository.
"""
import argparse
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

ABM_XOR = (0x109A, 0xCFA1, 0x51AE, 0xB18F)     # Final EX (abm.c kXor[5])



def find_asset_tool(explicit):
    if explicit:
        return explicit
    here = os.path.dirname(os.path.abspath(__file__))
    for c in ("build/ez2asset", "build-check/ez2asset", "build/ez2asset.exe"):
        p = os.path.join(here, "..", c)
        if os.path.exists(p):
            return p
    return shutil.which("ez2asset")


def write_abm32(path, rgba, w, h):
    """A 32-bit bottom-up BMP under the Final EX .abm header masks (abm.c):
    BGRA texels, which the decoder reads as real alpha when it varies."""
    row = w * 4
    pixels = bytearray(row * h)
    for y in range(h):
        src = rgba[(h - 1 - y) * row:(h - y) * row]
        dst = memoryview(pixels)[y * row:(y + 1) * row]
        dst[0::4] = src[2::4]
        dst[1::4] = src[1::4]
        dst[2::4] = src[0::4]
        dst[3::4] = src[3::4]
    hdr = bytearray(0x36)
    hdr[0:2] = b"AW"
    struct.pack_into("<I", hdr, 2, 0x36 + len(pixels))
    struct.pack_into("<I", hdr, 0x0a, 0x36 ^ ABM_XOR[0])
    struct.pack_into("<I", hdr, 0x0e, 40)
    struct.pack_into("<I", hdr, 0x12, w ^ ABM_XOR[1])
    struct.pack_into("<I", hdr, 0x16, h ^ ABM_XOR[2])
    struct.pack_into("<H", hdr, 0x1a, 1)
    struct.pack_into("<I", hdr, 0x1c, 32 ^ ABM_XOR[3])
    struct.pack_into("<I", hdr, 0x22, len(pixels))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(hdr)
        f.write(pixels)


def write_abm24(path, rgb, w, h):
    """A 24-bit bottom-up BMP under the Final EX .abm header masks: `rgb` is
    top-down RGB bytes, written as BGR rows padded to four bytes - the tree's
    own depth for art the game colour-keys on black."""
    row = (w * 3 + 3) & ~3
    pixels = bytearray(row * h)
    for y in range(h):
        src = rgb[(h - 1 - y) * w * 3:(h - y) * w * 3]
        dst = memoryview(pixels)[y * row:y * row + w * 3]
        dst[0::3] = src[2::3]
        dst[1::3] = src[1::3]
        dst[2::3] = src[0::3]
    hdr = bytearray(0x36)
    hdr[0:2] = b"AW"
    struct.pack_into("<I", hdr, 2, 0x36 + len(pixels))
    struct.pack_into("<I", hdr, 0x0a, 0x36 ^ ABM_XOR[0])
    struct.pack_into("<I", hdr, 0x0e, 40)
    struct.pack_into("<I", hdr, 0x12, w ^ ABM_XOR[1])
    struct.pack_into("<I", hdr, 0x16, h ^ ABM_XOR[2])
    struct.pack_into("<H", hdr, 0x1a, 1)
    struct.pack_into("<I", hdr, 0x1c, 24 ^ ABM_XOR[3])
    struct.pack_into("<I", hdr, 0x22, len(pixels))
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    with open(path, "wb") as f:
        f.write(hdr)
        f.write(pixels)


def _dilate(rgb, known, passes):
    """Spread the colour of `known` texels `passes` rings outward. One ring
    is four rolls of the whole image, so this is for a BOUNDED reach only -
    the fringe repair. Filling a whole transparent region this way is
    quadratic in its width and was measured at over ten minutes on one
    4096x2048 plate; that is what `_flood` exists for."""
    import numpy as np
    for _ in range(max(0, passes)):
        if known.all():
            break
        acc = np.zeros_like(rgb)
        cnt = np.zeros(known.shape, dtype=np.float32)
        for dy, dx in ((-1, 0), (1, 0), (0, -1), (0, 1)):
            src_k = np.roll(known, (dy, dx), axis=(0, 1))
            src_c = np.roll(rgb, (dy, dx), axis=(0, 1))
            acc += src_c * src_k[:, :, None]
            cnt += src_k
        fill = (~known) & (cnt > 0)
        if not fill.any():
            break
        rgb[fill] = acc[fill] / cnt[fill][:, None]
        known = known | fill
    return rgb


def sharp_resize(img, scale, ramp=1.0):
    """'SHARP BILINEAR': NEAREST BLOCKS WITH A ONE-PIXEL RAMP, AND WHY THE
    PANEL WAS BLURRY.

    The plain route existed because a super-resolution model reinvents text a
    few pixels high, and it resampled with Lanczos - which is a SOFT filter.
    On the key panel, whose four-pixel SCORE and COMBO labels put the whole
    256x128 plate on that route, the result sat under the press art, which is
    the model's and crisp, and the difference is what the owner saw.

    Lanczos is the wrong tool for hard-edged art: it is asked to invent
    intermediate values where the artist drew an edge. This maps each output
    pixel to the source with the fractional part squeezed into `ramp` OUTPUT
    pixels, so a texel is a flat block and the transition between two of them
    is one pixel wide - the emulator's trick, offline. The letterform is
    exactly the one that was drawn, the stair step is gone, and nothing is
    softened. (UPSCALING.md route A, applied in the pack rather than in the
    sampler.)"""
    import numpy as np
    from PIL import Image
    a = np.asarray(img.convert("RGBA")).astype(np.float32)
    h, w = a.shape[0], a.shape[1]

    def axis(n, s):
        i = np.arange(n * s, dtype=np.float32)
        u = (i + 0.5) / s - 0.5
        i0 = np.floor(u)
        f = np.clip((u - i0 - 0.5) * (s / ramp) + 0.5, 0.0, 1.0)
        i0 = np.clip(i0, 0, n - 1).astype(np.int32)
        return i0, np.clip(i0 + 1, 0, n - 1), f

    x0, x1, fx = axis(w, scale)
    y0, y1, fy = axis(h, scale)
    top = a[y0][:, x0] * (1 - fx)[None, :, None] + a[y0][:, x1] * fx[None, :, None]
    bot = a[y1][:, x0] * (1 - fx)[None, :, None] + a[y1][:, x1] * fx[None, :, None]
    out = top * (1 - fy)[:, None, None] + bot * fy[:, None, None]
    return Image.fromarray(np.clip(out, 0, 255).astype(np.uint8), "RGBA")


def plain_resize(args, img, scale):
    """The plain route's resample - `--plain-filter`."""
    from PIL import Image
    if args.plain_filter == "lanczos":
        return img.resize((img.width * scale, img.height * scale), Image.LANCZOS)
    return sharp_resize(img, scale)


def bleed(img, rings=8):
    """Colour under transparent texels near the art = the nearest opaque
    colour, so a linear sample at the edge mixes with the art rather than
    with the key's black.

    BOUNDED, AND THE BOUND IS NOT AN OPTIMISATION. Filling the WHOLE
    transparent region - which looks like the thorough thing to do, and is
    what makes every mipmap level clean - breaks this engine. Several of the
    original's blend modes IGNORE ALPHA and rely on the colour key alone
    (KGraphics::loadTexture @0x408d00 keys on zero; the port's shader
    discards `texc.a <= 0.0`), so any texel the linear filter drags in paints
    its colour at FULL strength. With the region left black - as the game's
    own art has it - that adds nothing. Filled with the art's colour, the
    score digits grew white tick marks above them and a bracket at each end
    of the row, plainly visible at 1024x768. A ring a couple of source pixels
    wide is all the filter can reach, and it is what cures the dark border.

    (It was also quadratic: rings of neighbours cost O(the gap's width) full
    passes, over ten minutes on one 4096x2048 plate. Bounded, that is gone
    too - but the reason to bound it is correctness.)"""
    import numpy as np
    from PIL import Image
    a = np.asarray(img).copy()
    alpha = a[:, :, 3]
    if (alpha > 0).all() or not (alpha > 0).any():
        return img
    rgb = _dilate(a[:, :, :3].astype(np.float32), alpha > 0, max(1, rings))
    a[:, :, :3] = np.clip(rgb, 0, 255).astype(np.uint8)
    return Image.fromarray(a, "RGBA")


def unfringe(img, rings=8):
    """THE DARK BORDER, AND WHY EVERY EDGE IN THE PACK HAD ONE.

    `ez2asset png --key-black` turns a keyed texel into alpha 0 and leaves
    its RGB at the key's own colour - BLACK. Upscale that and any filter,
    the model's included, mixes that black into the texels either side of
    the edge: the result is a ring of half-transparent NEAR-BLACK texels
    where the original had a hard edge, and the port draws it with straight
    alpha, so every sprite gains a dark border. Measured on the first pack:
    62 of its 115 textures, and `back_line_keyboard` - a lane line that ends
    in bright red (255,6,59) - faded to (54,0,1) over its last four rows.

    The cure at build time is to bleed the source BEFORE upscaling, so the
    filter never sees black (see `bleed`, called on the source now). This is
    the cure for a pack that was already built the other way, and the belt
    to that braces: within `rings` texels of the fully opaque art, take the
    colour from the nearest opaque texel instead of whatever the filter
    mixed.

    IT IS BOUNDED, AND IT MUST BE. The contamination reaches exactly as far
    as the filter's kernel; flooding the whole non-opaque region instead
    ruins any plate whose alpha is a SHADE rather than a cutout. Unbounded,
    this smeared `typo_ready.abm` - a READY plate whose alpha comes from its
    `_mask` twin, so 95% of it is partial - into garbage. The 40% test below
    catches that class outright; `rings` keeps the honest cases honest."""
    import numpy as np
    from PIL import Image
    a = np.asarray(img).copy()
    alpha = a[:, :, 3]
    opaque = alpha >= 255
    part = (alpha > 0) & (alpha < 255)
    if opaque.all() or not opaque.any() or part.mean() > 0.40:
        return bleed(img, rings)
    rgb = _dilate(a[:, :, :3].astype(np.float32), opaque, max(1, rings))
    a[:, :, :3] = np.clip(rgb, 0, 255).astype(np.uint8)
    return bleed(Image.fromarray(a, "RGBA"), rings)


def source_is_cutout(img):
    """A colour-keyed source has BINARY alpha - every texel is drawn or
    dropped. Anything in between is real transparency the artist painted."""
    import numpy as np
    al = np.asarray(img)[:, :, 3]
    return bool(((al == 0) | (al == 255)).all())


def parse_rects(spec):
    """--plain-rect PATTERN:x,y,w,h[;x,y,w,h] -> (pattern, [(x,y,w,h)...]),
    the rectangles in the ORIGINAL texture's own pixels."""
    pat, _, boxes = spec.partition(":")
    out = []
    for box in boxes.split(";"):
        box = box.strip()
        if not box:
            continue
        v = [int(n) for n in box.split(",")]
        if len(v) != 4:
            raise ValueError("--plain-rect box wants x,y,w,h: %r" % box)
        out.append(tuple(v))
    return pat.strip().lower(), out


def rects_for(args, rel):
    """The protected rectangles of this texture, if any."""
    import fnmatch
    r = rel.replace("\\", "/").lower()
    out = []
    for spec in args.plain_rect:
        pat, boxes = parse_rects(spec)
        if pat and fnmatch.fnmatch(r, pat):
            out += boxes
    return out


def paste_rects(up, plain, boxes, scale, feather=2):
    """A MIXED PASS: THE MODEL EVERYWHERE, LANCZOS INSIDE THE LABELS.

    Text a few pixels high is below what a super-resolution model can read,
    so it reinvents the strokes - but a texture is rarely ALL text. The key
    panel is a 256x128 plate of art carrying two four-pixel-tall words
    (SCORE at 86,52 and COMBO at 85,104), and routing the whole file through
    Lanczos to save them left the panel visibly softer than the press art
    beside it, which is the model's. So: the model's result, with the plain
    resample composited back inside the named rectangles and a `feather`-
    texel cross-fade at their edges so the seam does not show.

    `boxes` are in the ORIGINAL's pixels; both images are `scale` times
    that."""
    import numpy as np
    a = np.asarray(up).astype(np.float32)
    b = np.asarray(plain).astype(np.float32)
    h, w = a.shape[0], a.shape[1]
    m = np.zeros((h, w), dtype=np.float32)
    for (x, y, bw, bh) in boxes:
        x0, y0 = max(0, x * scale), max(0, y * scale)
        x1, y1 = min(w, (x + bw) * scale), min(h, (y + bh) * scale)
        if x1 <= x0 or y1 <= y0:
            continue
        m[y0:y1, x0:x1] = 1.0
    if not m.any():
        return up
    f = feather * scale
    for _ in range(int(f)):                      # a linear ramp out of the box
        g = m.copy()
        for dy, dx in ((-1, 0), (1, 0), (0, -1), (0, 1)):
            g = np.maximum(g, np.roll(m, (dy, dx), axis=(0, 1)) - 1.0 / max(f, 1))
        m = g
    m = m[:, :, None]
    from PIL import Image
    return Image.fromarray(np.clip(a * (1 - m) + b * m, 0, 255).astype(np.uint8), "RGBA")


def one(args, tool, rel, src, dst):
    from PIL import Image
    if os.path.exists(dst) and not args.force:
        return "skip"
    with tempfile.TemporaryDirectory(prefix="hdpack_", dir=args.tmp or None) as tmp:
        lo = os.path.join(tmp, "in.png")
        hi = os.path.join(tmp, "out.png")
        rc = subprocess.run([tool, "png", "--key-black", src, lo],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if rc.returncode != 0 or not os.path.exists(lo):
            return "undecodable"
        img = Image.open(lo).convert("RGBA")
        w, h = img.size
        cutout = source_is_cutout(img)
        # THE SOURCE IS BLED FIRST. `--key-black` leaves a keyed texel's RGB
        # at the key's black; upscaled, that black is mixed into every edge
        # and comes back as a dark border (see `unfringe`). Bleeding here is
        # what stops it being made in the first place.
        img = bleed(img, 2)
        img.save(lo)
        scale = args.big_scale if max(w, h) >= args.big else args.scale
        boxes = rects_for(args, rel)
        plain = is_plain(args, rel) or (not args.no_text_rule and looks_like_text(img))
        if args.upscaler and not plain:
            cmd = args.upscaler.format(**{"in": lo, "out": hi,
                                          "scale": args.model_scale or scale})
            r = subprocess.run(cmd, shell=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            if r.returncode != 0 or not os.path.exists(hi):
                return "upscaler failed"
            up = Image.open(hi).convert("RGBA")
            if up.size != (w * scale, h * scale):
                up = up.resize((w * scale, h * scale), Image.LANCZOS)
            if boxes:
                up = paste_rects(up, plain_resize(args, img, scale), boxes,
                                 scale, args.feather)
        else:
            # no model, or this texture is on the plain route: --plain-filter
            up = plain_resize(args, img, scale)
        up = unfringe(up, 2 * scale) if cutout else bleed(up, 2 * scale)
        write_abm32(dst, up.tobytes(), up.size[0], up.size[1])
        return "ok"


def looks_like_text(img):
    """Thin strokes on a flat ground - a caption, a copyright line, a label -
    which the model reads as shapes and reinvents (the panel's four-pixel
    SCORE came back as "℞CORG"; the title's copyright line lost its
    letters). Ink is what differs from the ground; a stroke is thin when a
    3x3 erosion leaves little of it. Small ink, mostly thin: the sharp
    resample keeps the artist's pixels, and that is exactly faithful for
    such art."""
    import numpy as np
    a = np.asarray(img.convert("RGBA"))
    h, w = a.shape[:2]
    if h < 8 or w < 8:
        return False
    rgb = a[:, :, :3].astype(np.int16)
    if (a[:, :, 3] == 0).any():
        ink = (a[:, :, 3] > 0) & (rgb.max(axis=2) > 40)
    else:
        edge = np.concatenate([rgb[0], rgb[-1], rgb[:, 0], rgb[:, -1]])
        ground = np.median(edge, axis=0)
        ink = np.abs(rgb - ground).max(axis=2) > 40
    n = int(ink.sum())
    if n < 40 or n > 0.25 * w * h:
        return False
    core = ink.copy()
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            core &= np.roll(np.roll(ink, dy, 0), dx, 1)
    return (1.0 - core.sum() / n) > 0.6


def src_override(args, rel):
    """`--src DIR`: `<DIR>/<rel>.png` replaces the decoded game source."""
    if not args.src:
        return None
    return os.path.join(args.src, rel.replace("\\", "/") + ".png")


def src_override_exists(args, rel):
    p = src_override(args, rel)
    return bool(p) and os.path.exists(p)


def is_on_black(args, rel):
    """`--on-black PAT,PAT`: art a clip draws additive, stored on black."""
    import fnmatch
    r = rel.replace("\\", "/").lower()
    for pat in (args.on_black or "").split(","):
        pat = pat.strip().lower()
        if pat and fnmatch.fnmatch(r, pat):
            return True
    return False


def is_plain(args, rel):
    """The per-file policy: a texture whose path matches one of --plain's
    patterns is resampled with Lanczos instead of the model. Text a few
    pixels high is below what the model can read - it reinvents the strokes -
    so the speed fonts and the labels baked into the panel go here."""
    import fnmatch
    r = rel.replace("\\", "/").lower()
    for pat in args.plain.split(","):
        pat = pat.strip().lower()
        if pat and fnmatch.fnmatch(r, pat):
            return True
    return False


def pair_masks(todo):
    """`X_mask.abm` beside `X.abm` is the plate's silhouette, drawn as a
    second texture; upscaled apart from its colour the two edges no longer
    coincide and the text gets fringes. Returns {colour index: mask index}
    and the set of mask indices to skip as standalone textures.

    `X_m.abm` IS THE SAME THING UNDER THE OLDER NAME - the select's ALV
    plates, the scroll cursor, the mode plates, the panels' key flashes:
    a dark silhouette the game lays under the plate at DESTCOLOR before
    the plate goes on additive. 571 of them ship. Left unpaired they went
    through the model on their own, keyed on black like a sprite, and came
    out with edges that no longer sat under their plate's (the owner,
    2026-09-05)."""
    by_rel = {}
    for i, (rel, src, dst) in enumerate(todo):
        by_rel[rel.replace("\\", "/").lower()] = i
    pairs = {}
    for i, (rel, src, dst) in enumerate(todo):
        r = rel.replace("\\", "/").lower()
        c = None
        for suffix in ("_mask.abm", "_m.abm"):
            if r.endswith(suffix):
                c = by_rel.get(r[:-len(suffix)] + ".abm")
                break
        else:
            # THE MARK IN THE MIDDLE: `copyrights_m_tex.abm` is the mask of
            # `copyrights_tex.abm`, `s5_m_0003.abm` of `s5_0003.abm` - 287
            # of them, animation frames mostly. Same pairing, the `_m`
            # dropped from wherever it sits.
            stem = r[:-len(".abm")]
            k = stem.rfind("_m_")
            while k > 0 and c is None:
                c = by_rel.get(stem[:k] + stem[k + 2:] + ".abm")
                k = stem.rfind("_m_", 0, k)
        if c is not None and c not in pairs and c != i:
            pairs[c] = i
    return pairs


def decode(tool, src, out, key, override=None):
    """`key` True: punch the game's own black key (a 24-bit source's cutout).
    False: `--no-key`, the texel's own alpha and nothing else.

    `override`: a PNG that stands in for the decoded source - a plate
    tools/textlift.py took the words out of (`--src DIR`, `<DIR>/<rel>.png`,
    RGBA with the key already punched). Copied as it is; no decode.

    THE MIDDLE OPTION IS A TRAP. `ez2asset png` with NO flag keys by a border
    HEURISTIC that includes white, and it overwrites the alpha channel of a
    32-bit file that already has one - so reading a PACK texture back that way
    replaces its antialiased edge with a hard cutout derived from its colours.
    `--repair` did exactly that once."""
    if override and os.path.exists(override):
        import shutil
        shutil.copyfile(override, out)
        return True
    flag = ["--key-black"] if key else ["--no-key"]
    argv = [tool, "png"] + flag + [src, out]
    rc = subprocess.run(argv, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return rc.returncode == 0 and os.path.exists(out)


def chunk_todo(todo, n):
    """Split the work into runs of about `n` textures, KEEPING A COLOUR PLATE
    AND ITS `_mask` TOGETHER (batch_dir re-derives the pairing inside the
    chunk, so a pair split across two chunks would silently lose it).

    Directory mode decodes the whole batch into a temp folder before the
    upscaler runs once over it, and on this machine /tmp is a 16 GB tmpfs -
    i.e. RAM. The 20,312 textures of the Panel trees at 4x would not fit; a
    few hundred at a time always do, and the model still loads once per
    chunk rather than once per texture."""
    pairs = pair_masks(todo)
    partner = {}
    for c, m in pairs.items():
        partner[c] = m
        partner[m] = c
    out, cur, used = [], [], set()
    for i in range(len(todo)):
        if i in used:
            continue
        unit = [i]
        if i in partner and partner[i] not in used:
            unit.append(partner[i])
        for j in unit:
            used.add(j)
            cur.append(todo[j])
        if len(cur) >= n:
            out.append(cur)
            cur = []
    if cur:
        out.append(cur)
    return out


def batch_dir(args, tool, todo):
    """Directory mode: decode every source to one folder per scale, run the
    upscaler once per folder (the model loads once), then post-process.
    A colour+mask pair is two entries of the SAME group, so both silhouettes
    come from the same operator; the colour's alpha is then the upscaled
    mask, and the mask file is that same channel written as grey."""
    from PIL import Image
    counts = {}
    pairs = pair_masks(todo)
    mask_idx = set(pairs.values())

    def tally(k):
        counts[k] = counts.get(k, 0) + 1

    with tempfile.TemporaryDirectory(prefix="hdpack_", dir=args.tmp or None) as tmp:
        groups = {}                  # (scale, plain) -> [(i, rel, dst, w, h, mask_i)]
        for i, (rel, src, dst) in enumerate(todo):
            if i in mask_idx:
                continue                                  # handled with its colour
            mi = pairs.get(i)
            if os.path.exists(dst) and not args.force and \
               (mi is None or os.path.exists(todo[mi][2])):
                tally("skip")
                continue
            plain = is_plain(args, rel) or (mi is not None and is_plain(args, todo[mi][0]))
            lo = os.path.join(tmp, "in_%d.png" % i)
            # a `_mask` pair's colour is decoded WITHOUT the key: the mask says
            # where the plate is, and a punched border would fight it. An `_m`
            # pair's colour is an ORDINARY SPRITE - the game lays the mask
            # under it at DESTCOLOR and draws the plate additive on top, glow
            # and all - so it is keyed like any other and keeps its own alpha;
            # the pairing only puts the two through the same operator.
            m_kind = "m" if (mi is not None and
                             todo[mi][0].replace("\\", "/").lower().endswith("_m.abm")) else "mask"
            # ON-BLACK ART (`--on-black` patterns): a plate a clip draws ADDITIVE
            # - the title logo - is stored as colour times coverage on black,
            # and black is the neutral of an additive draw. Punching the key,
            # bleeding colour under it and repairing the fringe all put light
            # where there should be none and left the model a ragged edge to
            # chase; the raw colour through the model comes out clean. So: no
            # key, no bleed, no fringe repair, alpha 255 - the shader folds
            # coverage into colour under every non-alpha blend anyway.
            on_black = is_on_black(args, rel)
            if not decode(tool, src, lo, key=(not on_black and (mi is None or m_kind == "m")),
                          override=src_override(args, rel)):
                tally("undecodable")
                continue
            im0 = Image.open(lo).convert("RGBA")
            w, h = im0.size
            cutout = source_is_cutout(im0) and not on_black
            # A LIFTED PLATE IS ART: its words are gone and what thin ink is
            # left is the frame's own rim, which read as text and sent the
            # FREE PLAY box to the sharp resample - blocky round ends in
            # game (the owner, 2026-09-05). A source override never takes
            # the text rule, and on-black art never does either.
            if not plain and not args.no_text_rule and not src_override_exists(args, rel) \
               and not on_black and looks_like_text(im0):
                plain = True
                tally("text -> plain")
            if args.list_text:
                if plain:
                    args.list_text.write(rel + "\n")
                    if mi is not None:
                        args.list_text.write(todo[mi][0] + "\n")
                continue
            # bleed BEFORE the upscaler: see `unfringe` for why a keyed
            # texel's black must not reach the filter - unless the black IS
            # the art's ground (on-black), where it stays
            if on_black:
                im0.putalpha(255)
                im0.save(lo)
            else:
                bleed(im0, 2).save(lo)
            if mi is not None:
                lm = os.path.join(tmp, "in_%d.png" % mi)
                if not decode(tool, todo[mi][1], lm, key=False) or Image.open(lm).size != (w, h):
                    # A MASK OF ANOTHER SIZE THAN ITS PLATE cannot be the
                    # plate's alpha (difficulty.abm is 64x64, its mask 32x32).
                    # It used to be declined outright, which left the game's
                    # own low-resolution mask under an HD plate. It gets a
                    # plain resample of its own instead - unkeyed, the model
                    # kept away from a silhouette - and the plate keeps the
                    # pack copy it already has, or goes on alone.
                    if os.path.exists(lm) and not os.path.exists(todo[mi][2]):
                        m0 = Image.open(lm).convert("RGBA")
                        ms = args.big_scale if max(m0.size) >= args.big else args.scale
                        mu = plain_resize(args, m0, ms)
                        os.makedirs(os.path.dirname(todo[mi][2]), exist_ok=True)
                        write_abm32(todo[mi][2], mu.tobytes(), mu.width, mu.height)
                        tally("mask resampled alone")
                    else:
                        tally("mask unusable")
                    # and the colour goes on ALONE, keyed like any sprite -
                    # it used to be dropped here, which left the plate out of
                    # the pack under an HD mask
                    if os.path.exists(dst) and not args.force:
                        tally("skip")
                        continue
                    mi = None
                    if not decode(tool, src, lo, key=True):
                        tally("undecodable")
                        continue
                    im0 = Image.open(lo).convert("RGBA")
                    cutout = source_is_cutout(im0)
                    bleed(im0, 2).save(lo)
                if mi is not None:
                    Image.open(lm).convert("L").convert("RGB").save(lm)
            scale = args.big_scale if max(w, h) >= args.big else args.scale
            key_ = (scale, plain)
            indir = os.path.join(tmp, "in_x%d%s" % (scale, "_plain" if plain else ""))
            os.makedirs(indir, exist_ok=True)
            os.replace(lo, os.path.join(indir, "%d.png" % i))
            if mi is not None:
                os.replace(lm, os.path.join(indir, "%d.png" % mi))
            groups.setdefault(key_, []).append((i, rel, dst, w, h, mi, cutout,
                                               rects_for(args, rel), m_kind, on_black))
        for (scale, plain), items in groups.items():
            indir = os.path.join(tmp, "in_x%d%s" % (scale, "_plain" if plain else ""))
            outdir = os.path.join(tmp, "out_x%d%s" % (scale, "_plain" if plain else ""))
            os.makedirs(outdir, exist_ok=True)
            if plain:
                print("  x%d: %d textures through %s (--plain)"
                      % (scale, len(items), args.plain_filter))
                for f in os.listdir(indir):
                    im = Image.open(os.path.join(indir, f)).convert("RGBA")
                    plain_resize(args, im, scale).save(os.path.join(outdir, f))
            else:
                ms = args.model_scale if args.model_scale else scale
                cmd = args.upscaler_dir.format(indir=indir, outdir=outdir, scale=ms)
                print("  x%d: %d textures, running: %s" % (scale, len(items), cmd))
                subprocess.run(cmd, shell=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            for i, rel, dst, w, h, mi, cutout, boxes, m_kind, on_black in items:
                hi = os.path.join(outdir, "%d.png" % i)
                if not os.path.exists(hi):
                    tally("upscaler failed")
                    continue
                up = Image.open(hi).convert("RGBA")
                if up.size != (w * scale, h * scale):
                    up = up.resize((w * scale, h * scale), Image.LANCZOS)
                if boxes and not plain:
                    src_png = os.path.join(indir, "%d.png" % i)
                    lz = plain_resize(args, Image.open(src_png).convert("RGBA"), scale)
                    up = paste_rects(up, lz, boxes, scale, args.feather)
                if mi is not None:
                    hm = os.path.join(outdir, "%d.png" % mi)
                    if not os.path.exists(hm):
                        tally("upscaler failed")
                        continue
                    m = Image.open(hm).convert("L")
                    if m.size != up.size:
                        m = m.resize(up.size, Image.LANCZOS)
                    # which way the mask reads: white where the plate is, or
                    # white around it - decided by where the colour is bright
                    import numpy as np
                    c = np.asarray(up.convert("L"), dtype=np.float32)
                    mm = np.asarray(m, dtype=np.float32)
                    inverted = (c * mm).sum() < (c * (255 - mm)).sum()
                    # the mask FILE keeps its own polarity - the game's blend
                    # expects it - only a `_mask` pair's colour takes the
                    # silhouette as its alpha. An `_m` plate keeps its own:
                    # given the mask's, everything it draws OUTSIDE the
                    # silhouette - its glow - was discarded at load
                    # (f_time.abm keeps 41% of its light inside its mask).
                    if m_kind == "mask" and not on_black:
                        up.putalpha(Image.eval(m, lambda v: 255 - v) if inverted else m)
                        if args.unpremultiply:
                            # THE ART WAS DRAWN ON BLACK: a texel half covered
                            # by a white letter is half-white in the file, and
                            # once the mask supplies the coverage that half-
                            # white draws as a dark rim round every letter - a
                            # ragged one, four texels wide, at 4x (the title
                            # logo, the owner, 2026-09-05). Dividing the colour
                            # by the coverage recovers the white the artist
                            # painted; the mask keeps the edge soft.
                            arr = np.asarray(up).astype(np.float32)
                            al = arr[:, :, 3:4] / 255.0
                            rgb = np.where(al > 0.02, np.clip(arr[:, :, :3] / np.maximum(al, 0.02), 0, 255), arr[:, :, :3])
                            up = Image.fromarray(np.concatenate([rgb, arr[:, :, 3:4]], axis=2).astype(np.uint8), "RGBA")
                    mrgb = m.convert("RGB").convert("RGBA")
                    write_abm32(todo[mi][2], mrgb.tobytes(), mrgb.width, mrgb.height)
                    tally("mask")
                if on_black:
                    up.putalpha(255)
                else:
                    up = unfringe(up, 2 * scale) if cutout else bleed(up, 2 * scale)
                write_abm32(dst, up.tobytes(), up.size[0], up.size[1])
                tally("ok")
    return counts


def repair(args, tool):
    """Fix a pack that was built before the source was bled: the colour under
    every not-fully-opaque texel comes from the nearest opaque one, so the
    key's black stops showing as a dark border (`unfringe`). No upscaler, no
    re-decode of the game's art beyond the one probe that says whether the
    ORIGINAL was a colour-keyed cutout - art the artist painted
    semi-transparent keeps its colours."""
    from PIL import Image
    import numpy as np
    counts = {}
    todo = []
    for dp, dn, fn in os.walk(args.out):
        for f in sorted(fn):
            if f.lower().endswith(".abm"):
                rel = os.path.relpath(os.path.join(dp, f), args.out).replace("\\", "/")
                todo.append(rel)
    print("%d pack textures under %s" % (len(todo), args.out))

    def tally(k):
        counts[k] = counts.get(k, 0) + 1

    with tempfile.TemporaryDirectory(prefix="hdrepair_", dir=args.tmp or None) as tmp:
        png = os.path.join(tmp, "a.png")
        opng = os.path.join(tmp, "b.png")
        for n, rel in enumerate(todo):
            dst = os.path.join(args.out, rel)
            if not decode(tool, dst, png, key=False):
                tally("undecodable")
                continue
            im = Image.open(png).convert("RGBA")
            al = np.asarray(im)[:, :, 3]
            if not ((al > 0) & (al < 255)).any():
                tally("clean")
                continue
            src = os.path.join(args.root, rel) if args.root else ""
            cutout, scale = True, 4
            if src and os.path.exists(src) and decode(tool, src, opng, key=True):
                o = Image.open(opng).convert("RGBA")
                cutout = source_is_cutout(o)
                if o.width and im.width % o.width == 0:
                    scale = max(1, im.width // o.width)
            fixed = unfringe(im, 2 * scale) if cutout else bleed(im, 2 * scale)
            write_abm32(dst, fixed.tobytes(), fixed.size[0], fixed.size[1])
            tally("repaired" if cutout else "bled")
            if (n + 1) % 200 == 0:
                print("  %d / %d" % (n + 1, len(todo)))
    print("done:", ", ".join("%s %d" % kv for kv in sorted(counts.items())))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--root", default="",
                    help="the game directory; required to build, optional with --repair")
    ap.add_argument("--out", required=True)
    ap.add_argument("--only", default="system,bg",
                    help="comma-separated folders or GLOBS under the root, matched against a "
                         "directory\'s relative path - `system/*/Panel/note/*` is every noteskin of "
                         "every mode (default system,bg)")
    ap.add_argument("--scale", type=int, default=4)
    ap.add_argument("--big-scale", type=int, default=2)
    ap.add_argument("--big", type=int, default=512, help="longer side from which big-scale applies")
    ap.add_argument("--upscaler", default="",
                    help="command with {in} {out} {scale}; with none, every texture takes "
                         "the --plain-filter route")
    ap.add_argument("--asset", default="", help="path to ez2asset (default: the build tree's)")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--force", action="store_true")
    ap.add_argument("--limit", type=int, default=0, help="stop after N textures (a trial)")
    ap.add_argument("--dry-run", action="store_true",
                    help="list how many textures the selection covers, and the first few, "
                         "without building anything - check a --only glob before an hours-long run")
    ap.add_argument("--model-scale", type=int, default=4,
                    help="the factor the upscaler's MODEL produces (4 for realesrgan-x4plus*); it is "
                         "always run at this and the result resized to the target, because "
                         "realesrgan-ncnn-vulkan given -s 2 on a x4 model writes a shifted, "
                         "cropped image. 0 runs it at the GROUP's own scale instead, which is "
                         "right for a model with native factors - realesr-animevideov3 ships "
                         "x2, x3 and x4")
    ap.add_argument("--plain", default="*font*",
                    help="comma-separated path patterns that take the plain resample "
                         "(--plain-filter) instead of the model - text a few pixels high, which the "
                         "model reinvents; default *font*")
    ap.add_argument("--list", default="", help="a file of relative .abm paths to build, instead of --only")
    ap.add_argument("--dds", action="store_true",
                    help="store BC3 .dds with a mip chain instead of raw .abm, the 4x copies halved "
                         "to 2x first (tools/hdshrink.py does the same to an existing pack; UPSCALING.md 11)")
    ap.add_argument("--src", default="",
                    help="a folder of PNGs that stand in for decoded sources, <DIR>/<rel>.png - "
                         "the plates tools/textlift.py took the words out of")
    ap.add_argument("--on-black", default="",
                    help="patterns of plates a clip draws ADDITIVE on black (the title logo): no key, "
                         "no bleed, no fringe repair, alpha 255 - the raw colour through the model")
    ap.add_argument("--unpremultiply", action="store_true",
                    help="for a colour+_mask pair: divide the colour by the mask's coverage - art "
                         "drawn on black keeps a dark rim round its edges at 4x otherwise. The "
                         "title logo wants it; a plate whose mask is not its own edge does not")
    ap.add_argument("--list-text", default="",
                    help="do not build: write to this file the textures the text rule (thin strokes on "
                         "a flat ground -> the sharp resample) would route past the model, so an "
                         "existing pack can rebuild just those with --list FILE --force")
    ap.add_argument("--no-text-rule", action="store_true",
                    help="never route a texture to the sharp resample for looking like text")
    ap.add_argument("--plain-filter", choices=("sharp", "lanczos"), default="sharp",
                    help="how a texture is resampled when the model is NOT used - the --plain "
                         "set, a --plain-rect box, and every texture when no upscaler is given. "
                         "`sharp` keeps the artist's pixels and antialiases the step (the default; "
                         "Lanczos left the key panel visibly softer than the model's press art "
                         "beside it), `lanczos` is the old soft resample - better for the "
                         "photographic art, the discs, eyecatches and backgrounds")
    ap.add_argument("--plain-rect", action="append", default=[],
                    metavar="PATTERN:x,y,w,h[;x,y,w,h]",
                    help="rectangles of a texture, in the ORIGINAL's own pixels, that take the "
                         "plain resample while the REST of the file takes the model - for a plate "
                         "of art carrying a few pixels of baked text. Repeatable; the defaults "
                         "cover the key panel's SCORE and COMBO labels")
    ap.add_argument("--feather", type=int, default=2,
                    help="cross-fade, in original pixels, at a --plain-rect's edge (default 2)")
    ap.add_argument("--repair", action="store_true",
                    help="do not upscale: walk the EXISTING pack under --out and repair the dark "
                         "border left by an older build (the colour under partial alpha comes from "
                         "the nearest opaque texel). Needs --root to tell a colour-keyed cutout "
                         "from art the artist painted semi-transparent")
    ap.add_argument("--batch", type=int, default=400,
                    help="textures per directory-mode run (default 400). Directory mode decodes a "
                         "whole run into a temp folder first, and /tmp is often RAM")
    ap.add_argument("--tmp", default="",
                    help="where the scratch folders go (default: the system temp). POINT THIS AT A "
                         "DISK for a run over big art: the upscaler is given the MODEL's factor, so "
                         "a 1024x512 eyecatch passes through as a 4096x2048 PNG - a few hundred of "
                         "those is tens of GB, and /tmp here is a 16 GB tmpfs, i.e. RAM")
    ap.add_argument("--upscaler-dir", default="",
                    help="a DIRECTORY-mode upscaler command with {indir} {outdir} {scale}: one process "
                         "per scale for the whole batch (realesrgan-ncnn-vulkan -i {indir} -o {outdir} ...)")
    args = ap.parse_args()
    if args.list_text:
        # a scan, not a build: every texture is decoded and judged, none
        # written (directory mode only - batch_dir does the judging)
        args.list_text = open(args.list_text, "w", encoding="utf-8")
        args.force = True
    else:
        args.list_text = None
    tool = find_asset_tool(args.asset)
    if not tool:
        sys.exit("ez2asset not found; build the port or pass --asset")
    if args.repair:
        return repair(args, tool)
    if not args.root:
        sys.exit("--root is required (the game directory holding system/ and bg/)")
    todo = []
    if args.list:
        for line in open(args.list, encoding="utf-8"):
            rel = line.strip().replace("\\", "/")
            if not rel or not rel.lower().endswith(".abm"):
                continue
            src = os.path.join(args.root, rel)
            if os.path.exists(src):
                todo.append((rel, src, os.path.join(args.out, rel)))
    if not args.list:
        # `--only` IS A LIST OF PATTERNS, NOT A LIST OF PREFIXES. The first
        # pack was built from one screen's texture trace and held one mode's
        # ONE noteskin - `system/streetmix/Panel/note/bar_default` - so every
        # other skin the .pvi offers (thirteen per mode, 189 folders across
        # the tree) fell back to the game's 640-space art and drew blocky
        # beside the upscaled panel. A prefix cannot say "every mode's note
        # folder"; a glob can:
        #     --only "system/*/Panel/note/*"        every noteskin, every mode
        #     --only "system/*/[Pp]anel"            the whole play field
        # An entry with no glob character keeps the old meaning, a prefix.
        import fnmatch
        pats = [q.strip().replace("\\", "/").lower()
                for q in args.only.split(",") if q.strip()]
        globby = [q for q in pats if any(c in q for c in "*?[")]
        prefix = [q for q in pats if q not in globby]
        roots = set(q.split("/")[0].split("*")[0].split("[")[0] for q in pats)
        seen = set()
        for e in sorted(os.listdir(args.root)):
            top = os.path.join(args.root, e)
            if not os.path.isdir(top):
                continue
            if not any(r == "" or e.lower().startswith(r) for r in roots):
                continue
            for dp, dn, fn in os.walk(top):
                rel_dir = os.path.relpath(dp, args.root).replace("\\", "/")
                low = rel_dir.lower()
                ok = any(low == q or low.startswith(q + "/") for q in prefix) or \
                     any(fnmatch.fnmatch(low, q) or fnmatch.fnmatch(low + "/", q + "/") or
                         fnmatch.fnmatch(low, q.rstrip("/") + "/*") for q in globby)
                if not ok:
                    continue
                for f in sorted(fn):
                    if f.lower().endswith(".abm"):
                        rel = rel_dir + "/" + f
                        if rel.lower() in seen:
                            continue
                        seen.add(rel.lower())
                        todo.append((rel, os.path.join(dp, f),
                                     os.path.join(args.out, rel)))
    if args.limit:
        todo = todo[:args.limit]
    print("%d textures -> %s (x%d, x%d from %d px; upscaler: %s)" %
          (len(todo), args.out, args.scale, args.big_scale, args.big, args.upscaler or "Lanczos"))
    if args.dry_run:
        for rel, src, dst in todo[:10]:
            print("   ", rel)
        if len(todo) > 10:
            print("    ... and %d more" % (len(todo) - 10))
        return 0
    counts = {}
    if args.upscaler_dir:
        chunks = chunk_todo(todo, max(1, args.batch))
        for k, part in enumerate(chunks):
            if len(chunks) > 1:
                print("run %d/%d (%d textures)" % (k + 1, len(chunks), len(part)))
            for key, v in batch_dir(args, tool, part).items():
                counts[key] = counts.get(key, 0) + v
        print("done:", ", ".join("%s %d" % kv for kv in sorted(counts.items())))
        if args.dds:
            to_dds(args, tool, todo)
        return 0
    with ThreadPoolExecutor(max_workers=args.jobs) as ex:
        for i, res in enumerate(ex.map(lambda t: one(args, tool, *t), todo)):
            counts[res] = counts.get(res, 0) + 1
            if (i + 1) % 200 == 0:
                print("  %d / %d" % (i + 1, len(todo)))
    print("done:", ", ".join("%s %d" % kv for kv in sorted(counts.items())))
    if args.dds:
        to_dds(args, tool, todo)
    return 0


def abm_dims(path):
    """Width and height out of a .abm header, ours or the game's (the XOR masks)."""
    try:
        with open(path, "rb") as f:
            h = f.read(0x36)
    except OSError:
        return None
    if len(h) < 0x36:
        return None
    w = struct.unpack_from("<I", h, 0x12)[0] ^ ABM_XOR[1]
    hh = struct.unpack_from("<I", h, 0x16)[0] ^ ABM_XOR[2]
    if hh > 0x7fffffff:
        hh = (hh ^ 0xffffffff) + 1
    return w, hh


def to_dds(args, tool, todo):
    """`--dds`: every texture this run wrote, and its mask twin, as BC3 with a
    mip chain (ez2asset dds); a 4x copy is halved to 2x on the way. The .abm
    goes once the .dds is there."""
    written = []
    for t in todo:
        rel, src, dst = t[0], t[1], t[2]
        for d in (dst,) + tuple(m for m in mask_paths_for(dst)):
            if os.path.exists(d) and d.lower().endswith(".abm"):
                written.append((d, src))
    ok = 0
    for d, src in written:
        out = d[:-4] + ".dds"
        a = abm_dims(d)
        s = abm_dims(src) if src and os.path.exists(src) else None
        halve = bool(a and s and s[0] > 0 and a[0] // s[0] >= 4)
        r = subprocess.run([tool, "dds", d, out] + (["--halve"] if halve else []), capture_output=True, text=True)
        if r.returncode == 0 and os.path.exists(out):
            os.remove(d)
            ok += 1
        else:
            print("  dds failed:", d, r.stderr.strip())
    print("dds: %d of %d" % (ok, len(written)))


def mask_paths_for(dst):
    """The pack paths a plate's mask twins would have been written to."""
    base, ext = os.path.splitext(dst)
    for suf in ("_m", "_mask", "_M"):
        yield base + suf + ext


if __name__ == "__main__":
    sys.exit(main())
