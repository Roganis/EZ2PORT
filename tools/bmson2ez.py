#!/usr/bin/env python3
"""bmson2ez - turn a bmson song folder into a route-3 package for the EZ2AC port.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

WHAT COMES OUT (see ../BMSON.md, section 7): one folder per song under --out,
named by the song KEY, holding everything the port needs and nothing ciphered:

    <key>/
      song.ini                         the table entry: title, artist, the
                                       charts per mode and tier, the assets
      <mode>1p-<key>[-hd|-shd|-ex].ez  plaintext EZFF (version 8 records)
      <same>.ezi                       plaintext keysound index
      <same>.ini                       [General] / [JudgmentDelta] / [GaugeUpDownRate],
                                       and [Stops] where the notes stand still
      *.ssf                            the samples, 16-bit PCM under the 18-byte header
      disc.abm  songname.abm  eyecatch.abm   the wheel's art (Final EX .abm)
      preview.ssf                      the wheel's snippet
      <bga file>                       the movie, copied (or --link)
      ez2bga.txt, ez2bga0001.png ...         pictures, layer and miss pictures (ez2/picbga.h)

Every layout here mirrors a reader in ../ez2: chart.c (EZFF), ezi.c, ssf.c,
songini.c, abm.c. If one of those changes, this file is where the writer
lives. The lane-to-track map is NOT hardcoded: it is read from the game's own
plaintext `system/<mode>/<mode>.gds`, which is why --root is required.

WHAT IS LOST, and said out loud in the report: mines, release notes and invisible
notes are dropped; a chart needing more than 2048 keysound slots is fine for
the port and flagged as too many for the original; `total` does not map to
EZ2's gauge (the defaults are written), `judge_rank` scales the windows.

Deps: Python 3.8+, ffmpeg on PATH (audio decode), Pillow (art) and numpy
(audio) - each step degrades to a warning if its dependency is missing.
"""
import argparse
import json
import math
import os
import re
import shutil
import struct
import subprocess
import sys
from collections import OrderedDict

# ---- constants that mirror ../ez2 ---------------------------------------------

TICKS_PER_QUARTER = 48        # 192 per 4/4 measure, chart.c / songini.h
# THE GRID IS PER CHART, AND 48 IS ONLY THE FLOOR. A bmson carries its notes on
# `resolution` pulses to the quarter (3840 is common); folding that onto 48
# rounds every note to half a tick, which is 5 ms at 263 BPM and 89 ms at 7.
# A soflan chart spends most of its length at the low BPM, so the fold is the
# difference between a playable chart and a broken one - "The Least 100 sec"
# (bm3-365) has 515 of its 675 notes inside a BPM-7 stretch and came out with
# 81% of them more than 100 ms from where the source puts them.
# `choose_grid` therefore keeps 48 wherever 48 is good enough (every ordinary
# chart, so nothing already converted moves) and climbs the chart's own
# divisor ladder until the worst note is inside GRID_TOLERANCE_MS. The ceiling
# is the header field: ticks-per-MEASURE is a u16 (chart.c HDR_TPM).
TPQ_MAX = 0xffff // 4          # 16383: 4 * tpq must fit the u16 header field
GRID_TOLERANCE_MS = 5.0        # worst acceptable per-note error, in ms
EZFF_VERSION = 8              # wide records: 13 bytes (chart.c record_size)
TRACK_COUNT = 64              # "64 in every modern chart"
KEYSOUND_SLOTS = 0x800        # ezi.c: the ORIGINAL's table; the port may raise it
HOLD_BIAS = 6                 # chart.c ez2_note_hold_ticks
NAME_LEN = 64

# THE AUDIO-END MARKER (end_marker). A stage ends at its chart's last record,
# and what still rings then is cut: the game's own charts are written so that
# the music is over by that record, and a converted one's last record is just
# its last note.
AUDIBLE = 52                  # int16 rms: about -56 dBFS, below it a tail is silence
AUDIBLE_BLOCK = 441           # measured over 10 ms: one stray click at the end of a
                              # file (a converted piano has one, ten seconds after its
                              # last sound) is not music
RING_RELEASE = 0.05           # seconds kept after the last audible block
MARKER_MARGIN = 0.2           # the marker sits this long after the sound's end
MARKER_SLACK = 0.25           # a sound over this soon after the last record needs none
MARKER_MAX = 8.0              # and it never holds the stage open longer than this

# abm.c kXor[5]: Final EX. {dataStart, width, height, bpp}
ABM_XOR = (0x109A, 0xCFA1, 0x51AE, 0xB18F)

# songini.h: the missing-file defaults and the shipped norm
JUDGE_DEFAULT = {"Kool": 9, "Cool": 27, "Good": 53, "Miss": 73}
GAUGE_DEFAULT = {"Cool": 0.2, "Good": 0.1, "Miss": -1.8, "Fail": -4.8}

# gds.h: the input slots. bmson x (rizu's canonical ez2 numbering) -> slot.
CANON_X_TO_SLOT = {
    1: 15, 2: 23,               # 1P / 2P scratch (15/16 and 23/24 share a lane)
    10: 17, 20: 25,             # 1P / 2P pedal
    11: 10, 12: 11, 13: 12, 14: 13, 15: 14,      # 1P keys 1-5
    21: 18, 22: 19, 23: 20, 24: 21, 25: 22,      # 2P keys 1-5
    31: 6, 32: 7, 33: 8, 34: 9,                  # effectors EF1-4 = keys 6-9
}

# rizu ChartDecoder.lua: ez2-* hint -> (port mode name, gds folder / file prefix)
MODES = OrderedDict([
    ("ez2-5k-only",    ("5KeyMix",    "5keymix")),
    ("ez2-5k-scratch", ("ScratchMix", "scratchmix")),
    ("ez2-ruby",       ("RubyMix",    "rubymix")),
    ("ez2-5k",         ("StreetMix",  "streetmix")),
    ("ez2-7k",         ("7StreetMix", "7streetmix")),
    ("ez2-10k",        ("ClubMix",    "clubmix")),
    ("ez2-14k",        ("SpaceMix",   "spacemix")),
])
PLAIN_HINTS = {"beat-5k": "ez2-5k", "beat-7k": "ez2-7k",
               "beat-10k": "ez2-10k", "beat-14k": "ez2-14k",
               "beat-5k-fp": "ez2-5k", "beat-10k-fp": "ez2-10k"}

# rizu's legacy BMS-style numbering, per hint: x -> column name
LEGACY_X = {
    "ez2-5k-only": {1: "key1", 2: "key2", 3: "key3", 4: "key4", 5: "key5"},
    "ez2-ruby": {1: "key1", 2: "key2", 3: "key3", 4: "key4", 5: "key5",
                 7: "pedal1", 8: "scratch1"},
    "ez2-5k": {1: "key1", 2: "key2", 3: "key3", 4: "key4", 5: "key5",
               7: "pedal1", 8: "scratch1"},
    "ez2-7k": {1: "key1", 2: "key2", 3: "key3", 4: "key4", 5: "key5",
               6: "key6", 7: "key7", 8: "scratch1", 9: "pedal1"},
    "ez2-10k": {1: "key1", 2: "key2", 3: "key3", 4: "key4", 5: "key5",
                7: "pedal1", 8: "scratch1",
                11: "key6", 12: "key7", 13: "key8", 14: "key9", 15: "key10",
                16: "scratch2"},
    "ez2-14k": {1: "key1", 2: "key2", 3: "key3", 4: "key4", 5: "key5",
                6: "key6", 7: "key7", 8: "scratch1",
                9: "key8", 10: "key9", 11: "key10", 12: "key11", 13: "key12",
                14: "key13", 15: "key14", 16: "scratch2"},
}
LEGACY_X["ez2-5k-scratch"] = {1: "key1", 2: "key2", 3: "key3", 4: "key4",
                              5: "key5", 8: "scratch1"}
# the foot-pedal variants put the pedal on x6 / x14
LEGACY_FP = {
    "beat-5k-fp": {1: "key1", 2: "key2", 3: "key3", 4: "key4", 5: "key5",
                   6: "pedal1", 8: "scratch1"},
    "beat-10k-fp": {1: "key1", 2: "key2", 3: "key3", 4: "key4", 5: "key5",
                    6: "pedal1", 8: "scratch1",
                    9: "key6", 10: "key7", 11: "key8", 12: "key9", 13: "key10",
                    14: "pedal1", 16: "scratch2"},
}


def column_to_slot(col, hint):
    """rizu column name -> gds input slot, per mode."""
    if col == "scratch1":
        return 15
    if col == "scratch2":
        return 23
    if col == "pedal1":
        return 17
    m = re.match(r"key(\d+)$", col)
    if not m:
        return None
    k = int(m.group(1))
    if 1 <= k <= 5:
        return 9 + k
    if hint in ("ez2-7k", "ez2-14k") and 6 <= k <= 9:
        return k                      # slots 6..9 are the effector keys
    if hint == "ez2-10k" and 6 <= k <= 10:
        return 12 + k                 # 2P keys 1-5 = slots 18..22
    if hint == "ez2-14k" and 10 <= k <= 14:
        return 8 + k
    return None


# ---- the .gds: slot -> SongTrack ------------------------------------------------

MOVIE_EXTS = (".mp4", ".webm", ".mkv", ".avi", ".wmv", ".mpg", ".mpeg", ".mov")
PICTURE_EXTS = (".png", ".jpg", ".jpeg", ".bmp")


def find_ci(directory, name):
    """A child of `directory` matching `name` case-insensitively, or None."""
    if not os.path.isdir(directory):
        return None
    low = name.lower()
    for e in os.listdir(directory):
        if e.lower() == low:
            return os.path.join(directory, e)
    return None


def load_gds_tracks(root, gds_folder):
    """{input slot: song track} from `system/<mode>/<mode>.gds`'s [Slot1]."""
    sysdir = find_ci(root, "system")
    mdir = find_ci(sysdir, gds_folder) if sysdir else None
    gds = find_ci(mdir, gds_folder + ".gds") if mdir else None
    if not gds:
        raise SystemExit("cannot find system/%s/%s.gds under %s"
                         % (gds_folder, gds_folder, root))
    slot_to_track = {}
    in_slot1 = False
    keys = None
    with open(gds, "r", encoding="latin-1") as f:
        for raw in f:
            line = raw.strip()
            if line.startswith("["):
                in_slot1 = line.lower() == "[slot1]"
                continue
            if not in_slot1:
                continue
            m = re.match(r"Key\s*=\s*(-?\d+)\s*,\s*(-?\d+)", line)
            if m:
                keys = [int(m.group(1)), int(m.group(2))]
                continue
            m = re.match(r"SongTrack\s*=\s*(\d+)", line)
            if m and keys is not None:
                for k in keys:
                    if k >= 0:
                        slot_to_track[k] = int(m.group(1))
                keys = None
    if not slot_to_track:
        raise SystemExit("no [Slot1] tracks in %s" % gds)
    return slot_to_track


# ---- bmson reading --------------------------------------------------------------

def detect_hint(info, path):
    """rizu's rule: chart_name keywords first, then mode_hint."""
    name = (str(info.get("chart_name") or "") + " " +
            os.path.basename(path)).lower()
    kw = [("7street", "ez2-7k"), ("7radio", "ez2-7k"), ("space", "ez2-14k"),
          ("club", "ez2-10k"), ("10radio", "ez2-10k"), ("ruby", "ez2-ruby"),
          ("5radio", "ez2-5k"), ("street", "ez2-5k"), ("scratch", "ez2-5k-scratch"),
          ("5key", "ez2-5k-only")]
    hint = str(info.get("mode_hint") or "").lower()
    for k, h in kw:
        if k in name:
            return h, "chart_name"
    if hint in MODES:
        return hint, "mode_hint"
    if hint in PLAIN_HINTS:
        return PLAIN_HINTS[hint], "mode_hint(legacy)"
    return None, None


TIERS = ("NM", "HD", "SHD", "EX")
TIER_WORDS = (("leggendaria", "EX"), ("insane", "EX"), ("another", "SHD"),
              ("hyper", "HD"), ("hard", "HD"), ("normal", "NM"))


def plan_tiers(folder, files):
    """{file: tier} - one chart per difficulty of a mode, ez2/bmson.c's
    plan_tiers restated: the game's own tags first, then BMS's names, then the
    lowest place free, easiest level first. A file with no place left gets
    None. Every untagged chart used to be NM, written over one another."""
    want = []
    for f in files:
        path = os.path.join(folder, f)
        try:
            with open(path, encoding="utf-8-sig") as h:
                info = json.load(h).get("info", {})
        except (OSError, ValueError):
            continue                    # convert_chart reports it
        hint = detect_hint(info, path)[0]
        if hint is None:
            continue
        text = (f + " " + str(info.get("chart_name") or "")).lower()
        word = next((t for w, t in TIER_WORDS if w in text), None)
        want.append((f, MODES[hint][0], detect_tier(info, path), word, int(info.get("level") or 0)))
    plan, used = {}, set()
    for pick in (2, 3):
        for w in want:
            if w[0] not in plan and w[pick] and (w[1], w[pick]) not in used:
                plan[w[0]] = w[pick]
                used.add((w[1], w[pick]))
    for w in sorted((w for w in want if w[0] not in plan), key=lambda w: w[4]):
        plan[w[0]] = next((t for t in TIERS if (w[1], t) not in used), None)
        used.add((w[1], plan[w[0]]))
    return plan


def detect_tier(info, path):
    """NM / HD / SHD / EX from the file name or chart_name, or None."""
    text = (os.path.basename(path) + " " + str(info.get("chart_name") or "")).lower()
    for tier, pat in (("SHD", r"(^|[^a-z])s\.?hd([^a-z]|$)"),
                      ("HD", r"(^|[^a-z])hd([^a-z]|$)"),
                      ("EX", r"(^|[^a-z])ex([^a-z]|$)"),
                      ("NM", r"(^|[^a-z])nm([^a-z]|$)")):
        if re.search(pat, text):
            return tier
    return None


def lane_map_for(hint, info):
    """x -> gds slot for this chart: canonical unless the notes say legacy."""
    mode_hint = str(info.get("mode_hint") or "").lower()
    if mode_hint in LEGACY_FP:
        cols = LEGACY_FP[mode_hint]
        return {x: column_to_slot(c, hint) for x, c in cols.items()}, "legacy-fp"
    if mode_hint.startswith("beat-"):
        cols = LEGACY_X[hint]
        return {x: column_to_slot(c, hint) for x, c in cols.items()}, "legacy"
    return dict(CANON_X_TO_SLOT), "canonical"


class Timeline(object):
    """bmson pulses -> EZ ticks, with stops folded in as gaps.

    A stop of d pulses at pulse y delays everything after y by d pulses of
    time at the BPM in force at y. Inserting d pulses into the timeline at y
    - shifting every later event by d - is the same delay to the tick, since
    those inserted pulses are traversed at that same BPM. `stopped` lists the
    gaps, and the port does not scroll through them."""

    def __init__(self, resolution, stops, tpq=TICKS_PER_QUARTER):
        self.res = float(resolution)
        self.tpq = int(tpq)
        self.stops = sorted(((int(s["y"]), int(s.get("duration", 0))) for s in stops),
                            key=lambda s: s[0])
        self.worst_err = 0.0        # in ticks

    def shift(self, y):
        d = 0
        for sy, sd in self.stops:
            if sy < y:
                d += sd
            else:
                break
        return y + d

    def tick(self, y):
        exact = self.shift(y) * self.tpq / self.res
        t = int(math.floor(exact + 0.5))
        self.worst_err = max(self.worst_err, abs(exact - t))
        return t

    def ticks(self, pulses, y=None):
        """A length in ticks. A hold's, from `y`, goes through the stops inside it."""
        if y is not None and pulses > 0:
            pulses = self.shift(y + pulses) - self.shift(y)
        exact = pulses * self.tpq / self.res
        return int(math.floor(exact + 0.5))

    def stopped(self):
        """[(tick, ticks)]: the gaps the stops became, for the .ini's [Stops], where
        the port holds the field still (../ez2/scroll.h)."""
        merged = OrderedDict()
        for y, d in self.stops:
            merged[y] = merged.get(y, 0) + d
        out, before = [], 0
        for y, d in merged.items():
            a, b = (int(math.floor(p * self.tpq / self.res + 0.5))
                    for p in (y + before, y + before + d))
            before += d
            if a >= 0 and b > a:
                out.append((a, b - a))
        return out


class Tempo(object):
    """tick -> seconds, from the (shifted) BPM points. Mirrors ez2_tempo_seconds.

    TWO POINTS ON ONE TICK ARE ONE POINT, AND IT IS THE LATER ONE. Quantising
    pulses onto a coarser grid collapses adjacent BPM events - `The Least 100
    sec` has two pairs 44 and 15 pulses apart - and this used to sort the
    collapsed pair by `(tick, bpm)`, which put the LOWER bpm second and handed
    the whole rest of the chart to the wrong tempo. The engine cannot break the
    tie either: ez2_tempo_build @chart.c qsorts on the tick alone and qsort is
    not stable, so the file must not contain the ambiguity in the first place.
    `records` is what gets written, and it carries one point per tick."""

    def __init__(self, init_bpm, points, tpq=TICKS_PER_QUARTER):
        self.tpq = int(tpq)
        self.high = [b for _, b in points if b > 1000.0]   # ez2_tempo_build drops these
        usable = [(t, b) for t, b in points if 0 < b <= 1000.0]
        merged = OrderedDict()
        for t, b in sorted(usable, key=lambda p: p[0]):
            merged[t] = float(b)                           # source order, last wins
        self.folded = len(usable) - len(merged)            # collisions, for the report
        # The header BPM is the engine's implicit point at tick 0, so a change
        # that lands there IS the header BPM rather than a second point on it.
        head = merged.pop(0, None)
        self.header_bpm = head if head else (float(init_bpm) if init_bpm else 120.0)
        self.records = list(merged.items())
        self.points = [(0, self.header_bpm)] + self.records

    def seconds(self, tick):
        sec = 0.0
        for i, (t, b) in enumerate(self.points):
            nxt = self.points[i + 1][0] if i + 1 < len(self.points) else None
            if nxt is None or tick < nxt:
                return sec + max(0, tick - t) * 60.0 / (b * self.tpq)
            sec += (nxt - t) * 60.0 / (b * self.tpq)
        return sec



def source_seconds(d):
    """The bmson's OWN note times, exactly - the thing a conversion has to
    reproduce. Pulses run at `resolution` to the quarter under the bpm_events,
    and a stop adds its duration in pulses at the BPM in force where it sits."""
    info = d.get("info") or {}
    res = float(info.get("resolution") or 240)
    pts = [(0, float(info.get("init_bpm") or 120.0))]
    pts += sorted(((int(e["y"]), float(e["bpm"])) for e in d.get("bpm_events") or []
                   if float(e["bpm"]) > 0), key=lambda p: p[0])
    stops = sorted(((int(s["y"]), int(s.get("duration", 0)))
                    for s in d.get("stop_events") or []), key=lambda s: s[0])

    def bpm_at(y):
        b = pts[0][1]
        for t, bb in pts:
            if t <= y:
                b = bb
        return b

    def sec(y):
        s = 0.0
        for i, (t, b) in enumerate(pts):
            nxt = pts[i + 1][0] if i + 1 < len(pts) else None
            if nxt is None or y < nxt:
                s += max(0, y - t) * 60.0 / (b * res)
                break
            s += (nxt - t) * 60.0 / (b * res)
        for sy, sd in stops:
            if sy < y:
                s += sd * 60.0 / (bpm_at(sy) * res)
        return s
    return sec


def bar_line_seconds(d):
    """When each BAR starts, in seconds - the bmson's own `lines`, timed.

    THE BAR GRID IS NOT A DIVISION OF THE TICK GRID. bmson carries the bar
    lines explicitly and they are not evenly spaced: `The Least 100 sec` has
    109 of them and the first are 408 pulses apart against 15360 at the end.
    Anything that counts in MEASURES - beatmania III's background schedule
    does (BM3-BGA.md 8.3) - has to read them rather than divide the length by
    a bar, which on that song put the last change 20 seconds late and two of
    them past the end of the music.

    ONE ENTRY PER LINE THE CHART LISTS, AND NOTHING ADDED. A beatmania III
    measure event IS one of these lines, and the background schedule counts
    events (bm3install.fire_times), so a bar line invented at 0 when the chart
    has none there shifts every change by one. Entry i is the (i+1)-th event.

    Falls back to a uniform 4/4 bar at the initial BPM when a chart carries no
    `lines`, which is what dividing always assumed."""
    info = d.get("info") or {}
    sec = source_seconds(d)
    # AND EVERY BAR LINE IS LISTED TWICE IN MOST OF THIS SET. 45 bars come
    # through as 89 entries (`[{y:0},{y:0},{y:15359},{y:15359},...]`), which
    # taken at face value halves every measure index and put a schedule's last
    # change at 34 s on a 68-second song - the arithmetic looking plausible is
    # exactly what makes it dangerous. One line per pulse.
    lines = sorted(set(int(l["y"]) for l in (d.get("lines") or [])))
    if lines:
        return [sec(y) for y in lines]
    bpm = float(info.get("init_bpm") or 120.0)
    res = float(info.get("resolution") or 240)
    ys = [int(n["y"]) for ch in d.get("sound_channels") or []
          for n in ch.get("notes") or []]
    last = max(ys) if ys else 0
    bar = 4.0 * res
    return [sec(int(i * bar)) for i in range(int(last / bar) + 2)]


BAR_NEAR = 0.05      # a bar this close to a whole number of beats IS that many
BAR_RUN = 0.001      # bars this close in length share one tempo (pulse noise)


WARP_EXACT_MS = 1.0  # a re-timing that moves any note further than this is not used


def warp_to_bars(d):
    """warp_to_bars_mode, re-timed when that keeps every note within
    WARP_EXACT_MS of the source, otherwise with records alone.

    Re-timing writes tempo changes at whole pulses, and at a very slow BPM a
    pulse is milliseconds: `The Least 100 sec` spends most of its length at
    BPM 7 and came out 7.5 ms adrift. Records alone move nothing - each bar
    that is not a whole number of beats gets its own - so the lines are
    exact there too; only the beat grid inside such a bar stays the
    source's."""
    out, beats, worst = warp_to_bars_mode(d, True)
    if worst > 1e-12:
        s1, s2 = source_seconds(d), source_seconds(out)
        for ch, ch2 in zip(d.get("sound_channels") or [], out.get("sound_channels") or []):
            for n, n2 in zip(ch.get("notes") or [], ch2.get("notes") or []):
                if abs(s1(int(n["y"])) - s2(int(n2["y"]))) * 1000.0 > WARP_EXACT_MS:
                    return warp_to_bars_mode(d, False)
    return out, beats, worst


def warp_to_bars_mode(d, stretch):
    """The chart re-timed so every BAR is a whole number of beats, and the
    type-4 records (beats per measure) that put the `.ez`'s measure lines on
    the source's own `lines`. Returns (new bmson, [(pulse, beats)], worst
    tempo change as a fraction). Every event keeps its time EXACTLY.

    WHY. A `.ez` draws a line every `beats * ticks_per_beat` from each type-4
    record (ez2_chart_bar_lines, m42b550), so a bar that is not a whole number
    of beats cannot be drawn where the source has it. beatmania III's are
    not, on 52 of 278 songs: its BPM is a displayed integer, and the measure
    events are where the music really is - `Rest my mind`'s bars are 3.98
    beats at the header 140, which is four beats at the song's true 140.7.
    Converted as written, the measure lines drifted half a beat off the music
    over thirty bars, and so did every beat-based effect with them.

    HOW. Consecutive bars of the same whole-beat count and length (BAR_RUN -
    the extractor rounds each event to a pulse) form a run, stretched to
    exactly that many beats with its tempo scaled by the same factor, which
    is what keeps every note's time: pulses and BPM change together. A bar
    that is NOT near a whole number of beats (`The Least 100 sec`'s 0.11) is
    left as it is and gets its own record, rounded UP, so it draws only its
    first line. A record goes wherever the count changes or the previous run
    left the grid, and always at 0, as the shipped charts do (`t0:4@0`).
    A chart whose bars are already whole beats - anything from a BMS - comes
    back unchanged apart from its records."""
    info = dict(d.get("info") or {})
    res = float(info.get("resolution") or 240)
    lines = sorted(set(int(l["y"]) for l in (d.get("lines") or [])))
    if not lines:
        return d, [], 0.0
    if lines[0] > 0:
        lines.insert(0, 0)               # the stretch before the first line is a bar too

    # runs: (start, end or None, beats, factor, near)
    runs = []
    for k in range(len(lines) - 1):
        a, b = lines[k], lines[k + 1]
        real = (b - a) / res
        beats = int(round(real))
        near = beats >= 1 and abs(real - beats) <= (BAR_NEAR * beats if stretch
                                                     else 2.0 / res)
        if not near:
            runs.append([a, b, max(1, min(255, int(math.ceil(real - 1e-9)))), 1.0, False, 1])
            continue
        prev = runs[-1] if runs else None
        if prev and prev[4] and prev[2] == beats and \
                abs((b - a) - (prev[1] - prev[0]) / prev[5]) <= BAR_RUN * (b - a) + 2:
            prev[1] = b
            prev[5] += 1
        else:
            runs.append([a, b, min(255, beats), 1.0, True, 1])
    for r in runs:
        if r[4]:
            r[3] = r[5] * r[2] * res / float(r[1] - r[0])
    # PAST THE LAST LINE the chart lists none, and the meter carries on as
    # the last whole-beat run had it - never as an odd bar's rounded-up count.
    tail = next((r for r in reversed(runs) if r[4]), [0, None, 4, 1.0, True, 1])
    runs.append([lines[-1], None, tail[2], tail[3] if runs and runs[-1][4] else 1.0,
                 True, 1])                                     # open-ended

    starts, wstarts = [], []
    w = 0.0
    for r in runs:
        starts.append(r[0])
        wstarts.append(w)
        if r[1] is not None:
            w += (r[1] - r[0]) * r[3]

    def run_at(y):
        lo, hi = 0, len(starts) - 1
        while lo < hi:
            mid = (lo + hi + 1) // 2
            if starts[mid] <= y:
                lo = mid
            else:
                hi = mid - 1
        return lo

    def W(y):
        i = run_at(y)
        return wstarts[i] + (y - starts[i]) * runs[i][3]

    def f_at(y):
        return runs[run_at(y)][3]

    worst = max(abs(r[3] - 1.0) for r in runs)
    out = dict(d)
    if worst > 1e-12:
        init = float(info.get("init_bpm") or 120.0)
        src = sorted(((int(e["y"]), float(e["bpm"])) for e in d.get("bpm_events") or []
                      if float(e["bpm"]) > 0), key=lambda p: p[0])

        def bpm_at(y):
            b = init
            for t, bb in src:
                if t <= y:
                    b = bb
                else:
                    break
            return b

        info["init_bpm"] = init * f_at(0)
        out["info"] = info
        evs, last = [], info["init_bpm"]
        for y in sorted(set([t for t, _ in src] + [r[0] for r in runs])):
            if y == 0:
                continue
            b = bpm_at(y) * f_at(y)
            if abs(b - last) > 1e-9 * last:
                evs.append({"y": int(round(W(y))), "bpm": b})
                last = b
        out["bpm_events"] = evs
        out["stop_events"] = [dict(e, y=int(round(W(int(e["y"])))),
                                   duration=int(round(int(e.get("duration", 0)) *
                                                      f_at(int(e["y"])))))
                              for e in d.get("stop_events") or []]
        out["lines"] = [{"y": int(round(W(y)))} for y in lines]

        def move(n):
            y = int(n["y"])
            m = dict(n, y=int(round(W(y))))
            if n.get("l"):
                m["l"] = int(round(W(y + int(n["l"])))) - m["y"]
            return m
        for key in ("sound_channels", "mine_channels", "key_channels"):
            if d.get(key):
                out[key] = [dict(ch, notes=[move(n) for n in ch.get("notes") or []])
                            for ch in d[key]]

    beats, prev = [], None
    for i, r in enumerate(runs):
        if i > 0 and prev is not None and prev[4] and r[2] == prev[2]:
            prev = r
            continue                     # still on the grid the last record set
        beats.append((int(round(wstarts[i])), r[2]))
        prev = r
    if beats and beats[0][0] != 0:
        beats.insert(0, (0, 4))
    return out, beats, worst


def beats_record(tick, beats):
    return struct.pack("<IBB", tick, 4, beats) + b"\0" * 7


def grid_ladder(res):
    """The tick grids worth trying, ascending: the multiples of 48 that divide
    the chart's EXACT grid, lcm(48, resolution). Every rung is a whole number
    of source pulses per tick where the source divides evenly, and the top rung
    is lossless. Rungs past the u16 header field are not offered."""
    res = max(1, int(res))
    exact = TICKS_PER_QUARTER * res // math.gcd(TICKS_PER_QUARTER, res)
    k = exact // TICKS_PER_QUARTER
    fs = sorted(f for f in range(1, k + 1) if k % f == 0) if k <= 4096 else [1, k]
    return [v for v in (TICKS_PER_QUARTER * f for f in fs) if v <= TPQ_MAX]


def choose_grid(d, res, stops, report):
    """Pick the chart's ticks-per-quarter: the lowest rung whose worst note
    lands inside GRID_TOLERANCE_MS of where the source puts it, and whose
    holds still fit the record's u16 length. 48 for anything ordinary."""
    ys, holds = [], [(0, 0)]
    for ch in d.get("sound_channels") or []:
        for n in ch.get("notes") or []:
            ys.append(int(n["y"]))
            holds.append((int(n.get("l") or 0), int(n["y"])))
    if not ys:
        return TICKS_PER_QUARTER, 0.0
    exact = source_seconds(d)
    want = {y: exact(y) for y in set(ys)}
    bpms = [(int(e["y"]), float(e["bpm"])) for e in d.get("bpm_events") or []]
    init = float((d.get("info") or {}).get("init_bpm") or 120.0)
    fits, worst_of = None, {}
    for tpq in grid_ladder(res):
        tl = Timeline(res, stops, tpq)
        if max(tl.ticks(l, y) for l, y in holds) + HOLD_BIAS > 0xffff:
            break                      # and every rung above it is worse
        fits = tpq
        tempo = Tempo(init, [(tl.tick(y), b) for y, b in bpms], tpq)
        got = {y: tempo.seconds(t) for y, t in ((y, tl.tick(y)) for y in want)}
        worst = max(abs(got[y] - want[y]) for y in want) * 1000.0
        worst_of[tpq] = worst
        if worst <= GRID_TOLERANCE_MS:
            if tpq != TICKS_PER_QUARTER:
                report.say("    tick grid raised to %d/quarter (%d a measure): "
                           "48 left the worst note %.0f ms out, this leaves %.1f"
                           % (tpq, tpq * 4, worst_of[TICKS_PER_QUARTER], worst))
            return tpq, worst
    tpq = fits if fits else TICKS_PER_QUARTER
    if fits and fits * 2 <= TPQ_MAX:
        why = "a finer one would overflow a hold's u16 length"
    elif fits:
        why = "a finer one would overflow the u16 ticks-per-measure field"
    else:
        why = "even 48 a quarter overflows a hold's u16 length"
    report.warn("no tick grid reproduces this chart: the worst note is %.0f ms "
                "out at %d/quarter, and %s" % (worst_of.get(tpq, 0.0), tpq, why))
    return tpq, worst_of.get(tpq, 0.0)


# ---- audio ----------------------------------------------------------------------

RATE = 44100
CHANNELS = 2


class AudioBank(object):
    """Decoded samples, sliced on demand, written as .ssf."""

    def __init__(self, src_dir, out_dir, report):
        self.src_dir = src_dir
        self.out_dir = out_dir
        self.report = report
        self.cache = {}
        self.written = {}
        self.audible = {}           # slice name -> seconds until it falls silent
        try:
            import numpy
            self.np = numpy
        except ImportError:
            self.np = None
            report.warn("numpy missing: samples are NOT converted")

    def decode(self, name):
        if name in self.cache:
            return self.cache[name]
        path = find_ci(self.src_dir, name)
        if path is None:
            # bmson names may carry the wrong extension (.wav for an .ogg)
            stem = os.path.splitext(name)[0]
            for ext in (".ogg", ".wav", ".flac", ".mp3"):
                path = find_ci(self.src_dir, stem + ext)
                if path:
                    break
        pcm = None
        if path and self.np is not None:
            try:
                raw = subprocess.run(
                    ["ffmpeg", "-v", "error", "-i", path, "-f", "s16le",
                     "-ac", str(CHANNELS), "-ar", str(RATE), "-"],
                    check=True, stdout=subprocess.PIPE).stdout
                pcm = self.np.frombuffer(raw, dtype=self.np.int16).reshape(-1, CHANNELS)
            except (OSError, subprocess.CalledProcessError) as e:
                self.report.warn("ffmpeg failed on %s: %s" % (name, e))
        elif path is None:
            self.report.warn("sample missing: %s" % name)
        self.cache[name] = pcm
        return pcm

    def slice_file(self, name, start_s, end_s):
        """The .ssf (base name) holding [start_s, end_s) of `name`; end None = rest."""
        if not name:
            # a channel with no file: the notes are real, the sound is silence
            if "silence.wav" not in self.written.values():
                write_ssf(os.path.join(self.out_dir, "silence.ssf"), b"\0" * (CHANNELS * 2 * 64))
                self.written[("", 0, None)] = "silence.wav"
            return "silence.wav"
        key = (name, round(start_s * 1000), None if end_s is None else round(end_s * 1000))
        if key in self.written:
            return self.written[key]
        stem = re.sub(r"[^A-Za-z0-9_\-]", "_", os.path.splitext(name)[0])[:40]
        if key[1] == 0 and key[2] is None:
            base = stem
        else:
            base = "%s_%d_%s" % (stem, key[1], "end" if key[2] is None else key[2])
        # UNIQUE WITHOUT REGARD TO CASE, as ez2/bmson.c's: `LH_1` and `lh.1` are
        # one file on Windows, and two long names can be one after the cut
        taken = {w[:-4].lower() for w in self.written.values()}
        want, n = base, 1
        while want.lower() in taken:
            n += 1
            want = "%s~%d" % (base, n)
        base = want
        pcm = self.decode(name)
        if pcm is not None:
            a = int(start_s * RATE)
            b = len(pcm) if end_s is None else min(len(pcm), int(end_s * RATE))
            seg = pcm[a:b] if a < b else pcm[0:0]
            write_ssf(os.path.join(self.out_dir, base + ".ssf"), seg.tobytes())
            self.audible[base + ".wav"] = audible_seconds(self.np, seg)
        self.written[key] = base + ".wav"      # the .ezi spells .wav; ez2_ezi_resolve swaps
        return base + ".wav"


def audible_seconds(np, pcm):
    """Seconds until a sample falls silent, a silent tail left out."""
    if not len(pcm):
        return 0.0
    power = np.add.reduceat((pcm.astype(np.int64) ** 2).sum(axis=1),
                            np.arange(0, len(pcm), AUDIBLE_BLOCK))
    loud = np.flatnonzero(power > AUDIBLE * AUDIBLE * AUDIBLE_BLOCK * CHANNELS)
    if not len(loud):
        return 0.0
    return min(len(pcm), (int(loud[-1]) + 1) * AUDIBLE_BLOCK) / float(RATE) + RING_RELEASE


def write_ssf(path, pcm_bytes, channels=CHANNELS, rate=RATE, bits=16):
    """ssf.c: channels u16, rate u32, byte_rate u32, block_align u16, bits u16,
    data_bytes u32, then the PCM. No magic; the fields must agree."""
    align = channels * bits // 8
    hdr = struct.pack("<HIIHHI", channels, rate, rate * align, align, bits, len(pcm_bytes))
    with open(path, "wb") as f:
        f.write(hdr)
        f.write(pcm_bytes)


# ---- EZFF writing ---------------------------------------------------------------

def name_field(s):
    b = s.encode("latin-1", "replace")[:NAME_LEN - 1]
    return b + b"\0" * (NAME_LEN - len(b))


def note_record(tick, key_index, hold_ticks):
    length = hold_ticks + HOLD_BIAS if hold_ticks > 0 else 0
    if length > 0xffff:
        length = 0xffff        # choose_grid keeps holds inside the field; a
                               # chart that still overflows loses the tail, not
                               # the note, and not the rest of the record
    # tick u32, type, key u16, velocity, pan, kind, length u16 = 12 bytes; the
    # version-8 record is 5 + 8 = 13 (chart.c record_size), one pad byte.
    return struct.pack("<IBHBBBH", tick, 1, key_index, 127, 64, 0, length) + b"\0"


def bpm_record(tick, bpm):
    return struct.pack("<IBf", tick, 3, bpm) + b"\0" * 4


def end_marker(tempo, last_tick, tail_tick, ring_end):
    """The tick of the silent record that keeps the stage open until the music
    is over, or None when it already is. `last_tick` is the chart's last
    record, `tail_tick` the end of its longest-running hold (the stage ends at
    a hold's START, so a tail needs the room as well), `ring_end` the second
    the last sound falls silent. bmson.c's end_marker says the same."""
    last = tempo.seconds(last_tick)
    tail = tempo.seconds(tail_tick)
    end = max(ring_end, tail)
    if end <= last + MARKER_SLACK:
        return None
    at = min(end + MARKER_MARGIN, max(last + MARKER_MAX, tail))
    t0, bpm = tempo.points[-1]          # no tempo change comes after the last record
    return t0 + int(math.ceil((at - tempo.seconds(t0)) * bpm * tempo.tpq / 60.0 - 1e-6))


def write_ezff(path, title, bpm, tracks, total_ticks, tpq=TICKS_PER_QUARTER):
    """chart.c's layout, inverted: 0x96 header, then per track a 0x4e header
    ("EZTR", name at +6, ticks u32 at +0x46, bytes u32 at +0x4a) and the
    fixed-width records."""
    hdr = bytearray(0x96)
    hdr[0:4] = b"EZFF"
    hdr[5] = EZFF_VERSION
    hdr[0x06:0x46] = name_field(title)
    hdr[0x46:0x86] = name_field("")
    struct.pack_into("<H", hdr, 0x86, 4 * tpq)
    struct.pack_into("<f", hdr, 0x88, float(bpm))
    struct.pack_into("<H", hdr, 0x8c, TRACK_COUNT)
    struct.pack_into("<I", hdr, 0x8e, total_ticks)
    struct.pack_into("<f", hdr, 0x92, float(bpm))
    with open(path, "wb") as f:
        f.write(hdr)
        for t in range(TRACK_COUNT):
            recs = tracks.get(t, [])
            recs.sort(key=lambda r: r[0])
            body = b"".join(r[1] for r in recs)
            last = recs[-1][0] if recs else 0
            th = bytearray(0x4e)
            th[0:4] = b"EZTR"
            th[0x06:0x46] = name_field("track%02d" % t)
            struct.pack_into("<I", th, 0x46, last)
            struct.pack_into("<I", th, 0x4a, len(body))
            f.write(th)
            f.write(body)


# ---- art -------------------------------------------------------------------------

def write_abm(path, image):
    """A 24-bit bottom-up BMP with "AW" for "BM" and the four header fields
    XORed with the Final EX masks (abm.c kXor[5], OFF_DATASTART/WIDTH/HEIGHT/BPP)."""
    w, h = image.size
    rgb = image.convert("RGB")
    row = w * 3
    pad = (4 - row % 4) % 4
    pixels = bytearray()
    px = rgb.load()
    for y in range(h - 1, -1, -1):
        for x in range(w):
            r, g, b = px[x, y]
            pixels += bytes((b, g, r))
        pixels += b"\0" * pad
    data_start = 0x36
    hdr = bytearray(0x36)
    hdr[0:2] = b"AW"
    struct.pack_into("<I", hdr, 2, data_start + len(pixels))
    struct.pack_into("<I", hdr, 0x0a, data_start ^ ABM_XOR[0])
    struct.pack_into("<I", hdr, 0x0e, 40)
    struct.pack_into("<I", hdr, 0x12, w ^ ABM_XOR[1])
    struct.pack_into("<I", hdr, 0x16, h ^ ABM_XOR[2])
    struct.pack_into("<H", hdr, 0x1a, 1)
    struct.pack_into("<I", hdr, 0x1c, 24 ^ ABM_XOR[3])
    struct.pack_into("<I", hdr, 0x22, len(pixels))
    with open(path, "wb") as f:
        f.write(hdr)
        f.write(pixels)


def round_disc(img):
    """The wheel's disc is a CIRCLE: every shipped `system/disc/*.abm` is a
    256x256 square whose art fills a radius-125 circle and whose corners are
    the key colour, exact black, which the engine drops (abm.c). Pure black
    inside the circle would be dropped too, so the art's own black is lifted
    to (1,1,1) - opaque under an exact key, invisible to the eye."""
    px = img.load()
    w, h = img.size
    cx, cy, r = (w - 1) / 2.0, (h - 1) / 2.0, 125.0
    for y in range(h):
        for x in range(w):
            if (x - cx) ** 2 + (y - cy) ** 2 > r * r:
                px[x, y] = (0, 0, 0)
            elif px[x, y] == (0, 0, 0):
                px[x, y] = (1, 1, 1)
    return img


def make_art(src_dir, info, out_dir, report):
    try:
        from PIL import Image, ImageDraw, ImageFont
    except ImportError:
        report.warn("Pillow missing: no disc / songname / eyecatch art")
        return {}
    made = {}

    def load(name):
        if not name:
            return None
        p = find_ci(src_dir, name)
        if not p:
            report.warn("image missing: %s" % name)
            return None
        try:
            return Image.open(p).convert("RGB")
        except OSError as e:
            report.warn("cannot read %s: %s" % (name, e))
            return None

    # bmson's eyecatch_image is the BMS stagefile - the jacket - and its
    # title_image the title card; the wheel's disc wants the jacket.
    jacket = load(info.get("eyecatch_image")) or load(info.get("title_image")) \
        or load(info.get("back_image"))
    if jacket:
        # the wheel's disc is 256x256; centre-crop to square, then fit
        w, h = jacket.size
        s = min(w, h)
        disc = jacket.crop(((w - s) // 2, (h - s) // 2, (w - s) // 2 + s, (h - s) // 2 + s))
        write_abm(os.path.join(out_dir, "disc.abm"), round_disc(disc.resize((256, 256), Image.LANCZOS)))
        made["Disc"] = "disc.abm"
        # the splash before the stage: 1024x512 like the shipped ones, whose
        # picture is the top-left 640x480 (the screen) and black outside it.
        # Fitted whole, proportions kept; the loading picture comes first, as
        # title_image is often a thin banner.
        eye = load(info.get("eyecatch_image")) or load(info.get("back_image")) or jacket
        w, h = eye.size
        k = min(640.0 / w, 480.0 / h)
        fw, fh = max(1, int(round(w * k))), max(1, int(round(h * k)))
        page = Image.new("RGB", (1024, 512), (0, 0, 0))
        page.paste(eye.resize((fw, fh), Image.LANCZOS), ((640 - fw) // 2, (480 - fh) // 2))
        write_abm(os.path.join(out_dir, "eyecatch.abm"), page)
        made["Eyecatch"] = "eyecatch.abm"
    # the title PLATE is art the wheel draws, not a string. The shipped ones
    # are a bold sans, white, antialiased, RIGHT-aligned with the ink ending
    # at x=246, nine-pixel capitals on a baseline at row 23 - so: the closest
    # bold sans on the machine (EZ2_TITLE_FONT names one), sized by its
    # capital height, squeezed to fit a long title. Black is the colour key.
    plate = Image.new("RGB", (256, 32), (0, 0, 0))
    draw = ImageDraw.Draw(plate)
    font = None
    cands = [os.environ.get("EZ2_TITLE_FONT", "")] + [
        "/usr/share/fonts/TTF/Roboto-Bold.ttf", "/usr/share/fonts/roboto/Roboto-Bold.ttf",
        "/usr/share/fonts/truetype/roboto/unhinted/Roboto-Bold.ttf",
        "/usr/share/fonts/TTF/OpenSans-Bold.ttf", "/usr/share/fonts/truetype/open-sans/OpenSans-Bold.ttf",
        "/usr/share/fonts/liberation/LiberationSans-Bold.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
        "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf", "/usr/share/fonts/dejavu/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        "C:\\Windows\\Fonts\\arialbd.ttf", "C:\\Windows\\Fonts\\segoeuib.ttf"]
    title = str(info.get("title") or "")
    for cand in cands:
        if cand and os.path.exists(cand):
            # size for a nine-pixel capital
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
    write_abm(os.path.join(out_dir, "songname.abm"), plate)
    made["Songname"] = "songname.abm"
    return made


# ---- the report -----------------------------------------------------------------

class Report(object):
    def __init__(self):
        self.lines = []
        self.warnings = []

    def say(self, s):
        self.lines.append(s)
        print(s)

    def warn(self, s):
        self.warnings.append(s)
        print("  ! " + s)


# ---- one chart ------------------------------------------------------------------

def convert_chart(path, root, key, out_dir, bank, report, judge_scale, tier):
    with open(path, "r", encoding="utf-8-sig") as f:
        d = json.load(f)
    info = d.get("info", {})
    hint, how = detect_hint(info, path)
    if hint is None:
        report.warn("%s: no EZ2 mode in chart_name or mode_hint (%r) - skipped"
                    % (os.path.basename(path), info.get("mode_hint")))
        return None
    mode_name, folder = MODES[hint]
    if tier is None:
        report.warn("%s: %s already has its four difficulties - not converted"
                    % (os.path.basename(path), mode_name))
        return None
    slot_to_track = load_gds_tracks(root, folder)
    x_to_slot, numbering = lane_map_for(hint, info)
    report.say("  %s -> %s %s (%s, %s lanes)" % (os.path.basename(path), mode_name, tier, how, numbering))

    res = int(info.get("resolution") or 240)
    d, bar_beats, warp = warp_to_bars(d)
    info = d.get("info", {})
    if warp > 1e-12:
        report.say("    bars re-timed to whole beats: tempo moved by up to %.2f%%, "
                   "%d beats-per-measure record(s)" % (warp * 100.0, len(bar_beats)))
    elif len(bar_beats) > 1 or (bar_beats and bar_beats[0][1] != 4):
        report.say("    %d beats-per-measure record(s)" % len(bar_beats))
    tpq, _grid_err = choose_grid(d, res, d.get("stop_events") or [], report)
    tl = Timeline(res, d.get("stop_events") or [], tpq)
    if tl.stops:
        report.say("    %d stop(s): the notes stand still there" % len(tl.stops))

    # tempo points on the shifted tick grid
    bpm_points = [(tl.tick(int(e["y"])), float(e["bpm"])) for e in d.get("bpm_events") or []]
    tempo = Tempo(float(info.get("init_bpm") or 120.0), bpm_points, tpq)
    init_bpm = tempo.header_bpm
    if tempo.high:
        report.warn("%d BPM change(s) above 1000 dropped: ez2_tempo_build ignores them"
                    % len(tempo.high))
    if tempo.folded:
        report.warn("%d BPM change(s) share a tick with the next one and were "
                    "folded into it" % tempo.folded)

    # tracks: key lanes from the .gds, everything else is an auto track
    used = set(slot_to_track.values())
    auto_tracks = [t for t in range(20, TRACK_COUNT) if t not in used] + \
                  [t for t in range(0, 20) if t not in used]
    tracks = {}
    auto_busy = {}          # tick -> set of auto tracks holding a note there
    keysounds = OrderedDict()   # .wav name -> slot index (1-based)
    dropped = {"mine": 0, "up": 0, "invisible": 0, "unmapped": 0}
    stats = {"notes": 0, "holds": 0, "auto": 0, "slices": 0}
    unmapped_x = set()
    ring_end, ring_name = 0.0, ""       # when the last sound falls silent, and whose it is
    tail_tick = 0

    def slot_for(name):
        if name not in keysounds:
            keysounds[name] = len(keysounds) + 1
        return keysounds[name]

    for ch in d.get("sound_channels") or []:
        name = ch.get("name") or ""
        notes = sorted(ch.get("notes") or [], key=lambda n: int(n["y"]))
        # each note plays [offset, next note's time) of the sample: offset 0 for
        # a fresh hit, the elapsed time since the last fresh hit for `c: true`
        times = [tempo.seconds(tl.tick(int(n["y"]))) for n in notes]
        notes = [n for n in notes if not n.get("up")]
        dropped["up"] += len(ch.get("notes") or []) - len(notes)
        times = [tempo.seconds(tl.tick(int(n["y"]))) for n in notes]
        # WHICH SLICE A NOTE PLAYS. bmson: a note plays its channel's sample
        # from 0 (fresh) or from where the previous playback had got to
        # (`c`), until the channel's next note. In the engine a retrigger of
        # the same file cuts the previous copy by itself, so a fresh hit
        # followed by another fresh hit is the whole file, unsliced. A cut is
        # only needed where the NEXT note continues (it is a different file,
        # so the previous copy would ring on), and a continuation is always
        # its own [offset, next) slice.
        last_fresh = None
        for i, n in enumerate(notes):
            x = int(n.get("x") or 0)
            t_now = times[i]
            if n.get("c") and last_fresh is not None:
                start = t_now - last_fresh
            else:
                start = 0.0
                last_fresh = t_now
            nxt_cont = i + 1 < len(notes) and bool(notes[i + 1].get("c"))
            if start == 0.0 and not nxt_cont:
                fname = bank.slice_file(name, 0.0, None)
            else:
                end = None
                if i + 1 < len(notes):
                    end = max(start + 0.0005, start + (times[i + 1] - t_now))
                fname = bank.slice_file(name, start, end)
                stats["slices"] += 1
            idx = slot_for(fname)
            tick = tl.tick(int(n["y"]))
            hold = tl.ticks(int(n.get("l") or 0), int(n["y"]))
            if t_now + bank.audible.get(fname, 0.0) > ring_end:
                ring_end, ring_name = t_now + bank.audible.get(fname, 0.0), name
            if x == 0:
                track = None
                for t in auto_tracks:
                    if tick not in auto_busy.get(t, ()):
                        track = t
                        break
                if track is None:
                    track = auto_tracks[0]
                auto_busy.setdefault(track, set()).add(tick)
                stats["auto"] += 1
                tracks.setdefault(track, []).append((tick, note_record(tick, idx, 0)))
                continue
            slot = x_to_slot.get(x)
            track = slot_to_track.get(slot) if slot is not None else None
            if track is None:
                dropped["unmapped"] += 1
                unmapped_x.add(x)
                # keep the sound: it plays as an auto note
                t2 = auto_tracks[0]
                tracks.setdefault(t2, []).append((tick, note_record(tick, idx, 0)))
                continue
            stats["notes"] += 1
            if hold > 0:
                stats["holds"] += 1
                tail_tick = max(tail_tick, tick + hold)
            tracks.setdefault(track, []).append((tick, note_record(tick, idx, hold)))

    for _ in d.get("mine_channels") or []:
        dropped["mine"] += 1
    for _ in d.get("key_channels") or []:
        dropped["invisible"] += 1

    for tick, bpm in tempo.records:
        tracks.setdefault(0, []).append((tick, bpm_record(tick, bpm)))
    for y, b in bar_beats:
        tick = tl.tick(y)
        tracks.setdefault(0, []).append((tick, beats_record(tick, b)))

    total = 0
    for recs in tracks.values():
        for tick, _ in recs:
            total = max(total, tick)
    marker = end_marker(tempo, total, tail_tick, ring_end)
    if marker is not None:
        # a repeat of the tempo in force: no sound, no change, only a last record
        tracks.setdefault(0, []).append((marker, bpm_record(marker, tempo.points[-1][1])))
        added = tempo.seconds(marker) - tempo.seconds(total)
        report.say("    audio-end marker: +%.2f s (%s)%s"
                   % (added, ring_name if ring_end >= tempo.seconds(tail_tick) else "a hold's tail",
                      ", capped at %g s" % MARKER_MAX
                      if ring_end > tempo.seconds(marker) else ""))
        total = marker
    suffix = {"NM": "", "HD": "-hd", "SHD": "-shd", "EX": "-ex"}[tier]
    stem = "%s1p-%s%s" % (folder, key, suffix)
    write_ezff(os.path.join(out_dir, stem + ".ez"), str(info.get("title") or key),
               init_bpm, tracks, total + tpq, tpq)

    with open(os.path.join(out_dir, stem + ".ezi"), "w", encoding="latin-1", errors="replace") as f:
        for name, idx in keysounds.items():
            f.write("%d 1 %s\n" % (idx, name))

    level = int(info.get("level") or 0)
    jr = float(info.get("judge_rank") or 100.0) / 100.0 * judge_scale
    with open(os.path.join(out_dir, stem + ".ini"), "w") as f:
        f.write("[General]\nLevel = %d\nMeasureScale = 1.6\n\n" % level)
        f.write("[JudgmentDelta]\n")
        for k in ("Kool", "Cool", "Good", "Miss"):
            f.write("%s = %d\n" % (k, max(1, int(round(JUDGE_DEFAULT[k] * jr)))))
        f.write("\n[GaugeUpDownRate]\n")
        for k in ("Cool", "Good", "Miss", "Fail"):
            f.write("%s = %g\n" % (k, GAUGE_DEFAULT[k]))
        stopped = tl.stopped()
        if stopped:
            f.write("\n[Stops]\n")
            f.writelines("%d = %d\n" % s for s in stopped)

    report.say("    notes %d (holds %d), auto %d, keysound slots %d, "
               "grid %d/quarter, worst rounding %.3f tick (%.1f ms)"
               % (stats["notes"], stats["holds"], stats["auto"], len(keysounds),
                  tpq, tl.worst_err, _grid_err))
    if len(keysounds) > KEYSOUND_SLOTS:
        report.warn("%d keysound slots: over the original's 0x800 (the port can be raised)"
                    % len(keysounds))
    if unmapped_x:
        report.warn("%d note(s) on lanes this mode does not have (x=%s) play as auto notes"
                    % (dropped["unmapped"], sorted(unmapped_x)))
    for k in ("mine", "up", "invisible"):
        if dropped[k]:
            report.warn("%d %s note(s) dropped: EZ2AC has none" % (dropped[k], k))
    if info.get("total") not in (None, "", 100, 100.0):
        report.warn("bmson total=%s ignored: EZ2's gauge starts full and fails at zero, "
                    "the defaults are written" % info.get("total"))
    return {"mode": mode_name, "tier": tier, "level": level, "stem": stem,
            "info": info, "bga": d.get("bga") or {}, "tempo": tempo, "tl": tl, "bmson": d}


# ---- the song -------------------------------------------------------------------

def song_key_for(folder, override):
    if override:
        k = override
    else:
        k = re.sub(r"[^a-z0-9]", "", os.path.basename(os.path.normpath(folder)).lower())
    if not k:
        raise SystemExit("cannot derive a song key from %r; pass --key" % folder)
    return k[:15]


PREVIEW_SECONDS = 20.0        # the shipped system/preview/*.ssf run 18-20 s
PREVIEW_FADE = 1.0            # rizu KeysoundPreview.fadeTime
PREROLL_MIN = 20.0            # rizu prerollThreshold: a sample this long is background


def channel_events(d, tl, tempo):
    """Every note of every sound channel as (t, name, start, end): the sample
    offset it plays from and where it is cut (None = plays out). The same
    rule convert_chart uses for its slices, restated over seconds."""
    out = []
    for ch in d.get("sound_channels") or []:
        name = ch.get("name") or ""
        if not name:
            continue
        notes = sorted((n for n in (ch.get("notes") or []) if not n.get("up")),
                       key=lambda n: int(n["y"]))
        times = [tempo.seconds(tl.tick(int(n["y"]))) for n in notes]
        last_fresh = None
        for i, n in enumerate(notes):
            t = times[i]
            if n.get("c") and last_fresh is not None:
                start = t - last_fresh
            else:
                start = 0.0
                last_fresh = t
            end = None
            if i + 1 < len(notes):
                end = start + max(0.0005, times[i + 1] - t)
            out.append((t, name, start, end))
    out.sort(key=lambda e: e[0])
    return out


def make_preview(charts, bank, out_dir, src_dir, info, report):
    """`preview_music` if it exists; else a mixdown built the way rizu's
    KeysoundPreview plays a chart in its song select (sphere/ui/keysound_plan.lua):
    EVERY note's sound, playable and backing alike, over a window that starts a
    quarter of the way into the song (aligned to the next note), with long
    background samples that were already sounding at the window start seeked
    in as prerolls, and a one-second fade at both edges."""
    pm = info.get("preview_music")
    if pm and find_ci(src_dir, pm):
        pcm = bank.decode(pm)
        if pcm is not None:
            write_ssf(os.path.join(out_dir, "preview.ssf"), pcm[:int(RATE * 30)].tobytes())
            return "preview.ssf"
    if bank.np is None or not charts:
        return None
    np = bank.np
    c = charts[0]
    events = channel_events(c["bmson"], c["tl"], c["tempo"])
    if not events:
        return None
    first_t, last_t = events[0][0], events[-1][0]
    want = first_t + (last_t - first_t) * 0.25
    win_start = next((e[0] for e in events if e[0] >= want), first_t)
    win_end = win_start + PREVIEW_SECONDS
    frames = int(RATE * PREVIEW_SECONDS)
    mix = np.zeros((frames, CHANNELS), dtype=np.int64)
    placed = prerolls = 0

    def put(at_s, pcm, start_s, end_s):
        a0 = int(start_s * RATE)
        a1 = len(pcm) if end_s is None else min(len(pcm), int(end_s * RATE))
        if a1 <= a0:
            return 0
        seg = pcm[a0:a1]
        o = int(at_s * RATE)
        if o < 0:
            seg = seg[-o:]
            o = 0
        seg = seg[:frames - o]
        if len(seg) <= 0:
            return 0
        mix[o:o + len(seg)] += seg
        return 1

    # the window's own notes
    for t, name, start, end in events:
        if t < win_start:
            continue
        if t >= win_end:
            break
        pcm = bank.decode(name)
        if pcm is None:
            continue
        placed += put(t - win_start, pcm, start, end)
    # prerolls: per sample, the latest hit before the window whose sound is
    # still running at the window start and is long enough to be background
    latest = {}
    for t, name, start, end in events:
        if t >= win_start:
            break
        latest[name] = (t, start, end)
    for name, (t, start, end) in latest.items():
        pcm = bank.decode(name)
        if pcm is None:
            continue
        length = len(pcm) / float(RATE)
        if length < PREROLL_MIN:
            continue
        sound_end = t + ((end if end is not None else length) - start)
        if sound_end <= win_start:
            continue
        placed += put(t - win_start, pcm, start, end)   # negative offset: seeked in
        prerolls += 1
    if placed == 0:
        return None
    # fades and level
    fade = int(RATE * PREVIEW_FADE)
    ramp = np.linspace(0.0, 1.0, fade)[:, None]
    mix[:fade] = (mix[:fade] * ramp).astype(np.int64)
    mix[-fade:] = (mix[-fade:] * ramp[::-1]).astype(np.int64)
    peak = int(np.abs(mix).max()) or 1
    if peak > 32000:
        mix = (mix * (32000.0 / peak)).astype(np.int64)
    write_ssf(os.path.join(out_dir, "preview.ssf"), mix.astype(np.int16).tobytes())
    report.say("  preview: %d s from %.1f s in, %d notes and %d background preroll(s)"
               % (int(PREVIEW_SECONDS), win_start, placed - prerolls, prerolls))
    return "preview.ssf"


def convert_song(folder, args, report):
    files = sorted(f for f in os.listdir(folder) if f.lower().endswith(".bmson")
                   and not f.startswith("__"))
    if not files:
        report.warn("%s: no .bmson" % folder)
        return
    key = song_key_for(folder, args.key)
    sound = find_ci(args.root, "sound")
    if sound and find_ci(sound, key):
        report.warn("key %r collides with a shipped song folder; pass --key" % key)
        if not args.force:
            return
    final = os.path.join(args.out, key)
    if os.path.isdir(final) and not args.force:
        report.warn("%s exists; --force replaces it" % final)
        return
    # A PACKAGE MAY BE A SYMLINK INTO THE CONFIG DIRECTORY, which is the
    # arrangement BM3-BGA.md section 9 describes: what it points at is what
    # is replaced, and the link stays where the game found it.
    real = os.path.realpath(final)
    if real == os.path.realpath(folder):
        report.warn("%s is the song itself; pass another --out or --key" % final)
        return
    # CONVERTED BESIDE THE OLD ONE, which goes only once the new one is whole:
    # --force used to delete it first, and a conversion that then failed left
    # nothing.
    out_dir = real + ".new"
    if os.path.isdir(out_dir):
        shutil.rmtree(out_dir)          # an interrupted run's
    os.makedirs(out_dir)
    try:
        if convert_into(folder, files, key, out_dir, args, report, final):
            if os.path.isdir(real):
                shutil.rmtree(real)
            os.rename(out_dir, real)
    finally:
        if os.path.isdir(out_dir):
            shutil.rmtree(out_dir)


def convert_into(folder, files, key, out_dir, args, report, final):
    """The package, written into out_dir; False when no chart converted."""
    report.say("%s -> %s" % (folder, final))

    bank = AudioBank(folder, out_dir, report)
    charts = []
    tiers = plan_tiers(folder, files)
    for f in files:
        c = convert_chart(os.path.join(folder, f), args.root, key, out_dir, bank, report,
                          args.judge_scale, tiers.get(f))
        if c:
            charts.append(c)
    if not charts:
        return False
    info = charts[0]["info"]
    made = make_art(folder, info, out_dir, report)
    prev = make_preview(charts, bank, out_dir, folder, info, report)

    # the background: the first bga_header file, copied or linked
    bga_line = None
    bga = charts[0]["bga"]
    header = bga.get("bga_header") or []
    events = bga.get("bga_events") or []
    if header:
        by_id = {h.get("id"): h.get("name") for h in header}
        first = sorted(events, key=lambda e: int(e.get("y") or 0))[0] if events else None
        name = by_id.get(first.get("id")) if first else header[0].get("name")
        src = find_ci(folder, name) if name else None
        if src and os.path.splitext(name)[1].lower() in MOVIE_EXTS:
            dst = os.path.join(out_dir, os.path.basename(src))
            if args.link:
                os.symlink(os.path.abspath(src), dst)
            else:
                shutil.copy2(src, dst)
            c = charts[0]
            start_ms = int(round(c["tempo"].seconds(c["tl"].tick(int(first.get("y") or 0))) * 1000)) if first else 0
            bga_line = (os.path.basename(src), start_ms)
    pictures = write_pictures(charts[0], bga, folder, out_dir,
                              bga_line[0] if bga_line else "", args.link, report)
    if header and name and not bga_line and not pictures:
        report.warn("background %s: not found, or not a movie or picture" % name)

    with open(os.path.join(out_dir, "song.ini"), "w", encoding="utf-8") as f:
        f.write("[Song]\nKey = %s\nTitle = %s\nArtist = %s\nGenre = %s\nSource = %s\nConverter = bmson2ez 1\n\n"
                % (key, info.get("title") or key, info.get("artist") or "",
                   str(info.get("genre") or "").strip('"'), os.path.basename(os.path.normpath(folder))))
        f.write("[Charts]\n")
        for c in charts:
            f.write("%s.%s = %d ; %s.ez\n" % (c["mode"], c["tier"], c["level"], c["stem"]))
        f.write("\n[Assets]\n")
        for k, v in made.items():
            f.write("%s = %s\n" % (k, v))
        if prev:
            f.write("Preview = %s\n" % prev)
        if bga_line or pictures:
            f.write("\n[Bga]\n")
        if bga_line:
            f.write("File = %s\nStartMs = %d\n" % bga_line)
        if pictures:
            f.write("Pictures = ez2bga.txt\n")
    n_ssf = len([e for e in os.listdir(out_dir) if e.endswith(".ssf")])
    report.say("  wrote %d chart(s), %d .ssf, song.ini" % (len(charts), n_ssf))
    return True


def write_pictures(chart, bga, folder, out_dir, movie, link, report):
    """THE PICTURES, THE LAYER OVER THEM AND THE MISS PICTURES (ez2/picbga.h):
    ez2bga.txt and a copy of each file it uses, renamed by number. Not written for
    a background that is one movie and nothing else, which song.ini's File says
    already. The C importer's write_pictures, line for line."""
    header = bga.get("bga_header") or []
    lists = [(w, bga.get(k) or []) for w, k in
             (("base", "bga_events"), ("layer", "layer_events"), ("miss", "poor_events"))]
    nbase = len(lists[0][1])
    nother = len(lists[1][1]) + len(lists[2][1])
    if not header or nbase + nother == 0 or (nbase == 1 and nother == 0 and movie):
        return False
    used = {int(e.get("id") or 0) for _, evs in lists for e in evs}
    out, number, nfile, still, missing = [], {}, 0, 0, 0
    for h in header:
        hid, name = int(h.get("id") or 0), h.get("name") or ""
        if hid not in used or not name:
            continue
        ext = os.path.splitext(name)[1].lower()
        src = folder if ".." not in name and ext in MOVIE_EXTS + PICTURE_EXTS else None
        for part in name.replace("\\", "/").split("/"):
            if src and part and part != ".":
                src = find_ci(src, part)
        if not src or not os.path.isfile(src):
            missing += 1
            continue
        if movie and os.path.basename(src).lower() == movie.lower():
            to = movie
        else:
            to = "ez2bga%04d%s" % (nfile + 1, ext)
            dst = os.path.join(out_dir, to)
            if link:
                if os.path.lexists(dst):
                    os.remove(dst)
                os.symlink(os.path.abspath(src), dst)
            else:
                shutil.copy2(src, dst)
        nfile += 1
        out.append("picture %d %s\n" % (nfile, to))
        number[hid] = nfile
        still += ext in PICTURE_EXTS
    if missing:
        report.warn("background: %d file(s) not found or not a picture or movie" % missing)
    if not nfile:
        return False
    for word, evs in lists:
        for e in evs:
            at = chart["tempo"].seconds(chart["tl"].tick(int(e.get("y") or 0)))
            out.append("%s %d %d\n" % (word, math.floor(at * 1000 + 0.5),
                                         number.get(int(e.get("id") or 0), 0)))
    with open(os.path.join(out_dir, "ez2bga.txt"), "w", encoding="utf-8", newline="\n") as f:
        f.writelines(out)
    report.say("  background: %d picture(s), %d movie(s), %d changes"
               % (still, nfile - still, nbase + nother))
    return True


# ---- the self-test --------------------------------------------------------------

def selftest():
    """THE TICK GRID, CHECKED AGAINST A CHART THAT BREAKS THE OLD ONE. Needs
    no game data and no bmson: it builds a soflan chart in memory with the
    shape that broke `The Least 100 sec` - a 3840-pulse source whose BPM drops
    to 7 for most of its length, with two BPM events close enough to collapse
    onto one coarse tick - and asserts both halves. A grid that reproduces it
    is not interesting unless the OLD grid demonstrably did not, so the fixed
    48 is measured too and the test fails if it looks fine."""
    res = 3840
    bpms = [{"y": 4 * res, "bpm": 3.0}, {"y": 4 * res + 44, "bpm": 2.0},
            {"y": 4 * res + 60, "bpm": 7.0}]
    notes = [{"x": 1 + (i % 5), "y": 4 * res + 60 + i * 37, "l": 0} for i in range(400)]
    d = {"info": {"resolution": res, "init_bpm": 263.0},
         "bpm_events": bpms,
         "sound_channels": [{"name": "a.wav", "notes": notes}]}
    exact = source_seconds(d)
    ys = [int(n["y"]) for n in notes]

    def worst_at(tpq):
        tl = Timeline(res, [], tpq)
        t = Tempo(263.0, [(tl.tick(int(e["y"])), e["bpm"]) for e in bpms], tpq)
        return max(abs(t.seconds(tl.tick(y)) - exact(y)) for y in ys) * 1000.0, tl, t

    bad, _, t48 = worst_at(TICKS_PER_QUARTER)
    print("fixed 48 a quarter: worst note %.0f ms out, %d tempo point(s) folded"
          % (bad, t48.folded))
    ok = True
    if bad <= 100.0:
        print("FAIL: 48 a quarter should be far out on this chart"); ok = False
    if t48.folded < 1:
        print("FAIL: the two close BPM events should collide at 48"); ok = False

    class Quiet(object):
        def say(self, s): pass
        def warn(self, s): print("  ! " + s)

    tpq, err = choose_grid(d, res, [], Quiet())
    got, tl, tempo = worst_at(tpq)
    print("chosen %d a quarter (%d a measure): worst note %.3f ms out"
          % (tpq, tpq * 4, got))
    if tpq <= TICKS_PER_QUARTER:
        print("FAIL: the grid should have been raised"); ok = False
    if got > GRID_TOLERANCE_MS or abs(got - err) > 0.001:
        print("FAIL: %.3f ms is outside the %.1f ms the chooser promised"
              % (got, GRID_TOLERANCE_MS)); ok = False
    if tpq * 4 > 0xffff:
        print("FAIL: %d does not fit the u16 ticks-per-measure field" % (tpq * 4)); ok = False

    # ONE TEMPO RECORD PER TICK, because ez2_tempo_build cannot break a tie.
    ticks = [t for t, _ in tempo.records]
    if len(set(ticks)) != len(ticks):
        print("FAIL: two tempo records share a tick"); ok = False
    if tempo.folded:
        print("FAIL: nothing should collide on the chosen grid"); ok = False
    # and the later of a collided pair is the one that survives
    coarse = Tempo(263.0, [(0, 100.0), (0, 200.0), (5, 1.0), (5, 9.0)], 48)
    if coarse.header_bpm != 200.0 or coarse.records != [(5, 9.0)]:
        print("FAIL: a collision must keep the LATER point (%r, %r)"
              % (coarse.header_bpm, coarse.records)); ok = False

    # and the file the writer produces says the same thing
    import tempfile
    tracks = {0: [(t, bpm_record(t, b)) for t, b in tempo.records]}
    tracks[3] = [(tl.tick(y), note_record(tl.tick(y), 1, 0)) for y in ys]
    with tempfile.NamedTemporaryFile(suffix=".ez", delete=False) as f:
        path = f.name
    write_ezff(path, "selftest", tempo.header_bpm, tracks, max(ys) + tpq, tpq)
    raw = open(path, "rb").read()
    os.unlink(path)
    if struct.unpack_from("<H", raw, 0x86)[0] != 4 * tpq:
        print("FAIL: the header does not carry the chosen grid"); ok = False

    # EVERY SOUND A FILE OF ITS OWN on a disk that ignores capitals: Cat's
    # rule's pair, and a roll whose slices differ after the 40th letter
    with tempfile.TemporaryDirectory() as d:
        bank = AudioBank(d, d, Quiet())
        bank.decode = lambda name: None
        names = ["LH_1.wav", "lh.1.wav"] + ["%s_%03d.wav" % ("r" * 40, i) for i in range(3)]
        got = [bank.slice_file(n, 0.0, None) for n in names]
        if got != ["LH_1.wav", "lh_1~2.wav"] + ["r" * 40 + e + ".wav" for e in ("", "~2", "~3")] or \
                [bank.slice_file(n, 0.0, None) for n in names] != got:
            print("FAIL: two sounds in one file: %r" % got); ok = False

    # THE BARS (warp_to_bars). beatmania III's shape: a header BPM of 140
    # whose bars are really 3.98 beats - four at the song's true tempo - then
    # one 3/4 bar and one 0.25-beat bar. The 3.98 bars must come out exactly
    # four beats with the tempo raised to match, every note at its own time,
    # and the odd bars as records of their own.
    bar = int(3.98 * res)
    lines = [i * bar for i in range(9)]
    lines += [lines[-1] + 3 * res, lines[-1] + 3 * res + res // 4]
    notes = [{"x": 1, "y": y + res // 2, "l": 0} for y in lines]
    d = {"info": {"resolution": res, "init_bpm": 140.0},
         "lines": [{"y": y} for y in lines] * 2,          # listed twice, as DP is
         "bpm_events": [], "stop_events": [],
         "sound_channels": [{"name": "a.wav", "notes": notes}]}
    d2, rec, warp = warp_to_bars(d)
    s1, s2 = source_seconds(d), source_seconds(d2)
    err = max(abs(s1(a["y"]) - s2(b["y"])) for a, b in
              zip(notes, d2["sound_channels"][0]["notes"])) * 1000.0
    w = sorted(set(l["y"] for l in d2["lines"]))
    print("bars: tempo %.3f -> %.3f, records %s, worst note %.3f ms"
          % (140.0, d2["info"]["init_bpm"], rec, err))
    if err > 0.1:
        print("FAIL: re-timing the bars moved a note"); ok = False
    if any(abs(w[i] - 4 * res * i) > 2 for i in range(9)):
        print("FAIL: the 3.98-beat bars are not four beats after re-timing"); ok = False
    if abs(d2["info"]["init_bpm"] - 140.0 * 4 / 3.98) > 0.01:
        print("FAIL: the tempo was not raised to four beats a bar"); ok = False
    if [b for _, b in rec] != [4, 3, 1, 3] or [y for y, _ in rec[1:]] != w[8:11]:
        print("FAIL: the 3/4 and short bars do not carry their own records"); ok = False

    # STOPS: two on one pulse are one, a hold goes through the one inside it, and
    # what lies on a stop's own pulse comes before it
    tl = Timeline(240, [{"y": 480, "duration": 240}, {"y": 960, "duration": 60},
                        {"y": 960, "duration": 60}], 48)
    got = (tl.stopped(), tl.tick(480), tl.tick(485), tl.ticks(480, 240), tl.ticks(480, 480 + 240))
    if got != ([(96, 48), (240, 24)], 96, 145, 144, 120):
        print("FAIL: stops: %r" % (got,)); ok = False

    # THE AUDIO-END MARKER. 120 BPM then 150 from tick 240 (2.5 s): 120 ticks
    # a second where the marker goes.
    t = Tempo(120.0, [(240, 150.0)], 48)
    for what, got, want in (
            ("a sound ringing 0.55 s on", end_marker(t, 240, 0, 3.05), 330),
            ("one over within the slack", end_marker(t, 240, 0, 2.74), None),
            ("a sound ringing 20 s on: capped", end_marker(t, 240, 0, 22.5), 240 + 960),
            ("a hold's tail past every sound", end_marker(t, 240, 360, 2.6), 384),
            ("a tail past the cap is still reached", end_marker(t, 240, 1440, 2.6), 1440)):
        if got != want:
            print("FAIL: end marker, %s: %r, not %r" % (what, got, want)); ok = False
    # and what counts as sound: a second of it, nine of silence, then a click
    try:
        import numpy as np
        pcm = np.zeros((10 * RATE, CHANNELS), dtype=np.int16)
        pcm[:RATE] = 1000
        pcm[-6:] = 124
        if abs(audible_seconds(np, pcm) - 1.0 - RING_RELEASE) > 0.001:
            print("FAIL: a click after the sound counts as sound"); ok = False
    except ImportError:
        pass

    print("bmson2ez selftest: %s" % ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


def main():
    if "--selftest" in sys.argv[1:]:
        return selftest()
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("folders", nargs="+", help="bmson song folder(s)")
    ap.add_argument("--selftest", action="store_true",
                    help="check the tick-grid chooser against a synthetic "
                         "soflan chart; needs no game data")
    ap.add_argument("--root", required=True, help="the game root (for system/<mode>/<mode>.gds)")
    ap.add_argument("--out", default="userdata/songs", help="package root (default userdata/songs)")
    ap.add_argument("--key", help="song key (default: from the folder name; 15 chars max)")
    ap.add_argument("--link", action="store_true", help="symlink the movie instead of copying")
    ap.add_argument("--force", action="store_true", help="replace an existing package")
    ap.add_argument("--judge-scale", type=float, default=1.0,
                    help="extra multiplier on the judgement windows (default 1.0)")
    args = ap.parse_args()
    if len(args.folders) > 1 and args.key:
        ap.error("--key applies to one folder")
    report = Report()
    for folder in args.folders:
        if not os.path.isdir(folder):
            report.warn("not a folder: %s" % folder)
            continue
        convert_song(folder, args, report)
    if report.warnings:
        print("\n%d warning(s):" % len(report.warnings))
        for w in report.warnings:
            print("  - " + w)
    return 0


if __name__ == "__main__":
    sys.exit(main())
