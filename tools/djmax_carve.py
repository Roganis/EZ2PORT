#!/usr/bin/env python3
"""djmax_carve - build port packages from DJMAX Online charts carved from memory.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE and ../DJMAX.md (route 2).

DJMAX Online serves most charts from the server, so the paks carry only a
handful of `.pt` files (DJMAX.md section 4). But when a song is loaded in the
running client its COMPLETE chart is in memory as PTFF - player notes and the
BGM/keysound tracks both - so it can be carved with no wire-block decryption.
This driver turns a memory dump into a finished DJM package:

    1. carve every distinct PTFF chart out of the dump;
    2. identify each one's song by matching its keysound sample names against
       the key-free pak inventory (scratchpad/djmax_inventory.tsv);
    3. detect its mode from lane usage (scratch/pedal used -> StreetMix, else
       5KeyMix) and place it at the difficulty you name (--diff);
    4. accumulate it beside any charts carved before for that song, and rebuild
       the package with djmax2ez's own writers - audio from the song's pak,
       title/level from the English DiscStock.csv, disc art from system.pak.

So the workflow is: play a difficulty on GrooveServer, run this with `--diff`,
repeat for the other difficulties. Each run adds a tier; the package grows.

The chart in memory has no difficulty label (that lived in the network packet),
which is why --diff is how you say which one you just played. Without it the
driver stores the carve and assigns tiers by note density across what it has.

    djmax_carve.py --out <songs dir> --inventory <djmax_inventory.tsv>
        --paks <dir of .pak> --root <EZ2AC root> --system <unpacked system.pak>
        --csv <English DiscStock.csv> [--diff EZ|NM|HD|SC]
        ( --dump <file> | --dump-with "<cmd that writes {out}>" )

Deps: Python 3.8+, ffmpeg, Pillow (via djmax2ez). The dump is made by a
read-only process copier (see DJMAX.md); pass it with --dump, or a command that
produces one with --dump-with (e.g. a wrapped memdump.exe under Wine).
"""
import argparse
import glob
import hashlib
import os
import shutil
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import djmax2ez as dj   # noqa: E402
import bmson2ez as b    # noqa: E402


# ---- carve PTFF charts out of a memory dump ------------------------------------

def carve_charts(dump):
    """Every plausible, distinct PTFF chart in `dump`, as (pt_bytes, header,
    instruments, tracks). Dedup by content - the client keeps 2-3 copies."""
    out = []
    seen = set()
    off = dump.find(b"PTFF")
    while off != -1:
        pt = _carve_one(dump, off)
        if pt is not None:
            h = hashlib.sha1(pt).hexdigest()
            if h not in seen:
                seen.add(h)
                try:
                    tmp = tempfile.NamedTemporaryFile(suffix=".pt", delete=False)
                    tmp.write(pt)
                    tmp.close()
                    hdr, ins, tracks = dj.parse_pt(tmp.name)
                    os.unlink(tmp.name)
                    out.append((pt, hdr, ins, tracks))
                except (ValueError, OSError):
                    pass
        off = dump.find(b"PTFF", off + 4)
    return out


def _carve_one(dump, off):
    """The bytes of the PTFF chart at `off`, or None if it does not parse."""
    if off + 0x18 > len(dump) or dump[off + 4] != 0:
        return None
    tpm = struct.unpack_from("<H", dump, off + 6)[0]
    ntr = struct.unpack_from("<H", dump, off + 0x0c)[0]
    nins = struct.unpack_from("<H", dump, off + 0x16)[0]
    if tpm != 192 or not (1 <= ntr <= 128) or not (1 <= nins <= 4096):
        return None
    p = off + 0x18 + nins * 0x42
    for _ in range(ntr):
        if p + 0x4e > len(dump) or dump[p:p + 4] != b"EZTR":
            return None
        nb = struct.unpack_from("<I", dump, p + 0x4a)[0]
        p += 0x4e + nb
        if p > len(dump):
            return None
    return bytes(dump[off:p])


# ---- identify the song from its keysound samples -------------------------------

def load_inventory(path):
    """{song key: (pak filename, set of SND .ogg basenames)} from the key-free
    inventory. The pak's own name is the key; its SND folder holds the audio."""
    paks = {}
    with open(path, "r", encoding="latin-1") as f:
        for line in f:
            cols = line.rstrip("\n").split("\t")
            if len(cols) < 2:
                continue
            pak, ipath = cols[0], cols[1]
            parts = ipath.split("\\")
            if len(parts) >= 4 and parts[0].lower() == "song" \
                    and parts[2].lower() == "snd" and parts[-1].lower().endswith(".ogg"):
                key = parts[1]
                entry = paks.setdefault(pak, [key, set()])
                entry[1].add(parts[-1].lower())
    return {v[0]: (pak, v[1]) for pak, v in paks.items()}


def identify(instruments, inv):
    """The song key whose SND set contains every one of `instruments`, or None.
    Ties break on the smallest superset (the exact song, not a remaster with
    extra files)."""
    want = set(v.lower() for v in instruments.values() if v)
    if not want:
        return None
    best = None
    for key, (pak, snd) in inv.items():
        if want <= snd:
            if best is None or len(snd) < best[2]:
                best = (key, pak, len(snd))
    return best[:2] if best else None


# ---- mode from lane usage ------------------------------------------------------

def detect_mode(tracks):
    """(mode_name, gds folder) from which lanes a carved (name-less) chart uses:
    the scratch (track 10) or pedal (track 11) carrying notes means the 7-input
    StreetMix layout; only keys means 5KeyMix. Both share the same slots, so a
    5-key chart simply leaves scratch/pedal empty."""
    def has_notes(ti):
        if ti >= len(tracks):
            return False
        return any(r["type"] == 1 for r in tracks[ti][1])
    if has_notes(10) or has_notes(11):
        return "StreetMix", "streetmix"
    return "5KeyMix", "5keymix"


# ---- the package ---------------------------------------------------------------

def unpack_pak(pak_path, workdir, report):
    """Extract a pak's song folder under workdir (once). Returns the song dir.
    The extractor reads its keys from ./keyFiles, so XIP_KEYS (a dir holding
    key1a_ch.bin / key1b_ch.bin) is copied into the workdir first."""
    name = os.path.basename(pak_path)
    of = os.path.join(workdir, "outFiles", name, "song")

    def found():
        subs = [d for d in glob.glob(os.path.join(of, "*")) if os.path.isdir(d)]
        return subs[0] if subs else None

    if found():
        return found()
    extractor = os.environ.get("XIP_EXTRACTOR")
    if not extractor:
        report.warn("set XIP_EXTRACTOR to the Xip-Pak-Extractor dir to auto-unpack")
        return None
    keys = os.environ.get("XIP_KEYS")
    kd = os.path.join(workdir, "keyFiles")
    if keys and not os.path.isdir(kd):
        os.makedirs(kd, exist_ok=True)
        for bn in glob.glob(os.path.join(keys, "*.bin")):
            shutil.copy2(bn, kd)
    env = dict(os.environ)
    env["PYTHONPATH"] = extractor + os.pathsep + env.get("PYTHONPATH", "")
    script = ("import sys,os,pathlib,extractor;"
              "os.makedirs('./outFiles/'+pathlib.Path(sys.argv[1]).name,exist_ok=True);"
              "extractor.extract_(sys.argv[1],chineseVersion=True)")
    try:
        subprocess.run([sys.executable, "-c", script, pak_path],
                       cwd=workdir, env=env, check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    except (OSError, subprocess.CalledProcessError) as e:
        report.warn("unpack failed for %s: %s (is XIP_KEYS set to the keyFiles dir?)"
                    % (name, e))
        return None
    return found()


def build_package(key, song_dir, srcs, args, report):
    """Rebuild <out>/<key> from the accumulated carves in `srcs` (tier -> .pt),
    using djmax2ez's writers. `song_dir` is the unpacked pak's song folder."""
    snd = b.find_ci(song_dir, "SND")
    if not snd:
        report.warn("%s: unpacked pak has no SND" % key)
        return
    out_dir = os.path.join(args.out, key)
    os.makedirs(out_dir, exist_ok=True)
    for f in glob.glob(os.path.join(out_dir, "*.ez")) + \
            glob.glob(os.path.join(out_dir, "*.ezi")) + \
            glob.glob(os.path.join(out_dir, "*.ini")) + \
            glob.glob(os.path.join(out_dir, "*.ssf")):
        if os.path.basename(f) != "song.ini":
            os.remove(f)

    csv_rows, _ = dj.load_csv(args.csv)
    row = dj.csv_row_for(csv_rows, key, key)
    tag = (row.get("Tag").strip() if row else "") or key
    title = (row.get("Title").strip().replace("_", " ") if row else key) or key
    artist = (row.get("Artist") or row.get("Composer") or "").strip().replace("_", " ") if row else ""
    genre = (row.get("Genre") or "").strip() if row else ""
    lvlmap = {}
    if row:
        for ck in ("DiscLevel_EZ_NM_HD_MX_SC", "UserLevel_EZ_NM_HD_MX_SC"):
            v = row.get(ck)
            if v and v.count("_") >= 4:
                lvlmap = dict(zip(("EZ", "NM", "HD", "MX", "SC"), v.split("_")))
                break
    # port tier -> the DJMAX difficulty that feeds it (for the level lookup)
    tier_diff = {v: k for k, v in dj.DIFF_TO_TIER.items()}

    bank = b.AudioBank(snd, out_dir, report)
    charts = []
    for tier, (mode_name, folder, pt_path) in sorted(srcs.items()):
        try:
            c = dj.convert_chart(pt_path, tier, args.root, folder, key, out_dir, bank, report)
        except (ValueError, SystemExit) as e:
            report.warn("%s %s: %s" % (key, tier, e))
            continue
        lvl = 0
        try:
            lvl = int(lvlmap.get(tier_diff.get(tier, ""), "0"))
        except ValueError:
            lvl = 0
        c["mode"] = mode_name
        c["level"] = lvl
        ini = os.path.join(out_dir, c["stem"] + ".ini")
        if lvl and os.path.exists(ini):
            open(ini, "w").write(open(ini).read().replace("Level = 0", "Level = %d" % lvl, 1))
        charts.append(c)
    if not charts:
        return
    made = dj.make_art(song_dir, args.system, key, tag, title, out_dir, report)
    with open(os.path.join(out_dir, "song.ini"), "w", encoding="utf-8") as f:
        f.write("[Song]\nKey = %s\nTitle = %s\nArtist = %s\nGenre = %s\n"
                "Source = %s\nCategory = DJM\nConverter = djmax_carve 1\n\n"
                % (key, title, artist, genre, key))
        f.write("[Charts]\n")
        for c in charts:
            f.write("%s.%s = %d ; %s.ez\n" % (c["mode"], c["tier"], c["level"], c["stem"]))
        f.write("\n[Assets]\n")
        for kk, v in made.items():
            f.write("%s = %s\n" % (kk, v))
    report.say("  %s: %d chart(s) [%s], %d .ssf" % (
        key, len(charts), ", ".join("%s.%s" % (c["mode"], c["tier"]) for c in charts),
        len([e for e in os.listdir(out_dir) if e.endswith(".ssf")])))


# ---- accumulation store --------------------------------------------------------

def store_dir(args, key):
    return os.path.join(args.out, "_carved", key)


def save_carve(args, key, tier, mode_name, folder, pt_bytes):
    """Persist a carved chart under _carved/<key>/<tier>.pt, and record its
    mode. Returns the map of tier -> (mode, folder, path) for the song."""
    d = store_dir(args, key)
    os.makedirs(d, exist_ok=True)
    open(os.path.join(d, tier + ".pt"), "wb").write(pt_bytes)
    open(os.path.join(d, tier + ".mode"), "w").write("%s\t%s" % (mode_name, folder))
    return load_srcs(args, key)


def load_srcs(args, key):
    d = store_dir(args, key)
    srcs = {}
    for pt in glob.glob(os.path.join(d, "*.pt")):
        tier = os.path.splitext(os.path.basename(pt))[0]
        mf = os.path.splitext(pt)[0] + ".mode"
        mode_name, folder = "5KeyMix", "5keymix"
        if os.path.exists(mf):
            mode_name, folder = open(mf).read().split("\t")
        srcs[tier] = (mode_name, folder, pt)
    return srcs


# Fallback tier order when --diff is not given: carves fill NM, HD, SHD, EX in
# the order they are collected (the user is expected to play easy->hard).
DENSITY_TIERS = ["NM", "HD", "SHD", "EX"]


# ---- driver --------------------------------------------------------------------

def make_dump(args, report):
    if args.dump:
        return open(args.dump, "rb").read()
    if args.dump_with:
        tmp = tempfile.NamedTemporaryFile(suffix=".bin", delete=False)
        tmp.close()
        cmd = args.dump_with.replace("{out}", tmp.name)
        subprocess.run(cmd, shell=True, check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        data = open(tmp.name, "rb").read()
        os.unlink(tmp.name)
        return data
    raise SystemExit("give --dump FILE or --dump-with CMD")


def run_keysend(args, keys, report):
    """Send a key macro to the client via the --keysend command template
    (`{keys}` is replaced by the space-separated tokens)."""
    if not args.keysend or not keys:
        return
    cmd = args.keysend.replace("{keys}", keys)
    try:
        subprocess.run(cmd, shell=True, check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    except subprocess.CalledProcessError as e:
        report.warn("keysend failed: %s" % e)


def run_peek(args, save_path, report):
    """Run the fast memory scan (--peek template, `{save}` -> save_path) and
    return the loaded chart's signature (bpm, ins, players, size) or None. peek
    writes the chart's bytes to save_path when it finds one."""
    if not args.peek:
        return None
    cmd = args.peek.replace("{save}", save_path)
    try:
        out = subprocess.run(cmd, shell=True, check=False, stdout=subprocess.PIPE,
                             stderr=subprocess.DEVNULL).stdout
    except OSError as e:
        report.warn("peek failed: %s" % e)
        return None
    for line in out.decode("latin-1", "replace").splitlines():
        if line.startswith("BEST ") and " none" not in line:
            f = line.split()
            if len(f) >= 5:
                try:
                    return (float(f[1]), int(f[2]), int(f[3]), int(f[4]))
                except ValueError:
                    return None
    return None


def ingest(charts, inv, args, report, seen, build=True):
    """Identify and accumulate `charts` - an iterable of (pt, header, ins,
    tracks). Saving a carve is instant; building the package (ffmpeg on the
    keysounds) is not, so `build=False` saves the raw carve only and leaves the
    package for a later build_all - which keeps the game-driving loop fast.
    Returns (new charts added, set of song keys the charts belong to)."""
    added = 0
    per_song = {}
    songs = set()
    for pt, hdr, ins, tracks in charts:
        ident = identify(ins, inv)
        if ident:
            songs.add(ident[0])
        h = hashlib.sha1(pt).hexdigest()
        if h in seen:
            continue
        seen.add(h)
        if not ident:
            report.warn("a carved chart (%.0f BPM, %d samples) matched no song"
                        % (hdr["tempo"], len(ins)))
            continue
        per_song.setdefault(ident[0], []).append((pt, hdr, ins, tracks, ident[1]))
    for key, items in per_song.items():
        for pt, hdr, ins, tracks, _ in items:
            mode_name, folder = detect_mode(tracks)
            tier = dj.DIFF_TO_TIER[args.diff] if args.diff \
                else DENSITY_TIERS[min(len(load_srcs(args, key)), 3)]
            save_carve(args, key, tier, mode_name, folder, pt)
            added += 1
        if build:
            build_one(key, inv, args, report)
    return added, songs


def build_one(key, inv, args, report):
    """Convert a song's accumulated carves into its package (unpack the pak for
    audio, run djmax2ez's writers). Slow (ffmpeg); call after the driving loop."""
    srcs = load_srcs(args, key)
    if not srcs:
        return
    pak = inv[key][0] if key in inv else key + ".pak"
    pak_path = b.find_ci(args.paks, pak) or os.path.join(args.paks, pak)
    if not os.path.exists(pak_path):
        report.warn("%s: pak %s not found under %s" % (key, pak, args.paks))
        return
    song_dir = unpack_pak(pak_path, args.workdir, report)
    if song_dir:
        build_package(key, song_dir, srcs, args, report)


def build_all(inv, args, report):
    """Build every song that has accumulated carves under <out>/_carved."""
    base = os.path.join(args.out, "_carved")
    if not os.path.isdir(base):
        return
    keys = sorted(d for d in os.listdir(base)
                  if os.path.isdir(os.path.join(base, d)))
    report.say("building %d package(s)..." % len(keys))
    for key in keys:
        build_one(key, inv, args, report)


def process_dump(dump, inv, args, report, seen, build=True):
    """Carve every distinct PTFF from a full memory dump, then ingest them."""
    return ingest(carve_charts(dump), inv, args, report, seen, build)


def process_pt_bytes(pt, inv, args, report, seen, build=True):
    """Ingest a single already-carved chart (from peek --save)."""
    try:
        tmp = tempfile.NamedTemporaryFile(suffix=".pt", delete=False)
        tmp.write(pt)
        tmp.close()
        hdr, ins, tracks = dj.parse_pt(tmp.name)
        os.unlink(tmp.name)
    except (ValueError, OSError) as e:
        report.warn("carved chart did not parse: %s" % e)
        return 0, set()
    return ingest([(pt, hdr, ins, tracks)], inv, args, report, seen, build)


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split("\n\n")[0],
        formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", required=True, help="the songs directory (packages go here)")
    ap.add_argument("--inventory", required=True, help="djmax_inventory.tsv (key-free pak listing)")
    ap.add_argument("--paks", required=True, help="directory holding the song .pak files (for audio)")
    ap.add_argument("--root", required=True, help="the EZ2AC game root (for the .gds)")
    ap.add_argument("--system", help="unpacked system.pak (for System/Disc art)")
    ap.add_argument("--csv", help="English Song/DiscStock.csv (title, level)")
    ap.add_argument("--diff", choices=["EZ", "NM", "HD", "SC"],
                    help="which difficulty the carved chart is (MX is not accepted)")
    ap.add_argument("--dump", help="an existing memory dump file (single-shot)")
    ap.add_argument("--dump-with", help="shell command that writes a dump to {out} "
                    "(used by --loop and --batch)")
    ap.add_argument("--workdir", help="where to unpack paks (default: <out>/_paks)")
    # loop mode: dump repeatedly, harvest whatever is loaded
    ap.add_argument("--loop", action="store_true",
                    help="dump every --interval s and carve any NEW chart, until "
                    "--iterations or Ctrl-C; you drive the game (or an attract mode)")
    ap.add_argument("--interval", type=float, default=6.0, help="--loop dump interval (s)")
    # batch mode: drive the wheel with keysend and harvest each song
    ap.add_argument("--batch", action="store_true",
                    help="drive the client through the wheel with --keysend, dumping "
                    "each song (menu keys are client-specific - configure below)")
    ap.add_argument("--keysend", help="command template to send keys; {keys} is the "
                    "token list, e.g. 'wine keysend.exe {keys}'")
    ap.add_argument("--next", default="Down Return",
                    help="--batch keys to move to the next song and start it")
    ap.add_argument("--back", default="Escape Escape",
                    help="--batch keys to return to the song wheel after a dump")
    ap.add_argument("--settle", type=float, default=3.0,
                    help="--batch seconds after --next before --back: the chart "
                    "decodes in this window and --back (Escape) must land inside "
                    "it, before the song starts (a gameover otherwise)")
    ap.add_argument("--post-back", type=float, default=0.4,
                    help="--batch seconds after --back before the dump (the chart "
                    "persists in memory after returning to the wheel)")
    ap.add_argument("--retries", type=int, default=2,
                    help="--batch: extra --next nudges when the song did not change "
                    "(a dropped wheel notch), before giving up on that step")
    ap.add_argument("--peek", help="fast memory-scan command; {save} is where it "
                    "writes the loaded chart. With it, --batch POLLS for the chart "
                    "to decode (adapting to load time) instead of a fixed --settle, "
                    "and reads the chart from peek rather than a full --dump-with")
    ap.add_argument("--poll", type=float, default=0.4,
                    help="--peek poll interval while a song loads (s)")
    ap.add_argument("--pre-back", type=float, default=3.0,
                    help="--peek: wait this long AFTER the chart is detected before "
                    "pressing --back - peek sees the chart the moment it is written, "
                    "a few seconds before the game is ready for a clean Escape "
                    "(measured ~3s; too early gives a gameover just as too late does)")
    ap.add_argument("--load-timeout", type=float, default=8.0,
                    help="--peek: give up waiting for a song to load after this (s)")
    ap.add_argument("--iterations", type=int, default=0,
                    help="how many songs to step (--batch) or dumps to take (--loop); "
                    "0 = until Ctrl-C")
    args = ap.parse_args()
    args.workdir = args.workdir or os.path.join(args.out, "_paks")
    os.makedirs(args.workdir, exist_ok=True)
    report = b.Report()
    inv = load_inventory(args.inventory)
    report.say("inventory: %d songs" % len(inv))
    seen = set()

    try:
        if args.batch:
            if not args.keysend:
                raise SystemExit("--batch needs --keysend")
            if not args.peek and not args.dump_with:
                raise SystemExit("--batch needs --peek (fast, recommended) or --dump-with")
            import time
            save_pt = os.path.join(args.workdir, "_peek.pt")

            def one_step():
                # move to the next song and start its load
                before = run_peek(args, save_pt, report) if args.peek else None
                run_keysend(args, args.next, report)
                if args.peek:
                    # Poll until the loaded chart STABILISES (two identical reads),
                    # which handles slow BGA loads without a fixed guess, and lets
                    # a missed wheel notch (chart never changes from `before`) be
                    # caught quickly instead of waiting the whole timeout.
                    deadline = time.time() + args.load_timeout
                    settled = prev = None
                    stable = 0
                    while time.time() < deadline:
                        time.sleep(args.poll)
                        cur = run_peek(args, save_pt, report)
                        if not cur or cur[2] == 0 or cur == before:
                            continue           # old song still there (loading, or
                            #                    the wheel notch was missed)
                        stable = stable + 1 if cur == prev else 0
                        prev = cur
                        if stable >= 1:        # a NEW chart, settled
                            settled = cur
                            break
                    # a song loaded either way (F12 is reliable); escape it inside
                    # its load window (a beat after it is ready), fast return
                    time.sleep(args.pre_back)
                    run_keysend(args, args.back, report)
                    time.sleep(args.post_back)
                    if settled and settled != before and os.path.exists(save_pt):
                        return process_pt_bytes(open(save_pt, "rb").read(),
                                                inv, args, report, seen, build=False)
                    return 0, set()   # wheel notch missed: same song - nudge
                # no peek: fixed wait then a full dump
                time.sleep(args.settle)
                run_keysend(args, args.back, report)
                time.sleep(args.post_back)
                return process_dump(make_dump(args, report), inv, args, report, seen,
                                    build=False)

            n = args.iterations or 100000
            last = set()
            for i in range(n):
                added, songs = one_step()
                # a mouse-wheel notch is sometimes dropped, so the selection may
                # not have moved - if the same song comes back, nudge again
                tries = 0
                while songs and songs == last and tries < args.retries:
                    added2, songs = one_step()
                    added += added2
                    tries += 1
                if songs:
                    last = songs
                report.say("[%d/%s] +%d carved, %d total%s" % (
                    i + 1, args.iterations or "?", added, len(seen),
                    " (nudged %d)" % tries if tries else ""))
            # the driving loop only carved; now build the packages (the slow
            # ffmpeg pass), off the critical path so the game moved fast
            build_all(inv, args, report)
        elif args.loop:
            if not args.dump_with:
                raise SystemExit("--loop needs --dump-with")
            import time
            i = 0
            while not args.iterations or i < args.iterations:
                added, _ = process_dump(make_dump(args, report), inv, args, report, seen)
                if added:
                    report.say("harvested %d new chart(s), %d total" % (added, len(seen)))
                i += 1
                time.sleep(args.interval)
        else:
            added, _ = process_dump(make_dump(args, report), inv, args, report, seen)
            report.say("carved and built %d chart(s)" % added)
    except KeyboardInterrupt:
        report.say("stopped; %d chart(s) harvested this run" % len(seen))

    if report.warnings:
        print("\n%d warning(s):" % len(report.warnings))
        for w in report.warnings[:40]:
            print("  - " + w)
    return 0


if __name__ == "__main__":
    sys.exit(main())
