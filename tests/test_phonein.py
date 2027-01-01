#!/usr/bin/env python3
"""test_phonein.py - signing in from a phone, with no card reader at all.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_phonein.py EZ2PLAY SCRATCH

  * a phone that is new here asks for a side, and START there makes its player; what it
    told of itself went over the network hidden;
  * START held on the mode select puts up a code: whoever has it is added to the player who
    is in, or is a new one, or with a phone code somebody the game knows;
  * nobody is signed in without START, by a code that is no longer up, or twice with the
    same request.

It needs the game (EZ2_ROOT, EZ2_EXE) and skips without the game.
"""
import os, re, shutil, sys, time, urllib.error

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_course import check, FAILED
from test_cardphone import Game, PORT, get
from phoneclient import Phone, totp

SECRET = "JBSWY3DPEHPK3PXP" * 2
OLD = "04A1B2C3D4E5F6"


def main():
    ez2play, scratch = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    game, exe = os.environ.get("EZ2_ROOT", ""), os.environ.get("EZ2_EXE", "")
    if not game or not exe:
        print("SKIP: the game (EZ2_ROOT and EZ2_EXE name it)")
        return 77
    shutil.rmtree(scratch, ignore_errors=True)
    cards = os.path.join(scratch, "ez2port", "cards")
    os.makedirs(cards)

    def kept(uid):
        try:
            return dict(re.findall(r"^([\w.]+) = (.*)$", open(os.path.join(cards, Phone(uid, get).leaf + ".ini")).read(), re.M))
        except FileNotFoundError:
            return {}

    def seat(p, want, most=10):
        end = time.time() + most
        while time.time() < end and p.me().get("seat", {}).get("is") != want:
            time.sleep(0.05)
        return p.me().get("seat", {}).get("is") == want

    def door(g, times=1):
        if not g.wait(r"the code says http://[\d.]+:%d/#k=E4[0-9A-F]{14}\n" % PORT, 40, times):
            return None
        return Phone(re.findall(r"#k=(E4[0-9A-F]{14})", g.out)[times - 1], get)

    def ask(p, **q):
        try:
            return p.play(**q)
        except urllib.error.HTTPError as e:
            return e.code

    with open(os.path.join(cards, Phone(OLD, get).leaf + ".ini"), "w") as f:
        f.write("Name = ROGA\nNoteSkin = 3\nStages = 9\nPhoneCode = %s %s 0\n" % (OLD, SECRET))

    # a new phone, START on the title, then a second phone by the code
    app = Phone("E2010203040506FF", get)
    g = Game(ez2play, game, exe, scratch, None, "screen title\nat 480\npress start1 6\nscreen mode\nat 200\ndown start1\nwait 100\nup start1\nat 900\nquit\n", "")
    try:
        check(g.wait(r"phones: .*%d" % PORT) and g.wait("screen: title"), "the title", g.out[-900:])
        check(app.me() == {} and ask(app, side=1) == 404, "a phone nobody knows has to say a name")
        check(ask(app, side=1, name="ki ki") == {"ok": 1} and seat(app, "waits"), "it asks, and waits for START", app.me())
        check(not kept(app.uid), "nobody is made before it")
        check(g.wait("signed in") and g.wait("screen: mode") and app.me().get("name") == "KI KI" and seat(app, "in"), "START makes the player", g.out[-900:])
        check(kept(app.uid).get("Name") == "KI KI" and app.uid not in g.out, "with a file of their own", kept(app.uid))
        web = door(g)
        check(web and web.me().get("door") == {"side": 1, "name": "KI KI"}, "START held: a code, for a phone of who is in", g.out[-900:])
        check(ask(web) == {"ok": 1} and seat(web, "in") and web.me().get("name") == "KI KI", "which is theirs now", web.me())
        check(kept(app.uid).get("AddedCard") == web.uid, "and in their file", kept(app.uid))
        check("door" not in web.me(), "the code is used up")
    finally:
        g.end()

    # nobody in: a new player by the code, and one who has a phone code
    steps = "screen title\nat 60\npress start1 6\nscreen mode\nat 100\ndown start1\nwait 100\nup start1\nat %d\nquit\n"
    g = Game(ez2play, game, exe, scratch, None, steps % 700, "", ("--screen", "mode", "--shot", os.path.join(scratch, "door.bmp"), "--shot-skip", "260"))
    try:
        web = door(g)
        check(web and web.me() == {"door": {"side": 1, "name": ""}} and ask(web) == 404, "a code for somebody new, who has to say a name", g.out[-900:])
        check(ask(Phone("E4" + "0" * 14, get), name="X") == 404, "a code that never was")
        n = web.door()["nonce"]
        check(web.play(name="WEB", nonce=n) == {"ok": 1} and seat(web, "in") and ask(web, name="WEB", nonce=n) == 404, "signed in, once", web.me())
        check(kept(web.uid).get("Name") == "WEB", "a new player", kept(web.uid))
    finally:
        g.end()
    g = Game(ez2play, game, exe, scratch, None, steps % 900, "")
    try:
        web = door(g)
        check(ask(web, code="000000" if totp(SECRET) != "000000" else "111111") == {"ok": 1} and seat(web, "wrong"), "a wrong phone code", web.me())
        check(ask(web, code=totp(SECRET)) == {"ok": 1} and seat(web, "in") and web.me().get("name") == "ROGA", "the right one: that player", web.me())
        k = kept(OLD)
        check(k.get("AddedCard") == web.uid and k["Stages"] == "9" and k["NoteSkin"] == "3", "with the phone added, and the rest as it was", k)
        time.sleep(0.3)
        known = Phone(web.uid, get)
        check(ask(known, side=2) == {"ok": 1} and seat(known, "waits") and known.me()["seat"]["side"] == 2, "asked for on the other side", known.me())
    finally:
        g.end()
    if not FAILED and "EZ2_KEEP" not in os.environ:
        shutil.rmtree(scratch, ignore_errors=True)
    print("test_phonein: %s" % ("%d FAILED" % len(FAILED) if FAILED else "PASSED"))
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
