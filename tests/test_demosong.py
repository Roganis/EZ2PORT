#!/usr/bin/env python3
"""test_demosong.py - a song plays itself between two rounds of the title.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_demosong.py EZ2PLAY SCRATCH

  * the title gives way to a song, that one to the title, and the next is another;
  * a START of either side ends it and is the title's: the mode select is next;
  * TEST opens the test menu, and a card ends it for the title;
  * the lamps of both sides' buttons light with its notes, and are out after it;
  * a reader hears of no song, and nothing is written in the game;
  * AttractSong = off: the title alone;
  * it is heard when the title's song is: ATTRACT SOUND off mutes both, but not in free play.

It needs the game (EZ2_ROOT and EZ2_EXE) and skips without it.
"""
import json, os, pty, re, shutil, subprocess, sys, threading, time, tty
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

    def run(name, seconds, script, last, limit, settings="", card_at=None, coins=0):
        """The screens in order, until `last` of them came or the time is up."""
        d = os.path.join(scratch, name)
        os.makedirs(os.path.join(d, "ez2port"))
        a, b = pty.openpty()
        tty.setraw(b)
        with open(os.path.join(d, "ez2port", "settings.ini"), "w") as f:
            f.write("[Port]\nCreditCoins = %d\nUpdateCheck = off\nCardReader = %s\n%s" % (coins, os.ttyname(b), settings))
        with open(os.path.join(d, "run.osc"), "w") as f:
            f.write(script)
        env = dict(os.environ, XDG_CONFIG_HOME=d, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy", EZ2_TRACE_SCREENS="1", EZ2_TRACE_LAMPS="1",
                   EZ2_DEMO_SECONDS=seconds, EZ2_ORACLE_SCRIPT=os.path.join(d, "run.osc"), EZ2_ORACLE_MAX_FRAMES="60000")
        for k in ("EZ2_FAITHFUL", "EZ2_THEME", "EZ2_ORACLE_OUT", "EZ2_ORACLE_UNPACED"):
            env.pop(k, None)
        log, heard = os.path.join(d, "log"), []
        with open(log, "wb") as out:
            p = subprocess.Popen([ez2play, "--root", game, "--exe", exe, "--select"], env=env, stdout=out, stderr=subprocess.STDOUT)

        def reader():
            rest = b""
            while True:
                rest += os.read(a, 4096)
                *lines, rest = rest.split(b"\n")
                for l in lines:
                    if b"HOST CONNECTED" in l:
                        os.write(a, b'@NFC {"ev":"hello","side":1}\n')
                    if b'"speed"' in l:
                        heard.append(l)
        threading.Thread(target=reader, daemon=True).start()
        end, seen, tapped = time.time() + limit, [], False
        while time.time() < end and p.poll() is None:
            text = open(log, errors="replace").read()
            seen = re.findall(r"^screen: (\w+)", text, re.M)
            if card_at in seen and not tapped:
                tapped = True
                time.sleep(1.5)
                os.write(a, ("@NFC %s\n" % json.dumps({"ev": "signin", "uid": "AA", "name": "AA"})).encode())
            if len(seen) >= last:
                break
            time.sleep(0.2)
        p.terminate()
        p.wait(30)              # the title may be loading, which a close waits for
        text = open(log, errors="replace").read()
        return seen, re.findall(r"^demo: (\S+)", text, re.M), heard, text

    press = "screen demo\nat 60\npress %s 3\n"
    jobs = {
        "loop": lambda: run("loop", "1,12", "", 5, 120),
        "start1": lambda: run("start1", "1,30", press % "start1", 5, 100),
        "start2": lambda: run("start2", "1,30", press % "start2", 5, 100),
        "test": lambda: run("test", "1,30", press % "test", 4, 100),
        "card": lambda: run("card", "1,30", "", 4, 100, card_at="demo"),
        "off": lambda: run("off", "1,1", "", 3, 20, "AttractSong = off\n"),
        "free": lambda: run("free", "1,1", "", 3, 100, "AttractSound = off\n"),
        "coins": lambda: run("coins", "1,1", "", 3, 100, "AttractSound = off\n", coins=1),
    }
    with ThreadPoolExecutor(max_workers=3) as pool:
        got = dict(zip(jobs, pool.map(lambda n: jobs[n](), jobs)))
    want = {"loop": ["title", "demo", "title", "demo"], "start1": ["title", "demo", "title", "mode"],
            "start2": ["title", "demo", "title", "mode"], "test": ["title", "demo", "test"],
            "card": ["title", "demo", "title"], "off": ["title"],
            "free": ["title", "demo"], "coins": ["title", "demo"]}
    for name, screens in want.items():
        check(got[name][0][1:] == screens, "%s: %s" % (name, " - ".join(screens)), (got[name][0], got[name][3][-500:]))
    songs = got["loop"][1]
    check(len(songs) == 2 and songs[0] != songs[1], "the second song is another", songs)
    check("two players: 7 lanes each" in got["loop"][3], "both sides play it", got["loop"][3][-500:])
    # the demo's own stretch of the log, its READY count (which pulses whole rows) left out
    text = got["loop"][3]
    song = text[text.index("screen: demo"):]
    song = song[:song.index("screen: title")]
    lit, ups, held = {}, {}, []
    for ms, lamp, on in re.findall(r"^lamp: (\d+) (P[12] (?:[1-5]|Turntable)) (on|off)", song, re.M):
        if on == "on":
            lit[lamp] = int(ms)
        elif lamp in lit:
            held.append((lamp, int(ms) - lit.pop(lamp)))
    for side in ("P1", "P2"):
        check(len({l for l, _ in held if l.startswith(side)}) >= 3, side + "'s buttons light with the notes", held[:20])
    check([h for h in held if h[0].startswith("P1")] and not lit, "no lamp stays lit after it", lit)
    silent = [bool(re.search(r"^demo: .*silent", got[n][3], re.M)) for n in ("loop", "free", "coins")]
    check(silent == [False, False, True], "it is heard when the title's song is", silent)
    check(not any(g[2] for g in got.values()), "a reader hears of no song", [g[2] for g in got.values()])
    if not FAILED:
        shutil.rmtree(scratch, ignore_errors=True)
    print("test_demosong: %s" % ("%d FAILED" % len(FAILED) if FAILED else "PASSED"))
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
