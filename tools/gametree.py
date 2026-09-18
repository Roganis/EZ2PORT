#!/usr/bin/env python3
"""gametree.py - the game's structure as one tree, derived, never hand-kept.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tools/gametree.py --root "<game root>" [--theme DIR] [--trace run.jsonl] [--json out.json]

Screens in play order, then under each screen the ROLES its manifest
(`screens/<name>.ini`, MODDING.md 2.4) names - clip, texture, sound, movie -
resolved against the game tree, then under a clip its layers' textures
(`ez2asset stats`). Play is the odd one out: its art is the mode's skin
(.pvi) and the mode folder's clips, so each mode is a node. A scene trace
(EZ2_TRACE_SCENES, ez2/scenetrace.h) adds what a real run actually opened
per screen - the run-time paths a manifest only patterns - and every node
says where it came from. What nothing reaches lands under "unreferenced",
the song backgrounds under "songs", so the system screens are not swamped.
A node carries `theme: true` when the theme folder holds its own copy.

Node: {"name", "kind": screen|role|clip|texture|sound|movie|mode|group,
       "path": the game path when it is a file, "theme": bool, "from":
       manifest|trace|skin|folder, "children": [...], "count": N}

The picker of tools/clipedit.py draws it; `--json` writes it for anything
else. NOTHING THIS WRITES MAY BE COMMITTED: it lists the user's game data.
"""
import argparse, json, os, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "theme"))
import census  # noqa: E402  Tree, ini_sections, pattern_re, pvi_refs, norm

# the session's order (tools/ez2play/main.c); a manifest not listed here is
# appended after these
SCREEN_ORDER = ["warning", "warningshort", "title", "modeselect", "modeintro", "select",
                "play", "result", "totalresult", "ranking", "gameover", "ending",
                "interlude", "tutorial", "testmenu"]
SCREEN_LABEL = {"warning": "warning", "warningshort": "warning (short)", "title": "title (attract)",
                "modeselect": "mode select", "modeintro": "mode intro", "select": "song select",
                "play": "play", "result": "result", "totalresult": "total result",
                "ranking": "ranking / name entry", "gameover": "game over", "ending": "ending",
                "interlude": "interlude", "tutorial": "tutorial", "testmenu": "test menu"}
import re
RUN_RE = re.compile(r"^(.*?)(\d{2,5})(\.[a-z0-9]+)$", re.I)


def collapse_runs(nodes, min_run=4):
    """`title0000.abm .. title0149.abm` as ONE node: a numbered run of files is
    a flipbook (video shipped as textures), not 150 things to look at."""
    out, runs = [], {}
    for n in nodes:
        p = n.get("path")
        m = RUN_RE.match(os.path.basename(p)) if p else None
        key = (os.path.dirname(p), m.group(1).lower(), m.group(3).lower()) if m else None
        if key:
            runs.setdefault(key, []).append(n)
        out.append((key, n))
    result, done = [], set()
    for key, n in out:
        if key and len(runs[key]) >= min_run:
            if key in done:
                continue
            done.add(key)
            r = runs[key]
            first = dict(r[0])
            first["name"] = "%s%s .. %s  (%d frames)" % (key[1], RUN_RE.match(os.path.basename(r[0]["path"])).group(2), os.path.basename(r[-1]["path"]), len(r))
            first["run"] = [x["path"] for x in r]
            first["theme"] = any(x.get("theme") for x in r)
            result.append(first)
        else:
            result.append(n)
    return result


KIND_OF_EXT = {".str": "clip", ".scr": "clip", ".abm": "texture", ".bmp": "texture", ".dds": "texture",
               ".ssf": "sound", ".wav": "sound", ".spv": "movie", ".mp4": "movie"}


def find_tool(name):
    port = os.path.dirname(HERE)
    for d in ("build", "build-check", "."):
        p = os.path.join(port, d, name)
        if os.path.exists(p):
            return p
    return name


def theme_file_set(theme):
    """Every game path a theme stands in for, norm()ed - the `theme` badge's
    truth. Cheap (a theme is small), so it can be re-walked to re-badge a
    built tree instead of building one again (rebadge)."""
    out = set()
    if theme and os.path.isdir(theme):
        for dp, dn, fn in os.walk(theme):
            for f in fn:
                rel = os.path.relpath(os.path.join(dp, f), theme).replace(os.sep, "/").lower()
                if rel.endswith(".json"):
                    rel = rel[:-5]
                if rel.endswith(".dds"):
                    rel = rel[:-4] + ".abm"
                if rel.endswith(".mp4"):
                    rel = rel[:-4] + ".spv"         # a movie's replacement (ezPathHdVideo)
                out.add(census.norm(rel))
    return out


def rebadge(tree, theme_files):
    """Set `theme` on every node of a BUILT tree against a new theme file
    set, in place. A write only ever changes which files the theme carries -
    not what the game reaches - so this is what an import, a save or a reset
    needs; a rebuild (one second, 2.2 MB) is for a changed manifest."""
    n = 0

    def walk(node):
        nonlocal n
        p = node.get("path")
        if p:
            was = node.get("theme")
            node["theme"] = census.norm(p) in theme_files
            if node["theme"] != was:
                n += 1
        run = node.get("run")
        if run:
            node["theme"] = any(census.norm(r) in theme_files for r in run)
        for c in node.get("children", ()):
            walk(c)

    for c in tree.get("children", ()):
        walk(c)
    return n


class Builder:
    def __init__(self, root, theme=None, screens=None, asset=None):
        self.root = root
        self.theme = theme
        self.screens = screens or os.path.join(os.path.dirname(HERE), "screens")
        self.asset = asset or find_tool("ez2asset")
        self.tree = census.Tree(root)
        self.reached = set()          # norm rels any screen reaches
        self.theme_files = theme_file_set(theme)
        self._clip_tex = None

    # ---- helpers -----------------------------------------------------------

    def node(self, name, kind, path=None, src="manifest", children=None, **more):
        n = {"name": name, "kind": kind, "from": src}
        if path:
            n["path"] = path
            n["theme"] = census.norm(path) in self.theme_files
        if children is not None:
            n["children"] = children
            n["count"] = len(children)
        n.update(more)
        return n

    def resolve(self, pat):
        """A manifest path or pattern -> the game files it names (norm rels)."""
        p = census.norm(pat)
        if "%" in p:
            rx = census.pattern_re(p)
            return [n for n in self.tree.files if rx.match(n)]
        return [p] if p in self.tree.files else []

    def clip_textures(self, rels):
        """clip norm rel -> [(layer, texture norm rel or leaf)], one ez2asset run."""
        if self._clip_tex is None:
            self._clip_tex = {}
        want = [r for r in rels if r not in self._clip_tex and r in self.tree.files]
        if want:
            import tempfile
            fd, lst = tempfile.mkstemp(suffix=".lst")
            with os.fdopen(fd, "w") as f:
                for r in want:
                    f.write(os.path.join(self.root, self.tree.files[r]) + "\n")
                    self._clip_tex[r] = []
            out = subprocess.run([self.asset, "stats", "@" + lst], capture_output=True, text=True).stdout
            os.unlink(lst)
            for line in out.splitlines():
                c = line.split("\t")
                if c[0] != "str" or not c[5]:
                    continue
                rel = census.norm(os.path.relpath(c[1], self.root))
                hit = self.tree.resolve(os.path.dirname(rel), c[5])
                self._clip_tex.setdefault(rel, []).append((int(c[4]), hit or c[5]))
        return {r: self._clip_tex.get(r, []) for r in rels}

    def file_node(self, rel, src="manifest", with_textures=True):
        """A clip with its textures, or a plain file node."""
        ext = os.path.splitext(rel)[1]
        kind = KIND_OF_EXT.get(ext, "file")
        self.reached.add(rel)
        if kind == "clip" and with_textures and rel.endswith(".str"):
            texs = self.clip_textures([rel])[rel]
            kids = []
            seen = set()
            for layer, t in texs:
                if t in seen:
                    continue
                seen.add(t)
                if t in self.tree.files:
                    self.reached.add(t)
                kids.append(self.node("L%d  %s" % (layer, os.path.basename(t)), "texture",
                                      t if t in self.tree.files else None, "clip", clip=rel))
            return self.node(os.path.basename(rel), kind, rel, src, collapse_runs(kids))
        return self.node(os.path.basename(rel), kind, rel, src)

    # ---- the screens ---------------------------------------------------------

    def screen(self, name):
        path = os.path.join(self.screens, name + ".ini")
        secs = census.ini_sections(path) if os.path.exists(path) else {}
        roles = []
        for sec, kv in secs.items():
            kind, _, role = sec.partition(".")
            if kind not in ("clip", "texture", "sound", "movie"):
                continue
            pat = kv.get("path")
            if not pat and "." in role:
                parent, _, leaf = role.rpartition(".")
                pp = secs.get(kind + "." + parent, {}).get("path", "")
                if "%s" in pp:
                    pat = pp.replace("%s", leaf)
            if not pat and ("/" in role or "\\" in role or "." in role):
                pat = role
            if not pat:
                continue
            hits = self.resolve(pat)
            label = role if not ("/" in role or "\\" in role) else os.path.basename(role.replace("\\", "/"))
            if len(hits) == 1:
                n = self.file_node(hits[0])
                n["name"] = "%s  (%s)" % (label, os.path.basename(hits[0]))
                n["role"] = role
                roles.append(n)
            elif hits:
                kids = collapse_runs([self.file_node(h, with_textures=False) for h in sorted(hits)[:400]])
                roles.append(self.node("%s  (%d files: %s)" % (label, len(hits), os.path.basename(pat.replace("\\", "/"))),
                                       "role", None, "manifest", kids, role=role, pattern=pat))
            else:
                roles.append(self.node("%s  (%s - not in the tree)" % (label, pat.replace("\\", "/")), "role", None, "manifest", [], role=role, missing=True))
        return roles

    def play(self):
        """A node per mode: the skin's textures and the mode folder's clips."""
        modes = {}
        for n in self.tree.files:
            if n.endswith(".pvi") and n.count("/") >= 2:
                modes.setdefault(n.split("/")[1], []).append(n)
        out = []
        for mode in sorted(modes):
            skin_tex = set()
            for pvi in modes[mode]:
                base = os.path.dirname(pvi)
                for k, v in census.pvi_refs(os.path.join(self.root, self.tree.files[pvi])):
                    if v.lower().endswith(".bmp"):
                        hit = self.tree.resolve(base, v)
                        hits = [hit] if hit else []
                    else:
                        hits = self.tree.series(base, v)
                    skin_tex.update(h for h in hits if h)
            clips = sorted(n for n in self.tree.files if n.startswith("system/%s/" % mode) and n.endswith(".str"))
            for n in list(skin_tex) + clips:
                self.reached.add(n)
            kids = [self.node("skin  (%d textures from %d .pvi)" % (len(skin_tex), len(modes[mode])), "group", None, "skin",
                              collapse_runs([self.node(os.path.basename(t), "texture", t, "skin") for t in sorted(skin_tex)[:600]])),
                    self.node("clips  (%d)" % len(clips), "group", None, "folder",
                              [self.file_node(c, "folder", with_textures=False) for c in clips[:400]])]
            out.append(self.node(mode, "mode", None, "folder", kids))
        return out

    def trace_layer(self, trace_path):
        """screen name -> ordered unique clip/sound/movie paths a run opened."""
        per = {}
        try:
            with open(trace_path, encoding="utf-8", errors="replace") as f:
                for line in f:
                    try:
                        ev = json.loads(line)
                    except ValueError:
                        continue
                    if ev.get("ev") in ("clip_open", "sound_play", "video_open") and ev.get("path"):
                        lst = per.setdefault(ev.get("screen", "?"), [])
                        p = census.norm(ev["path"])
                        if p not in lst:
                            lst.append(p)
        except OSError:
            pass
        return per

    def build(self, trace=None):
        per_trace = self.trace_layer(trace) if trace else {}
        names = [s for s in SCREEN_ORDER if s == "play" or os.path.exists(os.path.join(self.screens, s + ".ini"))]
        for f in sorted(os.listdir(self.screens)) if os.path.isdir(self.screens) else []:
            s = f[:-4]
            if f.endswith(".ini") and s not in names and s != "flow":
                names.append(s)
        screens = []
        for s in names:
            if s == "play":
                kids = self.play()
                src = "skin"
            else:
                kids = self.screen(s)
                src = "manifest"
            if s in per_trace:
                have = {k.get("path") for k in kids} | {c.get("path") for k in kids for c in k.get("children", [])}
                extra = [self.file_node(p, "trace") for p in per_trace[s] if p in self.tree.files and p not in have]
                if extra:
                    kids.append(self.node("recorded run  (%d more)" % len(extra), "group", None, "trace", extra))
            screens.append(self.node(SCREEN_LABEL.get(s, s), "screen", None, src, kids, screen=s))
        # songs: the backgrounds under bg/, one scene folder each
        bg = os.path.join(self.root, "bg")
        songs = []
        if os.path.isdir(bg):
            for d in sorted(os.listdir(bg)):
                dd = os.path.join(bg, d)
                if os.path.isdir(dd):
                    scr = next((f for f in os.listdir(dd) if f.lower().endswith(".scr")), None)
                    songs.append(self.node(d, "clip" if scr else "group", ("bg/%s/%s" % (d, scr)) if scr else None, "folder"))
        # unreferenced: system clips nothing above reached, by folder
        left = {}
        for n in self.tree.files:
            if n.endswith(".str") and n not in self.reached:
                left.setdefault(n.split("/")[1] if n.count("/") > 1 else "(root)", []).append(n)
        unref = [self.node("%s  (%d)" % (k, len(v)), "group", None, "folder",
                           [self.file_node(c, "folder", with_textures=False) for c in sorted(v)[:400]])
                 for k, v in sorted(left.items(), key=lambda kv: -len(kv[1]))]
        return {"root": self.root, "theme": self.theme, "trace": trace,
                "children": screens +
                            [self.node("songs  (%d backgrounds)" % len(songs), "group", None, "folder", songs),
                             self.node("unreferenced clips  (%d)" % sum(len(v) for v in left.values()), "group", None, "folder", unref)]}


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--root", required=True)
    ap.add_argument("--theme", default=None)
    ap.add_argument("--screens", default=None)
    ap.add_argument("--trace", default=None)
    ap.add_argument("--json", default=None)
    a = ap.parse_args()
    t = Builder(a.root, a.theme, a.screens).build(a.trace)
    if a.json:
        json.dump(t, open(a.json, "w"), indent=1)
    def walk(n, d=0):
        print("  " * d + ("%s [%s%s]" % (n["name"], n["kind"], ", theme" if n.get("theme") else "")))
        for c in n.get("children", [])[:8 if d else 99]:
            walk(c, d + 1)
        if len(n.get("children", [])) > 8 and d:
            print("  " * (d + 1) + "... %d more" % (len(n["children"]) - 8))
    for s in t["children"]:
        walk(s)


if __name__ == "__main__":
    main()
