#!/usr/bin/env python3
"""test_rules.py - rules only a played session can show.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_rules.py EZ2PLAY SCRATCH

tests/test_score.c holds the wrong-key rule itself and test_credit.c the
counter; both were right while the game that called them was wrong. This
drives ez2play with oracle scripts (ez2/oscript.h), every run at once:

  * a 5KeyMix chart with notes on key 3 only: a wrong key beside them is a
    FAIL on keys 1, 2, 4 and 5 and on 2P's side, and hammering key 3 is not;
  * START works in free play after the test menu;
  * leaving GAME OPTION untouched changes no setting, and a change is kept;
  * a coin counts on the song select and during a song.

It needs the game (EZ2_ROOT, EZ2_EXE) and skips without it.
"""
import json, os, re, shutil, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

FAILED = []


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
    src, songs = os.path.join(scratch, "src", "stray"), os.path.join(scratch, "songs")
    for d in (src, songs):
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(d)
    # a note on key 3 every quarter second: anywhere in it is beside a note
    notes = [{"x": 13, "y": i * 120, "l": 0, "c": False} for i in range(8, 120)]
    with open(os.path.join(src, "5key.bmson"), "w") as f:
        json.dump({"info": {"title": "Stray", "level": 1, "init_bpm": 120, "resolution": 240,
                            "mode_hint": "ez2-5k-only", "judge_rank": 100},
                   "sound_channels": [{"name": "k.wav", "notes": notes}]}, f)

    def settings(name):
        return os.path.join(scratch, name, "ez2port", "settings.ini")

    def run(name, script, args, conf=""):
        d = os.path.dirname(settings(name))
        shutil.rmtree(os.path.dirname(d), ignore_errors=True)
        os.makedirs(d)
        with open(settings(name), "w") as f:
            f.write("[Port]\n" + conf)
        osc = os.path.join(scratch, name, "run.osc")
        with open(osc, "w") as f:
            f.write(script)
        env = dict(os.environ, XDG_CONFIG_HOME=os.path.join(scratch, name),
                   EZ2_ORACLE_SCRIPT=osc, EZ2_TRACE_SCREENS="1",
                   SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy")
        for k in ("EZ2_FAITHFUL", "EZ2_THEME", "EZ2_ORACLE_OUT"):
            env.pop(k, None)
        try:
            r = subprocess.run([ez2play, "--root", root, "--exe", exe] + args, env=env,
                               capture_output=True, text=True, errors="replace", timeout=120)
            return r.stdout + r.stderr
        except subprocess.TimeoutExpired as e:
            return (e.stdout or b"").decode("utf-8", "replace") + "\n(timed out)"

    out = run("import", "", ["--songs", songs, "--import", src])
    if "import: done" not in out:
        check(False, "the test's own chart imports", out[-300:])
        return 1

    play = ["--songs", songs, "--select", "--mode", "5KeyMix", "--song", "stray",
            "--frames", "800"]
    three = lambda key: "screen play\nat 560\n" + ("press %s 4\nwait 30\n" % key) * 3
    # the test menu opens on its first row: 2P START down, TEST enters
    down = lambda n: "press start2 4\nwait 12\n" * n
    title_test = "screen title\nat 120\npress test 6\nscreen test\nat 30\n"
    game_option = down(6) + "press test 4\nwait 12\n"       # opens on its EXIT
    leave = "press test 4\nwait 12\n" + down(1) + "press test 4\n"   # EXIT, EXIT

    jobs = {
        "k1": (three("p1k1"), play), "k2": (three("p1k2"), play),
        "k4": (three("p1k4"), play), "k5": (three("p1k5"), play),
        "own": ("screen play\nat 560\n" + "press p1k3 2\nwait 5\n" * 20, play),
        "p2k1": (three("p2k1"), play + ["--players", "2"]),
        "p2own": ("screen play\nat 560\n" + "press p2k3 2\nwait 5\n" * 20, play + ["--players", "2"]),
        "start": (title_test + down(7) + "press test 4\n" +
                  "screen title\nat 120\npress start1 6\nscreen mode\nat 30\nquit\n",
                  ["--select"], "CreditCoins = 0\n"),
        "look": (title_test + game_option + leave + "screen title\nat 30\nquit\n",
                 ["--select"], "CreditCoins = 2\nAttractSound = off\n"),
        "price": (title_test + game_option +
                  # up three rows to the price; 2 COINS is the last choice, so
                  # one step on wraps to FREE PLAY and one more is 1 COIN
                  "press start1 4\nwait 12\n" * 3 + "press test 4\nwait 12\n" * 2 + down(3) +
                  leave + "screen title\nat 30\nquit\n",
                  ["--select"], "CreditCoins = 2\n"),
        "select": ("screen select\nat 60\ncoin\nat 90\nquit\n", play[2:5], "CreditCoins = 1\n"),
        "play": ("screen play\nat 60\ncoin\nat 90\nquit\n", play, "CreditCoins = 1\n"),
    }
    with ThreadPoolExecutor(max_workers=7) as pool:
        futures = {n: pool.submit(run, n, *j) for n, j in jobs.items()}
        out = {n: f.result() for n, f in futures.items()}

    def fails(name, side=1):
        m = re.search(r"^  FAIL \d+, wrong keys (\d+)(?:  \(P2 \d+, (\d+)\))?$", out[name], re.M)
        return int(m.group(side)) if m and m.group(side) else -1

    for name, key in (("k1", 1), ("k2", 2), ("k4", 4), ("k5", 5)):
        check(fails(name) == 3, "key %d beside key 3's notes: a FAIL a press" % key,
              "%d FAIL of 3" % fails(name))
    check(fails("own") == 0, "hammering key 3 on its own notes is no FAIL", str(fails("own")))
    check(fails("p2k1", 2) == 3 and fails("p2k1", 1) == 0, "2P's wrong key is 2P's FAIL",
          "P1 %d P2 %d" % (fails("p2k1"), fails("p2k1", 2)))
    check(fails("p2own", 2) == 0 and fails("p2own", 1) == 0,
          "and 2P's own key is none for either side")

    screens = lambda n: [l.split()[1] for l in out[n].splitlines() if l.startswith("screen: ")]
    s = screens("start")
    check("test" in s and "mode" in s[s.index("test"):], "free play: START works after the test menu",
          " > ".join(s))
    look, price = open(settings("look")).read(), open(settings("price")).read()
    check("test" in screens("look") and re.search(r"^CreditCoins\s*= 2$", look, re.M) and
          re.search(r"^AttractSound\s*= off$", look, re.M),
          "looking at GAME OPTION changes no setting")
    check(re.search(r"^CreditCoins\s*= 1$", price, re.M) and
          not re.search(r"^AttractSound", price, re.M),
          "a price that is changed is kept, and only the price", " / ".join(
              l for l in price.splitlines() if "Coins" in l or "AttractSound" in l))
    check("coins: 1 on select" in out["select"], "a coin counts on the song select")
    check("coins: 1 on play" in out["play"], "and during a song")

    if FAILED and "-v" in sys.argv:
        for n in out:
            print("==== %s\n%s" % (n, out[n][-1500:]))
    print("FAILED: " + ", ".join(FAILED) if FAILED else "PASSED")
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
