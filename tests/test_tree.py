#!/usr/bin/env python3
"""test_tree.py - the editor's game tree (tools/ez2edit/core/tree.c).

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_tree.py TEST_TREE SCREENS SCRATCH

Until the browser editor was retired (EZ2EDIT-ROADMAP.md step 9) this held
core/tree.c against tools/gametree.py node for node. The tree is the
user's game, which nothing may commit, so there is no golden: it is held
to what a tree of the game must be, on the real game (EZ2_ROOT) -
  * the screens in play order, one per manifest (flow.ini aside) and play,
    then the songs and the unreferenced clips;
  * every node's path a real file of the game (any case, .bmp as .abm);
  * a numbered run's frames consecutive, of one folder and one extension;
  * with a scratch theme, the `theme` badges exactly the files the theme
    stands in for (.json, .dds for .abm, .mp4 for .spv) - a run's when any
    of its frames is;
  * a recorded run (EZ2_TRACE_SCENES) adds, per screen, the clips it opened
    that the screen's nodes do not already hold;
  * a reset deletes a row's theme files and their backups, nothing else,
    and the badges follow.
Skips (77) without the game.
"""
import json, os, re, shutil, subprocess, sys

FAILED = []
ORDER = ["warning", "warningshort", "title", "modeselect", "modeintro", "select", "play", "result",
         "totalresult", "ranking", "gameover", "ending", "interlude", "tutorial", "testmenu"]
RUN = re.compile(r"^(.*?)(\d{2,5})(\.[a-z0-9]+)$", re.I)


def check(ok, what, detail=""):
    print(("ok:   " if ok else "FAIL: ") + what + ((" - " + detail) if detail and not ok else ""))
    if not ok:
        FAILED.append(what)


def norm(p):
    r = p.replace("\\", "/").lower().strip("/")
    if r.endswith(".bmp"):
        r = r[:-4] + ".abm"
    elif r.endswith(".wav"):
        r = r[:-4] + ".ssf"
    return r


def walk(n):
    for c in n.get("children", ()):
        yield c
        yield from walk(c)


def build(tool, screens, out, theme="", trace="", reset=()):
    args = [tool, screens, out] + ([theme] if theme or trace or reset else []) + ([trace] if trace or reset else []) + list(reset)
    r = subprocess.run(args, capture_output=True, text=True)
    sys.stdout.write(r.stdout)
    return json.load(open(out)) if r.returncode == 0 else None


def main():
    tool, screens, scratch = sys.argv[1:4]
    root = os.environ.get("EZ2_ROOT", "")
    if not root or not os.path.isdir(os.path.join(root, "system")):
        print("SKIP: no game in EZ2_ROOT")
        return 77
    shutil.rmtree(scratch, ignore_errors=True)
    os.makedirs(scratch)
    files = {}
    for dp, dn, fn in os.walk(os.path.join(root, "system")):
        for f in fn:
            rel = os.path.relpath(os.path.join(dp, f), root)
            files[norm(rel)] = rel
    t = build(tool, screens, os.path.join(scratch, "plain.json"))

    names = [n.get("screen") for n in t["children"] if n["kind"] == "screen"]
    ini = sorted(f[:-4] for f in os.listdir(screens) if f.endswith(".ini") and f != "flow.ini")
    want = [s for s in ORDER if s == "play" or s in ini] + [s for s in ini if s not in ORDER]
    check(names == want, "the screens in play order, one per manifest (%d)" % len(want), "%r / %r" % (names, want))
    tail = [n["name"].split("  ")[0] for n in t["children"][len(names):]]
    check(tail == ["songs", "unreferenced clips"], "then the songs and the unreferenced clips", repr(tail))

    bad = [n["path"] for n in walk(t) if n.get("path") and not n["path"].startswith("bg/") and norm(n["path"]) not in files]
    check(not bad, "every node's path a file of the game (%d nodes)" % sum(1 for _ in walk(t)), repr(bad[:5]))
    songs = t["children"][-2]
    bad = [n["path"] for n in songs["children"] if n.get("path") and not os.path.exists(os.path.join(root, n["path"]))]
    check(not bad, "every song background a file (%d songs)" % len(songs["children"]), repr(bad[:5]))

    bad = []
    runs = [n for n in walk(t) if n.get("run")]
    for n in runs:
        ms = [RUN.match(os.path.basename(p)) for p in n["run"]]
        keys = {(os.path.dirname(p), m.group(1).lower(), m.group(3).lower()) for p, m in zip(n["run"], ms) if m}
        nums = [int(m.group(2)) for m in ms if m]
        if len(keys) != 1 or len(nums) != len(n["run"]) or len(n["run"]) < 4 or n["path"] != n["run"][0]:
            bad.append(n["name"])
    check(not bad and runs, "every numbered run one folder, one name, 4 frames or more (%d runs)" % len(runs), repr(bad[:5]))

    # a scratch theme: each spelling the badge knows
    theme = os.path.join(scratch, "theme")
    picks = sorted(f for f in files if f.endswith(".str"))[:3] + sorted(f for f in files if f.endswith(".abm"))[::97][:6] + \
        sorted(f for f in files if f.endswith(".spv"))[:1]
    for f in picks:
        dst = os.path.join(theme, files[f])
        dst = dst + ".json" if f.endswith(".str") else dst[:-4] + (".dds" if f.endswith(".abm") else ".mp4" if f.endswith(".spv") else dst[-4:])
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        open(dst, "w").close()
    open(dst + ".bak1", "w").close()
    open(os.path.join(theme, "notes.txt"), "w").close()
    t = build(tool, screens, os.path.join(scratch, "theme.json"), theme)
    stands = set(picks)

    def badges_ok(tree, stands):
        wrong = []
        for n in walk(tree):
            if n.get("run"):
                want = any(norm(p) in stands for p in n["run"])
            elif n.get("path"):
                want = norm(n["path"]) in stands
            else:
                continue
            if bool(n.get("theme")) != want:
                wrong.append(n["name"])
        return wrong
    wrong = badges_ok(t, stands)
    check(not wrong, "the theme badges exactly the files the theme stands in for", repr(wrong[:5]))

    # a recorded run
    trace = os.path.join(scratch, "run.jsonl")
    clips = sorted(f for f in files if f.endswith(".str"))
    events = [("title", clips[0]), ("title", clips[-1]), ("title", clips[-1]), ("select", clips[len(clips) // 2]),
              ("select", "system/nowhere.str")]
    with open(trace, "w") as f:
        for scr, p in events:
            f.write(json.dumps({"ev": "clip_open", "screen": scr, "path": files.get(p, p).replace("/", "\\")}) + "\n")
        f.write(json.dumps({"ev": "note", "screen": "result", "path": clips[1]}) + "\n")
        f.write("not json\n")
    t = build(tool, screens, os.path.join(scratch, "trace.json"), "", trace)
    for scr in ("title", "select"):
        node = next(n for n in t["children"] if n.get("screen") == scr)
        own = [k for k in node["children"] if not k["name"].startswith("recorded run")]
        have = {k.get("path") for k in own} | {c.get("path") for k in own for c in k.get("children", [])}
        want = []
        for s, p in events:
            if s == scr and p in files and p not in have and p not in want:
                want.append(p)
        grp = [k for k in node["children"] if k["name"].startswith("recorded run")]
        got = [c["path"] for c in grp[0]["children"]] if grp else []
        check(got == want, "a recorded run adds %d clip%s to %s" % (len(want), "" if len(want) == 1 else "s", scr),
              "%r / %r" % (got, want))

    # reset: three rows' theme files and their backups gone, nothing else
    before = set()
    for dp, dn, fn in os.walk(theme):
        before |= {os.path.relpath(os.path.join(dp, f), theme) for f in fn}
    reset = [picks[0], picks[3], picks[-1]]
    t = build(tool, screens, os.path.join(scratch, "reset.json"), theme, "", reset)
    after = set()
    for dp, dn, fn in os.walk(theme):
        after |= {os.path.relpath(os.path.join(dp, f), theme) for f in fn}
    gone = before - after
    wantgone = {r for r in before if any(r.lower().startswith(os.path.splitext(files[x])[0].lower() + ".") for x in reset)}
    check(gone == wantgone and len(gone) == 4, "a reset deletes the rows' theme files and backups, nothing else",
          "%r / %r" % (sorted(gone), sorted(wantgone)))
    wrong = badges_ok(t, stands - set(reset))
    check(not wrong, "...and the badges follow", repr(wrong[:5]))
    print("FAILED" if FAILED else "PASSED")
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
