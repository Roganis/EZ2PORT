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
    ap.add_argument("--exe", default=os.environ.get("EZ2_EXE", os.path.join(PORT, "..", "original", "EZ2AC_Unpacked.exe")))
    ap.add_argument("--root", default=os.environ.get("EZ2_GAME_DIR", "/path/to/Final EX"))
    a = ap.parse_args()

    cmd = [os.path.join(PORT, "build", "ez2judge"), "--exe", a.exe, "--root", a.root,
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

    lines = []
    if a.prefix:
        lines.append(open(a.prefix).read().rstrip("\n"))
    lines.append("# %s / %s: %d lane notes, pressed from the chart's own zero" %
                 (a.mode, a.song, len(notes)))
    lines.append("screen play")
    lines.append("screen chart      # raised by both sides when the song's clock starts")
    last = 0
    for track, ms, hold_ms in sorted(notes, key=lambda n: n[1]):
        frame = int(round((a.lead_ms + ms) * a.fps / 1000.0))
        hold = max(3, int(round(hold_ms * a.fps / 1000.0))) if hold_ms > 0 else 4
        if track in BUTTON:
            lines.append("at %d" % frame)
            lines.append("press %s %d" % (BUTTON[track], hold))
        elif track in TT:
            lines.append("at %d" % frame)
            lines.append("tt %s 4 %d" % (TT[track], max(2, hold)))
        last = max(last, frame + hold)
    lines.append("at %d" % (last + a.tail_frames))
    lines.append("quit")
    print("\n".join(lines))


if __name__ == "__main__":
    main()
