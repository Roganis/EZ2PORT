#!/usr/bin/env python3
"""test_combo.py - the operator's combos, held in a song with a card in.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_combo.py EZ2PLAY SCRATCH

The STARTs with FX1 and FX4 (the title) or FX2 and FX3 (the test menu), three
seconds: the speed and the boosts of the card stay as they were, whichever
button went down first. A change made before the combo is kept. It needs the
game (EZ2_ROOT, EZ2_EXE) and skips without it.
"""
import os, re, shutil, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_course import check, FAILED
from test_cardspeed import reader
import hashlib

FLOW = "[skip.warning]\nscreen = warning\n[skip.mode]\nscreen = mode\nmode = StreetMix\n"
CARD = "Name = AA\nNoteSpeed = 520\nSpeed = 400\n"


def main():
    ez2play, scratch = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    game, exe = os.environ.get("EZ2_ROOT", ""), os.environ.get("EZ2_EXE", "")
    if not game or not exe:
        print("SKIP: the game (EZ2_ROOT and EZ2_EXE name it)")
        return 77

    def hold(name, first, then, back="title", before=""):
        d = os.path.join(scratch, name)
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(os.path.join(d, "ez2port", "cards"))
        os.makedirs(os.path.join(d, "ez2port", "themes", "menus", "screens"))
        with open(os.path.join(d, "ez2port", "settings.ini"), "w") as f:
            f.write("[Port]\nCreditCoins = 0\nAttractSong = off\nThemes = menus\nCardReader = %s\nUpdateCheck = off\n"
                    % reader(1, "AA"))
        with open(os.path.join(d, "ez2port", "themes", "menus", "screens", "flow.ini"), "w") as f:
            f.write(FLOW)
        card = os.path.join(d, "ez2port", "cards", hashlib.sha256(b"AA").hexdigest()[:16] + ".ini")
        with open(card, "w") as f:
            f.write(CARD)
        env = dict(os.environ, XDG_CONFIG_HOME=d, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy",
                   EZ2_TRACE_SCREENS="1", EZ2_ORACLE_SCRIPT=os.path.join(d, "run.osc"))
        for k in ("EZ2_FAITHFUL", "EZ2_THEME", "EZ2_ORACLE_OUT"):
            env.pop(k, None)
        down = lambda keys: "".join("down %s\n" % k for k in keys)
        with open(env["EZ2_ORACLE_SCRIPT"], "w") as f:
            f.write("screen title\nat 240\npress start1 6\nscreen select\nat 150\npress p1k1 3\nwait 60\npress p1k1 3\n"
                    "screen play\nat 420\n%s%swait 10\n%sscreen %s\nat 30\nquit\n"
                    % (before, down(first), down(then), back))
        try:
            r = subprocess.run([ez2play, "--root", game, "--exe", exe, "--select", "--no-bga"], env=env,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=70)
            out = r.stdout.decode(errors="replace")
        except subprocess.TimeoutExpired as e:
            out = (e.stdout or b"").decode(errors="replace") + "\n(timed out)"
        kept = dict(re.findall(r"^(\w+) = (\d+)$", open(card).read(), re.M))
        ends = re.findall(r"screen: (\S+)", out.split("screen: play", 1)[-1])[:1]
        return (kept.get("NoteSpeed"), kept.get("BassBoost", "0"), kept.get("TrebleBoost", "0")), ends, out

    starts, fx = ("start1", "start2"), ("fx4", "fx1")
    jobs = {
        "starts": lambda: hold("starts", starts, fx),
        "effectors": lambda: hold("effectors", fx, starts),
        "menu": lambda: hold("menu", ("fx3", "fx2"), starts, "test"),
        "changed": lambda: hold("changed", starts, fx, before="press fx1 3\nwait 20\n"),
    }
    with ThreadPoolExecutor(max_workers=4) as pool:
        out = dict(zip(jobs, pool.map(lambda n: jobs[n](), jobs)))
    for name, want, what in (("starts", "0", "the STARTs first: the card is as it was"),
                             ("effectors", "0", "FX4 and FX1 first: the same"),
                             ("menu", "0", "FX3 and FX2 first, to the test menu: the same"),
                             ("changed", "1", "a boost pressed before the combo is kept")):
        kept, ends, text = out[name]
        check(ends == ["test" if name == "menu" else "title"] and "signed in" in text and
              "options applied" in text and kept == ("520", want, "0"), what, (kept, ends, text[-500:]))
    if not FAILED:
        shutil.rmtree(scratch, ignore_errors=True)
    print("test_combo: %s" % ("%d FAILED" % len(FAILED) if FAILED else "PASSED"))
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
