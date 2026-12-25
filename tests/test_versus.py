#!/usr/bin/env python3
"""test_versus.py - two players on two difficulties, and both scores kept.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_versus.py EZ2PLAY SCRATCH

  * 2P's black keys step their own difficulty and 1P's leave it alone; a chart
    of another arrangement is not to be had, and both then play one;
  * each side's notes and score are those its chart has alone;
  * each score goes on its own chart's table under its player's name, on one
    chart both do, and the name is asked for once a credit;
  * a dead gauge writes nothing, and with EZ2_FAITHFUL there is one difficulty
    and no score, as the original has it.

It needs the game (EZ2_ROOT, EZ2_EXE) and skips without it. It saves scores,
so it plays in trees of links whose score folders are their own.
"""
import os, re, shutil, struct, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_course import tree, find, check, FAILED

SONG = "delight"
LIMIT = 200
OVER = "screen modeintro\nat 5\nquit\n"      # one stage is enough
# (to a script the name entry is the original's ranking screen)
TYPE = "screen ranking\nat 80\npress p1k1 3\nwait 6\n%spress start1 3\n"


def main():
    ez2play, scratch = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    game, exe = os.environ.get("EZ2_ROOT", ""), os.environ.get("EZ2_EXE", "")
    if not game or not exe:
        print("SKIP: the game (EZ2_ROOT and EZ2_EXE name it)")
        return 77

    def run(name, args, script="", root="", more=()):
        d = os.path.join(scratch, name)
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(os.path.join(d, "ez2port"))
        with open(os.path.join(d, "ez2port", "settings.ini"), "w") as f:
            f.write("[Port]\nCreditCoins = 0\nCardReader = off\nUpdateCheck = off\n")
        env = dict(os.environ, XDG_CONFIG_HOME=d, EZ2_TRACE_SCREENS="1",
                   SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy")
        for k in ("EZ2_FAITHFUL", "EZ2_THEME", "EZ2_ORACLE_OUT", "EZ2_ORACLE_SCRIPT", "EZ2_ORACLE_UNPACED"):
            env.pop(k, None)
        env.update(more)
        if "--fast" in args:                    # the song need not take its two minutes
            env["EZ2_ORACLE_UNPACED"] = "1"
        if script:
            env["EZ2_ORACLE_SCRIPT"] = os.path.join(d, "run.osc")
            with open(env["EZ2_ORACLE_SCRIPT"], "w") as f:
                f.write(script)
        try:
            with open(os.path.join(d, "log"), "w") as log:
                subprocess.run([ez2play, "--root", root or game, "--exe", exe, "--select",
                                "--mode", "StreetMix", "--no-bga", "--shot",
                                os.path.join(d, "shot.bmp")] + args,
                               env=env, stdout=log, stderr=log, timeout=LIMIT)
            late = ""
        except subprocess.TimeoutExpired:
            late = "\n(timed out)"
        return open(os.path.join(d, "log"), errors="replace").read() + late

    trees = {n: os.path.join(scratch, "tree-" + n) for n in ("apart", "same", "dead", "faithful")}
    for t in trees.values():
        tree(game, t)
        for f in os.listdir(find(t, "sound")):
            if re.match(r"rank_streetmix_%s(-|\.)" % SONG, f, re.I):
                os.remove(os.path.join(find(t, "sound"), f))

    two = ["--players", "2"]
    auto = ["--auto", "--fast", "--song", SONG]
    pick = ["--screen", "play", "--shot-exit"]
    name1, name2 = TYPE % "", (TYPE % "press p2k3 3\nwait 6\n").replace("p1k1", "p2k1", 1).replace("start1", "start2")
    jobs = {
        "nm": lambda: run("nm", auto + ["--screen", "result", "--shot-exit"]),
        "apart": lambda: run("apart", two + auto + ["--p2-tier", "hd", "--save"], name1 + name2 + OVER,
                             root=trees["apart"]),
        "same": lambda: run("same", two + auto + ["--save"], name1 + name2 + OVER, root=trees["same"]),
        "dead": lambda: run("dead", two + ["--fast", "--song", SONG, "--p2-tier", "hd",
                                          "--save", "--frames", "20000"], OVER, root=trees["dead"]),
        "faithful": lambda: run("faithful", two + auto + ["--p2-tier", "hd", "--save"], OVER,
                                root=trees["faithful"], more={"EZ2_FAITHFUL": "1"}),
        # the first song of the page has NM and HD: 2P up, 1P up and down again
        "keys": lambda: run("keys", two,
                            "screen select\nat 90\npress p2k4 3\nwait 20\npress p1k4 3\nwait 10\npress p1k2 3\n"
                            "wait 20\npress p1k1 3\nwait 50\npress p1k1 3\nscreen play\nat 5\nquit\n"),
        # 2P follows 1P until then
        "follow": lambda: run("follow", two,
                              "screen select\nat 90\npress p1k4 3\nwait 20\npress p1k1 3\nwait 50\npress p1k1 3\nscreen play\nat 5\nquit\n"),
        "arranged": lambda: run("arranged", two + auto + ["--p2-tier", "ex", "--song", "6babyrm"] + pick),
    }
    with ThreadPoolExecutor(max_workers=4) as pool:
        out = dict(zip(jobs, pool.map(lambda n: jobs[n](), jobs)))
    for n, o in out.items():
        check("(timed out)" not in o, "%s came to its end" % n)

    def own(o):
        m = re.search(r"2P's own: .*?-(hd|shd|ex)\.ez", o, re.I)
        return m.group(1).lower() if m else ""

    def one(o):
        m = re.search(r"stage 1 of \d+: (\S.*)\.ez", o)
        t = re.search(r"-(hd|shd|ex)$", m.group(1), re.I) if m else None
        return (t.group(1).lower() if t else "nm") if m else "?"

    check((one(out["keys"]), own(out["keys"])) == ("nm", "hd"), "2P's keys set 2P's difficulty, 1P's their own",
          (one(out["keys"]), own(out["keys"])))
    check((one(out["follow"]), own(out["follow"])) == ("hd", ""), "untouched, 2P's is 1P's",
          (one(out["follow"]), own(out["follow"])))
    check(own(out["arranged"]) != "ex", "another arrangement is not to be had", own(out["arranged"]))

    solo = [int(s) for s in re.findall(r"max combo \d+, score (\d+)", out["nm"])]
    m = re.search(r"P1 (\d+) / P2 (\d+)", out["apart"])
    duo = [int(m.group(1)), int(m.group(2))] if m else [0, 0]
    check(solo and duo[0] == solo[0] and duo[1] > duo[0], "each side has its own chart's notes", (solo, duo))
    m = re.search(r"(\d+) of (\d+) sounds in both, (\d+) of the backing", out["apart"])
    check(m and int(m.group(3)) > 0, "and 2P's keys are out of the backing", m and m.group(0))

    def ranks(n, tier=""):
        p = find(trees[n], "sound/rank_StreetMix_%s%s.bin" % (SONG, tier))
        if not p:
            return []
        raw = open(p, "rb").read()
        return [(raw[i * 8:i * 8 + 8].decode("latin1").strip(), s)
                for i, s in enumerate(struct.unpack_from("<5i", raw, 40)) if s]

    check(ranks("apart") == [("A", duo[0])], "1P's score is on 1P's chart", ranks("apart"))
    check(ranks("apart", "-hd") == [("AA", duo[1])], "2P's on 2P's", ranks("apart", "-hd"))
    check(sorted(ranks("same")) == [("A", duo[0]), ("AA", duo[0])], "on one chart both are", ranks("same"))
    screens = re.findall(r"screen: (\S+)", out["apart"])
    check(screens.count("name") == 2, "each is asked for a name", screens)
    check(ranks("dead") == [] and ranks("dead", "-hd") == [], "a dead gauge writes nothing",
          ranks("dead") + ranks("dead", "-hd"))
    check(not own(out["faithful"]) and ranks("faithful") == [] and
          "name" not in re.findall(r"screen: (\S+)", out["faithful"]),
          "EZ2_FAITHFUL: one difficulty and no score", ranks("faithful"))
    for t in trees.values():
        shutil.rmtree(t, ignore_errors=True)
    print("test_versus: %s" % ("%d FAILED" % len(FAILED) if FAILED else "PASSED"))
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
