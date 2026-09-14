#!/usr/bin/env python3
"""Build the DJM library from OFFLINE-decoded GrooveServer charts.

No game, no memory carve: chart blocks are decoded deterministically by
djmax_decode.py (see memory `djmax-offline-decode`). Each decoded PTFF is
matched to its DJMAX audio pak by keysound set (djmax_carve.identify), then
djmax2ez's writers build the package (audio from the pak, disc art, levels).

Tiers d0..d4 = EZ/NM/HD/MX/SC; MX (d3) is dropped; EZ/NM/HD/SC -> NM/HD/SHD/EX.
5k -> 5KeyMix, 7k -> StreetMix.

  djmax_offline.py --pt <decoded .pt root> --out <songs> --inventory X.tsv \
      --paks <pak dir> --root <EZ2AC root> [--system S] [--csv D] [--only key,key]
"""
import argparse, glob, os, re, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bmson2ez as b            # noqa: E402
import djmax2ez as dj           # noqa: E402
import djmax_carve as cv        # noqa: E402

TIER_OF = {0: "EZ", 1: "NM", 2: "HD", 3: "MX", 4: "SC"}   # d<n> -> DJMAX diff
MODE_OF = {"5k": (5, "5KeyMix", "5keymix"), "7k": (7, "StreetMix", "streetmix")}


# EZ2 SONGS PLAYED IN DJMAX ONLINE - COMMUNITY CONVERSIONS, NOT DJMAX SONGS.
# The revival's client carries 54 songs that are EZ2DJ/EZ2AC tracks converted
# into DJMAX (the owner's call, 2026-09-14: they have no purpose in a port of
# EZ2AC, which already has them). They are skipped here so a rebuild does not
# put them back; --keep-ez2 turns the skip off.
#
# HOW THE LIST WAS DERIVED, because "the title looks like an EZ2 song" is not
# evidence - several genuine DJMAX songs share a title with an EZ2 one:
#   * 42 by KEYSOUND-SET IDENTITY. A conversion keeps the sample file names, so
#     the .ogg stems under song\<key>\SND are compared against every EZ2 song
#     folder's .ssf stems. 42 songs have at least two thirds of their samples
#     (usually all of them, up to 292 of 292) under one EZ2 song's exact names.
#     The near misses are all generic drum/piano names and fall off a cliff
#     (0.66 -> 0.37).
#   * 3 more via EZ2ON REBOOT R's song list (@xeus, @3week, @first).
#   * 9 by the client's own marker: an "@" key with OwnBG=none in DiscStock.csv,
#     no BGA folder, and an EZ2-style eyecatch. 41 of the 50 "@" songs in that
#     state are independently proven above, with no counterexample.
# KEPT DELIBERATELY: @hamsin, @ladymade, @memoirs, @syriana - also "@" keys and
# also later additions, but DJMAX songs (DJMAX Portable), and the client says so
# itself: OwnBG=own and a real BGA folder. And `tokyo`, `feel`, `red`, `on`,
# `memoryofbeach` - EZ2 has songs of those names, these are not them (tokyo
# shares ZERO sample names with EZ2's Tokyo).
EZ2_CONVERSIONS = set([
    "@200e", "@3week", "@aquaris", "@beyond", "@blackbird", "@blue",
    "@cadillac", "@catchtheflow", "@cheoum", "@climax", "@combination",
    "@envy", "@exist", "@fate", "@first", "@firstkiss", "@freedom",
    "@ghost", "@gray", "@hunter", "@iwantyou", "@kungfu", "@lagrand",
    "@lielie", "@lom", "@lovemode", "@lucid", "@minus1rm", "@night",
    "@ootb", "@panic", "@paradise", "@qfactor", "@rdm", "@round3", "@samul",
    "@shottime", "@showdown", "@sinus", "@space", "@stranger",
    "@supersonicrmx", "@tempus", "@therhythm", "@toy", "@weluvmusic",
    "@white", "@xeus", "@y", "@youwere", "darkness", "flower", "future",
    "hyper",
])


def load_id_map(csv_path, inv):
    """GrooveServer song-id -> pak key, via DiscStock's Tag column. The id
    column is "A:B" or "N"; each numeric id maps to the (lowercased, spaceless)
    Tag, which is the pak/song key. Only keys present in the inventory are kept.
    Deterministic and collision-free, unlike keysound-subset matching."""
    import csv as _csv
    mp = {}
    if not csv_path or not os.path.exists(csv_path):
        return mp
    rows = list(_csv.reader(open(csv_path, encoding="utf-8", errors="replace")))
    if not rows:
        return mp
    hdr = rows[0]
    try:
        ti = hdr.index("Tag")
    except ValueError:
        return mp
    for r in rows[1:]:
        if len(r) <= ti:
            continue
        tag = r[ti].strip().lower().replace(" ", "")
        if not tag or tag not in inv:
            continue
        for tok in r[0].replace(":", " ").split():
            if tok.isdigit():
                mp[tok] = tag
    return mp


def collect(pt_root, inv, id_map, report):
    """{song key: [(mode_name, folder, port_tier, djmax_diff, pt_path)]}.

    Each chart is matched to its DJMAX pak by keysound set (identify() - ground
    truth: the pak actually holds the samples). The GrooveServer id is NOT the
    DiscStock id, so id_map is only a tie-break for the rare pak that two ids'
    charts both subset (2 of 251: baram, elasticstar). Dedup by (mode, tier)."""
    # group all charts by GrooveServer (mode, id); identify on the RICHEST chart
    by_song = {}   # (mode, sid) -> list of (folder, mode_name, tier, diff, pt, ins)
    for mode in ("5k", "7k"):
        _, mode_name, folder = MODE_OF[mode]
        for pt in sorted(glob.glob(os.path.join(pt_root, mode, "song_*_d*.pt"))):
            base = os.path.basename(pt)
            try:
                sid = base.split("_")[1]
                d = int(base.rsplit("_d", 1)[1].split(".")[0])
            except (IndexError, ValueError):
                continue
            diff = TIER_OF.get(d)
            tier = dj.DIFF_TO_TIER.get(diff)          # MX -> None (dropped)
            if tier is None:
                continue
            try:
                _, ins, _ = dj.parse_pt(pt)
            except (ValueError, OSError) as e:
                report.warn("%s: parse failed (%s)" % (base, e))
                continue
            by_song.setdefault((mode, sid), []).append(
                (folder, mode_name, tier, diff, pt, ins))

    songs = {}
    seen = {}   # key -> set of (folder, tier)
    for (mode, sid), charts in sorted(by_song.items()):
        richest = max(charts, key=lambda c: len(c[5]))     # most keysounds
        ident = cv.identify(richest[5], inv)
        key = ident[0] if ident else id_map.get(sid)
        if not key:
            report.warn("id %s (%s): matched no song" % (sid, mode))
            continue
        for folder, mode_name, tier, diff, pt, _ in charts:
            slot = (folder, tier)
            if slot in seen.setdefault(key, set()):
                continue
            seen[key].add(slot)
            songs.setdefault(key, []).append((mode_name, folder, tier, diff, pt))
    return songs


def scene_rank(name, key):
    r"""Sort key that puts the SONG'S OWN scene first.

    A BGA folder may hold several `.vcq`, and the first one alphabetically is
    the wrong answer seven times in the library: `NM_loading.vcq` and friends
    are the per-difficulty LOADING screens, not the song. The original does not
    guess - the path builder @0x40a2e2 composes `%s_%s.vcq` from the song key
    and its version tag, i.e. `<key>_ORG.vcq` - so rank that first, then any
    `.vcq` named after the song, then anything that is not a loading screen.
    """
    stem = os.path.splitext(name)[0].lower()
    k = (key or "").lower()
    if k and stem == k + "_org":
        return (0, stem)
    if k and stem.startswith(k):
        return (1, stem)
    if stem.endswith("_loading"):
        return (3, stem)
    return (2, stem)


def copy_bga(song_dir, out_dir, report, song_key=""):
    """Copy the song's BGA folder (the .vcq scene, its .vce clips and the
    PNG/JPG frames) into <out_dir>/bga/ and return the scene's path relative
    to the package ("bga/<song>_ORG.vcq"), or "" if the song has no scene.
    The port's scene/bga.c plays it natively (a .vcq is EZ2's .scr - see the
    memory note djmax-bga-format), resolution-independent, no pre-render."""
    import shutil
    src = b.find_ci(song_dir, "BGA") or b.find_ci(song_dir, "bga")
    if not src or not os.path.isdir(src):
        return ""
    vcq = [f for f in os.listdir(src) if f.lower().endswith(".vcq")]
    if not vcq:
        return ""                        # frames without a scene: skip (movie fallback)
    vcq.sort(key=lambda f: scene_rank(f, song_key))
    dst = os.path.join(out_dir, "bga")
    os.makedirs(dst, exist_ok=True)
    for f in os.listdir(src):
        sp = os.path.join(src, f)
        if os.path.isfile(sp):
            shutil.copy2(sp, os.path.join(dst, f))
    report.say("  bga: %s (%d files)" % (vcq[0], len(os.listdir(dst))))
    return "bga/" + vcq[0]


COMMON_DIR  = "_common"          # the shared, song-less assets, under --out
COMMON_MODE = "Concert"          # which Song\Common\<mode> the fallback uses
COMMON_SCENE = "../%s/%s/BG_Base.vce" % (COMMON_DIR, COMMON_MODE)
COMMON_SLOT = "Dummy.png"        # the placeholder the song's art replaces


def install_common_bga(out_root, common_src, report):
    r"""Put Song\Common\<mode> under <out>/_common/ ONCE, and return 1 if it
    is there.

    THE ORIGINAL'S OWN NO-BGA FALLBACK. A song with no `Song\<key>\BGA`
    folder - or whose `.vcq` fails to load - reaches @0x40a335, which calls
    @0x401ae7, and that function's string neighbourhood is `BG_Base.vce`
    (0x520780) beside `Song\Common\Concert` (0x52078c) and
    `Song\Common\Classic` (0x5207a0). common.pak carries exactly those two
    folders, each holding one `BG_Base.vce` and its frames and NO `.vcq` at
    all - so the fallback is a single looping CLIP keyed by mode, not a
    sequenced scene. scene/bga.c wraps a bare clip in the one-record looping
    scene it would have been, so the port plays it with nothing special.

    `common_src` is the unpacked common.pak (or any folder above `Concert`).
    """
    import shutil
    src = common_src
    for step in ("song", "common"):
        nxt = b.find_ci(src, step)
        if nxt:
            src = nxt
    src = b.find_ci(src, COMMON_MODE) or src
    if not os.path.isdir(src) or not b.find_ci(src, "BG_Base.vce"):
        report.warn("no %s/BG_Base.vce under %s: songs without a BGA get none"
                    % (COMMON_MODE, common_src))
        return 0
    dst = os.path.join(out_root, COMMON_DIR, COMMON_MODE)
    os.makedirs(dst, exist_ok=True)
    n = 0
    for f in os.listdir(src):
        sp = os.path.join(src, f)
        if os.path.isfile(sp):
            shutil.copy2(sp, os.path.join(dst, f))
            n += 1
    report.say("common bga: %s (%d files) -> %s/%s"
               % (COMMON_MODE, n, COMMON_DIR, COMMON_MODE))
    return 1


def fallback_bga(song_dir, out_dir, report):
    r"""Give a package with no scene of its own the shared one, personalised.

    The common clip draws a stage with an empty screen panel, and the panel's
    texture is the placeholder `Dummy.png`; the original fills it by loading
    `Song\%s\MiniEyeCatch` over it (the two strings 0x5207d0 / 0x5207bc live
    in @0x401ae7 with the rest). So write the song's own MiniEyecatch into the
    PACKAGE as `Dummy.png` - scene/bga.c searches the package folder before
    the scene's own for every texture (ez2_bga_set_texture_dir) - and point
    [Bga] Scene at the shared clip. Returns the Scene value, or "".
    """
    try:
        from PIL import Image
    except ImportError:
        return COMMON_SCENE          # the scene still plays, with the logo plate
    mini = b.find_ci(song_dir, "MiniEyecatch") or b.find_ci(song_dir, "MiniEyeCatch")
    art = None
    if mini and os.path.isdir(mini):
        for f in sorted(os.listdir(mini)):
            if f.lower().endswith((".jpg", ".jpeg", ".png")):
                art = os.path.join(mini, f)
                if "_nm" in f.lower():
                    break
    if not art:
        report.warn("  no MiniEyecatch: the common bga keeps its logo plate")
        return COMMON_SCENE
    try:
        im = Image.open(art).convert("RGB").resize((256, 256), Image.LANCZOS)
    except OSError as e:
        report.warn("  cannot read %s: %s" % (art, e))
        return COMMON_SCENE
    im.save(os.path.join(out_dir, COMMON_SLOT))
    report.say("  bga: the common %s scene, panel = %s"
               % (COMMON_MODE, os.path.basename(art)))
    return COMMON_SCENE


def _read_ssf(p):
    import struct, numpy as np
    d = open(p, "rb").read()
    ch, rate, br, ba, bits, dn = struct.unpack_from("<HIIHHI", d, 0)
    pcm = np.frombuffer(d[18:18 + dn], dtype=np.int16).astype(np.float32)
    pcm = pcm.reshape(-1, ch) if ch > 1 else pcm.reshape(-1, 1)
    if ch == 1:
        pcm = np.repeat(pcm, 2, axis=1)
    return rate, pcm


def _write_ssf(p, pcm, rate=44100):
    import struct, numpy as np
    raw = np.clip(pcm, -32768, 32767).astype(np.int16).tobytes()
    align = 4
    open(p, "wb").write(struct.pack("<HIIHHI", 2, rate, rate * align, align, 16,
                                    len(raw)) + raw)


def make_preview(out_dir, pt, report):
    """Write out_dir/preview.ssf and return "preview.ssf", or "". DJM songs
    ship no preview; the port plays [Assets] Preview on the wheel (select.c).

    The preview is the SONG as it actually sounds: every keysound the chart
    triggers, mixed at its note time over a window past the intro. That
    includes the long backing track ("minus one") each song carries - which is
    named differently in every song (`0_bgm`, `0-on-mr`, `pnx-mr`, `0-chain`)
    and is triggered ONCE at tick 0, so a note-start-inside-the-window rule
    drops it and leaves a thin preview of stray keysounds. Any sound still
    PLAYING during the window is mixed in at the right offset."""
    try:
        import numpy as np
    except ImportError:
        return ""
    RATE = 44100; WIN = 20.0; FADE = 1.0
    try:
        hdr, ins, tracks = dj.parse_pt(pt)
    except (ValueError, OSError):
        return ""
    bpm = hdr["tempo"] or 120.0; tpm = hdr["ticks_per_measure"] or 192
    spt = 60.0 / (bpm * (tpm / 4.0)); dur = hdr["total_ticks"] * spt
    start = max(2.0, dur * 0.28); end = start + WIN
    cache = {}
    def snd(name):
        base = os.path.splitext(name)[0] + ".ssf"
        if base in cache: return cache[base]
        fp = os.path.join(out_dir, base)
        v = _read_ssf(fp)[1] if os.path.exists(fp) else None
        cache[base] = v; return v
    buf = np.zeros((int(WIN * RATE), 2), np.float32); placed = 0
    for _name, recs in tracks:
        for r in recs:
            if r.get("type") != 1: continue
            t = r["tick"] * spt
            if t >= end: continue
            og = ins.get(r["ins"])
            pcm = snd(og) if og else None
            if pcm is None: continue
            # the sound occupies [t, t + len); keep it if that meets the window
            src = int((start - t) * RATE) if t < start else 0
            if src >= len(pcm): continue          # finished before the window
            dst = int((t - start) * RATE) if t > start else 0
            take = min(len(pcm) - src, len(buf) - dst)
            if take > 0:
                buf[dst:dst + take] += pcm[src:src + take] * (r.get("vel", 127) / 127.0)
                placed += 1
    if placed < 2: return ""
    seg = buf
    peak = float(np.max(np.abs(seg))) if len(seg) else 0.0
    if peak < 1.0: return ""
    seg = seg * (28000.0 / peak)
    f = int(FADE * RATE)
    if len(seg) > 2 * f:
        seg[:f] *= np.linspace(0, 1, f)[:, None]
        seg[-f:] *= np.linspace(1, 0, f)[:, None]
    _write_ssf(os.path.join(out_dir, "preview.ssf"), seg, RATE)
    return "preview.ssf"


def build_song(key, charts, inv, args, report):
    pak = inv[key][0] if key in inv else key + ".pak"
    pak_path = b.find_ci(args.paks, pak) or os.path.join(args.paks, pak)
    if not os.path.exists(pak_path):
        report.warn("%s: pak %s not found" % (key, pak)); return False
    song_dir = cv.unpack_pak(pak_path, args.workdir, report)
    if not song_dir:
        return False
    snd = b.find_ci(song_dir, "SND")
    if not snd:
        report.warn("%s: no SND in pak" % key); return False
    out_dir = os.path.join(args.out, key)
    os.makedirs(out_dir, exist_ok=True)
    for f in (glob.glob(os.path.join(out_dir, "*.ez")) + glob.glob(os.path.join(out_dir, "*.ezi"))
              + glob.glob(os.path.join(out_dir, "*.ini")) + glob.glob(os.path.join(out_dir, "*.ssf"))):
        if os.path.basename(f) != "song.ini":
            os.remove(f)

    csv_rows, _ = dj.load_csv(args.csv) if args.csv else ({}, None)
    row = dj.csv_row_for(csv_rows, key, key) if csv_rows else None
    tag = (row.get("Tag").strip() if row else "") or key
    title = (row.get("Title").strip().replace("_", " ") if row else key) or key
    artist = (row.get("Artist") or row.get("Composer") or "").strip().replace("_", " ") if row else ""
    genre = (row.get("Genre") or "").strip() if row else ""
    lvlmap = {}
    if row:
        for ck in ("DiscLevel_EZ_NM_HD_MX_SC", "UserLevel_EZ_NM_HD_MX_SC"):
            v = row.get(ck)
            if v and v.count("_") >= 4:
                lvlmap = dict(zip(("EZ", "NM", "HD", "MX", "SC"), v.split("_"))); break

    bank = b.AudioBank(snd, out_dir, report)
    out = []
    for mode_name, folder, tier, diff, pt in sorted(charts, key=lambda c: (c[0], c[2])):
        try:
            c = dj.convert_chart(pt, tier, args.root, folder, key, out_dir, bank, report)
        except (ValueError, SystemExit) as e:
            report.warn("%s %s.%s: %s" % (key, mode_name, tier, e)); continue
        try:
            lvl = int(lvlmap.get(diff, "0"))
        except ValueError:
            lvl = 0
        c["mode"] = mode_name; c["level"] = lvl
        ini = os.path.join(out_dir, c["stem"] + ".ini")
        if lvl and os.path.exists(ini):
            open(ini, "w").write(open(ini).read().replace("Level = 0", "Level = %d" % lvl, 1))
        out.append(c)
    if not out:
        return False
    made = dj.make_art(song_dir, args.system, key, tag, title, out_dir, report)
    scene = copy_bga(song_dir, out_dir, report, key)
    if not scene and args.common:
        scene = fallback_bga(song_dir, out_dir, report)
    # preview: the richest chart drives the keysound mix (most instruments)
    richest = max(charts, key=lambda c: os.path.getsize(c[4]))[4]
    preview = make_preview(out_dir, richest, report)
    with open(os.path.join(out_dir, "song.ini"), "w", encoding="utf-8") as f:
        f.write("[Song]\nKey = %s\nTitle = %s\nArtist = %s\nGenre = %s\n"
                "Source = %s\nCategory = DJM\nConverter = djmax_offline 1\n\n"
                % (key, title, artist, genre, key))
        f.write("[Charts]\n")
        for c in out:
            f.write("%s.%s = %d ; %s.ez\n" % (c["mode"], c["tier"], c["level"], c["stem"]))
        f.write("\n[Assets]\n")
        for kk, v in made.items():
            f.write("%s = %s\n" % (kk, v))
        if preview:
            f.write("Preview = %s\n" % preview)
        if scene:
            f.write("\n[Bga]\nScene = %s\n" % scene)
    report.say("  %s: %d chart(s) [%s]" % (key, len(out),
               ", ".join("%s.%s" % (c["mode"], c["tier"]) for c in out)))
    return True


def retrofit_art(keys, inv, args, report):
    """Rewrite disc / eyecatch / songname for packages ALREADY BUILT.

    The art is a few hundred milliseconds a song where the keysounds are
    minutes, so a change to make_art does not need the library rebuilt - this
    walks the finished packages and redraws just the pictures, from the same
    unpacked pak the build used.
    """
    n = 0
    for key in keys:
        out_dir = os.path.join(args.out, key)
        ini = os.path.join(out_dir, "song.ini")
        if not os.path.exists(ini):
            continue
        pak = inv[key][0] if key in inv else key + ".pak"
        pak_path = b.find_ci(args.paks, pak) or os.path.join(args.paks, pak)
        song_dir = cv.unpack_pak(pak_path, args.workdir, report)
        if not song_dir:
            continue
        csv_rows, _ = dj.load_csv(args.csv) if args.csv else ({}, None)
        row = dj.csv_row_for(csv_rows, key, key) if csv_rows else None
        tag = (row.get("Tag").strip() if row else "") or key
        title = (row.get("Title").strip().replace("_", " ") if row else key) or key
        made = dj.make_art(song_dir, args.system, key, tag, title, out_dir, report)
        if not made:
            continue
        # rewrite [Assets] in place, keeping Preview and everything else
        text = open(ini, encoding="utf-8").read()
        for kk, v in made.items():
            if re.search(r"(?m)^%s = .*$" % kk, text):
                text = re.sub(r"(?m)^%s = .*$" % kk, "%s = %s" % (kk, v), text)
            else:
                text = re.sub(r"(?m)^\[Assets\]$", "[Assets]\n%s = %s" % (kk, v),
                              text, count=1)
        open(ini, "w", encoding="utf-8").write(text)
        report.say("  %s: art redrawn (%s)" % (key, ", ".join(sorted(made))))
        n += 1
    return n


def retrofit_fallback(keys, inv, args, report):
    """Give the common BGA to packages ALREADY BUILT that have no scene.

    The library is 250 packages and rebuilding it to add one texture and two
    lines of song.ini is hours of keysound work for nothing, so this walks
    the built packages instead: any whose song.ini has no `[Bga] Scene` gets
    its MiniEyecatch as `Dummy.png` and the shared scene appended. Idempotent.
    """
    if not args.common:
        return 0
    n = 0
    for key in keys:
        out_dir = os.path.join(args.out, key)
        ini = os.path.join(out_dir, "song.ini")
        if not os.path.exists(ini):
            continue
        text = open(ini, encoding="utf-8").read()
        had = "Scene =" in text or "Scene=" in text
        if had and (COMMON_SCENE not in text or
                    os.path.exists(os.path.join(out_dir, COMMON_SLOT))):
            continue                     # its own scene, or already done
        pak = inv[key][0] if key in inv else key + ".pak"
        pak_path = b.find_ci(args.paks, pak) or os.path.join(args.paks, pak)
        # unpack_pak hands back an EXISTING unpack under the workdir without
        # needing the pak itself, which is the usual case for a retrofit.
        song_dir = cv.unpack_pak(pak_path, args.workdir, report)
        scene = fallback_bga(song_dir, out_dir, report) if song_dir else COMMON_SCENE
        if not scene:
            continue
        if not had:
            if not text.endswith("\n"):
                text += "\n"
            text += ("\n[Bga]\n" if "[Bga]" not in text else "") + "Scene = %s\n" % scene
        open(ini, "w", encoding="utf-8").write(text)
        report.say("  %s: + the common bga" % key)
        n += 1
    return n


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--pt", required=True, help="root of decoded charts (5k/ and 7k/)")
    ap.add_argument("--out", required=True)
    ap.add_argument("--inventory", required=True)
    ap.add_argument("--paks", required=True)
    ap.add_argument("--root", required=True)
    ap.add_argument("--system")
    ap.add_argument("--common", help="unpacked common.pak - the shared "
                    "Song/Common/<mode>/BG_Base.vce played by every song "
                    "that has no BGA of its own, as the original does")
    ap.add_argument("--art-only", action="store_true",
                    help="do not build anything: only redraw disc / eyecatch / "
                    "songname for the packages already in --out")
    ap.add_argument("--fallback-only", action="store_true",
                    help="do not build anything: only install the common BGA "
                    "into an existing --out and give it to the packages "
                    "whose song.ini has no [Bga] Scene")
    ap.add_argument("--csv", help="English DiscStock.csv (titles, levels)")
    ap.add_argument("--idcsv", help="DiscStock.csv carrying GrooveServer ids "
                    "(id->Tag->pak); defaults to --csv")
    ap.add_argument("--workdir")
    ap.add_argument("--keep-ez2", action="store_true",
                    help="do NOT skip the EZ2 songs converted into DJMAX by the "
                    "community (EZ2_CONVERSIONS); they are skipped by default")
    ap.add_argument("--only", help="comma-separated song keys to build (default: all)")
    ap.add_argument("--limit", type=int, default=0, help="build at most N songs")
    args = ap.parse_args()
    args.workdir = args.workdir or os.path.join(args.out, "_paks")
    os.makedirs(args.workdir, exist_ok=True); os.makedirs(args.out, exist_ok=True)
    report = b.Report()
    inv = cv.load_inventory(args.inventory)
    id_map = load_id_map(args.idcsv or args.csv, inv)
    report.say("id->pak map: %d entries" % len(id_map))
    songs = collect(args.pt, inv, id_map, report)
    report.say("collected %d songs (%d charts)" % (len(songs), sum(len(v) for v in songs.values())))
    only = set(args.only.split(",")) if args.only else None
    keys = [k for k in sorted(songs) if not only or k in only]
    if not args.keep_ez2:
        drop = [k for k in keys if k in EZ2_CONVERSIONS]
        keys = [k for k in keys if k not in EZ2_CONVERSIONS]
        if drop:
            report.say("skipped %d EZ2 song(s) converted into DJMAX: %s"
                       % (len(drop), " ".join(drop)))
    if args.limit:
        keys = keys[:args.limit]
    if args.common and not install_common_bga(args.out, args.common, report):
        args.common = None
    if args.art_only:
        report.say("redrew the art of %d package(s)"
                   % retrofit_art(keys, inv, args, report))
        return
    if args.fallback_only:
        report.say("retrofitted %d package(s)"
                   % retrofit_fallback(keys, inv, args, report))
        return
    ok = 0
    for k in keys:
        if build_song(k, songs[k], inv, args, report):
            ok += 1
    report.say("built %d/%d songs" % (ok, len(keys)))


if __name__ == "__main__":
    main()
