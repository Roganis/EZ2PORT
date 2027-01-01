#!/usr/bin/env python3
"""test_cardkept.py - a card keeps the two boosts, and where its player left the song list.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_cardkept.py EZ2PLAY SCRATCH

  * a credit's song and category are where the next credit opens, from the title;
  * a boost pressed in a song is on in the next credit's, and off again once
    pressed again;
  * a stage that was lost is kept, for the song list's lamp;
  * a song that is gone, or a category it is not in, does no harm;
  * with two cards the boosts are player 1's, and player 2's card keeps its own;
  * without a card the list opens on its first song and the boosts are off.

It needs the game (EZ2_ROOT, EZ2_EXE) and skips without it.
"""
import hashlib, os, re, shutil, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_course import check, FAILED
from test_cardspeed import reader

FLOW = "[skip.warning]\nscreen = warning\n[skip.mode]\nscreen = mode\nmode = StreetMix\n"


def main():
    ez2play, scratch = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    game, exe = os.environ.get("EZ2_ROOT", ""), os.environ.get("EZ2_EXE", "")
    if not game or not exe:
        print("SKIP: the game (EZ2_ROOT and EZ2_EXE name it)")
        return 77
    shutil.rmtree(scratch, ignore_errors=True)

    def leaf(d, uid):
        return os.path.join(d, "ez2port", "cards", hashlib.sha256(uid.encode()).hexdigest()[:16] + ".ini")

    def credit(name, cards, *how, **more):
        # frames run faster than the clock and a reader does not: a card that came
        # after the select opened is another try, with its file as it was
        d = os.path.join(scratch, name)
        for _ in range(5):
            was = {uid: open(leaf(d, uid)).read() if text is None else "Name = %s\n%s" % (uid, text)
                   for uid, text in cards.items()}
            got = once(name, was, *how, **more)
            if got[3][:max(0, got[3].find("screen: select"))].count("signed in") == len(cards):
                break
        check("(timed out)" not in got[3], "%s: played to its end" % name, got[3][-900:])
        return got

    def once(name, cards, move="", press="", args=()):
        """One credit's first song: what it was, how its boosts ended, the cards after it."""
        d = os.path.join(scratch, name)
        os.makedirs(os.path.join(d, "ez2port", "cards"), exist_ok=True)
        os.makedirs(os.path.join(d, "ez2port", "themes", "menus", "screens"), exist_ok=True)
        with open(os.path.join(d, "ez2port", "settings.ini"), "w") as f:
            f.write("[Port]\nCreditCoins = 0\nAttractSong = off\nThemes = menus\nCardReader = %s\nUpdateCheck = off\n"
                    % (", ".join(reader(n + 1, uid) for n, uid in enumerate(cards)) or "off"))
        with open(os.path.join(d, "ez2port", "themes", "menus", "screens", "flow.ini"), "w") as f:
            f.write(FLOW)
        for uid, text in cards.items():
            with open(leaf(d, uid), "w") as f:
                f.write(text)
        env = dict(os.environ, XDG_CONFIG_HOME=d, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy",
                   EZ2_TRACE_SCREENS="1", EZ2_ORACLE_UNPACED="1", EZ2_ORACLE_MAX_FRAMES="60000",
                   EZ2_ORACLE_SCRIPT=os.path.join(d, "run.osc"))
        for k in ("EZ2_FAITHFUL", "EZ2_THEME", "EZ2_ORACLE_OUT"):
            env.pop(k, None)
        with open(env["EZ2_ORACLE_SCRIPT"], "w") as f:
            f.write("screen title\nat 1800\npress start1 6\n%s"
                    "screen select\nat 150\n%spress p1k1 3\nwait 60\npress p1k1 3\nscreen play\n"
                    # nobody plays, so the stage is lost: that goes to the song list, with no result screen
                    "at 60\n%sscreen select\nat 5\nquit\n" % ("wait 60\npress start2 6\n" if len(cards) > 1 else "", move, press))
        try:
            r = subprocess.run([ez2play, "--root", game, "--exe", exe, "--select", "--no-bga", "--fast", *args],
                               env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=180)
            out = r.stdout.decode(errors="replace")
        except subprocess.TimeoutExpired as e:
            out = (e.stdout or b"").decode(errors="replace") + "\n(timed out)"
        song = re.findall(r"^stage 1 of \d+: .*?([^/\\]+)\.ez", out, re.M)
        tone = re.findall(r"bass boost (on|off), treble boost (on|off)", out)
        kept = []
        cs = os.path.join(d, "ez2port", "cards")
        out += "\nlost: %s" % [l for f in sorted(os.listdir(cs)) if f.endswith(".plays") for l in open(os.path.join(cs, f)) if l.startswith("fail ")]
        for uid in cards:
            text = open(leaf(d, uid)).read() if os.path.exists(leaf(d, uid)) else ""
            kept.append(dict(re.findall(r"^([\w.]+) = (.*)$", text, re.M)))
        return (song or [""])[0], "/".join((tone or [("", "")])[0]), kept, out

    go = "tt p1 1 24\nwait 120\n"
    next_page = "press fx3 3\nwait 90\n"

    def two_credits():
        a = credit("credits", {"AA": ""}, next_page * 3 + go, "press fx1 3\nwait 20\n")
        b = credit("credits", {"AA": None})
        return a, b, credit("credits", {"AA": None}, "", "press fx1 3\nwait 20\n")

    jobs = {
        "none": lambda: credit("none", {}),
        "credits": two_credits,
        "gone": lambda: credit("gone", {"AA": "LastSong.StreetMix = 3 nosuchsong\n"}),
        "moved": lambda: credit("moved", {"AA": "LastSong.StreetMix = 900 delight\n"}),
        "two": lambda: credit("two", {"AA": "BassBoost = 1\n", "BB": "TrebleBoost = 1\n"},),
    }
    with ThreadPoolExecutor(max_workers=5) as pool:
        out = dict(zip(jobs, pool.map(lambda n: jobs[n](), jobs)))

    first, tone, _, _ = out["none"]
    check(first and tone == "off/off", "without a card: the first song, no boost", (first, tone))
    a, b, c = out["credits"]
    last = a[2][0].get("LastSong.StreetMix", "")
    check(a[0] != first and last.split(" ")[0] not in ("", "0") and last.split(" ")[-1] in a[0],
          "another song, of another category, is on the card", (a[0], last))
    check(re.search(r"lost: \['fail StreetMix 0 %s" % re.escape(last.split(" ")[-1]), a[3]), "the stage that was lost is in the card's book, for its lamp", a[3][-200:])
    check(b[0] == a[0] and b[2][0].get("LastSong.StreetMix") == last, "the next credit opens on it, in its category", (a[0], b[0], b[2]))
    check(a[1] == "on/off" and b[1] == "on/off", "the boost pressed in it is on in the next one", (a[1], b[1]))
    check(c[1] == "off/off" and c[2][0].get("BassBoost") == "0", "pressed again it is off, and kept so", (c[1], c[2]))
    check(out["gone"][0] == first, "a song that is gone: the first one", out["gone"][0])
    check("delight" in out["moved"][0], "a category that is gone: the song all the same", out["moved"][0])
    _, tone, kept, _ = out["two"]
    check(tone == "on/off" and kept[0].get("BassBoost") == "1" and kept[1].get("TrebleBoost") == "1" and
          kept[1].get("BassBoost") == "0", "two cards: player 1's boosts, player 2's card as it was", (tone, kept))
    if not FAILED:
        shutil.rmtree(scratch, ignore_errors=True)
    print("test_cardkept: %s" % ("%d FAILED" % len(FAILED) if FAILED else "PASSED"))
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
