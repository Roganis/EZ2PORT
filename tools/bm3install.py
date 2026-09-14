#!/usr/bin/env python3
"""bm3install - give the port's beatmania III songs their background animation.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

The BM3 charts reach this port as route-3 user-song packages (BMSON.md); this
puts each one's BGA scene beside its charts and names it in `song.ini`, so
`ez2_usersongs_bga_scene` finds it and `ez2_bga_open_file` runs it through the
beatmania III engine (../BM3-BGA.md, ../scene/bm3bga.c).

    python3 tools/bm3install.py --extract /path/BM3-extract --songs userdata/songs

TWO KINDS OF BACKGROUND, because the game has two. Thirty of the 303 songs name
their own scene in the song table (`"bga"` in the extractor's `index.json`);
the rest draw a GENERIC one, which the original picks at random from a
123-entry table over `MEM/`, `COMMON/` and `RND_UK/` (FUN_80079b04). Rather
than copy that table out of the executable, the generic pool is read off the
extracted disc and a scene chosen per song by a stable hash of its key - so a
song always gets the same one, and re-running changes nothing.

BUT MOST SCENES ON THAT DISC ARE NOT BACKGROUNDS. The folders hold reaction
clips too - the CORE ones, and MEM/MISS1..11 - which draw nothing until you
miss and then play a failure animation. Handed one as a background a song sits
black and then flashes something broken-looking, which is exactly what a
scan-everything pool produces. So pass --pool-list with scenes measured to
stay alive under ORDINARY PLAY (hits, not misses); see ../BM3-BGA.md.

NOTHING IS COPIED BY DEFAULT: the `.IDX` and its `.GCZ` pages are symlinked
into the package, because a scene is a few megabytes and is shared by many
songs. Pass --copy for a self-contained tree (a USB stick, another machine).
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import sys


def song_key(folder):
    """The key bmson2ez derives from a song folder name."""
    k = re.sub(r"[^a-z0-9]", "", os.path.basename(os.path.normpath(folder)).lower())
    return k[:15]


def pool_from_list(path):
    """A verified pool: one INDEX.IDX path per line. Build one by rendering
    each candidate and keeping those that draw, which matters because a scene
    that never draws is worse than no background at all:

        for f in $(find <cd> -name 'INDEX*.IDX'); do
            n=$(ez2bga "$f" --at 8 --beat 15 | grep -o '[0-9]* sprites')
            [ "${n%% *}" -gt 0 ] && echo "$f"
        done > pool.txt
    """
    out = []
    with open(path, encoding="utf-8") as f:
        for ln in f:
            ln = ln.strip()
            if ln and not ln.startswith("#") and os.path.isfile(ln):
                out.append(ln)
    return out


def generic_pool(cd):
    """Every scene the original's random-background table draws from, read off
    the disc instead of out of the executable: one folder per scene under
    MEM/, COMMON/ and RND_UK/, each holding an INDEX.IDX."""
    out = []
    for group in ("MEM", "COMMON", "RND_UK"):
        base = os.path.join(cd, group)
        if not os.path.isdir(base):
            continue
        for name in sorted(os.listdir(base)):
            idx = os.path.join(base, name, "INDEX.IDX")
            if os.path.isfile(idx):
                out.append(idx)
    return out


def scene_files(idx_path):
    """The index plus the sprite pages beside it."""
    d = os.path.dirname(idx_path)
    files = [idx_path]
    for n in sorted(os.listdir(d)):
        if n.lower().endswith(".gcz"):
            files.append(os.path.join(d, n))
    return files


def place(src, dst, copy):
    if os.path.islink(dst) or os.path.exists(dst):
        os.remove(dst)
    if copy:
        shutil.copy2(src, dst)
    else:
        os.symlink(os.path.abspath(src), dst)


def set_scene(ini_path, scene_name):
    """Write `[Bga] Scene = <name>`, replacing any previous value."""
    lines = []
    if os.path.isfile(ini_path):
        with open(ini_path, "r", encoding="utf-8", errors="replace") as f:
            lines = f.read().splitlines()
    out, in_bga, done = [], False, False
    for ln in lines:
        s = ln.strip()
        if s.startswith("[") and s.endswith("]"):
            if in_bga and not done:
                out.append("Scene = %s" % scene_name)
                done = True
            in_bga = s.lower() == "[bga]"
        if in_bga and s.lower().replace(" ", "").startswith("scene="):
            continue                       # drop the old one
        out.append(ln)
    if in_bga and not done:
        out.append("Scene = %s" % scene_name)
        done = True
    if not done:
        out.append("")
        out.append("[Bga]")
        out.append("Scene = %s" % scene_name)
    with open(ini_path, "w", encoding="utf-8") as f:
        f.write("\n".join(out).rstrip() + "\n")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--extract", required=True,
                    help="the BM3 extract root (has songs/index.json and cd/)")
    ap.add_argument("--songs", required=True, help="the port's user-songs root")
    ap.add_argument("--copy", action="store_true",
                    help="copy the scene files instead of symlinking them")
    ap.add_argument("--no-generic", action="store_true",
                    help="only songs that name their own scene")
    ap.add_argument("--pool-list",
                    help="take the generic pool from this file (one INDEX.IDX "
                         "per line) instead of scanning the disc")
    ap.add_argument("--replace-silent", action="store_true",
                    help="when a song's OWN scene draws nothing, give it a "
                         "pool one instead: a picture over fidelity. What "
                         "counts as drawing comes from --alive-list, or from "
                         "--pool-list when that is not given")
    ap.add_argument("--alive-list",
                    help="scenes measured to draw (one INDEX.IDX per line). "
                         "A song KEEPS its own background when it is listed, "
                         "which is the point of separating this from the "
                         "generic pool: an authored scene belongs to one song "
                         "and must not be handed out to the other 269")
    ap.add_argument("--limit", type=int, default=0)
    args = ap.parse_args()

    cd = os.path.join(args.extract, "cd")
    index = os.path.join(args.extract, "songs", "index.json")
    if not os.path.isfile(index):
        sys.exit("no %s - run the extractor first" % index)
    songs = json.load(open(index, encoding="utf-8"))
    pool = ([] if args.no_generic
            else pool_from_list(args.pool_list) if args.pool_list
            else generic_pool(cd))
    alive = {os.path.abspath(p) for p in
             (pool_from_list(args.alive_list) if args.alive_list else pool)}
    if pool:
        print("generic pool: %d scenes" % len(pool))
    if args.alive_list:
        print("scenes that draw: %d" % len(alive))

    authored = generic = missing = skipped = 0
    for s in songs:
        folder = "%04d %s" % (s["entry"], re.sub(r'[<>:"/\\|?*\x00-\x1f]', "_",
                                                 s["title"]).strip() or "untitled")
        key = song_key(folder)
        pkg = os.path.join(args.songs, key)
        if not os.path.isdir(pkg):
            skipped += 1
            continue

        idx = None
        kind = ""
        rel = (s.get("bga") or "").lstrip("/\\")
        if rel:
            cand = os.path.join(cd, *rel.split("/"))
            if os.path.isfile(cand):
                idx, kind = cand, "authored"
        if idx is not None and args.replace_silent and alive and \
                os.path.abspath(idx) not in alive:
            idx = None                      # its own scene stays black; swap it
        if idx is None and pool:
            h = int(hashlib.sha1(key.encode()).hexdigest()[:8], 16)
            idx, kind = pool[h % len(pool)], "generic"
        if idx is None:
            missing += 1
            continue

        try:
            for old in os.listdir(pkg):          # clear the previous scene
                if old.lower().endswith(".gcz") or (
                        old.upper().startswith("INDEX") and
                        old.upper().endswith(".IDX")):
                    os.remove(os.path.join(pkg, old))
            for f in scene_files(idx):
                place(f, os.path.join(pkg, os.path.basename(f)), args.copy)
            set_scene(os.path.join(pkg, "song.ini"), os.path.basename(idx))
        except OSError as e:
            print("  !! %s: %s" % (key, e))
            missing += 1
            continue

        if kind == "authored":
            authored += 1
        else:
            generic += 1
        if args.limit and authored + generic >= args.limit:
            break

    print("scenes installed: %d authored, %d generic" % (authored, generic))
    if skipped:
        print("packages not found (convert them first): %d" % skipped)
    if missing:
        print("no scene available: %d" % missing)


if __name__ == "__main__":
    main()
