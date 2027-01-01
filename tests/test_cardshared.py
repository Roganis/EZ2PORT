#!/usr/bin/env python3
"""test_cardshared.py - whoever has a profile on one card reader has it on the other.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_cardshared.py EZ2PLAY SCRATCH

  * a reader is asked for its players as it says hello, and the game keeps them;
  * a card tapped is answered with its player, or with nobody, on a menu;
  * and in a song, where a list that comes is asked for again afterwards;
  * a sign-in is known to the other reader at once, and so are options changed there;
  * a reader that missed the answer is put right at the sign-in;
  * one player's song is on their own reader: the other one hears nothing of it and
    changes nothing, unless it is the only one or has the player's card.

It needs the game (EZ2_ROOT and EZ2_EXE) and skips without it.
"""
import glob, hashlib, json, os, pty, shutil, subprocess, sys, threading, time, tty
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_course import check, FAILED

PIN = "00112233445566778899aabbccddeeff"


def player(uid, name, plays, **opts):
    return dict(uid=uid, name=name, pin=PIN, plays=plays, opts=opts, skins={"StreetMix": 2})


class Reader:
    def __init__(self, side, players, card=None):
        self.card = card
        self.a, b = pty.openpty()
        tty.setraw(b)
        self.name, self.side, self.players, self.heard, self.begun = os.ttyname(b), side, players, [], False
        threading.Thread(target=self.talk, daemon=True).start()

    def say(self, **e):
        os.write(self.a, ("@NFC %s\n" % json.dumps(e, separators=(",", ":"))).encode())

    def talk(self):
        got = b""
        while True:
            got += os.read(self.a, 4096)
            *lines, got = got.split(b"\n")
            for l in lines:
                if not l.startswith(b"@CMD "):
                    continue
                if b"HOST CONNECTED" in l and not self.begun:
                    self.begun = True
                    self.say(ev="hello", side=self.side, fw=8)
                    if self.card:
                        self.say(ev="signin", uid=self.card, name=self.card)
                m = json.loads(l[5:])
                if m["cmd"] == "players":
                    for p in self.players:
                        self.say(ev="player", **p)
                self.heard.append(m)

    def until(self, what, since=0, seconds=30.0):
        end = time.time() + seconds
        while time.time() < end:
            for m in self.heard[since:]:
                if what(m):
                    return m
            time.sleep(0.02)
        return None

    def tap(self, uid, known=False):
        """What the game says of a card, and how long it took."""
        n, t = len(self.heard), time.time()
        self.say(ev="card", uid=uid, known=known)
        m = self.until(lambda m: m["cmd"] == "player", n, 10.0)
        return m, time.time() - t


def main():
    ez2play, scratch = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    game, exe = os.environ.get("EZ2_ROOT", ""), os.environ.get("EZ2_EXE", "")
    if not game or not exe:
        print("SKIP: the game (EZ2_ROOT and EZ2_EXE name it)")
        return 77
    shutil.rmtree(scratch, ignore_errors=True)

    def start(name, readers, args, file=None, script=None):
        d = os.path.join(scratch, name)
        os.makedirs(os.path.join(d, "ez2port", "cards"))
        if file:
            with open(os.path.join(d, "ez2port", "cards", hashlib.sha256(file[0].encode()).hexdigest()[:16] + ".ini"), "w") as f:
                f.write(file[1])
        with open(os.path.join(d, "ez2port", "settings.ini"), "w") as f:
            f.write("[Port]\nCreditCoins = 0\nAttractSong = off\nUpdateCheck = off\nCardReader = %s\n" % ", ".join(r.name for r in readers))
        env = dict(os.environ, XDG_CONFIG_HOME=d, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy")
        for k in ("EZ2_FAITHFUL", "EZ2_THEME", "EZ2_ORACLE_OUT", "EZ2_ORACLE_SCRIPT"):
            env.pop(k, None)
        if script:
            env.update(EZ2_ORACLE_SCRIPT=os.path.join(d, "run.osc"), EZ2_ORACLE_MAX_FRAMES="60000")
            with open(env["EZ2_ORACLE_SCRIPT"], "w") as f:
                f.write(script)
        return subprocess.Popen([ez2play, "--root", game, "--exe", exe, "--no-bga", *args], env=env,
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL), os.path.join(d, "ez2port", "cards")

    def kept(cards, n):
        end = time.time() + 20
        while time.time() < end and len(glob.glob(cards + "/*.ini")) < n:
            time.sleep(0.05)
        return len(glob.glob(cards + "/*.ini"))

    def menus():
        a, b = Reader(1, [player("AA01", "ALICE", 3, NoteArrange=1, NoteSkin=4)]), Reader(2, [player("BB01", "BOB", 2)])
        g, cards = start("menus", [a, b], ["--start", "title"])
        try:
            r = {"files": kept(cards, 2)}
            r["alice"], r["took"] = b.tap("AA01")
            r["bob"], _ = a.tap("BB01")
            r["nobody"], _ = a.tap("CC01")
            n = len(a.heard)
            a.say(ev="signin", **player("CC01", "CARL", 0, NoteSkin=2))
            r["in"] = a.until(lambda m: m["cmd"] == "accepted", n)
            r["carl"], _ = b.tap("CC01")
            a.say(ev="options", uid="CC01", opts={"NoteSkin": 7, "AutoAssist": 1})
            time.sleep(0.5)
            r["changed"], _ = b.tap("CC01")
            n = len(b.heard)
            b.say(ev="signin", **player("AA01", "ALYCE", 1, NoteSkin=9))        # it had not heard
            r["late"] = b.until(lambda m: m["cmd"] == "player", n)
            r["still"], _ = a.tap("AA01", True)
            return r
        finally:
            g.kill()
            g.wait()

    def song():
        a = Reader(1, [player("AA01", "ALICE", 3)])
        g, cards = start("song", [a], ["--select", "--mode", "StreetMix", "--song", "delight", "--auto"],
                         ("AA01", "Name = ALICE\nReaderPlays = 3\nReaderName = ALICE\nReaderPin = %s\n" % PIN))
        try:
            r = {"files": 0, "song": a.until(lambda m: m["cmd"] == "speed" and m["pct"] > 0, 0, 60.0)}
            r["files"] = kept(cards, 1)
            r["alice"], r["took"] = a.tap("AA01")
            n = len(a.heard)
            a.say(ev="player", **player("DD01", "DORA", 1))
            time.sleep(0.5)
            r["not now"] = len(glob.glob(cards + "/*.ini"))
            r["asked"] = any(m["cmd"] == "players" for m in a.heard[n:])
            return r
        finally:
            g.kill()
            g.wait()

    def alone(name, sides, card=0):
        """One player on the left: which readers had the song, and whose keys were heard."""
        readers = [Reader(k, [], "EE01" if k == card else None) for k in sides]
        g, cards = start(name, readers, ["--select", "--mode", "StreetMix", "--auto"],     # by the song list: a card signs in there
                         script="screen select\nat 150\npress p1k1 3\nwait 40\npress p1k1 3\n")
        paged = lambda m: m["cmd"] == "speed" and m["pct"] > 0
        try:
            end = time.time() + 60.0
            while time.time() < end and not any(x.until(paged, 0, 0.0) or any(map(paged, x.heard)) for x in readers):
                time.sleep(0.02)
            time.sleep(1.0)
            r = {"song": [x.side for x in readers if any(map(paged, x.heard))], "moved": []}
            for x in readers:                       # each in turn: a speed key, and a cover
                n = [len(y.heard) for y in readers]
                x.say(ev="speed", step=25)
                time.sleep(0.6)
                x.say(ev="cover", on=1, skin=0, at=50, lon=0, lskin=0, lat=20)
                time.sleep(0.6)
                new = [m["cmd"] for y, k in zip(readers, n) for m in y.heard[k:]]
                r["moved"] += [(x.side, c) for c in ("speed", "green") if c in new]
            return r
        finally:
            g.kill()
            g.wait()

    with ThreadPoolExecutor(max_workers=5) as pool:
        m, s, both, one, theirs = [f.result() for f in (pool.submit(menus), pool.submit(song), pool.submit(alone, "both", (1, 2)),
                                                        pool.submit(alone, "one", (2,)), pool.submit(alone, "theirs", (1, 2), 2))]
    who = lambda p: p and (p.get("name"), p.get("plays"), p.get("pin"))
    check(m["files"] == 2, "the players the readers had are in the game", m["files"])
    check(who(m["alice"]) == ("ALICE", 3, PIN) and m["alice"]["opts"] == {"NoteArrange": 1, "NoteSkin": 4} and
          m["alice"]["skins"] == {"StreetMix": 2}, "reader 2 hears of reader 1's, with the options", m["alice"])
    check(m["took"] < 1.0, "...before the player has read the page", m["took"])
    check(who(m["bob"]) == ("BOB", 2, PIN), "...and the other way round", m["bob"])
    check(m["nobody"] == {"cmd": "player", "uid": "CC01"}, "a card nobody has is said to be", m["nobody"])
    check(m["in"] and who(m["carl"]) == ("CARL", 0, PIN), "registered on one, known to the other", m["carl"])
    check(m["changed"] and m["changed"]["opts"] == {"NoteSkin": 7, "AutoAssist": 1}, "options changed on one are the other's", m["changed"])
    check(who(m["late"]) == ("ALICE", 3, PIN), "a reader that had not heard is told at the sign-in", m["late"])
    check(who(m["still"]) == ("ALICE", 3, PIN) and m["still"]["opts"]["NoteSkin"] == 4, "...and changes nothing", m["still"])
    check(s["song"] and s["files"] == 1 and who(s["alice"]) == ("ALICE", 3, PIN) and s["took"] < 1.0, "in a song a card is answered too", s)
    check(s["not now"] == 1 and not s["asked"], "...and no file is written", s)
    only = lambda k: {"song": [k], "moved": [(k, "speed"), (k, "green")]}
    check(both == only(1), "one player's song is on their reader alone, and the other one's keys are nothing", both)
    check(one == only(2), "...on the only one there is, whichever side it says", one)
    check(theirs == only(2), "...and on the one that has their card", theirs)
    shutil.rmtree(scratch, ignore_errors=True)
    print("test_cardshared: %s" % ("%d FAILED" % len(FAILED) if FAILED else "PASSED"))
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
