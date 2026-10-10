#!/usr/bin/env python3
"""bm3import - put the beatmania III set on the port's wheel, with its BGA.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    python3 tools/bm3import.py --extract /path/BM3-extract \\
                               --root ~/Documents/EZ2AC_FNEX/game \\
                               --out userdata/songs

One route-3 package per song (BMSON.md section 7) in its own **BM3** bank on
the select strip, beside CUSTOM and DJM (`ez2/songdb.h`), each with the
background animation the arcade gave it (../BM3-BGA.md).

WHAT GOES WHERE, and why the source's own `mode_hint` is overridden:

  single play  -> StreetMix  (5K Standard)
  double play  -> ClubMix    (10K Standard)

The extractor tags most single-play charts `ez2-5k-scratch` because they carry
no pedal, which would strand 612 of 619 of them in ScratchMix. Play is a
choice about the port's wheel, not a property of the data, so it is made here.

TIERS ARE ASSIGNED, NOT READ. Every beatmania III chart calls itself "SP" or
"DP" with no difficulty name, so all four would land on NM and overwrite each
other. Within a song and a mode the charts are sorted by their own level and
given NM, HD, SHD, EX in order - which fits exactly: no song in the set has
more than four charts in either mode.

ALTERNATES ARE SKIPPED. 34 song-table entries are a second chart-set for a
title already listed, named "<title> (2)" by the extractor.

BACKGROUNDS. Only 30 songs name a scene in the song table; the rest draw a
generic one, which the original picks at random from a 123-entry table over
`MEM/`, `COMMON/` and `RND_UK/` (FUN_80079b04). `bm3install.py` does the
placing - the pool read off the disc rather than copied out of the executable,
and a stable per-song pick so it never changes between runs.
"""
import argparse
import json
import os
import re
import shutil
import sys
import types

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import bmson2ez                                        # noqa: E402
import bm3install                                      # noqa: E402

TIERS = ("NM", "HD", "SHD", "EX")
DP_LANES = (2, 20, 21, 22, 23, 24, 25)


def chart_lanes(doc):
    lanes = set()
    for ch in doc.get("sound_channels") or []:
        for n in ch.get("notes") or []:
            if n.get("x"):
                lanes.add(int(n["x"]))
    return lanes


def safe_title(t):
    return re.sub(r'[<>:"/\\|?*\x00-\x1f]', "_", t).strip() or "untitled"


def is_alternate(title):
    """"<title> (2)" - a second chart-set for a title already in the table."""
    return bool(re.search(r"\(\d+\)$", title.strip()))


def stage(folder, out_dir):
    """A copy of the song folder with the charts re-tagged: the audio is
    symlinked (the set is 7.4 GB) and only the .bmson files are rewritten."""
    os.makedirs(out_dir, exist_ok=True)
    charts = []
    for name in sorted(os.listdir(folder)):
        src = os.path.join(folder, name)
        if not name.lower().endswith(".bmson"):
            dst = os.path.join(out_dir, name)
            if not os.path.lexists(dst):
                os.symlink(os.path.abspath(src), dst)
            continue
        with open(src, encoding="utf-8") as f:
            doc = json.load(f)
        lanes = chart_lanes(doc)
        dp = any(l in DP_LANES for l in lanes)
        info = doc.setdefault("info", {})
        charts.append({
            "name": name, "doc": doc, "dp": dp,
            "level": int(info.get("level") or 0),
        })

    # tiers by level, within each mode
    for dp in (False, True):
        group = [c for c in charts if c["dp"] == dp]
        group.sort(key=lambda c: (c["level"], c["name"]))
        for i, c in enumerate(group):
            c["tier"] = TIERS[i] if i < len(TIERS) else None

    kept = []
    for c in charts:
        if c.get("tier") is None:
            continue                                  # cannot happen in this set
        info = c["doc"]["info"]
        info["mode_hint"] = "ez2-10k" if c["dp"] else "ez2-5k"
        info["chart_name"] = "%s %s" % (info.get("chart_name") or
                                        ("DP" if c["dp"] else "SP"), c["tier"])
        with open(os.path.join(out_dir, c["name"]), "w", encoding="utf-8") as f:
            json.dump(c["doc"], f)
        kept.append(c)
    return kept


class _NoAudio(bmson2ez.AudioBank):
    """A bank that names the sample files the package already holds and
    decodes nothing. Right for this set only because no beatmania III note
    continues a sample (the extractor writes `c: false` throughout), so every
    note plays its whole file and no slice is ever cut."""

    def decode(self, name):
        return None


def charts_only(stage_dir, args, report):
    """Re-convert a staged song's charts into its EXISTING package."""
    key = bmson2ez.song_key_for(stage_dir, None)
    pkg = os.path.join(args.out, key)
    if not os.path.isdir(pkg):
        report.warn("%s: no package to update" % key)
        return False
    tmp = os.path.join(stage_dir, ".charts")
    os.makedirs(tmp, exist_ok=True)
    bank = _NoAudio(stage_dir, tmp, report)
    n = 0
    for f in sorted(os.listdir(stage_dir)):
        if not f.lower().endswith(".bmson"):
            continue
        c = bmson2ez.convert_chart(os.path.join(stage_dir, f), args.root, key,
                                   tmp, bank, report, 1.0)
        if not c:
            continue
        for ext in (".ez", ".ezi", ".ini"):
            src = os.path.join(tmp, c["stem"] + ext)
            dst = os.path.join(pkg, c["stem"] + ext)
            if not os.path.isfile(dst):
                report.warn("%s: %s is not in the package - left out"
                            % (key, c["stem"] + ext))
                continue
            shutil.copyfile(src, dst)
        n += 1
    for f in os.listdir(tmp):
        if f.endswith(".ezi"):
            with open(os.path.join(tmp, f), encoding="latin-1") as fh:
                for ln in fh:
                    parts = ln.split(None, 2)
                    name = parts[2].strip() if len(parts) > 2 else ""
                    stem = os.path.splitext(name)[0]
                    if name and not os.path.isfile(os.path.join(pkg, stem + ".ssf")):
                        report.warn("%s: %s names %s, which the package lacks"
                                    % (key, f, name))
    return n > 0


def set_category(ini_path, name):
    if not os.path.isfile(ini_path):
        return
    with open(ini_path, encoding="utf-8", errors="replace") as f:
        lines = f.read().splitlines()
    out, in_song, done = [], False, False
    for ln in lines:
        s = ln.strip()
        if s.startswith("[") and s.endswith("]"):
            if in_song and not done:
                out.append("Category = %s" % name)
                done = True
            in_song = s.lower() == "[song]"
        if in_song and s.lower().replace(" ", "").startswith("category="):
            continue
        out.append(ln)
    if in_song and not done:
        out.append("Category = %s" % name)
        done = True
    if not done:
        out.insert(1, "Category = %s" % name)
    with open(ini_path, "w", encoding="utf-8") as f:
        f.write("\n".join(out).rstrip() + "\n")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--extract", required=True,
                    help="the BM3 extract root (songs/index.json and cd/)")
    ap.add_argument("--root", required=True,
                    help="the game root, for system/<mode>/<mode>.gds")
    ap.add_argument("--out", default="userdata/songs", help="package root")
    ap.add_argument("--stage", default=None,
                    help="where to stage re-tagged charts (default: <out>/.bm3stage)")
    ap.add_argument("--limit", type=int, default=0)
    ap.add_argument("--only", default=None,
                    help="comma-separated index.json entry numbers: re-import "
                         "just those songs (leaves every other package alone)")
    ap.add_argument("--force", action="store_true", help="replace packages")
    ap.add_argument("--no-bga", action="store_true")
    ap.add_argument("--schedules",
                    help="bm3sched.py's JSON: gives each song its whole "
                         "SEQUENCE of backgrounds rather than one for the "
                         "duration, which is what the arcade does "
                         "(../BM3-BGA.md 8.3)")
    ap.add_argument("--copy-bga", action="store_true",
                    help="copy the scene files instead of symlinking them")
    ap.add_argument("--keep-stage", action="store_true")
    ap.add_argument("--charts-only", action="store_true",
                    help="rewrite only each existing package's charts (.ez, "
                         ".ezi, .ini) - the audio, art, preview, song.ini and "
                         "backgrounds stay as they are. For a converter fix: "
                         "minutes, against the hours a full import costs")
    args = ap.parse_args()

    index = os.path.join(args.extract, "songs", "index.json")
    if not os.path.isfile(index):
        sys.exit("no %s" % index)
    songs = json.load(open(index, encoding="utf-8"))
    if args.only:
        want = set(int(x) for x in args.only.replace(",", " ").split())
        songs = [s for s in songs if s["entry"] in want]
        if not songs:
            sys.exit("--only matched no entry in %s" % index)
    cd = os.path.join(args.extract, "cd")
    pool = [] if args.no_bga else bm3install.generic_pool(cd)
    alive = {os.path.abspath(p) for p in pool}
    pool_tbl, schedules = ([], None)
    if args.schedules and not args.no_bga:
        pool_tbl, schedules = bm3install.load_schedules(args.schedules)

    staging = args.stage or os.path.join(args.out, ".bm3stage")
    os.makedirs(args.out, exist_ok=True)
    report = bmson2ez.Report()

    done = skipped_alt = missing = 0
    authored = generic = scheduled = 0
    for s in songs:
        title = s["title"] or ""
        if is_alternate(title):
            skipped_alt += 1
            continue
        folder = os.path.join(args.extract, "songs",
                              "%04d %s" % (s["entry"], safe_title(title)))
        if not os.path.isdir(folder):
            missing += 1
            continue
        key = bm3install.song_key(folder)
        stage_dir = os.path.join(staging, key)
        if os.path.isdir(stage_dir):
            shutil.rmtree(stage_dir)
        charts = stage(folder, stage_dir)
        if not charts:
            missing += 1
            continue

        if args.charts_only:
            if charts_only(stage_dir, args, report):
                done += 1
            else:
                missing += 1
            if not args.keep_stage:
                shutil.rmtree(stage_dir, ignore_errors=True)
            continue

        ns = types.SimpleNamespace(root=args.root, out=args.out, key=None,
                                   link=False, force=True, judge_scale=1.0)
        try:
            bmson2ez.convert_song(stage_dir, ns, report)
        except Exception as e:                          # keep going on one bad song
            report.warn("%s: %s" % (key, e))
            missing += 1
            continue

        pkg = os.path.join(args.out, key)
        set_category(os.path.join(pkg, "song.ini"), "BM3")

        if not args.no_bga and os.path.isdir(pkg):
            sched = schedules.get(s["entry"]) if schedules else None
            if sched and sched.get("changes"):
                # THE SAME ALIVE SET bm3install USES, so the two tools
                # resolve a schedule identically and re-installing an imported
                # bank changes nothing. It filters the RANDOM picks only: a
                # named scene is the song's own and has no alternative.
                chg = bm3install.resolve_schedule(cd, pool_tbl,
                                                  sched["changes"], key,
                                                  alive, args.copy_bga,
                                                  bm3install.bars_for(folder))
                if chg:
                    try:
                        line = bm3install.install_schedule(
                            pkg, chg, args.copy_bga)
                        ini = os.path.join(pkg, "song.ini")
                        bm3install.set_scenes(ini, line)
                        bm3install.set_scene(
                            ini, line.split(":", 1)[1].split(" ")[0])
                        scheduled += 1
                        done += 1
                        if done % 20 == 0:
                            print("  %d songs..." % done, flush=True)
                        if args.limit and done >= args.limit:
                            break
                        continue
                    except OSError as e:
                        report.warn("%s: bga: %s" % (key, e))
            idx, kind = None, ""
            rel = (s.get("bga") or "").lstrip("/\\")
            if rel:
                cand = os.path.join(cd, *rel.split("/"))
                if os.path.isfile(cand):
                    idx, kind = cand, "authored"
            if idx is None and pool:
                import hashlib
                h = int(hashlib.sha1(key.encode()).hexdigest()[:8], 16)
                idx, kind = pool[h % len(pool)], "generic"
            if idx:
                try:
                    for f in bm3install.scene_files(idx):
                        bm3install.place(f, os.path.join(pkg, os.path.basename(f)),
                                         args.copy_bga)
                    bm3install.set_scene(os.path.join(pkg, "song.ini"),
                                         os.path.basename(idx))
                    if kind == "authored":
                        authored += 1
                    else:
                        generic += 1
                except OSError as e:
                    report.warn("%s: bga: %s" % (key, e))

        done += 1
        if done % 20 == 0:
            print("  %d songs..." % done, flush=True)
        if args.limit and done >= args.limit:
            break

    if not args.keep_stage and os.path.isdir(staging):
        shutil.rmtree(staging, ignore_errors=True)

    print("\nimported %d songs into %s" % (done, args.out))
    print("  backgrounds: %d authored, %d generic, %d scheduled"
          % (authored, generic, scheduled))
    print("  alternates skipped: %d" % skipped_alt)
    if missing:
        print("  could not import: %d" % missing)
    if report.warnings:
        print("  %d warning(s); first few:" % len(report.warnings))
        for w in report.warnings[:10]:
            print("    - " + w)
    return 0


if __name__ == "__main__":
    sys.exit(main())
