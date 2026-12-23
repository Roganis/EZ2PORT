#!/usr/bin/env python3
"""test_updater.py - an update from a server of its own, end to end.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    test_updater.py EZ2PLAY SCRATCH [--wine OTHER.EXE]

A copy of the program in a folder of its own asks a server on this machine
(EZ2_UPDATE_URL) for a release, a script presses Effect 1, and the folder is
compared with what it has to be: the new files in place and started, the old
ones kept, everything that is nobody's business untouched - and after a
download that is damaged, an archive that would write elsewhere or a file that
will not be replaced, exactly the folder there was. The test menu wants the game (EZ2_ROOT,
EZ2_EXE): it skips without.

With --wine it does the same to a Windows build, OTHER.EXE standing for the
new program.
"""
import argparse, hashlib, http.server, io, json, os, shutil, subprocess, sys, tarfile, threading, zipfile

ap = argparse.ArgumentParser()
ap.add_argument("exe")
ap.add_argument("scratch")
ap.add_argument("--wine")
A = ap.parse_args()
WIN = bool(A.wine)
PROG = "ez2play.exe" if WIN else "ez2play"
ENDING = "-windows-x64.zip" if WIN else "-linux-x64.tar.gz"
REAL = open(A.exe, "rb").read()
SDL = os.path.join(os.path.dirname(A.exe), "SDL3.dll")
# what "the new version" is: something that can be seen to have run
NEW = open(A.wine, "rb").read() if WIN else b'#!/bin/sh\necho "NEW PROGRAM RUNS: $*"\n'
RAN = "/dev/hidraw" if WIN else "NEW PROGRAM RUNS: --test --size 640x480"
failures = 0


def check(ok, what):
    global failures
    print("%s %s" % ("ok:  " if ok else "FAIL:", what), flush=True)
    failures += not ok


def archive(files):
    b = io.BytesIO()
    if WIN:
        with zipfile.ZipFile(b, "w", zipfile.ZIP_DEFLATED) as z:
            for n, d in files.items():
                z.writestr(n, d)
    else:
        with tarfile.open(fileobj=b, mode="w:gz") as t:
            for n, d in files.items():
                i = tarfile.TarInfo(n)
                i.size, i.mtime = len(d), 1.5        # a pax record, as a real one has
                t.addfile(i, io.BytesIO(d))
    return b.getvalue()


SERVED = {}


class Server(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = SERVED.get(self.path)
        SERVED["agent"] = self.headers.get("User-Agent", "")
        self.send_response(200 if body is not None else 404)
        self.send_header("Content-Length", str(len(body or b"")))
        self.end_headers()
        self.wfile.write(body or b"")

    def log_message(self, *a):
        pass


srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Server)
threading.Thread(target=srv.serve_forever, daemon=True).start()
URL = "http://127.0.0.1:%d" % srv.server_port


def serve(files, build=999999, damaged=False):
    data = archive(files)
    SERVED["/a"] = data[:-20] + bytes(20) if damaged else data
    SERVED["/latest"] = json.dumps({"tag_name": "b%d" % build, "assets": [
        {"name": "EZ2PORT-b%d%s" % (build, ENDING), "size": len(data), "browser_download_url": URL + "/a",
         "digest": "sha256:" + hashlib.sha256(data).hexdigest()}]}).encode()


def folder(name, files):
    top = os.path.join(A.scratch, name)
    shutil.rmtree(top, ignore_errors=True)
    for n, d in files.items():
        p = os.path.join(top, n)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        open(p, "wb").write(d)
    os.chmod(os.path.join(top, PROG), 0o755)
    return top


def tree(top):
    got = {}
    for d, _, names in os.walk(top):
        for n in names:
            p = os.path.join(d, n)
            got[os.path.relpath(p, top).replace(os.sep, "/")] = open(p, "rb").read()
    got.pop("ez2port/ez2play.log", None)
    got.pop("ez2port/imgui.ini", None)
    return got


def play(top, page="update", press=True):
    script = os.path.join(A.scratch, "press.txt")
    open(script, "w").write("at 60\n%sat 300\npress test\n" % ("press fx1\n" if press else ""))
    env = dict(os.environ, EZ2_UPDATE_URL=URL + "/latest", EZ2_TEST_PAGE=page, EZ2_ORACLE_SCRIPT=script,
               SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy", XDG_CONFIG_HOME=A.scratch)
    if WIN:
        env.pop("SDL_VIDEODRIVER")
    r = subprocess.run((["wine"] if WIN else []) + [os.path.join(top, PROG), "--test", "--size", "640x480"],
                       cwd=top, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=100)
    return r.stdout.decode("utf-8", "replace")


def main():
    if not os.environ.get("EZ2_ROOT") or not os.environ.get("EZ2_EXE"):
        print("SKIP: the game (EZ2_ROOT and EZ2_EXE name it)")
        return 77
    os.makedirs(A.scratch, exist_ok=True)
    base = {PROG: REAL, "text/a.ini": b"old", "mine.txt": b"mine", "sound/s.bin": b"game",
            "ez2port/settings.ini": b"Volume = 50\n"}
    if WIN:
        base["SDL3.dll"] = open(SDL, "rb").read()
    new = {PROG: NEW, "text/a.ini": b"new", "text/deep/b.ini": b"more"}

    top = folder("install", dict(base, **{"ez2port/update/b50/files.txt": b"text/a.ini\n",
                                          "ez2port/update/b50/text/a.ini": b"ancient"}))
    serve(new)
    out = play(top)
    got = tree(top)
    kept = [n.split("/")[2] for n in got if n.startswith("ez2port/update/b")]
    if not kept and "this build is not" in out:
        print("skip: a build without a number")
        return 77
    check(RAN in out, "the new version starts, with the same arguments")
    check(got.get(PROG) == NEW and got.get("text/a.ini") == b"new" and got.get("text/deep/b.ini") == b"more",
          "the release's files are in place")
    check(all(got.get(n) == base[n] for n in ("mine.txt", "sound/s.bin", "ez2port/settings.ini")),
          "settings, the game's files and anyone else's are as they were")
    k = "ez2port/update/%s/" % (kept[0] if kept else "?")
    check(len(set(kept)) == 1 and kept[0] != "b50" and got.get(k + PROG) == REAL and got.get(k + "text/a.ini") == b"old",
          "the version before is kept, and only that one")
    check(SERVED.get("agent", "").startswith("EZ2PORT/"), "the request names the port and nothing else")
    if failures:
        print(out[-1500:])

    # and back: the kept build this time is the one that can be seen to run
    top = folder("back", dict(base, **{"ez2port/update/b50/files.txt": ("%s\ntext/a.ini\n" % PROG).encode(),
                                       "ez2port/update/b50/text/a.ini": b"ancient", "ez2port/update/b50/" + PROG: NEW}))
    if not WIN:
        os.chmod(os.path.join(top, "ez2port/update/b50", PROG), 0o755)
    out = play(top, "update-back")
    got = tree(top)
    check(RAN in out and got.get("text/a.ini") == b"ancient" and not any("/b50/" in n for n in got) and
          any(n.startswith("ez2port/update/b") and n.endswith("/" + PROG) and d == REAL for n, d in got.items()),
          "going back puts the kept version in place and keeps this one")

    before = dict(base)
    for what, files, kw, more in (
            ("a damaged download changes nothing", new, {"damaged": True}, {}),
            ("an archive that would write elsewhere changes nothing", dict(new, **{"../evil": b"x"}), {}, {}),
            ("an archive that would write into the game's data changes nothing", dict(new, **{"sound/s.bin": b"x"}), {}, {}),
            ("a file that cannot be replaced puts everything back", dict(new, **{"mine.txt/x": b"x"}), {}, {}),
            ("an older release is not offered", new, {"build": 5}, {})):
        top = folder("refused", dict(before, **more))
        serve(files, **kw)
        out = play(top)
        ok = tree(top) == before and RAN not in out
        check(ok, what)
        if not ok:
            print(sorted(tree(top)), out[-800:])
    check(not os.path.exists(os.path.join(A.scratch, "evil")), "and nothing was written beside the folder")
    print("test_updater: %d failure%s" % (failures, "" if failures == 1 else "s"))
    return 1 if failures else 0


sys.exit(main())
