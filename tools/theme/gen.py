#!/usr/bin/env python3
"""gen.py - generate a theme's textures from a brief, restyling IN PLACE.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.

    tools/theme/gen.py --brief tools/theme/briefs/moon.json \
        --targets tools/theme/targets/proof-title-modeselect.json \
        --root "<game root>" --out ~/.config/ez2port/themes/moon \
        [--census build/theme/census.json] [--asset build/ez2asset] [--force]

The brief carries the style (THEMEGEN.md stage 1); the targets file lists
what to make and how (stage 3), one entry per texture:

    {"path": "system/modeselect/o_cursor.abm", "mode": "img2img",
     "subject": "a cursor bar", "denoise": 0.55}

modes
  t2i       a new picture at the texture's size (backdrops)
  img2img   the original, upscaled to a working size, redrawn at `denoise`
            and locked back to the original's silhouette: an additive
            texture keeps the original's luminance mask (black stays black),
            a keyed sprite keeps the original's alpha
  still     one t2i texture for a flipbook clip: `clip` and `layers` name
            the .str and the layers whose 150-cell texture lists collapse to
            this one cell; the theme gets `<clip>.str.json` beside it.
            `size` [w, h] makes the still that big (a new picture, not an
            in-place one); `full` redraws the layer's keys over the whole
            640x480 with the texture's full uv, for a pair of mirrored
            half-screen layers that should become one picture; `clear`
            lists layers to empty (the other half of such a pair)
  gradient  a vertical band in the brief's palette, no model (the mode
            select's multiplicative bg_grad)
  line      a one-colour rule in the palette (o_bottom_line)

Every output is written as a 24-bit Final EX .abm on black, which the game
keys exactly as it keys the original, at the ORIGINAL size: a theme never
changes a texture's size. The seed is the brief's plus the path's CRC, so a
rerun reproduces and `--force` is the only way to redo one. NOTHING THIS
WRITES MAY BE COMMITTED: the output is derived from the user's game data
and belongs under <config>/themes (MODDING.md decision 11).
"""
import argparse, io, json, os, struct, subprocess, sys, time, zlib
import numpy as np
from PIL import Image, ImageFilter

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import hdpack                      # noqa: E402  ABM_XOR, unfringe
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import comfy                       # noqa: E402


def write_abm24(path, rgb, w, h):
    """A 24-bit bottom-up BMP under the Final EX .abm header masks (abm.c),
    BGR rows padded to four bytes - the tree's own depth for 24-bit art."""
    row = (w * 3 + 3) & ~3
    pixels = bytearray(row * h)
    src = np.asarray(rgb, dtype=np.uint8)[:, :, :3][:, :, ::-1]   # BGR
    for y in range(h):
        pixels[y * row:y * row + w * 3] = src[h - 1 - y].tobytes()
    hdr = bytearray(0x36)
    hdr[0:2] = b"AW"
    struct.pack_into("<I", hdr, 2, 0x36 + len(pixels))
    struct.pack_into("<I", hdr, 0x0a, 0x36 ^ hdpack.ABM_XOR[0])
    struct.pack_into("<I", hdr, 0x0e, 40)
    struct.pack_into("<I", hdr, 0x12, w ^ hdpack.ABM_XOR[1])
    struct.pack_into("<I", hdr, 0x16, h ^ hdpack.ABM_XOR[2])
    struct.pack_into("<H", hdr, 0x1a, 1)
    struct.pack_into("<I", hdr, 0x1c, 24 ^ hdpack.ABM_XOR[3])
    struct.pack_into("<I", hdr, 0x22, len(pixels))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(hdr)
        f.write(pixels)


def decode(asset, src, key):
    """The original as RGBA (keyed on black when `key`, the game's rule)."""
    tmp = src + ".gen.png"
    out = os.path.join(os.environ.get("TMPDIR", "/tmp"), "ez2gen-%08x.png" % (zlib.crc32(src.encode()) & 0xffffffff))
    r = subprocess.run([asset, "png", "--key-black" if key else "--no-key", src, out], capture_output=True)
    if r.returncode != 0:
        raise RuntimeError("cannot decode " + src)
    im = Image.open(out).convert("RGBA")
    os.unlink(out)
    return im


def working_size(w, h, lo=768, hi=1024):
    """An integer multiple of the texture's size with the long side in
    [lo, hi] and both sides multiples of 16 (Z-Image's latent grid)."""
    k = max(1, lo // max(w, h))
    while k > 1 and max(w, h) * k > hi:
        k -= 1
    W, H = w * k, h * k
    return max(16, (W + 15) // 16 * 16), max(16, (H + 15) // 16 * 16)


def png_bytes(im):
    b = io.BytesIO()
    im.save(b, "PNG")
    return b.getvalue()


def hex_rgb(s):
    s = s.lstrip("#")
    return tuple(int(s[i:i + 2], 16) for i in (0, 2, 4))


def lock_additive(gen_rgb, orig_rgb):
    """An additive texture: black is transparent. Keep the generated picture
    only where the original had light, with the original's soft edge, and
    scale it so the lit area is about as bright as the original's."""
    g = np.asarray(gen_rgb, dtype=np.float32)[:, :, :3]
    o = np.asarray(orig_rgb, dtype=np.float32)[:, :, :3]
    lum_o = o.max(axis=2)
    mask = Image.fromarray(np.clip(lum_o * 2.0, 0, 255).astype(np.uint8)).filter(ImageFilter.MaxFilter(3))
    m = np.asarray(mask, dtype=np.float32)[:, :, None] / 255.0
    out = g * m
    lit = m[:, :, 0] > 0.2
    if lit.any():
        want = o[lit].mean()
        have = out[lit].mean()
        if have > 1:
            out *= min(2.0, want / have)
    return Image.fromarray(np.clip(out, 0, 255).astype(np.uint8))


def lock_keyed(gen_rgb, orig_rgba):
    """A keyed sprite: composite the generated picture over black through the
    original's alpha, so the silhouette is the original's."""
    g = np.asarray(gen_rgb, dtype=np.float32)[:, :, :3]
    a = np.asarray(orig_rgba, dtype=np.float32)[:, :, 3:4] / 255.0
    return Image.fromarray(np.clip(g * a, 0, 255).astype(np.uint8))


def make_gradient(brief, w, h, orig):
    """The original bg_grad is a dark band over the top rows fading out at
    both edges (blend 9/6 multiplies the frame). Keep its shape from the
    original's luminance, tint it with the palette's darkest blue."""
    o = np.asarray(orig, dtype=np.float32)[:, :, :3].mean(axis=2) / 255.0   # 1 = untouched
    dark = np.array(hex_rgb(brief["palette"][0]), dtype=np.float32) / 255.0
    out = 255.0 * (o[:, :, None] + (1 - o[:, :, None]) * dark[None, None, :])
    return Image.fromarray(np.clip(out, 0, 255).astype(np.uint8))


def make_line(brief, w, h, orig):
    o = np.asarray(orig, dtype=np.float32)[:, :, :3].max(axis=2, keepdims=True) / 255.0
    col = np.array(hex_rgb(brief["palette"][3]), dtype=np.float32)
    return Image.fromarray(np.clip(o * col[None, None, :], 0, 255).astype(np.uint8))


def prompt_for(brief, t, cls):
    tpl = brief["classes"].get(t.get("class", cls), brief["classes"].get("plate"))
    p = tpl.replace("{style}", brief["style"])
    if t.get("subject"):
        p = t["subject"] + ", " + p
    return p


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--brief", required=True)
    ap.add_argument("--targets", required=True)
    ap.add_argument("--root", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--census", default="build/theme/census.json")
    ap.add_argument("--asset", default="build/ez2asset")
    ap.add_argument("--force", action="store_true")
    ap.add_argument("--keep-png", default=None, help="folder for the intermediate PNGs (review)")
    ap.add_argument("--skip-model", action="store_true", help="only the targets that need no ComfyUI (gradient, line)")
    ap.add_argument("--only", default=None, help="only the targets whose path contains this")
    a = ap.parse_args()

    brief = json.load(open(a.brief))
    targets = json.load(open(a.targets))
    census = json.load(open(a.census))["textures"]
    os.makedirs(a.out, exist_ok=True)
    card = os.path.join(a.out, "theme.ini")
    if not os.path.exists(card):
        with open(card, "w") as f:
            f.write("[Theme]\nName = %s\nVersion = 0.1\nAuthor = tools/theme/gen.py\n"
                    "Description = generated from the brief %s: %s\n" %
                    (brief["name"], os.path.basename(a.brief), brief["concept"]))
    if a.keep_png:
        os.makedirs(a.keep_png, exist_ok=True)

    for t in targets:
        rel = t["path"].lower()
        if a.only and a.only.lower() not in rel:
            continue
        rec = census.get(rel)
        if not rec:
            print("SKIP %s: not in the census" % rel)
            continue
        real = rec["file"]
        src = os.path.join(a.root, real)
        dst = os.path.join(a.out, real)
        if os.path.exists(dst) and not a.force:
            print("have %s" % real)
            continue
        w, h = rec["w"], rec["h"]
        if mode == "still" and t.get("size"):
            w, h = t["size"]
        additive = bool(rec.get("additive")) or t.get("additive", False)
        mode = t["mode"]
        if a.skip_model and mode not in ("gradient", "line"):
            continue
        seed = (brief.get("seed", 1) + zlib.crc32(rel.encode())) & 0x7fffffff
        t0 = time.time()
        orig = decode(a.asset, src, key=not additive)
        prompt = prompt_for(brief, t, rec["class"])
        neg = brief.get("negative", "")

        if mode == "gradient":
            out = make_gradient(brief, w, h, orig)
        elif mode == "line":
            out = make_line(brief, w, h, orig)
        elif mode in ("t2i", "still"):
            W, H = working_size(w, h)
            png = comfy.run(prompt + ("" if not neg else ". Avoid: " + neg), W, H, seed)
            out = Image.open(io.BytesIO(png)).convert("RGB").resize((w, h), Image.LANCZOS)
            if additive:
                # a still for an additive layer must not wash the frame out
                arr = np.asarray(out, dtype=np.float32) * float(t.get("gain", 0.6))
                out = Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8))
        elif mode == "img2img":
            W, H = working_size(w, h)
            init = orig.convert("RGB").resize((W, H), Image.LANCZOS)
            png = comfy.run(prompt + ("" if not neg else ". Avoid: " + neg), W, H, seed,
                            init_png=png_bytes(init), denoise=float(t.get("denoise", 0.55)))
            gen = Image.open(io.BytesIO(png)).convert("RGB").resize((w, h), Image.LANCZOS)
            out = lock_additive(gen, orig.convert("RGB")) if additive else lock_keyed(gen, orig)
        else:
            print("SKIP %s: unknown mode %s" % (rel, mode))
            continue

        write_abm24(dst, out, w, h)
        if a.keep_png:
            out.save(os.path.join(a.keep_png, os.path.basename(real)[:-4] + ".png"))
            orig.convert("RGB").save(os.path.join(a.keep_png, os.path.basename(real)[:-4] + ".orig.png"))
        print("%-56s %s %4dx%-4d %5.1fs  seed %d" % (real, mode, w, h, time.time() - t0, seed))

        if mode == "still":
            # the clip: every named layer's texture list becomes this one cell
            clip_rel = t["clip"]
            cj = os.path.join(a.out, clip_rel + ".json")
            if os.path.exists(cj):          # a second still for another layer of the same clip
                j = json.load(open(cj))
            else:
                clip_src = os.path.join(a.root, clip_rel)
                j = json.loads(subprocess.run([a.asset, "to-json", clip_src], capture_output=True, text=True).stdout)
            leaf = os.path.basename(real)[:-4] + ".bmp"
            for li in t["layers"]:
                j["layers"][li]["textures"] = [leaf]
                for k in j["layers"][li]["keys"]:
                    k["texture_id"] = 0
                    if t.get("full") and k["frametype"] == 0:
                        k["pos"] = [320, 240]
                        k["quad"] = [-320, 320, 320, -320, -240, -240, 240, 240]
                        k["uv0"] = [0, 0, 1, 1]
                        k["uv1"] = [0, 0, 1, 1]
            for li in t.get("clear", []):
                j["layers"][li]["textures"] = []
                j["layers"][li]["keys"] = []
            os.makedirs(os.path.dirname(cj), exist_ok=True)
            json.dump(j, open(cj, "w"))
            print("%-56s still: layers %s -> %s" % (clip_rel + ".json", t["layers"], leaf))


if __name__ == "__main__":
    main()
