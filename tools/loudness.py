#!/usr/bin/env python3
"""Measure how loud every chart and preview is - the game's and the user songs'.

  loudness.py --root <EZ2AC root> --exe <unpacked exe> [--songs DIR] [-j N]
              [--out FILE] [--only key,key] [--report-only]

WHAT IT IS FOR. The banks the port imports were mastered for other engines:
the DJM previews sit ~7.5 dB under the game's own, and the game itself spans
20 dB and more from song to song. The port levels them by a GAIN it works out
at playback (target minus measured), so nothing on disk is ever rewritten -
this tool only measures, and what it writes is a list of numbers. Delete
`loudness.ini` and every song plays exactly as shipped.

WHAT IS MEASURED. Every chart as the game mixes it (`ez2render --loudness`:
the same voice model the player uses, every note played, the raw sum before
the master volume and the output knee - so the figure does not depend on the
Volume setting) and every preview file (`ez2render --ssf`), in integrated
loudness (BS.1770 / EBU R128, LUFS - ez2/loudness.h) with the sample peak.

PER CHART, NOT PER SONG. A shipped song folder holds more than one piece of
music: `10anti/5radiomix1p-10anti-rd1.ez` is a remix with its own
keysounds, `7streetmix1p-10antidot-shd.ez` another song again. So a chart is
measured and stored on its own, under the path the port asks for it by.

THE FILE, `<songs root>/loudness.ini` (beside categories.ini):

    [Reference]  Play = <LUFS>  Preview = <LUFS>   the game's own medians
    [Preview]    <key> = <LUFS> <peak dBFS>
    [Play]       <key>/<chart>.ez = <LUFS> <peak dBFS>

Keys and file names are lower case. A user package of the same key as a
shipped song replaces it, as it does in the game, so only the package is
measured. The Reference lines are what "sound like the game" means: the port
levels a song to them unless its settings name another target.

Results are cached by file size and time (~/.cache/ez2port/loudness.json), so
a run after importing songs measures only what is new. The game's data is the
user's: nothing this reads or writes belongs in the repository.
"""
import argparse, concurrent.futures as cf, json, os, re, statistics, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
SILENT = -200.0


def ci_child(directory, name):
    """A child of `directory` matching `name` case-insensitively, or None."""
    try:
        for n in os.listdir(directory):
            if n.lower() == name.lower():
                return os.path.join(directory, n)
    except OSError:
        pass
    return None


def read_ini(path):
    """{section: {key: value}} with lower-cased section and key names; ';'
    comments. song.ini is written by our own importers, so this is enough."""
    out, sec = {}, None
    try:
        lines = open(path, encoding="utf-8", errors="replace").read().splitlines()
    except OSError:
        return out
    for line in lines:
        line = line.split(";", 1)[0].strip()
        if not line:
            continue
        m = re.match(r"\[(.+)\]$", line)
        if m:
            sec = out.setdefault(m.group(1).strip().lower(), {})
        elif "=" in line and sec is not None:
            k, v = line.split("=", 1)
            sec[k.strip().lower()] = v.strip()
    return out


def charts_in(folder):
    try:
        return sorted(os.path.join(folder, n) for n in os.listdir(folder)
                      if n.lower().endswith(".ez"))
    except OSError:
        return []


def collect(root, songs, only):
    """The jobs: (kind, store key, path, bank). kind is 'play' or 'preview'."""
    jobs, user_keys = [], set()

    # the user packages first: they win over a shipped song of the same key
    if songs and os.path.isdir(songs):
        for name in sorted(os.listdir(songs)):
            d = os.path.join(songs, name)
            ini = os.path.join(d, "song.ini")
            if not os.path.isfile(ini):
                continue
            key = name.lower()
            user_keys.add(key)
            if only and key not in only:
                continue
            si = read_ini(ini)
            bank = si.get("song", {}).get("category", "") or "CUSTOM"
            for c in charts_in(d):
                jobs.append(("play", key + "/" + os.path.basename(c).lower(), c, bank))
            prev = si.get("assets", {}).get("preview", "")
            p = ci_child(d, prev) if prev else None
            if p:
                jobs.append(("preview", key, p, bank))

    if root:
        snd = ci_child(root, "sound")
        prevdir = ci_child(ci_child(root, "system") or "", "preview")
        for name in sorted(os.listdir(snd)) if snd else []:
            key = name.lower()
            if key in user_keys or (only and key not in only):
                continue
            for c in charts_in(os.path.join(snd, name)):
                jobs.append(("play", key + "/" + os.path.basename(c).lower(), c, "EZ2"))
        for name in sorted(os.listdir(prevdir)) if prevdir else []:
            stem, ext = os.path.splitext(name)
            key = stem.lower()
            if ext.lower() != ".ssf" or key in user_keys or (only and key not in only):
                continue
            jobs.append(("preview", key, os.path.join(prevdir, name), "EZ2"))
    return jobs


def stamp(path):
    st = os.stat(path)
    return [st.st_size, st.st_mtime_ns]


def measure(render, exe, kind, path):
    """[LUFS, peak dB, seconds, notes, unmapped, missing], or None."""
    cmd = [render, "--ssf", path] if kind == "preview" else \
          [render, "--exe", exe, path, "--loudness"]
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=600)
    except (OSError, subprocess.TimeoutExpired):
        return None
    for line in r.stdout.splitlines():
        f = line.split("\t")
        if f[0] == "loudness" and len(f) >= 7:     # an 8th, the range, is not stored
            return [float(f[1]), float(f[2]), float(f[3]), int(f[4]), int(f[5]), int(f[6])]
    return None


def pct(vals, p):
    vals = sorted(vals)
    return vals[min(len(vals) - 1, int(p / 100.0 * len(vals)))]


def summary(results, ref_play, ref_prev):
    banks = {}
    for (kind, key, path, bank), m in results:
        if m and m[0] > SILENT:
            banks.setdefault(bank, {}).setdefault(kind, []).append(m[0])
    print("\n%-8s %-8s %5s  %7s %7s %7s  %6s  %s" %
          ("bank", "what", "n", "p10", "median", "p90", "spread", "to reach the game"))
    for bank in sorted(banks, key=lambda b: (b != "EZ2", b)):
        for kind, ref in (("play", ref_play), ("preview", ref_prev)):
            v = banks[bank].get(kind)
            if not v:
                continue
            med = statistics.median(v)
            print("%-8s %-8s %5d  %7.1f %7.1f %7.1f  %6.1f  %+.1f dB" %
                  (bank, kind, len(v), pct(v, 10), med, pct(v, 90),
                   max(v) - min(v), ref - med))


def write_ini(path, results, ref_play, ref_prev):
    play, prev = {}, {}
    for (kind, key, _path, _bank), m in results:
        if m and m[0] > SILENT:
            (play if kind == "play" else prev)[key] = m
    with open(path + ".tmp", "w", encoding="utf-8") as f:
        f.write("; Written by tools/loudness.py - MEASURED, not chosen: integrated\n"
                "; loudness (BS.1770, LUFS) and sample peak (dBFS) of each chart as the\n"
                "; game mixes it and of each preview. The port levels a song toward\n"
                "; [Reference] (the game's own medians) by a gain it works out at\n"
                "; playback; nothing on disk is changed. Delete this file to hear every\n"
                "; song as shipped, run the tool again after importing songs.\n\n")
        f.write("[Reference]\nPlay = %.2f\nPreview = %.2f\n\n" % (ref_play, ref_prev))
        f.write("[Preview]\n")
        for k in sorted(prev):
            f.write("%s = %.2f %.2f\n" % (k, prev[k][0], prev[k][1]))
        f.write("\n[Play]\n")
        for k in sorted(play):
            f.write("%s = %.2f %.2f\n" % (k, play[k][0], play[k][1]))
    os.replace(path + ".tmp", path)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--root", default=os.environ.get("EZ2_ROOT"),
                    help="the EZ2AC game root (default $EZ2_ROOT)")
    ap.add_argument("--exe", default=os.environ.get("EZ2_EXE"),
                    help="your unpacked EZ2AC executable (default $EZ2_EXE, "
                         "else EZ2AC_Unpacked.exe in the root)")
    ap.add_argument("--songs", default=os.path.expanduser("~/.config/ez2port/songs"),
                    help="the user-songs root (default ~/.config/ez2port/songs)")
    ap.add_argument("--render", default=os.path.join(HERE, "..", "build", "ez2render"),
                    help="the ez2render binary (default build/ez2render)")
    ap.add_argument("--out", help="the file to write (default <songs>/loudness.ini)")
    ap.add_argument("--cache", default=os.path.expanduser("~/.cache/ez2port/loudness.json"))
    ap.add_argument("--only", help="comma-separated song keys")
    ap.add_argument("-j", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--report-only", action="store_true",
                    help="measure and print the summary, write no loudness.ini")
    a = ap.parse_args()

    if a.root and not a.exe:
        a.exe = ci_child(a.root, "EZ2AC_Unpacked.exe")
    if a.root and not (a.exe and os.path.isfile(a.exe)):
        sys.exit("loudness.py: the game's charts are ciphered - give --exe "
                 "(your unpacked EZ2AC executable)")
    if not os.access(a.render, os.X_OK):
        sys.exit("loudness.py: no ez2render at %s - build it, or give --render" % a.render)
    only = set(k.strip().lower() for k in a.only.split(",")) if a.only else None
    if only and not a.report_only and not a.out:
        sys.exit("loudness.py: --only measures part of the library; give --out or "
                 "--report-only rather than replace loudness.ini with that part")

    jobs = collect(a.root, a.songs, only)
    if not jobs:
        sys.exit("loudness.py: nothing to measure (no --root, and no packages in %s)" % a.songs)

    try:
        cache = json.load(open(a.cache))
    except (OSError, ValueError):
        cache = {}
    todo, results = [], {}
    for j in jobs:
        hit = cache.get(j[2])
        if hit and hit[:2] == stamp(j[2]):
            results[j] = hit[2:]
        else:
            todo.append(j)
    print("loudness.py: %d files, %d cached, %d to measure" %
          (len(jobs), len(jobs) - len(todo), len(todo)))

    t0, done, failed = time.time(), 0, []
    with cf.ThreadPoolExecutor(max_workers=max(1, a.j)) as pool:
        futs = {pool.submit(measure, a.render, a.exe, j[0], j[2]): j for j in todo}
        for fut in cf.as_completed(futs):
            j, m = futs[fut], fut.result()
            done += 1
            if m is None:
                failed.append(j[2])
            else:
                results[j] = m
                cache[j[2]] = stamp(j[2]) + m
            if done % 200 == 0 or done == len(todo):
                print("  %d/%d  %.0f s" % (done, len(todo), time.time() - t0), flush=True)
                os.makedirs(os.path.dirname(a.cache), exist_ok=True)
                json.dump(cache, open(a.cache, "w"))

    ordered = [(j, results.get(j)) for j in jobs]
    game = {"play": [], "preview": []}
    for (kind, _k, _p, bank), m in ordered:
        if bank == "EZ2" and m and m[0] > SILENT:
            game[kind].append(m[0])
    ref_play = statistics.median(game["play"]) if game["play"] else -6.0
    ref_prev = statistics.median(game["preview"]) if game["preview"] else -6.0
    if not game["play"]:
        print("loudness.py: no game charts measured - [Reference] falls back to -6 LUFS")

    summary(ordered, ref_play, ref_prev)
    # A note with no sample is silent in the game too, so it is measured
    # right; the shipped library has a few in 2,400 charts (median 0.1 % of
    # their notes). Only a chart missing a real share of its sound is worth
    # a line - or one whose sample FILES are absent, which the game would
    # have played.
    incomplete = [j[2] for j, m in ordered
                  if m and j[0] == "play" and m[0] > SILENT and
                  (m[5] or m[4] > 0.05 * (m[3] + m[4]))]
    silent = [j[2] for j, m in ordered if m and m[0] <= SILENT]
    if failed:
        print("\n%d files would not measure:" % len(failed))
        for p in failed[:20]:
            print("  " + p)
    if silent:
        print("\n%d files are silent (left out):" % len(silent))
        for p in silent[:20]:
            print("  " + p)
    if incomplete:
        print("\n%d charts measured without part of their sound (sample files missing, "
              "or over 5%% of notes with no sample) - their figure is low:" % len(incomplete))
        for p in incomplete[:20]:
            print("  " + p)
    if not a.report_only:
        out = a.out or os.path.join(a.songs, "loudness.ini")
        write_ini(out, ordered, ref_play, ref_prev)
        print("\nwrote %s" % out)


if __name__ == "__main__":
    main()
