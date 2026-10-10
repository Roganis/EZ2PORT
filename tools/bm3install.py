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
import glob
import hashlib
import json
import os
import re
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))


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



def load_schedules(path):
    """`bm3sched.py`'s output: the 123-entry pool with its selectors, and each
    song's list of measures at which the background is replaced."""
    with open(path, encoding="utf-8") as f:
        d = json.load(f)
    return d["pool"], {int(k): v for k, v in d["songs"].items()}


def resolve_schedule(cd, pool, changes, key, alive, copy_ok, bars=None):
    """Turn a song's schedule into concrete scenes.

    A change either NAMES a scene - a zero selector, with the path in the same
    record - or asks for a random one matching its selector. The arcade picks
    at random and marks it used so the same scene is not shown twice in one
    song; here the pick is a stable hash of the song key and the change's place
    in the list, so a song looks the same every time it is played and
    re-running the installer changes nothing.

    A scene that draws nothing is skipped rather than shown: the pool's own
    entries include reaction clips, and a black stretch mid-song is worse than
    holding the previous picture a little longer.
    """
    import bm3sched

    # TIMED BEFORE ANYTHING IS DROPPED: a change that resolves to nothing
    # below still took its measure event in the arcade (fire_times).
    times = fire_times([ch[0] for ch in changes], bars)
    out, used = [], set()
    for i, ch in enumerate(changes):
        measure, selector = ch[0], ch[1]
        named = ch[2] if len(ch) > 2 else None
        cand = []
        if named:
            cand = [named]
        else:
            cand = [pool[j]["path"] for j in bm3sched.eligible(pool, selector)]
        if not cand:
            continue
        h = int(hashlib.sha1(("%s/%d" % (key, i)).encode()).hexdigest()[:8], 16)
        pick = None
        for k in range(len(cand)):
            p = cand[(h + k) % len(cand)]
            full = os.path.join(cd, *p.split("/"))
            if not os.path.isfile(full):
                continue
            # THE ALIVE FILTER IS FOR THE POOL, NOT FOR A SONG'S OWN SCENE.
            # It exists so a random pick is never a background that draws
            # nothing; a NAMED change is the song's authored choice and there
            # is no alternative to fall back to, so vetoing it does not
            # substitute anything - it deletes the change. `The Least 100 sec`
            # names FINAL/V149_A..D, none of which is in the generic pool, and
            # with the veto applied its eleven changes came out as one.
            if alive and not named and os.path.abspath(full) not in alive:
                continue
            if p in used and len(cand) > len(used):
                continue                       # the arcade does not repeat one
            pick = (p, full)
            break
        if pick is None:
            continue
        used.add(pick[0])
        out.append((measure, pick[1], times[i]))
    return out


def bars_for(folder):
    """A song's bar START TIMES, or None if they cannot be read.

    From the first .bmson in the extract's song folder: every chart of one song
    shares its tempo map and its bar grid, so any of them will do."""
    try:
        import bmson2ez
    except ImportError:
        return None
    for f in sorted(glob.glob(os.path.join(folder, "*.bmson"))):
        try:
            with open(f, encoding="utf-8-sig") as fh:
                return bmson2ez.bar_line_seconds(json.load(fh))
        except (OSError, ValueError, KeyError):
            continue
    return None


def schedule_line(entries):
    """The `[Bga] Scenes` value for a resolved schedule.

    A change is written as `<seconds>s:<path>` when its time is known - from
    the song's bar lines, through fire_times - and as the bare
    `<measure>:<path>` when it is not. The port reads both, and the measure
    form is what every package written before 2026-09-15 carries: it made the
    reader divide the elapsed time by one bar of the header BPM, which is only
    the truth on a song whose tempo never moves.

    CONSECUTIVE CHANGES TO THE SAME SCENE ARE ONE CHANGE. The schedules repeat
    a path across neighbouring measures - `The Least 100 sec` names the same
    scene at measures 2, 10 and 19 - and once those are timed properly they
    fall half a second apart, where re-opening the scene means three full page
    loads that each take longer than the gap. The first one wins."""
    parts, last = [], None
    for measure, path, at in entries:
        if path == last:
            continue
        last = path
        parts.append("%.3fs:%s" % (at, path) if at is not None
                     else "%d:%s" % (measure, path))
    return " ".join(parts)


def bar_time(bars, i):
    """When the song's `i`-th measure event (0-based) happens.

    A SCHEDULE RUNS PAST THE LAST BAR LINE. The bmson stops listing bars where
    the chart stops, and several songs name a change a bar or two beyond that -
    a change that never happens, but one that still has to be written in the
    same unit as the rest or the reader has to guess which. The last spacing
    carries on."""
    if i < len(bars):
        return bars[i]
    if len(bars) < 2:
        return bars[-1]
    return bars[-1] + (i - (len(bars) - 1)) * (bars[-1] - bars[-2])


def fire_times(measures, bars):
    """When each change of a schedule happens, in seconds - None for all of
    them without a bar table.

    THE ARCADE'S OWN WALK, replayed (BM3-BGA.md 8.3). The first entry is the
    scene the song LOADS with (FUN_80079d24 consumes it before play), so it is
    up from the start whatever measure it names. After that a counter that
    starts at ZERO (`li r11,0; sth r11,0x3674` @0x8003b0a8) is bumped by every
    measure event of the chart and THEN compared (event 0xc @FUN_8007a700:
    `++count; if (head <= count) next()`), so a change at measure m lands on
    the m-th bar line, counting the first as one - not on bar line m, which
    is where this used to put it and is a whole bar late. And one event takes
    at most ONE change: two entries due on the same bar go one bar apart."""
    if not bars:
        return [None] * len(measures)
    out, count, ev = [], 0, 0
    for k, m in enumerate(measures):
        if k == 0:
            out.append(0.0)
            continue
        while True:
            at = bar_time(bars, ev)
            ev += 1
            count += 1
            if m <= count:
                out.append(at)
                break
    return out


def retime_line(line, measures, bars):
    """An installed `[Bga] Scenes` value with its scenes kept and its times
    replaced by fire_times - the scenes a re-resolve would pick depend on the
    pool and alive lists it was installed with, and the times do not.

    Each installed change is matched back to its schedule entry by the time
    the old rule gave it: bar line `m`, a line at 0 added when the chart had
    none. Returns (new line, number moved) or (None, 0) when a change cannot
    be matched, which leaves the package as it was."""
    old_bars = list(bars)
    if old_bars and old_bars[0] > 1e-9:
        old_bars.insert(0, 0.0)
    new = fire_times(measures, bars)
    parts, j, moved = [], 0, 0
    for tok in line.split():
        when, path = tok.split(":", 1)
        if not when.endswith("s"):
            return None, 0
        t = float(when[:-1])
        while j < len(measures) and abs(bar_time(old_bars, measures[j]) - t) > 0.002 \
                and not (j == 0 and t == 0.0):
            j += 1
        if j >= len(measures):
            return None, 0
        if abs(new[j] - t) > 0.0005:
            moved += 1
        parts.append("%.3fs:%s" % (new[j], path))
        j += 1
    return " ".join(parts), moved


def schedule_entries(changes):
    """`(measure, "bgaN/INDEX.IDX")` per change - one folder per DISTINCT scene,
    numbered in order of first appearance.

    Split out of `install_schedule` so the numbering can be reproduced without
    touching the package: it is a pure function of the resolved change list,
    which is itself deterministic, so re-deriving a schedule for an already
    installed song gives the same folders it was installed into."""
    folders, entries = {}, []
    for measure, idx, at in changes:
        if idx not in folders:
            folders[idx] = ("bga%d" % len(folders), idx)
        sub, src = folders[idx]
        entries.append((measure, "%s/%s" % (sub, os.path.basename(src)), at))
    return entries, folders


def install_schedule(pkg, changes, copy):
    """One folder per distinct scene, `bga0/`, `bga1/`, ... and the `[Bga]
    Scenes` line that names them. Returns the line, or "" when nothing was
    installed."""
    for old in sorted(os.listdir(pkg)):
        if old.startswith("bga") and os.path.isdir(os.path.join(pkg, old)):
            shutil.rmtree(os.path.join(pkg, old), ignore_errors=True)
    entries, folders = schedule_entries(changes)
    for sub, src in folders.values():
        os.makedirs(os.path.join(pkg, sub), exist_ok=True)
        for f in scene_files(src):
            place(f, os.path.join(pkg, sub, os.path.basename(f)), copy)
    return schedule_line(entries)


def set_scenes(ini_path, line):
    """Write `[Bga] Scenes = ...`, replacing any previous value."""
    lines = []
    if os.path.isfile(ini_path):
        with open(ini_path, "r", encoding="utf-8", errors="replace") as f:
            lines = f.read().splitlines()
    out, in_bga, done = [], False, False
    for ln in lines:
        t = ln.strip()
        if t.startswith("[") and t.endswith("]"):
            if in_bga and not done:
                out.append("Scenes = %s" % line)
                done = True
            in_bga = t.lower() == "[bga]"
        if in_bga and t.lower().replace(" ", "").startswith("scenes="):
            continue
        out.append(ln)
    if in_bga and not done:
        out.append("Scenes = %s" % line)
        done = True
    if not done:
        out.append("")
        out.append("[Bga]")
        out.append("Scenes = %s" % line)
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
    ap.add_argument("--schedules",
                    help="bm3sched.py's JSON. WITH IT A SONG GETS ITS WHOLE "
                         "SEQUENCE of backgrounds rather than one for the "
                         "duration, which is what the arcade does: 274 of the "
                         "312 song-table entries name measures at which the "
                         "scene is replaced, four to thirty-one times over "
                         "(../BM3-BGA.md 8.3)")
    ap.add_argument("--retime", action="store_true",
                    help="with --schedules: keep every installed scene and "
                         "only recompute WHEN each one comes in (fire_times) "
                         "- re-resolving would re-pick the random scenes from "
                         "whatever pool this run was given")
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

    schedules, pool_tbl = None, []
    if args.schedules:
        pool_tbl, schedules = load_schedules(args.schedules)
        print("schedules: %d songs, pool of %d" % (len(schedules), len(pool_tbl)))

    if args.retime:
        if not schedules:
            sys.exit("--retime needs --schedules")
        n = moved_total = failed = 0
        for s in songs:
            folder = "%04d %s" % (s["entry"], re.sub(r'[<>:"/\\|?*\x00-\x1f]', "_",
                                                     s["title"]).strip() or "untitled")
            ini = os.path.join(args.songs, song_key(folder), "song.ini")
            sched = schedules.get(s["entry"])
            if not os.path.isfile(ini) or not sched or not sched.get("changes"):
                continue
            line = None
            with open(ini, encoding="utf-8", errors="replace") as f:
                for ln in f:
                    if ln.strip().startswith("Scenes") and "=" in ln:
                        line = ln.split("=", 1)[1].strip()
            bars = bars_for(os.path.join(args.extract, "songs", folder))
            if not line or not bars:
                continue
            new, moved = retime_line(line, [c[0] for c in sched["changes"]], bars)
            if new is None:
                print("  !! %s: an installed change matches no schedule entry"
                      % song_key(folder))
                failed += 1
                continue
            set_scenes(ini, new)
            n += 1
            moved_total += moved
        print("retimed %d songs, %d changes moved, %d left alone"
              % (n, moved_total, failed))
        return

    authored = generic = missing = skipped = 0
    scheduled = changes_total = 0
    for s in songs:
        folder = "%04d %s" % (s["entry"], re.sub(r'[<>:"/\\|?*\x00-\x1f]', "_",
                                                 s["title"]).strip() or "untitled")
        key = song_key(folder)
        pkg = os.path.join(args.songs, key)
        if not os.path.isdir(pkg):
            skipped += 1
            continue

        sched = schedules.get(s["entry"]) if schedules else None
        if sched and sched.get("changes"):
            # bars_for wants the extract's SONG FOLDER, and `folder`
            # here is only its name - song_key never needed the path.
            chg = resolve_schedule(cd, pool_tbl, sched["changes"], key, alive,
                                   args.copy,
                                   bars_for(os.path.join(args.extract, "songs", folder)))
            if chg:
                try:
                    for old in os.listdir(pkg):   # the old single-scene layout
                        if old.lower().endswith(".gcz") or (
                                old.upper().startswith("INDEX") and
                                old.upper().endswith(".IDX")):
                            os.remove(os.path.join(pkg, old))
                    line = install_schedule(pkg, chg, args.copy)
                    ini = os.path.join(pkg, "song.ini")
                    set_scenes(ini, line)
                    set_scene(ini, line.split(":", 1)[1].split(" ")[0])
                except OSError as e:
                    print("  !! %s: %s" % (key, e))
                    missing += 1
                    continue
                scheduled += 1
                changes_total += len(chg)
                if args.limit and authored + generic + scheduled >= args.limit:
                    break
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
    if scheduled:
        print("songs with a schedule: %d (%d changes, %.1f a song)"
              % (scheduled, changes_total, changes_total / float(scheduled)))
    if skipped:
        print("packages not found (convert them first): %d" % skipped)
    if missing:
        print("no scene available: %d" % missing)


if __name__ == "__main__":
    main()
