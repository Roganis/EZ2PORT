#!/usr/bin/env python3
"""test_rules.py - rules only a played session can show.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_rules.py EZ2PLAY SCRATCH

tests/test_score.c holds the wrong-key rule itself and test_credit.c the
counter; both were right while the game that called them was wrong. This
drives ez2play with oracle scripts (ez2/oscript.h), every run at once:

  * a 5KeyMix chart with notes on key 3 only: a wrong key beside them is a
    FAIL on keys 1, 2, 4 and 5 and on 2P's side, and hammering key 3 is not;
  * START works in free play after the test menu;
  * leaving GAME OPTION untouched changes no setting, and a change is kept;
  * a coin counts on the song select and during a song;
  * in 14-key the pedals are the speed, and the boosts with START held - 1P's
    or 2P's - while the four effector buttons are notes and nothing else;
  * a lone player in a mode played on both panels has both in the menus too -
    song select, channel select, name entry - and only their own elsewhere;
  * the radio modes' channel select has the option page, and what is set on it
    is what the song is played with.

It needs the game (EZ2_ROOT, EZ2_EXE) and skips without it.
"""
import json, os, re, shutil, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

FAILED = []


def check(ok, what, detail=""):
    print(("ok:   " if ok else "FAIL: ") + what + ((" - " + detail) if detail and not ok else ""))
    if not ok:
        FAILED.append(what)


# a mode of each kind: the keys', the one-page panel, the scratch and the catch
MODES = ("5KeyMix", "RubyMix", "SpaceMix", "ScratchMix", "EZ2Catch")


def main():
    ez2play, scratch = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    root, exe = os.environ.get("EZ2_ROOT", ""), os.environ.get("EZ2_EXE", "")
    if not root or not exe:
        print("SKIP: the game (EZ2_ROOT and EZ2_EXE name it)")
        return 77
    src, songs = os.path.join(scratch, "src", "stray"), os.path.join(scratch, "songs")
    for d in (src, songs):
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(d)
    # a note on key 3 every quarter second: anywhere in it is beside a note
    notes = [{"x": 13, "y": i * 120, "l": 0, "c": False} for i in range(8, 120)]
    with open(os.path.join(src, "5key.bmson"), "w") as f:
        json.dump({"info": {"title": "Stray", "level": 1, "init_bpm": 120, "resolution": 240,
                            "mode_hint": "ez2-5k-only", "judge_rank": 100},
                   "sound_channels": [{"name": "k.wav", "notes": notes}]}, f)

    # 14-key: one note late on, on 2P's turntable - the last lane, which the
    # left pedal used to play
    wide = os.path.join(scratch, "src", "wide")
    shutil.rmtree(wide, ignore_errors=True)
    os.makedirs(wide)
    with open(os.path.join(wide, "14key.bmson"), "w") as f:
        json.dump({"info": {"title": "Wide", "level": 1, "init_bpm": 120, "resolution": 240,
                            "mode_hint": "ez2-14k", "judge_rank": 100},
                   "sound_channels": [{"name": "k.wav", "notes": [
                       {"x": 2, "y": i * 120, "l": 0, "c": False} for i in range(8, 120)]}]}, f)

    # the auto assist: turntable taps, a turntable hold, pedal taps, and one
    # key note at the end - and a 14-key chart with one on each turntable
    for name, hint, rows in (
            ("aided", "ez2-5k", [(1, i * 240, 0) for i in range(4, 12)] + [(1, 12 * 240, 480)] +
             [(10, i * 240 + 120, 0) for i in range(4, 10)] + [(13, 15 * 240, 0)]),
            ("hands", "ez2-14k", [(1, i * 240, 0) for i in range(4, 12)] +
             [(2, i * 240 + 120, 0) for i in range(4, 8)]),
            # one long note a second long, on key 3 - at 20 BPM, where COOL
            # is 28 frames either way, since a busy machine starts the song
            # some frames late - and a tap after it
            # key 1, as "stray" has key 3
            ("edge", "ez2-5k-only", [(11, i * 120, 0) for i in range(8, 120)]),
            ("long", "ez2-5k-only", [(13, 160, 80), (11, 320, 0)])):
        d = os.path.join(scratch, "src", name)
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(d)
        with open(os.path.join(d, "chart.bmson"), "w") as f:
            json.dump({"info": {"title": name.title(), "level": 1,
                                "init_bpm": 20 if name == "long" else 120, "resolution": 240,
                                "mode_hint": hint, "judge_rank": 100},
                       "sound_channels": [{"name": "k.wav", "notes": [
                           {"x": x, "y": y, "l": l, "c": False}
                           for x, y, l in sorted(rows, key=lambda n: n[1])]}]}, f)

    def settings(name):
        return os.path.join(scratch, name, "ez2port", "settings.ini")

    def run(name, script, args, conf="", mode="", env_more={}):
        d = os.path.dirname(settings(name))
        shutil.rmtree(os.path.dirname(d), ignore_errors=True)
        os.makedirs(d)
        with open(settings(name), "w") as f:
            f.write("[Port]\n" + conf + ("Themes = menus\n" if mode else ""))
        if mode:                    # straight from the title into this mode
            os.makedirs(os.path.join(d, "themes", "menus", "screens"))
            with open(os.path.join(d, "themes", "menus", "screens", "flow.ini"), "w") as f:
                f.write("[skip.warning]\nscreen = warning\n"
                        "[skip.mode]\nscreen = mode\nmode = %s\n" % mode)
        osc = os.path.join(scratch, name, "run.osc")
        with open(osc, "w") as f:
            f.write(script)
        env = dict(os.environ, XDG_CONFIG_HOME=os.path.join(scratch, name),
                   EZ2_ORACLE_SCRIPT=osc, EZ2_TRACE_SCREENS="1",
                   SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy")
        for k in ("EZ2_FAITHFUL", "EZ2_THEME", "EZ2_ORACLE_OUT"):
            env.pop(k, None)
        env.update(env_more)
        try:
            r = subprocess.run([ez2play, "--root", root, "--exe", exe] + args, env=env,
                               capture_output=True, text=True, errors="replace", timeout=120)
            return r.stdout + r.stderr
        except subprocess.TimeoutExpired as e:
            return (e.stdout or b"").decode("utf-8", "replace") + "\n(timed out)"

    out = run("import", "", ["--songs", songs, "--import", src])
    if "import: done" not in out:
        check(False, "the test's own chart imports", out[-300:])
        return 1

    out = run("import14", "", ["--songs", songs, "--import", wide])
    if "import: done" not in out:
        check(False, "the 14-key chart imports", out[-300:])
        return 1

    for name in ("aided", "hands", "edge", "long"):
        out = run("import-" + name, "", ["--songs", songs, "--import", os.path.join(scratch, "src", name)])
        if "import: done" not in out:
            check(False, "the %s chart imports" % name, out[-300:])
            return 1

    play14 = ["--songs", songs, "--select", "--mode", "SpaceMix", "--song", "wide",
              "--frames", "800", "--speed", "300"]
    play = ["--songs", songs, "--select", "--mode", "5KeyMix", "--song", "stray",
            "--frames", "800"]
    three = lambda key: "screen play\nat 560\n" + ("press %s 4\nwait 30\n" % key) * 3
    # the test menu opens on its first row: 2P START down, TEST enters
    down = lambda n: "press start2 4\nwait 12\n" * n
    title_test = "screen title\nat 120\npress test 6\nscreen test\nat 30\n"
    game_option = down(6) + "press test 4\nwait 12\n"       # opens on its EXIT
    leave = "press test 4\nwait 12\n" + down(1) + "press test 4\n"   # EXIT, EXIT

    jobs = {
        "k1": (three("p1k1"), play), "k2": (three("p1k2"), play),
        "k4": (three("p1k4"), play), "k5": (three("p1k5"), play),
        "own": ("screen play\nat 560\n" + "press p1k3 2\nwait 5\n" * 20, play),
        "p2k1": (three("p2k1"), play + ["--players", "2"]),
        "p2own": ("screen play\nat 560\n" + "press p2k3 2\nwait 5\n" * 20, play + ["--players", "2"]),
        "start": (title_test + down(7) + "press test 4\n" +
                  "screen title\nat 120\npress start1 6\nscreen mode\nat 30\nquit\n",
                  ["--select"], "CreditCoins = 0\n"),
        "look": (title_test + game_option + leave + "screen title\nat 30\nquit\n",
                 ["--select"], "CreditCoins = 2\nAttractSound = off\n"),
        "price": (title_test + game_option +
                  # up three rows to the price; 2 COINS is the last choice, so
                  # one step on wraps to FREE PLAY and one more is 1 COIN
                  "press start1 4\nwait 12\n" * 3 + "press test 4\nwait 12\n" * 2 + down(3) +
                  leave + "screen title\nat 30\nquit\n",
                  ["--select"], "CreditCoins = 2\n"),
        "select": ("screen select\nat 60\ncoin\nat 90\nquit\n", play[2:5], "CreditCoins = 1\n"),
        "play": ("screen play\nat 60\ncoin\nat 90\nquit\n", play, "CreditCoins = 1\n"),
    }
    tap = lambda b: "press %s 4\nwait 12\n" % b
    held = lambda start, b: "down %s\nwait 6\n%sup %s\nwait 6\n" % (start, b, start)
    p14 = "screen play\nat 560\n"
    for name, script in (
            ("down", tap("p1pedal") * 2), ("up", tap("p2pedal") * 2),
            ("row", "".join(tap("fx%d" % n) for n in (1, 2, 3, 4)) +
                    held("start1", "".join(tap("fx%d" % n) for n in (1, 2, 3, 4)))),
            ("bass", held("start1", tap("p1pedal"))), ("treble", held("start2", tap("p2pedal"))),
            ("tens", held("start2", tap("p1k4") + tap("p2k4")))):
        jobs["14-" + name] = (p14 + script, play14)
    aid = lambda mode, song, n, *more: ["--songs", songs, "--select", "--mode", mode, "--song", song,
                                        "--frames", "1100", "--assist", str(n)] + list(more)
    mash = "screen play\nat 400\n" + "press p1pedal 2\nwait 4\n" * 100
    for n in range(4):
        jobs["aid-%d" % n] = ("", aid("StreetMix", "aided", n))
        jobs["aid14-%d" % n] = ("", aid("SpaceMix", "hands", n))
    jobs["aid-mash"] = (mash, aid("StreetMix", "aided", 2))
    jobs["own-mash"] = (mash, aid("StreetMix", "aided", 0))
    jobs["aid-two"] = ("", aid("StreetMix", "aided", 3, "--players", "2"))
    # its head, at 2.0 s, is about the play screen's 461st frame; the song may
    # start a dozen frames to either side of that
    hold = lambda s: ("screen play\n" + s, ["--songs", songs, "--select", "--mode", "5KeyMix",
                                             "--song", "long", "--frames", "800"])
    jobs["long-held"] = hold("at 461\ndown p1k3\nat 600\nup p1k3\n")
    jobs["long-let"] = hold("at 461\ndown p1k3\nat 481\nup p1k3\nat 489\ndown p1k3\nat 560\nup p1k3\n")
    jobs["long-none"] = hold("at 520\ndown p1k3\nat 560\nup p1k3\n")
    # menus: one player, seated by START on `side`, and the OTHER side's keys
    # (a script calls the channel select "select" and the name entry "ranking")
    def menu(side, mode):
        other = 3 - side
        return ("screen title\nat 120\npress start%d 6\nscreen select\nat 200\npress p%dk1 6\n"
                "at 260\npress p%dk1 6\nat 900\nquit\n" % (side, other, other),
                ["--select"], "CreditCoins = 0\n", mode)
    jobs.update({
        "menu-10": menu(1, "ClubMix"), "menu-14": menu(1, "SpaceMix"),
        "menu-14p2": menu(2, "SpaceMix"), "menu-5": menu(1, "5KeyMix"),
        "menu-r10": menu(1, "10RadioMix"), "menu-r14": menu(1, "14RadioMix"),
        "menu-r5": menu(1, "5RadioMix")})
    # the options on the channel select: 1P seats, `keys` run with the layer
    # shut, and then - what must pick a channel - key 1
    def options(mode, keys, pick=True):
        return ("screen title\nat 120\npress start1 6\nscreen select\nat 200\n" + keys +
                ("wait 30\npress p1k1 6\n" if pick else "") + "at 1100\nquit\n",
                ["--select"], "CreditCoins = 0\n", mode)
    two = lambda b: tap(b) * 2
    jobs.update({
        # RANDOM, RANDOM again; skin 1; auto on; page two: fader 1, 4D, and
        # the panel skin up one on key 4 and one more on the pedal
        "opt-r5": options("5RadioMix", tap("fx1") + two("fx2") + tap("fx3") + tap("fx4") +
                          tap("p1k4") + tap("p1pedal") + tap("fx1") + tap("fx2") + two("fx3") +
                          tap("p1k3")),
        "opt-r": options("RadioMix", tap("fx1") + tap("fx3") + tap("p1k2") + two("fx1")),
        # 2P's side works the layer in the modes played on both panels
        "opt-r10": options("10RadioMix", tap("fx1") + two("fx4") + tap("p2k4") + tap("p2pedal") +
                           tap("p2k5")),
        "opt-r14": options("14RadioMix", tap("fx1") + tap("fx2") + tap("p2k3")),
        # a lone player's other side does not
        "opt-other": options("5RadioMix", tap("fx1") + tap("p2k4") + tap("p2pedal") + tap("p2k1") +
                             tap("fx2") + tap("p1k1")),
        # shutting the layer with a white key is not picking the channel
        "opt-shut": options("5RadioMix", tap("fx1") + tap("p1k1"), False),
        # page two's FX4: BLACK, then off, then on again
        "bg-1": options("5RadioMix", two("fx1") + tap("fx4") + tap("fx1")),
        "bg-2": options("5RadioMix", two("fx1") + two("fx4") + tap("fx1")),
        "bg-3": options("5RadioMix", two("fx1") + two("fx4") + tap("fx4") + tap("fx1")),
        # a held pedal keeps it shut: the keys below step nothing
        "opt-pedal": options("5RadioMix", "down p1pedal\nwait 6\n" + tap("fx1") +
                             "up p1pedal\nwait 6\n" + tap("fx2") + tap("p1k4"))})
    # 2P's own panel, START + KEY3 and KEY3 again for page two; KEY3 shuts it.
    # A row starts from what they play, 1P's until they step it.
    def p2opts(keys):
        return ("screen select\nat 200\ndown start2\nwait 6\n" + tap("p2k3") + "up start2\nwait 6\n" +
                tap("p2k3") + keys + tap("p2k3") + "wait 30\npress p1k1 6\nwait 60\npress p1k1 6\n"
                "screen play\nat 60\nquit\n",
                ["--select", "--mode", "5KeyMix", "--players", "2", "--fader", "1", "--panel", "1"])
    jobs.update({
        "p2opt-none": p2opts(""), "p2opt-blink": p2opts(two("p2k2")),
        "p2opt-4d": p2opts(tap("p2k4")), "p2opt-off": p2opts(tap("p2k2") * 3 + tap("p2k4") * 3),
        "p2opt-bg": p2opts(tap("p2k5"))})
    # 2P's own order: MIRROR puts key 1's notes on their key 5, 1P's stay.
    # The key with the notes is hammered, the one without pressed three times.
    # Both sides in one run: the FAILs are counted apart.
    order = lambda s, *more: ("screen play\nat 560\n" + s,
        ["--songs", songs, "--select", "--mode", "5KeyMix", "--song", "edge", "--frames", "800",
         "--players", "2"] + list(more))
    for name, more in (("p2", ("--p2-order", "MIRROR")), ("p1", ("--order", "MIRROR", "--p2-order", "OFF")),
                       ("both", ("--order", "MIRROR"))):
        k1, k2 = ("k5" if name == "both" or name == w else "k1" for w in ("p1", "p2"))
        jobs["ord-%s-own" % name] = order(("press p1%s 2\nwait 2\npress p2%s 2\nwait 3\n" % (k1, k2)) * 20, *more)
        k1, k2 = ("k1" if k == "k5" else "k5" for k in (k1, k2))
        jobs["ord-%s-off" % name] = order(("press p1%s 4\nwait 15\npress p2%s 4\nwait 15\n" % (k1, k2)) * 3, *more)
    jobs["ord-auto"] = ("", ["--songs", songs, "--select", "--mode", "5KeyMix", "--song", "edge", "--auto", "--fast",
                             "--frames", "20000", "--players", "2", "--order", "RANDOM", "--p2-order", "SRANDOM"])
    # page one of 2P's panel: key 2 steps the order, RANDOM SRANDOM PS MIRROR
    p1page = lambda n: ("screen select\nat 200\ndown start2\nwait 6\n" + tap("p2k3") + "up start2\nwait 6\n" +
                        tap("p2k2") * n + two("p2k3") + "wait 30\npress p1k1 6\nwait 60\npress p1k1 6\n"
                        "screen play\nat 60\nquit\n",
                        ["--select", "--mode", "5KeyMix", "--players", "2", "--order", "RANDOM", "--order-seed", "5"])
    for n in (0, 1, 3, 4):
        jobs["ord-row-%d" % n] = p1page(n)
    # while one side's own page is up, the other's keys change nothing on it: the
    # black keys and the pedal, a page of their own, the white keys. 1P's first
    # row stepped before and after; then the same with 2P's.
    def page_of(side, other):
        me, them = ("p%d" % side, "p%d" % (3 - side))
        mash = ("" if not other else tap(them + "pedal") + "down start%d\nwait 6\n" % (3 - side) +
                tap(them + "k3") + "up start%d\nwait 6\n" % (3 - side) +
                ("" if side == 2 else tap(them + "k2") + two(them + "k4") + tap(them + "k1") + tap(them + "k5")))
        return ("screen select\nat 200\ndown start%d\nwait 6\n" % side + tap(me + "k3") +
                "up start%d\nwait 6\n" % side + tap(me + "k2") + mash + tap(me + "k2") + tap(me + "pedal") +
                two(me + "k3") + "at 600\npress p1k1 6\nwait 60\npress p1k1 6\nscreen play\nat 60\nquit\n",
                ["--select", "--mode", "5KeyMix", "--players", "2", "--order-seed", "5"])
    for side in (1, 2):
        jobs["page-%d" % side], jobs["page-%d-mashed" % side] = page_of(side, 0), page_of(side, 1)
    sound = [os.path.join(root, d) for d in os.listdir(root) if d.lower() == "sound"][0]
    for mode in MODES:
        chart = next(os.path.join(sound, d, f) for d in sorted(os.listdir(sound))
                     if os.path.isdir(os.path.join(sound, d))
                     for f in sorted(os.listdir(os.path.join(sound, d)))
                     if f.lower().startswith(("catch1p-" if mode == "EZ2Catch" else mode.lower() + "1p-")) and f.lower().endswith(".ez"))
        for n in range(3):
            jobs["bg-%s-%d" % (mode, n)] = ("", [chart, "--background", str(n), "--fast", "--frames", "60"])
    # the demo opens on a full name, ROGA and four spaces: rub one out, type an A
    typed = "screen ranking\nat 300\npress p2k2 4\nwait 12\npress p2k1 4\nwait 12\npress start2 4\n"
    for name, mode in (("name-14", "SpaceMix"), ("name-5", "5KeyMix")):
        jobs[name] = (typed, ["--select", "--mode", mode, "--frames", "700"], "", "", {"EZ2_NAME_DEMO": "900000"})
    def timed(n):
        return n.startswith("long-") or n in ("aid-mash", "own-mash")

    with ThreadPoolExecutor(max_workers=18) as pool:
        futures = {n: pool.submit(run, n, *j) for n, j in jobs.items() if not timed(n)}
        out = {n: f.result() for n, f in futures.items()}
    # these press a key on a given frame of a song that runs in real time: not
    # with seventeen others beside them, where a late frame is a missed note
    out.update({n: run(n, *j) for n, j in jobs.items() if timed(n)})

    def fails(name, side=1):
        m = re.search(r"^  FAIL \d+, wrong keys (\d+)(?:  \(P2 \d+, (\d+)\))?$", out[name], re.M)
        return int(m.group(side)) if m and m.group(side) else -1

    for name, key in (("k1", 1), ("k2", 2), ("k4", 4), ("k5", 5)):
        check(fails(name) == 3, "key %d beside key 3's notes: a FAIL a press" % key,
              "%d FAIL of 3" % fails(name))
    check(fails("own") == 0, "hammering key 3 on its own notes is no FAIL", str(fails("own")))
    check(fails("p2k1", 2) == 3 and fails("p2k1", 1) == 0, "2P's wrong key is 2P's FAIL",
          "P1 %d P2 %d" % (fails("p2k1"), fails("p2k1", 2)))
    check(fails("p2own", 2) == 0 and fails("p2own", 1) == 0,
          "and 2P's own key is none for either side")

    def aided(name):
        """what the assist played, MISSes, score, best combo, gauge"""
        t = out[name]
        n = lambda pat: float((re.findall(pat, t, re.M) or ["-1"])[0])
        return (max(0, int(n(r"^  auto assist: (\d+) notes"))), int(n(r"^  KOOL .* MISS (\d+)")),
                int(n(r"max combo \d+, score (\d+)")), int(n(r"max combo (\d+)")), n(r"gauge ([\d.]+)"))
    a = [aided("aid-%d" % n) for n in range(4)]
    b = [aided("aid14-%d" % n) for n in range(4)]
    check([x[0] for x in a] == [0, 9, 6, 15], "auto assist: the turntable, the pedal, both", str(a))
    check([x[0] for x in b] == [0, 8, 4, 12], "auto assist, 14-key: the left, the right, both", str(b))
    check(a[0][1] > a[1][1] > a[3][1] == 1, "an assisted note is never a MISS", str(a))
    check(all(x[2] == 0 and x[3] == 0 for x in a + b), "and pays no score and no combo", str(a + b))
    check(a[0][4] < a[3][4] and b[3][1] == 0, "and leaves the gauge alone", str(a + b))
    check(aided("aid-mash") == a[2] and fails("aid-mash") == 0 and aided("own-mash")[2] > 0,
          "an assisted pedal does not hear the player's, a plain one does",
          "%s, plain %s" % (aided("aid-mash"), aided("own-mash")))
    check(aided("aid-two")[0] == 30, "with two players it plays for both", str(aided("aid-two")))

    def flare(name):
        m = re.search(r"^  long notes: (\d+) flared, for (\d+) ms", out[name], re.M)
        return (int(m.group(1)), int(m.group(2))) if m else (0, 0)
    f = [flare(n) for n in ("long-held", "long-let", "long-none", "aid-3", "aid-0")]
    # from the press, COOL at the worst, to the tail: the key is down 2.2 s
    check(f[0][0] == 1 and 500 < f[0][1] < 1800, "a held long note flares to its end and no further", str(f))
    check(f[1][0] == 1 and 200 < f[1][1] < 550, "let go, the flare is out, and a second press leaves it out", str(f))
    check(f[2] == (0, 0) and f[4] == (0, 0), "a long note nobody hit does not flare", str(f))
    check(f[3][0] == 1 and 850 < f[3][1] < 1100, "an assisted one flares by itself", str(f))

    screens = lambda n: [l.split()[1] for l in out[n].splitlines() if l.startswith("screen: ")]
    s = screens("start")
    check("test" in s and "mode" in s[s.index("test"):], "free play: START works after the test menu",
          " > ".join(s))
    for name, both, what in (
            ("menu-10", 1, "10-key: 2P's keys pick a song for a lone 1P"),
            ("menu-14", 1, "14-key: and so they do there"),
            ("menu-14p2", 1, "14-key: 1P's keys for a player seated at 2P"),
            ("menu-r10", 1, "10-key radio: 2P's keys pick the channel"),
            ("menu-r14", 1, "14-key radio: 2P's keys pick the channel"),
            ("menu-5", 0, "5-key: the empty side's keys pick nothing"),
            ("menu-r5", 0, "5-key radio: the empty side's keys pick nothing")):
        s = screens(name)
        check(("select" in s or "channel" in s) and ("play" in s) == bool(both), what, " > ".join(s))
    opts = lambda n: (re.findall(r"^options: (.*)$", out[n], re.M) or ["(none)"])[0]
    line = "%s, note skin %d, auto %d, fader %d, panel %d, panel skin %d, background %d"
    for name, want, what in (
            ("opt-r5", ("SRANDOM", 1, 1, 1, 2, 3), "5-key radio: both option pages reach the song"),
            ("opt-r", ("OFF", 1, 0, 0, 0, 1), "7-key radio: so does its page, FX1 shutting it"),
            ("opt-r10", ("OFF", 0, 2, 0, 0, 3), "10-key radio: 2P's keys and pedal work the page"),
            ("opt-r14", ("RANDOM", 0, 0, 0, 0, 1), "14-key radio: 2P's white key shuts it"),
            ("opt-other", ("RANDOM", 0, 0, 0, 0, 1), "5-key radio: the empty side does nothing on it"),
            ("opt-pedal", ("OFF", 0, 0, 0, 0, 1), "a held pedal keeps the page shut")):
        check(opts(name) == line % (want + (0,) * (7 - len(want))), what, opts(name))
    bg = lambda n: (opts(n)[-1:], "Black_" in "".join(re.findall(r"^skin: .*$", out[n], re.M)),
                    "background: off (the option)" in out[n])
    b = [bg("bg-%d" % n) for n in (1, 2, 3)]
    check(b == [("1", True, False), ("2", True, True), ("0", False, False)],
          "the background row: the Black panel, that with no background, and on again", str(b))
    for mode in MODES:
        for n in range(3):
            t = out["bg-%s-%d" % (mode, n)]
            black = "Black_" in "".join(re.findall(r"^skin: .*$", t, re.M))
            off = "background: off (the option)" in t
            check((black, off) == (n > 0 and mode != "EZ2Catch", n == 2) and "skin: " in t,
                  "%s, background %d" % (mode, n), "black %s off %s" % (black, off))
    for name, want, what in (
            ("none", "1, panel 1 - REVERSE", "2P's page two untouched: they follow 1P"),
            ("blink", "3, panel 1 - REVERSE", "2P's fader is their own"),
            ("4d", "1, panel 2 - 4D", "2P's panel is their own"),
            ("off", None, "2P can turn both off under a 1P who has them")):
        t = out["p2opt-" + name]
        got = [(re.findall(r"^  %soptions: fader (.*)$" % who, t, re.M) or [None])[0] for who in ("", "2P ")]
        check(got == ["1, panel 1 - REVERSE", want], what, str(got))
    for name, what in (("p2", "2P's MIRROR moves their notes and not 1P's"), ("p1", "2P's OFF keeps theirs under 1P's MIRROR"),
                       ("both", "a 2P who chose nothing plays 1P's MIRROR")):
        got = [fails("ord-%s-%s" % (name, k), side) for k in ("own", "off") for side in (1, 2)]
        check(got == [0, 0, 3, 3], what, str(got))
    t = out["ord-auto"]
    m = re.search(r"P1 (\d+) / P2 (\d+)", t)
    check(m and m.group(1) == m.group(2) and int(m.group(1)) > 0,
          "both sides' own shuffles play every note", t[-400:])
    for n, want in ((0, None), (1, "SRANDOM -> "), (3, "MIRROR -> "), (4, "OFF")):
        got = (re.findall(r"^order: 2P (\w+(?: -> )?)", out["ord-row-%d" % n], re.M) or [None])[0]
        check(got == want and "order: RANDOM -> " in out["ord-row-%d" % n],
              "2P's order row stepped %d times" % n, str(got))
    chose = lambda n: re.findall(r"^(?:order: |skin: |  (?:2P )?options: ).*$", out[n], re.M)
    for side in (1, 2):
        a, b = chose("page-%d" % side), chose("page-%d-mashed" % side)
        check(a == b and any("SRANDOM" in l for l in a),
              "%dP's page is worked by %dP alone" % (side, side), "%s, with the other's keys %s" % (a, b))
    s = re.findall(r"^skin: .*$", out["p2opt-bg"], re.M)
    check(["Black_" in l for l in s] == [False, True], "2P's background row is their panel's", str(s))
    s = screens("opt-shut")
    check("channel" in s and "play" not in s, "the white key that shuts the page picks no channel", " > ".join(s))
    entered = lambda n: "".join(re.findall(r"^name entry: (.*)$", out[n], re.M)).strip()
    check(entered("name-14") == "ROGA   A" and entered("name-5") == "ROGA",
          "2P's keys type a name after a 14-key song, and not after a 5-key one",
          "%r %r" % (entered("name-14"), entered("name-5")))
    look, price = open(settings("look")).read(), open(settings("price")).read()
    check("test" in screens("look") and re.search(r"^CreditCoins\s*= 2$", look, re.M) and
          re.search(r"^AttractSound\s*= off$", look, re.M),
          "looking at GAME OPTION changes no setting")
    check(re.search(r"^CreditCoins\s*= 1$", price, re.M) and
          not re.search(r"^AttractSound", price, re.M),
          "a price that is changed is kept, and only the price", " / ".join(
              l for l in price.splitlines() if "Coins" in l or "AttractSound" in l))
    def panel(name):
        m = re.search(r"^  dial (\d+)%, bass boost (\w+), treble boost (\w+)$", out["14-" + name], re.M)
        return " ".join(m.groups()) if m else "no result"
    for name, want, what in (
            ("down", "250 off off", "the left pedal slows by 25 a press"),
            ("up", "350 off off", "the right pedal speeds up by 25 a press"),
            ("row", "300 off off", "the effector buttons are only notes, START or not"),
            ("bass", "300 on off", "START + left pedal is the bass boost"),
            ("treble", "300 off on", "2P's START + right pedal is the treble boost"),
            ("tens", "320 off off", "2P's START makes key 4 of either side +10")):
        check(panel(name) == want, "14-key: " + what, panel(name))
    kool = re.search(r"KOOL (\d+)\s+COOL (\d+)\s+GOOD (\d+)", out["14-down"])
    check(kool and " 112 notes" in out["14-down"] and not any(int(n) for n in kool.groups()),
          "14-key: a pedal plays no lane", kool.group(0) if kool else "no result")

    check("coins: 1 on select" in out["select"], "a coin counts on the song select")
    check("coins: 1 on play" in out["play"], "and during a song")

    if FAILED and "-v" in sys.argv:
        for n in out:
            print("==== %s\n%s" % (n, out[n][-1500:]))
    print("FAILED: " + ", ".join(FAILED) if FAILED else "PASSED")
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
