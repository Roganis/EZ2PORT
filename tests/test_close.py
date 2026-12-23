#!/usr/bin/env python3
"""test_close.py - one request to close ends the game, on any screen.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_close.py EZ2PLAY SCRATCH

SIGTERM reaches the game as the same event as a closed window. It is sent
ONCE, a second after each screen comes up; the program must end by itself,
soon and with a clean status. (The screen after it may be set up and dropped
on the way out - the title, behind the test menu.) It needs the game
(EZ2_ROOT, EZ2_EXE) and skips without it.
"""
import os, re, shutil, signal, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor

MENU = "screen title\nat 120\npress test 6\n"
MODE = "screen title\nat 120\npress start1 6\n"
SONG = ["--mode", "5KeyMix"]
JOBS = {                        # the screen: its script, more arguments
    "warning": ("", []),
    "title": ("", []),
    "test": (MENU, []),
    "mode": (MODE, []),
    "select": ("", SONG),
}


def main():
    ez2play, scratch = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    root, exe = os.environ.get("EZ2_ROOT", ""), os.environ.get("EZ2_EXE", "")
    if not root or not exe:
        print("SKIP: the game (EZ2_ROOT and EZ2_EXE name it)")
        return 77

    def run(name):
        script, args = JOBS[name]
        d = os.path.join(scratch, name)
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(os.path.join(d, "ez2port"))
        with open(os.path.join(d, "ez2port", "settings.ini"), "w") as f:
            f.write("[Port]\nCreditCoins = 0\n")
        env = dict(os.environ, XDG_CONFIG_HOME=d, EZ2_TRACE_SCREENS="1",
                   SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy")
        for k in ("EZ2_FAITHFUL", "EZ2_THEME", "EZ2_ORACLE_OUT", "EZ2_ORACLE_SCRIPT"):
            env.pop(k, None)
        if script:
            env["EZ2_ORACLE_SCRIPT"] = os.path.join(d, "run.osc")
            with open(env["EZ2_ORACLE_SCRIPT"], "w") as f:
                f.write(script)
        log = os.path.join(d, "out.txt")
        screens = lambda: re.findall(r"screen: (\S+)", open(log, errors="replace").read())
        with open(log, "w") as f:
            p = subprocess.Popen([ez2play, "--root", root, "--exe", exe, "--select"] + args,
                                 env=env, stdout=f, stderr=f)
            try:
                end = time.time() + 90
                while name not in screens():
                    if p.poll() is not None or time.time() > end:
                        return "never reached it: %s" % screens()
                    time.sleep(0.05)
                time.sleep(1)
                before = screens()
                # the warning's own clip is traced under a name of its own
                if before[-1] != name and before != ["warning", "clip"]:
                    return "had moved on: %s" % before
                p.send_signal(signal.SIGTERM)
                try:
                    rc = p.wait(20)
                except subprocess.TimeoutExpired:
                    return "still running 20 s later, on %s" % screens()[-1]
                return "" if rc == 0 else "exit status %d" % rc
            finally:
                if p.poll() is None:
                    p.kill()
                    p.wait()

    with ThreadPoolExecutor(max_workers=len(JOBS)) as pool:
        bad = {n: f for n, f in zip(JOBS, pool.map(run, JOBS)) if f}
    for n in JOBS:
        print("%s closing on the %s screen%s" % ("FAIL:" if n in bad else "ok:  ", n,
                                                 " - " + bad[n] if n in bad else ""))
    print("test_close: %s" % ("%d FAILED" % len(bad) if bad else "PASSED"))
    return 1 if bad else 0


sys.exit(main())
