#!/usr/bin/env python3
"""test_songtabs.py - the song select's tabs, long and short.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_songtabs.py EZ2PLAY SCRATCH

  * without a card reader the strip is the game's own;
  * SongTabs = short: no levels and no letters, and a player's tab before HOT with
    every song by its level;
  * with a reader it is short by itself, and the player's tab has their name and the
    songs they played last;
  * a card whose last song was picked in a tab that is gone opens on it all the same;
  * a song played is the first in its player's tab;
  * two players have a tab each.

It needs the game (EZ2_ROOT and EZ2_EXE) and skips without it.
"""
import hashlib, os, re, shutil, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_course import check, FAILED
from test_cardspeed import reader

GONE = {"LV1", "LV10", "LV18+", "ABC", "YZ+", "OTH"}


def main():
    ez2play, scratch = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    game, exe = os.environ.get("EZ2_ROOT", ""), os.environ.get("EZ2_EXE", "")
    if not game or not exe:
        print("SKIP: the game (EZ2_ROOT and EZ2_EXE name it)")
        return 77
    shutil.rmtree(scratch, ignore_errors=True)

    def run(name, presses, settings="", cards={}, then=""):
        """The tabs in order as (name, songs, the one it is on, its level), and all it said."""
        d = os.path.join(scratch, name)
        for _ in range(6):
            shutil.rmtree(d, ignore_errors=True)
            os.makedirs(os.path.join(d, "ez2port", "cards"))
            for uid, text in cards.items():
                leaf = hashlib.sha256(uid.encode()).hexdigest()[:16] + ".ini"
                with open(os.path.join(d, "ez2port", "cards", leaf), "w") as f:
                    f.write("Name = %s\n%s" % (uid, text))
            with open(os.path.join(d, "ez2port", "settings.ini"), "w") as f:
                f.write("[Port]\nCreditCoins = 0\nAttractSong = off\nThemes = menus\nUpdateCheck = off\nCardReader = %s\n%s" %
                        (", ".join(reader(n + 1, uid) for n, uid in enumerate(cards)) or "off", settings))
            with open(os.path.join(d, "run.osc"), "w") as f:
                f.write("screen title\nat 1800\n%sscreen select\nat 60\n%s%squit\n" %
                        ("press start1 6\n" + ("wait 60\npress start2 6\n" if len(cards) > 1 else ""),
                         "".join("press %s 3\nwait 12\n" % p for p in presses), then))
            os.makedirs(os.path.join(d, "ez2port", "themes", "menus", "screens"))
            with open(os.path.join(d, "ez2port", "themes", "menus", "screens", "flow.ini"), "w") as f:
                f.write("[skip.warning]\nscreen = warning\n[skip.mode]\nscreen = mode\nmode = StreetMix\n")
            env = dict(os.environ, XDG_CONFIG_HOME=d, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy",
                       EZ2_TRACE_SCREENS="1", EZ2_ORACLE_UNPACED="1", EZ2_ORACLE_MAX_FRAMES="60000",
                       EZ2_ORACLE_SCRIPT=os.path.join(d, "run.osc"))
            for k in ("EZ2_FAITHFUL", "EZ2_THEME", "EZ2_ORACLE_OUT"):
                env.pop(k, None)
            try:
                out = subprocess.run([ez2play, "--root", game, "--exe", exe, "--select", "--no-bga", "--fast"], env=env,
                                     stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=150).stdout
            except subprocess.TimeoutExpired as e:
                out = (e.stdout or b"") + b"\n(timed out)"
            out = out.decode(errors="replace")
            # a card that came after the select opened: again
            if out.split("screen: select")[0].count(" signed in (") == len(cards):
                break
        return ([(a, int(n), k, int(l)) for a, n, k, l in
                 re.findall(r"^tab: (.*), (\d+) songs, on (.*) at level (\d+)$", out, re.M)], out)

    jobs = {
        "full": lambda: run("full", ["fx3"] * 52),
        "short": lambda: run("short", ["fx2"] + ["fx3"] * 30, "SongTabs = short\n"),
        "card": lambda: run("card", ["fx2", "fx3"], "", {"AA": "Recent.StreetMix = 1 delight\nRecent.StreetMix = 2 nosuchsong\n"
                                                               "Recent.StreetMix = 3 freedom\n"}),
        "level": lambda: run("level", [], "", {"AA": "LastSong.StreetMix = 21 delight\n"}),
        "own": lambda: run("own", [], "", {"AA": "LastSong.StreetMix = 999 freedom\nRecent.StreetMix = 1 freedom\n"}),
        # the second of the two played, and lost: back at the list, it is the first
        "after": lambda: run("after", ["fx2"], "", {"AA": "Recent.StreetMix = 1 delight\nRecent.StreetMix = 2 freedom\n"},
                             "tt p1 1 24\nwait 120\npress p1k1 3\nwait 60\npress p1k1 3\nscreen play\nscreen select\nat 5\n"),
        "two": lambda: run("two", ["fx2", "fx2"], "", {"AA": "Recent.StreetMix = 1 delight\n", "BB": "Recent.StreetMix = 1 freedom\n"}),
        "kept": lambda: run("kept", ["fx2"], "SongTabs = full\n", {"AA": ""}),
    }
    with ThreadPoolExecutor(max_workers=3) as pool:
        got = dict(zip(jobs, pool.map(lambda n: jobs[n](), jobs)))

    tabs, out = got["full"]
    names = [t[0] for t in tabs]
    check(names[:3] == ["HOT", "NEW", "ALL"] and GONE <= set(names) and "PLAYER 1" not in names,
          "without a reader the tabs are the game's", (names, out[-600:]))
    tabs, out = got["short"]
    names = [t[0] for t in tabs]
    turn = names[1:names.index("PLAYER 1", 2)] if names.count("PLAYER 1") > 1 else names
    check(names[:3] == ["HOT", "PLAYER 1", "HOT"] and not GONE & set(names) and turn != names,
          "SongTabs = short: the player's before HOT, no levels and no letters", (names, out[-600:]))
    every = max([t[1] for t in tabs if t[0] == "ALL"] or [0])
    check(tabs[1][1] >= every > 100 and tabs[1][3] == 1 and all(t[1] for t in tabs if t[0] != "CUSTOM"),
          "...theirs has every song, the easiest first, and no other is empty", tabs)
    tabs, out = got["card"]
    check([t[:3] for t in tabs[:3]] == [("HOT", tabs[0][1], tabs[0][2]), ("AA", 2, "delight"), ("HOT", tabs[0][1], tabs[0][2])],
          "with a card it is short, and theirs has their name and the songs they played last", (tabs, out[-600:]))
    tabs, out = got["level"]
    check(tabs and tabs[0][0] == "ALL" and tabs[0][2] == "delight", "a last song picked in a level's tab is opened on in ALL", (tabs, out[-600:]))
    tabs, out = got["own"]
    check(tabs and tabs[0][0] == "AA" and tabs[0][2] == "freedom", "one picked in their own tab, in that", (tabs, out[-600:]))
    tabs, out = got["after"]
    check([t[:3] for t in tabs[1:]] == [("AA", 2, "delight"), ("AA", 2, "freedom")] and "screen: play" in out,
          "a song played is the first of them, and the list is on it", (tabs, out[-600:]))
    tabs, out = got["two"]
    check([t[0] for t in tabs[1:]] == ["BB", "AA"] and [t[2] for t in tabs[1:]] == ["freedom", "delight"],
          "two players have one each", (tabs, out[-600:]))
    tabs, out = got["kept"]
    check(len(tabs) == 2 and tabs[1][0] != "AA", "SongTabs = full: the game's, card or not", (tabs, out[-600:]))
    if not FAILED:
        shutil.rmtree(scratch, ignore_errors=True)
    print("test_songtabs: %s" % ("%d FAILED" % len(FAILED) if FAILED else "PASSED"))
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
