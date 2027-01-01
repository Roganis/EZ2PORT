#!/usr/bin/env python3
"""test_readersearch.py - the search on the card reader, and its songs in the song select.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_readersearch.py EZ2PLAY SCRATCH

  * the reader is told the rows at the sign-in, how many songs there are once a mode
    is chosen, and again at every change;
  * the song list stays as it is until SHOW, and is then at the player's tab with
    the songs found, on the chart that was looked for;
  * it does so with the game's own strip of tabs too;
  * the card has it at the next credit; cleared, the tab is what was played last;
  * an added song is found by its chart's tempo;
  * a song that was to be cleared and is, is out of the list, which stays where it was;
  * of two players, each has their own.

It needs the game (EZ2_ROOT and EZ2_EXE) and skips without it.
"""
import hashlib, json, os, pty, re, shutil, struct, subprocess, sys, threading, time, tty
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_course import check, FAILED


class Reader:
    """One at the end of a serial line, that signs in and does `steps` when the song
    list is up: an event to send, each once the one before was answered."""

    def __init__(self, side, uid, steps):
        self.a, b = pty.openpty()
        tty.setraw(b)
        self.name, self.side, self.uid, self.steps = os.ttyname(b), side, uid, list(steps)
        self.rows, self.count, self.heard = {}, None, []
        threading.Thread(target=self.talk, daemon=True).start()

    def say(self, **e):
        os.write(self.a, ("@NFC %s\n" % json.dumps(e)).encode())

    def talk(self):
        got, begun = b"", False
        while True:
            got += os.read(self.a, 4096)
            *lines, got = got.split(b"\n")
            for l in lines:
                if b"HOST CONNECTED" in l and not begun:
                    begun = True
                    self.say(ev="hello", side=self.side)
                    self.say(ev="signin", uid=self.uid, name=self.uid)
                if not l.startswith(b"@CMD "):
                    continue
                m = json.loads(l[5:])
                if m["cmd"] == "searchrow":
                    self.rows[m["label"]] = m
                if m["cmd"] == "search":
                    self.count = m["n"]
                    self.heard.append((m["n"], {k: v["text"] for k, v in self.rows.items()}))
                    if m["n"] >= 0 and self.steps:
                        self.say(ev="search", **self.steps.pop(0))


def chart(bpm):
    """An added song's: a note or two, plain as the converters write them."""
    h = b"EZFF" + bytes([0, 8]) + b"test".ljust(0x80, b"\0") + struct.pack("<HfHIf", 192, bpm, 1, 1920, bpm)
    notes = b"".join(struct.pack("<IB", t, 1) + bytes([1, 100, 64, 0, 6, 0, 0, 0]) for t in (384, 768))
    return h, notes


def main():
    ez2play, scratch = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    game, exe = os.environ.get("EZ2_ROOT", ""), os.environ.get("EZ2_EXE", "")
    if not game or not exe:
        print("SKIP: the game (EZ2_ROOT and EZ2_EXE name it)")
        return 77
    shutil.rmtree(scratch, ignore_errors=True)

    def run(name, players, script, settings="", files=None):
        """players: [(card, steps, its file)]. The tabs as (name, songs, song, NM level), the readers, all it said."""
        d = os.path.join(scratch, name)
        for _ in range(6):
            shutil.rmtree(d, ignore_errors=True)
            os.makedirs(os.path.join(d, "ez2port", "cards"))
            readers = [Reader(n + 1, uid, steps) for n, (uid, steps, text) in enumerate(players)]
            for uid, _s, text in players:
                with open(card(name, uid), "w") as f:
                    f.write("Name = %s\n%s" % (uid, text))
            for path, data in (files or {}).items():
                p = os.path.join(d, "ez2port", path)
                os.makedirs(os.path.dirname(p), exist_ok=True)
                open(p, "wb").write(data)
            with open(os.path.join(d, "ez2port", "settings.ini"), "w") as f:
                f.write("[Port]\nCreditCoins = 0\nAttractSong = off\nThemes = menus\nUpdateCheck = off\nCardReader = %s\n%s" %
                        (", ".join(r.name for r in readers), settings))
            with open(os.path.join(d, "run.osc"), "w") as f:
                f.write("screen title\nat 1800\npress start1 6\n%sscreen select\n%squit\n" %
                        ("wait 60\npress start2 6\n" if len(players) > 1 else "", script))
            os.makedirs(os.path.join(d, "ez2port", "themes", "menus", "screens"))
            with open(os.path.join(d, "ez2port", "themes", "menus", "screens", "flow.ini"), "w") as f:
                f.write("[skip.warning]\nscreen = warning\n[skip.mode]\nscreen = mode\nmode = StreetMix\n")
            env = dict(os.environ, XDG_CONFIG_HOME=d, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy",
                       EZ2_TRACE_SCREENS="1", EZ2_ORACLE_UNPACED="1", EZ2_ORACLE_MAX_FRAMES="90000",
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
            if out.split("screen: select")[0].count(" signed in (") == len(players) and not any(r.steps for r in readers):
                break
        for r in readers:                           # the last word: no song list any more
            while r.heard and r.heard[-1][0] < 0 and len(r.heard) > 1:
                r.heard.pop()
            r.count = r.heard[-1][0] if r.heard else None
        return ([(a, int(n), k, int(l)) for a, n, k, l in
                 re.findall(r"^tab: (.*), (\d+) songs, on (.*) at level (\d+)$", out, re.M)], readers, out)

    def card(name, uid):
        return os.path.join(scratch, name, "ez2port", "cards", hashlib.sha256(uid.encode()).hexdigest()[:16] + ".ini")

    hard = [dict(at=0, lo=14, hi=20)]
    show = [dict(show=1)]
    wait = "at 60\nwait 2500\n"
    head, notes = chart(222.0)
    song = {"songs/fast/song.ini": b"[Song]\nKey = fast\nTitle = Fast One\nArtist = A\nCategory = CUSTOM\n[Charts]\nStreetMix.NM = 3\n",
            "songs/fast/streetmix1p-fast.ez": head}
    jobs = {
        "edit": lambda: run("edit", [("AA", hard + [dict(at=1, lo=9, hi=12), dict(at=2, step=1), dict(at=3, step=1), dict(at=4, step=1),
                                                    dict(clear=1)], "Recent.StreetMix = 1 delight\n")], wait + "press fx2 3\nwait 12\n"),
        "open": lambda: run("open", [("AA", [dict(), dict()], "Recent.StreetMix = 1 delight\n")], wait),
        "openfull": lambda: run("openfull", [("AA", [dict()], "Recent.StreetMix = 1 delight\n")], wait, "SongTabs = full\n"),
        "show": lambda: run("show", [("AA", hard + show, "Recent.StreetMix = 1 delight\n")], wait),
        "full": lambda: run("full", [("AA", hard + show, "")], wait + "press fx3 3\nwait 12\n", "SongTabs = full\n"),
        "chart": lambda: run("chart", [("AA", hard + show, "")], wait + "press p1k1 3\nwait 60\npress p1k1 3\nscreen play\nat 5\n"),
        "next": lambda: run("next", [("AA", [], "Search = 14 20 0 24 0 0 0\nSearchShown = 1\nRecent.StreetMix = 1 delight\n")],
                            "at 60\npress fx2 3\nwait 12\n"),
        "cleared": lambda: run("cleared", [("AA", [dict(clear=1), dict(show=1)],
                                            "Search = 14 20 0 24 0 0 0\nSearchShown = 1\nRecent.StreetMix = 1 delight\n")], wait),
        "added": lambda: run("added", [("AA", [dict(at=1, lo=16, hi=17), dict(at=2, step=1), dict(at=2, step=1)], "")], wait, files=song),
        "two": lambda: run("two", [("AA", [], "Recent.StreetMix = 1 delight\n"), ("BB", hard + show, "")], wait + "press fx2 3\nwait 12\n"),
    }
    with ThreadPoolExecutor(max_workers=3) as pool:
        got = dict(zip(jobs, pool.map(lambda n: jobs[n](), jobs)))

    tabs, (r,), out = got["edit"]
    n = [h[0] for h in r.heard]
    check(n[0] == -1 and set(r.heard[0][1].values()) == {"ANY"} and len(r.rows) == 5, "the rows at the sign-in, and no songs yet", r.heard[:2])
    n = n[n.index(max(n)):]
    check(len(n) >= 7 and n[0] > 100 and all(a >= b for a, b in zip(n[:6], n[1:6])) and n[1] < n[0] and n[-1] == n[0],
          "each change has its count, and clearing them has all again", r.heard)
    said = r.heard[-2][1]
    check(said == {"LEVEL": "LV 15 AND UP", "BPM": "150 - 180", "FROM": "CLASSIC", "TITLE": "A", "PLAYS": "NOT CLEARED"}, "...and says what it is", said)
    check([t[:3] for t in tabs[1:]] == [("AA", 1, "delight")] and tabs[0][0] == "HOT", "the song list is not moved by any of it", tabs)

    for name, what in (("open", "SEARCH pressed goes to the player's tab, once"), ("openfull", "...and makes it, with the game's own tabs")):
        tabs, (r,), out = got[name]
        check([t[:3] for t in tabs[1:]] == [("AA", 1, "delight")] and tabs[0][0] == "HOT", what, (tabs, out[-800:]))
    tabs, (r,), out = got["show"]
    check(len(tabs) == 2 and tabs[0][0] == "HOT" and tabs[1][0] == "AA" and tabs[1][1] == r.count > 5 and tabs[1][3] < 15,
          "SHOW brings the player's tab, with as many songs as the reader said", (tabs, r.count, out[-800:]))
    found, at = tabs[1][1:3] if len(tabs) > 1 else (0, "")
    kept = open(card("show", "AA")).read()
    check("Search = 14 20 0 24 0 0 0" in kept and "SearchShown = 1" in kept, "...and the card keeps it", kept)
    tabs, (r,), out = got["full"]
    check([t[0] for t in tabs] == ["HOT", "AA", "HOT"] and tabs[1][1] == found, "with the game's own tabs, theirs is before HOT", (tabs, out[-800:]))
    tabs, (r,), out = got["chart"]
    said = re.findall(r"^stage 1 of \d+: (.*)$", out, re.M)
    check(said and re.search(r"-(hd|shd|ex)\.ez$", said[0]), "a song found for its harder chart is played on that", (said, tabs, out[-800:]))
    tabs, (r,), out = got["next"]
    check(tabs[1:] and tabs[1][:3] == ("AA", found, at), "at the next credit it is there", (tabs, out[-800:]))
    tabs, (r,), out = got["cleared"]
    check(tabs[1:] and tabs[1][:3] == ("AA", 1, "delight"), "cleared and shown, theirs is what they played last", (tabs, out[-800:]))
    tabs, (r,), out = got["added"]
    n = [h[0] for h in r.heard][-4:]
    check(n[1] == n[0] + 1 and r.heard[-1][1]["BPM"] == "220 - 230", "an added song is found once its chart's tempo is read", r.heard)
    check([h[1]["FROM"] for h in r.heard[-3:]] == ["ANY", "CLASSIC", "BMS"] and n[2] + n[3] == n[1] and n[3] > 0,
          "the rank's two groups are all there is between them", r.heard)
    tabs, (r1, r2), out = got["two"]
    check([t[:2] for t in tabs[1:]] == [("BB", found), ("AA", 1)] and r1.count > r2.count, "player 2's search is theirs alone", (tabs, out[-800:]))
    if not FAILED:
        shutil.rmtree(scratch, ignore_errors=True)
    print("test_readersearch: %s" % ("%d FAILED" % len(FAILED) if FAILED else "PASSED"))
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
