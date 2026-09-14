#!/usr/bin/env python3
"""djmax2ez - turn a DJMAX Online song into a route-3 package for the EZ2AC port.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE and ../DJMAX.md.

DJMAX Online was made by ex-EZ2DJ staff and its chart format `.pt` (magic
"PTFF") is EZFF's sibling: the same 192-tick measure, the same `EZTR` tracks,
notes carrying velocity, pan and a +6-biased hold length exactly as EZ2AC's do.
This is the record-for-record rewrite (DJMAX.md section 2), producing the same
package `tools/bmson2ez.py` writes and `ez2/usersongs.c` merges - so a DJMAX
song lands on the wheel with audio, disc, title plate and eyecatch, in the port
without touching the game tree.

INPUT is an UNPACKED DJMAX song folder (reXIP / Xip-Pak-Extractor, with the pak
keys pulled from the running client - DJMAX.md section 1):

    <songdir>/                 e.g. outFiles/@night.pak/song/@night/
      SND/<key>_ORG_<EZ|NM|HD|MX|SC>_<5|7>KEY.pt    the chart(s)
      SND/*.ogg                                     the keysounds and BGM
      Eyecatch/<key>_ORG_<tier>.jpg                 the jacket

Disc and title art live in the unpacked `system.pak` (System/Disc,
System/SongName); point --system at its root. Song title, genre and per-tier
levels come from `Song/DiscStock.csv` (--csv), keyed by the song's Tag.

OUTPUT, under --out, is one folder per song named by its key (DJMAX.md
section 7): plaintext EZFF charts named like the game's own, a numeric `.ezi`,
the per-chart `.ini`, every `.ogg` as `.ssf`, disc/songname/eyecatch `.abm`, and
`song.ini` with Category = DJM. The BGA clip format (`.vce`) is not decoded, so
the background falls back to the eyecatch still (DJMAX.md section 5).

The lane-to-track map is NOT hardcoded: it is read from the EZ2AC game's own
`system/<mode>/<mode>.gds`, which is why --root (the EZ2AC game root) is
required, exactly as bmson2ez needs it. DJMAX 5KEY -> 5KeyMix, 7KEY ->
StreetMix; difficulties EZ/NM/HD/SC -> the mode's NM/HD/SHD/EX, and MX is
dropped (its charts do not respect the scratch/pedal lanes and do not fit).

Deps: Python 3.8+, ffmpeg on PATH (audio) and Pillow (art) - each step degrades
to a warning if its dependency is missing, as in bmson2ez.
"""
import argparse
import os
import re
import shutil
import struct
import sys

# Reuse the package writers - one copy of each format, in bmson2ez.
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bmson2ez as b   # noqa: E402

TICKS_PER_QUARTER = b.TICKS_PER_QUARTER
TRACK_COUNT = b.TRACK_COUNT
EZFF_VERSION = b.EZFF_VERSION
KEYSOUND_SLOTS = b.KEYSOUND_SLOTS

# DJMAX key count -> (port mode name, .gds folder / EZFF file prefix).
# DJMAX "5KEY" is five keys alone; "7KEY" is those five plus scratch and pedal.
# EZ2AC's 5KeyMix and StreetMix share the same input slots (5 keys + scratch +
# pedal, verified from the .gds), so 5KEY -> 5KeyMix (scratch/pedal lanes stay
# empty) and 7KEY -> StreetMix (they are used). EZ2's own 7StreetMix adds the
# effector keys, which DJMAX's "7KEY" does not have, so nothing maps to it.
KEYS_TO_MODE = {
    5: ("5KeyMix",   "5keymix"),
    7: ("StreetMix", "streetmix"),
}
# DJMAX difficulty -> port tier. DJMAX has five (EZ/NM/HD/MX/SC); a port mode
# has four. MX is DROPPED - its charts do not respect the scratch/pedal lanes
# and do not fit EZ2AC - and the other four fill the four tiers in order:
# EZ->NM, NM->HD, HD->SHD, SC->EX. A difficulty absent from this map is skipped.
DIFF_TO_TIER = {"EZ": "NM", "NM": "HD", "HD": "SHD", "SC": "EX"}
DIFF_RANK = {"EZ": 0, "NM": 1, "HD": 2, "MX": 3, "SC": 4}
TIER_SUFFIX = {"NM": "", "HD": "-hd", "SHD": "-shd", "EX": "-ex"}


# ---- PTFF ----------------------------------------------------------------------

def parse_pt(path):
    """A DJMAX `.pt` (PTFF v0) -> (header, instruments, tracks).

    header: dict(tempo, ticks_per_measure, track_count, total_ticks)
    instruments: {1-based index: ogg file name}
    tracks: list of (name, [record...]) where a record is
            {tick, type, ins, vel, pan, attr, dur} (note) or {tick, type, bpm}
            (tempo) or {tick, type, value} (volume/beats).

    Layout (DJMAX.md section 2), verified against the paks and the running
    client's memory:
        0x00 "PTFF"  0x04 u8 version  0x06 u16 ticksPerMeasure  0x08 f32 tempo
        0x0c u16 trackCount  0x0e u32 endTick  0x12 f32 duration
        0x16 u16 instrumentCount
        instruments: count x { u8 index, u8 flag, char name[0x40] }
        tracks: "EZTR", u16, char name[0x40], u32 endTick, u32 byteCount,
                then byteCount/11 records of { u32 tick, u8 type, u8 payload[6] }
          type 1 note   { u8 ins, u8 vel, u8 pan, u8 attr, u16 dur }
          type 3 bpm    { f32 }
    """
    d = open(path, "rb").read()
    if d[:4] != b"PTFF":
        raise ValueError("not a PTFF chart (magic %r)" % d[:4])
    ver = d[4]
    hdr = {
        "version": ver,
        "ticks_per_measure": struct.unpack_from("<H", d, 6)[0],
        "tempo": struct.unpack_from("<f", d, 8)[0],
        "track_count": struct.unpack_from("<H", d, 0x0c)[0],
        "total_ticks": struct.unpack_from("<I", d, 0x0e)[0],
    }
    nins = struct.unpack_from("<H", d, 0x16)[0]
    # only version 0 (11-byte records) is seen in this client's paks and memory;
    # v1/v2 (DJMax-Editor) have different strides and are refused rather than
    # silently misread.
    if ver != 0:
        raise ValueError("PTFF version %d not supported (only v0)" % ver)
    p = 0x18
    instruments = {}
    for _ in range(nins):
        idx, _flag = d[p], d[p + 1]
        name = d[p + 2:p + 0x42].split(b"\0", 1)[0].decode("latin-1")
        instruments[idx] = name
        p += 0x42
    tracks = []
    for t in range(hdr["track_count"]):
        if d[p:p + 4] != b"EZTR":
            raise ValueError("track %d: no EZTR at 0x%x" % (t, p))
        name = d[p + 6:p + 0x46].split(b"\0", 1)[0].decode("latin-1")
        nbytes = struct.unpack_from("<I", d, p + 0x4a)[0]
        p += 0x4e
        recs = []
        for _ in range(nbytes // 11):
            tick = struct.unpack_from("<I", d, p)[0]
            ty = d[p + 4]
            pl = d[p + 5:p + 11]
            if ty == 1:
                recs.append({"tick": tick, "type": 1, "ins": pl[0], "vel": pl[1],
                             "pan": pl[2], "attr": pl[3],
                             "dur": struct.unpack_from("<H", pl, 4)[0]})
            elif ty == 3:
                recs.append({"tick": tick, "type": 3,
                             "bpm": struct.unpack_from("<f", pl, 0)[0]})
            else:
                recs.append({"tick": tick, "type": ty, "value": pl[0]})
            p += 11
        tracks.append((name, recs))
    return hdr, instruments, tracks


# ---- track name -> gds input slot ----------------------------------------------

# A PTFF carved from the running client's memory (DJMAX.md route 2) has EMPTY
# track names - the pak's `.pt` carries `(1P)Line 1` etc., the in-memory copy
# does not - but its track INDICES are the fixed engine layout: keys 1-5 on
# tracks 3..7, keys 6-7 (7-key effectors) on 8..9, scratch on 10, pedal on 11.
# So a name-less track maps by index. (Verified against two memory dumps.)
INDEX_TO_SLOT = {3: 10, 4: 11, 5: 12, 6: 13, 7: 14, 8: 6, 9: 7, 10: 15, 11: 17}


def track_slot(name):
    """A DJMAX track name -> the .gds input slot, or None for a background /
    auto track (BG n, Lights, Dummy, unnamed). Mirrors bmson2ez's CANON_X_TO_SLOT
    targets: 1P keys 1-5 = 10..14, keys 6/7 = effectors 6/7, scratch 15,
    pedal 17; 2P keys 1-5 = 18..22, scratch 23, pedal 25."""
    n = name.strip().lower()
    m = re.match(r"\((\d)p\)\s*(.*)$", n)
    if not m:
        return None
    player, rest = int(m.group(1)), m.group(2).strip()
    base = 0 if player == 1 else 8   # 2P keys sit eight slots up (18 = 10 + 8)
    # SOME CHARTS NAME THE LANES `Track n` / `LQue` / `RQue` INSTEAD of
    # `Line n` / `Scratch` / `Pedal` - the same lanes under an older editor's
    # names (song_77 "ON", song_48 and friends). Read off the track INDEX,
    # which is identical in both conventions: index 3..7 are keys 1..5, 8/9 the
    # two effectors, 10 the scratch and 11 the pedal (INDEX_TO_SLOT below), and
    # a `Track n` chart lays its lanes out at exactly those indices with LQue at
    # 10 and RQue at 11. Without this every note fell through to a background
    # track and the chart played with NO notes at all.
    lm = re.match(r"(?:line|track)\s*(\d+)$", rest)
    if lm:
        k = int(lm.group(1))
        if 1 <= k <= 5:
            return 10 + (k - 1) + base
        if k == 6:
            return 6                  # effector EF1 (7-key key 6)
        if k == 7:
            return 7                  # effector EF2 (7-key key 7)
        return None
    if rest in ("scratch", "lque", "l-que"):
        return 15 if player == 1 else 23
    if rest in ("pedal", "rque", "r-que"):
        return 17 if player == 1 else 25
    return None


# ---- one chart -----------------------------------------------------------------

DIFF_RE = re.compile(r"_ORG_([A-Z]{2})_(\d)KEY", re.I)


def chart_meta(pt_name):
    """(diff, keycount) from a `<key>_ORG_<DIFF>_<N>KEY.pt` name, or (None, None)."""
    m = DIFF_RE.search(pt_name)
    if not m:
        return None, None
    return m.group(1).upper(), int(m.group(2))


def note_record(tick, key_index, vel, pan, kind, length):
    """A version-8 EZFF note record (13 bytes) carrying DJMAX's own velocity
    and pan - unlike bmson2ez, which has neither and writes 127/64."""
    return struct.pack("<IBHBBBH", tick, 1, key_index, vel & 0xff, pan & 0xff,
                       kind & 0xff, length & 0xffff) + b"\0"


def convert_chart(pt_path, tier, root, folder, key, out_dir, bank, report):
    hdr, instruments, tracks = parse_pt(pt_path)
    slot_to_track = b.load_gds_tracks(root, folder)

    # every instrument becomes a keysound slot; its .ogg becomes an .ssf, and
    # the .ezi maps the (numeric) index the note records already carry.
    keysounds = {}      # 1-based index -> .wav name the .ezi spells
    for idx, ogg in instruments.items():
        keysounds[idx] = bank.slice_file(ogg, 0.0, None)

    used = set(slot_to_track.values())
    auto_tracks = [t for t in range(20, TRACK_COUNT) if t not in used] + \
                  [t for t in range(0, 20) if t not in used]
    ez_tracks = {}
    auto_busy = {}
    stats = {"notes": 0, "holds": 0, "auto": 0, "bpm": 0}
    unmapped = set()

    # A chart whose track names the mapper does not know AT ALL is read by
    # INDEX instead: the name-less carved PTFFs, and the third-party "Bms2Ez"
    # conversions whose track names are binary junk (song_214/240/244/265). Both
    # lay their lanes out at the standard indices, so the index map is right;
    # requiring that NO name resolved keeps it from stealing a background track
    # out of a chart that is named properly.
    name_mapped = any(track_slot(nm) is not None for nm, _ in tracks)
    for ti, (name, recs) in enumerate(tracks):
        slot = track_slot(name)
        if slot is None and (not name.strip() or not name_mapped):
            slot = INDEX_TO_SLOT.get(ti)   # map by index (see above)
        target = slot_to_track.get(slot) if slot is not None else None
        for r in recs:
            if r["type"] == 3:
                ez_tracks.setdefault(0, []).append(
                    (r["tick"], b.bpm_record(r["tick"], r["bpm"])))
                stats["bpm"] += 1
                continue
            if r["type"] != 1:
                continue            # volume / beats: EZ2AC derives its own
            idx = r["ins"]
            if idx not in keysounds:
                continue
            rec = note_record(r["tick"], idx, r["vel"], r["pan"], 0, r["dur"])
            if target is None:
                # background note (BG/Lights) or a lane this mode lacks: keep
                # the sound as an auto note, on the first free auto track.
                if slot is not None:
                    unmapped.add(name.strip())
                t = None
                for cand in auto_tracks:
                    if r["tick"] not in auto_busy.get(cand, ()):
                        t = cand
                        break
                if t is None:
                    t = auto_tracks[0]
                auto_busy.setdefault(t, set()).add(r["tick"])
                stats["auto"] += 1
                ez_tracks.setdefault(t, []).append((r["tick"], rec))
            else:
                stats["notes"] += 1
                if r["dur"] > b.HOLD_BIAS:
                    stats["holds"] += 1
                ez_tracks.setdefault(target, []).append((r["tick"], rec))

    total = 0
    for recs in ez_tracks.values():
        for tick, _ in recs:
            total = max(total, tick)

    # THE STAGE ENDS AT THE LAST RECORD (play.c: end_ms), and a DJMAX song
    # triggers its whole backing track ("minus one") as ONE note near tick 0 -
    # so the last record can fall a long way before the music actually stops
    # (phoenix: records to 105.6 s, backing runs to 137.2 s) and the result
    # screen arrived while the song was still playing. Extend the chart with a
    # tempo record at the point the AUDIO really ends: the latest
    # note-time + that keysound's own length.
    end_tick = total
    if hdr["tempo"] > 0 and hdr["ticks_per_measure"] > 0:
        spt = 60.0 / (hdr["tempo"] * (hdr["ticks_per_measure"] / 4.0))
        durs = {}
        def sound_seconds(idx):
            wav = keysounds.get(idx)
            if not wav:
                return 0.0
            if wav in durs:
                return durs[wav]
            p = os.path.join(out_dir, os.path.splitext(wav)[0] + ".ssf")
            secs = 0.0
            try:
                with open(p, "rb") as f:
                    ch, rate, _br, _ba, bits, dn = struct.unpack("<HIIHHI", f.read(18))
                if ch and rate and bits:
                    secs = dn / float(rate * ch * (bits // 8))
            except (OSError, struct.error):
                secs = 0.0
            durs[wav] = secs
            return secs
        audio_end = 0.0
        for _ti, (name, recs) in enumerate(tracks):
            for r in recs:
                if r.get("type") != 1 or r["ins"] not in keysounds:
                    continue
                audio_end = max(audio_end, r["tick"] * spt + sound_seconds(r["ins"]))
        want = int(audio_end / spt) if spt > 0 else 0
        if want > end_tick:
            t = auto_tracks[0] if auto_tracks else 0
            ez_tracks.setdefault(t, []).append((want, b.bpm_record(want, hdr["tempo"])))
            end_tick = want

    total = end_tick
    stem = "%s1p-%s%s" % (folder, key, TIER_SUFFIX[tier])
    title = key
    b.write_ezff(os.path.join(out_dir, stem + ".ez"), title, hdr["tempo"],
                 ez_tracks, total + TICKS_PER_QUARTER)

    with open(os.path.join(out_dir, stem + ".ezi"), "w", encoding="latin-1",
              errors="replace") as f:
        for idx in sorted(keysounds):
            f.write("%d 1 %s\n" % (idx, keysounds[idx]))

    with open(os.path.join(out_dir, stem + ".ini"), "w") as f:
        f.write("[General]\nLevel = 0\nMeasureScale = 1.6\n\n")
        f.write("[JudgmentDelta]\n")
        for k in ("Kool", "Cool", "Good", "Miss"):
            f.write("%s = %d\n" % (k, b.JUDGE_DEFAULT[k]))
        f.write("\n[GaugeUpDownRate]\n")
        for k in ("Cool", "Good", "Miss", "Fail"):
            f.write("%s = %g\n" % (k, b.GAUGE_DEFAULT[k]))

    report.say("    %s -> %s: notes %d (holds %d), auto %d, bpm %d, slots %d"
               % (os.path.basename(pt_path), tier, stats["notes"], stats["holds"],
                  stats["auto"], stats["bpm"], len(keysounds)))
    if len(keysounds) > KEYSOUND_SLOTS:
        report.warn("%s: %d keysound slots, over the original's 0x800 "
                    "(the port raises it)" % (tier, len(keysounds)))
    if unmapped:
        report.warn("%s: lanes this mode lacks play as auto notes: %s"
                    % (tier, ", ".join(sorted(unmapped))))
    return {"tier": tier, "stem": stem, "tempo": hdr["tempo"]}


# ---- art -----------------------------------------------------------------------

def find_art(directory, *stems_exts):
    """First existing file in `directory` matching any (stem, ext), CI."""
    if not directory:
        return None
    for stem, ext in stems_exts:
        p = b.find_ci(directory, stem + ext)
        if p:
            return p
    return None


def fit_disc(rgba, target_r=125.0, size=256):
    """Scale a DJMAX disc jacket so its actual disc fills the wheel's circle.

    The shipped `System\\Disc` art is a 256x256 whose disc only reaches radius
    ~104 and whose margin is transparent - so used as-is it leaves a black gap
    inside the port's radius-125 ring, and the transparent corners drop to the
    key colour (the "blank corners"). This composites the art on black, measures
    the disc's own centre and radius from the opaque/bright pixels, and scales it
    so that radius becomes `target_r`, recentred. round_disc then keys the
    corners as for any disc."""
    from PIL import Image
    bg = Image.new("RGBA", rgba.size, (0, 0, 0, 255))
    bg.alpha_composite(rgba)
    rgb = bg.convert("RGB")
    try:
        import numpy as np
    except ImportError:
        w, h = rgb.size
        s = min(w, h)
        return rgb.crop(((w - s) // 2, (h - s) // 2, (w - s) // 2 + s,
                         (h - s) // 2 + s)).resize((size, size), Image.LANCZOS)
    a = np.asarray(rgba)
    # THE ALPHA IS THE DISC, AND ITS BOUNDING BOX IS THE CIRCLE. A DJMAX disc
    # is a 256x256 whose alpha marks a perfectly centred round jacket - bbox
    # x 14..241, y 14..241 on `1st`, and within a pixel or two on every other.
    # So the centre and the radius are the bbox's, exactly.
    #
    # This used to take the CENTROID of the bright AND opaque pixels with a
    # 99th-percentile radius, and a centroid is not a centre: art that is
    # bright on one side pulls it that way, and the jacket came out off-centre
    # and mis-scaled inside the ring - `angel` and `angelictears` are the ones
    # the owner spotted (2026-09-14). The bright test also excluded the disc's
    # own dark areas, which is what made the centroid move at all.
    opaque = a[:, :, 3] > 10 if a.shape[2] == 4 else \
        (np.asarray(rgb).astype(int).sum(2) > 30)
    ys, xs = np.where(opaque)
    if len(xs) < 16:
        return rgb.resize((size, size), Image.LANCZOS)
    cx = (float(xs.min()) + float(xs.max())) / 2.0
    cy = (float(ys.min()) + float(ys.max())) / 2.0
    rad = max((float(xs.max()) - float(xs.min())) / 2.0,
              (float(ys.max()) - float(ys.min())) / 2.0) or 1.0
    s = target_r / rad
    # output (ox,oy) samples input at centre + (out-half)/s
    half = size / 2.0
    coeffs = (1.0 / s, 0.0, cx - half / s, 0.0, 1.0 / s, cy - half / s)
    return rgb.transform((size, size), Image.AFFINE, coeffs, resample=Image.BICUBIC)


def make_art(songdir, system, key, tag, title, out_dir, report):
    try:
        from PIL import Image
    except ImportError:
        report.warn("Pillow missing: no disc / songname / eyecatch art")
        return {}
    made = {}
    names = [key] + ([tag] if tag and tag != key else [])

    def variants(mid, exts):
        out = []
        for base in names:
            for tv in ("nm", "NM", "ez", "EZ"):
                for e in exts:
                    out.append(("%s_%s_%s" % (base, mid, tv), e))
        return out

    # disc: System\Disc\<name>_ORG_<tier>.png, cut to the wheel's circle
    disc_dir = b.find_ci(b.find_ci(system, "System") or system or "", "Disc") \
        if system else None
    dp = find_art(disc_dir, *variants("ORG", (".png", ".PNG", ".jpg"))) if disc_dir else None
    # eyecatch: <songdir>/Eyecatch/<name>_ORG_<tier>.jpg
    eye_dir = b.find_ci(songdir, "Eyecatch") or b.find_ci(songdir, "EYECATCH")
    ep = find_art(eye_dir, *variants("ORG", (".jpg", ".JPG", ".png"))) if eye_dir else None

    def load(p):
        if not p:
            return None
        try:
            return Image.open(p).convert("RGB")
        except OSError as e:
            report.warn("cannot read %s: %s" % (p, e))
            return None

    # THE DISC IS THE ROUND WHEEL JACKET (System\Disc), NOT the eyecatch. The
    # eyecatch is the rectangular splash shown between select and play; using it
    # as the disc is wrong. So the disc comes only from the real disc art, and
    # is skipped (the wheel draws its default) when it is absent - never the
    # eyecatch.
    dp_rgba = None
    if dp:
        try:
            dp_rgba = Image.open(dp).convert("RGBA")
        except OSError as e:
            report.warn("cannot read %s: %s" % (dp, e))
    if dp_rgba is not None:
        b.write_abm(os.path.join(out_dir, "disc.abm"),
                    b.round_disc(fit_disc(dp_rgba)))
        made["Disc"] = "disc.abm"
    elif not system:
        report.warn("no disc art: pass --system <unpacked system.pak> for "
                    "System/Disc (the eyecatch is the splash, not the disc)")
    else:
        report.warn("disc art not found for %s in System/Disc" % key)
    eye = load(ep)
    if eye:
        # AN EYECATCH IS A 640x480 PICTURE IN THE TOP-LEFT OF A 1024x512
        # TEXTURE, and measuring the shipped ones is what says so: every
        # `system/eyecatch/*.abm` in the tree is 1024x512 with its artwork
        # inside x 0..639, y 0..479 and BLACK everywhere else. The texture is
        # a power of two; the picture is the screen.
        #
        # That is why the engine, and the port after it, draws the eyecatch at
        # the texture's own size with no scaling (drawTex @0x403f80 takes
        # tex->w when the caller passes 0, and songselectupdate.cpp:565 does):
        # the visible top-left 640x480 IS the art. So an eyecatch that fills
        # its whole 1024x768 - which is what this wrote before - is shown as
        # its top-left corner blown up, and that is the "doesn't fit the
        # screen" the owner reported twice (2026-09-14).
        #
        # AND DJMAX'S OWN EYECATCH IS THE SAME IDEA AT ITS OWN RESOLUTION: a
        # 1024x1024 sheet holding an 800x600 picture in its top-left corner.
        # Measured over the library's 248 of them - every one is 1024x1024, and
        # the content's far corner lands in 750..799 x 550..599 on 225 of them,
        # inside 800x600 on all but two. So the picture is that rectangle, and
        # 800x600 -> 640x480 is a straight resolution change, 4:3 to 4:3.
        #
        # Centre-cropping the square to 4:3 - which is what this did before -
        # takes the middle 768 rows of a picture that lives in the top 600 and
        # is black below, so half the result was the sheet's own padding. That
        # is what left the art sitting in the top of the screen.
        ew, eh = eye.size
        eye = eye.crop((0, 0, int(round(ew * 800.0 / 1024.0)),
                        int(round(eh * 600.0 / 1024.0))))
        sheet = Image.new("RGB", (1024, 512), (0, 0, 0))
        sheet.paste(eye.resize((640, 480), Image.LANCZOS), (0, 0))
        b.write_abm(os.path.join(out_dir, "eyecatch.abm"), sheet)
        made["Eyecatch"] = "eyecatch.abm"

    # title plate: the port's is a 256x32 strip, but DJMAX's System\SongName art
    # is 256x128 - squashing it 4:1 distorts the title - so the title is rendered
    # as text into the strip, the way bmson2ez does it and matching the port's
    # own style.
    made.update(render_title(title, out_dir, report))
    return made


def render_title(title, out_dir, report):
    try:
        from PIL import Image, ImageDraw, ImageFont
    except ImportError:
        return {}
    plate = Image.new("RGB", (256, 32), (0, 0, 0))
    draw = ImageDraw.Draw(plate)
    cands = [os.environ.get("EZ2_TITLE_FONT", "")] + [
        "/usr/share/fonts/TTF/Roboto-Bold.ttf",
        "/usr/share/fonts/truetype/roboto/unhinted/Roboto-Bold.ttf",
        "/usr/share/fonts/liberation/LiberationSans-Bold.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
        "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"]
    font = None
    for cand in cands:
        if cand and os.path.exists(cand):
            probe = ImageFont.truetype(cand, 40)
            hb = probe.getbbox("H")
            cap40 = (hb[3] - hb[1]) if hb else 28
            size = max(6, int(round(40 * 9.0 / cap40)))
            font = ImageFont.truetype(cand, size)
            while font.getlength(title) > 242 and size > 6:
                size -= 1
                font = ImageFont.truetype(cand, size)
            break
    if font is None:
        font = ImageFont.load_default()
    width = font.getlength(title) if hasattr(font, "getlength") else 100
    draw.text((246 - width, 23), title, fill=(255, 255, 255), font=font, anchor="ls")
    b.write_abm(os.path.join(out_dir, "songname.abm"), plate)
    return {"Songname": "songname.abm"}


# ---- DiscStock.csv --------------------------------------------------------------

def load_csv(path):
    """{tag.lower(): row-dict} from DiscStock.csv, keyed by the Tag column."""
    if not path or not os.path.exists(path):
        return {}, []
    rows = {}
    header = []
    with open(path, "r", encoding="latin-1") as f:
        for i, line in enumerate(f):
            cells = line.rstrip("\n").split(",")
            if i == 0:
                header = [c.strip() for c in cells]
                continue
            if len(cells) < len(header):
                continue
            row = dict(zip(header, cells))
            tag = (row.get("Tag") or "").strip()
            if tag:
                rows[tag.lower()] = row
    return rows, header


def csv_row_for(rows, key, tag):
    for cand in (tag, key):
        if cand and cand.lower() in rows:
            return rows[cand.lower()]
    return None


# ---- the song -------------------------------------------------------------------

def convert_song(songdir, args, csv_rows, report):
    snd = b.find_ci(songdir, "SND")
    if not snd:
        report.warn("%s: no SND folder" % songdir)
        return
    pts = [f for f in os.listdir(snd) if f.lower().endswith(".pt")]
    if not pts:
        report.warn("%s: no .pt charts" % songdir)
        return
    key = (args.key or re.sub(r"[^a-z0-9@]", "", os.path.basename(os.path.normpath(songdir)).lower()))[:15]
    if not key:
        report.warn("%s: cannot derive a key; pass --key" % songdir)
        return

    # Map each DJMAX difficulty to a port (mode, tier): EZ/NM/HD/SC -> the mode's
    # NM/HD/SHD/EX (DIFF_TO_TIER); MX is dropped. Within a key-count the four map
    # to distinct tiers, and 5-key / 7-key are different modes, so no collision.
    chosen = {}     # (folder, tier) -> (rank, pt_path, keycount, mode_name, diff)
    for f in sorted(pts):
        diff, keys = chart_meta(f)
        if diff is None or keys not in KEYS_TO_MODE:
            if keys not in KEYS_TO_MODE and keys is not None:
                report.warn("%s: %d-key mode has no EZ2AC equivalent - skipped" % (f, keys))
            continue
        tier = DIFF_TO_TIER.get(diff)
        if tier is None:
            continue                # MX (and any unmapped difficulty): dropped
        mode_name, folder = KEYS_TO_MODE[keys]
        slot = (folder, tier)
        if slot not in chosen:
            chosen[slot] = (DIFF_RANK[diff], os.path.join(snd, f), keys, mode_name, diff)
    if not chosen:
        report.warn("%s: no convertible 5-key or 7-key charts" % songdir)
        return

    out_dir = os.path.join(args.out, key)
    if os.path.isdir(out_dir):
        if not args.force:
            report.warn("%s exists; --force replaces it" % out_dir)
            return
        shutil.rmtree(out_dir)
    os.makedirs(out_dir)
    report.say("%s -> %s" % (songdir, out_dir))

    row = csv_row_for(csv_rows, key, os.path.basename(os.path.normpath(songdir)))
    tag = (row.get("Tag").strip() if row else "") or key
    title = (row.get("Title").strip().replace("_", " ") if row else key) or key
    artist = (row.get("Artist") or row.get("Composer") or "").strip().replace("_", " ") if row else ""
    genre = (row.get("Genre") or "").strip() if row else ""
    bpm = (row.get("BPM") or "").strip() if row else ""

    bank = b.AudioBank(snd, out_dir, report)
    charts = []
    # per-tier level from DiscStock's DiscLevel_EZ_NM_HD_MX_SC, when present
    lvlmap = {}
    if row:
        for colkey in ("DiscLevel_EZ_NM_HD_MX_SC", "UserLevel_EZ_NM_HD_MX_SC"):
            v = row.get(colkey)
            if v and "_" in v:
                parts = v.split("_")
                if len(parts) >= 5:
                    lvlmap = dict(zip(("EZ", "NM", "HD", "MX", "SC"), parts))
                    break

    for (folder, tier), (rank, pt_path, keys, mode_name, diff) in sorted(chosen.items()):
        try:
            c = convert_chart(pt_path, tier, args.root, folder, key, out_dir, bank, report)
        except (ValueError, SystemExit) as e:
            report.warn("%s: %s" % (os.path.basename(pt_path), e))
            continue
        lvl = 0
        try:
            lvl = int(lvlmap.get(diff, "0"))
        except ValueError:
            lvl = 0
        c["mode"] = mode_name
        c["level"] = lvl
        # patch the chart .ini's level now that it is known
        ini = os.path.join(out_dir, c["stem"] + ".ini")
        if os.path.exists(ini) and lvl:
            txt = open(ini).read().replace("Level = 0", "Level = %d" % lvl, 1)
            open(ini, "w").write(txt)
        charts.append(c)
    if not charts:
        shutil.rmtree(out_dir, ignore_errors=True)
        return

    made = make_art(songdir, args.system, key, tag, title, out_dir, report)

    with open(os.path.join(out_dir, "song.ini"), "w", encoding="utf-8") as f:
        f.write("[Song]\nKey = %s\nTitle = %s\nArtist = %s\nGenre = %s\n"
                "Source = %s\nCategory = DJM\nConverter = djmax2ez 1\n\n"
                % (key, title, artist, genre,
                   os.path.basename(os.path.normpath(songdir))))
        if bpm:
            # informational only; the chart's own BPM records drive playback
            pass
        f.write("[Charts]\n")
        for c in charts:
            f.write("%s.%s = %d ; %s.ez\n" % (c["mode"], c["tier"], c["level"], c["stem"]))
        f.write("\n[Assets]\n")
        for kname, v in made.items():
            f.write("%s = %s\n" % (kname, v))
    n_ssf = len([e for e in os.listdir(out_dir) if e.endswith(".ssf")])
    report.say("  wrote %d chart(s), %d .ssf, song.ini (BGA: eyecatch still)"
               % (len(charts), n_ssf))


def main():
    ap = argparse.ArgumentParser(
        description=__doc__.split("\n\n")[0],
        formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("songdirs", nargs="+",
                    help="unpacked DJMAX song folder(s) (…/song/<key>/)")
    ap.add_argument("--root", required=True,
                    help="the EZ2AC game root (for system/<mode>/<mode>.gds)")
    ap.add_argument("--system", help="the unpacked system.pak root "
                    "(for System/Disc and System/SongName art)")
    ap.add_argument("--csv", help="Song/DiscStock.csv (title, genre, levels)")
    ap.add_argument("--out", default="userdata/songs",
                    help="package root (default userdata/songs)")
    ap.add_argument("--key", help="song key (default: from the folder; 15 max)")
    ap.add_argument("--force", action="store_true", help="replace an existing package")
    args = ap.parse_args()
    if len(args.songdirs) > 1 and args.key:
        ap.error("--key applies to one folder")
    report = b.Report()
    csv_rows, _ = load_csv(args.csv)
    for songdir in args.songdirs:
        if not os.path.isdir(songdir):
            report.warn("not a folder: %s" % songdir)
            continue
        convert_song(songdir, args, csv_rows, report)
    if report.warnings:
        print("\n%d warning(s):" % len(report.warnings))
        for w in report.warnings:
            print("  - " + w)
    return 0


if __name__ == "__main__":
    sys.exit(main())
