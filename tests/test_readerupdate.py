#!/usr/bin/env python3
"""ez2reader gives a reader the newer program that came with the game: whole and
checked, only to a reader that is one, one at a time, and again after a cut.

SPDX-License-Identifier: GPL-3.0-or-later
"""
import os, subprocess, sys, tempfile, threading, time
from concurrent.futures import ThreadPoolExecutor
from fake_esp import APP, Chip, image

FAILED = []


def check(ok, what, detail=""):
    print("%s  %s%s" % ("ok:  " if ok else "FAIL:", what, "" if ok else "  - %s" % (detail,)), flush=True)
    if not ok:
        FAILED.append(what)


class Helper:
    def __init__(self, d, link, fw):
        self.out, self.err = [], []
        self.p = subprocess.Popen([sys.argv[1], link, "-", fw, d], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        for f, l in ((self.p.stdout, self.out), (self.p.stderr, self.err)):
            threading.Thread(target=lambda f=f, l=l: l.extend(iter(f.readline, b"")), daemon=True).start()

    def wait(self, want, seconds=20.0):
        end = time.time() + seconds
        while time.time() < end and not any(want in x for x in self.out + self.err):
            time.sleep(0.05)
        return any(want in x for x in self.out + self.err)

    def close(self):
        self.p.stdin.close()
        return self.p.wait(timeout=10)


def place(d, name, data):
    p = os.path.join(d, name)
    with open(p, "wb") as f:
        f.write(data)
    return p


NEW = image(2)


def whole(c):
    return bytes(c.flash[APP:APP + len(NEW)]) == NEW and c.version() == 2


def plain(d):
    fw, link = place(d, "fw.bin", NEW), os.path.join(d, "r")
    c = Chip(link, image(1))
    before = bytes(c.flash[:APP])
    h = Helper(d, link, fw)
    check(h.wait(b'"pct":100') and whole(c), "an older reader is given the new program", h.err)
    check(bytes(c.flash[:APP]) == before and set(c.flash[APP + 0x100000:]) == {0xff}, "...and nothing else of it is touched")
    check(h.wait(b'"fw":2') and h.wait(b'"pct":0'), "...the game hears of it, and has the reader again", h.out)
    check(not os.path.exists(os.path.join(d, "reader-update")), "...no note is left")
    h.close()
    h = Helper(d, link, fw)
    check(h.wait(b'"fw":2') and not h.wait(b"update", 2.0) and c.entered == 1, "one that has it is left alone", h.out)
    h.close()


def strangers(d):
    fw, link = place(d, "fw.bin", NEW), os.path.join(d, "r")
    c = Chip(link, image(1, b"thermostat"))
    was = bytes(c.flash)
    h = Helper(d, link, fw)
    check(h.wait(b"left alone") and bytes(c.flash) == was, "another program that says hello is not written over", h.err)
    h.close()
    link = os.path.join(d, "s")
    c = Chip(link, image(1), silent=True)
    h = Helper(d, link, fw)
    check(not h.wait(b"version", 8.0) and not c.entered, "a device that says nothing is not looked at", h.err)
    h.close()
    c = Chip(os.path.join(d, "t"), image(1), dead=True)
    was = bytes(c.flash)
    h = Helper(d, c.link, fw)
    check(h.wait(b'"pct":-1', 40.0) and h.wait(b"does not answer") and bytes(c.flash) == was, "a loader that does not answer changes nothing", h.err)
    h.close()


def files(d):
    for name, data, why in (("cut", NEW[:-5000], b"cut short"), ("bent", NEW[:9000] + b"!" + NEW[9001:], b"damaged"),
                            ("other", image(2, b"thermostat"), b"another program"), ("junk", b"MZ" * 9000, b"not a program")):
        link = os.path.join(d, name)
        c = Chip(link, image(1))
        h = Helper(d, link, place(d, name + ".bin", data))
        check(h.wait(why) and h.wait(b'"hello"') and not h.wait(b"update\"", 1.5) and not c.entered,
              "a program file that is %s is not used" % why.decode(), h.err)
        h.close()


def cut(d):
    fw, link = place(d, "fw.bin", NEW), os.path.join(d, "r")
    c = Chip(link, image(1), cut=120)
    h = Helper(d, link, fw)
    c.join(20)
    check(c.fd < 0 and c.version() == 0, "a reader unplugged half way", c.blocks)
    h.p.kill()
    c.cut = 0
    end = time.time() + 45              # the update's own process gives up first
    while time.time() < end and subprocess.run(["pgrep", "-f", "flash " + link], stdout=subprocess.DEVNULL).returncode == 0:
        time.sleep(0.2)
    check(os.path.exists(os.path.join(d, "reader-update")), "...is remembered")
    c2 = Chip.__new__(Chip)
    threading.Thread.__init__(c2, daemon=True)
    c2.__dict__.update({k: v for k, v in c.__dict__.items() if k in (
        "flash", "link", "side", "cut", "bad", "dead", "silent", "blocks", "heard", "loader", "entered", "ended")})
    c2.loader = False
    c2.plug()
    c2.start()
    h = Helper(d, link, fw)
    check(h.wait(b'"pct":100', 30.0) and whole(c2), "...and done again at the next start", h.err)
    h.close()


def ends(d):
    fw, link = place(d, "fw.bin", NEW), os.path.join(d, "r")
    c = Chip(link, image(1), bad=40)
    h = Helper(d, link, fw)
    h.wait(b'"pct":5')
    h.p.terminate()                     # as the game does when it closes
    h.p.wait()
    end = time.time() + 40
    while time.time() < end and (not whole(c) or os.path.exists(os.path.join(d, "reader-update"))):
        time.sleep(0.1)
    check(whole(c) and c.entered == 2, "a wrong block is found out and all is written again, the game closed or not", c.entered)
    check(not os.path.exists(os.path.join(d, "reader-update")), "...to its end")


def two(d):
    fw = place(d, "fw.bin", NEW)
    c = [Chip(os.path.join(d, "r%d" % k), image(1), side=k + 1) for k in (0, 1)]
    both = [0]
    done = threading.Event()

    def watch():
        while not done.is_set():
            both[0] += c[0].loader and c[1].loader
            time.sleep(0.002)
    threading.Thread(target=watch, daemon=True).start()
    h = [Helper(d, x.link, fw) for x in c]
    check(all(x.wait(b'"pct":100', 40.0) for x in h) and all(map(whole, c)), "two readers both get it", [x.err for x in h])
    done.set()
    check(not both[0], "...one after the other")
    for x in h:
        x.close()


def seated(d):
    fw, link = place(d, "fw.bin", NEW), os.path.join(d, "r")
    c = Chip(link, image(1))
    lock = os.path.join(d, "reader-update.lock")
    import fcntl
    f = open(lock, "w")
    fcntl.flock(f, fcntl.LOCK_EX)       # another one has its turn
    h = Helper(d, link, fw)
    h.wait(b'"hello"')
    c.say(b'@NFC {"ev":"signin","uid":"04"}\n')
    h.wait(b"signin")
    f.close()
    check(not h.wait(b'"update"', 3.0) and not c.entered, "a reader with a card in waits", h.out)
    h.p.stdin.write(b'{"cmd":"signout"}\n')
    h.p.stdin.flush()
    check(h.wait(b'"pct":100') and whole(c), "...until it is out", h.err)
    h.close()


jobs = [plain, strangers, files, cut, ends, two, seated]
with tempfile.TemporaryDirectory() as top, ThreadPoolExecutor(len(jobs)) as pool:
    def go(j):
        d = os.path.join(top, j.__name__)
        os.mkdir(d)
        try:
            j(d)
        except Exception as e:
            check(False, j.__name__, repr(e))
    list(pool.map(go, jobs))
print("FAILED" if FAILED else "PASSED")
sys.exit(bool(FAILED))
