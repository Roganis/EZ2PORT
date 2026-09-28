#!/usr/bin/env python3
"""Write a screen-oracle script that plays a chart: every lane note becomes
a press on the frame it is due, so both the original and the port are
driven through a real performance rather than a silent gauge death.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.

    gen_play.py --mode 5KeyMix --song 11stargazer --lead-ms 3000 \\
                [--prefix scripts/head5k.osc] [--tail "at N\\nquit"] > play.osc

`--prefix` is the part that gets the session to the play screen (title,
mode, song select); this appends `screen play` and the presses. `--lead-ms`
is where the chart's 0 ms falls after the play screen's first present -
measure it with compare.py's shift search when in doubt. Track 3..7 are
keys 1..5, 10 the turntable (a short spin), 11 the pedal; a hold is held
for its length. 2P tracks 14..20 go to the 2P buttons.

`--two` presses BOTH banks: two people playing the same chart, which is what
a two-player stage is (the descriptor's second slot is a key map, not a
second book - docs/gds-slots.md). The second bank's button is the one at the
SAME LANE INDEX in `[Slot2]`, so it follows the mode's own row order rather
than any arithmetic on track numbers. Pair it with a two-player prefix
(scripts/head5k2p.osc).
"""
import argparse
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
PORT = os.path.abspath(os.path.join(HERE, "..", ".."))

# Tracks 8-9 are the 1P effector pair (EF1, EF2 - 7K's sixth and seventh
# lanes) and 12-13 the 2P pair (EF3, EF4); see ez2/mode.h's track roles.
BUTTON = {3: "p1k1", 4: "p1k2", 5: "p1k3", 6: "p1k4", 7: "p1k5", 8: "fx1", 9: "fx2",
          11: "p1pedal", 12: "fx3", 13: "fx4",
          14: "p2k1", 15: "p2k2", 16: "p2k3", 17: "p2k4", 18: "p2k5", 20: "p2pedal"}
TT = {10: "p1", 19: "p2"}


# The cabinet's input numbering the descriptors use (ez2/gds.h): 10..14 the
# 1P keys, 15/16 the 1P scratch, 17 the pedal, 6/7 EF1/EF2, 8/9 EF3/EF4,
# 18..22 the 2P keys, 23/24 the 2P scratch, 25 the 2P pedal.
KEY_BUTTON = {10: "p1k1", 11: "p1k2", 12: "p1k3", 13: "p1k4", 14: "p1k5", 17: "p1pedal",
              6: "fx1", 7: "fx2", 8: "fx3", 9: "fx4",
              18: "p2k1", 19: "p2k2", 20: "p2k3", 21: "p2k4", 22: "p2k5", 25: "p2pedal"}
KEY_TT = {15: "p1", 16: "p1", 23: "p2", 24: "p2"}


def gds_slots(root, mode):
    """[(key, track), ...] per [SlotN], in file order - which is lane order."""
    import re
    path = None
    for d in os.listdir(os.path.join(root, "system")):
        if d.lower() == mode.lower():
            for fn in os.listdir(os.path.join(root, "system", d)):
                if fn.lower().endswith(".gds"):
                    path = os.path.join(root, "system", d, fn)
    if not path:
        return []
    slots, cur, key = [], None, None
    for line in open(path, errors="replace"):
        m = re.match(r"\s*\[Slot(\d+)\]", line)
        if m:
            while len(slots) < int(m.group(1)):
                slots.append([])
            cur = slots[int(m.group(1)) - 1]
            continue
        m = re.match(r"\s*\[", line)
        if m:
            cur = None
            continue
        if cur is None:
            continue
        m = re.match(r"\s*Key\s*=\s*(-?\d+)", line)
        if m:
            key = int(m.group(1))
        m = re.match(r"\s*SongTrack\s*=\s*(\d+)", line)
        if m and key is not None:
            cur.append((key, int(m.group(1))))
            key = None
    return slots


def press_for(key):
    """A cabinet input number -> the script's word for that button."""
    if key in KEY_TT:
        return ("tt", KEY_TT[key])
    if key in KEY_BUTTON:
        return ("button", KEY_BUTTON[key])
    return (None, None)


def gds_map(root, mode, two=False):
    """track -> [("button", name) or ("tt", side)], from the mode's own .gds:
    which physical input plays which chart track differs per mode (ClubMix
    puts chart tracks 12..16 on the 2P buttons, SpaceMix on EF3/EF4 and the
    2P buttons). With `two`, a track also gets the SECOND slot's button at
    the same lane index - both players playing the one chart."""
    slots = gds_slots(root, mode)
    if not slots:
        return {}
    out = {}
    for lane, (key, track) in enumerate(slots[0]):
        kind, what = press_for(key)
        if kind:
            out.setdefault(track, []).append((kind, what))
        if two and len(slots) > 1 and lane < len(slots[1]):
            kind, what = press_for(slots[1][lane][0])
            if kind:
                out.setdefault(track, []).append((kind, what))
    return out


def default_judge():
    """The ez2judge to ask for a chart's notes. The port's own build/ went
    away with the repository split, so the same override oracle.py honours
    for ez2play applies: $EZ2JUDGE, else the ez2judge beside $EZ2PLAY."""
    if os.environ.get("EZ2JUDGE"):
        return os.environ["EZ2JUDGE"]
    if os.environ.get("EZ2PLAY"):
        return os.path.join(os.path.dirname(os.environ["EZ2PLAY"]), "ez2judge")
    return os.path.join(PORT, "build", "ez2judge")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--mode", required=True)
    ap.add_argument("--song", required=True)
    ap.add_argument("--tier", default=None)
    ap.add_argument("--lead-ms", type=float, default=0.0,
                    help="a lead applied on both sides, on top of the per-side zeros")
    ap.add_argument("--zero-orig", type=int, default=316, help="the original's chart-zero play frame")
    ap.add_argument("--zero-port", type=int, default=380, help="the port's chart-zero play frame")
    ap.add_argument("--fps", type=float, default=60.0)
    ap.add_argument("--prefix", default=None, help="script text to put first")
    ap.add_argument("--tail-frames", type=int, default=600, help="quit this many frames after the last note")
    ap.add_argument("--two", action="store_true",
                    help="press both banks - a two-player stage on one chart")
    ap.add_argument("--exe", default=os.environ.get("EZ2_EXE", os.path.join(os.environ.get("EZ2DECOMP", os.path.join(PORT, "..", "..", "EZ2DECOMP")), "original", "EZ2AC_Unpacked.exe")))
    ap.add_argument("--root", default=os.environ.get("EZ2_GAME_DIR", "/path/to/Final EX"))
    ap.add_argument("--judge", default=default_judge(),
                    help="the ez2judge binary ($EZ2JUDGE, else beside $EZ2PLAY, "
                         "else build/ez2judge)")
    a = ap.parse_args()
    if not os.path.isfile(a.judge):
        sys.exit("gen_play: no ez2judge at %s - build it, or point --judge / "
                 "$EZ2JUDGE at one" % a.judge)

    cmd = [a.judge, "--exe", a.exe, "--root", a.root,
           "--mode", a.mode, "--song", a.song, "--dump-notes"]
    if a.tier:
        cmd += ["--tier", a.tier]
    out = subprocess.run(cmd, capture_output=True, text=True).stdout
    notes = []
    for line in out.splitlines():
        w = line.split()
        if len(w) == 4 and w[0] == "N":
            notes.append((int(w[1]), float(w[2]), float(w[3])))
    if not notes:
        sys.exit("gen_play: no lane notes from ez2judge:\n" + out[-800:])

    mapping = gds_map(a.root, a.mode, a.two)
    lines = []
    if a.prefix:
        lines.append(open(a.prefix).read().rstrip("\n"))
    lines.append("# %s / %s: %d lane notes, pressed from the chart's own zero%s" %
                 (a.mode, a.song, len(notes), "" if mapping else " (no .gds: the built-in track map)"))
    lines.append("screen play")
    lines.append("screen chart      # raised by both sides when the song's clock starts")
    last = 0
    for track, ms, hold_ms in sorted(notes, key=lambda n: n[1]):
        frame = int(round((a.lead_ms + ms) * a.fps / 1000.0))
        hold = max(3, int(round(hold_ms * a.fps / 1000.0))) if hold_ms > 0 else 4
        fallback = ([("button", BUTTON[track])] if track in BUTTON
                    else [("tt", TT[track])] if track in TT else [])
        for kind, what in mapping.get(track, fallback):
            if kind == "button":
                lines.append("at %d" % frame)
                lines.append("press %s %d" % (what, hold))
            elif kind == "tt":
                lines.append("at %d" % frame)
                lines.append("tt %s 4 %d" % (what, max(2, hold)))
            last = max(last, frame + hold)
    lines.append("at %d" % (last + a.tail_frames))
    lines.append("quit")
    print("\n".join(lines))


if __name__ == "__main__":
    main()
