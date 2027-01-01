#!/usr/bin/env python3
"""ez2phones with a made-up settings folder: what a phone is told, what it never is,
and that nothing it sends stops the next one from being answered.

With EZ2_ROOT and EZ2_EXE (the game's folder, its unpacked executable) the songs too.

SPDX-License-Identifier: GPL-3.0-or-later
"""
import hashlib, hmac, json, os, socket, struct, subprocess, sys, tempfile, time, urllib.parse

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
    p = subprocess.Popen([sys.argv[1], "--root", root, "--exe", exe, "--config", d, "--build", "7", "--port", str(port)],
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

        for bad in (b"POST /api/players HTTP/1.1\r\n\r\n", b"GET ../../etc/passwd HTTP/1.1\r\n\r\n", b"\0\0\0\r\n\r\n",
                    b"GET /api/hello HTTP/1.1\r\nHost: example.org\r\n\r\n", b"GET /" + b"a" * 5000, b"GET /\r\n\r\n"):
            check(raw(bad)[:10] in (b"HTTP/1.1 4", b""), "refused: %r" % bad[:40])
        for path in ("/", "/api", "/api/helloo", "/disc?mode=StreetMix&key=../../song", "/api/song?mode=StreetMix&key=%2e%2e%2f",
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
                           ("rival's file", leaf("04FF"))):
            check(word.lower().encode() not in everything, "no %s was ever sent" % what)
        p.stdin.close()
        check(p.wait(timeout=5) == 0, "it ends with the game")
    finally:
        if p.poll() is None:
            p.kill()
print("FAILED: %d" % fails if fails else "PASSED")
sys.exit(bool(fails))
