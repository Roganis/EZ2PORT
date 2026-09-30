#!/usr/bin/env python3
"""test_screens.py - core/screens.c against tools/editor/screens.py.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_screens.py TEST_SCREENS EZ2PLAY SCREENS SCRATCH

The editor's screen composer (EZ2EDIT-ROADMAP.md step 7a) is screens.py's
rules in C. Both answer the same questions and must answer them the same:
the screen list; every screen's roles with no theme and with a seeded theme
copy (comments, blank lines, a section the port ignores); a run of saves
and resets written by each into its own theme - the files compared BYTE
FOR BYTE, the errors refused by both; the ez2play command lines; and the
hit boxes of a real shot's draw list (title and mode select, shot once by
the ez2play beside the test). The roles part needs no game; the shots
skip without EZ2_ROOT and EZ2_EXE.
"""
import json, os, shutil, subprocess, sys, threading

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "tools"))
from editor import screens, common  # noqa: E402
import review  # noqa: E402

FAILED = []


def check(ok, what, detail=""):
    print(("ok:   " if ok else "FAIL: ") + what + ((" - " + detail) if detail and not ok else ""))
    if not ok:
        FAILED.append(what)


def c(tool, *args):
    r = subprocess.run([tool] + list(args), capture_output=True, text=True)
    return r.returncode, r.stdout


class State:
    pass


def composer(root, theme, scratch, exe):
    st = State()
    st.root, st.theme, st.scratch, st.exe = root, theme, scratch, exe
    st.lock = threading.Lock()
    st._tree_dirty = False
    os.makedirs(scratch, exist_ok=True)
    return screens.Composer(st)


def py_roles(comp):
    out = []
    for s in screens.screen_list():
        info = comp.roles(s["name"])
        if info is None:
            continue
        info = dict(info)
        info.pop("theme_file")
        info["roles"] = [{k: v for k, v in r.items() if k != "file"} for r in info["roles"]]
        info["name"] = s["name"]
        out.append(info)
    return out


def first_diff(a, b, where=""):
    if type(a) != type(b) and not (isinstance(a, (int, float)) and isinstance(b, (int, float))):
        return "%s: %r in C, %r in Python" % (where, a, b)
    if isinstance(a, dict):
        for k in sorted(set(a) | set(b)):
            d = first_diff(a.get(k), b.get(k), where + "." + str(k))
            if d:
                return d
        return None
    if isinstance(a, list):
        for i, (x, y) in enumerate(zip(a, b)):
            d = first_diff(x, y, "%s[%d]" % (where, i))
            if d:
                return d
        return None if len(a) == len(b) else "%s: %d items in C, %d in Python" % (where, len(a), len(b))
    return None if a == b else "%s: %r in C, %r in Python" % (where, a, b)


SEED = """; my theme's title - a comment kept
[screen]
note = kept

[clip.logo]
x = 4      ; nudged by hand
y = -2

[clip.nosuch]
x = 1
"""

# (screen, [(section, key, value or None)...]) - applied in order to both
SAVES = [
    ("title", [("clip.logo", "x", "12.5"), ("clip.logo", "y", "13.5")]),
    ("title", [("clip.logo", "anchor", "left"), ("clip.coin", "path", "system/title/common/coin.str")]),
    ("title", [("clip.logo", "y", None), ("texture.ver_digit", "x", "-0.4")]),
    ("title", [("sound.bgm", "path", "system/title/title.wav")]),
    ("mode", [("texture.%s" % "x", "x", "3")]),                         # not a role: refused
    ("title", [("clip.logo", "scale", "2")]),                           # not a theme's key: refused
    ("title", [("clip.logo", "x", "abc")]),                             # not a number: refused
    ("title", [("sound.bgm", "x", "5")]),                               # a sound has no position
    ("title", [("clip.logo", "anchor", "middle")]),                     # not an anchor
    ("select", [("clip.system/%s/1player.str", "x", "7"), ("clip.system/%s/1player.str", "y", "-3")]),
    ("gameover", [("clip.1", "x", "1")]),
]
RESETS = [("title", "clip.coin"), ("select", "clip.system/%s/1player.str")]


def py_save(comp, name, changes):
    body = {}
    for sec, k, v in changes:
        body.setdefault(sec, {})[k] = v
    return comp.save(name, body)


def main():
    tool, play, sdir, scratch = sys.argv[1:5]
    shutil.rmtree(scratch, ignore_errors=True)
    os.makedirs(scratch)
    root = os.environ.get("EZ2_ROOT", "")
    exe = os.environ.get("EZ2_EXE", "")
    screens.SCREENS_DIR = sdir

    # the list
    rc, out = c(tool, "list", sdir)
    want = [{"name": s["name"], "manifest": s["manifest"], "label": s["label"]} for s in screens.screen_list()]
    d = first_diff(json.loads(out), want, "list")
    check(d is None, "the screen list (%d screens)" % len(want), d or "")

    # roles with no theme, and with the seeded copy
    tc, tp = os.path.join(scratch, "theme-c"), os.path.join(scratch, "theme-py")
    comp = composer(root or scratch, tp, os.path.join(scratch, "py"), exe)
    rc, out = c(tool, "roles", sdir, os.path.join(scratch, "none"))
    comp.state.theme = os.path.join(scratch, "none")
    d = first_diff(json.loads(out), py_roles(comp), "roles")
    check(d is None, "every screen's roles, no theme", d or "")
    for t in (tc, tp):
        os.makedirs(os.path.join(t, "screens"))
        with open(os.path.join(t, "screens", "title.ini"), "w") as f:
            f.write(SEED)
    comp.state.theme = tp
    rc, out = c(tool, "roles", sdir, tc)
    d = first_diff(json.loads(out), py_roles(comp), "roles")
    check(d is None, "every screen's roles, a seeded theme copy", d or "")

    # saves and resets, byte for byte
    for name, changes in SAVES:
        args = []
        for sec, k, v in changes:
            args += [sec, k, "-" if v is None else v]
        rc, out = c(tool, "save", sdir, tc, name, *args)
        err = py_save(comp, name, changes)
        what = "save %s %s" % (name, changes)
        check((rc == 0) == (err == ""), what + (" refused by both" if err else ""),
              "C: %s / Python: %s" % (out.strip(), err))
    for name, sec in RESETS:
        c(tool, "reset", sdir, tc, name, sec)
        comp.reset(name, sec)
    for f in sorted(set(os.listdir(os.path.join(tc, "screens"))) | set(os.listdir(os.path.join(tp, "screens")))):
        a = os.path.join(tc, "screens", f)
        b = os.path.join(tp, "screens", f)
        same = os.path.exists(a) and os.path.exists(b) and open(a, "rb").read() == open(b, "rb").read()
        check(same, "the theme's screens/%s written byte for byte the same" % f,
              "C:\n%s\nPython:\n%s" % (open(a).read() if os.path.exists(a) else "(none)",
                                        open(b).read() if os.path.exists(b) else "(none)"))
    # reset to empty: the copy goes
    had = os.path.exists(os.path.join(tc, "screens", "gameover.ini")) and \
        os.path.exists(os.path.join(tp, "screens", "gameover.ini"))
    c(tool, "reset", sdir, tc, "gameover", "clip.1")
    comp.reset("gameover", "clip.1")
    check(had and not os.path.exists(os.path.join(tc, "screens", "gameover.ini")) and
          not os.path.exists(os.path.join(tp, "screens", "gameover.ini")), "a copy reset to nothing is deleted")
    rc, out = c(tool, "roles", sdir, tc)
    d = first_diff(json.loads(out), py_roles(comp), "roles")
    check(d is None, "every screen's roles after the saves", d or "")

    # the command lines
    for name in list(review.SCREENS) + ["mycustom"]:
        for wide in (0, 1):
            rc, out = c(tool, "argv", "PLAY", "EXE", "ROOT", "THEME", name, "shot", "OUT.bmp", "OUT.jsonl", str(wide))
            want = review.shot_cmd("PLAY", "EXE", "ROOT", ["THEME"], name, "OUT.bmp") + \
                ["--shot-draws", "OUT.jsonl"] + (["--wide", "1"] if wide else [])
            check(json.loads(out) == want, "the shot command for %s%s" % (name, " (wide)" if wide else ""),
                  "%s vs %s" % (out.strip(), want))
        rc, out = c(tool, "argv", "PLAY", "EXE", "ROOT", "THEME", name, "launch", "-", "-", "0")
        extra = list(review.SCREENS.get(name, (["--start", name], 0, None, None))[0])
        if "--frames" in extra:
            i = extra.index("--frames")
            del extra[i:i + 2]
        want = ["PLAY", "--exe", "EXE", "--root", "ROOT", "--theme", "THEME", "--windowed"] + extra
        check(json.loads(out) == want, "the launch command for %s" % name, "%s vs %s" % (out.strip(), want))

    # hit boxes from a real shot
    if not root or not exe or not os.path.exists(exe):
        print("SKIP: the shots (EZ2_ROOT and EZ2_EXE name the game)")
    else:
        env = dict(os.environ, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy")
        hd = os.path.join(common.PORT_DIR, "build", "hd")
        comp.state.theme = tc
        comp.state.root = root
        for name in ("title", "mode"):
            bmp = os.path.join(scratch, name + ".bmp")
            draws = os.path.join(scratch, name + ".jsonl")
            rc, out = c(tool, "argv", play, exe, root, tc, name, "shot", bmp, draws, "0")
            r = subprocess.run(json.loads(out), capture_output=True, text=True, env=env, timeout=120)
            if not os.path.exists(draws):
                check(False, "the %s shot" % name, (r.stdout + r.stderr)[-600:])
                continue
            comp.shots[(name, True, False)] = (comp.gen, bmp, draws)
            want = comp.boxes(name, True)
            want = {s: {"anchor": b["anchor"], "quads": [[round(v, 1) for v in q] for q in b["quads"]]}
                    for s, b in want.items()}
            rc, out = c(tool, "boxes", sdir, tc, name, draws, tc, root, hd)
            got = json.loads(out)
            d = first_diff(got, want, "boxes")
            check(d is None and len(got) > 0, "the %s hit boxes (%d roles drawn)" % (name, len(got)), d or "none")
    print("FAILED" if FAILED else "PASSED")
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
