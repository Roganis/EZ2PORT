#!/usr/bin/env python3
"""hdshrink.py - the HD pack's raw .abm textures to BC3 .dds at 2x.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

The pack's textures were raw 32-bit .abm at four times the source: 4 MB for
a 256x256 sprite. The screen shows 640-space at 2.25x, so the 4x copies are
halved (a 2x2 box, after the model has done its cleanup at 4x), and every
texture is stored as BC3 with a mip chain (ez2/dds.h): a fixed 4:1 the GPU
decodes itself. UPSCALING.md 11.

    tools/hdshrink.py --root "<game root>" --pack <exe dir>/hd [--jobs N] [--keep]

For each .abm in the pack: the source's size decides the scale (pack width
over source width); 4x is halved, the rest kept; ez2asset dds writes the
.dds beside it and the .abm is deleted (--keep leaves it). A file that
already has a .dds is skipped, so a stopped run resumes.
"""
import argparse, os, struct, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hdpack

X = hdpack.ABM_XOR


def dims(p):
    try:
        with open(p, "rb") as f:
            h = f.read(0x36)
    except OSError:
        return None
    if len(h) < 0x36:
        return None
    w = struct.unpack_from("<I", h, 0x12)[0] ^ X[1]
    hh = struct.unpack_from("<I", h, 0x16)[0] ^ X[2]
    if hh > 0x7fffffff:
        hh = (hh ^ 0xffffffff) + 1
    return w, hh


def find_source(root, rel):
    p = os.path.join(root, rel)
    if os.path.exists(p):
        return p
    d = os.path.dirname(p)
    try:
        for x in os.listdir(d):
            if x.lower() == os.path.basename(rel).lower():
                return os.path.join(d, x)
    except OSError:
        pass
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", required=True)
    ap.add_argument("--pack", required=True)
    ap.add_argument("--asset", default="")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--keep", action="store_true", help="leave the .abm beside the .dds")
    ap.add_argument("--limit", type=int, default=0)
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()
    asset = args.asset or os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "build", "ez2asset")

    todo = []
    for d, _, fs in os.walk(args.pack):
        for f in fs:
            if not f.lower().endswith(".abm"):
                continue
            p = os.path.join(d, f)
            out = p[:-4] + ".dds"
            if os.path.exists(out):
                continue
            rel = os.path.relpath(p, args.pack)
            src = find_source(args.root, rel)
            a = dims(p)
            s = dims(src) if src else None
            halve = bool(a and s and s[0] > 0 and a[0] // s[0] >= 4)
            todo.append((p, out, halve))
    if args.limit:
        todo = todo[:args.limit]
    print("%d textures, %d to halve" % (len(todo), sum(1 for t in todo if t[2])))
    if args.dry_run:
        return
    before = sum(os.path.getsize(t[0]) for t in todo)
    done = [0]
    fails = []

    def one(t):
        p, out, halve = t
        cmd = [asset, "dds", p, out] + (["--halve"] if halve else [])
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0 or not os.path.exists(out):
            fails.append((p, r.stderr.strip()))
            return 0
        if not args.keep:
            os.remove(p)
        done[0] += 1
        if done[0] % 500 == 0:
            print("  %d / %d" % (done[0], len(todo)), flush=True)
        return os.path.getsize(out)

    with ThreadPoolExecutor(max_workers=args.jobs) as ex:
        after = sum(ex.map(one, todo))
    print("done: %d ok, %d failed; %.1f GB -> %.1f GB" % (done[0], len(fails), before / 1e9, after / 1e9))
    for p, e in fails[:10]:
        print("  FAIL", p, e)


if __name__ == "__main__":
    main()
