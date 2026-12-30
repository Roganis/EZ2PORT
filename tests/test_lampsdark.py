#!/usr/bin/env python3
"""test_lampsdark.py - the cabinet's lamps are out from one screen to the next.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    python3 test_lampsdark.py EZ2PLAY

A lamp keeps its last state until it is written again, and nothing writes one while
a screen loads. A credit from the title to a song and back to the song select, with
keys held as each screen ends: none may be lit when the next one opens. Needs the
game; skipped without it.
"""
import os
import subprocess
import sys
import tempfile

SCRIPT = """screen title
at 1800
press start1 6
screen mode
at 200
press p1k2 200
screen select
at 120
press p1k3 6
wait 40
press p1k3 6
press p1k4 300
screen play
at 60
quit
"""


def main():
    root, exe = os.environ.get("EZ2_ROOT"), os.environ.get("EZ2_EXE")
    if not root or not exe or not os.path.isfile(exe):
        print("SKIP: no game (EZ2_ROOT, EZ2_EXE)")
        return 77
    with tempfile.TemporaryDirectory() as d:
        os.makedirs(d + "/ez2port")
        with open(d + "/ez2port/settings.ini", "w") as f:
            f.write("[Port]\nCreditCoins = 0\nAttractSong = off\nUpdateCheck = off\nCardReader = off\n")
        with open(d + "/run.osc", "w") as f:
            f.write(SCRIPT)
        env = dict(os.environ, XDG_CONFIG_HOME=d, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy",
                   EZ2_TRACE_SCREENS="1", EZ2_ORACLE_UNPACED="1", EZ2_ORACLE_MAX_FRAMES="9000",
                   EZ2_ORACLE_SCRIPT=d + "/run.osc")
        out = subprocess.run([sys.argv[1], "--root", root, "--exe", exe, "--select", "--no-bga", "--fast"],
                             env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             timeout=280).stdout.decode(errors="replace")
    seen = [line for line in out.splitlines() if line.startswith(("screen: ", "lamps: "))]
    print("\n".join(seen))
    bad = 0
    for name in ("mode", "select", "play"):
        if not any(line.startswith("screen: %s " % name) for line in seen):
            print("FAIL: never came to the screen", name)
            bad = 1
    if any(line.startswith("lamps: ") for line in seen):
        print("FAIL: lamps left lit between two screens")
        bad = 1
    print("FAILED" if bad else "test_lampsdark: PASSED")
    return bad


if __name__ == "__main__":
    sys.exit(main())
