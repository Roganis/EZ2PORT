#!/usr/bin/env python3
"""test_failstop.py - a failed stage stops its song.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_failstop.py EZ2PLAY SCRATCH

The backing and the notes stop with the game over's sound; a key pressed after
it still sounds, as in the original (KEZPlayer's teardown @0x410230, and
handleEvent @0x430970, which sounds the lane whatever the judge says). The
first song of a credit and a two-player one play on. It needs the game
(EZ2_ROOT, EZ2_EXE) and skips without it.
"""
import json, os, re, shutil, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

FAILED = []
STOP = "the stage failed at"


def check(ok, what, detail=""):
    print(("ok:   " if ok else "FAIL: ") + what + ((" - " + detail) if detail and not ok else ""))
    if not ok:
        FAILED.append(what)


def main():
    ez2play, scratch = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    root, exe = os.environ.get("EZ2_ROOT", ""), os.environ.get("EZ2_EXE", "")
    if not root or not exe:
        print("SKIP: the game (EZ2_ROOT and EZ2_EXE name it)")
        return 77
    shutil.rmtree(scratch, ignore_errors=True)
    src, songs = os.path.join(scratch, "src", "fatal"), os.path.join(scratch, "songs")
    os.makedirs(src)
    os.makedirs(songs)
    # a backing sound and a note on key 3, every eighth of a second for 20 s
    with open(os.path.join(src, "5key.bmson"), "w") as f:
        json.dump({"info": {"title": "Fatal", "level": 1, "init_bpm": 120, "resolution": 240,
                            "mode_hint": "ez2-5k-only", "judge_rank": 100},
                   "sound_channels": [{"name": n, "notes": [
                       {"x": x, "y": i * 60, "l": 0, "c": False} for i in range(8, 160)]}
                       for n, x in (("k.wav", 13), ("b.wav", 0))]}, f)

    def run(name, script, args):
        d = os.path.join(scratch, name)
        os.makedirs(os.path.join(d, "ez2port"))
        with open(os.path.join(d, "run.osc"), "w") as f:
            f.write(script)
        env = dict(os.environ, XDG_CONFIG_HOME=d, EZ2_TRACE_VOICES="1",
                   SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy")
        if script:
            env["EZ2_ORACLE_SCRIPT"] = os.path.join(d, "run.osc")
        try:
            r = subprocess.run([ez2play, "--root", root, "--exe", exe, "--songs", songs] + args, env=env,
                               capture_output=True, text=True, errors="replace", timeout=100)
            return r.stdout + r.stderr
        except subprocess.TimeoutExpired as e:
            return (e.stdout or b"").decode("utf-8", "replace") + "\n(timed out)"

    out = run("import", "", ["--import", src])
    if "import: done" not in out:
        check(False, "the test's own chart imports", out[-300:])
        return 1

    # opened by its file: --round is the stage of a chart played that way
    play = lambda n, *more: [os.path.join(songs, "fatal", "5keymix1p-fatal.ez"), "--mode", "5KeyMix",
                             "--round", str(n), "--fast", "--frames", "3200"] + list(more)
    jobs = {"second": ("", play(1)), "first": ("", play(0)), "two": ("", play(1, "--players", "2")),
            "keys": ("screen play\nat 400\n" + "press p1k3 2\nwait 8\n" * 200, play(1))}
    with ThreadPoolExecutor(max_workers=4) as pool:
        fs = {n: pool.submit(run, n, *j) for n, j in jobs.items()}
        out = {n: f.result() for n, f in fs.items()}

    sounds = lambda text: re.findall(r"^voice: entry (\d+) ", text, re.M)
    before, after = {}, {}
    for n, text in out.items():
        a, _, b = text.partition(STOP)
        before[n], after[n] = sounds(a), sounds(b)
    check(STOP in out["second"] and len(before["second"]) > 5 and not after["second"],
          "the second song of a credit stops when it fails",
          "%d sounds before, %d after; %s" % (len(before["second"]), len(after["second"]), out["second"][-300:]))
    for n, what in (("first", "the first plays on"), ("two", "and so does a two-player one")):
        check(STOP not in out[n] and len(before[n]) > len(before["second"]), what,
              "%d sounds; %s" % (len(before[n]), out[n][-300:]))
    lane = set(after["keys"])
    check(STOP in out["keys"] and len(lane) == 1, "a key pressed after it sounds, and nothing else does",
          " ".join(after["keys"][:12]) or out["keys"][-300:])

    if FAILED and "-v" in sys.argv:
        for n in out:
            print("==== %s\n%s" % (n, out[n][-2500:]))
    print("FAILED: " + ", ".join(FAILED) if FAILED else "PASSED")
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
