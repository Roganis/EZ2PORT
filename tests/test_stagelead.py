#!/usr/bin/env python3
"""From a stage to the next song select in one movement (ez2play.h,
mode_lead_stage): no held plate and no wait for the result's voice, after a
stage cleared and after a first stage lost; the original's way in faithful mode.

  test_stagelead.py EZ2PLAY SCRATCH      (EZ2_ROOT and EZ2_EXE name the game)

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE."""
import os, re, shutil, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_course import check, FAILED

OUT = "screen result\nat 200\npress p1k1 3\n"
NAME = "screen ranking\nat 80\npress p1k1 3\nwait 6\npress start1 3\n"
END = "screen select\nat 90\nquit\n"


def main():
    ez2play, scratch = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    game, exe = os.environ.get("EZ2_ROOT", ""), os.environ.get("EZ2_EXE", "")
    if not game or not exe:
        print("SKIP: the game (EZ2_ROOT and EZ2_EXE name it)")
        return 77

    def run(name, args, script, **more):
        d = os.path.join(scratch, name)
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(os.path.join(d, "ez2port"))
        with open(os.path.join(d, "ez2port", "settings.ini"), "w") as f:
            f.write("[Port]\nCreditCoins = 0\nCardReader = off\nUpdateCheck = off\n")
        with open(os.path.join(d, "run.osc"), "w") as f:
            f.write(script)
        env = dict(os.environ, XDG_CONFIG_HOME=d, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy",
                   EZ2_TRACE_SCREENS="1", EZ2_ORACLE_UNPACED="1", EZ2_ORACLE_MAX_FRAMES="60000",
                   EZ2_AUTO_SITS="1", EZ2_ORACLE_SCRIPT=os.path.join(d, "run.osc"))
        for k in ("EZ2_FAITHFUL", "EZ2_THEME", "EZ2_ORACLE_OUT"):
            env.pop(k, None)
        env.update(more)
        with open(os.path.join(d, "log"), "w") as log:
            try:
                subprocess.run([ez2play, "--root", game, "--exe", exe, "--select", "--mode", "StreetMix",
                                "--song", "delight", "--no-bga", "--fast", *args],
                               env=env, stdout=log, stderr=log, timeout=150)
            except subprocess.TimeoutExpired:
                log.write("(timed out)\n")
        out = open(os.path.join(d, "log"), errors="replace").read()
        return re.findall(r"^screen: (\S+)", out, re.M), "song select up" in out, out[-600:]

    jobs = {"cleared": lambda: run("cleared", ["--auto"], OUT + NAME + END),
            "lost": lambda: run("lost", [], END),
            "faithful": lambda: run("faithful", [], END, EZ2_FAITHFUL="1")}
    with ThreadPoolExecutor(max_workers=3) as pool:
        out = dict(zip(jobs, pool.map(lambda n: jobs[n](), jobs)))
    s, up, end = out["cleared"]
    check("result" in s and s[-1] == "select" and "modeintro" not in s and "clip" not in s and up,
          "a stage cleared: the plate leads into the select", (s, end))
    s, up, end = out["lost"]
    check(s[-1] == "select" and "modeintro" not in s and up, "a first stage lost: so does it", (s, end))
    s, up, end = out["faithful"]
    check(s[-2:] == ["modeintro", "select"] and not up, "faithful: the held plate", (s, end))
    print("test_stagelead: %s" % ("%d FAILED" % len(FAILED) if FAILED else "PASSED"))
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
