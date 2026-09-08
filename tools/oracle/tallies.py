#!/usr/bin/env python3
"""Attach the original's judgement tally to each run: the launcher writes
one oracle-*.trace beside the game per process, closed when the game
exits, so the trace whose modification time is nearest a recording's end
is that recording's. Writes RUN/orig/tally.txt for summarize.py.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.

    tallies.py [RUN...]      (default: every run under $EZ2_ORACLE_RUNS)
"""
import glob
import io
import os
import sys
from contextlib import redirect_stdout

import tally

RUNS = os.environ.get("EZ2_ORACLE_RUNS", "/path/to/ez2oracle")
GAME = os.environ.get("EZ2_GAME_DIR", "/path/to/Final EX")


def main(names):
    traces = sorted(glob.glob(os.path.join(GAME, "oracle-*.trace")), key=os.path.getmtime)
    if not names:
        names = sorted(d for d in os.listdir(RUNS) if os.path.isdir(os.path.join(RUNS, d)))
    for n in names:
        d = n if os.path.isdir(n) else os.path.join(RUNS, n)
        frames = os.path.join(d, "orig", "frames.txt")
        if not os.path.exists(frames):
            continue
        t_end = os.path.getmtime(frames)
        best = min(traces, key=lambda t: abs(os.path.getmtime(t) - t_end), default=None)
        if best is None or abs(os.path.getmtime(best) - t_end) > 90:
            print("%s: no trace within 90 s of the recording" % os.path.basename(d))
            continue
        buf = io.StringIO()
        with redirect_stdout(buf):
            tally.main(best)
        text = buf.getvalue()
        with open(os.path.join(d, "orig", "tally.txt"), "w") as f:
            f.write(text)
        print("%s: %s -> %s" % (os.path.basename(d), os.path.basename(best), text.strip().replace("\n", " | ") or "(no stages)"))


if __name__ == "__main__":
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    main(sys.argv[1:])
