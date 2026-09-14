#!/usr/bin/env python3
"""bm3fingerprint - record what every beatmania III scene renders, and diff it.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    python3 tools/bm3fingerprint.py --library /path/cd --out before.txt
    ...change something...
    python3 tools/bm3fingerprint.py --library /path/cd --out after.txt \\
                                    --compare before.txt

WHY, when `bm3audit.py` already checks the format: the audit reads the FILES
and can only find faults the format itself contradicts. It cannot see a member
drawn at the wrong size, in the wrong order, or not at all - every fault in
this port's history has been of that kind, and each was found by looking at a
picture and noticing. That does not scale to 498 scenes and it does not survive
a change made months later.

So this renders each scene at several fixed moments and records the sprite count
and a hash of the frame. The numbers mean nothing on their own; the DIFF is the
product. A change that was meant to touch one thing and moves eighty scenes has
told you something no test assertion would have.

The fingerprint depends on the disc, the GPU and the driver, so it is a local
baseline rather than a committed expectation: take one before a change and
compare after. Nothing here is checked in.

A note on the times: they are deliberately not whole seconds. Most scenes loop
on a one-second cycle, so sampling at 1, 2, 3 catches the same frame every time
and a broken animation looks perfectly stable - which is exactly how MEM/GRASS
hid six missing frames for a whole session.
"""
import argparse
import hashlib
import os
import subprocess
import sys
import tempfile

TIMES = (0.83, 3.37, 7.11, 14.53)


def scenes(root):
    out = []
    for dirpath, _dirs, files in os.walk(root):
        for f in sorted(files):
            if f.upper().startswith("INDEX") and f.upper().endswith(".IDX"):
                out.append(os.path.join(dirpath, f))
    return sorted(out)


def fingerprint_one(exe, path, shot, at, beat, miss):
    cmd = [exe, path, "--at", "%g" % at, "--beat", str(beat), "--shot", shot]
    if miss:
        cmd += ["--miss", str(miss)]
    env = dict(os.environ, SDL_VIDEODRIVER=os.environ.get("SDL_VIDEODRIVER",
                                                          "offscreen"))
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=120,
                           env=env)
    except subprocess.TimeoutExpired:
        return "timeout", ""
    n = ""
    for line in r.stdout.splitlines():
        if "sprites at" in line:
            n = line.split()[-4]
    if not os.path.isfile(shot):
        return n or "0", ""
    with open(shot, "rb") as f:
        h = hashlib.sha1(f.read()).hexdigest()[:12]
    os.remove(shot)
    return n or "0", h


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--library", required=True, help="the extracted disc")
    ap.add_argument("--exe", default=None,
                    help="the ez2bga to drive; by default the one in "
                         "`build/` beside this checkout")
    ap.add_argument("--out", required=True, help="where to write the fingerprint")
    ap.add_argument("--compare", help="a previous fingerprint to diff against")
    ap.add_argument("--beat", type=int, default=42,
                    help="frames between synthetic note hits (a generic scene "
                         "is still without them - see ../BM3-BGA.md)")
    ap.add_argument("--miss", type=int, default=0)
    ap.add_argument("--limit", type=int, default=0)
    args = ap.parse_args()

    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    exe = os.path.abspath(args.exe or os.path.join(here, "build", "ez2bga"))
    if not os.access(exe, os.X_OK):
        sys.exit("%s is not an executable - build it, or pass --exe" % exe)

    found = scenes(args.library)
    if not found:
        sys.exit("no INDEX*.IDX under %s" % args.library)
    if args.limit:
        found = found[:args.limit]

    rows = {}
    tmp = tempfile.mkdtemp(prefix="bm3fp")
    shot = os.path.join(tmp, "f.bmp")
    for i, p in enumerate(found):
        key = os.path.relpath(p, args.library)
        vals = []
        for t in TIMES:
            n, h = fingerprint_one(exe, p, shot, t, args.beat, args.miss)
            vals.append("%s/%s" % (n, h or "-"))
        rows[key] = " ".join(vals)
        if (i + 1) % 50 == 0:
            print("  %d/%d..." % (i + 1, len(found)), flush=True)
    os.rmdir(tmp)

    with open(args.out, "w", encoding="utf-8") as f:
        for k in sorted(rows):
            f.write("%s\t%s\n" % (k, rows[k]))
    print("wrote %s (%d scenes)" % (args.out, len(rows)))

    if not args.compare:
        return 0
    old = {}
    with open(args.compare, encoding="utf-8") as f:
        for line in f:
            if "\t" in line:
                k, v = line.rstrip("\n").split("\t", 1)
                old[k] = v
    gone = sorted(set(old) - set(rows))
    new = sorted(set(rows) - set(old))
    changed = sorted(k for k in rows if k in old and rows[k] != old[k])
    print("\nagainst %s:" % args.compare)
    print("  unchanged %d,  changed %d,  added %d,  removed %d"
          % (len(rows) - len(changed) - len(new), len(changed), len(new),
             len(gone)))
    for k in changed[:40]:
        print("    %-34s %s  ->  %s" % (k.replace("/INDEX.IDX", ""),
                                        old[k], rows[k]))
    if len(changed) > 40:
        print("    ... and %d more" % (len(changed) - 40))
    return 0


if __name__ == "__main__":
    sys.exit(main())
