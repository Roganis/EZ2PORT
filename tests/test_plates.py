#!/usr/bin/env python3
"""test_plates.py - core/plates.c against tools/editor/text.py and ez2asset plate.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_plates.py TEST_PLATES EZ2ASSET TEXT SCRATCH

The editor's text plates (EZ2EDIT-ROADMAP.md step 8) are text.py's rules
in C: every plate of the three manifests read the same; a plate's
effective lines with a seeded theme copy (comments, a section of another
plate, a restyle of two of three words) the same; a run of saves - and the
ones both refuse - written into two themes and compared BYTE FOR BYTE; a
reset; and the in-process renders pixel for pixel against `ez2asset plate`
(the loader's own renderer as a separate program), over their art where a
plate has a `base`. Renders need Pillow; the rest needs nothing but the
text/ folder.
"""
import json, os, shutil, subprocess, sys, threading

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "tools"))
from editor import text, common  # noqa: E402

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


def plates(theme, scratch, asset, textdir):
    st = State()
    st.theme, st.scratch, st.asset, st.root = theme, scratch, asset, os.environ.get("EZ2_ROOT", "")
    st.lock = threading.Lock()
    os.makedirs(scratch, exist_ok=True)
    text.TEXT_DIR = textdir
    return text.Plates(st)


def pyline(l, themed=None):
    d = {k: l[k] for k in ("key", "lit", "x", "baseline", "cap", "face", "oblique", "colour", "halo",
                           "align", "max_width")}
    if themed is not None:
        d["themed"] = l.get("themed", False)
    return d


SEED = """; my theme's text - a comment kept
[system/songname/10anti.abm]
line = "AntiDOT" | 240,20,10 | light+oblique | ff0000/000000 | center | 200

[system/modeselect/ModeText/basicmode_5keymix.abm]   ; two of three words
line = mode.5keymix.b | 250,30,20 | bold | 00ff00 | right | 10
line = mode.5keymix.a | 190,31,23 | bold | ffffff | left | 0
"""

M5 = "system/modeselect/ModeText/basicmode_5keymix.abm"
SAVES = [
    (M5, ["mode.5keymix.a | 188,31,23 | bold | ffffff | left | 0",          # the default: dropped
          "mode.5keymix.b | 242.5,31,23 | light+oblique | FFaa00/112233 | center | 12",
          "mode.5keymix.desc | 256,54,12 | cjkbold | ffffff | center | 350"]),
    ("system/Common/freeplay.abm", ["lift.freeplay | 130,19,8 | light | 3fceea | center | 57"]),
    ("system/songname/10anti.abm", ['"AntiDOT" | 246,22,9 | bold | ffffff | right | 236']),  # all default: removed
    (M5, ["nosuch.key | 1,2,3 | bold | ffffff | left | 0"]),                 # not a word of it
    (M5, ["mode.5keymix.a | 1,2,3 | thin | ffffff | left | 0"]),             # no such face
    (M5, ["mode.5keymix.a | 1,2,3 | bold | ffffff | middle | 0"]),           # no such align
    (M5, ["mode.5keymix.a | 1,2,3 | bold | fffff | left | 0"]),              # not rrggbb
]


def main():
    tool, asset, textdir, scratch = sys.argv[1:5]
    shutil.rmtree(scratch, ignore_errors=True)
    os.makedirs(scratch)
    tc, tp = os.path.join(scratch, "theme-c"), os.path.join(scratch, "theme-py")
    pl = plates(tp, os.path.join(scratch, "py"), asset, textdir)

    rc, out = c(tool, "list", textdir)
    got = json.loads(out)
    want = []
    for n, d in sorted(pl.default().items()):
        want.append({"section": d["section"], "size": d["size"], "mask": d["mask"], "base": d["base"],
                     "lines": [pyline(l) for l in d["lines"]]})
    check(got == want, "every plate read the same (%d plates)" % len(want),
          next(("%s: C %r / Python %r" % (w["section"], g, w) for g, w in zip(got, want) if g != w), "counts"))

    for t in (tc, tp):
        os.makedirs(os.path.join(t, "text"))
        with open(os.path.join(t, "text", "manifest.ini"), "w") as f:
            f.write(SEED)
    for rel in (M5, "system/songname/10anti.abm", "system/Common/freeplay.abm"):
        rc, out = c(tool, "get", textdir, tc, rel)
        g = json.loads(out)
        p = pl.plate(rel)
        w = {"default": [pyline(l) for l in p["default"]], "effective": [pyline(l, True) for l in p["lines"]],
             "theme_has": p["theme_has"]}
        gg = {"default": g["default"]["lines"], "effective": g["effective"]["lines"], "theme_has": g["theme_has"]}
        check(gg == w, "%s: the theme's restyles applied the same" % rel, "C %r / Python %r" % (gg, w))

    for rel, lines in SAVES:
        rc, out = c(tool, "save", textdir, tc, rel, *lines)
        err = pl.save(rel, [text.parse_line(l) for l in lines])
        check((rc == 0) == (err == ""), "save %s %s%s" % (rel, lines[0][:30], " refused by both" if err else ""),
              "C: %s / Python: %s" % (out.strip(), err))
    a, b = os.path.join(tc, "text", "manifest.ini"), os.path.join(tp, "text", "manifest.ini")
    check(open(a, "rb").read() == open(b, "rb").read(), "the theme's text/manifest.ini written byte for byte the same",
          "C:\n%s\nPython:\n%s" % (open(a).read(), open(b).read()))
    # resets until the copy is empty: it goes
    for rel in (M5, "system/Common/freeplay.abm"):
        c(tool, "save", textdir, tc, rel)
        d = pl.default()[common.norm(rel)]
        pl.write_section(pl.theme_file(), d["section"], None)
        same = (os.path.exists(a) == os.path.exists(b)) and (not os.path.exists(a) or open(a, "rb").read() == open(b, "rb").read())
        check(same, "reset %s the same" % rel)
    check(not os.path.exists(a) and not os.path.exists(b), "a copy reset to nothing is deleted")

    # the words
    rc, out = c(tool, "word", textdir, "ja", "mode.5keymix.desc")
    check(out.strip() == text.strings("ja").get("mode.5keymix.desc", ""), "a key's words, in a language")

    # renders against ez2asset plate
    try:
        from PIL import Image
    except ImportError:
        print("SKIP: the renders (no Pillow)")
        Image = None
    if Image:
        root = os.environ.get("EZ2_ROOT", "")
        cases = [(M5, 1, None), (M5, 3, None), ("system/songname/10anti.abm", 2, None)]
        base = common.texture_file(root, "system/Common/freeplay.abm") if root else None
        if base:
            cases.append(("system/Common/freeplay.abm", 2, base))
        for rel, scale, bf in cases:
            pc, pa = os.path.join(scratch, "c.png"), os.path.join(scratch, "a.png")
            rc, out = c(tool, "render", textdir, "-", "-", rel, bf or "-", str(scale), pc)
            args = [asset, "plate", textdir, rel, pa, "--scale", str(scale)] + (["--base", bf] if bf else [])
            r = subprocess.run(args, capture_output=True, text=True)
            same = rc == 0 and r.returncode == 0 and \
                Image.open(pc).convert("RGBA").tobytes() == Image.open(pa).convert("RGBA").tobytes()
            check(same, "%s at %dx rendered as ez2asset plate renders it%s" % (rel, scale, " (over its art)" if bf else ""),
                  out + r.stdout + r.stderr)
    print("FAILED" if FAILED else "PASSED")
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
