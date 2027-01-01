#!/usr/bin/env python3
"""test_cardname.py - a player with a card is not asked for a name.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_cardname.py EZ2PLAY SCRATCH [SHOT.bmp]

  * a score that places goes under the card's name, with no name entry, and its letter is kept;
  * a card with no name yet, and a player with no card, are asked;
  * a course still shows its ranking, the card's name in the total's row.

It needs the game (EZ2_ROOT, EZ2_EXE) and skips without it. It saves scores,
so it plays in trees of links whose score folders are their own.
"""
import os, pty, re, shutil, struct, subprocess, sys, threading, tty
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_course import tree, find, check, FAILED, COURSE

SONG = "delight"


def reader(name):
    """A reader as the game sees one, a serial line, with a card on it."""
    a, b = pty.openpty()
    tty.setraw(b)

    def talk():
        got = b""
        while b"HOST CONNECTED" not in got:
            got += os.read(a, 4096)
        os.write(a, ('@NFC {"ev":"hello","side":1}\n@NFC {"ev":"signin","uid":"AA"%s}\n'
                     % (name and ',"name":"%s"' % name)).encode())
        while True:
            os.read(a, 4096)
    threading.Thread(target=talk, daemon=True).start()
    return os.ttyname(b)


def main():
    ez2play, scratch = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    game, exe = os.environ.get("EZ2_ROOT", ""), os.environ.get("EZ2_EXE", "")
    if not game or not exe:
        print("SKIP: the game (EZ2_ROOT and EZ2_EXE name it)")
        return 77

    def run(name, card, args):
        d = os.path.join(scratch, name)
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(os.path.join(d, "ez2port"))
        links = os.path.join(d, "tree")
        tree(game, links)
        for folder, pat in (("sound", r"rank_streetmix_%s(-|\.)" % SONG), ("system/ranking", r"ranking_5radiomix_%s\." % COURSE)):
            for f in os.listdir(find(links, folder)):
                if re.match(pat, f, re.I):
                    os.remove(os.path.join(find(links, folder), f))
        with open(os.path.join(d, "ez2port", "settings.ini"), "w") as f:
            f.write("[Port]\nCreditCoins = 0\nUpdateCheck = off\nCardReader = %s\n"
                    % ("off" if card is None else reader(card)))
        env = dict(os.environ, XDG_CONFIG_HOME=d, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy",
                   EZ2_TRACE_SCREENS="1", EZ2_ORACLE_UNPACED="1", EZ2_ORACLE_MAX_FRAMES="200000",
                   EZ2_ORACLE_SCRIPT=os.path.join(d, "run.osc"))
        for k in ("EZ2_FAITHFUL", "EZ2_THEME", "EZ2_ORACLE_OUT"):
            env.pop(k, None)
        with open(env["EZ2_ORACLE_SCRIPT"], "w") as f:
            f.write("screen %s\nat 5\nquit\n" % ("ending" if "--course" in args else "modeintro"))
        try:
            r = subprocess.run([ez2play, "--root", links, "--exe", exe, "--select", "--no-bga", "--auto", "--fast",
                                "--save", *args], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=200)
            out = r.stdout.decode(errors="replace")
        except subprocess.TimeoutExpired as e:
            out = (e.stdout or b"").decode(errors="replace") + "\n(timed out)"
        song, board = find(links, "sound/rank_StreetMix_%s.bin" % SONG), find(links, "system/ranking/ranking_5RadioMix_%s.bin" % COURSE)
        raw = [open(p, "rb").read() if p else b"" for p in (song, board)]
        letters = os.path.join(d, "ez2port", "rankgrades.txt")
        out += "\nletters: %s" % (open(letters).read().split() if os.path.exists(letters) else "none")
        shutil.rmtree(links, ignore_errors=True)
        return re.findall(r"screen: (\S+)", out), [r[:8].decode("latin1").strip() for r in raw], raw, out

    solo = ["--mode", "StreetMix", "--song", SONG]
    course = ["--mode", "5RadioMix", "--course", COURSE]
    if len(sys.argv) > 3:
        course += ["--screen", "ranking", "--shot-skip", "200", "--shot", os.path.abspath(sys.argv[3])]
    jobs = {"card": lambda: run("card", "MARINA", solo), "new": lambda: run("new", "", solo),
            "none": lambda: run("none", None, solo), "course": lambda: run("course", "MARINA", course)}
    with ThreadPoolExecutor(max_workers=4) as pool:
        out = dict(zip(jobs, pool.map(lambda n: jobs[n](), jobs)))
    s, names, _, text = out["card"]
    check("signed in" in text and "result" in s and "name" not in s and "modeintro" in s, "a card's player is not asked for a name", (s, text[-300:]))
    check(names[0] == "MARINA", "and the score is under the card's", names)
    check(re.search(r"letters: .*'StreetMix', '\d', '%d', '\d+', '%s'\]" % (struct.unpack_from("<i", out["card"][2][0], 40)[0], SONG), text), "with its letter", text[-200:])
    s, _, _, text = out["new"]
    check("signed in" in text and "name" in s, "a card with no name yet gets one", s)
    check("name" in out["none"][0], "without a card it is asked, as before", out["none"][0])
    s, names, raw, text = out["course"]
    check("signed in" in text and s[-3:] == ["totalresult", "ranking", "ending"], "a course still shows its ranking", (s[-4:], text[-300:]))
    check(names[1] == "MARINA" and len(raw[1]) == 1188 and struct.unpack_from("<i", raw[1], 792)[0] > 0,
          "with the card's name on its total", names)
    shutil.rmtree(scratch, ignore_errors=True)
    print("test_cardname: %s" % ("%d FAILED" % len(FAILED) if FAILED else "PASSED"))
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
