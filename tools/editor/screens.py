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

    def picture(self, name, themed, refresh=False, wide=False, fmt="png"):
        """The shot as the PAGE takes it: PNG, or JPEG for the hold-to-
        compare view. A 640x480 shot is a 1.2 MB BMP (3 MB at 1024x768) and
        the composer asks for it again after every save; the BMP stays on
        disk - it is what the draw list was taken against - and this is a
        converted copy beside it, made once per theme generation (O3).
        Without Pillow the BMP is sent as before.
        Returns (bytes, content type, error)."""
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
            return f.read(), ("image/jpeg" if fmt == "jpeg" else "image/png"), ""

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
        h.send(200, PAGE, "text/html; charset=utf-8")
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


PAGE = r"""<!doctype html>
<html><head><meta charset="utf-8"><title>screen composer</title>
<style>
 body{margin:0;font:13px system-ui,sans-serif;background:#1b1d22;color:#ddd;display:grid;grid-template-columns:auto 1fr;grid-template-rows:auto 1fr;height:100vh}
 #bar{grid-column:1/3;padding:6px 10px;background:#262a33;display:flex;gap:8px;align-items:center;flex-wrap:wrap}
 select,input{background:#111;color:#eee;border:1px solid #444;padding:3px 5px}
 button{background:#3a4152;color:#eee;border:1px solid #555;border-radius:3px;padding:3px 9px;cursor:pointer}
 button:hover{background:#4a5266}
 a{color:#9cf}
 #view{padding:8px;position:relative}
 #stack{position:relative;width:640px;height:480px;background:#000}
 #stack img,#stack canvas{position:absolute;left:0;top:0;width:640px;height:480px;image-rendering:pixelated}
 #msg{color:#9ab;padding:6px 0;white-space:pre-wrap;max-width:640px;font-size:12px}
 #side{overflow:auto;border-left:1px solid #333}
 table{border-collapse:collapse;width:100%}
 td,th{padding:3px 5px;border-bottom:1px solid #2a2f3a;text-align:left;white-space:nowrap}
 th{position:sticky;top:0;background:#262a33;font-weight:normal;color:#9ab}
 tr.sel{background:#2a3a55}
 tr:hover{background:#252c38}
 tr.drop{outline:2px dashed #fc6}
 td.path input{width:360px}
 td input.n{width:52px}
 .b{font-size:10px;padding:0 5px;border-radius:8px;background:#3a4152;color:#cde}
 .b.theme{background:#6a5a1a;color:#fe8}.b.nobox{background:#333;color:#888}
 .dim{color:#778}
 #pick{position:fixed;inset:10% 20%;background:#1f232b;border:1px solid #555;display:none;flex-direction:column;padding:8px;gap:6px;z-index:5}
 #pick ul{overflow:auto;margin:0;padding:0;list-style:none;flex:1}
 #pick li{padding:2px 4px;cursor:pointer;font-family:monospace}
 #pick li:hover{background:#2a3a55}
</style><script src="/ui.js"></script></head><body>
<div id="bar">
 <a href="/?pick=1">&larr; the game</a>
 <b>screen</b><select id="scr"></select>
 <label><input type="checkbox" id="themed" checked> with the theme</label>
 <button id="reshoot" title="shoot the screen again">reshoot</button>
 <button id="launch" title="run ez2play in a window on this screen with the theme; saves land in it live">launch here</button>
 <button id="compare" title="hold to see the original">hold: original</button>
 <label title="the original's picture below the theme's"><input type="checkbox" id="beside"> original below</label>
 <label title="shoot at 16:9 (ez2play --wide 1) to see the anchors"><input type="checkbox" id="wide"> wide</label>
 <span id="status" class="dim"></span>
</div>
<div id="view">
 <div id="stack"><img id="shot"><canvas id="ov" width="640" height="480"></canvas></div>
 <img id="orig" hidden style="width:640px;height:480px;margin-top:6px;image-rendering:pixelated;background:#000" title="the original, no theme">
 <div id="msg">Click a box to select its role, drag it to move it (arrows nudge 1 px, shift 10). A move is written into the theme's copy of the manifest and the screen is shot again. Drop a picture on a texture row to replace that file in the theme.</div>
</div>
<div id="side"><table><thead><tr><th>role</th><th>kind</th><th>path</th><th>x</th><th>y</th><th title="widescreen anchor (--wide): where the role sits when the canvas is wider than 640">anchor</th><th></th></tr></thead><tbody id="rows"></tbody></table>
<div id="foot" class="dim" style="padding:6px"></div></div>
<div id="pick"><div style="display:flex;gap:6px"><input id="pq" placeholder="filter" style="flex:1"><button onclick="closePick()">close</button></div><ul id="pl"></ul></div>
<script>
const $=id=>document.getElementById(id);
let screen=new URLSearchParams(location.search).get("screen")||"title";
let screens=[];
let info=null,boxes={},sel=null,drag=null,shotTok=0;
const ov=$("ov"),ctx=ov.getContext("2d");
function themed(){return $("themed").checked?1:0;}
function status(t){$("status").textContent=t;}
async function loadScreens(){
  const l=await (await fetch("/screens")).json();screens=l;
  $("scr").innerHTML="";l.forEach(s=>{const o=document.createElement("option");o.value=s.name;o.textContent=s.label+(s.theme_has?"  *":"");$("scr").appendChild(o);});
  $("scr").value=screen;}
$("scr").onchange=()=>{screen=$("scr").value;history.replaceState(null,"","/screen?screen="+screen);sel=null;load();};
$("themed").onchange=()=>shoot();
$("wide").onchange=()=>{const w=$("wide").checked;$("stack").style.width=(w?853:640)+"px";document.querySelectorAll("#stack img,#stack canvas").forEach(e=>e.style.width=(w?853:640)+"px");shoot();};
function wideQ(){return $("wide").checked?"&wide=1":"";}
$("reshoot").onclick=()=>shoot(true);
$("launch").onclick=async()=>{const r=await fetch("/screen/launch?screen="+screen,{method:"POST"});status(await r.text());};
$("beside").onchange=()=>{$("orig").hidden=!$("beside").checked;if($("beside").checked)$("orig").src="/screen/shot?theme=0&screen="+screen;};
$("compare").onmousedown=()=>{$("shot").src="/screen/shot?fmt=jpeg&theme=0&screen="+screen+wideQ();};
$("compare").onmouseup=$("compare").onmouseleave=()=>{$("shot").src=curSrc;};
let curSrc="";
async function load(){info=await (await fetch("/screen/roles?screen="+screen)).json();rows();await shoot();}
async function shoot(refresh){
  const tok=++shotTok;status("shooting...");const t0=performance.now();
  const est=(screens.find(x=>x.name===screen)||{}).estimate||0;
  const done=busy("shooting "+screen+(refresh?" again":""),est);
  const src="/screen/shot?theme="+themed()+"&screen="+screen+(refresh?"&refresh=1":"")+wideQ();
  const r=await fetch(src);
  done();
  if(tok!==shotTok)return;
  if(!r.ok){status("");const t=await r.text();$("msg").textContent=t;notify(t,false);return;}
  const blob=await r.blob();
  if(curSrc)URL.revokeObjectURL(curSrc);        /* one picture at a time (O3) */
  curSrc=URL.createObjectURL(blob);$("shot").src=curSrc;
  boxes=$("wide").checked?{}:await (await fetch("/screen/boxes?theme="+themed()+"&screen="+screen)).json();
  if(tok!==shotTok)return;
  status("shot in "+((performance.now()-t0)/1000).toFixed(1)+" s"+($("wide").checked?" - wide: the anchors as the game places them; boxes and drags are off at 16:9":""));draw();rows();
  if($("beside").checked)$("orig").src="/screen/shot?fmt=jpeg&theme=0&screen="+screen+wideQ();}
function quadPath(q,dx,dy){ctx.beginPath();ctx.moveTo(q[0]+dx,q[1]+dy);for(let i=2;i<8;i+=2)ctx.lineTo(q[i]+dx,q[i+1]+dy);ctx.closePath();}
function draw(){
  ctx.clearRect(0,0,640,480);
  for(const [s,b] of Object.entries(boxes)){if(s==="error")continue;
    const on=s===sel,dx=on&&drag?drag.dx:0,dy=on&&drag?drag.dy:0;
    ctx.strokeStyle=on?"#ffcc33":"rgba(120,200,255,.45)";ctx.lineWidth=on?2:1;
    b.quads.forEach(q=>{quadPath(q,dx,dy);ctx.stroke();});
    if(on){ctx.fillStyle="rgba(255,204,51,.12)";b.quads.forEach(q=>{quadPath(q,dx,dy);ctx.fill();});
      const r=role(s);ctx.fillStyle="#ffcc33";ctx.font="12px monospace";
      const [ax,ay]=b.anchor;ctx.fillText(s+"  "+cur(r).join(",")+(drag?"  -> "+moved(r).join(","):""),Math.max(2,Math.min(ax+dx,420)),Math.max(12,ay+dy-4));}}
  if(boxes.error)$("msg").textContent=boxes.error;}
function role(s){return info.roles.find(r=>r.section===s);}
function cur(r){if(r.has_xy)return [r.x,r.y];const b=boxes[r.section];return r.absolute&&b?b.anchor:[0,0];}
function moved(r){const c=cur(r);return [Math.round(c[0]+(drag?drag.dx:0)),Math.round(c[1]+(drag?drag.dy:0))];}
function inQuad(q,x,y){const p=[[q[0],q[1]],[q[2],q[3]],[q[4],q[5]],[q[6],q[7]]];let s=0;
  for(let i=0;i<4;i++){const a=p[i],b=p[(i+1)%4];const c=(b[0]-a[0])*(y-a[1])-(b[1]-a[1])*(x-a[0]);if(c!==0){if(s===0)s=Math.sign(c);else if(Math.sign(c)!==s)return false;}}return true;}
function hit(x,y){let found=null,area=1e9;
  for(const [s,b] of Object.entries(boxes)){if(s==="error")continue;b.quads.forEach(q=>{if(inQuad(q,x,y)){const xs=[q[0],q[2],q[4],q[6]],ys=[q[1],q[3],q[5],q[7]];
      const a=(Math.max(...xs)-Math.min(...xs))*(Math.max(...ys)-Math.min(...ys));if(a<area){area=a;found=s;}}});}
  return found;}
function pos(e){const r=ov.getBoundingClientRect();return [(e.clientX-r.left)*640/r.width,(e.clientY-r.top)*480/r.height];}
ov.onmousedown=e=>{const [x,y]=pos(e);const s=hit(x,y);select(s);if(s)drag={x0:x,y0:y,dx:0,dy:0};draw();};
window.onmousemove=e=>{if(!drag)return;const [x,y]=pos(e);drag.dx=Math.round(x-drag.x0);drag.dy=Math.round(y-drag.y0);draw();};
window.onmouseup=async()=>{if(!drag)return;const d=drag;const r=role(sel);if(d.dx||d.dy){const m=moved(r);drag=null;await save(r.section,{x:m[0],y:m[1]});}else{drag=null;draw();}};
let nudgeT=null,nudge={dx:0,dy:0};
window.onkeydown=e=>{if(!sel||e.target.tagName==="INPUT")return;const k={ArrowLeft:[-1,0],ArrowRight:[1,0],ArrowUp:[0,-1],ArrowDown:[0,1]}[e.key];if(!k)return;
  e.preventDefault();const s=e.shiftKey?10:1;nudge.dx+=k[0]*s;nudge.dy+=k[1]*s;drag={dx:nudge.dx,dy:nudge.dy};draw();
  clearTimeout(nudgeT);nudgeT=setTimeout(async()=>{const r=role(sel);const m=moved(r);drag=null;nudge={dx:0,dy:0};await save(r.section,{x:m[0],y:m[1]});},400);};
function select(s){sel=s;document.querySelectorAll("#rows tr").forEach(tr=>tr.classList.toggle("sel",tr.dataset.s===s));
  const tr=document.querySelector('#rows tr[data-s="'+CSS.escape(s||"")+'"]');if(tr)tr.scrollIntoView({block:"nearest"});}
async function save(section,kv){status("saving...");const body={};body[section]=kv;
  const r=await fetch("/screen/save?screen="+screen,{method:"POST",body:JSON.stringify(body)});
  if(!r.ok){status("");notify(await r.text(),false);draw();return;}
  info=await r.json();rows();await shoot();liveNote();}
async function liveNote(){const j=await (await fetch("/screen/launchlog")).json();if(!j.running)return;
  setTimeout(async()=>{const k=await (await fetch("/screen/launchlog")).json();if(k.manifest.length)status("launched game: "+k.manifest[k.manifest.length-1]);},1200);}
async function reset(section){const r=await fetch("/screen/reset?screen="+screen,{method:"POST",body:JSON.stringify({section})});info=await r.json();rows();await shoot();}
function rows(){
  const tb=$("rows");tb.innerHTML="";
  info.roles.forEach(r=>{const tr=document.createElement("tr");tr.dataset.s=r.section;if(r.section===sel)tr.classList.add("sel");
    const td=t=>{const c=document.createElement("td");if(t!==undefined)c.textContent=t;tr.appendChild(c);return c;};
    const n=td(r.role);if(r.theme_keys.length){const b=document.createElement("span");b.className="b theme";b.textContent="theme: "+r.theme_keys.join(",");n.append(" ",b);}
    if(r.movable&&!boxes[r.section]&&!$("wide").checked){const b=document.createElement("span");b.className="b nobox";b.textContent="not drawn";b.title="not drawn in this shot";n.append(" ",b);}
    td(r.kind+(r.absolute?" (pos)":r.movable?" (offset)":""));
    const pc=td();pc.className="path";const pi=document.createElement("input");pi.value=r.path;pi.title=r.inherited?"from the pattern role":"";if(r.inherited)pi.classList.add("dim");
    pi.onchange=()=>save(r.section,{path:pi.value});pc.appendChild(pi);
    const pb=document.createElement("button");pb.textContent="pick";pb.onclick=()=>openPick(r,pi);pc.appendChild(pb);
    for(const k of ["x","y"]){const c=td();if(!r.movable)continue;const i=document.createElement("input");i.className="n";i.type="number";
      i.value=r.has_xy?r[k]:"";i.placeholder=r.absolute&&boxes[r.section]?boxes[r.section].anchor[k==="x"?0:1]:"0";
      i.onchange=()=>{const o={};o[k]=i.value===""?null:i.value;save(r.section,o);};c.appendChild(i);}
    const an=td();if(r.movable){const sel2=document.createElement("select");["","left","center","right","cover"].forEach(v=>{const o=document.createElement("option");o.value=v;o.textContent=v||"(code's)";sel2.appendChild(o);});
      sel2.value=r.anchor||"";sel2.onchange=()=>save(r.section,{anchor:sel2.value||null});an.appendChild(sel2);}
    const act=td();
    if(r.kind==="sound"&&r.path&&!r.pattern){const b=document.createElement("button");b.textContent="▶";b.title="play it (the theme's copy when it has one)";
      b.onclick=()=>new Audio("/sound?path="+encodeURIComponent(r.file||r.path)+"&t="+Date.now()).play();act.appendChild(b);}
    if(r.theme_keys.length){const b=document.createElement("button");b.textContent="reset";b.title="drop the theme's values for this role";b.onclick=()=>reset(r.section);act.appendChild(b);}
    tr.onclick=e=>{if(e.target.tagName==="INPUT"||e.target.tagName==="BUTTON")return;select(r.section);draw();};
    if(r.kind==="texture"||r.kind==="sound"){
      tr.ondragover=e=>{e.preventDefault();tr.classList.add("drop");};tr.ondragleave=()=>tr.classList.remove("drop");
      tr.ondrop=async e=>{e.preventDefault();tr.classList.remove("drop");const f=e.dataTransfer.files[0];if(!f)return;
        if(!r.path||r.pattern){notify("this role names several files ("+r.path+") - pick one in the tree to replace",false);return;}
        /* the same decoders as the tree's drops (tools/editor/decode.py):
           any picture, the game's own .abm, an SVG, a video's first frame */
        const send=async fit=>{status("importing "+f.name+"...");
          const q=(r.kind==="sound"?"/sound/import?path=":"/import?path=")+encodeURIComponent(r.file||r.path)+
                  "&name="+encodeURIComponent(f.name)+(fit?"&fit="+fit:"");
          const res=await fetch(q,{method:"POST",body:await f.arrayBuffer()});return [res,await res.text()];};
        let [res,t]=await send();status("");
        if(!res.ok&&/fit=contain/.test(t)){
          const how=prompt(t+"\n\nScale it how? contain, cover or stretch - empty to cancel.","contain");
          if(how&&["contain","cover","stretch"].includes(how.trim())){[res,t]=await send(how.trim());status("");}}
        if(!res.ok){notify(t,false);return;}notify(t);$("msg").textContent=t;await shoot(true);};}
    tb.appendChild(tr);});
  $("foot").textContent=(info.theme_has?"theme copy: "+info.theme_file:"the theme has no copy of screens/"+info.manifest+" yet - the first move writes one")+
    (info.unknown_theme_sections.length?"\nignored by the port (not roles of this screen): "+info.unknown_theme_sections.join(", "):"");}
let pickFor=null;
async function openPick(r,input){pickFor={r,input};$("pick").style.display="flex";$("pq").value=(r.path.split(/[\\/]/).slice(-2,-1)[0]||"");await fillPick();$("pq").focus();}
function closePick(){$("pick").style.display="none";}
async function fillPick(){const l=await (await fetch("/screen/files?kind="+pickFor.r.kind+"&q="+encodeURIComponent($("pq").value))).json();
  $("pl").innerHTML="";l.forEach(p=>{const li=document.createElement("li");li.textContent=p;li.onclick=()=>{closePick();pickFor.input.value=p;save(pickFor.r.section,{path:p});};$("pl").appendChild(li);});}
$("pq").oninput=()=>fillPick();
window.addEventListener("keydown",e=>{if(e.key==="Escape")closePick();});
loadScreens().then(load);
/* notify(), busy() and the "ended" banner come from /ui.js */
</script></body></html>
"""
