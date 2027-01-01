#!/usr/bin/env python3
"""test_cardphone.py - a player's settings set on their phone, and a result for it.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_cardphone.py EZ2PLAY SCRATCH

  * with nobody signed in, and no reader at all, they go to the player's file;
  * the next sign-in has them, whatever the reader still remembers, and the reader is told;
  * set while a song is chosen or played, they are kept after it, which was played with
    others; what the reader and the phone say is one thing;
  * the song, lost or not, is among the player's results, with its gauge.

It needs the game (EZ2_ROOT, EZ2_EXE) and skips without the game.
"""
import hashlib, hmac, json, os, pty, re, shutil, socket, subprocess, sys, threading, time, tty, urllib.error, urllib.parse, urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_course import check, FAILED

UID = "04A1B2C3D4E5F6"
LEAF = hashlib.sha256(UID.encode()).hexdigest()[:16]
WHO = hashlib.sha256(("EZ2PORT phone/" + LEAF).encode()).hexdigest()
with socket.socket() as s:
    s.bind(("127.0.0.1", 0))
    PORT = s.getsockname()[1]                   # somebody may be playing on this machine
HAS = {"NoteSkin": 2, "Fader": 3}               # what the reader still has


def get(path, q):
    with urllib.request.urlopen("http://127.0.0.1:%d" % PORT + path + "?" + q, timeout=5) as r:
        return json.load(r)


def settings():
    return get("/api/settings", "who=" + WHO)


def change(**q):
    s = urllib.parse.urlencode(dict(who=WHO, nonce=settings()["nonce"], **q))
    return get("/api/set", s + "&sig=" + hmac.new(LEAF.encode(), s.encode(), hashlib.sha256).hexdigest())


class Reader:
    def __init__(self):
        self.a, self.b = pty.openpty()
        tty.setraw(self.b)
        self.got = b""
        threading.Thread(target=self.talk, daemon=True).start()

    def talk(self):
        while b"HOST CONNECTED" not in self.got:
            self.got += os.read(self.a, 4096)
        os.write(self.a, ('@NFC {"ev":"hello","side":1}\n@NFC {"ev":"signin","uid":"%s","name":"ROGA","plays":900,"pin":"","opts":%s}\n'
                          % (UID, json.dumps(HAS))).encode())
        while True:
            self.got += os.read(self.a, 4096)


class Game:
    def __init__(self, ez2play, game, exe, d, reader, script, mode="StreetMix", more=()):
        """`mode` "" = the mode select is shown, and the game runs at its own pace."""
        os.makedirs(os.path.join(d, "ez2port", "cards"), exist_ok=True)
        os.makedirs(os.path.join(d, "ez2port", "themes", "menus", "screens"), exist_ok=True)
        with open(os.path.join(d, "ez2port", "settings.ini"), "w") as f:
            f.write("[Port]\nCreditCoins = 0\nAttractSong = off\nThemes = menus\nPhones = on\nUpdateCheck = off\nCardReader = %s\n"
                    % (os.ttyname(reader.b) if reader else "off"))
        with open(os.path.join(d, "ez2port", "themes", "menus", "screens", "flow.ini"), "w") as f:
            f.write("[skip.warning]\nscreen = warning\n" + (mode and "[skip.mode]\nscreen = mode\nmode = %s\n" % mode))
        with open(os.path.join(d, "run.osc"), "w") as f:
            f.write(script)
        env = dict(os.environ, XDG_CONFIG_HOME=d, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy", EZ2_TRACE_SCREENS="1", EZ2_PHONE_TEST_PORT=str(PORT),
                   EZ2_ORACLE_SCRIPT=os.path.join(d, "run.osc"))
        if mode:
            env["EZ2_ORACLE_UNPACED"] = "1"
        for k in ("EZ2_FAITHFUL", "EZ2_THEME", "EZ2_ORACLE_OUT"):
            env.pop(k, None)
        self.out = ""
        self.p = subprocess.Popen(["stdbuf", "-oL", ez2play, "--root", game, "--exe", exe, "--select", "--no-bga", "--fast", *more], env=env,
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        threading.Thread(target=self.listen, daemon=True).start()

    def listen(self):
        for line in self.p.stdout:
            self.out += line.decode(errors="replace")

    def wait(self, what, most=60, times=1):
        end = time.time() + most
        while time.time() < end and self.p.poll() is None:
            if len(re.findall(what, self.out)) >= times:
                return True
            time.sleep(0.05)
        return len(re.findall(what, self.out)) >= times

    def end(self):
        if self.p.poll() is None:
            self.p.terminate()
        self.p.wait()


def main():
    ez2play, scratch = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    game, exe = os.environ.get("EZ2_ROOT", ""), os.environ.get("EZ2_EXE", "")
    if not game or not exe:
        print("SKIP: the game (EZ2_ROOT and EZ2_EXE name it)")
        return 77
    shutil.rmtree(scratch, ignore_errors=True)
    file = os.path.join(scratch, "ez2port", "cards", LEAF + ".ini")

    def kept():
        return dict(re.findall(r"^([\w.]+) = (.*)$", open(file).read(), re.M))

    os.makedirs(os.path.dirname(file))
    with open(file, "w") as f:
        f.write("Name = ROGA\nNoteSkin = 1\nFader = 1\nReaderPlays = 4\n")
    g = Game(ez2play, game, exe, scratch, None, "")
    try:
        check(g.wait(r"phones: .*%d" % PORT) and g.wait("screen: title"), "the title, with the phones on", g.out[-900:])
        check(change(NoteSkin=7, NoteSpeed=444) == {"ok": 1} and g.wait("2 settings from a phone", 10), "set with nobody signed in", g.out[-900:])
        time.sleep(0.5)
        k = kept()
        check(k["NoteSkin"] == "7" and k["NoteSpeed"] == "444" and k["Fader"] == "1" and k["FromPhone"] == "1", "they are in the file", k)
        check(settings()["waits"] == 0, "and the phone hears that they are kept")
    finally:
        g.end()

    r = Reader()
    g = Game(ez2play, game, exe, scratch, r,
             "screen title\nat 1800\npress start1 6\nscreen select\nat 2500\npress p1k1 3\nwait 60\npress p1k1 3\n"
             "screen play\nat 60\npress p1k3 3\nscreen select\nat 3000\nquit\n")
    try:
        check(g.wait("signed in") and g.wait("screen: select"), "signed in", g.out[-900:])
        k = kept()
        check(k["NoteSkin"] == "7" and k["NoteSpeed"] == "444" and k.get("FromPhone", "0") == "0", "with the phone's, not the reader's", k)
        check(change(NoteSkin=5, NoteSpeed=500) == {"ok": 1} and g.wait("2 settings from a phone", 10), "changed while a song is chosen", g.out[-900:])
        check(g.wait("screen: play"), "a song", g.out[-900:])
        check(change(Fader=2, LaneCover=1) == {"ok": 1}, "changed in the song")
        check(settings()["waits"] == 1 and "settings from a phone" not in g.out.split("screen: play")[-1], "which is left alone")
        check(g.wait("screen: select", 90, 2) and g.wait("options applied", 20, 2), "the next select has them", g.out[-900:])
        time.sleep(0.5)
        k = kept()
        check([k[x] for x in ("NoteSkin", "NoteSpeed", "Fader", "LaneCover")] == ["5", "500", "2", "1"], "all are kept after it", k)
        check(k["Stages"] == "1", "and the song was the card's", k)
        check(settings()["waits"] == 0, "nothing waits")
        me = get("/api/me", "who=" + WHO)
        got = get("/api/results", "id=" + me["id"])["results"]
        check(len(got) == 1 and got[0]["mode"] == "StreetMix" and got[0]["failed"] == 1 and got[0]["pts"] == 0 and len(got[0]["gauge"]) > 1
              and sum(got[0]["counts"]) > 0, "the song is among the results", got)
        check(all(x in r.got for x in (b'"options"', b'"cover"')), "the reader was told", r.got[-600:])
    finally:
        g.end()
    if not FAILED:
        shutil.rmtree(scratch, ignore_errors=True)
    print("test_cardphone: %s" % ("%d FAILED" % len(FAILED) if FAILED else "PASSED"))
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
