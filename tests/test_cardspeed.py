#!/usr/bin/env python3
"""test_cardspeed.py - a card keeps how fast the notes go, not the multiplier.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_cardspeed.py EZ2PLAY SCRATCH

  * a card from before the number plays at its percent, and gets the number;
  * from then on a song of another tempo runs at that number, the card keeps it
    as it was, and a change made in a song is what is kept;
  * two cards have one each, and nobody without a card is moved by one;
  * without a card every song starts at the game's 250%.

It needs the game (EZ2_ROOT, EZ2_EXE) and skips without it.
"""
import hashlib, os, pty, re, shutil, subprocess, sys, threading, tty
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_course import tree, check, FAILED


def reader(side, uid):
    """A reader as the game sees one, a serial line: it says its side and its card."""
    a, b = pty.openpty()
    tty.setraw(b)

    def talk():
        got = b""
        while b"HOST CONNECTED" not in got:
            got += os.read(a, 4096)
        os.write(a, ('@NFC {"ev":"hello","side":%d}\n@NFC {"ev":"signin","uid":"%s","name":"%s"}\n'
                     % (side, uid, uid)).encode())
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
    shutil.rmtree(scratch, ignore_errors=True)
    os.makedirs(scratch)
    links = os.path.join(scratch, "tree")
    tree(game, links)

    def leaf(uid):
        return hashlib.sha256(uid.encode()).hexdigest()[:16] + ".ini"

    def run(name, *args, **more):
        # a card that signs in just after a select opened counts from the next one
        # (a busy machine): the stages before it are left out, a run with none left again
        for _ in range(8):
            at, kept, out = once(name, *args, **more)
            if not args[0]:
                break
            was = out[:max(0, out.find("options applied"))].count("readout")
            if "options applied" in out and out.count("signed in") == len(args[0]) and len(at) - was >= min(2, len(at)):
                at = at[was:]
                break
        check("(timed out)" not in out and at[-1][0], "%s: every song started" % name, out[-600:])
        return at, kept, out

    def once(name, cards, more=("--auto",), script="", stages=3):
        d = os.path.join(scratch, name)
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(os.path.join(d, "ez2port", "cards"))
        with open(os.path.join(d, "ez2port", "settings.ini"), "w") as f:
            f.write("[Port]\nCreditCoins = 0\nCardReader = %s\nUpdateCheck = off\n"
                    % (", ".join(reader(n + 1, uid) for n, uid in enumerate(cards)) or "off"))
        for uid, text in cards.items():
            with open(os.path.join(d, "ez2port", "cards", leaf(uid)), "w") as f:
                f.write("Name = %s\n%s" % (uid, text))
        env = dict(os.environ, XDG_CONFIG_HOME=d, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy",
                   EZ2_ORACLE_UNPACED="1", EZ2_ORACLE_MAX_FRAMES="200000",
                   EZ2_TRACE_SCREENS="1", EZ2_ORACLE_SCRIPT=os.path.join(d, "run.osc"))
        for k in ("EZ2_FAITHFUL", "EZ2_THEME", "EZ2_ORACLE_OUT"):
            env.pop(k, None)
        with open(env["EZ2_ORACLE_SCRIPT"], "w") as f:
            f.write(script + "screen select\n" * 3 + "screen modeintro\nat 5\nquit\n")
        args = [ez2play, "--root", links, "--exe", exe, "--select", "--mode", "StreetMix", "--no-bga",
                "--fast", *more]
        with open(os.path.join(d, "log"), "w") as log:
            try:
                subprocess.run(args, env=env, stdout=log, stderr=log, timeout=150)
            except subprocess.TimeoutExpired:
                log.write("(timed out)\n")
        out = open(os.path.join(d, "log"), errors="replace").read()
        kept = []
        for uid in cards:
            t = open(os.path.join(d, "ez2port", "cards", leaf(uid))).read()
            kept.append({k: int(v) for k, v in re.findall(r"^(\w+) = (\d+)$", t, re.M)})
        # each stage's percent, number and tempo
        at = [(int(p), int(n), int(float(b))) for p, n, b in
              re.findall(r"scroll: (\d+)% [^\n]* (\d+) BPM readout.*?at ([\d.]+) bpm", out, re.S)]
        return at + [(0, 0, 0)] * (stages - len(at)), kept, out

    N = "NoteSpeed = 520\nSpeed = 400\n"
    # autoplay takes the first song of the list, three times; this takes another
    other = ("screen select\nat 200\ntt p1 1 %d\nwait 100\npress p1k1 3\nwait 50\npress p1k1 3\n"
             "screen play\nat 5\nquit\n")
    jobs = {
        "none": lambda: run("none", {}),
        "before": lambda: run("before", {"AA": "Speed = 400\n"}),
        "after": lambda: run("after", {"AA": N}),
        **{"other%d" % n: (lambda n=n: run("other%d" % n, {"AA": N}, (), other % n, 1)) for n in (30, 45)},
        "changed": lambda: run("changed", {"AA": N}, script="screen play\nscreen play\nat 100\npress fx4 3\nwait 20\n"),
        "two": lambda: run("two", {"AA": N, "BB": "NoteSpeed = 750\n"}, ["--auto", "--players", "2"]),
        "one": lambda: run("one", {"AA": N}, ["--auto", "--players", "2"]),
    }
    with ThreadPoolExecutor(max_workers=4) as pool:
        out = dict(zip(jobs, pool.map(lambda n: jobs[n](), jobs)))

    def near(at, number):                       # to the nearest percent
        return abs(at[1] - number) <= at[2] // 100 + 1

    at, _, _ = out["none"]
    check([p for p, _, _ in at] == [250] * 3, "without a card, the game's 250% every time", at)
    at, kept, _ = out["before"]
    check(at[0][0] == 400 and near(at[-1], at[0][1]) and kept[0].get("NoteSpeed") == at[0][1],
          "an older card plays at its percent once, and gets its number", (at, kept))
    at, kept, _ = out["after"]
    every = at + [out["other%d" % n][0][0] for n in (30, 45)]
    check(len({b for _, _, b in every}) > 1, "the songs have more than one tempo", every)
    check(all(near(a, 520) for a in every), "a card's number, whatever the tempo", every)
    check(kept[0].get("NoteSpeed") == 520 and kept[0].get("Speed") == at[-1][0], "...stays as it was", kept)
    at, kept, _ = out["changed"]
    new = at[-2][2] * (at[-2][0] + 25) // 100      # the change is in the second of the three
    check(near(at[-2], 520) and near(at[-1], new) and kept[0].get("NoteSpeed") == new,
          "a change made in a song is what is kept", (at, new, kept))
    at, kept, _ = out["two"]
    check([k.get("NoteSpeed") for k in kept] == [520, 750] and near(at[-1], 520) and
          near((0, at[-1][2] * kept[1].get("Speed", 0) // 100, at[-1][2]), 750), "two cards, each their own", (at, kept))
    at, _, text = out["one"]
    two = [int(x) for x in re.findall(r"scroll: 2P runs\D*(\d+)%", text)]
    check(near(at[-1], 520) and two[-1:] == [250], "2P without a card stays at the game's", (at, two))
    shutil.rmtree(links, ignore_errors=True)
    print("test_cardspeed: %s" % ("%d FAILED" % len(FAILED) if FAILED else "PASSED"))
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
