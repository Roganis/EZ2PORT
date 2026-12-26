#!/usr/bin/env python3
"""test_course.py - a course played to its end, and the quick restart.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_course.py EZ2PLAY SCRATCH

  * a course's four results ask for the SONGS' own titles and discs - the
    stage names carry the course's tag and have none - and for its name;
  * its total goes on the course's own board and the last song's score on
    that song's; when the board is full of better totals there is no ranking;
  * both STARTs with FX1 and FX4, held three seconds, are back at the title -
    from the title, the mode select, the song select and a song - and held for
    one, or three of the four, are nothing;
  * with FX2 and FX3 they open the test menu.

It needs the game (EZ2_ROOT, EZ2_EXE) and skips without it. It saves scores,
so it plays in a tree of links whose score folders are its own.
"""
import os, re, shutil, struct, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

FAILED = []
COURSE = "9game"
HOLD = "".join("down %s\n" % b for b in ("start1", "start2", "fx1", "fx4"))
MENU = HOLD.replace("fx1", "fx2").replace("fx4", "fx3")
LET = "".join("up %s\n" % b for b in ("start1", "start2", "fx1", "fx4"))


def check(ok, what, detail=""):
    print(("ok:   " if ok else "FAIL: ") + what + ((" - " + str(detail)) if detail and not ok else ""))
    if not ok:
        FAILED.append(what)


def tree(game, dest):
    """`game` in links, but for the folders a score is written into."""
    shutil.rmtree(dest, ignore_errors=True)      # links are removed, not followed
    os.makedirs(dest)
    for name in os.listdir(game):
        if name.lower() not in ("system", "sound"):
            os.symlink(os.path.join(game, name), os.path.join(dest, name))
            continue
        os.makedirs(os.path.join(dest, name))
        for sub in os.scandir(os.path.join(game, name)):
            to = os.path.join(dest, name, sub.name)
            if sub.name.lower() == "ranking":
                shutil.copytree(sub.path, to)
            elif "rank_" in sub.name.lower():
                shutil.copyfile(sub.path, to)
            else:
                os.symlink(sub.path, to)


def find(folder, name):
    """A path under `folder`, its letter case as the disk has it."""
    for part in name.split("/"):
        got = [n for n in os.listdir(folder) if n.lower() == part.lower()]
        if not got:
            return ""
        folder = os.path.join(folder, got[0])
    return folder


def main():
    ez2play, scratch = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    game, exe = os.environ.get("EZ2_ROOT", ""), os.environ.get("EZ2_EXE", "")
    if not game or not exe:
        print("SKIP: the game (EZ2_ROOT and EZ2_EXE name it)")
        return 77

    def run(name, args, script="", theme="", root=""):
        d = os.path.join(scratch, name)
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(os.path.join(d, "ez2port"))
        with open(os.path.join(d, "ez2port", "settings.ini"), "w") as f:
            f.write("[Port]\nCreditCoins = 0\n" + ("Themes = menus\n" if theme else ""))
        if theme:
            os.makedirs(os.path.join(d, "ez2port", "themes", "menus", "screens"))
            with open(os.path.join(d, "ez2port", "themes", "menus", "screens", "flow.ini"), "w") as f:
                f.write(theme)
        env = dict(os.environ, XDG_CONFIG_HOME=d, EZ2_TRACE_SCREENS="1", EZ2_TRACE_TEXTURES="1",
                   SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy")
        for k in ("EZ2_FAITHFUL", "EZ2_THEME", "EZ2_ORACLE_OUT", "EZ2_ORACLE_SCRIPT"):
            env.pop(k, None)
        if script:
            env["EZ2_ORACLE_SCRIPT"] = os.path.join(d, "run.osc")
            with open(env["EZ2_ORACLE_SCRIPT"], "w") as f:
                f.write(script)
        try:
            r = subprocess.run([ez2play, "--root", root or game, "--exe", exe, "--select"] + args,
                               env=env, capture_output=True, text=True, errors="replace", timeout=280)
            return r.stdout + r.stderr
        except subprocess.TimeoutExpired as e:
            return (e.stdout or b"").decode("utf-8", "replace") + "\n(timed out)"

    trees = {n: os.path.join(scratch, "tree-" + n) for n in ("new", "full")}
    for t in trees.values():
        tree(game, t)
    board = "ranking_5RadioMix_%s.bin" % COURSE
    ranks = {n: find(t, "system/ranking") for n, t in trees.items()}
    for n, folder in ranks.items():
        old = find(folder, board)
        if old:
            os.remove(old)
    with open(os.path.join(ranks["full"], board), "wb") as f:
        f.write(b"SOMEBODY" * 99 + struct.pack("<99i", *[90000000 - i for i in range(99)]))

    play = ["--mode", "5RadioMix", "--course", COURSE, "--auto", "--fast", "--save"]
    straight = "[skip.warning]\nscreen = warning\n[skip.mode]\nscreen = mode\nmode = 5KeyMix\n"
    start = "screen title\nat 120\npress start1 6\n"
    jobs = {
        "new": lambda: run("new", play, root=trees["new"]),
        "full": lambda: run("full", play, root=trees["full"]),
        # held until the second title comes; from the first the STARTs also
        # begin a credit, so it is the mode select that is left
        "title": lambda: run("title", [], "screen title\nat 60\n%sscreen title\nat 60\nquit\n" % HOLD),
        "mode": lambda: run("mode", [], start + "screen mode\nat 60\n%sscreen title\nat 60\nquit\n" % HOLD),
        "select": lambda: run("select", [], start + "screen select\nat 60\n%sscreen title\nat 60\nquit\n" % HOLD,
                              straight),
        "play": lambda: run("play", ["--song", "lookout"], start + "screen play\nat 60\n"
                            "%sscreen title\nat 60\nquit\n" % HOLD, straight),
        # the hold is timed by the clock and a script waits in frames: a loaded
        # machine must still get through these well inside the three seconds
        "short": lambda: run("short", [], start + "screen select\nat 60\n%swait 60\n%swait 200\nquit\n" % (HOLD, LET),
                             straight),
        "three": lambda: run("three", [], start + "screen select\nat 60\n%swait 420\nquit\n" %
                             HOLD.replace("down fx4\n", ""), straight),
    }
    # from the title, the select and a song: let go, the menu stands, TEST or not;
    # held again in there it is nothing, and the menu's own way out is the title
    menu = ("%sscreen test\nat 30\n" + LET.replace("fx1", "fx2").replace("fx4", "fx3") +
            "wait 30\n%swait 260\n" + "%s" + "quit\n") % (MENU, MENU, "")
    for name, args, before in (("menu-title", [], "screen title\nat 60\n"),
                               ("menu-select", [], start + "screen select\nat 60\n"),
                               ("menu-play", ["--song", "lookout"], start + "screen play\nat 60\n")):
        jobs[name] = lambda name=name, args=args, before=before: run(
            name, args, before + menu, "" if name == "menu-title" else straight)
    with ThreadPoolExecutor(max_workers=8) as pool:
        out = dict(zip(jobs, pool.map(lambda n: jobs[n](), jobs)))
    screens = {n: re.findall(r"screen: (\S+)", o) for n, o in out.items()}

    # the course
    o = out["new"]
    songs = [s[:-len("-ga")] for s in re.findall(r"5radiomix1p-(\S+)\.ez - ", o, re.I)]
    check(len(songs) == 4, "the course plays its four songs", songs)
    shown = re.sub(r"\\", "/", o).lower()
    for kind in ("songname", "resultdisc"):
        lost = [s for s in songs if "/%s/%s.abm" % (kind, s.lower()) not in shown]
        check(songs and not lost, "every result shows its song's %s" % kind, lost)
    check("/channel_tag/5radio/%s.abm" % COURSE in shown, "and the course's name")
    check("system/result/diff_" not in shown, "not a difficulty")
    scores = [int(s) for s in re.findall(r"max combo \d+, score (\d+)", o)]
    path = find(ranks["new"], board)
    raw = open(path, "rb").read() if path else b""
    top = struct.unpack_from("<2i", raw, 792) if len(raw) == 1188 else ()
    check(top == (sum(scores), 0) and raw[:8] == b"EZ2AC_FN", "its total is on the course's board",
          (scores, top, raw[:8]))
    check(songs and bool(find(trees["new"], "sound/rank_5RadioMix_%s-ga.bin" % songs[-1])),
          "and the last song's score on that song's")
    check(screens["new"][-3:] == ["totalresult", "ranking", "ending"], "after the total and one ranking screen",
          screens["new"][-4:])
    check(screens["full"][-2:] == ["totalresult", "ending"], "a full board of better totals has no ranking",
          screens["full"][-3:])

    # the restart
    for name, before in (("title", "title"), ("mode", "mode"), ("select", "select"), ("play", "play")):
        s = screens[name]
        check(before in s and s[-1] == "title" and s.count("title") == 2 and
              "arcade: restarted to the title" in out[name] and "(timed out)" not in out[name],
              "held on the %s, the four are back at the title" % before, s)
    for name, before in (("menu-title", "title"), ("menu-select", "select"), ("menu-play", "play")):
        s = screens[name]
        at = [int(n) for n in re.findall(r"screen: (?:test|title) \(t=(\d+) ms\)", out[name])]
        check(before in s and s[-2:] == ["test", "title"] and out[name].count("arcade: to the test menu") == 1 and
              "(timed out)" not in out[name], "both STARTs with FX2 and FX3 on the %s: the test menu" % before, s)
        # the script's own quit is what ends it, 320 pictures on
        check(at[-1] - at[-2] > 5000, "...and held again in there they are nothing", at)
    for name, what in (("short", "let go early they are nothing"),
                       ("three", "three of the four are nothing")):
        check(screens[name][:2] == ["title", "select"] and "script-quit" in out[name] and
              "restarted" not in out[name], what, screens[name])
    for t in trees.values():
        shutil.rmtree(t, ignore_errors=True)
    print("test_course: %s" % ("%d FAILED" % len(FAILED) if FAILED else "PASSED"))
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
