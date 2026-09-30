#!/usr/bin/env python3
"""test_themes.py - core/themes.c against tools/editor/themes.py.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_themes.py TEST_THEMES EZ2ASSET SCREENS SCRATCH

Themes as objects (EZ2EDIT-ROADMAP.md step 8) are themes.py's rules in C.
Two identical fixture trees - a themes folder with a settings.ini beside
it, a theme holding every kind of file (a texture, its 2x .dds, an edited
clip, a manifest, text styles, a font, a backup, an orphan, scratch) - one
for each side, the same operations on both: the list, the diff (every
file's kind and what it stands for, the orphans, the size), a card written
over one with comments and a [Mod] section (BYTE FOR BYTE), a file removed
with its backups and empty folders, a backup restored, the theme exported
and each side's zip imported by the other (the C side reads Python's
deflated zip), a name clash refused, a new theme's card. Then what only
the C side does: the play list (written with commas, read back; a second
Themes line dropped; the rest of settings.ini kept) and rename (the play
list follows). Uses EZ2_ROOT / EZ2_EXE for what a file stands for when set.
"""
import io, json, os, shutil, subprocess, sys, threading, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "tools"))
from editor import themes, common  # noqa: E402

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


def tree(d):
    out = {}
    for dp, dn, fn in os.walk(d):
        for f in fn:
            p = os.path.join(dp, f)
            out[os.path.relpath(p, d).replace(os.sep, "/")] = open(p, "rb").read()
    return out


CARD = """; my card - a comment kept
[Mod]
Name = Old name   ; an inline one
Version = 0.9
Extra = kept
"""


def fixture(base, root):
    """<base>/themes/{cur,other,z}, <base>/settings.ini"""
    td = os.path.join(base, "themes")
    cur = os.path.join(td, "cur")
    files = {
        "theme.ini": CARD,
        "screens/title.ini": "[clip.logo]\nx = 4\n",
        "screens/nosuch.ini": "[clip.x]\n",
        "text/manifest.ini": "[a.abm]\nline = k | 1,2,3 | bold | ffffff | left | 0\n",
        "text/MyFace.ttf": "font",
        "system/title/logo/logo.str.json": "{}",
        "system/title/logo/logo.str.json.bak1": "{old}",
        "system/title/logo/ez2ac_logo.dds": "dds",
        "system/title/logo/EZ2AC_LOGO.abm": "abm",
        "system/title/start.wav": "wav",
        "system/nosuch/foo.abm": "orphan",
        "system/deep/er/only.bin": "orphan too",
        "scratch.tmp": "tmp",
        "bg/nothere.scr.json": "{}",
    }
    for rel, data in files.items():
        p = os.path.join(cur, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        open(p, "w").write(data)
    for n in ("other", "z"):
        os.makedirs(os.path.join(td, n))
        open(os.path.join(td, n, "theme.ini"), "w").write("[Theme]\nName = %s theme\nAuthor = me\n" % n)
    open(os.path.join(base, "settings.ini"), "w").write("; settings\nWide = 0\nThemes = z, cur\nVolume = 80\n")
    return cur


def main():
    tool, asset, screens_dir, scratch = sys.argv[1:5]
    shutil.rmtree(scratch, ignore_errors=True)
    os.makedirs(scratch)
    root = os.environ.get("EZ2_ROOT", "") or os.path.join(scratch, "noroot")
    exe = os.environ.get("EZ2_EXE", "")
    os.makedirs(root, exist_ok=True)
    common.PORT_DIR = os.path.dirname(screens_dir)
    bc, bp = os.path.join(scratch, "c"), os.path.join(scratch, "py")
    curc, curp = fixture(bc, root), fixture(bp, root)
    st = State()
    st.theme, st.root, st.scratch, st.asset, st.exe = curp, root, os.path.join(scratch, "pyscratch"), asset, exe
    st.lock = threading.Lock()
    os.makedirs(st.scratch)

    rc, out = c(tool, "list", curc)
    got = json.loads(out)
    want = themes.list_themes(st)
    norm = lambda rows, b: [dict({k: v for k, v in r.items() if k != "dir"}, dir=os.path.relpath(r["dir"], b)) for r in rows]
    check(norm(got, bc) == norm(want, bp), "the themes listed the same", "%r / %r" % (got, want))

    rc, out = c(tool, "diff", curc, root, screens_dir)
    got = json.loads(out)
    want = themes.diff(st)
    wf = [{"path": f["path"], "size": f["size"], "kind": f["kind"], "for": f["for"]} for f in want["files"]]
    check(got["files"] == wf and got["total"] == want["total"] and got["orphans"] == want["orphans"],
          "the diff the same (%d files, %d orphans)" % (len(wf), want["orphans"]),
          next(("%r / %r" % (g, w) for g, w in zip(got["files"], wf) if g != w), "%r / %r" % (got, want)))

    card = {"Name": "New name", "Version": "1.0", "Author": "someone", "Description": "a line\nand more",
            "GameVersion": ""}
    c(tool, "card", curc, *[card[k] for k in themes.CARD_KEYS])
    themes.write_card(curp, card)
    check(open(os.path.join(curc, "theme.ini"), "rb").read() == open(os.path.join(curp, "theme.ini"), "rb").read(),
          "a card written over one with comments, byte for byte",
          open(os.path.join(curc, "theme.ini")).read() + "\n---\n" + open(os.path.join(curp, "theme.ini")).read())
    c(tool, "card", os.path.join(bc, "themes", "z"), "Zed", "", "", "", "123")
    themes.write_card(os.path.join(bp, "themes", "z"), {"Name": "Zed", "Version": "", "Author": "", "Description": "",
                                                       "GameVersion": "123"})
    check(open(os.path.join(bc, "themes/z/theme.ini"), "rb").read() == open(os.path.join(bp, "themes/z/theme.ini"), "rb").read(),
          "a card's emptied keys removed, byte for byte")

    for rel in ("system/title/logo/logo.str.json.bak1",):
        rc, _ = c(tool, "restore", curc, rel)
        # the python page's restore, as its handler does it
        src = os.path.join(curp, rel)
        dst = src[:src.rfind(".bak")]
        data = open(src, "rb").read()
        import clipedit  # noqa: E402  (textures.rotate)
        clipedit.rotate_backups(dst)
        open(dst, "wb").write(data)
    check(tree(curc) == tree(curp), "a backup restored the same")
    for rel in ("system/deep/er/only.bin", "system/title/logo/logo.str.json", "theme.ini", "../x"):
        rc, _ = c(tool, "remove", curc, rel)
        err = themes.remove(st, rel)
        check((rc == 0) == (err == ""), "remove %s%s" % (rel, " refused by both" if err else ""))
    check(tree(curc) == tree(curp), "removes leave the same theme (empty folders gone)",
          "%r / %r" % (sorted(tree(curc)), sorted(tree(curp))))

    zc = os.path.join(scratch, "c.zip")
    c(tool, "export", curc, zc)
    data, top = themes.export_zip(st)
    zp = os.path.join(scratch, "py.zip")
    open(zp, "wb").write(data)
    a = {n: zipfile.ZipFile(zc).read(n) for n in zipfile.ZipFile(zc).namelist()}
    b = {n: zipfile.ZipFile(zp).read(n) for n in zipfile.ZipFile(zp).namelist()}
    check(a == b, "the theme exported with the same files (no backups, no scratch)", "%r / %r" % (sorted(a), sorted(b)))

    # each side imports the OTHER's zip (C reads Python's deflated one)
    rc, out = c(tool, "import", curc, zp)
    check(rc != 0 and "already exists" in out, "import onto an existing folder refused", out)
    rc, out = c(tool, "import", curc, zp, "replace")
    check(rc != 0 and "being edited" in out, "import over the theme being edited refused", out)
    os.rename(zp, os.path.join(scratch, "fresh.zip"))
    zp = os.path.join(scratch, "fresh.zip")
    z2 = zipfile.ZipFile(io.BytesIO(open(zp, "rb").read()))
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as zz:
        for n in z2.namelist():
            zz.writestr(n.replace("cur/", "fresh/", 1), z2.read(n))
    open(zp, "wb").write(buf.getvalue())
    rc, out = c(tool, "import", curc, zp)
    res, err = themes.import_zip(st, open(zc, "rb").read().replace(b"cur/", b"fresh/") if False else buf.getvalue(), "fresh.zip")
    check(rc == 0 and not err and tree(os.path.join(bc, "themes/fresh")) == tree(os.path.join(bp, "themes/fresh")),
          "a deflated theme zip imported the same", out + str(err))

    rc, out = c(tool, "new", curc, "My Theme!", root, exe)
    os.environ["USER"] = os.environ.get("USER", "")
    d = os.path.join(themes.themes_dir(st), "My Theme_")
    os.makedirs(d)
    gv = themes.game_version(st) if os.environ.get("EZ2_ROOT") and exe else 0
    themes.write_card(d, {"Name": "My Theme_", "Version": "0.1", "Author": os.environ.get("USER", ""),
                          "Description": "", "GameVersion": str(gv or "")})
    check(rc == 0 and open(os.path.join(bc, "themes/My Theme_/theme.ini"), "rb").read() ==
          open(os.path.join(d, "theme.ini"), "rb").read(), "a new theme's card the same (GameVersion %s)" % gv, out)

    # only the C side: the play list, rename
    rc, _ = c(tool, "play", curc, "fresh", "cur", "z")
    rc, out = c(tool, "playlist", curc)
    s = open(os.path.join(bc, "settings.ini")).read()
    check(out.strip() == "fresh,cur,z" and "Themes      = fresh,cur,z" in s and "Volume = 80" in s and "Wide = 0" in s,
          "the play list written with commas, read back, the rest kept", s)
    open(os.path.join(bc, "settings.ini"), "a").write("Themes = stale\n")
    c(tool, "play", curc, "cur")
    s = open(os.path.join(bc, "settings.ini")).read()
    check(s.count("Themes") == 1 and c(tool, "playlist", curc)[1].strip() == "cur",
          "a second Themes line (the one the game would read) dropped", s)
    c(tool, "play", curc, "fresh", "cur")
    rc, out = c(tool, "rename", os.path.join(bc, "themes", "fresh"), "renamed")
    check(rc == 0 and os.path.isdir(os.path.join(bc, "themes", "renamed")) and
          c(tool, "playlist", curc)[1].strip() == "renamed,cur", "rename: the folder and the play list", out)
    rc, out = c(tool, "rename", os.path.join(bc, "themes", "renamed"), "Z")
    check(rc != 0, "rename onto another theme's name (any case) refused", out)
    print("FAILED" if FAILED else "PASSED")
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
