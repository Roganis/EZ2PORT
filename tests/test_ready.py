#!/usr/bin/env python3
"""test_ready.py - what goes on behind the READY count.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_ready.py EZ2PLAY SCRATCH

  * a song's samples are read while READY shows, all of them, and the count is
    not longer for it;
  * a speed set during READY has reached the notes when the song starts, instead
    of being eased in over its first notes;
  * a run that counts its frames has the same samples, before its first frame;
  * leaving during READY, with samples still to come, ends as it should.

It needs the game (EZ2_ROOT, EZ2_EXE) and skips without it.
"""
import os, re, shutil, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_course import check, FAILED


def main():
    ez2play, scratch = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    game, exe = os.environ.get("EZ2_ROOT", ""), os.environ.get("EZ2_EXE", "")
    if not game or not exe:
        print("SKIP: the game (EZ2_ROOT and EZ2_EXE name it)")
        return 77
    shutil.rmtree(scratch, ignore_errors=True)

    def run(name, script, *args):
        d = os.path.join(scratch, name)
        os.makedirs(os.path.join(d, "ez2port"))
        with open(os.path.join(d, "ez2port", "settings.ini"), "w") as f:
            f.write("[Port]\nCardReader = off\nUpdateCheck = off\n")
        with open(os.path.join(d, "run.osc"), "w") as f:
            f.write(script)
        env = dict(os.environ, XDG_CONFIG_HOME=d, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy",
                   EZ2_TRACE_SCREENS="1")
        for k in ("EZ2_FAITHFUL", "EZ2_THEME", "EZ2_ORACLE_OUT", "EZ2_ORACLE_SCRIPT", "EZ2_PREFETCH"):
            env.pop(k, None)
        if script:
            env.update(EZ2_ORACLE_SCRIPT=os.path.join(d, "run.osc"), EZ2_PREFETCH="1")
        r = subprocess.run([ez2play, "--root", game, "--exe", exe, "--mode", "StreetMix", "--song", "delight",
                            "--no-bga", *args], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           timeout=90)
        return r.returncode, r.stdout.decode(errors="replace")

    press = "press fx4 3\nwait 12\n" * 4      # over in a quarter of the count: a busy machine has time
    jobs = {
        "dial": lambda: run("dial", "screen play\nat 30\n" + press + "wait 900\nquit\n"),
        "leave": lambda: run("leave", "screen play\nat 1\nquit\n"),
        "fast": lambda: run("fast", "", "--fast", "--auto"),
    }
    with ThreadPoolExecutor(max_workers=3) as pool:
        out = dict(zip(jobs, pool.map(lambda n: jobs[n](), jobs)))

    rc, text = out["dial"]
    m = re.search(r"samples: (\d+) of (\d+) named by the \.ezi, the last ([\d.]+) s into READY", text)
    check(rc == 0 and m and m.group(1) == m.group(2) and int(m.group(1)) > 100,
          "every sample is in, read during READY", text[-600:])
    m = re.search(r"ready count over: the notes at ([\d.]+), the dial at ([\d.]+)", text)
    check(m and float(m.group(2)) > 2.5 and abs(float(m.group(1)) - float(m.group(2))) < 0.02,
          "a speed set during READY is the notes' when the song starts", m and m.groups())
    rc, text = out["leave"]
    check(rc == 0, "leaving with samples to come", (rc, text[-600:]))
    rc, text = out["fast"]
    at, first = text.find("named by the .ezi\n"), text.find("ready count over")
    check(rc == 0 and 0 < at < first and "AUTOPLAY PERFECT" in text,
          "a run that counts frames has them before it starts", (rc, text[-600:]))
    shutil.rmtree(scratch, ignore_errors=True)
    print("test_ready: %s" % ("%d FAILED" % len(FAILED) if FAILED else "PASSED"))
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
