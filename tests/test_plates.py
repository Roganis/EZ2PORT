#!/usr/bin/env python3
"""test_plates.py - the text plates (tools/ez2edit/core/plates.c).

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_plates.py TEST_PLATES EZ2ASSET TEXT SCRATCH [--write-golden]

Until the browser editor was retired (EZ2EDIT-ROADMAP.md step 9) this held
core/plates.c against tools/editor/text.py. What the two agreed on is now
GOLDEN (tests/golden/plates/, recorded from the C side when they were still
proven equal): every plate of the port's text/ read (a hash of the whole
list, three plates in full); a plate's effective lines under a seeded theme
copy; a run of saves - the theme's text/manifest.ini byte for byte, and
which are refused; the resets; a key's words. The renders are compared
live, pixel for pixel, against `ez2asset plate` (the loader's renderer as
a separate program), one over its art when the game is there.
"""
import hashlib, json, os, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
GOLD = os.path.join(HERE, "golden", "plates")
FAILED = []
WRITE = "--write-golden" in sys.argv


def check(ok, what, detail=""):
    print(("ok:   " if ok else "FAIL: ") + what + ((" - " + detail) if detail and not ok else ""))
    if not ok:
        FAILED.append(what)


def c(tool, *args):
    r = subprocess.run([tool] + list(args), capture_output=True, text=True)
    return r.returncode, r.stdout


def ci(root, rel):
    """rel under root, each component matched ignoring case"""
    cur = root
    for comp in rel.replace("\\", "/").split("/"):
        names = os.listdir(cur) if os.path.isdir(cur) else []
        hit = next((n for n in names if n.lower() == comp.lower()), None)
        if hit is None:
            return None
        cur = os.path.join(cur, hit)
    return cur


def golden(name, value, what):
    p = os.path.join(GOLD, name)
    data = value.encode() if isinstance(value, str) else value
    if WRITE:
        os.makedirs(os.path.dirname(p), exist_ok=True)
        open(p, "wb").write(data)
        print("wrote " + p)
        return
    want = open(p, "rb").read() if os.path.exists(p) else None
    check(data == want, what, "differs from tests/golden/plates/" + name)


SEED = """; my theme's text - a comment kept
[system/songname/10anti.abm]
line = "AntiDOT" | 240,20,10 | light+oblique | ff0000/000000 | center | 200

[system/modeselect/ModeText/basicmode_5keymix.abm]   ; two of three words
line = mode.5keymix.b | 250,30,20 | bold | 00ff00 | right | 10
line = mode.5keymix.a | 190,31,23 | bold | ffffff | left | 0
"""

M5 = "system/modeselect/ModeText/basicmode_5keymix.abm"
SAVES = [
    (M5, ["mode.5keymix.a | 188,31,23 | bold | ffffff | left | 0",
          "mode.5keymix.b | 242.5,31,23 | light+oblique | FFaa00/112233 | center | 12",
          "mode.5keymix.desc | 256,54,12 | cjkbold | ffffff | center | 350"]),
    ("system/Common/freeplay.abm", ["lift.freeplay | 130,19,8 | light | 3fceea | center | 57"]),
    ("system/songname/10anti.abm", ['"AntiDOT" | 246,22,9 | bold | ffffff | right | 236']),
    (M5, ["nosuch.key | 1,2,3 | bold | ffffff | left | 0"]),
    (M5, ["mode.5keymix.a | 1,2,3 | thin | ffffff | left | 0"]),
    (M5, ["mode.5keymix.a | 1,2,3 | bold | ffffff | middle | 0"]),
    (M5, ["mode.5keymix.a | 1,2,3 | bold | fffff | left | 0"]),
]


def main():
    tool, asset, textdir, scratch = sys.argv[1:5]
    shutil.rmtree(scratch, ignore_errors=True)
    os.makedirs(scratch)
    tc = os.path.join(scratch, "theme")

    rc, out = c(tool, "list", textdir)
    plates = json.loads(out)
    summary = {"plates": len(plates), "sha256": hashlib.sha256(out.encode()).hexdigest(),
               "samples": [p for p in plates if p["section"].lower() in
                           (M5.lower(), "system/songname/10anti.abm", "system/common/freeplay.abm")]}
    golden("list.json", json.dumps(summary, indent=1) + "\n", "every plate read the same (%d plates)" % len(plates))

    os.makedirs(os.path.join(tc, "text"))
    open(os.path.join(tc, "text", "manifest.ini"), "w").write(SEED)
    got = [json.loads(c(tool, "get", textdir, tc, rel)[1]) for rel in
           (M5, "system/songname/10anti.abm", "system/Common/freeplay.abm")]
    golden("get-seed.json", json.dumps(got, indent=1) + "\n", "a seeded theme's restyles applied")

    refused = []
    for rel, lines in SAVES:
        rc, out = c(tool, "save", textdir, tc, rel, *lines)
        refused.append("%s %s: %s" % (rel, lines[0][:24], out.strip()))
    golden("saves.txt", "\n".join(refused) + "\n", "which saves are refused, and why")
    a = os.path.join(tc, "text", "manifest.ini")
    golden("manifest.ini", open(a, "rb").read(), "the theme's text/manifest.ini byte for byte")
    c(tool, "save", textdir, tc, M5)
    golden("manifest-reset.ini", open(a, "rb").read(), "a plate reset")
    c(tool, "save", textdir, tc, "system/Common/freeplay.abm")
    check(not os.path.exists(a), "a copy reset to nothing is deleted")
    golden("word.txt", c(tool, "word", textdir, "ja", "mode.5keymix.desc")[1], "a key's words, in a language")

    try:
        from PIL import Image
    except ImportError:
        Image = None
        print("SKIP: the renders (no Pillow)")
    if Image and not WRITE:
        root = os.environ.get("EZ2_ROOT", "")
        cases = [(M5, 1, None), (M5, 3, None), ("system/songname/10anti.abm", 2, None)]
        base = ci(root, "system/Common/Freeplay.abm") if root else None
        if base:
            cases.append(("system/Common/freeplay.abm", 2, base))
        for rel, scale, bf in cases:
            pc, pa = os.path.join(scratch, "c.png"), os.path.join(scratch, "a.png")
            rc, out = c(tool, "render", textdir, "-", "-", rel, bf or "-", str(scale), pc)
            r = subprocess.run([asset, "plate", textdir, rel, pa, "--scale", str(scale)] + (["--base", bf] if bf else []),
                               capture_output=True, text=True)
            same = rc == 0 and r.returncode == 0 and \
                Image.open(pc).convert("RGBA").tobytes() == Image.open(pa).convert("RGBA").tobytes()
            check(same, "%s at %dx rendered as ez2asset plate renders it%s" % (rel, scale, " (over its art)" if bf else ""),
                  out + r.stdout + r.stderr)
    print("FAILED" if FAILED else ("written" if WRITE else "PASSED"))
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
