"""The screen composer (EDITOR-ROADMAP.md step 1): a screen's layout edited
on the port's own picture of it.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.

The picture is an `ez2play --start NAME --shot --shot-draws` run
(theme/review.py's recipe), and the draw list that comes with it is where
the hit boxes come from: every textured quad of the shot frame, with its
texture's game path and the clip that drew it, so a role's box is exactly
where the port put it. A drag writes the role's `x = / y =` into the THEME's
copy of the manifest (merged, never overwritten; art keys only - decision
1): an offset for a clip role and for the four C screens' path-keyed roles,
the absolute position for a named texture role on the title and mode
select (screen_texture_xy - its default is the code's, which the draw list
shows). Routes:

    GET  /screens                       the screens, with their manifests
    GET  /screen?screen=NAME            the composer page
    GET  /screen/roles?screen=NAME      the roles, the default and the theme's values merged
    GET  /screen/shot?screen=NAME&theme=0|1[&refresh=1][&wide=1][&fmt=jpeg]
                                        the picture: PNG, or JPEG to compare
    GET  /screen/boxes?screen=NAME&theme=0|1              the roles' drawn quads
    GET  /screen/files?kind=K&q=TEXT    game paths to pick from
    GET  /screen/of?path=GAME           the screens whose tree reaches that file
    POST /screen/save?screen=NAME       {section: {path, x, y}} into the theme's copy
    POST /screen/reset?screen=NAME      {"section": S} - the theme's section removed
    POST /screen/launch?screen=NAME     ez2play in a window on that screen, with the theme
    GET  /screen/launchlog              is it running, and its manifest reload lines
"""
import json
import os
import subprocess
import threading
import time

from . import common

import review  # noqa: E402  (tools/theme, on the path through common)

SCREENS_DIR = os.path.join(common.PORT_DIR, "screens")
KINDS = ("clip", "texture", "sound", "movie")
FILE_KINDS = {"clip": (".str",), "texture": (".abm", ".bmp"), "sound": (".ssf", ".wav"),
              "movie": (".spv",)}
LABEL = {"warning": "warning", "warningshort": "warning (short)", "title": "title",
         "mode": "mode select", "modeintro": "mode intro", "select": "song select",
         "play": "play", "result": "result", "interlude": "interlude", "gameover": "game over",
         "ending": "ending", "name": "ranking / name entry", "test": "test menu",
         "tutorial": "tutorial"}


def screen_list():
    """[{name, manifest, label}] - review.SCREENS in play order, then any
    other screens/*.ini (a custom screen from a flow file)."""
    out, seen = [], set()
    for name, row in review.SCREENS.items():
        if row[3]:
            out.append({"name": name, "manifest": row[3], "label": LABEL.get(name, name)})
            seen.add(row[3])
    for f in sorted(os.listdir(SCREENS_DIR)):
        if f.endswith(".ini") and f not in seen and f != "flow.ini":
            out.append({"name": f[:-4], "manifest": f, "label": f[:-4] + " (custom)"})
    return out


def manifest_of(name):
    for s in screen_list():
        if s["name"] == name:
            return s["manifest"]
    return None


def is_pathish(role):
    return "/" in role or "\\" in role


def polygon(xy):
    """Four corners in outline order (the draw sites hand them over as a
    strip or as P1..P4): sorted by angle around the centre."""
    import math
    pts = [(xy[i], xy[i + 1]) for i in range(0, 8, 2)]
    cx = sum(p[0] for p in pts) / 4
    cy = sum(p[1] for p in pts) / 4
    pts.sort(key=lambda p: math.atan2(p[1] - cy, p[0] - cx))
    return [v for p in pts for v in p]


class Composer:
    def __init__(self, state):
        self.state = state
        self.gen = 0                    # bumped on every theme write: shots go stale
        self.shots = {}                 # (name, themed) -> (gen, bmp, draws)
        self.locks = {}
        self.lock = threading.Lock()
        self.launched = None
        self.dir = os.path.join(state.scratch, "screens")
        os.makedirs(self.dir, exist_ok=True)

    # ---- the manifest ----------------------------------------------------------

    def theme_manifest(self, manifest):
        return os.path.join(self.state.theme, "screens", manifest)

    def roles(self, name):
        manifest = manifest_of(name)
        if not manifest:
            return None
        default = common.read_ini(os.path.join(SCREENS_DIR, manifest))
        theme = dict(common.read_ini(self.theme_manifest(manifest)))
        dsec = dict(default)
        phases = any(s.startswith("phase.") for s, _ in default)
        rows = []
        for sec, kv in default:
            kind, _, role = sec.partition(".")
            if kind not in KINDS:
                continue
            tkv = theme.get(sec, {})
            path = tkv.get("path") or kv.get("path")
            dpath = kv.get("path")
            inherited = False
            if not path and "." in role and not is_pathish(role):
                parent, _, leaf = role.rpartition(".")
                pk = dict(dsec.get(kind + "." + parent, {}))
                pk.update(theme.get(kind + "." + parent, {}))
                if "%s" in pk.get("path", ""):
                    path = pk["path"].replace("%s", leaf, 1)
                    inherited = True
            if not path and is_pathish(role):
                path = role
                inherited = True
            eff = dict(kv)
            eff.update(tkv)
            has_xy = "x" in eff or "y" in eff
            rows.append({
                "section": sec, "kind": kind, "role": role,
                "path": path or "", "default_path": dpath or "", "inherited": inherited,
                "pattern": "%" in (path or ""),
                "x": float(eff.get("x", 0) or 0), "y": float(eff.get("y", 0) or 0),
                "has_xy": has_xy,
                "anchor": eff.get("anchor", "").lower(),
                "default_x": kv.get("x"), "default_y": kv.get("y"),
                "theme_keys": sorted(tkv.keys()),
                # screen_texture_xy: a named texture role's x/y is where it is
                # drawn; everything else is an offset from where it is drawn
                "absolute": kind == "texture" and not is_pathish(role) and not phases,
                "movable": kind in ("clip", "texture"),
                "file": self.file_for(kind, path) if path and "%" not in path else None,
            })
        return {"name": name, "manifest": manifest, "phases": phases,
                "theme_file": self.theme_manifest(manifest),
                "theme_has": os.path.exists(self.theme_manifest(manifest)),
                "unknown_theme_sections": sorted(s for s in theme if s not in dsec and s != "screen"),
                "roles": rows}

    def file_for(self, kind, path):
        """The file a role's path resolves to (theme first), as a game path, or None."""
        st = self.state
        for base in (st.theme, st.root):
            f = common.texture_file(base, path) if kind == "texture" else common.resolve_ci(base, path)
            if not f and kind == "sound":
                b, e = os.path.splitext(path)
                f = common.resolve_ci(base, b + (".ssf" if e.lower() == ".wav" else ".wav"))
            if f:
                return os.path.relpath(f, base).replace(os.sep, "/")
        return None

    def save(self, name, changes):
        """changes: {section: {path?, x?, y?}}; only art keys are written."""
        manifest = manifest_of(name)
        if not manifest:
            return "no such screen"
        known = {r["section"]: r for r in self.roles(name)["roles"]}
        upd = {}
        for sec, kv in changes.items():
            if sec not in known:
                return "%s is not a role of %s (a theme may only re-point or move existing roles)" % (sec, manifest)
            out = {}
            for k, v in kv.items():
                if k not in ("path", "x", "y", "anchor"):
                    return "%s: only path, x, y and anchor are a theme's to set" % k
                if k == "anchor":
                    if not known[sec]["movable"]:
                        return "%s has no position" % sec
                    if v not in (None, "", "left", "center", "right", "cover"):
                        return "anchor %r: left, center, right or cover (WIDESCREEN.md section 4)" % v
                    out[k] = v or None
                    continue
                if k in ("x", "y"):
                    if not known[sec]["movable"]:
                        return "%s has no position" % sec
                    if v is not None and v != "":
                        try:
                            v = "%g" % round(float(v))
                        except ValueError:
                            return "%s = %r is not a number" % (k, v)
                    else:
                        v = None
                elif v is not None:
                    v = str(v).replace("/", "\\")
                out[k] = v
            upd[sec] = out
        path = self.theme_manifest(manifest)
        if not os.path.exists(path):
            header = ["; a theme's copy of screens/%s - art keys only (MODDING.md section 5)" % manifest,
                      "; written by the screen composer (tools/editor/screens.py)"]
            common.ini_merge(path, upd, header=header)
        else:
            common.ini_merge(path, upd)
        self.touch()
        return ""

    def reset(self, name, section):
        manifest = manifest_of(name)
        path = self.theme_manifest(manifest) if manifest else None
        if not path or not os.path.exists(path):
            return ""
        common.ini_merge(path, {section: None})
        # a copy with nothing left is removed: an empty theme is the original
        if not [s for s, _ in common.read_ini(path)]:
            os.unlink(path)
        self.touch()
        return ""

    def touch(self):
        self.gen += 1
        self.state._tree_dirty = True   # a manifest write re-badges (O2)

    # ---- the picture -------------------------------------------------------------

    def shot(self, name, themed, refresh=False, wide=False):
        """(bmp path, draws path, log) for the screen, shot once per theme
        generation. `wide`: at 16:9 (--wide 1), for the anchors - its draw
        list is in design space and does not match the picture."""
        key = (name, bool(themed), bool(wide))
        with self.lock:
            lk = self.locks.setdefault(key, threading.Lock())
        with lk:
            have = self.shots.get(key)
            if have and have[0] == self.gen and not refresh and os.path.exists(have[1]):
                return have[1], have[2], ""
            st = self.state
            bmp = os.path.join(self.dir, "%s-%d%s.bmp" % (name, int(bool(themed)), "-wide" if wide else ""))
            draws = bmp[:-4] + ".jsonl"
            for f in (bmp, draws):
                if os.path.exists(f):
                    os.unlink(f)
            gen = self.gen
            cmd = review.shot_cmd(common.find_tool("ez2play"), common.game_exe(st), st.root,
                                  [st.theme] if themed else [], name, bmp)
            cmd += ["--shot-draws", draws] + (["--wide", "1"] if wide else [])
            t0 = time.time()
            rc, out = common.run(cmd, 90, common.headless_env())
            if not os.path.exists(bmp):
                tail = "\n".join(out.splitlines()[-12:])
                return None, None, "no picture (%s after %.1f s)\n%s" % (
                    "timed out" if rc is None else "exit %s" % rc, time.time() - t0, tail)
            self.shots[key] = (gen, bmp, draws)
            return bmp, draws, ""

    def theme_stamp(self):
        """What a shot is OF: the whole theme (any art a screen draws can
        change its picture), so this is the key's source (O4). Cached for a
        second - a burst of shot requests must not walk the theme each time."""
        now = time.time()
        if getattr(self, "_stamp_at", 0) > now - 1.0:
            return self._stamp
        from . import cache
        self._stamp = cache.theme_stamp(self.state.theme)
        self._stamp_at = now
        return self._stamp

    def cached_picture(self, name, themed, wide, fmt):
        """The persistent cache's copy of a shot, or None (O4)."""
        from . import cache
        k = cache.key("shot", name, bool(themed), bool(wide), fmt,
                      self.theme_stamp() if themed else ())
        return k, cache.get("shots", k, "." + ("jpg" if fmt == "jpeg" else "png"))

    def picture(self, name, themed, refresh=False, wide=False, fmt="png"):
        """The shot as the PAGE takes it: PNG, or JPEG for the hold-to-
        compare view. A 640x480 shot is a 1.2 MB BMP (3 MB at 1024x768) and
        the composer asks for it again after every save; the BMP stays on
        disk - it is what the draw list was taken against - and this is a
        converted copy beside it, made once per theme generation (O3).
        Without Pillow the BMP is sent as before.
        Returns (bytes, content type, error)."""
        ckey, hit = self.cached_picture(name, themed, wide, fmt)
        if hit is not None and not refresh:
            return hit, ("image/jpeg" if fmt == "jpeg" else "image/png"), ""
        bmp, _, err = self.shot(name, themed, refresh, wide)
        if not bmp:
            return None, "", err
        try:
            from PIL import Image
        except ImportError:
            with open(bmp, "rb") as f:
                return f.read(), "image/bmp", ""
        out = "%s.%s" % (bmp[:-4], "jpg" if fmt == "jpeg" else "png")
        if refresh or not os.path.exists(out) or os.path.getmtime(out) < os.path.getmtime(bmp):
            im = Image.open(bmp)
            if fmt == "jpeg":
                im.convert("RGB").save(out, "JPEG", quality=90)
            else:
                im.convert("RGB").save(out, "PNG", optimize=False)
        with open(out, "rb") as f:
            data = f.read()
        from . import cache
        cache.put("shots", ckey, "." + ("jpg" if fmt == "jpeg" else "png"), data)
        return data, ("image/jpeg" if fmt == "jpeg" else "image/png"), ""

    def boxes(self, name, themed):
        """{section: {"quads": [[8 floats]...], "anchor": [x, y]}} from the draw list."""
        bmp, draws, err = self.shot(name, themed)
        if not bmp:
            return {"error": err}
        info = self.roles(name)
        st = self.state
        hd = os.path.join(common.PORT_DIR, "build", "hd")
        bases = [st.theme, st.root, hd]
        roles = [r for r in info["roles"] if r["movable"] and r["path"]]
        # exact paths win over patterns
        roles.sort(key=lambda r: r["pattern"])
        tests = [(r, common.matcher(r["path"])) for r in roles]
        out = {}
        try:
            lines = open(draws, encoding="utf-8").read().splitlines()
        except OSError:
            lines = []
        for line in lines:
            try:
                d = json.loads(line)
            except ValueError:
                continue
            clip = common.norm(d.get("clip") or "")
            tex = common.game_rel(d["tex"], bases)
            for r, ok in tests:
                hit = ok(clip) if r["kind"] == "clip" else (not clip and ok(tex))
                if hit:
                    b = out.setdefault(r["section"], {"quads": [], "tex": []})
                    b["quads"].append(polygon(d["xy"]))
                    if tex not in b["tex"]:
                        b["tex"].append(tex)
                    break
        for sec, b in out.items():
            xs = [q[i] for q in b["quads"] for i in (0, 2, 4, 6)]
            ys = [q[i] for q in b["quads"] for i in (1, 3, 5, 7)]
            # the quad emitter's one-pixel bias (gl_platform.c): a texture
            # the manifest puts at 0,100 is drawn from -1,99
            b["anchor"] = [round(min(xs) + 1), round(min(ys) + 1)]
        return out

    # ---- picking and launching ------------------------------------------------------

    def files(self, kind, q, limit=400):
        st = self.state
        if not hasattr(st, "_census_tree"):
            st._census_tree = common.census.Tree(st.root)
        exts = FILE_KINDS.get(kind, ())
        words = [w for w in q.lower().split() if w]
        out = []
        for n, real in st._census_tree.files.items():
            if exts and not n.endswith(exts):
                continue
            if all(w in n for w in words):
                out.append(real.replace(os.sep, "\\"))
                if len(out) >= limit:
                    break
        return sorted(out, key=str.lower)

    def launch(self, name):
        st = self.state
        if self.launched and self.launched.poll() is None:
            self.launched.terminate()
            try:
                self.launched.wait(timeout=3)
            except subprocess.TimeoutExpired:
                self.launched.kill()
        extra = list(review.SCREENS.get(name, (["--start", name], 0, None, None))[0])
        if "--frames" in extra:
            i = extra.index("--frames")
            del extra[i:i + 2]
        cmd = [common.find_tool("ez2play"), "--exe", common.game_exe(st), "--root", st.root,
               "--theme", st.theme, "--windowed"] + extra
        log = open(os.path.join(self.dir, "launch.log"), "w")
        self.launched = subprocess.Popen(cmd, stdout=log, stderr=subprocess.STDOUT,
                                         cwd=common.PORT_DIR)
        return " ".join(cmd)

    def close(self):
        if self.launched and self.launched.poll() is None:
            self.launched.terminate()


def screens_of(state, path):
    """The screens whose tree reaches `path` (a clip or texture game path):
    [{name, label}], so the clip editor can offer "launch here"."""
    want = common.norm(path)
    stem_to = {s["manifest"][:-4]: s for s in screen_list()}
    with state.lock:
        tree = state.game_tree()
    out = []

    def reaches(n):
        if n.get("path") and common.norm(n["path"]) == want:
            return True
        if any(common.norm(p) == want for p in n.get("run", [])):
            return True
        return any(reaches(c) for c in n.get("children", []))

    for n in tree.get("children", []):
        s = stem_to.get(n.get("screen") or "")
        if n.get("kind") == "screen" and s and reaches(n):
            out.append({"name": s["name"], "label": s["label"]})
    return out


def _composer(state):
    if getattr(state, "composer", None) is None:
        state.composer = Composer(state)
    return state.composer


def handle(h, state, method, u):
    p = u.path
    if not (p == "/screens" or p == "/screen" or p.startswith("/screen/")):
        return False
    c = _composer(state)
    q = common.query(h.path)
    name = q.get("screen", "")
    if method == "GET" and p == "/screens":
        rows = screen_list()
        for r in rows:
            r["theme_has"] = os.path.exists(c.theme_manifest(r["manifest"]))
            # what a shot of it costs, for the page's spinner (Q4): a
            # manifest or C screen is half a second, the title waits out its
            # coin intro, and select / play / result play a stage to get there
            r["estimate"] = (8 if r["name"] in ("select", "play", "result")
                             else 3 if r["name"] == "title" else 1)
        common.send_json(h, rows)
    elif method == "GET" and p == "/screen":
        common.send_page(h, "screen.html")
    elif method == "GET" and p == "/screen/roles":
        info = c.roles(name)
        if info is None:
            h.send(404, "no screen %r" % name)
        else:
            common.send_json(h, info)
    elif method == "GET" and p == "/screen/shot":
        themed, wide = q.get("theme", "1") != "0", q.get("wide") == "1"
        fmt = "jpeg" if q.get("fmt") == "jpeg" else "png"
        tag = '"shot-%s-%d-%d-%s-%d"' % (name, int(themed), int(wide), fmt, c.gen)
        if h.headers.get("If-None-Match") == tag and "refresh" not in q:
            h.send_response(304)
            h.send_header("ETag", tag)
            h.send_header("Cache-Control", "no-cache")
            h.end_headers()
            return True
        data, ctype, err = c.picture(name, themed, "refresh" in q, wide, fmt)
        if data is None:
            h.send(500, err)
        else:
            h.send(200, data, ctype, gz=(ctype == "image/bmp"),
                   headers=[("ETag", tag), ("Cache-Control", "no-cache")])
    elif method == "GET" and p == "/screen/boxes":
        common.send_json(h, c.boxes(name, q.get("theme", "1") != "0"))
    elif method == "GET" and p == "/screen/of":
        common.send_json(h, screens_of(state, q.get("path", "")))
    elif method == "GET" and p == "/screen/files":
        common.send_json(h, c.files(q.get("kind", ""), q.get("q", "")))
    elif method == "POST" and p == "/screen/save":
        err = c.save(name, h.body_json() or {})
        if err:
            h.send(400, err)
        else:
            common.send_json(h, c.roles(name))
    elif method == "POST" and p == "/screen/reset":
        c.reset(name, (h.body_json() or {}).get("section", ""))
        common.send_json(h, c.roles(name))
    elif method == "GET" and p == "/screen/launchlog":
        f = os.path.join(c.dir, "launch.log")
        alive = bool(c.launched and c.launched.poll() is None)
        try:
            lines = open(f, encoding="utf-8", errors="replace").read().splitlines()
        except OSError:
            lines = []
        common.send_json(h, {"running": alive,
                             "manifest": [l for l in lines if l.startswith(("manifest:", "theme:"))][-8:],
                             "tail": lines[-20:]})
    elif method == "POST" and p == "/screen/launch":
        h.send(200, "launched: " + c.launch(name))
    else:
        h.send(404, "not here")
    return True


