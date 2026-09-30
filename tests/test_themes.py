#!/usr/bin/env python3
"""test_themes.py - themes as objects (tools/ez2edit/core/themes.c).

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_themes.py TEST_THEMES SCREENS SCRATCH [--write-golden]

Until the browser editor was retired (EZ2EDIT-ROADMAP.md step 9) this held
core/themes.c against tools/editor/themes.py on twin fixture trees. What
the two agreed on is now GOLDEN (tests/golden/themes/, recorded from the C
side when they were still proven equal), over this file's own fixtures - a
themes folder with a settings.ini beside it, a theme holding every kind of
file (a texture, its 2x .dds, an edited clip, a manifest, text styles, a
font, a backup, orphans, scratch) and a small synthetic game tree for what
each file stands for: the list; the diff; a card written over one with
comments and a [Mod] section, byte for byte; a backup restored; files
removed (with their backups and empty folders) and the ones refused; the
export's files; a deflated zip (Python's zipfile) imported; a new theme's
card. Then the play list (written with commas - settings.ini takes ';' as
a comment - read back as the game reads it) and rename.
"""
import io, json, os, shutil, subprocess, sys, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
GOLD = os.path.join(HERE, "golden", "themes")
FAILED = []
WRITE = "--write-golden" in sys.argv


def check(ok, what, detail=""):
    print(("ok:   " if ok else "FAIL: ") + what + ((" - " + detail) if detail and not ok else ""))
    if not ok:
        FAILED.append(what)


def c(tool, *args):
    r = subprocess.run([tool] + list(args), capture_output=True, text=True, env=dict(os.environ, USER="tester"))
    return r.returncode, r.stdout


def golden(name, value, what):
    p = os.path.join(GOLD, name)
    data = value.encode() if isinstance(value, str) else value
    if WRITE:
        os.makedirs(os.path.dirname(p), exist_ok=True)
        open(p, "wb").write(data)
        print("wrote " + p)
        return
    want = open(p, "rb").read() if os.path.exists(p) else None
    check(data == want, what, "differs from tests/golden/themes/" + name)


def tree(d):
    out = {}
    for dp, dn, fn in os.walk(d):
        for f in fn:
            p = os.path.join(dp, f)
            out[os.path.relpath(p, d).replace(os.sep, "/")] = open(p, "rb").read().decode("utf-8", "replace")
    return json.dumps(out, indent=1, sort_keys=True) + "\n"


CARD = """; my card - a comment kept
[Mod]
Name = Old name   ; an inline one
Version = 0.9
Extra = kept
"""

GAME = ["system/title/logo/logo.str", "system/title/logo/EZ2AC_LOGO.abm", "system/title/Start.ssf",
        "bg/Complex/Complex.scr", "system/Movie/intro.spv"]

THEME = {
    "theme.ini": CARD,
    "screens/title.ini": "[clip.logo]\nx = 4\n",
    "screens/nosuch.ini": "[clip.x]\n",
    "text/manifest.ini": "[a.abm]\nline = k | 1,2,3 | bold | ffffff | left | 0\n",
    "text/MyFace.ttf": "font",
    "system/title/logo/logo.str.json": "{}",
    "system/title/logo/logo.str.json.bak1": "{old}",
    "system/title/logo/ez2ac_logo.dds": "dds",
    "system/title/logo/ez2ac_logo.abm": "abm",
    "system/title/start.wav": "wav",
    "system/movie/intro.mp4": "mp4",
    "bg/complex/complex.scr.json": "{}",
    "system/nosuch/foo.abm": "orphan",
    "system/deep/er/only.bin": "orphan too",
    "scratch.tmp": "tmp",
}


def main():
    tool, screens_dir, scratch = sys.argv[1:4]
    shutil.rmtree(scratch, ignore_errors=True)
    root = os.path.join(scratch, "game")
    for g in GAME:
        os.makedirs(os.path.dirname(os.path.join(root, g)), exist_ok=True)
        open(os.path.join(root, g), "w").write("game")
    base = os.path.join(scratch, "cfg")
    td = os.path.join(base, "themes")
    cur = os.path.join(td, "cur")
    for rel, data in THEME.items():
        p = os.path.join(cur, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        open(p, "w").write(data)
    for n in ("other", "z"):
        os.makedirs(os.path.join(td, n))
        open(os.path.join(td, n, "theme.ini"), "w").write("[Theme]\nName = %s theme\nAuthor = me\n" % n)
    open(os.path.join(base, "settings.ini"), "w").write("; settings\nWide = 0\nThemes = z, cur\nVolume = 80\n")

    rc, out = c(tool, "list", cur)
    golden("list.json", out.replace(scratch, "SCRATCH"), "the themes listed")
    rc, out = c(tool, "diff", cur, root, screens_dir)
    d = json.loads(out)
    golden("diff.json", json.dumps(d, indent=1) + "\n", "what the theme changes (%d files, %d orphans)" % (len(d["files"]), d["orphans"]))

    c(tool, "card", cur, "New name", "1.0", "someone", "a line\nand more", "")
    golden("card.ini", open(os.path.join(cur, "theme.ini"), "rb").read(), "a card written over one with comments")
    c(tool, "card", os.path.join(td, "z"), "Zed", "", "", "", "123")
    golden("card-z.ini", open(os.path.join(td, "z", "theme.ini"), "rb").read(), "a card's emptied keys removed")

    c(tool, "restore", cur, "system/title/logo/logo.str.json.bak1")
    results = []
    for rel in ("system/deep/er/only.bin", "system/title/logo/logo.str.json", "theme.ini", "../x"):
        rc, out = c(tool, "remove", cur, rel)
        results.append("%s: %s" % (rel, "removed" if rc == 0 else "refused"))
    golden("removes.txt", "\n".join(results) + "\n", "removes, and the ones refused")
    golden("tree-after.json", tree(cur), "the theme after a restore and the removes")

    zc = os.path.join(scratch, "c.zip")
    c(tool, "export", cur, zc)
    names = sorted(zipfile.ZipFile(zc).namelist())
    golden("export.txt", "\n".join(names) + "\n", "the export's files (no backups, no scratch)")

    rc, out = c(tool, "import", cur, zc)
    check(rc != 0 and "already exists" in out, "an import onto an existing folder refused", out)
    rc, out = c(tool, "import", cur, zc, "replace")
    check(rc != 0 and "being edited" in out, "an import over the theme being edited refused", out)
    z2 = zipfile.ZipFile(zc)
    zp = os.path.join(scratch, "fresh.zip")
    with zipfile.ZipFile(zp, "w", zipfile.ZIP_DEFLATED) as zz:
        for n in z2.namelist():
            zz.writestr(n.replace("cur/", "fresh/", 1), z2.read(n))
    rc, out = c(tool, "import", cur, zp)
    want = {n[len("cur/"):]: z2.read(n).decode() for n in z2.namelist()}
    got = json.loads(tree(os.path.join(td, "fresh")))
    check(rc == 0 and got == want, "a deflated zip imported, every file", out)

    rc, out = c(tool, "new", cur, "My Theme!", root, "")
    golden("card-new.ini", open(os.path.join(td, "My Theme_", "theme.ini"), "rb").read(), "a new theme's card")

    c(tool, "play", cur, "fresh", "cur", "z")
    s = open(os.path.join(base, "settings.ini")).read()
    check(c(tool, "playlist", cur)[1].strip() == "fresh,cur,z" and "Themes      = fresh,cur,z" in s and
          "Volume = 80" in s and "Wide = 0" in s, "the play list written with commas, read back, the rest kept", s)
    open(os.path.join(base, "settings.ini"), "a").write("Themes = stale\n")
    c(tool, "play", cur, "cur")
    s = open(os.path.join(base, "settings.ini")).read()
    check(s.count("Themes") == 1 and c(tool, "playlist", cur)[1].strip() == "cur",
          "a second Themes line (the one the game would read) dropped", s)
    open(os.path.join(base, "settings.ini"), "w").write("Themes = a;b\n")
    check(c(tool, "playlist", cur)[1].strip() == "a", "a;b read as the game reads it: a alone (';' is a comment)")
    c(tool, "play", cur, "fresh", "cur")
    rc, out = c(tool, "rename", os.path.join(td, "fresh"), "renamed")
    check(rc == 0 and os.path.isdir(os.path.join(td, "renamed")) and
          c(tool, "playlist", cur)[1].strip() == "renamed,cur", "rename: the folder and the play list", out)
    rc, out = c(tool, "rename", os.path.join(td, "renamed"), "Z")
    check(rc != 0, "rename onto another theme's name (any case) refused", out)
    print("FAILED" if FAILED else ("written" if WRITE else "PASSED"))
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
