#!/usr/bin/env python3
"""test_rank.py - the rank on a card, over the life of a song.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_rank.py EZ2PLAY SCRATCH

One added song and one card, credit after credit:

  * a song played is in the card's rank, and the reader hears of it and its songs;
  * the result screen has it, and nothing of it for a play that is in no rank;
  * the game playing by itself is not;
  * the song rated anew: the same score, worth its new level;
  * files that are only newer change nothing;
  * the chart changed: the score is out, and the card's others are not;
  * two players on two difficulties: each has their own in their own card's;
  * a song looked for as NOT CLEARED (the reader's search) and then cleared is out of
    the player's tab, which is on the one that came into its place.

It needs the game (EZ2_ROOT and EZ2_EXE) and skips without it.
"""
import hashlib, json, os, pty, re, shutil, struct, subprocess, sys, threading, tty
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_course import check, FAILED
from test_lanecover import Reader


def in_time(once, cards):
    """A card that is in after the song began counts from the next song: another try.
    `once` ends with what the game said."""
    for _ in range(6):
        got = once()
        *_, last = said = got[-1].split("screen: result")[0].split(" signed in (cards/")
        # in, and before the select opened: that is when a card's options are taken
        if len(said) == cards + 1 and "card: options applied" in last:
            break
    return got


def song_in(songs):
    """The one song's folder: the game keeps files of its own beside it."""
    return [e.path for e in os.scandir(songs) if os.path.exists(os.path.join(e.path, "song.ini"))][0]


def main():
    ez2play, scratch = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    game, exe = os.environ.get("EZ2_ROOT", ""), os.environ.get("EZ2_EXE", "")
    if not game or not exe:
        print("SKIP: the game (EZ2_ROOT and EZ2_EXE name it)")
        return 77
    shutil.rmtree(scratch, ignore_errors=True)
    env = dict(os.environ, XDG_CONFIG_HOME=scratch, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy", EZ2_TRACE_SCREENS="1")
    for k in ("EZ2_FAITHFUL", "EZ2_THEME", "EZ2_ORACLE_OUT", "EZ2_ORACLE_UNPACED", "EZ2_ORACLE_SCRIPT"):
        env.pop(k, None)
    cards = os.path.join(scratch, "ez2port", "cards")
    os.makedirs(cards)
    plays = os.path.join(cards, hashlib.sha256(b"AA").hexdigest()[:16] + ".plays")

    def package(name, last):
        """Ten notes on key 1, a second apart."""
        src, songs = os.path.join(scratch, "src-" + name, "ranked"), os.path.join(scratch, "songs-" + name)
        os.makedirs(src)
        os.makedirs(songs)
        with open(os.path.join(src, "5key.bmson"), "w") as f:
            json.dump({"info": {"title": "Ranked", "level": 5, "init_bpm": 60, "resolution": 240, "mode_hint": "ez2-5k-only",
                                "judge_rank": 100},
                       "sound_channels": [{"name": "k.wav", "notes": [
                           {"x": 11, "y": i * 240, "l": 0, "c": False} for i in [*range(2, 11), last]]}]}, f)
        out = subprocess.run([ez2play, "--root", game, "--exe", exe, "--songs", songs, "--import", src], env=env,
                             capture_output=True, text=True, errors="replace", timeout=60).stdout
        check("import: done" in out, "the test's own chart imports (%s)" % name, out[-300:])
        return songs

    songs, other = package("first", 11), package("second", 12)
    folder = song_in(songs)
    key = os.path.basename(folder)

    # the ready count is 380 frames; SDL's silent device, which is the song's clock, then
    # takes 1024 samples a frame and not 735, so a second of the chart is 43 frames
    def frame(i):
        return 380 + round(i * 60 / 1.4)

    hits = "".join("at %d\npress p1k1 3\n" % frame(i) for i in [*range(2, 11), 11])

    shot = os.path.join(scratch, "result.bmp")

    def strip():
        """The white and coloured letters under the panel, where the original has nothing."""
        if not os.path.exists(shot):
            return -1
        b = open(shot, "rb").read()
        os.remove(shot)
        at, w, h, bits = struct.unpack("<I", b[10:14])[0], *struct.unpack("<ii", b[18:26]), struct.unpack("<H", b[28:30])[0] // 8
        step = (w * bits + 3) // 4 * 4
        rows = (at + (h - 1 - y if h > 0 else y) * step for y in range(400, 418))
        return sum(min(b[r + x * bits:r + x * bits + 3]) > 190 for r in rows for x in range(540, 584))

    def credit(*more, play=True):
        """Everything its reader heard, and the card's file after it."""
        a, b = pty.openpty()
        tty.setraw(b)
        heard = []

        def talk():
            rest = b""
            while True:
                rest += os.read(a, 4096)
                *lines, rest = rest.split(b"\n")
                for l in lines:
                    if b"HOST CONNECTED" in l:
                        os.write(a, b'@NFC {"ev":"hello","side":1}\n@NFC {"ev":"signin","uid":"AA","name":"AA"}\n')
                    at = l.find(b"{")
                    m = json.loads(l[at:]) if at >= 0 else {}
                    heard.append(m)
                    if m.get("cmd") == "rank" and m["rows"]:
                        os.write(a, b'@NFC {"ev":"rank","at":0}\n')
        threading.Thread(target=talk, daemon=True).start()
        with open(os.path.join(scratch, "ez2port", "settings.ini"), "w") as f:
            f.write("[Port]\nCreditCoins = 0\nUpdateCheck = off\nCardReader = %s\n" % os.ttyname(b))
        osc = os.path.join(scratch, "run.osc")
        with open(osc, "w") as f:
            f.write("screen play\n" + hits + "screen result\nat 220\nquit\n" if play else "screen select\nat 240\nquit\n")
        try:
            out = subprocess.run([ez2play, "--root", game, "--exe", exe, "--songs", songs, "--select", "--mode", "5KeyMix",
                                  "--no-bga", *(["--song", key, "--screen", "result", "--shot", shot, "--shot-skip", "150"] if play else []), *more], env=dict(env, EZ2_ORACLE_SCRIPT=osc, EZ2_ORACLE_MAX_FRAMES="60000"),
                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60).stdout
        except subprocess.TimeoutExpired as e:
            out = (e.stdout or b"") + b"\n(timed out)"
        kept = open(plays).read() if os.path.exists(plays) else ""
        return [m for m in heard if m.get("cmd", "").startswith("rank")], re.findall(r"^play .*$", kept, re.M), out.decode(errors="replace")

    def rate(level):
        ini = os.path.join(folder, "song.ini")
        text = open(ini).read()
        with open(ini, "w") as f:
            f.write(re.sub(r"(?m)^(5KeyMix\.NM\s*=\s*)\d+", r"\g<1>%d" % level, text))

    def versus():
        """1P on the first chart hits all ten notes, 2P eight of the second's."""
        d = os.path.join(scratch, "versus")
        shutil.rmtree(d, ignore_errors=True)
        src, two = os.path.join(d, "src", "pair"), os.path.join(d, "songs")
        os.makedirs(src)
        os.makedirs(two)
        os.makedirs(os.path.join(d, "ez2port", "cards"))
        for name, x, level in (("street-nm", 11, 5), ("street-hd", 12, 8)):
            with open(os.path.join(src, name + ".bmson"), "w") as f:
                json.dump({"info": {"title": "Pair", "level": level, "init_bpm": 60, "resolution": 240, "mode_hint": "ez2-5k",
                                    "judge_rank": 100},
                           "sound_channels": [{"name": "k.wav", "notes": [{"x": x, "y": i * 240, "l": 0, "c": False} for i in range(2, 12)]}]}, f)
        mine = dict(env, XDG_CONFIG_HOME=d)
        out = subprocess.run([ez2play, "--root", game, "--exe", exe, "--songs", two, "--import", src], env=mine,
                             capture_output=True, text=True, errors="replace", timeout=60).stdout
        readers = [Reader(1, "AA"), Reader(2, "BB")]
        with open(os.path.join(d, "ez2port", "settings.ini"), "w") as f:
            f.write("[Port]\nCreditCoins = 0\nUpdateCheck = off\nCardReader = %s, %s\n" % (readers[0].path, readers[1].path))
        with open(os.path.join(d, "run.osc"), "w") as f:
            f.write("screen play\n" + "".join("at %d\npress p1k1 3\n" % frame(i) + ("press p2k2 3\n" if i < 10 else "")
                                             for i in range(2, 12)) + "screen result\nat 170\npress p2k2 3\nwait 20\npress p1k1 3\nwait 20\nquit\n")
        try:
            out += subprocess.run([ez2play, "--root", game, "--exe", exe, "--songs", two, "--select", "--mode", "StreetMix", "--no-bga",
                                   "--song", os.path.basename(song_in(two)), "--players", "2", "--p2-tier", "hd"],
                                  env=dict(mine, EZ2_ORACLE_SCRIPT=os.path.join(d, "run.osc"), EZ2_ORACLE_MAX_FRAMES="60000"),
                                  capture_output=True, text=True, errors="replace", timeout=60).stdout
        except subprocess.TimeoutExpired as e:
            out += (e.stdout or b"").decode(errors="replace") + "\n(timed out)"
        kept = []
        for u in (b"AA", b"BB"):
            at = os.path.join(d, "ez2port", "cards", hashlib.sha256(u).hexdigest()[:16] + ".plays")
            kept.append([l.split() for l in open(at) if l.startswith("play ")] if os.path.exists(at) else [])
        return kept, [x.got("rank")[-1:] for x in readers], out

    def searched():
        """Three songs alike in the player's tab; the second is played and cleared."""
        d = os.path.join(scratch, "searched")
        shutil.rmtree(d, ignore_errors=True)
        three = os.path.join(d, "songs")
        os.makedirs(three)
        os.makedirs(os.path.join(d, "ez2port", "cards"))
        mine = dict(env, XDG_CONFIG_HOME=d)
        out = ""
        for n, name in enumerate(("onesong", "twosong", "tresong")):
            src = os.path.join(d, "src", name)
            os.makedirs(src)
            with open(os.path.join(src, "5key.bmson"), "w") as f:
                json.dump({"info": {"title": name, "level": 5 + n, "init_bpm": 60, "resolution": 240, "mode_hint": "ez2-5k-only", "judge_rank": 100},
                           "sound_channels": [{"name": "k.wav", "notes": [{"x": 11, "y": i * 240, "l": 0, "c": False} for i in range(2, 12)]}]}, f)
            out += subprocess.run([ez2play, "--root", game, "--exe", exe, "--songs", three, "--import", src], env=mine,
                                  capture_output=True, text=True, errors="replace", timeout=60).stdout
        me = Reader(1, "AA")
        leaf = os.path.join(d, "ez2port", "cards", hashlib.sha256(b"AA").hexdigest()[:16])
        with open(leaf + ".ini", "w") as f:
            f.write("Name = AA\nSearch = 0 20 0 0 0 1 2\nSearchShown = 1\n")
        with open(os.path.join(d, "ez2port", "settings.ini"), "w") as f:
            f.write("[Port]\nCreditCoins = 0\nUpdateCheck = off\nCardReader = %s\n" % me.path)
        with open(os.path.join(d, "run.osc"), "w") as f:
            f.write("screen select\nat 120\npress fx2 3\nwait 40\ntt p1 1 24\nwait 60\npress p1k1 3\nwait 60\npress p1k1 3\nscreen play\n" + hits +
                    "screen result\nat 220\npress p1k1 3\nwait 60\npress p1k1 3\nscreen select\nat 20\nquit\n")
        try:
            out += subprocess.run([ez2play, "--root", game, "--exe", exe, "--songs", three, "--select", "--mode", "5KeyMix", "--no-bga"],
                                  env=dict(mine, EZ2_ORACLE_SCRIPT=os.path.join(d, "run.osc"), EZ2_ORACLE_MAX_FRAMES="60000"),
                                  capture_output=True, text=True, errors="replace", timeout=90).stdout
        except subprocess.TimeoutExpired as e:
            out += (e.stdout or b"").decode(errors="replace") + "\n(timed out)"
        kept = open(leaf + ".plays").read() if os.path.exists(leaf + ".plays") else ""
        return re.findall(r"^tab: (.*), (\d+) songs, on .* at level (\d+)$", out, re.M), me.got("search")[-3:], kept, out

    pool = ThreadPoolExecutor(2)
    side, looked = pool.submit(in_time, versus, 2), pool.submit(in_time, searched, 1)
    heard, kept, out = credit("--auto")
    check(not kept and not any(m.get("pts") for m in heard) and "screen: result" in out, "the game playing by itself is in no rank", (heard, kept, out[-600:]))
    lit = strip()
    check(lit == 0, "...and the result screen is the original's", lit)

    heard, kept, out = in_time(credit, 1)
    ranks = [m for m in heard if m["cmd"] == "rank"]
    rows = [m for m in heard if m["cmd"] == "rankrow"]
    check(len(kept) == 1 and kept[0].endswith(" " + key) and ranks and ranks[-1]["pts"] > 0 and ranks[-1]["plus"] == ranks[-1]["pts"],
          "a song played is in it", (heard, kept, out[-900:]))
    lit = strip()
    check(lit > 40, "...on the result screen", lit)
    check(rows and rows[-1]["song"] == "Ranked" and rows[-1]["lv"] == 5 and rows[-1]["pts"] == ranks[-1]["pts"],
          "...and the reader has it in its list", heard)
    if FAILED:
        return 1
    kept2, ranks2, out = side.result()
    check([[(p[2], p[1]) for p in k] for k in kept2] == [[("0", "StreetMix")], [("1", "StreetMix")]] and
          int(kept2[0][0][3]) > int(kept2[1][0][3]) > 0 and kept2[0][0][4] != kept2[1][0][4] and all(q and q[0]["plus"] > 0 for q in ranks2),
          "two players, two difficulties: each has their own", (kept2, ranks2, out[-900:]))
    page = re.findall(r"^advanced: (\w+), (\d+) steps of gauge, (\d+) and (\d+) presses", out, re.M)
    check([q[0] for q in page] == ["on", "off"] and int(page[0][1]) > 200 and page[0][2:] == ("10", "8"),
          "a black key turns the result over, with every press in it, and a white one goes on", page or out[-900:])
    tabs, found, kept3, out = looked.result()
    check(tabs[-2:] == [("AA", "3", "5"), ("AA", "2", "7")] and "\ngrade " in kept3,
          "a song that was to be cleared and is, is out of the search, and the next one in its place", (tabs, found, kept3, out[-1200:]))
    score, points = kept[0].split()[3], ranks[-1]["pts"]

    def opens():
        """The rank as the song select opens."""
        heard, kept, out = credit(play=False)
        ranks = [m for m in heard if m["cmd"] == "rank"]
        return ranks[-1]["pts"] if ranks else out[-600:], kept

    rate(10)
    pts, kept2 = opens()
    check(isinstance(pts, int) and abs(pts - 2 * points) <= 1 and kept2 and kept2[0].split()[3:5] == [score, kept[0].split()[4]],
          "rated anew: the same score, worth twice as much at twice the level", (pts, points, kept2))
    chart = [os.path.join(d, n) for d, _, names in os.walk(folder) for n in names if n.endswith(".ez")][0]
    os.utime(chart, (1700000000, 1700000000))
    pts2, kept3 = opens()
    check(pts2 == pts and kept3 and kept3[0].split()[4] == kept[0].split()[4], "files that are only newer change nothing", (pts2, kept3))

    with open(plays, "a") as f:             # another song's, which stays
        f.write("play 5KeyMix 0 5000 0000000000000001 0000000000000001 nosuchsong\n")
    shutil.copyfile(chart.replace("songs-first", "songs-second"), chart)
    pts3, kept4 = opens()
    check(pts3 == 0 and len(kept4) == 1 and kept4[0].endswith("nosuchsong"), "the chart changed: its score is out, and no other", (pts3, kept4))
    heard, kept, out = in_time(credit, 1)
    check(len(kept) == 2, "...and it can be played into it again", kept)

    if not FAILED:
        shutil.rmtree(scratch, ignore_errors=True)
    print("test_rank: %s" % ("%d FAILED" % len(FAILED) if FAILED else "PASSED"))
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
