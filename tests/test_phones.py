#!/usr/bin/env python3
"""ez2phones with a made-up settings folder: what a phone is told, what it never is,
and that nothing it sends stops the next one from being answered.

With EZ2_ROOT and EZ2_EXE (the game's folder, its unpacked executable) the songs too.

SPDX-License-Identifier: GPL-3.0-or-later
"""
import hashlib, hmac, json, os, shutil, socket, struct, subprocess, sys, tempfile, time, urllib.parse

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from phoneclient import Phone

UI = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "reader", "phone", "assets", "ui")

UID, PIN, SECRET, ADDED = "04A23B91AABBCC", "0123456789abcdef0123456789abcdef", "JBSWY3DPEHPK3PXP", "E2001122334455FF"
sha = lambda s: hashlib.sha256(s.encode()).hexdigest()
leaf = lambda uid: sha(uid)[:16]
who = lambda uid: sha("EZ2PORT phone/" + leaf(uid))
fails = 0


def check(ok, what):
    global fails
    print("%s %s" % ("ok:  " if ok else "FAIL:", what))
    fails += not ok


def raw(data, wait=5.0):
    with socket.create_connection(("127.0.0.1", port), timeout=wait) as s:
        s.sendall(data)
        got = b""
        while True:
            try:
                b = s.recv(65536)
            except ConnectionResetError:
                break
            if not b:
                return got
            got += b
        return got


def ask(path, **q):
    if q:
        path += "?" + urllib.parse.urlencode(q)
    head, _, body = raw(b"GET " + path.encode() + b" HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n\r\n" % port).partition(b"\r\n\r\n")
    said.append(body)
    return int(head.split()[1]), body


def get(path, **q):
    code, body = ask(path, **q)
    return json.loads(body) if code == 200 else code


said = []
with socket.socket() as s:
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]

with tempfile.TemporaryDirectory() as d:
    cards = os.path.join(d, "cards")
    os.mkdir(cards)

    def player(uid, name, more="", plays=""):
        with open(os.path.join(cards, leaf(uid) + ".ini"), "w") as f:
            f.write("Name = %s\nStages = 12\n%s" % (name, more))
        if plays:
            with open(os.path.join(cards, leaf(uid) + ".plays"), "w") as f:
                f.write(plays)

    player(UID, 'ROGA', "ReaderName = ROGA\nReaderPin = %s\nReaderOptions = 0 0\nPhoneCode = %s %s 0\nAddedCard = %s\nRival = %s\n"
           "Recent.StreetMix = 1 babydance\n" % (PIN, UID, SECRET, ADDED, leaf("04FF")),
           "last StreetMix\nrank StreetMix 5000 20000\nplay StreetMix 1 9000 1 1 babydance\ngrade 8\nscore 123456\n")
    player("04FF", "KIKI", "", "play StreetMix 1 9100 1 1 babydance\ngrade 9\nscore 200000\nfail StreetMix 2 babydance\n")
    with open(os.path.join(cards, "notes.ini"), "w") as f:
        f.write("Name = NOBODY\n")
    root, exe = os.environ.get("EZ2_ROOT", ""), os.environ.get("EZ2_EXE", "")
    p = subprocess.Popen([sys.argv[1], "--root", root, "--exe", exe, "--config", d, "--build", "7", "--port", str(port),
                          "--ui", UI],
                         stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    try:
        end = time.time() + 10
        while time.time() < end:
            try:
                socket.create_connection(("127.0.0.1", port), timeout=1).close()
                break
            except OSError:
                time.sleep(0.05)

        r = get("/api/hello")
        check(r["game"] == "EZ2PORT" and r["proto"] == 1 and r["build"] == "7", "it says what it is")
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as u:
            u.settimeout(3)
            u.sendto(b"EZ2PORT?", ("127.0.0.1", port))
            check(u.recv(64) == b"EZ2PORT 1 %d" % port, "and is found by asking the network")

        r = get("/api/players")["players"]
        check(sorted(x["name"] for x in r) == ["KIKI", 'ROGA'], "the players, and no other file of the folder")
        me = get("/api/me", who=who(UID))
        check(me.get("name") == 'ROGA' and me == get("/api/me", who=who(ADDED)), "a phone is known by its card, an added one too")
        check(get("/api/me", who=who("04")) == {} and get("/api/me") == {}, "and another card is nobody's")
        r = get("/api/player", id=me["id"], mode="StreetMix")
        check([x["name"] for x in r["rivals"]] == ["KIKI"] and r["of"]["recent"] == ["babydance"], "their rivals and last songs")
        check(r["of"]["plays"] == [{"key": "babydance", "tier": 1, "score": 123456, "grade": 8, "ach": 9000, "all": 0}], "and plays")
        check(r["rank"]["StreetMix"]["pts"] == 5000, "and the rank the game worked out")
        check(get("/api/player", id=leaf(UID)) == 404, "a file's name is nobody's id")

        r = get("/api/live")
        check(r["at"] == "idle" and r["last"] == [], "nobody has played yet")
        line = {"ev": "live", "at": "play", "mode": "StreetMix", "song": "babydance", "pos": 0.5,
                "sides": [{"side": 1, "id": leaf(UID), "name": "x", "tier": 1, "lv": 9, "score": 5, "combo": 4, "max": 4,
                           "rate": 12.5, "gauge": 0.5, "failed": 0, "grade": 0, "all": 0}, {"side": 2, "id": "", "name": ""}]}

        def tell(x):
            p.stdin.write((json.dumps(x, separators=(",", ":")) + "\n").encode())
            p.stdin.flush()
            time.sleep(0.6)
        tell(line)
        r = get("/api/live")
        check(r["at"] == "play" and r["pos"] == 0.5 and r["song"]["key"] == "babydance", "the song being played")
        check(r["sides"][0]["id"] == me["id"] and r["sides"][0]["score"] == 5 and "id" not in r["sides"][1], "and who plays it")
        check(get("/api/live", since=r["turn"]) == {"turn": r["turn"], "same": 1}, "nothing new is said in a word")
        tell(dict(line, at="result", over=True))
        tell({"ev": "live", "at": "idle", "sides": []})
        p.stdin.write(b'{"ev":"live","at":\n{"cmd":"player","uid":"%s"}\nnonsense\n' % UID.encode())
        tell({"ev": "other"})
        r = get("/api/live")
        check(r["at"] == "idle" and len(r["last"]) == 1 and r["last"][0]["ago"] <= 5, "once over it is among the last ones")

        # a player's settings: theirs to read, and to change with their card's own signature
        r = get("/api/settings", who=who(UID))
        check(r["name"] == "ROGA" and r["set"]["NoteSkin"][1:] == [0, 11] and r["set"]["PanelSkin.StreetMix"][2] == 21 and r["covers"][0],
              "a player's settings, with what each can be")
        check(get("/api/settings", who=who("04")) == 404 and get("/api/settings") == 404, "and nobody else's")

        def change(uid, by=None, nonce=None, tail="", **q):
            n = nonce or get("/api/settings", who=who(uid))["nonce"]
            s = urllib.parse.urlencode(dict(who=who(uid), nonce=n, **q))
            sig = hmac.new(leaf(by or uid).encode(), s.encode(), hashlib.sha256).hexdigest()
            return n, get("/api/set?" + s + "&sig=" + sig + tail)
        check(change(UID, NoteSkin=12)[1] == 404 and change(UID, Stages=5)[1] == 404 and change(UID, NoteSkin="-1")[1] == 404 and change(UID)[1] == 404,
              "a value out of its range, no setting at all")
        check(change(UID, by="04FF", NoteSkin=3)[1] == 404 and get("/api/set", who=who(UID), NoteSkin=3) == 404, "another card's signature, and none")
        check(change(UID, nonce="0" * 32, NoteSkin=3)[1] == 404 and change(UID, tail="0", NoteSkin=3)[1] == 404, "a number the game never gave, a longer signature")
        n, r = change(UID, NoteSkin=3, NoteSpeed=412)
        check(r == {"ok": 1}, "changed")
        check(change(UID, nonce=n, NoteSkin=5)[1] == 404, "and not twice with the same number")
        check(change(ADDED, LaneCover=1)[1] == {"ok": 1}, "the phone that was added changes them too")
        told = []
        while not told or "LaneCover" not in told[-1]:
            x = p.stdout.readline()
            if x.startswith(b"{"):
                told.append(json.loads(x))
        check(len(told) == 2 and told[0]["ev"] == "set" and told[0]["id"] == leaf(UID) and told[1]["NoteSkin"] == 3 and told[1]["NoteSpeed"] == 412,
              "the game is told, and only of those: %s" % told)
        r = get("/api/settings", who=who(UID))
        check(r["waits"] == 1 and r["set"]["NoteSkin"][0] == 3, "they show at once")
        tell({"ev": "kept", "id": leaf(UID), "n": told[0]["n"]})
        check(get("/api/settings", who=who(UID))["waits"] == 1, "an older answer of the game's is not theirs")
        tell({"ev": "kept", "id": leaf(UID), "n": told[1]["n"]})
        r = get("/api/settings", who=who(UID))
        check(r["waits"] == 0 and r["set"]["NoteSkin"][0] == 0, "and then the file says")
        with open(os.path.join(cards, leaf(UID) + ".results"), "w") as f:
            f.write('{"t":5,"key":"babydance"}\n{"t":4,\nnonsense\n{"t":3}\n')
        check(get("/api/results", id=me["id"]) == {"results": [{"t": 5, "key": "babydance"}, {"t": 3}]}, "the last results, without a broken line")
        check(get("/api/results", id=leaf(UID)) == 404 and get("/api/results", id=get("/api/players")["players"][0]["id"]) in
              ({"results": []}, {"results": [{"t": 5, "key": "babydance"}, {"t": 3}]}), "by who they are")

        # the copy a phone keeps: theirs and their rivals', and a word on when it is out of date
        r, me = get("/api/keep", id=me["id"]), get("/api/me", who=who(UID))
        kiki = next(x["id"] for x in get("/api/players")["players"] if x["name"] == "KIKI")
        check(r["machine"] == get("/api/hello")["machine"] and len(r["machine"]) == 16 and r["stamp"] == me["stamp"], "a copy says which game's and of when")
        check(r["me"]["id"] == me["id"] and sorted(r["players"]) == sorted([me["id"], kiki]), "it has the player and their rivals")
        check(r["players"][kiki]["StreetMix"]["of"]["plays"][0]["score"] == 200000 and r["results"]["results"][0]["t"] == 5, "their scores and last results")
        check(list(get("/api/keep", id=kiki)["players"]) == [kiki], "a rival has not got them back")
        check(get("/api/keep", id=leaf(UID)) == 404 and get("/api/keep") == 404, "and nobody else's")
        with open(os.path.join(cards, leaf("04FF") + ".plays"), "a") as f:
            f.write("play StreetMix 2 8000 1 1 babydance\ngrade 7\nscore 1000\n")
        time.sleep(2.5)           # it looks every two seconds
        check(get("/api/me", who=who(UID))["stamp"] != me["stamp"], "a rival's new score is something new to keep")

        # signing in: what the game is told, and who can ask
        def game_hears(ev):
            while True:
                x = p.stdout.readline()
                if x.startswith(b"{") and json.loads(x)["ev"] == ev:
                    return json.loads(x)
        ask_ = lambda path, q: get(path + "?" + q)
        mine, new, web = Phone(ADDED, ask_), Phone("E2AA", ask_), Phone("E4BB", ask_)
        check(mine.play(side=2) == {"ok": 1}, "a player asks for a side")
        x = game_hears("play")
        check(x == {"ev": "play", "id": leaf(UID), "side": 2, "new": 0, "door": 0, "name": "", "code": ""}, "the game is asked, for the player's own file: %s" % x)
        check(mine.me()["seat"] == {"side": 2, "is": "sent"}, "and has not answered yet")
        tell({"ev": "seat", "side": 2, "id": leaf(UID), "is": "in"})
        check(mine.me()["seat"]["is"] == "in" and "seat" not in Phone("04FF", ask_).me(), "then it has, and only they are told")
        check(mine.play(side=3) == 404 and mine.play() == 404 and mine.play(side=1, by=leaf("04FF")) == 404, "no such side, another's signature")
        check(mine.play(side=1, nonce="0" * 32) == 404, "a number the game never gave")
        check(new.play(side=1) == 404 and new.play(side=1, code="123456") == 404, "a new phone says a name, and a code is for the other way in")
        check(new.play(side=1, name='no"b{o') == {"ok": 1}, "a new one")
        x = game_hears("play")
        check(x["id"] == leaf("E2AA") and x["new"] == 1 and '"' not in x["name"] and "{" not in x["name"], "the game gets its file's name, which was hidden: %s" % x)
        check(web.me() == {} and web.play(name="X") == 404, "a code that is not on the screen")
        tell({"ev": "door", "side": 1, "id": leaf("E4BB"), "name": ""})
        check(web.me() == {"door": {"side": 1, "name": ""}} and web.play() == 404 and web.play(code="12345") == 404, "one that is")
        check(web.play(name="X", side=2) == {"ok": 1}, "lets a new player in")
        x = game_hears("play")
        check(x["side"] == 1 and x["door"] == 1 and x["name"] == "X", "on its own side: %s" % x)
        tell({"ev": "door", "side": 1, "id": "", "name": ""})
        check("door" not in web.me() and web.play(name="X") == 404, "until it is closed")

        # the pages' own arithmetic (key.js), with the game's
        if shutil.which("node"):
            said_ = subprocess.run(["node", "-e", """const K = require(process.argv[1]), d = JSON.parse(process.argv[2]), id = "E2CC";
                console.log(K.sign(id, new URLSearchParams({ who: K.who(id), nonce: d.nonce, side: 1, name: "JS", ...K.hide(id, d) }).toString()))""",
                                    os.path.join(UI, "key.js"), json.dumps(new.door())], capture_output=True, text=True).stdout.strip()
            check(get("/api/play?" + said_) == {"ok": 1} and game_hears("play")["id"] == leaf("E2CC"), "a page signs and hides as the game reads it")

        # the pages, for a phone without the app
        for path, kind in (("/", b"text/html"), ("/app.js", b"text/javascript"), ("/app.css?x", b"text/css"), ("/gem0.webp", b"image/webp"), ("/icon.png", b"image/png")):
            head = raw(b"GET " + path.encode() + b" HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n\r\n" % port).partition(b"\r\n\r\n")[0]
            check(head.startswith(b"HTTP/1.1 200") and kind in head, "a page: " + path)

        for bad in (b"POST /api/players HTTP/1.1\r\n\r\n", b"GET ../../etc/passwd HTTP/1.1\r\n\r\n", b"\0\0\0\r\n\r\n",
                    b"GET /api/hello HTTP/1.1\r\nHost: example.org\r\n\r\n", b"GET /" + b"a" * 5000, b"GET /\r\n\r\n", b"GET / HTTP/1.1\r\nHost: example.org\r\n\r\n"):
            check(raw(bad)[:10] in (b"HTTP/1.1 4", b""), "refused: %r" % bad[:40])
        for path in ("/../phones.key", "/..", "/app.ini", "/.html", "/app.js/..", "/%2e%2e/phones.key", "/cards", "/api", "/api/helloo", "/disc?mode=StreetMix&key=../../song", "/api/song?mode=StreetMix&key=%2e%2e%2f",
                     "/api/songs?mode=" + "x" * 500, "/api/player?id=%00", "/cards/" + leaf(UID) + ".ini", "/phones.key"):
            check(get(path) == 404, "not there: " + path[:50])

        slow = [socket.create_connection(("127.0.0.1", port)) for _ in range(40)]
        for x in slow[:20]:
            x.sendall(b"GET /api")
        time.sleep(11)
        check(get("/api/hello")["proto"] == 1, "forty phones that never finish asking are let go")
        for x in slow:
            x.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
            x.close()

        if root:
            r = get("/api/songs", mode="StreetMix")["songs"]
            song = next(x for x in r if x["key"].lower() == "babydance")
            check(len(r) > 300 and song["lv"][0] > 0, "%d songs with their levels" % len(r))
            r = get("/api/song", mode="streetmix", key="babydance")
            hd = next(c for c in r["charts"] if c["tier"] == 1)
            check([x["name"] for x in hd["players"]] == ["KIKI", 'ROGA'], "a chart's players, the best first")
            code, bmp = ask("/disc", mode="StreetMix", key="babydance")
            check(code == 200 and bmp[:2] == b"BM" and len(bmp) == struct.unpack_from("<I", bmp, 2)[0], "its disc")
            r = get("/api/player", id=me["id"], mode="StreetMix")["of"]
            check(r["rows"][0]["key"].lower() == "babydance" and r["pts"] > 0, "and what it is worth")

        everything = b"".join(said).lower()
        for what, word in (("number", UID), ("added card", ADDED), ("PIN", PIN), ("secret", SECRET), ("file", leaf(UID)),
                           ("rival's file", leaf("04FF")), ("new phone's file", leaf("E2AA"))):
            check(word.lower().encode() not in everything, "no %s was ever sent" % what)
        p.stdin.close()
        check(p.wait(timeout=5) == 0, "it ends with the game")
    finally:
        if p.poll() is None:
            p.kill()
print("FAILED: %d" % fails if fails else "PASSED")
sys.exit(bool(fails))
