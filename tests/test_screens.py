#!/usr/bin/env python3
"""test_screens.py - the screen composer's model (tools/ez2edit/core/screens.c).

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_screens.py TEST_SCREENS EZ2PLAY SCREENS SCRATCH [--write-golden]

Until the browser editor was retired (EZ2EDIT-ROADMAP.md step 9) this held
core/screens.c against tools/editor/screens.py answer for answer. The
answers it agreed on are now GOLDEN (tests/golden/screens/, recorded from
the C side at the commit that deleted the Python, when the two were still
proven equal): the screen list; every screen's roles with no theme and with
a seeded theme copy; a run of saves and resets - the theme files byte for
byte, and which saves are refused; the ez2play command lines. The inputs
are the port's own screens/ and this file's fixtures - no game data. With
the game (EZ2_ROOT, EZ2_EXE) a real title / mode select shot is taken and
its hit boxes checked for the roles every build draws.
"""
import json, os, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
GOLD = os.path.join(HERE, "golden", "screens")
FAILED = []
WRITE = "--write-golden" in sys.argv


def check(ok, what, detail=""):
    print(("ok:   " if ok else "FAIL: ") + what + ((" - " + detail) if detail and not ok else ""))
    if not ok:
        FAILED.append(what)


def c(tool, *args):
    r = subprocess.run([tool] + list(args), capture_output=True, text=True)
    return r.returncode, r.stdout


def golden(name, value, what):
    """compare `value` (text or bytes) with tests/golden/screens/NAME, or write it"""
    p = os.path.join(GOLD, name)
    data = value.encode() if isinstance(value, str) else value
    if WRITE:
        os.makedirs(os.path.dirname(p), exist_ok=True)
        open(p, "wb").write(data)
        print("wrote " + p)
        return
    want = open(p, "rb").read() if os.path.exists(p) else None
    check(data == want, what, "differs from tests/golden/screens/" + name)


SEED = """; my theme's title - a comment kept
[screen]
note = kept

[clip.logo]
x = 4      ; nudged by hand
y = -2

[clip.nosuch]
x = 1
"""

SAVES = [
    ("title", [("clip.logo", "x", "12.5"), ("clip.logo", "y", "13.5")]),
    ("title", [("clip.logo", "anchor", "left"), ("clip.coin", "path", "system/title/common/coin.str")]),
    ("title", [("clip.logo", "y", None), ("texture.ver_digit", "x", "-0.4")]),
    ("title", [("sound.bgm", "path", "system/title/title.wav")]),
    ("mode", [("texture.x", "x", "3")]),
    ("title", [("clip.logo", "scale", "2")]),
    ("title", [("clip.logo", "x", "abc")]),
    ("title", [("sound.bgm", "x", "5")]),
    ("title", [("clip.logo", "anchor", "middle")]),
    ("select", [("clip.system/%s/1player.str", "x", "7"), ("clip.system/%s/1player.str", "y", "-3")]),
    ("gameover", [("clip.1", "x", "1")]),
]
RESETS = [("title", "clip.coin"), ("select", "clip.system/%s/1player.str")]


def main():
    tool, play, sdir, scratch = sys.argv[1:5]
    shutil.rmtree(scratch, ignore_errors=True)
    os.makedirs(scratch)

    rc, out = c(tool, "list", sdir)
    golden("list.json", out, "the screen list")
    rc, out = c(tool, "roles", sdir, os.path.join(scratch, "none"))
    golden("roles-none.json", out, "every screen's roles, no theme")
    tc = os.path.join(scratch, "theme")
    os.makedirs(os.path.join(tc, "screens"))
    open(os.path.join(tc, "screens", "title.ini"), "w").write(SEED)
    rc, out = c(tool, "roles", sdir, tc)
    golden("roles-seed.json", out, "every screen's roles, a seeded theme copy")

    refused = []
    for name, changes in SAVES:
        args = []
        for sec, k, v in changes:
            args += [sec, k, "-" if v is None else v]
        rc, out = c(tool, "save", sdir, tc, name, *args)
        refused.append("%s %s: %s" % (name, changes[0][:2], "refused" if rc else "saved"))
    golden("saves.txt", "\n".join(refused) + "\n", "which saves are refused")
    for name, sec in RESETS:
        c(tool, "reset", sdir, tc, name, sec)
    for f in sorted(os.listdir(os.path.join(tc, "screens"))):
        golden("theme/" + f, open(os.path.join(tc, "screens", f), "rb").read(),
               "the theme's screens/%s byte for byte" % f)
    c(tool, "reset", sdir, tc, "gameover", "clip.1")
    check(not os.path.exists(os.path.join(tc, "screens", "gameover.ini")), "a copy reset to nothing is deleted")
    rc, out = c(tool, "roles", sdir, tc)
    golden("roles-after.json", out, "every screen's roles after the saves")

    lines = []
    for name in json.loads(c(tool, "list", sdir)[1]) and [e["name"] for e in json.loads(c(tool, "list", sdir)[1])] + ["play", "mycustom"]:
        for mode, wide in (("shot", "0"), ("shot", "1"), ("launch", "0")):
            lines.append(c(tool, "argv", "PLAY", "EXE", "ROOT", "THEME", name, mode, "OUT.bmp", "OUT.jsonl", wide)[1].strip())
    golden("argv.txt", "\n".join(lines) + "\n", "the ez2play command lines (%d)" % len(lines))

    root, exe = os.environ.get("EZ2_ROOT", ""), os.environ.get("EZ2_EXE", "")
    if WRITE or not root or not exe or not os.path.exists(exe):
        print("SKIP: the shots (EZ2_ROOT and EZ2_EXE name the game)")
    else:
        # its own settings: the user's settings.ini would add the themes it plays
        env = dict(os.environ, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy",
                   XDG_CONFIG_HOME=os.path.join(scratch, "cfg"))
        hd = os.path.join(os.path.dirname(play), "hd")
        tc = os.path.join(scratch, "clean")          # the game as it ships, no theme edits
        os.makedirs(tc)
        for name, want in (("title", ["clip.logo", "clip.background"]), ("mode", [])):
            bmp, draws = os.path.join(scratch, name + ".bmp"), os.path.join(scratch, name + ".jsonl")
            rc, out = c(tool, "argv", play, exe, root, tc, name, "shot", bmp, draws, "0")
            subprocess.run(json.loads(out), capture_output=True, text=True, env=env, timeout=120)
            rc, out = c(tool, "boxes", sdir, tc, name, draws, tc, root, hd)
            got = json.loads(out) if rc == 0 and out.strip() else {}
            ok = len(got) >= 2 and all(w in got for w in want) and \
                all(len(q) == 8 for b in got.values() for q in b["quads"])
            check(ok, "the %s shot's hit boxes (%d roles drawn)" % (name, len(got)), out[:300])
        # a theme's EDITED clip (<clip>.json) still has its role's box
        ej = os.path.join(scratch, "edited")
        tj = os.path.join(scratch, "edited-theme", "system", "title", "logo")
        os.makedirs(tj)
        r = subprocess.run([os.path.join(os.path.dirname(play), "ez2asset"), "to-json",
                            os.path.join(root, "system", "title", "logo", "logo.str")], capture_output=True, text=True)
        if r.returncode == 0:
            open(os.path.join(tj, "logo.str.json"), "w").write(r.stdout)
            th = os.path.join(scratch, "edited-theme")
            bmp, draws = ej + ".bmp", ej + ".jsonl"
            rc, out = c(tool, "argv", play, exe, root, th, "title", "shot", bmp, draws, "0")
            subprocess.run(json.loads(out), capture_output=True, text=True, env=env, timeout=120)
            tagged = any(".json" in json.loads(l).get("clip", "") for l in open(draws)) if os.path.exists(draws) else False
            rc, out = c(tool, "boxes", sdir, th, "title", draws, th, root, hd)
            got = json.loads(out) if rc == 0 and out.strip() else {}
            check(tagged and "clip.logo" in got, "an edited clip (drawn from its .json) keeps its role's box",
                  "tagged .json: %s, boxes %s" % (tagged, sorted(got)))
    print("FAILED" if FAILED else ("written" if WRITE else "PASSED"))
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
