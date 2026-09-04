#!/usr/bin/env python3
"""hdpack - build an HD texture pack for the EZ2AC port (UPSCALING.md, route C).

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tools/hdpack.py --root "<game root>" --out <exe dir>/hd
                    [--only system/disc,system/eyecatch,bg]
                    [--scale 4] [--big-scale 2] [--big 512]
                    [--upscaler "realesrgan-ncnn-vulkan -i {in} -o {out} -s {scale} -n realesrgan-x4plus-anime"]
                    [--asset build/ez2asset] [--jobs N] [--force]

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
     colour key (exact black -> transparent) - BEFORE upscaling, so the key
     border is not baked into the result;
  2. the upscaler: an external command (Real-ESRGAN, waifu2x, ... any tool
     that takes a PNG in and writes a PNG out; `{in}` `{out}` `{scale}` are
     substituted), or, with none given, Pillow's Lanczos - which is only a
     smooth resample, not detail, but proves the pipeline;
  3. the transparent texels get the nearest opaque colour bled into them
     (so linear filtering at the edge does not darken), the size is checked
     to be an integer multiple (an atlas' cell grid must survive), and the
     result is written as 32-bit .abm.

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


def bleed(img):
    """Colour under transparent texels = the nearest opaque colour, so a
    linear sample at the edge mixes with the art, not with black."""
    import numpy as np
    a = np.asarray(img).copy()
    alpha = a[:, :, 3]
    if (alpha > 0).all():
        return img
    rgb = a[:, :, :3].astype(np.float32)
    known = alpha > 0
    # iterative dilation: a few passes cover the fringe a filter reaches
    for _ in range(4):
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
        rgb[fill] = acc[fill] / cnt[fill][:, None]
        known = known | fill
    a[:, :, :3] = np.clip(rgb, 0, 255).astype(np.uint8)
    from PIL import Image
    return Image.fromarray(a, "RGBA")


def one(args, tool, rel, src, dst):
    from PIL import Image
    if os.path.exists(dst) and not args.force:
        return "skip"
    with tempfile.TemporaryDirectory(prefix="hdpack_") as tmp:
        lo = os.path.join(tmp, "in.png")
        hi = os.path.join(tmp, "out.png")
        rc = subprocess.run([tool, "png", "--key-black", src, lo],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if rc.returncode != 0 or not os.path.exists(lo):
            return "undecodable"
        img = Image.open(lo).convert("RGBA")
        w, h = img.size
        scale = args.big_scale if max(w, h) >= args.big else args.scale
        if args.upscaler and not is_plain(args, rel):
            cmd = args.upscaler.format(**{"in": lo, "out": hi, "scale": args.model_scale})
            r = subprocess.run(cmd, shell=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            if r.returncode != 0 or not os.path.exists(hi):
                return "upscaler failed"
            up = Image.open(hi).convert("RGBA")
            if up.size != (w * scale, h * scale):
                up = up.resize((w * scale, h * scale), Image.LANCZOS)
        else:
            up = img.resize((w * scale, h * scale), Image.LANCZOS)
        up = bleed(up)
        write_abm32(dst, up.tobytes(), up.size[0], up.size[1])
        return "ok"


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
    and the set of mask indices to skip as standalone textures."""
    by_rel = {}
    for i, (rel, src, dst) in enumerate(todo):
        by_rel[rel.replace("\\", "/").lower()] = i
    pairs = {}
    for i, (rel, src, dst) in enumerate(todo):
        r = rel.replace("\\", "/").lower()
        if r.endswith("_mask.abm"):
            c = by_rel.get(r[:-len("_mask.abm")] + ".abm")
            if c is not None:
                pairs[c] = i
    return pairs


def decode(tool, src, out, key):
    argv = [tool, "png"] + (["--key-black"] if key else []) + [src, out]
    rc = subprocess.run(argv, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return rc.returncode == 0 and os.path.exists(out)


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

    with tempfile.TemporaryDirectory(prefix="hdpack_") as tmp:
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
            # a pair's colour is decoded WITHOUT the key: the mask says where
            # the plate is, and a punched border would fight it
            if not decode(tool, src, lo, key=(mi is None)):
                tally("undecodable")
                continue
            w, h = Image.open(lo).size
            if mi is not None:
                lm = os.path.join(tmp, "in_%d.png" % mi)
                if not decode(tool, todo[mi][1], lm, key=False) or Image.open(lm).size != (w, h):
                    tally("mask unusable")
                    continue
                Image.open(lm).convert("L").convert("RGB").save(lm)
            scale = args.big_scale if max(w, h) >= args.big else args.scale
            key_ = (scale, plain)
            indir = os.path.join(tmp, "in_x%d%s" % (scale, "_plain" if plain else ""))
            os.makedirs(indir, exist_ok=True)
            os.replace(lo, os.path.join(indir, "%d.png" % i))
            if mi is not None:
                os.replace(lm, os.path.join(indir, "%d.png" % mi))
            groups.setdefault(key_, []).append((i, rel, dst, w, h, mi))
        for (scale, plain), items in groups.items():
            indir = os.path.join(tmp, "in_x%d%s" % (scale, "_plain" if plain else ""))
            outdir = os.path.join(tmp, "out_x%d%s" % (scale, "_plain" if plain else ""))
            os.makedirs(outdir, exist_ok=True)
            if plain:
                print("  x%d: %d textures through Lanczos (--plain)" % (scale, len(items)))
                for f in os.listdir(indir):
                    im = Image.open(os.path.join(indir, f)).convert("RGBA")
                    im.resize((im.width * scale, im.height * scale), Image.LANCZOS).save(os.path.join(outdir, f))
            else:
                cmd = args.upscaler_dir.format(indir=indir, outdir=outdir, scale=args.model_scale)
                print("  x%d: %d textures, running: %s" % (scale, len(items), cmd))
                subprocess.run(cmd, shell=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            for i, rel, dst, w, h, mi in items:
                hi = os.path.join(outdir, "%d.png" % i)
                if not os.path.exists(hi):
                    tally("upscaler failed")
                    continue
                up = Image.open(hi).convert("RGBA")
                if up.size != (w * scale, h * scale):
                    up = up.resize((w * scale, h * scale), Image.LANCZOS)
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
                    # expects it - only the colour's alpha wants plate = opaque
                    up.putalpha(Image.eval(m, lambda v: 255 - v) if inverted else m)
                    mrgb = m.convert("RGB").convert("RGBA")
                    write_abm32(todo[mi][2], mrgb.tobytes(), mrgb.width, mrgb.height)
                    tally("mask")
                up = bleed(up)
                write_abm32(dst, up.tobytes(), up.size[0], up.size[1])
                tally("ok")
    return counts


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--root", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--only", default="system,bg",
                    help="comma-separated folders under the root (default system,bg)")
    ap.add_argument("--scale", type=int, default=4)
    ap.add_argument("--big-scale", type=int, default=2)
    ap.add_argument("--big", type=int, default=512, help="longer side from which big-scale applies")
    ap.add_argument("--upscaler", default="", help='command with {in} {out} {scale}; none = Lanczos')
    ap.add_argument("--asset", default="", help="path to ez2asset (default: the build tree's)")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--force", action="store_true")
    ap.add_argument("--limit", type=int, default=0, help="stop after N textures (a trial)")
    ap.add_argument("--model-scale", type=int, default=4,
                    help="the factor the upscaler's MODEL produces (4 for realesrgan-x4plus*); it is "
                         "always run at this and the result resized to the target, because "
                         "realesrgan-ncnn-vulkan given -s 2 on a x4 model writes a shifted, cropped image")
    ap.add_argument("--plain", default="*font*",
                    help="comma-separated path patterns resampled with Lanczos instead of the model "
                         "(text a few pixels high, which the model reinvents); default *font*")
    ap.add_argument("--list", default="", help="a file of relative .abm paths to build, instead of --only")
    ap.add_argument("--upscaler-dir", default="",
                    help="a DIRECTORY-mode upscaler command with {indir} {outdir} {scale}: one process "
                         "per scale for the whole batch (realesrgan-ncnn-vulkan -i {indir} -o {outdir} ...)")
    args = ap.parse_args()
    tool = find_asset_tool(args.asset)
    if not tool:
        sys.exit("ez2asset not found; build the port or pass --asset")
    todo = []
    if args.list:
        for line in open(args.list, encoding="utf-8"):
            rel = line.strip().replace("\\", "/")
            if not rel or not rel.lower().endswith(".abm"):
                continue
            src = os.path.join(args.root, rel)
            if os.path.exists(src):
                todo.append((rel, src, os.path.join(args.out, rel)))
    for sub in ([] if args.list else args.only.split(",")):
        base = None
        for e in os.listdir(args.root):
            if e.lower() == sub.strip().lower().split("/")[0]:
                base = os.path.join(args.root, e)
        if not base:
            print("no such folder under the root:", sub)
            continue
        want = sub.strip().lower()
        for dp, dn, fn in os.walk(base):
            rel_dir = os.path.relpath(dp, args.root).replace("\\", "/")
            if not rel_dir.lower().startswith(want.split("/")[0]):
                continue
            if "/" in want and not (rel_dir.lower() + "/").startswith(want + "/"):
                continue
            for f in fn:
                if f.lower().endswith(".abm"):
                    rel = os.path.join(rel_dir, f)
                    todo.append((rel, os.path.join(dp, f), os.path.join(args.out, rel)))
    if args.limit:
        todo = todo[:args.limit]
    print("%d textures -> %s (x%d, x%d from %d px; upscaler: %s)" %
          (len(todo), args.out, args.scale, args.big_scale, args.big, args.upscaler or "Lanczos"))
    counts = {}
    if args.upscaler_dir:
        counts = batch_dir(args, tool, todo)
        print("done:", ", ".join("%s %d" % kv for kv in sorted(counts.items())))
        return 0
    with ThreadPoolExecutor(max_workers=args.jobs) as ex:
        for i, res in enumerate(ex.map(lambda t: one(args, tool, *t), todo)):
            counts[res] = counts.get(res, 0) + 1
            if (i + 1) % 200 == 0:
                print("  %d / %d" % (i + 1, len(todo)))
    print("done:", ", ".join("%s %d" % kv for kv in sorted(counts.items())))
    return 0


if __name__ == "__main__":
    sys.exit(main())
