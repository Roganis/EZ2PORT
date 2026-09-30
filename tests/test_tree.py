#!/usr/bin/env python3
"""test_tree.py - core/tree.c against tools/gametree.py, node for node.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_tree.py TEST_TREE EZ2ASSET SCREENS SCRATCH

The editor's Tree panel (EZ2EDIT-ROADMAP.md step 5) is gametree.py's rules
in C. Both build the tree of the game in EZ2_ROOT - once with no theme and
once against a scratch theme holding a few copies, so the badges are
tested too - and the two must be the same tree: every node's name, kind,
origin, path, badges, role, pattern, run and children, in the same order.
Skips (77) without the game. The trees list the user's game data: they
stay in SCRATCH (the build folder).
"""
import json, os, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "tools"))
import gametree  # noqa: E402

KEYS = ("name", "kind", "from", "path", "theme", "missing", "role", "pattern", "clip", "screen",
        "run", "count")


def first_diff(a, b, where="root"):
    for k in KEYS if where != "root" else ():    # the root's keys are the run's arguments
        va, vb = a.get(k), b.get(k)
        if k == "missing":
            va, vb = bool(va), bool(vb)
        if va != vb:
            return "%s: %s is %r in C, %r in Python" % (where, k, va, vb)
    ca, cb = a.get("children"), b.get("children")
    if (ca is None) != (cb is None):
        return "%s: children %s in C, %s in Python" % (where, ca is not None, cb is not None)
    for i, (x, y) in enumerate(zip(ca or [], cb or [])):
        d = first_diff(x, y, "%s/%s" % (where, y.get("name", i)))
        if d:
            return d
    if len(ca or []) != len(cb or []):
        return "%s: %d children in C, %d in Python" % (where, len(ca or []), len(cb or []))
    return None


def count(n):
    return 1 + sum(count(c) for c in n.get("children", ()))


def run(test_tree, asset, screens, scratch, theme, tag, trace=None, reset=()):
    out = os.path.join(scratch, "tree-c-%s.json" % tag)
    args = [test_tree, screens, out] + ([theme or ""] if theme or trace or reset else []) \
        + ([trace or ""] if trace or reset else []) + list(reset)
    r = subprocess.run(args, capture_output=True, text=True)
    sys.stdout.write(r.stdout)
    if r.returncode:
        print("FAIL: test_tree exited %d: %s" % (r.returncode, r.stderr.strip()))
        return False
    c = json.load(open(out))
    p = gametree.Builder(os.environ["EZ2_ROOT"], theme, screens, asset).build(trace)
    json.dump(p, open(os.path.join(scratch, "tree-py-%s.json" % tag), "w"), indent=1)
    d = first_diff(c, p)
    if d:
        print("FAIL (%s): %s" % (tag, d))
        return False
    badges = sum(1 for _ in walk(p) if _.get("theme"))
    print("%s: the same tree, %d nodes, %d theme badges" % (tag, count(p) - 1, badges))
    return True


def walk_files(d):
    for dp, dn, fn in os.walk(d):
        for f in fn:
            yield os.path.relpath(os.path.join(dp, f), d)


def walk(n):
    for c in n.get("children", ()):
        yield c
        yield from walk(c)


def main():
    test_tree, asset, screens, scratch = sys.argv[1:5]
    root = os.environ.get("EZ2_ROOT")
    if not root or not os.path.isdir(os.path.join(root, "system")):
        print("SKIP: no game in EZ2_ROOT")
        return 77
    shutil.rmtree(scratch, ignore_errors=True)
    os.makedirs(scratch)
    ok = run(test_tree, asset, screens, scratch, None, "plain")
    # a scratch theme: a clip's JSON, a texture as .dds, a movie as .mp4,
    # one frame of a numbered run - each form theme_file_set knows
    p = gametree.Builder(root, None, screens, asset)
    files = sorted(p.tree.files)
    pick = [f for f in files if f.endswith(".str")][:3] + [f for f in files if f.endswith(".abm")][::97][:6] \
        + [f for f in files if f.endswith(".spv")][:1]
    theme = os.path.join(scratch, "theme")
    for f in pick:
        dst = os.path.join(theme, p.tree.files[f])
        if f.endswith(".str"):
            dst += ".json"
        elif f.endswith(".abm"):
            dst = dst[:-4] + ".dds"
        elif f.endswith(".spv"):
            dst = dst[:-4] + ".mp4"
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        open(dst, "w").close()
    open(dst + ".bak1", "w").close()                  # reset takes a copy's backups too
    open(os.path.join(theme, "notes.txt"), "w").close()
    ok = run(test_tree, asset, screens, scratch, theme, "theme") and ok
    # a recorded run (EZ2_TRACE_SCENES): clips opened on two screens, one
    # the manifest already names, one twice, one not in the tree, a sound
    trace = os.path.join(scratch, "run.jsonl")
    clips = [f for f in files if f.endswith(".str")]
    with open(trace, "w") as f:
        for scr, ev, path in (("title", "clip_open", clips[0]), ("title", "clip_open", clips[-1]),
                              ("title", "clip_open", clips[-1]), ("select", "clip_open", clips[len(clips) // 2]),
                              ("select", "clip_open", "system/nowhere.str"), ("result", "note", clips[1]),
                              ("select", "sound_play", [x for x in files if x.endswith(".ssf")][0])):
            f.write(json.dumps({"ev": ev, "screen": scr, "path": p.tree.files.get(path, path).replace("/", "\\")}) + "\n")
        f.write("not json\n")
    ok = run(test_tree, asset, screens, scratch, None, "trace", trace) and ok
    # Q7: three rows reset - their theme files and backups gone, nothing
    # else, and the badges the same as a tree built on what is left
    before = set(walk_files(theme))
    reset = [pick[0], pick[3], pick[-1]]
    ok = run(test_tree, asset, screens, scratch, theme, "reset", None, reset) and ok
    gone = before - set(walk_files(theme))
    want = {r for r in before if any(r.lower().startswith(os.path.splitext(p.tree.files[x])[0].lower() + ".")
                                     for x in reset)}
    if gone != want or len(gone) != 4:
        print("FAIL (reset): deleted %s, wanted %s" % (sorted(gone), sorted(want)))
        ok = False
    print("PASSED" if ok else "FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
