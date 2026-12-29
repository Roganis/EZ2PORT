#!/usr/bin/env python3
"""test_lanecover.py - a lane cover is its player's own, set on their reader.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_lanecover.py EZ2PLAY SCRATCH [PICTURES]

  * a card's cover is on in its song, said to its reader and in its green number,
    and the player beside it has neither;
  * one set in a song is up at once, for that player alone, and on their card;
  * a player without a card has theirs for the credit, and no longer;
  * a lift is the same from below, and the two are counted together;
  * a cover changes what is drawn on its own field and nothing on the other's.

PICTURES keeps the shots there. It needs the game (EZ2_ROOT, EZ2_EXE) and skips
without it.
"""
import hashlib, json, os, pty, re, shutil, subprocess, sys, threading, tty
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_course import check, FAILED, HOLD, LET


class Reader:
    """One that signs its card in, if it has one, sets `cover` when a song begins,
    and keeps what the game says to it. `cover`: shown, design, percent; then the
    lift's three, if it has one, and how far the combo and the judgement
    are seen through."""

    def __init__(self, side, uid, cover=None):
        a, b = pty.openpty()
        tty.setraw(b)
        self.side, self.uid, self.cover, self.a, self.path, self.heard = side, uid, cover, a, os.ttyname(b), []
        threading.Thread(target=self.talk, daemon=True).start()

    def say(self, **ev):
        os.write(self.a, ("@NFC %s\n" % json.dumps(ev)).encode())

    def talk(self):
        rest = b""
        while True:
            rest += os.read(self.a, 4096)
            *lines, rest = rest.split(b"\n")
            for line in lines:
                if b"HOST CONNECTED" in line:
                    self.say(ev="hello", side=self.side)
                    if self.uid:
                        self.say(ev="signin", uid=self.uid, name=self.uid)
                at = line.find(b"{")
                try:
                    m = json.loads(line[at:]) if at >= 0 else {}
                except ValueError:
                    continue
                if m.get("cmd"):
                    self.heard.append(m)
                if m.get("cmd") == "speed" and m.get("song") and self.cover:
                    self.say(ev="cover", **dict(zip(("on", "skin", "at", "lon", "lskin", "lat", "combo", "judge"), self.cover + (0, 0, 20)[len(self.cover) - 3:])))

    def got(self, cmd):
        return [m for m in self.heard if m["cmd"] == cmd]


def main():
    ez2play, scratch = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    game, exe = os.environ.get("EZ2_ROOT", ""), os.environ.get("EZ2_EXE", "")
    if not game or not exe:
        print("SKIP: the game (EZ2_ROOT and EZ2_EXE name it)")
        return 77
    shutil.rmtree(scratch, ignore_errors=True)

    def once(name, readers, cards, players, end, more, last):
        d = os.path.join(scratch, name)
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(os.path.join(d, "ez2port", "cards"))
        leaf = {u: os.path.join(d, "ez2port", "cards", hashlib.sha256(u.encode()).hexdigest()[:16] + ".ini") for u in cards}
        with open(os.path.join(d, "ez2port", "settings.ini"), "w") as f:
            f.write("[Port]\nCreditCoins = 0\nCardReader = %s\nUpdateCheck = off\n" % ", ".join(r.path for r in readers))
        for u, text in cards.items():
            with open(leaf[u], "w") as f:
                f.write("Name = %s\n%s" % (u, text))
        env = dict(os.environ, XDG_CONFIG_HOME=d, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy",
                   EZ2_TRACE_SCREENS="1", EZ2_ORACLE_MAX_FRAMES="60000", EZ2_ORACLE_SCRIPT=os.path.join(d, "run.osc"))
        for k in ("EZ2_FAITHFUL", "EZ2_THEME", "EZ2_ORACLE_OUT", "EZ2_ORACLE_UNPACED"):
            env.pop(k, None)
        with open(env["EZ2_ORACLE_SCRIPT"], "w") as f:
            f.write("screen select\nat 90\npress p1k1 3\nwait 40\npress p1k1 3\nscreen play\nat %d\n%s" % (end, last))
        try:                                    # at the clock's pace: the readers are real time
            r = subprocess.run([ez2play, "--root", game, "--exe", exe, "--select", "--mode", "StreetMix", "--no-bga",
                                "--players", str(players), *more],
                               env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=45)
            out = r.stdout.decode(errors="replace")
        except subprocess.TimeoutExpired as e:
            out = (e.stdout or b"").decode(errors="replace") + "\n(timed out)"
        kept = [dict(re.findall(r"^([\w.]+) = (.*)$", open(leaf[u]).read(), re.M)) for u in cards]
        return readers, kept, out

    def run(name, make, cards, players=2, end=420, more=("--auto",), last="quit\n"):
        for _ in range(8):                      # a card in after the list opened counts from the next song: another try
            got = once(name, make(), cards, players, end, more, last)
            if all(r.got("green") and (not r.uid or r.got("speed")[0]["pct"] != 250) for r in got[0]):
                break
        check("(timed out)" not in got[2] and all(r.got("green") for r in got[0]), "%s: the song played" % name, got[2][-700:])
        return got

    A = "ComboSeeThrough = 40\nJudgeSeeThrough = 15\nLaneCover = 1\nLaneCoverSkin = 1\nLaneCoverAt = 25\nNoteSpeed = 400\n"
    B = "NoteSpeed = 400\n"
    jobs = {
        "bare": lambda: run("bare", lambda: [Reader(1, "AA"), Reader(2, "BB")], {"AA": B, "BB": B}),
        "card": lambda: run("card", lambda: [Reader(1, "AA"), Reader(2, "BB")], {"AA": A, "BB": B}),
        "live": lambda: run("live", lambda: [Reader(1, "AA"), Reader(2, "BB", (1, 5, 20, 1, 3, 30, 70, 90))], {"AA": A, "BB": B}),
        # and out, both STARTs held: the credit is over
        "guest": lambda: run("guest", lambda: [Reader(1, None, (1, 7, 40))], {}, 1, 420, (),
                             HOLD + "wait 240\n" + LET + "wait 30\nquit\n"),
        "guest0": lambda: run("guest0", lambda: [Reader(1, None)], {}, 1),
    }
    with ThreadPoolExecutor(max_workers=4) as pool:
        out = dict(zip(jobs, pool.map(lambda n: jobs[n](), jobs)))

    def green(name, k):
        return ([0] + [m["n"] for m in out[name][0][k].got("green")])[-1]

    def near(a, b):
        return abs(a - b) <= 6

    plain = green("bare", 0)
    check(near(plain, 400) and near(green("bare", 1), 400), "no cover: the number as it was", (plain, green("bare", 1)))
    a, b = out["card"][0]
    check(a.got("cover")[-1] == {"cmd": "cover", "on": 1, "skin": 1, "at": 25, "lon": 0, "lskin": 0, "lat": 20, "combo": 40, "judge": 15} and not b.got("cover")[-1]["on"],
          "each reader hears its own player's", (a.got("cover"), b.got("cover")))
    check(near(green("card", 0), plain * 100 / 75) and near(green("card", 1), plain),
          "a quarter covered: that player's number alone goes up by a third", (green("card", 0), green("card", 1)))
    check(near(green("live", 1), plain * 2) and near(green("live", 0), plain * 100 / 75),
          "a cover and a lift, half between them, set in the song: twice the number, for them alone", (green("live", 0), green("live", 1)))
    ka, kb = out["live"][1]
    check((kb.get("LaneCover"), kb.get("LaneCoverSkin"), kb.get("LaneCoverAt")) == ("1", "5", "20") and
          (kb.get("Lift"), kb.get("LiftSkin"), kb.get("LiftAt")) == ("1", "3", "30") and (kb.get("ComboSeeThrough"), kb.get("JudgeSeeThrough")) == ("70", "90"), "...and on their card", kb)
    check((ka.get("LaneCover"), ka.get("LaneCoverSkin"), ka.get("LaneCoverAt")) == ("1", "1", "25") and (ka.get("ComboSeeThrough"), ka.get("JudgeSeeThrough")) == ("40", "15"), "...the other's as it was", ka)
    check(near(int(kb.get("NoteSpeed", 0)), 400), "the speed kept is the notes', without the cover", kb.get("NoteSpeed"))
    # the first number may be from just before the cover came; later ones are the held keys' (one is the speed)
    first = [m["n"] for m in out["guest"][0][0].got("green")][:2]
    check(any(near(n, green("guest0", 0) * 100 / 60) for n in first), "a player without a card has one too",
          (first, green("guest0", 0)))
    check(not out["guest"][0][0].got("cover")[-1]["on"], "...until the credit is over", out["guest"][0][0].got("cover"))

    # the pictures: one song, straight to it, a cover on either side in turn
    def shot(name, covers, size="640x480", mode="StreetMix", players=2):
        d = os.path.join(scratch, "shot-" + name)
        os.makedirs(os.path.join(d, "ez2port"))
        readers = [Reader(k + 1, None, c) for k, c in enumerate(covers)]
        with open(os.path.join(d, "ez2port", "settings.ini"), "w") as f:
            f.write("[Port]\nCardReader = %s\nUpdateCheck = off\n" % ", ".join(r.path for r in readers))
        env = dict(os.environ, XDG_CONFIG_HOME=d, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy")
        for k in ("EZ2_FAITHFUL", "EZ2_THEME", "EZ2_ORACLE_OUT", "EZ2_ORACLE_SCRIPT"):
            env.pop(k, None)
        to = os.path.join(d, "shot.bmp")
        r = subprocess.run([ez2play, "--root", game, "--exe", exe, "--mode", mode, "--song", "delight", "--no-bga", "--auto",
                            "--players", str(players), "--frames", "760", "--shot", to],
                           env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60)
        with open(os.path.join(d, "log"), "wb") as f:
            f.write(r.stdout)
        return to

    shots = {"none": (None, None), "first": ((1, 3, 40), None), "second": (None, (1, 5, 60)), "hidden": ((0, 3, 40, 0, 2, 50), (0, 5, 60)), "lift": (None, (0, 1, 30, 1, 2, 60))}
    with ThreadPoolExecutor(max_workers=4) as pool:
        files = dict(zip(shots, pool.map(lambda n: shot(n, shots[n]), shots)))

    def lit(name, y0=4, y1=120):                            # of each field, how much of it is not black, down to a quarter
        with open(files[name], "rb") as f:
            d = f.read()
        off, w, h = int.from_bytes(d[10:14], "little"), int.from_bytes(d[18:22], "little"), int.from_bytes(d[22:26], "little", signed=True)
        n = int.from_bytes(d[28:30], "little") // 8
        pitch = (w * n + 3) & ~3
        got = []
        for x0 in (30, 456):
            px = [d[off + (h - 1 - y if h > 0 else y) * pitch + x * n:][:3] for y in range(y0, y1, 3) for x in range(x0, x0 + 150, 3)]
            got.append(sum(max(p) > 12 for p in px) / len(px))
        return got
    if all(os.path.exists(f) for f in files.values()):
        for name, want, what in (("none", (0, 0), "nobody's cover, none drawn"), ("first", (1, 0), "player 1's is on player 1's field alone"),
                                 ("second", (0, 1), "player 2's on player 2's alone"), ("hidden", (0, 0), "one that is hidden is not drawn")):
            is_ = lit(name)
            check(all(g > 0.7 if k else g < 0.1 for g, k in zip(is_, want)), what, is_)
        up, plain = lit("lift", 170, 350), lit("none", 170, 350)
        check(up[1] > 0.7 and up[0] < 0.1 and max(plain) < 0.1, "a lift is under player 2's line alone", (up, plain))
        check(max(lit("lift")) < 0.1, "...and nothing over it", lit("lift"))
    else:
        check(False, "the pictures were taken", files)
    if len(sys.argv) > 3:
        for n, f in files.items():
            shutil.copy(f, os.path.join(sys.argv[3], n + ".bmp"))
    if not FAILED:
        shutil.rmtree(scratch, ignore_errors=True)
    print("test_lanecover: %s" % ("%d FAILED" % len(FAILED) if FAILED else "PASSED"))
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
